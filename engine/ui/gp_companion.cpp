// Ghost Play's companion server on the console, port 7961 (libmicrohttpd):
//  - the phone/PC page (gp_companion_page.h) once paired with the 4-digit code shown on the TV:
//    a remote, typing into the TV's keyboard, links and magnets to play, subtitles to add;
//  - a DLNA renderer (UPnP AV MediaRenderer): SSDP on UDP 1900 and AVTransport/RenderingControl/
//    ConnectionManager over SOAP, so phones and PCs can cast to Ghost Play.
// The interface collects what arrives with companion.poll (gp_bridge.cpp) and acts on it.
#include "gp_companion.h"

#include <microhttpd.h>

#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <unistd.h>

#include <atomic>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <deque>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include "er_scene.h"
#include "gp_companion_page.h"

extern "C" {
#include "cJSON.h"
#include "qrcodegen.h"
void gp_log(const char *fmt, ...);
}
std::string gp_bridge_state_copy();

namespace {

constexpr int kPort = 7961;

#ifdef GP_HARNESS
const char *const kDataDir = "/tmp/ghostplay-harness";
#else
const char *const kDataDir = "/data/ghostplay";
#endif

std::mutex g_lock;
std::deque<std::string> g_events;  // JSON objects for the interface
std::set<std::string> g_tokens;
std::string g_pin, g_uuid, g_ip, g_title;
std::mutex g_why_lock;  // its own: libmicrohttpd can log while a request handler holds g_lock
std::string g_why;      // why the server last failed to start
std::string g_qr_name;  // the QR code's image, and its pixels (publish_qr)
std::vector<uint32_t> g_qr_pixels;
MHD_Daemon *g_daemon = nullptr;
std::atomic<bool> g_ssdp_running{false};
int g_volume = 100;
bool g_muted = false;
std::string g_av_uri;

std::string quote(const std::string &in) {
  cJSON *s = cJSON_CreateString(in.c_str());
  char *text = cJSON_PrintUnformatted(s);
  std::string out = text ? text : "\"\"";
  free(text);
  cJSON_Delete(s);
  return out;
}

void push(const std::string &json) {
  std::lock_guard<std::mutex> lock(g_lock);
  if (g_events.size() < 64) g_events.push_back(json);
}

std::string random_hex(int bytes) {
  unsigned char b[32];
  arc4random_buf(b, bytes);
  static const char *d = "0123456789abcdef";
  std::string s;
  for (int i = 0; i < bytes; i++) { s += d[b[i] >> 4]; s += d[b[i] & 15]; }
  return s;
}

std::string local_ip() {
  const int fd = socket(AF_INET, SOCK_DGRAM, 0);
  sockaddr_in to{};
  to.sin_family = AF_INET;
  to.sin_port = htons(53);
  inet_pton(AF_INET, "1.1.1.1", &to.sin_addr);
  char ip[INET_ADDRSTRLEN] = "0.0.0.0";
  if (fd >= 0 && connect(fd, reinterpret_cast<sockaddr *>(&to), sizeof to) == 0) {
    sockaddr_in me{};
    socklen_t len = sizeof me;
    getsockname(fd, reinterpret_cast<sockaddr *>(&me), &len);
    inet_ntop(AF_INET, &me.sin_addr, ip, sizeof ip);
  }
  if (fd >= 0) close(fd);
  return ip;
}

// Tokens of paired phones survive restarts.
std::string tokens_file() { return std::string(kDataDir) + "/companion-tokens.txt"; }
void load_tokens() {
  FILE *f = fopen(tokens_file().c_str(), "r");
  if (!f) return;
  char line[64];
  while (fgets(line, sizeof line, f)) {
    std::string t = line;
    while (!t.empty() && (t.back() == '\n' || t.back() == '\r')) t.pop_back();
    if (t.size() == 32) g_tokens.insert(t);
  }
  fclose(f);
}
void save_tokens() {
  mkdir(kDataDir, 0777);
  FILE *f = fopen(tokens_file().c_str(), "w");
  if (!f) return;
  for (const std::string &t : g_tokens) fprintf(f, "%s\n", t.c_str());
  fclose(f);
}

std::string persistent_uuid() {
  const std::string path = std::string(kDataDir) + "/dlna-uuid.txt";
  char buf[64] = {0};
  if (FILE *f = fopen(path.c_str(), "r")) {
    if (fgets(buf, sizeof buf, f)) { fclose(f); std::string u = buf; while (!u.empty() && u.back() == '\n') u.pop_back(); if (u.size() == 36) return u; }
    else fclose(f);
  }
  std::string h = random_hex(16);
  std::string u = h.substr(0, 8) + "-" + h.substr(8, 4) + "-4" + h.substr(13, 3) + "-a" + h.substr(17, 3) + "-" + h.substr(20, 12);
  mkdir(kDataDir, 0777);
  if (FILE *f = fopen(path.c_str(), "w")) { fprintf(f, "%s\n", u.c_str()); fclose(f); }
  return u;
}

// --- the QR code, as a 24-bit BMP the interface's Image can show ------------------------------

// The QR code the TV shows, the page's address with the pairing code. It is registered with the
// renderer directly for <Image source={name}>, which needs neither HTTP nor the image loader (no BMP
// there, and no network stack is needed for something this close). A new code gets a new name, so
// no scaled copy of the old one can stay on screen; the old one only goes while the panel is hidden,
// which it is here: this runs when the server starts, on the interface's thread.
void publish_qr(const std::string &text) {
  uint8_t qr[qrcodegen_BUFFER_LEN_MAX], temp[qrcodegen_BUFFER_LEN_MAX];
  if (!qrcodegen_encodeText(text.c_str(), temp, qr, qrcodegen_Ecc_MEDIUM, qrcodegen_VERSION_MIN, qrcodegen_VERSION_MAX,
                            qrcodegen_Mask_AUTO, true))
    return;
  const int size = qrcodegen_getSize(qr), scale = 8, border = 4;
  const int w = (size + border * 2) * scale;
  std::vector<uint32_t> pixels(static_cast<size_t>(w) * w);
  for (int y = 0; y < w; y++) {
    for (int x = 0; x < w; x++) {
      const int mx = x / scale - border, my = y / scale - border;
      const bool dark = mx >= 0 && my >= 0 && mx < size && my < size && qrcodegen_getModule(qr, mx, my);
      pixels[static_cast<size_t>(y) * w + x] = dark ? 0xff101010u : 0xffffffffu;
    }
  }
  if (!g_qr_name.empty()) er_image_unload(g_qr_name.c_str());
  g_qr_pixels = std::move(pixels);  // the renderer reads these for as long as the name is registered
  g_qr_name = "companion-qr-" + g_pin;
  if (!er_image_load_argb(g_qr_name.c_str(), g_qr_pixels.data(), w, w, true)) g_qr_name.clear();
}

// --- DLNA renderer ----------------------------------------------------------------------------

const char *const kAvt = "urn:schemas-upnp-org:service:AVTransport:1";
const char *const kRc = "urn:schemas-upnp-org:service:RenderingControl:1";
const char *const kCm = "urn:schemas-upnp-org:service:ConnectionManager:1";
const char *const kRenderer = "urn:schemas-upnp-org:device:MediaRenderer:1";

std::string description() {
  auto service = [](const char *type, const char *id, const char *path) {
    return std::string("<service><serviceType>") + type + "</serviceType><serviceId>urn:upnp-org:serviceId:" + id +
           "</serviceId><SCPDURL>/dlna/" + path + ".xml</SCPDURL><controlURL>/dlna/" + path +
           "</controlURL><eventSubURL>/dlna/" + path + "/event</eventSubURL></service>";
  };
  return std::string("<?xml version=\"1.0\"?><root xmlns=\"urn:schemas-upnp-org:device-1-0\"><specVersion><major>1</major>"
                     "<minor>0</minor></specVersion><device><deviceType>") + kRenderer +
         "</deviceType><friendlyName>Ghost Play (PS5)</friendlyName><manufacturer>Ghost Play</manufacturer>"
         "<modelName>Ghost Play</modelName><modelNumber>1.0</modelNumber><UDN>uuid:" + g_uuid + "</UDN><serviceList>" +
         service(kAvt, "AVTransport", "avt") + service(kRc, "RenderingControl", "rc") + service(kCm, "ConnectionManager", "cm") +
         "</serviceList></device></root>";
}

// Service descriptions: the actions controllers look for, with the variables their arguments use.
std::string scpd(const char *which) {
  struct Arg { const char *name, *dir, *var; };
  struct Action { const char *name; std::initializer_list<Arg> args; };
  auto action = [](const Action &a) {
    std::string s = std::string("<action><name>") + a.name + "</name><argumentList>";
    for (const Arg &g : a.args)
      s += std::string("<argument><name>") + g.name + "</name><direction>" + g.dir + "</direction><relatedStateVariable>" + g.var +
           "</relatedStateVariable></argument>";
    return s + "</argumentList></action>";
  };
  auto var = [](const char *name, const char *type, bool events = false) {
    return std::string("<stateVariable sendEvents=\"") + (events ? "yes" : "no") + "\"><name>" + name + "</name><dataType>" + type +
           "</dataType></stateVariable>";
  };
  std::string actions, vars;
  if (!strcmp(which, "avt")) {
    const Arg id{"InstanceID", "in", "A_ARG_TYPE_InstanceID"};
    for (const Action &a : {
             Action{"SetAVTransportURI", {id, {"CurrentURI", "in", "AVTransportURI"}, {"CurrentURIMetaData", "in", "AVTransportURIMetaData"}}},
             Action{"Play", {id, {"Speed", "in", "TransportPlaySpeed"}}}, Action{"Pause", {id}}, Action{"Stop", {id}},
             Action{"Seek", {id, {"Unit", "in", "A_ARG_TYPE_SeekMode"}, {"Target", "in", "A_ARG_TYPE_SeekTarget"}}},
             Action{"GetTransportInfo", {id, {"CurrentTransportState", "out", "TransportState"},
                                         {"CurrentTransportStatus", "out", "TransportStatus"}, {"CurrentSpeed", "out", "TransportPlaySpeed"}}},
             Action{"GetPositionInfo", {id, {"Track", "out", "CurrentTrack"}, {"TrackDuration", "out", "CurrentTrackDuration"},
                                        {"TrackMetaData", "out", "CurrentTrackMetaData"}, {"TrackURI", "out", "CurrentTrackURI"},
                                        {"RelTime", "out", "RelativeTimePosition"}, {"AbsTime", "out", "AbsoluteTimePosition"},
                                        {"RelCount", "out", "RelativeCounterPosition"}, {"AbsCount", "out", "AbsoluteCounterPosition"}}},
             Action{"GetMediaInfo", {id, {"NrTracks", "out", "NumberOfTracks"}, {"MediaDuration", "out", "CurrentMediaDuration"},
                                     {"CurrentURI", "out", "AVTransportURI"}, {"CurrentURIMetaData", "out", "AVTransportURIMetaData"},
                                     {"NextURI", "out", "NextAVTransportURI"}, {"NextURIMetaData", "out", "NextAVTransportURIMetaData"},
                                     {"PlayMedium", "out", "PlaybackStorageMedium"}, {"RecordMedium", "out", "RecordStorageMedium"},
                                     {"WriteStatus", "out", "RecordMediumWriteStatus"}}}})
      actions += action(a);
    for (const char *s : {"AVTransportURI", "AVTransportURIMetaData", "TransportPlaySpeed", "A_ARG_TYPE_SeekMode", "A_ARG_TYPE_SeekTarget",
                          "TransportState", "TransportStatus", "CurrentTrackDuration", "CurrentTrackMetaData", "CurrentTrackURI",
                          "RelativeTimePosition", "AbsoluteTimePosition", "CurrentMediaDuration", "NextAVTransportURI",
                          "NextAVTransportURIMetaData", "PlaybackStorageMedium", "RecordStorageMedium", "RecordMediumWriteStatus"})
      vars += var(s, "string");
    vars += var("A_ARG_TYPE_InstanceID", "ui4") + var("CurrentTrack", "ui4") + var("NumberOfTracks", "ui4") +
            var("RelativeCounterPosition", "i4") + var("AbsoluteCounterPosition", "i4") + var("LastChange", "string", true);
  } else if (!strcmp(which, "rc")) {
    const Arg id{"InstanceID", "in", "A_ARG_TYPE_InstanceID"}, ch{"Channel", "in", "A_ARG_TYPE_Channel"};
    for (const Action &a : {Action{"GetVolume", {id, ch, {"CurrentVolume", "out", "Volume"}}},
                            Action{"SetVolume", {id, ch, {"DesiredVolume", "in", "Volume"}}},
                            Action{"GetMute", {id, ch, {"CurrentMute", "out", "Mute"}}},
                            Action{"SetMute", {id, ch, {"DesiredMute", "in", "Mute"}}}})
      actions += action(a);
    vars = var("A_ARG_TYPE_InstanceID", "ui4") + var("A_ARG_TYPE_Channel", "string") + var("Volume", "ui2") + var("Mute", "boolean") +
           var("LastChange", "string", true);
  } else {
    for (const Action &a : {Action{"GetProtocolInfo", {{"Source", "out", "SourceProtocolInfo"}, {"Sink", "out", "SinkProtocolInfo"}}},
                            Action{"GetCurrentConnectionIDs", {{"ConnectionIDs", "out", "CurrentConnectionIDs"}}}})
      actions += action(a);
    vars = var("SourceProtocolInfo", "string") + var("SinkProtocolInfo", "string") + var("CurrentConnectionIDs", "string");
  }
  return "<?xml version=\"1.0\"?><scpd xmlns=\"urn:schemas-upnp-org:service-1-0\"><specVersion><major>1</major><minor>0</minor>"
         "</specVersion><actionList>" + actions + "</actionList><serviceStateTable>" + vars + "</serviceStateTable></scpd>";
}

std::string xml_unescape(std::string s) {
  struct { const char *from, *to; } map[] = {{"&lt;", "<"}, {"&gt;", ">"}, {"&quot;", "\""}, {"&apos;", "'"}, {"&amp;", "&"}};
  for (auto &m : map)
    for (size_t p; (p = s.find(m.from)) != std::string::npos;) s.replace(p, strlen(m.from), m.to);
  return s;
}
std::string xml_escape(const std::string &s) {
  std::string out;
  for (char c : s) out += c == '<' ? "&lt;" : c == '>' ? "&gt;" : c == '&' ? "&amp;" : c == '"' ? "&quot;" : std::string(1, c);
  return out;
}
std::string tag(const std::string &xml, const char *name) {
  const std::string open = std::string("<") + name;
  size_t p = xml.find(open + ">");
  if (p == std::string::npos) p = xml.find(open + " ");
  if (p == std::string::npos) return "";
  p = xml.find('>', p) + 1;
  const size_t e = xml.find(std::string("</") + name, p);
  return e == std::string::npos ? "" : xml.substr(p, e - p);
}
std::string hms(double s) {
  const int t = s > 0 ? static_cast<int>(s) : 0;
  char b[16];
  snprintf(b, sizeof b, "%d:%02d:%02d", t / 3600, t / 60 % 60, t % 60);
  return b;
}
double parse_hms(const std::string &t) {
  int h = 0, m = 0;
  double s = 0;
  if (sscanf(t.c_str(), "%d:%d:%lf", &h, &m, &s) == 3) return h * 3600 + m * 60 + s;
  return atof(t.c_str());
}

std::string soap_reply(const char *service, const std::string &action, const std::string &args) {
  return std::string("<?xml version=\"1.0\"?><s:Envelope xmlns:s=\"http://schemas.xmlsoap.org/soap/envelope/\" "
                     "s:encodingStyle=\"http://schemas.xmlsoap.org/soap/encoding/\"><s:Body><u:") + action +
         "Response xmlns:u=\"" + service + "\">" + args + "</u:" + action + "Response></s:Body></s:Envelope>";
}

std::string soap(const std::string &which, const std::string &action, const std::string &body) {
  double position = 0, duration = 0;
  std::string state = "STOPPED";
  {
    cJSON *s = cJSON_Parse(gp_bridge_state_copy().c_str());
    if (s) {
      const cJSON *open = cJSON_GetObjectItemCaseSensitive(s, "open");
      const cJSON *st = cJSON_GetObjectItemCaseSensitive(s, "state");
      position = cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(s, "position"));
      duration = cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(s, "duration"));
      if (cJSON_IsTrue(open)) state = cJSON_IsString(st) && !strcmp(st->valuestring, "paused") ? "PAUSED_PLAYBACK" : "PLAYING";
      cJSON_Delete(s);
    }
  }
  if (position != position) position = 0;
  if (duration != duration) duration = 0;
  if (which == "avt") {
    if (action == "SetAVTransportURI") {
      g_av_uri = xml_unescape(tag(body, "CurrentURI"));
      const std::string meta = xml_unescape(tag(body, "CurrentURIMetaData"));
      std::string title = xml_unescape(tag(meta, "dc:title"));
      if (title.empty()) title = g_av_uri.substr(g_av_uri.rfind('/') + 1);
      push("{\"type\":\"open\",\"from\":\"dlna\",\"url\":" + quote(g_av_uri) + ",\"title\":" + quote(title) + "}");
      return soap_reply(kAvt, action, "");
    }
    if (action == "Play") { push("{\"type\":\"play\"}"); return soap_reply(kAvt, action, ""); }
    if (action == "Pause") { push("{\"type\":\"pause\"}"); return soap_reply(kAvt, action, ""); }
    if (action == "Stop") { push("{\"type\":\"stop\"}"); return soap_reply(kAvt, action, ""); }
    if (action == "Seek") {
      push("{\"type\":\"seek\",\"position\":" + std::to_string(parse_hms(tag(body, "Target"))) + "}");
      return soap_reply(kAvt, action, "");
    }
    if (action == "GetTransportInfo")
      return soap_reply(kAvt, action, "<CurrentTransportState>" + state +
                                          "</CurrentTransportState><CurrentTransportStatus>OK</CurrentTransportStatus><CurrentSpeed>1</CurrentSpeed>");
    if (action == "GetPositionInfo")
      return soap_reply(kAvt, action, "<Track>1</Track><TrackDuration>" + hms(duration) + "</TrackDuration><TrackMetaData></TrackMetaData>"
                                      "<TrackURI>" + xml_escape(g_av_uri) + "</TrackURI><RelTime>" + hms(position) + "</RelTime><AbsTime>" +
                                      hms(position) + "</AbsTime><RelCount>2147483647</RelCount><AbsCount>2147483647</AbsCount>");
    if (action == "GetMediaInfo")
      return soap_reply(kAvt, action, "<NrTracks>1</NrTracks><MediaDuration>" + hms(duration) + "</MediaDuration><CurrentURI>" +
                                      xml_escape(g_av_uri) + "</CurrentURI><CurrentURIMetaData></CurrentURIMetaData><NextURI></NextURI>"
                                      "<NextURIMetaData></NextURIMetaData><PlayMedium>NETWORK</PlayMedium><RecordMedium>NOT_IMPLEMENTED</RecordMedium>"
                                      "<WriteStatus>NOT_IMPLEMENTED</WriteStatus>");
  } else if (which == "rc") {
    if (action == "GetVolume") return soap_reply(kRc, action, "<CurrentVolume>" + std::to_string(g_volume) + "</CurrentVolume>");
    if (action == "SetVolume") { g_volume = atoi(tag(body, "DesiredVolume").c_str()); return soap_reply(kRc, action, ""); }
    if (action == "GetMute") return soap_reply(kRc, action, std::string("<CurrentMute>") + (g_muted ? "1" : "0") + "</CurrentMute>");
    if (action == "SetMute") { g_muted = tag(body, "DesiredMute") == "1"; return soap_reply(kRc, action, ""); }
  } else if (which == "cm") {
    if (action == "GetProtocolInfo")
      return soap_reply(kCm, action, "<Source></Source><Sink>http-get:*:video/*:*,http-get:*:audio/*:*,http-get:*:image/*:*,"
                                     "http-get:*:application/vnd.apple.mpegurl:*,http-get:*:*:*</Sink>");
    if (action == "GetCurrentConnectionIDs") return soap_reply(kCm, action, "<ConnectionIDs>0</ConnectionIDs>");
  }
  return "";
}

