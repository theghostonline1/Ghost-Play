// gp_bridge (gp_bridge.h): the interface's line to the player and to the console's files.
#include "gp_bridge.h"
#include "gp_services.h"
#include "gp_companion.h"
#include "gp_disc.h"
#include "gp_drive.h"
#include "eng_audio_fx.h"
#include "eng_log_private.h"

extern "C" {
void eng_agc_set_view_adjust(float aspect, float zoom);
void eng_agc_upscale_set_mode(int mode);
const char *eng_pt_sink_json(void);
void eng_pt_set_allowed(int mask);
void eng_pt_request_reopen(void);
void app_subs_select_second(int id);
int app_subs_add_external(const char *url, const char *lang, const char *label, const char *headers);
void app_subs_select(int id);
extern volatile int pp_step_frames;
void app_subs_set_ass_override(int on);
int eng_agc_runtime_set_120hz(int enable);
}

#include <sys/stat.h>
#include <sys/time.h>
#include <time.h>
#include <memory>
#include <algorithm>
#include <cstdio>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <cctype>
#include <condition_variable>
#include <deque>
#include <map>
#include <mutex>
#include <pthread.h>
#include <strings.h>
#include <fcntl.h>
#include <string>
#include <unistd.h>
#include <vector>

extern "C" {
#include "quickjs.h"
#include "cJSON.h"
void gp_log(const char *fmt, ...);
int sceKernelOpen(const char *path, int flags, int mode);
int sceKernelGetdents(int fd, char *buffer, int size);
int sceKernelClose(int fd);
int sceSystemServiceParamGetInt(int param, int *value);
}

