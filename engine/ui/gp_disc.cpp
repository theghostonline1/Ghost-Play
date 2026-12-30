// Discs: DVD and Blu-ray from files (a VIDEO_TS or BDMV folder, or the folder holding one, and .iso images)
// and from disc drives (the PS5's own, /dev/cd0, and USB ones), and backing a disc up.
// disc.info {path} reads the titles for the picker (libdvdread's IFOs, libbluray's playlists):
//   {"kind":"dvd"|"bluray","name","root","main":n,"titles":[{"n","seconds","chapters","angles","bytes","url"}],
//    "encrypted","locked","keys","why","uhd","bdplus"}
// "url" is what the player opens: dvdvideo:<root>#title=n or bluray:<root>#playlist=n (eng_stream_io.c).
// AACS keys are the viewer's own: /data/ghostplay/aacs/KEYDB.cfg (libaacs looks in XDG_CONFIG_HOME);
// libdvdcss keeps its CSS key cache in /data/ghostplay/dvdcss.
//
// Drives (gp_drive.c reads them; sources.list lists them):
//   disc.drive {dev}  what is in one: {"dev","name","model","media","busy","game","kind","uhd","gb","aacs","disc","error"},
//                     "disc" being disc.info of the drive itself (libbluray and libdvdread read it as an image);
//                     {light: true} leaves "disc" out, for the drive's tile (nothing is read off the disc)
//   disc.places       where a backup can go: USB drives and the internal storage, with their free space
//   disc.backup {dev, kind, playlist, place, name}  starts one in the background, into <place>/Discs:
//     "iso"   every sector: an exact image, still encrypted, that plays here with the same keys as the disc
//     "title" one playlist as an .m2ts, decrypted by libbluray with the viewer's keys, every track kept
//             (dev may also be a Blu-ray from files: an .iso or the folder holding BDMV)
//   disc.backupState  follows it; disc.backupCancel stops it and removes what it wrote.
// A backup cut short any other way (the app closed) continues from its .part file the next time the same
// disc goes to the same place.
#include "gp_disc.h"
#include "gp_drive.h"
#include "eng_log_private.h"

#include "cJSON.h"

#ifndef GP_HARNESS
extern "C" {
#include <dvdread/dvd_reader.h>
#include <dvdread/ifo_read.h>
#include <libbluray/bluray.h>
#include "gp_system.h"
int sceSystemServicePowerTick(void);
}
#endif

#include <dirent.h>
#include <fcntl.h>
#include <strings.h>
#include <sys/mount.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include <memory>
#include <atomic>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

extern "C" void gp_log(const char *fmt, ...);