void ssdp_send(int fd, const sockaddr_in &to, const std::string &message) {
  sendto(fd, message.data(), message.size(), 0, reinterpret_cast<const sockaddr *>(&to), sizeof to);
}

std::string ssdp_targets_reply(const std::string &st, bool notify) {
  const std::string location = "http://" + g_ip + ":" + std::to_string(kPort) + "/dlna/desc.xml";
  const std::string usn = st == "uuid:" + g_uuid ? st : "uuid:" + g_uuid + "::" + st;
  if (notify)
    return "NOTIFY * HTTP/1.1\r\nHOST: 239.255.255.250:1900\r\nCACHE-CONTROL: max-age=1800\r\nLOCATION: " + location +
           "\r\nNT: " + st + "\r\nNTS: ssdp:alive\r\nSERVER: PlayStation/5 UPnP/1.0 GhostPlay/1.0\r\nUSN: " + usn + "\r\n\r\n";
  return "HTTP/1.1 200 OK\r\nCACHE-CONTROL: max-age=1800\r\nEXT:\r\nLOCATION: " + location +
         "\r\nSERVER: PlayStation/5 UPnP/1.0 GhostPlay/1.0\r\nST: " + st + "\r\nUSN: " + usn + "\r\n\r\n";
}

void ssdp_loop() {
  const int fd = socket(AF_INET, SOCK_DGRAM, 0);
  if (fd < 0) return;
  const int one = 1;
  setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
#ifdef SO_REUSEPORT
  setsockopt(fd, SOL_SOCKET, SO_REUSEPORT, &one, sizeof one);
#endif
  sockaddr_in any{};
  any.sin_family = AF_INET;
  any.sin_port = htons(1900);
  if (bind(fd, reinterpret_cast<sockaddr *>(&any), sizeof any) != 0) {
    gp_log("companion: SSDP port busy; casting needs it free");
    close(fd);
    return;
  }
  ip_mreq group{};
  inet_pton(AF_INET, "239.255.255.250", &group.imr_multiaddr);
  inet_pton(AF_INET, g_ip.c_str(), &group.imr_interface);
  setsockopt(fd, IPPROTO_IP, IP_ADD_MEMBERSHIP, &group, sizeof group);
  timeval tv{1, 0};
  setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
  sockaddr_in multicast{};
  multicast.sin_family = AF_INET;
  multicast.sin_port = htons(1900);
  inet_pton(AF_INET, "239.255.255.250", &multicast.sin_addr);
  const std::string targets[] = {"upnp:rootdevice", "uuid:" + g_uuid, kRenderer, kAvt, kRc, kCm};
  time_t next_notify = 0;
  char buf[2048];
  while (g_ssdp_running) {
    if (time(nullptr) >= next_notify) {
      for (const std::string &t : targets) ssdp_send(fd, multicast, ssdp_targets_reply(t, true));
      next_notify = time(nullptr) + 60;
    }
    sockaddr_in from{};
    socklen_t len = sizeof from;
    const ssize_t n = recvfrom(fd, buf, sizeof buf - 1, 0, reinterpret_cast<sockaddr *>(&from), &len);
    if (n <= 0) continue;
    buf[n] = 0;
    if (strncmp(buf, "M-SEARCH", 8)) continue;
    const char *st = strcasestr(buf, "\nST:");
    if (!st) continue;
    std::string want = st + 4;
    want = want.substr(0, want.find('\r'));
    while (!want.empty() && want[0] == ' ') want.erase(0, 1);
    for (const std::string &t : targets)
      if (want == "ssdp:all" || want == t) ssdp_send(fd, from, ssdp_targets_reply(t, false));
  }
  close(fd);
}