namespace {

std::string g_open;
int g_session = 0;          // the last open request's number
int g_playing_session = 0;  // the one the player has taken
std::deque<gp_cmd> g_commands;
std::string g_state = "{\"open\":false}";
std::mutex g_state_lock;  // the companion server reads the state on its own thread
bool g_playing = false;
int g_osd = 1;

std::string quote(const std::string &in) {
  std::string out = "\"";
  for (unsigned char ch : in) {
    if (ch == '"' || ch == '\\') { out += '\\'; out += static_cast<char>(ch); }
    else if (ch < 0x20) { char b[8]; std::snprintf(b, sizeof b, "\\u%04x", ch); out += b; }
    else out += static_cast<char>(ch);
  }
  return out + "\"";
}

double num(const cJSON *args, const char *key, double fallback) {
  const cJSON *v = cJSON_GetObjectItemCaseSensitive(args, key);
  return cJSON_IsNumber(v) ? v->valuedouble : fallback;
}

std::string str(const cJSON *args, const char *key) {
  const cJSON *v = cJSON_GetObjectItemCaseSensitive(args, key);
  return cJSON_IsString(v) && v->valuestring ? v->valuestring : "";
}

// --- the console's drives and folders --------------------------------------------------------

bool is_dir(const std::string &path) {
  struct stat st;
  return stat(path.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
}

std::string lower_ext(const std::string &name) {
  const auto dot = name.rfind('.');
  if (dot == std::string::npos) return "";
  std::string e = name.substr(dot + 1);
  for (char &c : e) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return e;
}

const char *kind_of(const std::string &dir, const std::string &name, bool directory) {
  if (directory) {
    // A Blu-ray or DVD folder (or the disc's own BDMV / VIDEO_TS) plays as a disc.
    if (name == "BDMV" || name == "VIDEO_TS" || is_dir(dir + "/" + name + "/BDMV") || is_dir(dir + "/" + name + "/VIDEO_TS"))
      return "disc";
    return "dir";
  }
  static const char *const video[] = {"mkv", "mp4", "m4v", "mov", "avi", "ts", "m2ts", "mts", "webm", "wmv", "flv",
                                      "mpg", "mpeg", "vob", "ogv", "3gp", "hevc", "h264", "265", "264", "divx", "rmvb"};
  static const char *const audio[] = {"mp3", "flac", "m4a", "aac", "ogg", "opus", "wav", "wma", "alac", "ape", "dts",
                                      "ac3", "eac3", "mka", "thd", "dsf", "aiff"};
  static const char *const playlist[] = {"m3u", "m3u8", "pls", "xspf", "cue"};
  const std::string e = lower_ext(name);
  for (const char *x : video) if (e == x) return "video";
  for (const char *x : audio) if (e == x) return "audio";
  for (const char *x : playlist) if (e == x) return "playlist";
  if (e == "iso") return "disc";
  if (e == "jpg" || e == "jpeg" || e == "png" || e == "webp") return "image";
  if (e == "srt" || e == "ass" || e == "ssa" || e == "vtt" || e == "sub" || e == "sup") return "subtitle";
  return nullptr;
}

std::vector<std::string> list_names(const std::string &path) {
  std::vector<std::string> names;
  const int fd = sceKernelOpen(path.c_str(), O_RDONLY | O_DIRECTORY, 0);
  if (fd < 0) return names;
  std::vector<char> buf(64 * 1024);
  for (int n; (n = sceKernelGetdents(fd, buf.data(), static_cast<int>(buf.size()))) > 0;) {
    for (int off = 0; off < n;) {
      // struct dirent: d_fileno u32, d_reclen u16, d_type u8, d_namlen u8, d_name
      const unsigned short reclen = *reinterpret_cast<const unsigned short *>(buf.data() + off + 4);
      const unsigned char namlen = *reinterpret_cast<const unsigned char *>(buf.data() + off + 7);
      if (reclen == 0) break;
      std::string name(buf.data() + off + 8, namlen);
      if (name != "." && name != ".." && name[0] != '.') names.push_back(name);
      off += reclen;
    }
  }
  sceKernelClose(fd);
  return names;
}

std::string browse(const cJSON *args) {
  const std::string path = str(args, "path");
  if (path.empty() || path[0] != '/' || path.find("/..") != std::string::npos) return "{\"error\":\"bad path\"}";
  if (!is_dir(path)) return "{\"error\":" + quote(path + " is not there any more") + "}";
  struct Item { std::string name; const char *kind; double gb; };
  std::vector<Item> items;
  for (const std::string &name : list_names(path)) {
    const std::string full = path + "/" + name;
    struct stat st;
    if (stat(full.c_str(), &st) != 0) continue;
    const char *kind = kind_of(path, name, S_ISDIR(st.st_mode));
    if (!kind || !std::strcmp(kind, "subtitle")) continue;   // subtitles open with their video
    items.push_back({name, kind, S_ISDIR(st.st_mode) ? 0.0 : st.st_size / 1073741824.0});
  }
  std::sort(items.begin(), items.end(), [](const Item &a, const Item &b) {
    const bool ad = !std::strcmp(a.kind, "dir"), bd = !std::strcmp(b.kind, "dir");
    if (ad != bd) return ad;
    return strcasecmp(a.name.c_str(), b.name.c_str()) < 0;
  });
  std::string out = "{\"path\":" + quote(path) + ",\"entries\":[";
  for (std::size_t i = 0; i < items.size(); i++) {
    char size[32];
    std::snprintf(size, sizeof size, "%.4f", items[i].gb);
    out += (i ? "," : "") + std::string("{\"name\":") + quote(items[i].name) + ",\"type\":\"" + items[i].kind +
           "\",\"size\":" + size + "}";
  }
  return out + "]}";
}

std::string sources() {
  struct Root { const char *path, *name, *icon; };
  static const Root roots[] = {
    {"/mnt/usb0", "USB 1", "usb"}, {"/mnt/usb1", "USB 2", "usb"}, {"/mnt/usb2", "USB 3", "usb"},
    {"/mnt/usb3", "USB 4", "usb"}, {"/mnt/ext0", "Extended storage", "drive"}, {"/mnt/ext1", "M.2 storage", "drive"},
    {"/data", "Internal", "drive"},
  };
  std::string out = "[";
  bool first = true;
#ifdef GP_HARNESS
  // The desktop harness (tools/ui-harness) has no PS5 drives: it offers a folder of its own.
  if (const char *root = std::getenv("GP_HARNESS_ROOT")) {
    out += "{\"id\":\"harness\",\"path\":" + quote(root) + ",\"name\":\"USB 1\",\"icon\":\"usb\",\"kind\":\"files\"}";
    first = false;
  }
#endif
  for (const Root &r : roots) {
    if (!is_dir(r.path) || list_names(r.path).empty()) continue;
    out += std::string(first ? "" : ",") + "{\"id\":" + quote(r.path) + ",\"path\":" + quote(r.path) + ",\"name\":" +
           quote(r.name) + ",\"icon\":" + quote(r.icon) + ",\"kind\":\"files\"}";
    first = false;
  }
  // Disc drives (the PS5's own, then USB ones): what is in one is disc.drive's to say, off this thread.
  char nodes[8][GP_DRIVE_PATH];
  std::vector<std::string> drives(nodes, nodes + gp_drive_list(nodes, 8));
  const std::string stand_in = gp_disc_stand_in();
  if (!stand_in.empty()) drives.push_back(stand_in);
  for (const std::string &dev : drives) {
    const bool own = dev == "/dev/cd0" || dev.rfind("/dev/", 0) != 0;
    out += std::string(first ? "" : ",") + "{\"id\":" + quote(dev) + ",\"path\":" + quote(dev) + ",\"name\":" +
           quote(own ? "Disc drive" : "USB disc drive") + ",\"icon\":\"disc\",\"kind\":\"disc\"}";
    first = false;
  }
  return out + "]";
}

// --- the library scan ---------------------------------------------------------------------------
// A background walk of the drives for what plays: video files, disc images and disc folders. App
// and game folders (sce_sys, eboot.bin) are skipped whole, as are the system's own trees, and each
// drive has a depth, folder and time budget, so a drive full of games costs a few seconds at most.
// The result goes to /data/ghostplay/library.json, which the next launch shows at once.

struct Found { std::string path, name, root; double gb; long long mtime; bool disc; };

std::mutex g_scan_lock;
bool g_scanning = false;
std::string g_library = "";        // the last scan's JSON, or the cached file's
long long g_scanned_at = 0;
#ifdef GP_HARNESS
const char *const kLibraryFile = "/tmp/ghostplay-harness-library.json";
#else
const char *const kLibraryFile = "/data/ghostplay/library.json";
#endif

bool skip_dir(const std::string &name) {
  static const char *const skip[] = {"sce_sys", "sce_module", "System Volume Information", "$RECYCLE.BIN",
                                     "node_modules", "pldmgr", "homebrew", "ps5_autoloader", "dump", "temp", "tmp",
                                     "lost+found", "__MACOSX"};
  if (name.empty() || name[0] == '.' || name[0] == '$') return true;
  for (const char *x : skip) if (!strcasecmp(name.c_str(), x)) return true;
  return false;
}

std::int64_t mono_ms() {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return static_cast<std::int64_t>(ts.tv_sec) * 1000 + ts.tv_nsec / 1000000;
}

void walk(const std::string &dir, const std::string &root, int depth, int &dirs, std::int64_t deadline,
          std::vector<Found> &out) {
  if (depth > 8 || dirs > 20000 || out.size() > 8000 || mono_ms() > deadline) return;
  dirs++;
  const std::vector<std::string> names = list_names(dir);
  for (const std::string &name : names)
    if (name == "eboot.bin" || name == "sce_sys") return;   // an app or a game
  for (const std::string &name : names) {
    const std::string full = dir + "/" + name;
    struct stat st;
    if (stat(full.c_str(), &st) != 0) continue;
    if (S_ISDIR(st.st_mode)) {
      if (name == "BDMV" || name == "VIDEO_TS") {           // the disc is the folder holding it
        const auto slash = dir.rfind('/');
        out.push_back({dir, dir.substr(slash + 1), root, 0.0, static_cast<long long>(st.st_mtime), true});
        return;
      }
      if (!skip_dir(name)) walk(full, root, depth + 1, dirs, deadline, out);
      continue;
    }
    const char *kind = kind_of(dir, name, false);
    if (!kind || (std::strcmp(kind, "video") && std::strcmp(kind, "disc"))) continue;
    if (st.st_size < 8 * 1024 * 1024 && std::strcmp(kind, "disc")) continue;   // samples, trailers' stubs
    out.push_back({full, name, root, st.st_size / 1073741824.0, static_cast<long long>(st.st_mtime),
                   !std::strcmp(kind, "disc")});
  }
}

void *scan_thread(void *) {
  struct Root { const char *path, *name; };
  static const Root roots[] = {
    {"/mnt/usb0", "USB 1"}, {"/mnt/usb1", "USB 2"}, {"/mnt/usb2", "USB 3"}, {"/mnt/usb3", "USB 4"},
    {"/mnt/ext0", "Extended storage"}, {"/mnt/ext1", "M.2 storage"}, {"/data", "Internal"},
  };
  std::vector<Found> found;
#ifdef GP_HARNESS
  const Root harness[] = {{std::getenv("GP_HARNESS_ROOT") ? std::getenv("GP_HARNESS_ROOT") : "/nonexistent", "USB 1"}};
  for (const Root &r : harness) {
#else
  for (const Root &r : roots) {
#endif
    if (!is_dir(r.path)) continue;
    int dirs = 0;
    const std::size_t before = found.size();
    walk(r.path, r.name, 0, dirs, mono_ms() + 20000, found);
    gp_log("bridge: scan %s: %d folders, %d items", r.path, dirs, static_cast<int>(found.size() - before));
  }
  std::string json = "[";
  for (std::size_t i = 0; i < found.size(); i++) {
    char num[96];
    std::snprintf(num, sizeof num, ",\"size\":%.4f,\"mtime\":%lld,\"disc\":%s}", found[i].gb, found[i].mtime,
                  found[i].disc ? "true" : "false");
    json += (i ? "," : "") + std::string("{\"path\":") + quote(found[i].path) + ",\"name\":" + quote(found[i].name) +
            ",\"root\":" + quote(found[i].root) + num;
  }
  json += "]";
#ifndef GP_HARNESS
  mkdir("/data/ghostplay", 0777);
#endif
  if (FILE *f = std::fopen(kLibraryFile, "wb")) {
    std::fwrite(json.data(), 1, json.size(), f);
    std::fclose(f);
  }
  std::lock_guard<std::mutex> lock(g_scan_lock);
  g_library = json;
  g_scanned_at = static_cast<long long>(time(nullptr));
  g_scanning = false;
  return nullptr;
}

std::string library_state() {
  std::lock_guard<std::mutex> lock(g_scan_lock);
  if (g_library.empty()) {
    if (FILE *f = std::fopen(kLibraryFile, "rb")) {
      std::string text;
      // On the heap: a thread's stack on the PS5 can be 64 KB whatever it asked for (forge Ghost-Play #1).
      std::unique_ptr<char[]> buf_mem(new char[65536]);
      char (&buf)[65536] = *reinterpret_cast<char (*)[65536]>(buf_mem.get());
      for (std::size_t n; (n = std::fread(buf, 1, sizeof buf, f)) > 0;) text.append(buf, n);
      std::fclose(f);
      if (!text.empty() && text[0] == '[') g_library = text;
    }
  }
  char head[96];
  std::snprintf(head, sizeof head, "{\"scanning\":%s,\"scannedAt\":%lld,\"items\":", g_scanning ? "true" : "false",
                g_scanned_at);
  return head + (g_library.empty() ? std::string("[]") : g_library) + "}";
}

std::string library_scan() {
  std::lock_guard<std::mutex> lock(g_scan_lock);
  if (g_scanning) return "{\"ok\":true}";
  g_scanning = true;
  pthread_attr_t attr;
  pthread_attr_init(&attr);
  pthread_attr_setstacksize(&attr, 1024 * 1024);
  pthread_t thread;
  const int rc = pthread_create(&thread, &attr, scan_thread, nullptr);
  pthread_attr_destroy(&attr);
  if (rc != 0) { g_scanning = false; return "{\"error\":\"no thread\"}"; }
  pthread_detach(thread);
  return "{\"ok\":true}";
}

// --- calls ----------------------------------------------------------------------------------

std::string handle(const std::string &name, const cJSON *args) {
  if (name == "player.state") {
    // The state belongs to the request the player took; a newer open waits its turn.
    std::lock_guard<std::mutex> lock(g_state_lock);
    return "{\"session\":" + std::to_string(g_playing_session) + "," + g_state.substr(1);
  }
  if (name == "player.open") {
    char *json = cJSON_PrintUnformatted(args);
    g_open = json ? json : "";
    std::free(json);
    g_session++;
    // Something playing ends first; the menus' loop then takes this request.
    if (g_playing) g_commands.push_back({GP_CMD_STOP, -1, 0});
    char what[96];
    gp_log("bridge: open %s (session %d)", eng_log_place(str(args, "url").c_str(), what, sizeof what), g_session);
    return "{\"ok\":true,\"session\":" + std::to_string(g_session) + "}";
  }
  struct Simple { const char *name; int kind; };
  static const Simple simple[] = {
    {"player.pause", GP_CMD_TOGGLE_PAUSE}, {"player.seek", GP_CMD_SEEK}, {"player.seekBy", GP_CMD_SEEK_BY},
    {"player.stop", GP_CMD_STOP}, {"player.audio", GP_CMD_AUDIO}, {"player.sub", GP_CMD_SUBTITLE},
    {"player.subDelay", GP_CMD_SUBTITLE_DELAY}, {"player.view", GP_CMD_VIEW_MODE}, {"player.osd", GP_CMD_OSD},
    {"player.subStyle", GP_CMD_SUBTITLE_STYLE},
  };
  for (const Simple &s : simple)
    if (name == s.name) {
      gp_cmd c = {s.kind, static_cast<int>(num(args, "index", -1)), num(args, "value", 0)};
      if (s.kind == GP_CMD_OSD) g_osd = c.index;
      else if (g_playing) g_commands.push_back(c);
      return "{\"ok\":true}";
    }
  if (name == "clock") {
    // The console's own settings, so the interface never needs the C library's local-time
    // conversion: time zone (minutes from UTC), summer time, and the 12/24-hour choice.
    int zone = 0, summer = 0, format = 1;
    sceSystemServiceParamGetInt(4, &zone);
    sceSystemServiceParamGetInt(5, &summer);
    sceSystemServiceParamGetInt(3, &format);
    struct timeval tv;
    gettimeofday(&tv, nullptr);
    char out[160];
    std::snprintf(out, sizeof out, "{\"utc\":%lld,\"offset\":%d,\"h24\":%s}",
                  static_cast<long long>(tv.tv_sec) * 1000 + tv.tv_usec / 1000, zone + (summer ? 60 : 0),
                  format ? "true" : "false");
    static bool logged = false;
    if (!logged) { logged = true; gp_log("bridge: clock zone=%d summer=%d format=%d", zone, summer, format); }
    return out;
  }
  if (name == "library.state") return library_state();
  if (name == "library.scan") return library_scan();
  // Sound processing, read by the audio thread (eng_audio_fx.c).
  if (name == "player.speed") { eng_audio_fx_set_speed(num(args, "value", 1.0)); return "{}"; }
  if (name == "player.audioDelay") { eng_audio_fx_set_delay_ms(static_cast<int>(num(args, "value", 0))); return "{}"; }
  if (name == "player.boost") { eng_audio_fx_set_boost(static_cast<int>(num(args, "value", 100))); return "{}"; }
  if (name == "player.night") { eng_audio_fx_set_night(static_cast<int>(num(args, "value", 0))); return "{}"; }
  if (name == "player.eq") {
    float gains[ENG_EQ_BANDS] = {0};
    const cJSON *list = cJSON_GetObjectItemCaseSensitive(args, "gains");
    int i = 0;
    for (const cJSON *g = list ? list->child : nullptr; g && i < ENG_EQ_BANDS; g = g->next) gains[i++] = static_cast<float>(g->valuedouble);
    eng_audio_fx_set_eq(gains);
    return "{}";
  }
  // Picture: zoom and aspect on top of the view mode, the upscaler, 120 Hz output.
  if (name == "player.picture") {
    eng_agc_set_view_adjust(static_cast<float>(num(args, "aspect", 0)), static_cast<float>(num(args, "zoom", 1)));
    return "{}";
  }
  if (name == "player.upscaler") { eng_agc_upscale_set_mode(static_cast<int>(num(args, "mode", 0))); return "{}"; }
  if (name == "player.step") { pp_step_frames = 1; return "{}"; }   // paused: one frame on
  if (name == "player.addSub") {   // a subtitle file while playing (phone upload, online search): shown at once
    const int id = app_subs_add_external(str(args, "url").c_str(), str(args, "lang").c_str(), str(args, "label").c_str(), "");
    if (id >= 0) app_subs_select(id);
    return "{\"id\":" + std::to_string(id) + "}";
  }
  if (name == "player.sub2") { app_subs_select_second(static_cast<int>(num(args, "index", -1))); return "{}"; }
  if (name == "player.assOverride") { app_subs_set_ass_override(num(args, "on", 0) != 0); return "{}"; }
  if (name == "player.sink") return eng_pt_sink_json();   // the TV or receiver and the formats it takes
  if (name == "player.passthrough") {
    // New allowed formats mid-title: the interface then reselects the playing track to reopen it.
    eng_pt_set_allowed(static_cast<int>(num(args, "mask", 0)));
    eng_pt_request_reopen();
    return "{}";
  }
  if (name == "player.refresh120") { eng_agc_runtime_set_120hz(num(args, "on", 0) != 0); return "{}"; }
  if (name == "companion.start") { gp_companion_start(); return gp_companion_info(); }
  if (name == "companion.stop") { gp_companion_stop(); return gp_companion_info(); }
  if (name == "companion.info") return gp_companion_info();
  if (name == "companion.poll") return gp_companion_poll();
  if (name == "companion.title") { gp_companion_set_title(str(args, "title")); return "{}"; }
  if (name == "sources.list") return sources();
  if (name == "browse") return browse(args);
  return "{\"error\":" + quote("unknown call " + name) + "}";
}

// --- background calls: __ghost.start(name, json) -> id, __ghost.poll(id) -> reply or null -----

struct Job {
  int id;
  std::string name, args;
};
std::mutex g_job_lock;
std::condition_variable g_job_wake;
std::deque<Job> g_job_queue;
std::map<int, std::string> g_job_done;
int g_job_next = 1;
bool g_workers_started = false;

void *job_worker(void *) {
  for (;;) {
    Job job;
    {
      std::unique_lock<std::mutex> lock(g_job_lock);
      g_job_wake.wait(lock, [] { return !g_job_queue.empty(); });
      job = g_job_queue.front();
      g_job_queue.pop_front();
    }
    cJSON *args = cJSON_Parse(job.args.c_str());
    std::string reply = gp_service_call(job.name, args);
    cJSON_Delete(args);
    std::lock_guard<std::mutex> lock(g_job_lock);
    g_job_done[job.id] = std::move(reply);
  }
  return nullptr;
}

void start_workers() {
  if (g_workers_started) return;
  g_workers_started = true;
  for (int i = 0; i < 4; i++) {
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setstacksize(&attr, 1u << 20);
    pthread_t thread;
    if (pthread_create(&thread, &attr, job_worker, nullptr) == 0) pthread_detach(thread);
    pthread_attr_destroy(&attr);
  }
}

JSValue js_start(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
  const char *name = argc > 0 ? JS_ToCString(ctx, argv[0]) : nullptr;
  const char *json = argc > 1 ? JS_ToCString(ctx, argv[1]) : nullptr;
  int id = 0;
  if (name && gp_service_known(name)) {
    start_workers();
    std::lock_guard<std::mutex> lock(g_job_lock);
    id = g_job_next++;
    g_job_queue.push_back({id, name, json ? json : "{}"});
    g_job_wake.notify_one();
  }
  if (name) JS_FreeCString(ctx, name);
  if (json) JS_FreeCString(ctx, json);
  return JS_NewInt32(ctx, id);
}

JSValue js_poll(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
  int32_t id = 0;
  if (argc > 0) JS_ToInt32(ctx, &id, argv[0]);
  std::lock_guard<std::mutex> lock(g_job_lock);
  auto it = g_job_done.find(id);
  if (it == g_job_done.end()) return JS_NULL;
  JSValue out = JS_NewStringLen(ctx, it->second.data(), it->second.size());
  g_job_done.erase(it);
  return out;
}

JSValue js_call(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
  const char *name = argc > 0 ? JS_ToCString(ctx, argv[0]) : nullptr;
  const char *json = argc > 1 ? JS_ToCString(ctx, argv[1]) : nullptr;
  cJSON *args = json ? cJSON_Parse(json) : nullptr;
  const std::string result = name ? handle(name, args) : "{\"error\":\"no call name\"}";
  cJSON_Delete(args);
  if (name) JS_FreeCString(ctx, name);
  if (json) JS_FreeCString(ctx, json);
  return JS_NewStringLen(ctx, result.data(), result.size());
}

} // namespace

void gp_bridge_install(JSContext *ctx) {
  JSValue ghost = JS_NewObject(ctx);
  JS_SetPropertyStr(ctx, ghost, "call", JS_NewCFunction(ctx, js_call, "call", 2));
  JS_SetPropertyStr(ctx, ghost, "start", JS_NewCFunction(ctx, js_start, "start", 2));
  JS_SetPropertyStr(ctx, ghost, "poll", JS_NewCFunction(ctx, js_poll, "poll", 1));
  JS_SetPropertyStr(ctx, ghost, "version", JS_NewString(ctx, "1.0.0"));
  JSValue global = JS_GetGlobalObject(ctx);
  JS_SetPropertyStr(ctx, global, "__ghost", ghost);
  JS_FreeValue(ctx, global);
}

extern "C" char *gp_bridge_take_open(void) {
  if (g_open.empty()) return nullptr;
  g_playing_session = g_session;
  char *out = strdup(g_open.c_str());
  g_open.clear();
  return out;
}

extern "C" int gp_bridge_next_command(gp_cmd *out) {
  if (g_commands.empty()) return 0;
  *out = g_commands.front();
  g_commands.pop_front();
  return 1;
}

extern "C" void gp_bridge_set_state(const char *json) {
  std::lock_guard<std::mutex> lock(g_state_lock);
  g_state = json;
}

std::string gp_bridge_state_copy() {
  std::lock_guard<std::mutex> lock(g_state_lock);
  return g_state;
}

extern "C" void gp_bridge_set_playing(int playing) {
  g_playing = playing != 0;
  if (!g_playing) g_commands.clear();
}

extern "C" int gp_bridge_osd_visible(void) { return g_osd; }
