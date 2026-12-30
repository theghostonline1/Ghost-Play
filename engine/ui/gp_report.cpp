// report.logs and the start line (gp_report.h).
#include "gp_report.h"
#include "gp_version.h"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

extern "C" {
#include "cJSON.h"
#include "eng_boot_log.h"
#include "gp_system.h"

// size must be set before the call; version is the firmware in BCD, 0x14230000 for 14.23.
struct SystemSwVersion {
  std::uint64_t size;
  char text[0x1c];
  std::uint32_t version;
};
int sceKernelGetSystemSwVersion(SystemSwVersion *version);
}

namespace {

#ifdef GP_HARNESS
const char *const kLog = "/tmp/ghostplay-harness/engine.log", *const kOldLog = "/tmp/ghostplay-harness/engine-old.log";
#else
const char *const kLog = "/data/ghostplay/engine.log", *const kOldLog = "/data/ghostplay/engine-old.log";
#endif
constexpr long kLogTail = 1024 * 1024;   // the interface cuts it to what a report holds
constexpr long kEnough = 192 * 1024;     // less than this in a new log: the old one's end comes first

std::string firmware() {
  SystemSwVersion v = {};
  v.size = sizeof v;
  if (sceKernelGetSystemSwVersion(&v) != 0 || !v.version) return "";
  char text[16];
  std::snprintf(text, sizeof text, "%x.%02x", v.version >> 24, (v.version >> 16) & 0xff);
  return text;
}

// The last `most` bytes of a file, from the start of a line; *cut says that there was more.
std::string tail(const char *path, long most, bool *cut = nullptr) {
  std::string out;
  FILE *f = std::fopen(path, "rb");
  if (!f) return out;
  long size = 0;
  if (std::fseek(f, 0, SEEK_END) == 0) size = std::ftell(f);
  const long from = size > most ? size - most : 0;
  if (size > 0 && std::fseek(f, from, SEEK_SET) == 0) {
    out.resize(static_cast<std::size_t>(size - from));
    out.resize(std::fread(&out[0], 1, out.size(), f));
  }
  std::fclose(f);
  if (cut) *cut = from > 0;
  if (from) {
    const auto line = out.find('\n');
    out.erase(0, line == std::string::npos ? out.size() : line + 1);
  }
  return out;
}

// The helper keeps its last lines and hands them over on one, separated by \x1f.
std::string helper_lines() {
  std::string reply(16 * 1024, '\0');
  if (gp_helper_ask("log\n", &reply[0], reply.size()) != 0) return "the helper doesn't answer on port 9089";
  reply.resize(std::strlen(reply.c_str()));
  if (reply.rfind("ok ", 0) != 0) return "an older helper is running, it keeps no log";
  reply.erase(0, 3);
  for (char &c : reply)
    if (c == '\x1f') c = '\n';
  return reply;
}

void add(cJSON *to, const char *key, const std::string &text) { cJSON_AddStringToObject(to, key, text.c_str()); }

} // namespace

extern "C" void gp_report_start(void) {
  const std::string fw = firmware();
  gp_log("ghostplay: start %s (build %s %s), firmware %s", GP_VERSION, __DATE__, __TIME__, fw.empty() ? "unknown" : fw.c_str());
}

std::string gp_report_logs() {
  eng_boot_log_flush();   // what is still queued belongs in it
  bool cut = false;
  std::string log = tail(kLog, kLogTail, &cut);
  if (log.size() < static_cast<std::size_t>(kEnough)) log = tail(kOldLog, kEnough) + log;
  cJSON *o = cJSON_CreateObject();
  add(o, "firmware", firmware());
  add(o, "log", log);
  cJSON_AddItemToObject(o, "cut", cJSON_CreateBool(cut));
  add(o, "helper", helper_lines());
  char *text = cJSON_PrintUnformatted(o);
  std::string out = text ? text : "{\"error\":\"no memory for the logs\"}";
  std::free(text);
  cJSON_Delete(o);
  return out;
}