// --- HTTP -------------------------------------------------------------------------------------

struct Request {
  std::string body;
};

MHD_Result reply(MHD_Connection *c, int status, const std::string &body, const char *type, const char *extra_header = nullptr,
                 const char *extra_value = nullptr) {
  MHD_Response *r = MHD_create_response_from_buffer(body.size(), const_cast<char *>(body.data()), MHD_RESPMEM_MUST_COPY);
  MHD_add_response_header(r, "Content-Type", type);
  MHD_add_response_header(r, "Cache-Control", "no-store");
  if (extra_header) MHD_add_response_header(r, extra_header, extra_value);
  const MHD_Result result = MHD_queue_response(c, status, r);
  MHD_destroy_response(r);
  return result;
}

std::string json_field(const std::string &body, const char *key) {
  cJSON *j = cJSON_Parse(body.c_str());
  const cJSON *v = j ? cJSON_GetObjectItemCaseSensitive(j, key) : nullptr;
  std::string out = cJSON_IsString(v) ? v->valuestring : "";
  cJSON_Delete(j);
  return out;
}

bool authorized(MHD_Connection *c) {
  const char *t = MHD_lookup_connection_value(c, MHD_HEADER_KIND, "X-Ghost-Token");
  if (!t) t = MHD_lookup_connection_value(c, MHD_GET_ARGUMENT_KIND, "t");
  std::lock_guard<std::mutex> lock(g_lock);
  return t && g_tokens.count(t);
}

