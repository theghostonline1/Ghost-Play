// IPTV for Ghost Play: M3U playlists, Xtream Codes accounts and Stalker (MAG) portals as channel,
// film and series lists, and XMLTV guides. Everything is held here, in native memory, and the
// interface pages through it, because real playlists and guides run to tens of megabytes.
// Service calls (gp_services.cpp): iptv.load, iptv.items, iptv.episodes, iptv.link, epg.load,
// epg.now, epg.guide.
#include "gp_iptv.h"
#include "gp_vfs.h"

#include <libxml/xmlreader.h>
#include <sys/stat.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

extern "C" {
#include "cJSON.h"
void gp_log(const char *fmt, ...);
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
std::string str(const cJSON *o, const char *key) {
  const cJSON *v = o ? cJSON_GetObjectItemCaseSensitive(o, key) : nullptr;
  if (cJSON_IsString(v)) return v->valuestring;
  if (cJSON_IsNumber(v)) {
    char b[32];
    snprintf(b, sizeof b, "%.0f", v->valuedouble);
    return b;
  }
  return "";
}
double num(const cJSON *o, const char *key, double fallback = 0) {
  const cJSON *v = o ? cJSON_GetObjectItemCaseSensitive(o, key) : nullptr;
  if (cJSON_IsNumber(v)) return v->valuedouble;
  if (cJSON_IsString(v) && *v->valuestring) return atof(v->valuestring);
  return fallback;
}
std::string error(const std::string &m) { return "{\"error\":" + quote(m) + "}"; }
std::string lower(std::string s) {
  for (char &c : s) c = static_cast<char>(tolower(static_cast<unsigned char>(c)));
  return s;
}

enum Kind { LIVE = 0, MOVIE = 1, SERIES = 2 };

struct Item {
  std::string name, logo, group, url, tvg, ua, referer;
  std::string catchup, catchup_source;  // M3U catch-up type and template
  int catchup_days = 0;
  std::string id, ext;                  // Xtream/Stalker ids, container extension
  std::string plot, rating, year;
};

struct Playlist {
  std::string kind, base, user, pass, mac, token, epg;
  std::vector<Item> items[3];
  std::vector<std::string> groups[3];
  time_t loaded = 0;
};

std::mutex g_lock;
std::map<std::string, std::shared_ptr<Playlist>> g_lists;

std::shared_ptr<Playlist> find_list(const std::string &id) {
  std::lock_guard<std::mutex> lock(g_lock);
  auto it = g_lists.find(id);
  return it == g_lists.end() ? nullptr : it->second;
}

bool fetch(const std::string &url, std::string &out, std::string &why, const std::vector<std::string> &headers = {}) {
  if (url.rfind("http", 0) != 0) return gp_vfs_read_all(url, out, 256u << 20, why);
  return gp_http_fetch(url, headers, nullptr, out, 256u << 20, why);
}

// --- M3U ------------------------------------------------------------------------------------

std::string attr(const std::string &line, const char *key) {
  const std::string k = std::string(key) + "=\"";
  size_t p = line.find(k);
  if (p == std::string::npos) return "";
  p += k.size();
  const size_t e = line.find('"', p);
  return e == std::string::npos ? "" : line.substr(p, e - p);
}

void add_group(Playlist &l, int kind, const std::string &group) {
  auto &g = l.groups[kind];
  if (std::find(g.begin(), g.end(), group) == g.end()) g.push_back(group);
}

// VOD entries in an M3U are told by their address (Xtream-style /movie/ and /series/ paths, or a
// file); group names are genres ("Movies" is often a group of live film channels).
int m3u_kind(const std::string &, const std::string &url) {
  std::string u = lower(url.substr(0, url.find('?')));
  if (u.find("/series/") != std::string::npos) return SERIES;
  if (u.find("/movie/") != std::string::npos) return MOVIE;
  static const char *const kFiles[] = {".mp4", ".mkv", ".avi", ".mov", ".m4v", ".wmv"};
  for (const char *ext : kFiles)
    if (u.size() > strlen(ext) && u.compare(u.size() - strlen(ext), strlen(ext), ext) == 0) return MOVIE;
  return LIVE;
}

void parse_m3u(const std::string &text, Playlist &l) {
  Item pending;
  bool have_info = false;
  std::string group_line;
  size_t start = 0, bad = 0;
  while (start < text.size()) {
    size_t end = text.find('\n', start);
    if (end == std::string::npos) end = text.size();
    std::string line = text.substr(start, end - start);
    start = end + 1;
    while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
    size_t lead = line.find_first_not_of(" \t\xEF\xBB\xBF");
    if (lead == std::string::npos) continue;
    line = line.substr(lead);
    if (line.rfind("#EXTM3U", 0) == 0) {
      std::string epg = attr(line, "url-tvg");
      if (epg.empty()) epg = attr(line, "x-tvg-url");
      if (!epg.empty()) l.epg = epg.substr(0, epg.find(','));
    } else if (line.rfind("#EXTINF", 0) == 0) {
      pending = Item();
      have_info = true;
      const size_t comma = [&] {  // the name follows the first comma outside quotes
        bool in = false;
        for (size_t i = 0; i < line.size(); i++) {
          if (line[i] == '"') in = !in;
          else if (line[i] == ',' && !in) return i;
        }
        return std::string::npos;
      }();
      pending.name = comma == std::string::npos ? "" : line.substr(comma + 1);
      if (pending.name.empty()) pending.name = attr(line, "tvg-name");
      pending.logo = attr(line, "tvg-logo");
      pending.group = attr(line, "group-title");
      pending.tvg = attr(line, "tvg-id");
      pending.catchup = attr(line, "catchup");
      if (pending.catchup.empty()) pending.catchup = attr(line, "catchup-type");
      pending.catchup_days = atoi(attr(line, "catchup-days").c_str());
      if (!pending.catchup_days) pending.catchup_days = atoi(attr(line, "timeshift").c_str());
      pending.catchup_source = attr(line, "catchup-source");
    } else if (line.rfind("#EXTGRP:", 0) == 0) {
      group_line = line.substr(8);
    } else if (line.rfind("#EXTVLCOPT:", 0) == 0) {
      const std::string opt = line.substr(11);
      if (opt.rfind("http-user-agent=", 0) == 0) pending.ua = opt.substr(16);
      else if (opt.rfind("http-referrer=", 0) == 0) pending.referer = opt.substr(14);
      else if (opt.rfind("http-referer=", 0) == 0) pending.referer = opt.substr(13);
    } else if (line[0] != '#') {
      if (!have_info) { pending = Item(); pending.name = line.substr(line.rfind('/') + 1); }
      std::string url = line;
      const size_t pipe = url.find('|');  // Kodi style: url|User-Agent=..&Referer=..
      if (pipe != std::string::npos) {
        const std::string opts = url.substr(pipe + 1);
        url = url.substr(0, pipe);
        size_t p = 0;
        while (p < opts.size()) {
          size_t amp = opts.find('&', p);
          if (amp == std::string::npos) amp = opts.size();
          const std::string kv = opts.substr(p, amp - p);
          const size_t eq = kv.find('=');
          if (eq != std::string::npos) {
            const std::string k = lower(kv.substr(0, eq));
            if (k == "user-agent") pending.ua = kv.substr(eq + 1);
            else if (k == "referer" || k == "referrer") pending.referer = kv.substr(eq + 1);
          }
          p = amp + 1;
        }
      }
      if (url.find("://") == std::string::npos) { bad++; have_info = false; continue; }
      pending.url = url;
      if (pending.group.empty()) pending.group = group_line.empty() ? "Channels" : group_line;
      if (pending.name.empty()) pending.name = "Channel";
      const int kind = m3u_kind(pending.group, url);
      add_group(l, kind, pending.group);
      l.items[kind].push_back(pending);
      have_info = false;
      group_line.clear();
    }
  }
  if (bad) gp_log("iptv: %zu entries without an address skipped", bad);
}

// --- Xtream ---------------------------------------------------------------------------------

std::string xtream_api(const Playlist &l, const std::string &action) {
  return l.base + "/player_api.php?username=" + l.user + "&password=" + l.pass + (action.empty() ? "" : "&action=" + action);
}

bool xtream_json(const Playlist &l, const std::string &action, cJSON *&out, std::string &why) {
  std::string body;
  if (!fetch(xtream_api(l, action), body, why)) return false;
  out = cJSON_Parse(body.c_str());
  if (!out) { why = "the server's answer could not be read"; return false; }
  return true;
}

bool load_xtream(Playlist &l, std::string &why) {
  cJSON *info = nullptr;
  if (!xtream_json(l, "", info, why)) return false;
  const cJSON *user = cJSON_GetObjectItemCaseSensitive(info, "user_info");
  const bool ok = user && num(user, "auth", 1) != 0 && str(user, "status") != "Disabled" && str(user, "status") != "Expired";
  const std::string status = str(user, "status");
  cJSON_Delete(info);
  if (!ok) { why = status.empty() ? "the server refused the user name or password" : "the account is " + lower(status); return false; }
  static const char *const kActions[3][2] = {{"get_live_categories", "get_live_streams"},
                                             {"get_vod_categories", "get_vod_streams"},
                                             {"get_series_categories", "get_series"}};
  for (int kind = 0; kind < 3; kind++) {
    cJSON *cats = nullptr, *streams = nullptr;
    std::map<std::string, std::string> names;
    if (xtream_json(l, kActions[kind][0], cats, why)) {
      for (const cJSON *c = cats->child; c; c = c->next) {
        names[str(c, "category_id")] = str(c, "category_name");
        add_group(l, kind, str(c, "category_name"));
      }
      cJSON_Delete(cats);
    }
    if (!xtream_json(l, kActions[kind][1], streams, why)) continue;
    for (const cJSON *s = streams->child; s; s = s->next) {
      Item item;
      item.name = str(s, "name");
      item.group = names.count(str(s, "category_id")) ? names[str(s, "category_id")] : "Other";
      if (kind == LIVE) {
        item.id = str(s, "stream_id");
        item.logo = str(s, "stream_icon");
        item.tvg = str(s, "epg_channel_id");
        item.url = l.base + "/live/" + l.user + "/" + l.pass + "/" + item.id + ".ts";
        if (num(s, "tv_archive") > 0) {
          item.catchup = "xc";
          item.catchup_days = static_cast<int>(num(s, "tv_archive_duration"));
        }
      } else if (kind == MOVIE) {
        item.id = str(s, "stream_id");
        item.logo = str(s, "stream_icon");
        item.ext = str(s, "container_extension");
        item.rating = str(s, "rating");
        item.url = l.base + "/movie/" + l.user + "/" + l.pass + "/" + item.id + "." + (item.ext.empty() ? "mp4" : item.ext);
      } else {
        item.id = str(s, "series_id");
        item.logo = str(s, "cover");
        item.plot = str(s, "plot");
        item.rating = str(s, "rating");
        item.year = str(s, "releaseDate").substr(0, 4);
      }
      if (std::find(l.groups[kind].begin(), l.groups[kind].end(), item.group) == l.groups[kind].end()) add_group(l, kind, item.group);
      l.items[kind].push_back(item);
    }
    cJSON_Delete(streams);
  }
  l.epg = l.base + "/xmltv.php?username=" + l.user + "&password=" + l.pass;
  return true;
}

// --- Stalker (MAG portals) ------------------------------------------------------------------

std::vector<std::string> stalker_headers(const Playlist &l) {
  std::vector<std::string> h = {
      "User-Agent: Mozilla/5.0 (QtEmbedded; U; Linux; C) AppleWebKit/533.3 (KHTML, like Gecko) MAG200 stbapp ver: 2 rev: 250 Safari/533.3",
      "X-User-Agent: Model: MAG250; Link: WiFi",
      "Cookie: mac=" + l.mac + "; stb_lang=en; timezone=Europe/London",
      "Referer: " + l.base + "/c/"};
  if (!l.token.empty()) h.push_back("Authorization: Bearer " + l.token);
  return h;
}

// The portal's reply (to be deleted by the caller) and its "js" member.
bool stalker_call(Playlist &l, const std::string &query, cJSON *&root, const cJSON *&js, std::string &why) {
  std::string body;
  if (!fetch(l.base + "/server/load.php?" + query + "&JsHttpRequest=1-xml", body, why, stalker_headers(l))) return false;
  root = cJSON_Parse(body.c_str());
  if (!root) { why = "the portal's answer could not be read"; return false; }
  js = cJSON_GetObjectItemCaseSensitive(root, "js");
  if (!js) { cJSON_Delete(root); root = nullptr; why = "the portal refused this MAC address"; return false; }
  return true;
}

bool load_stalker(Playlist &l, std::string &why) {
  // The portal address is either .../c/ or .../stalker_portal/c/; load.php sits beside c/.
  std::string base = l.base;
  if (base.size() > 3 && base.compare(base.size() - 3, 3, "/c/") == 0) base.resize(base.size() - 3);
  else if (base.size() > 2 && base.compare(base.size() - 2, 2, "/c") == 0) base.resize(base.size() - 2);
  l.base = base;
  cJSON *root = nullptr;
  const cJSON *js = nullptr;
  if (!stalker_call(l, "type=stb&action=handshake&token=", root, js, why)) return false;
  l.token = str(js, "token");
  cJSON_Delete(root);
  if (l.token.empty()) { why = "the portal gave no session"; return false; }
  if (stalker_call(l, "type=stb&action=get_profile", root, js, why)) cJSON_Delete(root);
  std::map<std::string, std::string> genres;
  if (stalker_call(l, "type=itv&action=get_genres", root, js, why)) {
    for (const cJSON *g = js->child; g; g = g->next) {
      genres[str(g, "id")] = str(g, "title");
      if (str(g, "id") != "*") add_group(l, LIVE, str(g, "title"));
    }
    cJSON_Delete(root);
  }
  if (!stalker_call(l, "type=itv&action=get_all_channels", root, js, why)) return false;
  const cJSON *data = cJSON_GetObjectItemCaseSensitive(js, "data");
  for (const cJSON *c = data ? data->child : nullptr; c; c = c->next) {
    Item item;
    item.name = str(c, "name");
    item.logo = str(c, "logo");
    item.group = genres.count(str(c, "tv_genre_id")) ? genres[str(c, "tv_genre_id")] : "Channels";
    item.id = str(c, "cmd");          // resolved to a link by iptv.link when played
    item.tvg = str(c, "xmltv_id");
    item.url = "stalker:" + item.id;
    if (num(c, "tv_archive") > 0) { item.catchup = "stalker"; item.catchup_days = static_cast<int>(num(c, "tv_archive_duration") / 24); }
    l.items[LIVE].push_back(item);
  }
  cJSON_Delete(root);
  return true;
}

// --- XMLTV ----------------------------------------------------------------------------------

struct Programme {
  int64_t start, stop;
  std::string title, desc;
};
struct Guide {
  std::unordered_map<std::string, std::vector<Programme>> by_channel;
  std::unordered_map<std::string, std::string> display_names;  // lower-case name -> channel id
  size_t programmes = 0;
};
std::map<std::string, std::shared_ptr<Guide>> g_guides;

// "20241030183000 +0100" -> seconds since the epoch
int64_t xmltv_time(const char *s) {
  if (!s || strlen(s) < 14) return 0;
  struct tm t {};
  sscanf(s, "%4d%2d%2d%2d%2d%2d", &t.tm_year, &t.tm_mon, &t.tm_mday, &t.tm_hour, &t.tm_min, &t.tm_sec);
  t.tm_year -= 1900;
  t.tm_mon -= 1;
  int64_t utc = timegm(&t);
  const char *z = strchr(s + 14, '+') ? strchr(s + 14, '+') : strchr(s + 14, '-');
  if (z && strlen(z) >= 5) {
    const int hh = (z[1] - '0') * 10 + (z[2] - '0'), mm = (z[3] - '0') * 10 + (z[4] - '0');
    utc -= (z[0] == '-' ? -1 : 1) * (hh * 3600 + mm * 60);
  }
  return utc;
}

std::string normalize(std::string name);

bool parse_xmltv(const std::string &path, Guide &g, std::string &why) {
  xmlTextReaderPtr r = xmlReaderForFile(path.c_str(), nullptr, XML_PARSE_NONET | XML_PARSE_NOERROR | XML_PARSE_NOWARNING | XML_PARSE_HUGE);
  if (!r) { why = "the guide could not be opened"; return false; }
  const int64_t now = time(nullptr), from = now - 12 * 3600, to = now + 4 * 86400;
  std::string channel_id;
  Programme current;
  bool in_programme = false;
  std::string *text_target = nullptr;
  while (xmlTextReaderRead(r) == 1) {
    const int type = xmlTextReaderNodeType(r);
    const char *name = reinterpret_cast<const char *>(xmlTextReaderConstLocalName(r));
    if (type == XML_READER_TYPE_ELEMENT) {
      if (!strcmp(name, "programme")) {
        xmlChar *ch = xmlTextReaderGetAttribute(r, BAD_CAST "channel");
        xmlChar *a = xmlTextReaderGetAttribute(r, BAD_CAST "start");
        xmlChar *b = xmlTextReaderGetAttribute(r, BAD_CAST "stop");
        current = Programme{xmltv_time(reinterpret_cast<char *>(a)), xmltv_time(reinterpret_cast<char *>(b)), "", ""};
        channel_id = ch ? reinterpret_cast<char *>(ch) : "";
        in_programme = current.stop >= from && current.start <= to && !channel_id.empty();
        xmlFree(ch);
        xmlFree(a);
        xmlFree(b);
      } else if (!strcmp(name, "channel")) {
        xmlChar *id = xmlTextReaderGetAttribute(r, BAD_CAST "id");
        channel_id = id ? reinterpret_cast<char *>(id) : "";
        xmlFree(id);
      } else if (!strcmp(name, "display-name") && !in_programme) {
        xmlChar *t = xmlTextReaderReadString(r);
        if (t && !channel_id.empty()) g.display_names.emplace(normalize(reinterpret_cast<char *>(t)), channel_id);
        xmlFree(t);
      } else if (in_programme && (!strcmp(name, "title") || !strcmp(name, "desc"))) {
        text_target = !strcmp(name, "title") ? &current.title : &current.desc;
        if (!text_target->empty()) text_target = nullptr;  // keep the first language
        if (text_target) {
          xmlChar *t = xmlTextReaderReadString(r);
          if (t) *text_target = reinterpret_cast<char *>(t);
          if (text_target == &current.desc && current.desc.size() > 300) current.desc.resize(300);
          xmlFree(t);
        }
      }
    } else if (type == XML_READER_TYPE_END_ELEMENT && !strcmp(name, "programme")) {
      if (in_programme) {
        g.by_channel[channel_id].push_back(std::move(current));
        g.programmes++;
      }
      in_programme = false;
    }
  }
  xmlFreeTextReader(r);
  for (auto &[id, list] : g.by_channel)
    std::sort(list.begin(), list.end(), [](const Programme &a, const Programme &b) { return a.start < b.start; });
  return true;
}

// "Channel 4 HD", "channel 4 (1080p)" and "Channel4.uk@HD" all become "channel4".
std::string normalize(std::string name) {
  name = lower(name);
  const size_t at = name.find('@');
  if (at != std::string::npos) name.resize(at);
  for (const char *tld : {".uk", ".us", ".de", ".fr", ".es", ".it", ".nl", ".ca", ".au", ".in"}) {
    const size_t n = strlen(tld);
    if (name.size() > n && name.compare(name.size() - n, n, tld) == 0) name.resize(name.size() - n);
  }
  const size_t paren = name.find('(');
  if (paren != std::string::npos && paren > 0) name.resize(paren);
  std::string out;
  for (char c : name) if (isalnum(static_cast<unsigned char>(c)) || c == '+') out += c;
  for (const char *tag : {"fhd", "uhd", "hd", "sd", "4k", "hevc"}) {
    const size_t n = strlen(tag);
    if (out.size() > n + 2 && out.compare(out.size() - n, n, tag) == 0) { out.resize(out.size() - n); break; }
  }
  return out;
}

std::shared_ptr<Guide> find_guide(const std::string &id) {
  std::lock_guard<std::mutex> lock(g_lock);
  auto it = g_guides.find(id);
  return it == g_guides.end() ? nullptr : it->second;
}

const std::vector<Programme> *programmes_for(const Guide &g, const std::string &tvg, const std::string &name) {
  auto it = g.by_channel.find(tvg);
  if (it != g.by_channel.end()) return &it->second;
  for (const std::string &key : {normalize(name), normalize(tvg)}) {
    if (key.empty()) continue;
    auto byname = g.display_names.find(key);
    if (byname == g.display_names.end()) continue;
    it = g.by_channel.find(byname->second);
    if (it != g.by_channel.end()) return &it->second;
  }
  return nullptr;
}

std::string programme_json(const Programme &p) {
  return "{\"title\":" + quote(p.title) + ",\"desc\":" + quote(p.desc) + ",\"start\":" + std::to_string(p.start) +
         ",\"stop\":" + std::to_string(p.stop) + "}";
}

std::string item_json(const Item &it, size_t index, int kind) {
  std::string out = "{\"i\":" + std::to_string(index) + ",\"kind\":" + quote(kind == LIVE ? "live" : kind == MOVIE ? "movie" : "series") +
                    ",\"name\":" + quote(it.name) + ",\"logo\":" + quote(it.logo) + ",\"group\":" + quote(it.group) +
                    ",\"url\":" + quote(it.url) + ",\"tvg\":" + quote(it.tvg);
  if (!it.ua.empty()) out += ",\"ua\":" + quote(it.ua);
  if (!it.referer.empty()) out += ",\"referer\":" + quote(it.referer);
  if (!it.catchup.empty()) out += ",\"catchup\":" + quote(it.catchup) + ",\"catchupDays\":" + std::to_string(it.catchup_days) +
                                  ",\"catchupSource\":" + quote(it.catchup_source);
  if (!it.id.empty()) out += ",\"id\":" + quote(it.id);
  if (!it.plot.empty()) out += ",\"plot\":" + quote(it.plot);
  if (!it.rating.empty()) out += ",\"rating\":" + quote(it.rating);
  if (!it.year.empty()) out += ",\"year\":" + quote(it.year);
  return out + "}";
}

} // namespace

