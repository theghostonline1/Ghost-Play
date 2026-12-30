// The service calls behind __ghost.start (gp_services.h).
#include "gp_services.h"
#include "gp_thumbs.h"
#include "gp_disc.h"
#include "gp_iptv.h"
#include "gp_report.h"
#include "gp_torrent.h"
#include "gp_vfs.h"

#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

extern "C" {
#include "cJSON.h"
}

namespace {

std::string quote(const std::string &in) {
  cJSON *s = cJSON_CreateString(in.c_str());
  char *text = cJSON_PrintUnformatted(s);
  std::string out = text ? text : "\"\"";
  free(text);
  cJSON_Delete(s);
  return out;
}

std::string str(const cJSON *args, const char *key) {
  const cJSON *v = args ? cJSON_GetObjectItemCaseSensitive(args, key) : nullptr;
  return cJSON_IsString(v) ? v->valuestring : "";
}

double num(const cJSON *args, const char *key, double fallback) {
  const cJSON *v = args ? cJSON_GetObjectItemCaseSensitive(args, key) : nullptr;
  return cJSON_IsNumber(v) ? v->valuedouble : fallback;
}

std::string error(const std::string &message) { return "{\"error\":" + quote(message) + "}"; }

std::string vfs_list(const cJSON *args) {
  std::vector<gp_vfs_entry> entries;
  std::string why;
  if (!gp_vfs_list(str(args, "url"), entries, why)) return error(why);
  std::string out = "{\"entries\":[";
  for (size_t i = 0; i < entries.size(); i++) {
    const gp_vfs_entry &e = entries[i];
    out += (i ? "," : "") + std::string("{\"name\":") + quote(e.name) + ",\"dir\":" + (e.dir ? "true" : "false") +
           ",\"size\":" + std::to_string(e.size) + ",\"mtime\":" + std::to_string(e.mtime) +
           (e.url.empty() ? "" : ",\"url\":" + quote(e.url)) + (e.mime.empty() ? "" : ",\"mime\":" + quote(e.mime)) + "}";
  }
  return out + "]}";
}

std::string vfs_text(const cJSON *args) {
  std::string body, why;
  if (!gp_vfs_read_all(str(args, "url"), body, static_cast<size_t>(num(args, "max", 8 << 20)), why)) return error(why);
  return "{\"text\":" + quote(body) + "}";
}

std::string http_fetch(const cJSON *args) {
  std::vector<std::string> headers;
  const cJSON *h = cJSON_GetObjectItemCaseSensitive(args, "headers");
  for (const cJSON *e = h ? h->child : nullptr; e; e = e->next)
    if (cJSON_IsString(e)) headers.push_back(std::string(e->string) + ": " + e->valuestring);
  const std::string body = str(args, "body");
  std::string out, why;
  long status = 0;
  const bool ok = gp_http_fetch(str(args, "url"), headers, body.empty() ? nullptr : &body, out,
                                static_cast<size_t>(num(args, "max", 32 << 20)), why, &status);
  if (!ok && !status) return error(why);
  return "{\"status\":" + std::to_string(status) + ",\"text\":" + quote(out) + "}";
}

// OpenSubtitles' file hash: the size plus every 64-bit word of the first and last 64 KiB, for
// subtitles that match this exact release (file.hash {url} -> {"hash","size"}).
std::string file_hash(const cJSON *args) {
  const std::string url = str(args, "url");
  char why[192] = {0};
  gp_vfs_file *f = nullptr;
  FILE *local = nullptr;
  int64_t size = -1;
  if (!url.empty() && url[0] == '/') {
    local = std::fopen(url.c_str(), "rb");
    if (local && std::fseek(local, 0, SEEK_END) == 0) size = std::ftell(local);
  } else if (gp_vfs_handles(url.c_str())) {
    f = gp_vfs_open(url.c_str(), why, sizeof why);
    if (f) size = gp_vfs_size(f);
  }
  if (size < 131072) {
    if (local) std::fclose(local);
    gp_vfs_close(f);
    return error(size < 0 ? "cannot read the file" : "too small to hash");
  }
  uint64_t hash = static_cast<uint64_t>(size);
  std::vector<unsigned char> buf(65536);
  for (const int64_t at : {static_cast<int64_t>(0), size - 65536}) {
    size_t got = 0;
    if (local) {
      std::fseek(local, at, SEEK_SET);
      got = std::fread(buf.data(), 1, buf.size(), local);
    } else {
      gp_vfs_seek(f, at, SEEK_SET);
      while (got < buf.size()) {
        const int64_t n = gp_vfs_read(f, buf.data() + got, buf.size() - got);
        if (n <= 0) break;
        got += static_cast<size_t>(n);
      }
    }
    for (size_t i = 0; i + 8 <= got; i += 8) {
      uint64_t v = 0;
      for (int b = 7; b >= 0; b--) v = (v << 8) | buf[i + b];
      hash += v;
    }
  }
  if (local) std::fclose(local);
  gp_vfs_close(f);
  char hex[24];
  std::snprintf(hex, sizeof hex, "%016llx", static_cast<unsigned long long>(hash));
  return "{\"hash\":\"" + std::string(hex) + "\",\"size\":" + std::to_string(size) + "}";
}

struct Service {
  const char *name;
  std::string (*run)(const cJSON *);
};

const Service kServices[] = {
    {"vfs.list", vfs_list},
    {"vfs.text", vfs_text},
    {"http.fetch", http_fetch},
    {"file.hash", file_hash},
    {"report.logs", [](const cJSON *) { return gp_report_logs(); }},
};

bool prefixed(const std::string &name, const char *prefix) { return name.rfind(prefix, 0) == 0; }

} // namespace

bool gp_service_known(const std::string &name) {
  if (prefixed(name, "iptv.") || prefixed(name, "epg.") || prefixed(name, "torrent.") || prefixed(name, "thumb.") ||
      prefixed(name, "disc.")) return true;
  for (const Service &s : kServices)
    if (name == s.name) return true;
  return false;
}

std::string gp_service_call(const std::string &name, const cJSON *args) {
  if (prefixed(name, "iptv.") || prefixed(name, "epg.")) return gp_iptv_call(name, args);
  if (prefixed(name, "torrent.")) return gp_torrent_call(name, args);
  if (prefixed(name, "thumb.")) return gp_thumbs_call(name, args);
  if (prefixed(name, "disc.")) return gp_disc_call(name, args);
  for (const Service &s : kServices)
    if (name == s.name) return s.run(args);
  return error("unknown service " + name);
}