MHD_Result handle(void *, MHD_Connection *c, const char *url, const char *method, const char *, const char *upload,
                  size_t *upload_size, void **state) {
  if (!*state) {
    *state = new Request();
    return MHD_YES;
  }
  Request *req = static_cast<Request *>(*state);
  if (*upload_size) {
    if (req->body.size() + *upload_size <= (16u << 20)) req->body.append(upload, *upload_size);
    *upload_size = 0;
    return MHD_YES;
  }
  const std::string path = url, verb = method;
  const std::string &body = req->body;
  if (path == "/" && verb == "GET") return reply(c, 200, kCompanionPage, "text/html; charset=utf-8");
  if (path == "/api/pair" && verb == "POST") {
    std::lock_guard<std::mutex> lock(g_lock);
    if (json_field(body, "pin") != g_pin) return reply(c, 403, "{\"error\":\"wrong code\"}", "application/json");
    const std::string token = random_hex(16);
    g_tokens.insert(token);
    save_tokens();
    g_events.push_back("{\"type\":\"paired\"}");
    return reply(c, 200, "{\"token\":\"" + token + "\"}", "application/json");
  }
  // DLNA: description and service files are public, as the protocol expects.
  if (path == "/dlna/desc.xml") return reply(c, 200, description(), "text/xml; charset=\"utf-8\"");
  if (path == "/dlna/avt.xml" || path == "/dlna/rc.xml" || path == "/dlna/cm.xml")
    return reply(c, 200, scpd(path.substr(6, path.size() - 10).c_str()), "text/xml; charset=\"utf-8\"");
  if (path.rfind("/dlna/", 0) == 0 && path.size() > 6 && path.find("/event") != std::string::npos) {
    // Event subscriptions are accepted; Ghost Play does not send events (controllers poll).
    const std::string sid = "uuid:" + random_hex(8);
    return reply(c, 200, "", "text/plain", "SID", sid.c_str());
  }
  if ((path == "/dlna/avt" || path == "/dlna/rc" || path == "/dlna/cm") && verb == "POST") {
    const char *action = MHD_lookup_connection_value(c, MHD_HEADER_KIND, "SOAPACTION");
    std::string name = action ? action : "";
    name = name.substr(name.find('#') + 1);
    while (!name.empty() && name.back() == '"') name.pop_back();
    const std::string out = soap(path.substr(6), name, body);
    if (out.empty()) return reply(c, 500, "", "text/xml");
    return reply(c, 200, out, "text/xml; charset=\"utf-8\"");
  }
  if (path.rfind("/api/", 0) != 0) return reply(c, 404, "not found", "text/plain");
  if (!authorized(c)) return reply(c, 401, "{\"error\":\"pair first\"}", "application/json");
  if (path == "/api/state") {
    std::string title;
    {
      std::lock_guard<std::mutex> lock(g_lock);
      title = g_title;
    }
    cJSON *s = cJSON_Parse(gp_bridge_state_copy().c_str());
    std::string out = "{\"open\":false}";
    if (s) {
      const bool open = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(s, "open"));
      const cJSON *st = cJSON_GetObjectItemCaseSensitive(s, "state");
      char nums[96];
      snprintf(nums, sizeof nums, ",\"position\":%.1f,\"duration\":%.1f",
               cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(s, "position")),
               cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(s, "duration")));
      out = std::string("{\"open\":") + (open ? "true" : "false") + ",\"state\":" + quote(cJSON_IsString(st) ? st->valuestring : "") +
            ",\"title\":" + quote(title) + (open ? nums : "") + "}";
      cJSON_Delete(s);
    }
    return reply(c, 200, out, "application/json");
  }
  if (verb != "POST") return reply(c, 405, "{}", "application/json");
  if (path == "/api/key") push("{\"type\":\"key\",\"action\":" + quote(json_field(body, "action")) + "}");
  else if (path == "/api/text") push("{\"type\":\"text\",\"text\":" + quote(json_field(body, "text")) + "}");
  else if (path == "/api/open") push("{\"type\":\"open\",\"url\":" + quote(json_field(body, "url")) + "}");
  else if (path == "/api/sub") {
    const char *raw = MHD_lookup_connection_value(c, MHD_GET_ARGUMENT_KIND, "name");
    std::string name = raw ? raw : "subtitles.srt";
    for (char &ch : name) if (ch == '/' || ch == '\\' || ch == ':') ch = '_';
    const std::string dir = std::string(kDataDir) + "/subs";
    mkdir(kDataDir, 0777);
    mkdir(dir.c_str(), 0777);
    const std::string file = dir + "/" + name;
    FILE *f = fopen(file.c_str(), "wb");
    if (!f) return reply(c, 500, "{\"error\":\"no room\"}", "application/json");
    fwrite(body.data(), 1, body.size(), f);
    fclose(f);
    push("{\"type\":\"sub\",\"path\":" + quote(file) + ",\"name\":" + quote(name) + "}");
  } else {
    return reply(c, 404, "{}", "application/json");
  }
  return reply(c, 200, "{\"ok\":true}", "application/json");
}