// --- service calls --------------------------------------------------------------------------

std::string gp_iptv_call(const std::string &name, const cJSON *args) {
  const std::string id = str(args, "id");
  if (name == "iptv.load") {
    auto l = std::make_shared<Playlist>();
    l->kind = str(args, "kind");
    l->base = str(args, "url");
    while (!l->base.empty() && l->base.back() == '/' && l->kind != "m3u") l->base.pop_back();
    l->user = str(args, "user");
    l->pass = str(args, "pass");
    l->mac = str(args, "mac");
    std::string why;
    bool ok = false;
    if (l->kind == "xtream") ok = load_xtream(*l, why);
    else if (l->kind == "stalker") ok = load_stalker(*l, why);
    else {
      std::string text;
      ok = fetch(l->base, text, why);
      if (ok) {
        parse_m3u(text, *l);
        if (l->items[LIVE].empty() && l->items[MOVIE].empty() && l->items[SERIES].empty()) { ok = false; why = "that playlist has no channels"; }
      }
    }
    if (!ok) return error(why);
    l->loaded = time(nullptr);
    {
      std::lock_guard<std::mutex> lock(g_lock);
      g_lists[id] = l;
    }
    std::string out = "{\"epg\":" + quote(l->epg);
    static const char *const kNames[3] = {"live", "movie", "series"};
    for (int k = 0; k < 3; k++) {
      out += std::string(",\"") + kNames[k] + "\":{\"count\":" + std::to_string(l->items[k].size()) + ",\"groups\":[";
      for (size_t i = 0; i < l->groups[k].size(); i++) out += (i ? "," : "") + quote(l->groups[k][i]);
      out += "]}";
    }
    return out + "}";
  }
  if (name == "iptv.items") {
    auto l = find_list(id);
    if (!l) return error("load the playlist first");
    const std::string kind_name = str(args, "kind"), group = str(args, "group"), query = lower(str(args, "query"));
    const int kind = kind_name == "movie" ? MOVIE : kind_name == "series" ? SERIES : LIVE;
    const size_t offset = static_cast<size_t>(num(args, "offset", 0)), limit = static_cast<size_t>(num(args, "limit", 200));
    std::string out = "{\"items\":[";
    size_t total = 0, written = 0;
    for (size_t i = 0; i < l->items[kind].size(); i++) {
      const Item &it = l->items[kind][i];
      if (!group.empty() && it.group != group) continue;
      if (!query.empty() && lower(it.name).find(query) == std::string::npos) continue;
      if (total++ < offset || written >= limit) continue;
      out += (written++ ? "," : "") + item_json(it, i, kind);
    }
    return out + "],\"total\":" + std::to_string(total) + "}";
  }
  if (name == "iptv.episodes") {  // Xtream series
    auto l = find_list(id);
    if (!l || l->kind != "xtream") return error("not an Xtream account");
    cJSON *info = nullptr;
    std::string why;
    if (!xtream_json(*l, "get_series_info&series_id=" + str(args, "series"), info, why)) return error(why);
    std::string out = "{\"episodes\":[";
    bool first = true;
    const cJSON *seasons = cJSON_GetObjectItemCaseSensitive(info, "episodes");
    for (const cJSON *season = seasons ? seasons->child : nullptr; season; season = season->next) {
      for (const cJSON *e = season->child; e; e = e->next) {
        const cJSON *meta = cJSON_GetObjectItemCaseSensitive(e, "info");
        const std::string ext = str(e, "container_extension");
        const std::string url = l->base + "/series/" + l->user + "/" + l->pass + "/" + str(e, "id") + "." + (ext.empty() ? "mp4" : ext);
        out += (first ? "" : ",") + std::string("{\"season\":") + std::to_string(static_cast<int>(num(e, "season", atof(season->string)))) +
               ",\"episode\":" + std::to_string(static_cast<int>(num(e, "episode_num"))) + ",\"name\":" + quote(str(e, "title")) +
               ",\"url\":" + quote(url) + ",\"image\":" + quote(str(meta, "movie_image")) +
               ",\"plot\":" + quote(str(meta, "plot")) + ",\"duration\":" + std::to_string(static_cast<int>(num(meta, "duration_secs"))) + "}";
        first = false;
      }
    }
    cJSON_Delete(info);
    return out + "]}";
  }
  if (name == "iptv.link") {  // Stalker: a channel's cmd -> a playable address
    auto l = find_list(id);
    if (!l || l->kind != "stalker") return error("not a Stalker portal");
    std::string cmd = str(args, "cmd"), why;
    std::string q;
    for (unsigned char c : cmd) {
      if (isalnum(c) || strchr("-_.~", c)) q += static_cast<char>(c);
      else { char b[4]; snprintf(b, sizeof b, "%%%02X", c); q += b; }
    }
    cJSON *root = nullptr;
    const cJSON *js = nullptr;
    if (!stalker_call(*l, "type=itv&action=create_link&cmd=" + q, root, js, why)) return error(why);
    std::string url = str(js, "cmd");
    cJSON_Delete(root);
    const size_t sp = url.find(' ');  // "ffmpeg http://..." / "auto http://..."
    if (sp != std::string::npos && url.find("://") > sp) url = url.substr(sp + 1);
    return url.empty() ? error("the portal gave no address") : "{\"url\":" + quote(url) + "}";
  }
  if (name == "epg.load") {
    const std::string url = str(args, "url");
#ifdef GP_HARNESS
    std::string path = "/tmp/gp-epg-" + id + ".xml";
#else
    mkdir("/data/ghostplay/cache", 0777);
    std::string path = "/data/ghostplay/cache/epg-" + id + ".xml";
#endif
    std::string body, why;
    if (!fetch(url, body, why)) return error(why);
    FILE *f = fopen(path.c_str(), "wb");
    if (!f) return error("no room for the guide");
    fwrite(body.data(), 1, body.size(), f);
    fclose(f);
    body.clear();
    body.shrink_to_fit();
    auto g = std::make_shared<Guide>();
    if (!parse_xmltv(path, *g, why)) return error(why);
    remove(path.c_str());
    {
      std::lock_guard<std::mutex> lock(g_lock);
      g_guides[id] = g;
    }
    return "{\"channels\":" + std::to_string(g->by_channel.size()) + ",\"programmes\":" + std::to_string(g->programmes) + "}";
  }
  if (name == "epg.now" || name == "epg.guide") {
    auto g = find_guide(id);
    if (!g) return error("no guide");
    const int64_t now = time(nullptr);
    const int64_t from = static_cast<int64_t>(num(args, "from", static_cast<double>(now))), to = static_cast<int64_t>(num(args, "to", static_cast<double>(now + 3 * 3600)));
    const cJSON *channels = cJSON_GetObjectItemCaseSensitive(args, "channels");
    std::string out = "{\"channels\":[";
    bool first = true;
    for (const cJSON *c = channels ? channels->child : nullptr; c; c = c->next) {
      const auto *list = programmes_for(*g, str(c, "tvg"), str(c, "name"));
      out += (first ? "" : ",") + std::string("[");
      first = false;
      if (list) {
        bool any = false;
        int taken = 0;
        for (const Programme &p : *list) {
          if (p.stop <= (name == "epg.now" ? now : from) || p.start >= to) continue;
          out += (any ? "," : "") + programme_json(p);
          any = true;
          if (name == "epg.now" && ++taken == 2) break;  // now and next
        }
      }
      out += "]";
    }
    return out + "]}";
  }
  return error("unknown call " + name);
}