namespace {

const char *const kData = "/data/ghostplay";
#ifndef GP_HARNESS
const char *const kDevDir = "/data/homebrew/PPSA99461/dev";   // test runs only, as in gp_ui.cpp
#endif

// Before any disc is touched (the player's FFmpeg readers included): where the keys live.
struct Env {
  Env() {
    setenv("XDG_CONFIG_HOME", kData, 0);
    setenv("DVDCSS_CACHE", "/data/ghostplay/dvdcss", 0);
#ifndef GP_HARNESS
    // Test runs: dev/disclog has libaacs and libbluray say what they do.
    struct stat st;
    if (stat("/data/homebrew/PPSA99461/dev/disclog", &st) == 0) {
      setenv("AACS_DEBUG_MASK", "0xffff", 1);
      setenv("AACS_DEBUG_FILE", "/data/ghostplay/aacs.log", 1);
      setenv("BD_DEBUG_MASK", "0x60", 1);
      setenv("BD_DEBUG_FILE", "/data/ghostplay/bd.log", 1);
    }
#endif
  }
} g_env;

std::string quote(const std::string &s) {
  std::string o = "\"";
  for (char c : s) {
    if (c == '"' || c == '\\') o += '\\';
    if (static_cast<unsigned char>(c) < 0x20) continue;
    o += c;
  }
  return o + "\"";
}

const char *flag(bool b) { return b ? "true" : "false"; }

std::string str(const cJSON *args, const char *key) {
  const cJSON *v = args ? cJSON_GetObjectItemCaseSensitive(args, key) : nullptr;
  return cJSON_IsString(v) ? v->valuestring : "";
}

double num(const cJSON *args, const char *key, double fallback) {
  const cJSON *v = args ? cJSON_GetObjectItemCaseSensitive(args, key) : nullptr;
  return cJSON_IsNumber(v) ? v->valuedouble : fallback;
}

bool is_dir(const std::string &p) {
  struct stat st;
  return stat(p.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
}

bool exists(const std::string &p) {
  struct stat st;
  return stat(p.c_str(), &st) == 0;
}

std::string parent(const std::string &p) {
  const size_t slash = p.find_last_of('/');
  return slash == std::string::npos || slash == 0 ? "/" : p.substr(0, slash);
}

std::string leaf(const std::string &p) {
  const size_t slash = p.find_last_of('/');
  return slash == std::string::npos ? p : p.substr(slash + 1);
}

std::string error(const std::string &why) { return "{\"error\":" + quote(why) + "}"; }

double mono() {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return static_cast<double>(ts.tv_sec) + ts.tv_nsec / 1e9;
}

#ifndef GP_HARNESS
// BCD hh:mm:ss (the frame byte ignored) to seconds.
int bcd(uint8_t v) { return (v >> 4) * 10 + (v & 15); }
int pgc_seconds(const dvd_time_t &t) { return bcd(t.hour) * 3600 + bcd(t.minute) * 60 + bcd(t.second); }

std::string dvd_info(const std::string &root) {
  dvd_reader_t *dvd = DVDOpen(root.c_str());
  if (!dvd) return "";
  ifo_handle_t *vmg = ifoOpen(dvd, 0);
  if (!vmg || !vmg->tt_srpt) {
    if (vmg) ifoClose(vmg);
    DVDClose(dvd);
    return "";
  }
  char volume[33] = {0};
  DVDUDFVolumeInfo(dvd, volume, sizeof volume, nullptr, 0);
  std::string titles;
  int main = 1, longest = -1;
  ifo_handle_t *vts = nullptr;
  int vts_nr = -1;
  for (int t = 0; t < vmg->tt_srpt->nr_of_srpts; t++) {
    const title_info_t &ti = vmg->tt_srpt->title[t];
    int seconds = 0;
    if (ti.title_set_nr != vts_nr) {
      if (vts) ifoClose(vts);
      vts = ifoOpen(dvd, ti.title_set_nr);
      vts_nr = ti.title_set_nr;
    }
    if (vts && vts->vts_ptt_srpt && vts->vts_pgcit && ti.vts_ttn >= 1 && ti.vts_ttn <= vts->vts_ptt_srpt->nr_of_srpts) {
      const ttu_t &ttu = vts->vts_ptt_srpt->title[ti.vts_ttn - 1];
      if (ttu.nr_of_ptts > 0) {
        const int pgcn = ttu.ptt[0].pgcn;
        if (pgcn >= 1 && pgcn <= vts->vts_pgcit->nr_of_pgci_srp && vts->vts_pgcit->pgci_srp[pgcn - 1].pgc)
          seconds = pgc_seconds(vts->vts_pgcit->pgci_srp[pgcn - 1].pgc->playback_time);
      }
    }
    if (seconds > longest) {
      longest = seconds;
      main = t + 1;
    }
    char row[512];
    std::snprintf(row, sizeof row, "%s{\"n\":%d,\"seconds\":%d,\"chapters\":%d,\"angles\":%d,\"url\":", titles.empty() ? "" : ",",
                  t + 1, seconds, ti.nr_of_ptts, ti.nr_of_angles);
    titles += row + quote("dvdvideo:" + root + "#title=" + std::to_string(t + 1)) + "}";
  }
  if (vts) ifoClose(vts);
  ifoClose(vmg);
  DVDClose(dvd);
  return "{\"kind\":\"dvd\",\"name\":" + quote(volume[0] ? volume : leaf(root)) + ",\"root\":" + quote(root) +
         ",\"main\":" + std::to_string(main) + ",\"titles\":[" + titles + "],\"encrypted\":false,\"locked\":false}";
}

// Why libaacs could not open an encrypted disc, for "It plays with your own keys: ...".
const char *aacs_why(int code) {
  switch (code) {
    case BD_AACS_NO_CONFIG: return "there is no KEYDB.cfg yet";
    case BD_AACS_NO_PK: case BD_AACS_NO_CERT: case BD_AACS_MMC_FAILED: return "your KEYDB.cfg has no key for this disc";
    case BD_AACS_CERT_REVOKED: return "the certificates in your KEYDB.cfg are revoked";
    case BD_AACS_CORRUPTED_DISC: return "its AACS files are damaged";
    default: return "";
  }
}

// libaacs only opens KEYDB.cfg, and the key file usually downloads as keydb.cfg.
void fix_keydb_name() {
  const std::string dir = std::string(kData) + "/aacs", want = dir + "/KEYDB.cfg";
  struct stat st;
  if (stat(want.c_str(), &st) == 0) return;
  DIR *d = opendir(dir.c_str());
  if (!d) return;
  while (const dirent *e = readdir(d)) {
    if (strcasecmp(e->d_name, "KEYDB.cfg") == 0) {
      rename((dir + "/" + e->d_name).c_str(), want.c_str());
      break;
    }
  }
  closedir(d);
}

std::string bluray_info(const std::string &root) {
  fix_keydb_name();
  BLURAY *bd = bd_open(root.c_str(), nullptr);
  if (!bd) return "";
  const BLURAY_DISC_INFO *di = bd_get_disc_info(bd);
  if (!di || !di->bluray_detected) {
    bd_close(bd);
    return "";
  }
  const bool encrypted = di->aacs_detected;
  const bool locked = encrypted && !di->aacs_handled;
  bool uhd = di->video_format == BLURAY_VIDEO_FORMAT_2160P;
  std::string name = di->disc_name ? di->disc_name : "";
  if (name.empty() && di->udf_volume_id) {   // OPPENHEIMER_UHD reads better as OPPENHEIMER UHD
    name = di->udf_volume_id;
    for (char &c : name) if (c == '_') c = ' ';
  }
  if (name.empty()) name = is_dir(root) ? leaf(root) : "Blu-ray";
  std::string titles;
  int main = -1;
  if (!locked) {
    // The relevant titles (no repeats, no very short clips), longest first is the main feature.
    uint32_t n = bd_get_titles(bd, TITLES_RELEVANT, 120);
    if (!n) n = bd_get_titles(bd, TITLES_RELEVANT, 0);   // a disc of short clips is still a disc
    const int main_index = bd_get_main_title(bd);
    for (uint32_t i = 0; i < n; i++) {
      BLURAY_TITLE_INFO *ti = bd_get_title_info(bd, i, 0);
      if (!ti) continue;
      if (static_cast<int>(i) == main_index) main = static_cast<int>(ti->playlist);
      uint64_t bytes = 0;
      for (uint32_t c = 0; c < ti->clip_count; c++) {
        bytes += static_cast<uint64_t>(ti->clips[c].pkt_count) * 192;
        if (ti->clips[c].video_stream_count && ti->clips[c].video_streams[0].format == BLURAY_VIDEO_FORMAT_2160P) uhd = true;
      }
      char row[512];
      std::snprintf(row, sizeof row, "%s{\"n\":%u,\"seconds\":%d,\"chapters\":%u,\"angles\":%u,\"bytes\":%llu,\"url\":",
                    titles.empty() ? "" : ",", ti->playlist, static_cast<int>(ti->duration / 90000), ti->chapter_count,
                    ti->angle_count, static_cast<unsigned long long>(bytes));
      titles += row + quote("bluray:" + root + "#playlist=" + std::to_string(ti->playlist)) + "}";
      bd_free_title_info(ti);
    }
  }
  const bool bdplus = di->bdplus_detected && !di->bdplus_handled;
  const std::string why = locked ? aacs_why(di->aacs_error_code) : "";
  bd_close(bd);
  return "{\"kind\":\"bluray\",\"name\":" + quote(name) + ",\"root\":" + quote(root) + ",\"main\":" + std::to_string(main) +
         ",\"titles\":[" + titles + "],\"encrypted\":" + flag(encrypted) + ",\"locked\":" + flag(locked) +
         ",\"why\":" + quote(why) + ",\"uhd\":" + flag(uhd) + ",\"bdplus\":" + flag(bdplus) +
         ",\"keys\":" + quote(std::string(kData) + "/aacs/KEYDB.cfg") + "}";
}
#endif

std::string disc_info(const cJSON *args) {
  const cJSON *p = cJSON_GetObjectItemCaseSensitive(args, "path");
  if (!cJSON_IsString(p) || !*p->valuestring) return error("no disc");
  std::string path = p->valuestring;
  while (path.size() > 1 && path.back() == '/') path.pop_back();
  // The disc's root: the folder holding BDMV or VIDEO_TS (given either one), or the image.
  if (leaf(path) == "BDMV" || leaf(path) == "VIDEO_TS") path = parent(path);
#ifdef GP_HARNESS
  return error("discs play on the console");
#else
  const bool image = !is_dir(path);
  std::string out;
  if (image || is_dir(path + "/BDMV")) out = bluray_info(path);
  if (out.empty() && (image || is_dir(path + "/VIDEO_TS"))) out = dvd_info(path);
  return out.empty() ? error("This is not a DVD or Blu-ray this player can read") : out;
#endif
}

// --- drives -------------------------------------------------------------------------------------

#ifndef GP_HARNESS
// cd(4) nodes are root:operator 0640 and apps run as uid 1; the helper lets Ghost Play read them.
int unlock_drives() {
  char reply[64];
  const int ok = gp_helper_ask("disc\n", reply, sizeof reply) == 0 && !std::strncmp(reply, "ok", 2);
  gp_log("disc: helper %s", ok ? "opened the drives" : reply[0] ? reply : "did not answer");
  return ok ? 0 : -1;
}
struct Unlock {
  Unlock() { gp_drive_set_unlock(unlock_drives); }
} g_unlock;
#endif

bool known_drive(const std::string &dev) {
  if (dev == gp_disc_stand_in()) return !dev.empty();
#ifdef GP_HARNESS
  return false;
#else
  char devs[8][GP_DRIVE_PATH];
  const int n = gp_drive_list(devs, 8);
  for (int i = 0; i < n; i++)
    if (dev == devs[i]) return true;
  return false;
#endif
}

// /dev/cd0 is the PS5's own drive; more cd nodes are USB drives.
std::string drive_name(const std::string &dev) {
  return dev.rfind("/dev/cd", 0) == 0 && dev != "/dev/cd0" ? "USB disc drive" : "Disc drive";
}

struct Backup {
  std::mutex lock;
  bool running = false;
  std::string state = "idle";   // running, done, failed, stopped
  std::string kind, name, dev, path, place, error;
  uint64_t done = 0, total = 0, start = 0;
  uint32_t bad = 0;
  double rate = 0, sampled_at = 0, ticked_at = 0;
  uint64_t sampled = 0;
  std::atomic<bool> cancel{false};
} g_backup;

std::mutex g_drive_lock;
std::map<std::string, std::string> g_drive_seen;   // each drive's last disc.drive answer

std::string drive(const cJSON *args) {
  const std::string dev = str(args, "dev");
  if (!known_drive(dev)) return error("No such disc drive");
  {
    // While a backup reads this drive, what it held when the backup began: no second reader on the disc.
    std::lock_guard<std::mutex> lock(g_backup.lock);
    if (g_backup.running && g_backup.dev == dev) {
      std::lock_guard<std::mutex> seen(g_drive_lock);
      const auto it = g_drive_seen.find(dev);
      if (it != g_drive_seen.end()) return it->second;
    }
  }
  gp_drive_info info;
  if (gp_drive_probe(dev.c_str(), &info) != 0) return error(info.error);
#ifdef GP_HARNESS
  info.profile = 0x40;   // the harness's image has no drive to ask: a 4K Blu-ray
  info.uhd = info.aacs = 1;
#else
  if (info.game && exists(std::string(kDevDir) + "/nogame")) info.game = 0;   // test runs, see gp_disc_stand_in
#endif
  char gb[32];
  std::snprintf(gb, sizeof gb, "%.1f", info.sectors * 2048.0 / 1e9);
  // What the drive says the disc is, before anything on it is read.
  const int p = info.profile;
  const char *kind = info.game ? "game" : p >= 0x40 && p <= 0x43 ? "bluray" : p >= 0x10 && p <= 0x2f ? "dvd"
                   : p >= 0x08 && p <= 0x0a ? "cd" : "";
  std::string out = "{\"dev\":" + quote(dev) + ",\"name\":" + quote(drive_name(dev)) + ",\"model\":" + quote(info.model) +
                    ",\"media\":" + flag(info.media) + ",\"busy\":" + flag(info.busy) + ",\"game\":" + flag(info.game) +
                    ",\"kind\":" + quote(info.media ? kind : "") + ",\"uhd\":" + flag(info.uhd && !info.game) +
                    ",\"gb\":" + gb + ",\"aacs\":" + (info.aacs < 0 ? "null" : flag(info.aacs));
  const bool light = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(args, "light"));
  if (!info.media) {
    out += ",\"error\":" + quote(info.error);
  } else if (!info.game && !light) {
    std::string disc;
#ifdef GP_HARNESS
    // The harness has no libbluray: the disc it describes is GP_HARNESS_DISC_INFO (JSON), else a locked 4K disc.
    if (const char *f = std::getenv("GP_HARNESS_DISC_INFO")) {
      if (FILE *fp = std::fopen(f, "rb")) {
        // On the heap: a thread's stack on the PS5 can be 64 KB whatever it asked for (forge Ghost-Play #1).
        std::unique_ptr<char[]> buf_mem(new char[65536]);
        char (&buf)[65536] = *reinterpret_cast<char (*)[65536]>(buf_mem.get());
        disc.assign(buf, std::fread(buf, 1, sizeof buf, fp));
        std::fclose(fp);
      }
    }
    if (disc.empty())
      disc = "{\"kind\":\"bluray\",\"name\":\"HARNESS DISC\",\"root\":" + quote(dev) + ",\"main\":-1,\"titles\":[],"
             "\"encrypted\":true,\"locked\":true,\"why\":\"there is no KEYDB.cfg yet\",\"uhd\":true,\"bdplus\":false,"
             "\"keys\":\"/data/ghostplay/aacs/KEYDB.cfg\"}";
#else
    disc = bluray_info(dev);
    if (disc.empty()) disc = dvd_info(dev);
#endif
    if (!disc.empty()) out += ",\"disc\":" + disc;
  }
  out += "}";
  if (light) return out;
  std::lock_guard<std::mutex> seen(g_drive_lock);
  g_drive_seen[dev] = out;
  return out;
}

// --- backups ------------------------------------------------------------------------------------

struct Place { std::string path, name, icon; };

std::vector<Place> candidate_places() {
#ifdef GP_HARNESS
  std::vector<Place> out;
  if (const char *root = std::getenv("GP_HARNESS_ROOT")) out.push_back({root, "USB 1", "usb"});
  out.push_back({"/tmp", "Internal", "drive"});
  return out;
#else
  return {{"/mnt/usb0", "USB 1", "usb"}, {"/mnt/usb1", "USB 2", "usb"}, {"/mnt/usb2", "USB 3", "usb"},
          {"/mnt/usb3", "USB 4", "usb"}, {"/mnt/ext1", "M.2 storage", "drive"}, {"/data", "Internal", "drive"}};
#endif
}

// A place a backup can be written: mounted there (the USB folders exist without a drive) and writable.
// Writable is tried, not asked: access() is refused to a title (EPERM) whatever the file.
bool usable(const Place &p, struct statfs *sf) {
  if (statfs(p.path.c_str(), sf) != 0) return false;
#ifndef GP_HARNESS
  if (p.path != "/data" && p.path != sf->f_mntonname) return false;
#endif
  const std::string probe = p.path + "/.ghostplay-write";
  const int fd = open(probe.c_str(), O_WRONLY | O_CREAT, 0666);
  if (fd < 0) return false;
  close(fd);
  unlink(probe.c_str());
  return true;
}

std::string places() {
  std::string out = "{\"places\":[";
  bool first = true;
  for (const Place &p : candidate_places()) {
    struct statfs sf;
    if (!usable(p, &sf)) continue;
    char row[96];
    std::snprintf(row, sizeof row, ",\"free\":%llu,\"fat32\":%s}",
                  static_cast<unsigned long long>(static_cast<uint64_t>(sf.f_bavail) * sf.f_bsize),
                  flag(std::strstr(sf.f_fstypename, "msdos") != nullptr));
    out += std::string(first ? "" : ",") + "{\"path\":" + quote(p.path) + ",\"name\":" + quote(p.name) + ",\"icon\":" +
           quote(p.icon) + row;
    first = false;
  }
  return out + "]}";
}

// A file name from a disc's name: no slashes or characters FAT and exFAT refuse, no runs of spaces.
std::string file_name(const std::string &name) {
  std::string out;
  for (char c : name) {
    if (static_cast<unsigned char>(c) < 0x20 || std::strchr("/\\:*?\"<>|", c)) c = ' ';
    if (c == ' ' && (out.empty() || out.back() == ' ')) continue;
    out += c;
  }
  while (!out.empty() && (out.back() == ' ' || out.back() == '.')) out.pop_back();
  if (out.size() > 120) out.resize(120);
  return out.empty() ? "Disc" : out;
}

int on_progress(void *, uint64_t done, uint64_t total, uint32_t bad) {
  std::lock_guard<std::mutex> lock(g_backup.lock);
  const double now = mono();
  if (!g_backup.sampled_at) {
    g_backup.sampled_at = g_backup.ticked_at = now;
    g_backup.sampled = g_backup.start = done;
  } else if (now - g_backup.sampled_at >= 1) {
    const double rate = (done - g_backup.sampled) / (now - g_backup.sampled_at);
    g_backup.rate = g_backup.rate > 0 ? g_backup.rate * 0.7 + rate * 0.3 : rate;
    g_backup.sampled_at = now;
    g_backup.sampled = done;
  }
#ifndef GP_HARNESS
  // An hour of copying with nobody touching the controller: keep the console out of rest mode.
  if (now - g_backup.ticked_at >= 20) {
    sceSystemServicePowerTick();
    g_backup.ticked_at = now;
  }
#endif
  g_backup.done = done;
  g_backup.total = total;
  g_backup.bad = bad;
#ifdef GP_HARNESS
  if (std::getenv("GP_HARNESS_SLOW")) usleep(25000);   // a drive's pace, so the harness sees a backup run
#endif
  return g_backup.cancel.load() ? 1 : 0;
}

#ifndef GP_HARNESS
// One playlist, decrypted, as the .m2ts libbluray reads it (192-byte packets, every stream).
int copy_title(const std::string &root, uint32_t playlist, const std::string &out, char *why, size_t why_size) {
  BLURAY *bd = bd_open(root.c_str(), nullptr);
  if (!bd) {
    std::snprintf(why, why_size, "Can't read this disc");
    return -1;
  }
  const BLURAY_DISC_INFO *di = bd_get_disc_info(bd);
  int rc = 0;
  if (di && di->aacs_detected && !di->aacs_handled) {
    std::snprintf(why, why_size, "This Blu-ray is encrypted and %s. Back it up as a disc image instead",
                  aacs_why(di->aacs_error_code));
    rc = -1;
  } else if (di && di->bdplus_detected && !di->bdplus_handled) {
    std::snprintf(why, why_size, "This disc also uses BD+, which Ghost Play can't undo. Back it up as a disc image instead");
    rc = -1;
  } else if (!bd_select_playlist(bd, playlist)) {
    std::snprintf(why, why_size, "Title %u isn't on this disc", playlist);
    rc = -1;
  }
  if (rc) {
    bd_close(bd);
    return rc;
  }
  const uint64_t total = bd_get_title_size(bd);
  const std::string part = out + ".part";
  uint64_t start = 0;
  struct stat st;
  if (stat(part.c_str(), &st) == 0 && st.st_size > 0 && static_cast<uint64_t>(st.st_size) < total)
    start = static_cast<uint64_t>(st.st_size) / 6144 * 6144;
  if (gp_drive_room(out.c_str(), total - start, total, why, why_size) != 0) {
    bd_close(bd);
    return -1;
  }
  const int fd = open(part.c_str(), O_WRONLY | O_CREAT | (start ? 0 : O_TRUNC), 0666);
  if (fd < 0) {
    std::snprintf(why, why_size, "Can't write %s (%s)", part.c_str(), std::strerror(errno));
    bd_close(bd);
    return -1;
  }
  if (start && (bd_seek(bd, start) != static_cast<int64_t>(start) || ftruncate(fd, static_cast<off_t>(start)) != 0 ||
                lseek(fd, static_cast<off_t>(start), SEEK_SET) < 0)) {
    start = 0;
    bd_seek(bd, 0);
    if (ftruncate(fd, 0) != 0 || lseek(fd, 0, SEEK_SET) < 0) rc = -1;
  }
  std::vector<unsigned char> buf(6144 * 64);
  uint64_t done = start;
  if (!rc && on_progress(nullptr, done, total, 0)) rc = 1;
  while (!rc) {
    const int got = bd_read(bd, buf.data(), static_cast<int>(buf.size()));
    if (got < 0) {
      std::snprintf(why, why_size, "The disc's video wouldn't read or decrypt at %.1f GB", done / 1e9);
      rc = -1;
      break;
    }
    if (got == 0) break;
    // Decrypted packets start with the sync byte after their 4-byte header; encrypted ones almost never do.
    int lost = 0;
    for (int i = 0; i + 192 <= got; i += 192) lost += buf[i + 4] != 0x47;
    if (lost > got / 192 / 50) {
      std::snprintf(why, why_size, "The disc's video didn't decrypt with your keys (at %.1f GB)", done / 1e9);
      rc = -1;
      break;
    }
    for (int off = 0; off < got;) {
      const ssize_t w = write(fd, buf.data() + off, static_cast<size_t>(got - off));
      if (w <= 0) {
        if (w < 0 && errno == EINTR) continue;
        std::snprintf(why, why_size, "%s", errno == EFBIG ? "This drive can't hold a file this big (FAT32?). Use an exFAT drive"
                                           : errno == ENOSPC ? "The drive filled up" : std::strerror(errno));
        rc = -1;
        break;
      }
      off += static_cast<int>(w);
    }
    if (rc) break;
    done += static_cast<uint64_t>(got);
    if (on_progress(nullptr, done, total, 0)) rc = 1;
  }
  bd_close(bd);
  const bool synced = fsync(fd) == 0;
  close(fd);
  if (!rc && (!synced || rename(part.c_str(), out.c_str()) != 0)) {
    std::snprintf(why, why_size, "Can't finish %s (%s)", out.c_str(), std::strerror(errno));
    rc = -1;
  }
  return rc;
}
#endif

void run_backup(std::string dev, std::string kind, uint32_t playlist, std::string path) {
  char why[256] = {0};
  int rc;
#ifdef GP_HARNESS
  (void)playlist;
  rc = gp_drive_copy(dev.c_str(), path.c_str(), on_progress, nullptr, why, sizeof why);
#else
  rc = kind == "iso" ? gp_drive_copy(dev.c_str(), path.c_str(), on_progress, nullptr, why, sizeof why)
                     : copy_title(dev, playlist, path, why, sizeof why);
#endif
  if (rc == 1) unlink((path + ".part").c_str());   // stopped by the viewer: nothing half-made is left behind
  std::lock_guard<std::mutex> lock(g_backup.lock);
  g_backup.running = false;
  g_backup.state = rc == 0 ? "done" : rc == 1 ? "stopped" : "failed";
  g_backup.error = why;
  // The disc's name is in the path, and the path in some of the reasons.
  char place[96];
  eng_log_place(path.c_str(), place, sizeof place);
  std::string reason = why;
  if (const auto at = reason.find(path); at != std::string::npos) reason.replace(at, path.size(), place);
  gp_log("disc: backup %s to %s: %s %s (%llu of %llu bytes, %u unreadable sectors)", kind.c_str(), place,
         g_backup.state.c_str(), reason.c_str(), static_cast<unsigned long long>(g_backup.done),
         static_cast<unsigned long long>(g_backup.total), g_backup.bad);
}

std::string backup_start(const cJSON *args) {
  const std::string dev = str(args, "dev"), kind = str(args, "kind"), place = str(args, "place");
  if (kind != "iso" && kind != "title") return error("Back up as an image or a title");
  // A title can come from a Blu-ray from files too (an .iso, a folder holding BDMV), say an image backed up
  // before the keys were in; a whole-disc image only from a drive.
  const bool files = kind == "title" && (is_dir(dev + "/BDMV") || (!is_dir(dev) && exists(dev)));
  if (!known_drive(dev) && !files) return error("No such disc drive");
  const auto all = candidate_places();
  const Place *target = nullptr;
  for (const Place &p : all)
    if (p.path == place) target = &p;
  struct statfs sf;
  if (!target || !usable(*target, &sf)) return error("That drive isn't there any more");
  std::lock_guard<std::mutex> lock(g_backup.lock);
  if (g_backup.running) return error("A backup is already running");
  const std::string folder = place + "/Discs";
  if (mkdir(folder.c_str(), 0777) != 0 && errno != EEXIST) return error("Can't make " + folder + " (" + std::strerror(errno) + ")");
  // The same disc to the same place again continues its .part; otherwise a name not taken yet.
  const std::string base = file_name(str(args, "name")), ext = kind == "iso" ? ".iso" : ".m2ts";
  std::string path = folder + "/" + base + ext;
  for (int n = 2; !exists(path + ".part") && exists(path) && n < 100; n++)
    path = folder + "/" + base + " (" + std::to_string(n) + ")" + ext;
  const bool resume = exists(path + ".part");
  g_backup.running = true;
  g_backup.state = "running";
  g_backup.kind = kind;
  g_backup.name = str(args, "name");
  g_backup.dev = dev;
  g_backup.path = path;
  g_backup.place = target->name;
  g_backup.error.clear();
  g_backup.done = g_backup.total = g_backup.start = g_backup.sampled = 0;
  g_backup.bad = 0;
  g_backup.rate = g_backup.sampled_at = g_backup.ticked_at = 0;
  g_backup.cancel = false;
  const uint32_t playlist = static_cast<uint32_t>(num(args, "playlist", 0));
  char from[96], to[96];
  gp_log("disc: backup %s of %s (title %u) to %s%s", kind.c_str(), files ? eng_log_place(dev.c_str(), from, sizeof from) : dev.c_str(),
         playlist, eng_log_place(path.c_str(), to, sizeof to), resume ? ", continuing" : "");
  std::thread(run_backup, dev, kind, playlist, path).detach();
  return "{\"path\":" + quote(path) + ",\"resume\":" + flag(resume) + "}";
}

std::string backup_state() {
  std::lock_guard<std::mutex> lock(g_backup.lock);
  char nums[200];
  std::snprintf(nums, sizeof nums, ",\"done\":%llu,\"total\":%llu,\"start\":%llu,\"rate\":%.0f,\"bad\":%u",
                static_cast<unsigned long long>(g_backup.done), static_cast<unsigned long long>(g_backup.total),
                static_cast<unsigned long long>(g_backup.start), g_backup.rate, g_backup.bad);
  return "{\"state\":" + quote(g_backup.state) + ",\"kind\":" + quote(g_backup.kind) + ",\"name\":" + quote(g_backup.name) +
         ",\"dev\":" + quote(g_backup.dev) + ",\"path\":" + quote(g_backup.path) + ",\"place\":" + quote(g_backup.place) +
         ",\"error\":" + quote(g_backup.error) + nums + "}";
}

std::string backup_cancel() {
  g_backup.cancel = true;
  return "{\"ok\":true}";
}

} // namespace

// Test runs, so a drive's page and its backups can be tried without a movie disc: the harness's image
// (GP_HARNESS_DISC), or on the console a dev/ folder (a build never has one) whose drive.txt names an image
// that stands in for a drive; dev/nogame there lets a game disc through as any disc, to back up.
std::string gp_disc_stand_in() {
#ifdef GP_HARNESS
  const char *image = std::getenv("GP_HARNESS_DISC");
  return image ? image : "";
#else
  FILE *fp = std::fopen((std::string(kDevDir) + "/drive.txt").c_str(), "rb");
  if (!fp) return "";
  char line[512] = {0};
  if (!std::fgets(line, sizeof line, fp)) line[0] = 0;
  std::fclose(fp);
  line[std::strcspn(line, "\r\n")] = 0;
  return line;
#endif
}

std::string gp_disc_call(const std::string &name, const cJSON *args) {
  if (name == "disc.info") return disc_info(args);
  if (name == "disc.drive") return drive(args);
  if (name == "disc.places") return places();
  if (name == "disc.backup") return backup_start(args);
  if (name == "disc.backupState") return backup_state();
  if (name == "disc.backupCancel") return backup_cancel();
  return error("unknown disc call");
}