void completed(void *, MHD_Connection *, void **state, MHD_RequestTerminationCode) {
  delete static_cast<Request *>(*state);
  *state = nullptr;
}

// libmicrohttpd's own words go to the engine log; the last ones say why a start failed.
void server_log(void *, const char *format, va_list args) {
  char line[256];
  vsnprintf(line, sizeof line, format, args);
  line[strcspn(line, "\n")] = 0;
  gp_log("companion: %s", line);
  std::lock_guard<std::mutex> lock(g_why_lock);
  g_why = line;
}

} // namespace

bool gp_companion_start() {
  if (g_daemon) return true;
  {
    std::lock_guard<std::mutex> lock(g_lock);
    load_tokens();
    char pin[8];
    snprintf(pin, sizeof pin, "%04u", arc4random_uniform(10000));
    g_pin = pin;
  }
  {
    std::lock_guard<std::mutex> lock(g_why_lock);
    g_why.clear();
  }
  g_ip = local_ip();
  g_uuid = persistent_uuid();
  g_daemon = MHD_start_daemon(MHD_USE_INTERNAL_POLLING_THREAD | MHD_USE_ERROR_LOG, kPort, nullptr, nullptr, &handle, nullptr,
                              MHD_OPTION_EXTERNAL_LOGGER, &server_log, nullptr,
                              MHD_OPTION_NOTIFY_COMPLETED, &completed, nullptr, MHD_OPTION_CONNECTION_TIMEOUT, 30u,
                              MHD_OPTION_THREAD_STACK_SIZE, static_cast<size_t>(256 * 1024), MHD_OPTION_END);
  if (!g_daemon) {
    gp_log("companion: no server on port %d", kPort);
    return false;
  }
  publish_qr("http://" + g_ip + ":" + std::to_string(kPort) + "/?pin=" + g_pin);
  g_ssdp_running = true;
  std::thread(ssdp_loop).detach();
  gp_log("companion: up on port %d%s", kPort, g_ip.empty() ? ", no address" : "");   // the address and the code stay out of the log
  return true;
}

void gp_companion_stop() {
  g_ssdp_running = false;
  if (g_daemon) MHD_stop_daemon(g_daemon);
  g_daemon = nullptr;
}

std::string gp_companion_info() {
  std::lock_guard<std::mutex> lock(g_lock);
  std::lock_guard<std::mutex> why_lock(g_why_lock);
  return std::string("{\"on\":") + (g_daemon ? "true" : "false") + ",\"url\":" + quote("http://" + g_ip + ":" + std::to_string(kPort)) +
         ",\"address\":" + quote(g_ip + ":" + std::to_string(kPort)) + ",\"pin\":" + quote(g_pin) +
         ",\"qr\":" + quote(g_qr_name) +
         ",\"paired\":" + std::to_string(g_tokens.size()) + ",\"error\":" + quote(g_daemon ? "" : g_why) + "}";
}

std::string gp_companion_poll() {
  std::lock_guard<std::mutex> lock(g_lock);
  std::string out = "[";
  for (size_t i = 0; i < g_events.size(); i++) out += (i ? "," : "") + g_events[i];
  g_events.clear();
  return out + "]";
}

void gp_companion_set_title(const std::string &title) {
  std::lock_guard<std::mutex> lock(g_lock);
  g_title = title;
}
