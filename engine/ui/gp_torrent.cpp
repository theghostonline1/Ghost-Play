// A streaming BitTorrent client for Ghost Play (gp_torrent.h).
//
// One session thread owns every socket: peer connections (TCP), the DHT (jech/dht, UDP) and the
// listening port. Tracker announces and web-seed fetches run on short-lived helper threads and
// hand their results back through the session's lock. The player's reads wait on a condition
// variable until the pieces they need arrive; the piece picker always works on the window just
// ahead of the last read, so playback starts as soon as the first pieces of the file arrive.
#include "gp_torrent.h"
#include "gp_vfs.h"

#include <curl/curl.h>
#include <dht/dht.h>
#include <openssl/sha.h>

#include <arpa/inet.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <condition_variable>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <deque>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <vector>

extern "C" {
#include "cJSON.h"
void gp_log(const char *fmt, ...);
}

extern "C" {
extern int gp_thread_stack_set;  // src/gp_system.c: __wrap_pthread_create
extern size_t gp_thread_stack_kb;
}

namespace {

constexpr int kBlock = 16 * 1024;
constexpr int kPipeline = 24;              // outstanding block requests per peer
constexpr int64_t kWindow = 48ll << 20;    // bytes ahead of the reader fetched first, in order
constexpr int kMaxHalfOpen = 16;

int64_t now_ms() {
  return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

std::string hex(const uint8_t *p, size_t n) {
  static const char *d = "0123456789abcdef";
  std::string s;
  for (size_t i = 0; i < n; i++) { s += d[p[i] >> 4]; s += d[p[i] & 15]; }
  return s;
}

std::string quote(const std::string &in) {
  cJSON *s = cJSON_CreateString(in.c_str());
  char *text = cJSON_PrintUnformatted(s);
  std::string out = text ? text : "\"\"";
  free(text);
  cJSON_Delete(s);
  return out;
}

// --- bencode --------------------------------------------------------------------------------

struct BNode {
  enum Type { INT, STR, LIST, DICT } type = INT;
  int64_t i = 0;
  std::string s;
  std::vector<BNode> list;
  std::vector<std::pair<std::string, BNode>> dict;
  size_t start = 0, end = 0;  // byte span in the source, for the info dictionary's hash
  const BNode *get(const char *key) const {
    for (const auto &kv : dict)
      if (kv.first == key) return &kv.second;
    return nullptr;
  }
  int64_t num(const char *key, int64_t fallback = 0) const {
    const BNode *n = get(key);
    return n && n->type == INT ? n->i : fallback;
  }
  std::string str(const char *key) const {
    const BNode *n = get(key);
    return n && n->type == STR ? n->s : "";
  }
};

bool bdecode(const std::string &d, size_t &p, BNode &out, int depth = 0) {
  if (p >= d.size() || depth > 64) return false;
  out.start = p;
  const char c = d[p];
  if (c == 'i') {
    const size_t e = d.find('e', p);
    if (e == std::string::npos) return false;
    out.type = BNode::INT;
    out.i = strtoll(d.c_str() + p + 1, nullptr, 10);
    p = e + 1;
  } else if (c == 'l' || c == 'd') {
    out.type = c == 'l' ? BNode::LIST : BNode::DICT;
    p++;
    while (p < d.size() && d[p] != 'e') {
      if (out.type == BNode::LIST) {
        out.list.emplace_back();
        if (!bdecode(d, p, out.list.back(), depth + 1)) return false;
      } else {
        BNode key;
        if (!bdecode(d, p, key, depth + 1) || key.type != BNode::STR) return false;
        out.dict.emplace_back(key.s, BNode());
        if (!bdecode(d, p, out.dict.back().second, depth + 1)) return false;
      }
    }
    if (p >= d.size()) return false;
    p++;
  } else if (c >= '0' && c <= '9') {
    const size_t colon = d.find(':', p);
    if (colon == std::string::npos) return false;
    const size_t len = strtoull(d.c_str() + p, nullptr, 10);
    if (colon + 1 + len > d.size()) return false;
    out.type = BNode::STR;
    out.s = d.substr(colon + 1, len);
    p = colon + 1 + len;
  } else {
    return false;
  }
  out.end = p;
  return true;
}

std::string bstr(const std::string &s) { return std::to_string(s.size()) + ":" + s; }
std::string bint(int64_t i) { return "i" + std::to_string(i) + "e"; }

// --- settings and storage -------------------------------------------------------------------

struct Settings {
  std::string dir =
#ifdef GP_HARNESS
      "/tmp/ghostplay-harness/torrents";
#else
      "/data/ghostplay/torrents";
#endif
  int64_t cache_bytes = 6ll << 30;
  bool seed = false;
  int max_peers = 60;
};

// The rolling cache: one file of fixed-size slots, each holding one verified piece.
struct Cache {
  int fd = -1;
  int64_t piece_len = 0;
  int slots = 0;
  std::vector<int> slot_of;   // piece -> slot, -1
  std::vector<int> piece_in;  // slot -> piece, -1
  std::string path;
  bool open(const std::string &p, int64_t plen, int npieces, int64_t capacity) {
    path = p;
    piece_len = plen;
    slots = static_cast<int>(std::max<int64_t>(8, std::min<int64_t>(npieces, capacity / plen)));
    slot_of.assign(npieces, -1);
    piece_in.assign(slots, -1);
    fd = ::open(p.c_str(), O_RDWR | O_CREAT, 0666);
    return fd >= 0;
  }
  ~Cache() {
    if (fd >= 0) close(fd);
  }
};

// --- the torrent ----------------------------------------------------------------------------

struct FileEntry {
  std::string path;
  int64_t offset = 0, length = 0;
};

struct Request {
  int piece, offset, length;
  int64_t sent;
};

struct Torrent;

struct Peer {
  int fd = -1;
  sockaddr_storage addr{};
  socklen_t addr_len = 0;
  std::string key;  // "ip:port"
  bool connected = false, handshaken = false, incoming = false;
  std::string in, out;
  bool peer_choking = true, am_interested = false, peer_interested = false, am_choking = true;
  std::vector<uint8_t> has;  // bitfield, unpacked
  bool has_all = false;
  int ut_metadata = 0, ut_pex = 0;
  int64_t metadata_size = 0;
  std::vector<Request> inflight;
  std::deque<Request> uploads;
  int64_t opened = 0, last_data = 0, last_sent = 0;
  int64_t bytes_in = 0;
  double rate = 0;  // bytes/s, smoothed
  int64_t rate_at = 0, rate_bytes = 0;
  Torrent *t = nullptr;
  bool dead = false;
};

struct Piece {  // a piece being fetched
  std::string data;
  std::vector<uint8_t> got;       // per block
  std::vector<int64_t> asked;     // per block: when last requested (0 never)
  int remaining = 0;
};

struct Torrent {
  uint8_t ih[20];
  std::string id, name, info;  // id = hex info hash, info = the raw info dictionary
  std::vector<std::string> trackers, webseeds;
  bool has_meta = false;
  std::string meta_buf;
  std::vector<uint8_t> meta_got;
  int64_t piece_len = 0, total = 0;
  int npieces = 0;
  std::string hashes;
  std::vector<FileEntry> files;
  std::vector<uint8_t> have;
  int have_count = 0;
  std::map<int, Piece> active;
  Cache cache;
  int selected = -1;                // file the player has open, -1 none
  int64_t head = 0;                 // torrent offset of the player's last read
  std::vector<std::unique_ptr<Peer>> peers;
  std::set<std::string> known, tried;
  std::deque<std::string> candidates;
  int64_t next_announce = 0, next_dht = 0, announce_interval = 1800;
  bool announcing = false, webseeding = false;
  std::atomic<int64_t> down{0}, up{0};
  double rate_down = 0, rate_up = 0;
  int64_t rate_at = 0, rate_mark_down = 0, rate_mark_up = 0;
  int readers = 0;
  bool removed = false;
  int64_t added_at = 0;
  std::string error;
};

uint8_t g_peer_id[20];
Settings g_settings;
std::mutex g_lock;
std::condition_variable g_arrived;   // a piece was verified, metadata arrived, or a torrent went away
std::map<std::string, std::shared_ptr<Torrent>> g_torrents;
std::thread g_thread;
bool g_started = false;
int g_listen = -1, g_dht = -1, g_port = 0;
int64_t g_dht_sleep_until = 0;

// --- helpers on a torrent -------------------------------------------------------------------

int piece_size(const Torrent &t, int p) {
  return static_cast<int>(p == t.npieces - 1 ? t.total - static_cast<int64_t>(p) * t.piece_len : t.piece_len);
}

bool set_info(Torrent &t, const std::string &info) {
  size_t pos = 0;
  BNode n;
  if (!bdecode(info, pos, n) || n.type != BNode::DICT) return false;
  t.info = info;
  t.name = n.str("name.utf-8").empty() ? n.str("name") : n.str("name.utf-8");
  t.piece_len = n.num("piece length");
  t.hashes = n.str("pieces");
  if (t.piece_len <= 0 || t.hashes.size() % 20) return false;
  t.files.clear();
  const BNode *files = n.get("files");
  int64_t offset = 0;
  if (files && files->type == BNode::LIST) {
    for (const BNode &f : files->list) {
      FileEntry e;
      const BNode *path = f.get("path.utf-8") ? f.get("path.utf-8") : f.get("path");
      e.path = t.name;
      for (const BNode &part : path ? path->list : std::vector<BNode>()) e.path += "/" + part.s;
      e.length = f.num("length");
      e.offset = offset;
      offset += e.length;
      t.files.push_back(e);
    }
  } else {
    t.files.push_back({t.name, 0, n.num("length")});
    offset = n.num("length");
  }
  t.total = offset;
  t.npieces = static_cast<int>(t.hashes.size() / 20);
  if (t.npieces != (t.total + t.piece_len - 1) / t.piece_len) return false;
  t.have.assign(t.npieces, 0);
  mkdir(g_settings.dir.c_str(), 0777);
  if (!t.cache.open(g_settings.dir + "/" + t.id + ".cache", t.piece_len, t.npieces, g_settings.cache_bytes)) {
    t.error = "no room for the torrent's cache";
    return false;
  }
  t.has_meta = true;
  return true;
}

// The pieces the player needs next: from the reader's piece to the end of the window, clipped to
// the selected file.
void wanted_range(const Torrent &t, int &first, int &last, int &prefetch_last) {
  int64_t lo = 0, hi = t.total;
  if (t.selected >= 0 && t.selected < static_cast<int>(t.files.size())) {
    lo = t.files[t.selected].offset;
    hi = lo + t.files[t.selected].length;
  }
  const int64_t from = std::max(lo, std::min(t.head, hi - 1));
  first = static_cast<int>(from / t.piece_len);
  last = static_cast<int>(std::min(hi - 1, from + kWindow) / t.piece_len);
  // Beyond the window, keep going through the file as far as the cache can hold.
  const int64_t room = static_cast<int64_t>(t.cache.slots - 4) * t.piece_len;
  prefetch_last = static_cast<int>(std::min(hi - 1, from + std::max(kWindow, room)) / t.piece_len);
}

// A slot for a new piece, evicting the piece least useful to the player.
int take_slot(Torrent &t, int piece) {
  for (int s = 0; s < t.cache.slots; s++)
    if (t.cache.piece_in[s] < 0) return s;
  const int reader = static_cast<int>(t.head / t.piece_len);
  int victim = -1;
  int64_t worst = -1;
  for (int s = 0; s < t.cache.slots; s++) {
    const int p = t.cache.piece_in[s];
    // Behind the reader is cheapest to lose (a little kept for small seeks back), then far ahead.
    int64_t cost = p < reader - 4 ? (1ll << 40) + (reader - p) : p > reader + 4 ? p - reader : -1;
    if (p == piece) cost = -1;
    if (cost > worst) { worst = cost; victim = s; }
  }
  if (victim < 0) return -1;
  const int old = t.cache.piece_in[victim];
  t.cache.slot_of[old] = -1;
  t.have[old] = 0;
  t.have_count--;
  return victim;
}

bool verify_and_store(Torrent &t, int piece, const std::string &data) {
  uint8_t digest[20];
  SHA1(reinterpret_cast<const uint8_t *>(data.data()), data.size(), digest);
  if (memcmp(digest, t.hashes.data() + piece * 20, 20) != 0) return false;
  const int slot = take_slot(t, piece);
  if (slot < 0) return false;
  if (pwrite(t.cache.fd, data.data(), data.size(), static_cast<off_t>(slot) * t.piece_len) != static_cast<ssize_t>(data.size()))
    return false;
  t.cache.slot_of[piece] = slot;
  t.cache.piece_in[slot] = piece;
  t.have[piece] = 1;
  t.have_count++;
  return true;
}

// --- peer messages --------------------------------------------------------------------------

void put32(std::string &s, uint32_t v) {
  const uint32_t n = htonl(v);
  s.append(reinterpret_cast<const char *>(&n), 4);
}
uint32_t get32(const char *p) {
  uint32_t n;
  memcpy(&n, p, 4);
  return ntohl(n);
}

void send_msg(Peer &p, uint8_t id, const std::string &payload = "") {
  put32(p.out, static_cast<uint32_t>(payload.size() + 1));
  p.out += static_cast<char>(id);
  p.out += payload;
}

void send_extended(Peer &p, uint8_t ext, const std::string &payload) {
  send_msg(p, 20, std::string(1, static_cast<char>(ext)) + payload);
}

void send_handshake(Peer &p, const Torrent &t) {
  p.out += static_cast<char>(19);
  p.out += "BitTorrent protocol";
  char reserved[8] = {0, 0, 0, 0, 0, 0x10, 0, 0};  // extension protocol
  p.out.append(reserved, 8);
  p.out.append(reinterpret_cast<const char *>(t.ih), 20);
  p.out.append(reinterpret_cast<const char *>(g_peer_id), 20);
  // Our extended handshake right after: ut_metadata 1, ut_pex 2.
  std::string ext = "d1:md11:ut_metadatai1e6:ut_pexi2ee";
  if (t.has_meta) ext += "13:metadata_size" + bint(static_cast<int64_t>(t.info.size()));
  ext += "1:p" + bint(g_port) + "1:v" + bstr("Ghost Play 1.0") + "e";
  send_extended(p, 0, ext);
  if (t.has_meta && t.have_count) {
    std::string bits((t.npieces + 7) / 8, '\0');
    for (int i = 0; i < t.npieces; i++)
      if (t.have[i]) bits[i / 8] |= static_cast<char>(0x80 >> (i % 8));
    send_msg(p, 5, bits);
  }
}

void add_candidate(Torrent &t, const std::string &key) {
  if (t.known.insert(key).second) t.candidates.push_back(key);
}

void add_compact_peers(Torrent &t, const std::string &compact) {
  for (size_t i = 0; i + 6 <= compact.size(); i += 6) {
    const uint8_t *b = reinterpret_cast<const uint8_t *>(compact.data() + i);
    const int port = (b[4] << 8) | b[5];
    if (!port) continue;
    char key[32];
    snprintf(key, sizeof key, "%u.%u.%u.%u:%d", b[0], b[1], b[2], b[3], port);
    add_candidate(t, key);
  }
}

void request_metadata(Peer &p, Torrent &t) {
  if (t.has_meta || !p.ut_metadata || p.metadata_size <= 0 || p.metadata_size > (32 << 20)) return;
  if (t.meta_buf.size() != static_cast<size_t>(p.metadata_size)) {
    t.meta_buf.assign(static_cast<size_t>(p.metadata_size), '\0');
    t.meta_got.assign((p.metadata_size + kBlock - 1) / kBlock, 0);
  }
  for (size_t i = 0; i < t.meta_got.size(); i++)
    if (!t.meta_got[i]) send_extended(p, static_cast<uint8_t>(p.ut_metadata), "d8:msg_typei0e5:piecei" + std::to_string(i) + "ee");
}

void on_extended(Peer &p, Torrent &t, uint8_t ext, const std::string &payload) {
  size_t pos = 0;
  BNode n;
  if (!bdecode(payload, pos, n) || n.type != BNode::DICT) return;
  if (ext == 0) {
    if (const BNode *m = n.get("m")) {
      p.ut_metadata = static_cast<int>(m->num("ut_metadata"));
      p.ut_pex = static_cast<int>(m->num("ut_pex"));
    }
    p.metadata_size = n.num("metadata_size");
    request_metadata(p, t);
  } else if (ext == 1) {  // ut_metadata, our id
    const int64_t type = n.num("msg_type"), piece = n.num("piece", -1);
    if (type != 1 || t.has_meta || piece < 0 || piece >= static_cast<int64_t>(t.meta_got.size())) return;
    const std::string data = payload.substr(pos);
    const size_t at = static_cast<size_t>(piece) * kBlock;
    if (at + data.size() > t.meta_buf.size()) return;
    memcpy(&t.meta_buf[at], data.data(), data.size());
    t.meta_got[piece] = 1;
    if (std::find(t.meta_got.begin(), t.meta_got.end(), 0) != t.meta_got.end()) return;
    uint8_t digest[20];
    SHA1(reinterpret_cast<const uint8_t *>(t.meta_buf.data()), t.meta_buf.size(), digest);
    if (memcmp(digest, t.ih, 20) == 0 && set_info(t, t.meta_buf)) {
      gp_log("torrent: %s metadata from peers (%zu files, %d pieces)", t.name.c_str(), t.files.size(), t.npieces);
      g_arrived.notify_all();
    } else {
      std::fill(t.meta_got.begin(), t.meta_got.end(), 0);
    }
  } else if (ext == 2) {  // ut_pex
    add_compact_peers(t, n.str("added"));
  }
}

void on_piece_block(Peer &p, Torrent &t, int piece, int offset, const char *data, int len) {
  p.inflight.erase(std::remove_if(p.inflight.begin(), p.inflight.end(),
                                  [&](const Request &r) { return r.piece == piece && r.offset == offset; }),
                   p.inflight.end());
  t.down += len;
  auto it = t.active.find(piece);
  if (it == t.active.end() || t.have[piece]) return;
  Piece &pc = it->second;
  const int block = offset / kBlock;
  if (block >= static_cast<int>(pc.got.size()) || pc.got[block] || offset + len > static_cast<int>(pc.data.size())) return;
  memcpy(&pc.data[offset], data, len);
  pc.got[block] = 1;
  if (--pc.remaining > 0) return;
  if (verify_and_store(t, piece, pc.data)) {
    for (auto &other : t.peers)
      if (other->handshaken) {
        std::string idx;
        put32(idx, static_cast<uint32_t>(piece));
        send_msg(*other, 4, idx);  // have
      }
    g_arrived.notify_all();
  } else {
    gp_log("torrent: piece %d failed its hash", piece);
  }
  t.active.erase(piece);
}

// Parses whatever complete messages the peer has sent. Returns false to drop the peer.
bool on_input(Peer &p) {
  Torrent &t = *p.t;
  if (!p.handshaken) {
    if (p.in.size() < 68) return true;
    if (p.in[0] != 19 || p.in.compare(1, 19, "BitTorrent protocol") != 0) return false;
    if (p.incoming) {  // which torrent: answer only for one we have
      std::string hash = p.in.substr(28, 20);
      if (memcmp(hash.data(), t.ih, 20) != 0) return false;
      send_handshake(p, t);
    } else if (memcmp(p.in.data() + 28, t.ih, 20) != 0) {
      return false;
    }
    p.in.erase(0, 68);
    p.handshaken = true;
    p.has.assign(std::max(t.npieces, 1), 0);
  }
  while (p.in.size() >= 4) {
    const uint32_t len = get32(p.in.data());
    if (len > (1u << 21) + 64) return false;
    if (p.in.size() < 4 + len) break;
    if (len == 0) { p.in.erase(0, 4); continue; }  // keep-alive
    const uint8_t id = static_cast<uint8_t>(p.in[4]);
    const char *body = p.in.data() + 5;
    const int blen = static_cast<int>(len) - 1;
    switch (id) {
      case 0: p.peer_choking = true; p.inflight.clear(); break;
      case 1: p.peer_choking = false; break;
      case 2: p.peer_interested = true; break;
      case 3: p.peer_interested = false; break;
      case 4:
        if (blen >= 4) {
          const uint32_t i = get32(body);
          if (i < p.has.size()) p.has[i] = 1;
        }
        break;
      case 5:
        if (t.has_meta) {
          p.has.assign(t.npieces, 0);
          for (int i = 0; i < t.npieces && i / 8 < blen; i++) p.has[i] = (body[i / 8] >> (7 - i % 8)) & 1;
        }
        break;
      case 6:  // request
        if (blen >= 12 && !p.am_choking && p.uploads.size() < 64) {
          Request r{static_cast<int>(get32(body)), static_cast<int>(get32(body + 4)), static_cast<int>(get32(body + 8)), 0};
          if (r.length <= kBlock * 2 && r.piece < t.npieces && t.have[r.piece]) p.uploads.push_back(r);
        }
        break;
      case 7:
        if (blen >= 8) on_piece_block(p, t, static_cast<int>(get32(body)), static_cast<int>(get32(body + 4)), body + 8, blen - 8);
        break;
      case 14: p.has_all = true; break;   // have all (fast extension)
      case 20:
        if (blen >= 1) on_extended(p, t, static_cast<uint8_t>(body[0]), std::string(body + 1, blen - 1));
        break;
      default: break;
    }
    p.in.erase(0, 4 + len);
  }
  return true;
}

bool peer_has(const Peer &p, int piece) { return p.has_all || (piece < static_cast<int>(p.has.size()) && p.has[piece]); }

// Fills the peer's request pipeline: pieces in the window in order (the first ones may be asked
// of a second peer when slow), then the rest of the file in order.
void schedule(Peer &p, Torrent &t, int64_t now) {
  if (!t.has_meta || !p.handshaken) return;
  int first, last, prefetch;
  wanted_range(t, first, last, prefetch);
  bool interesting = false;
  for (int i = first; i <= prefetch && !interesting; i++) interesting = !t.have[i] && peer_has(p, i);
  if (interesting != p.am_interested) {
    p.am_interested = interesting;
    send_msg(p, interesting ? 2 : 3);
  }
  if (p.peer_choking || !interesting) return;
  for (int i = first; i <= prefetch && static_cast<int>(p.inflight.size()) < kPipeline; i++) {
    if (t.have[i] || !peer_has(p, i)) continue;
    // Don't start more than a few pieces beyond the window at once.
    if (i > last && t.active.size() > 24 && !t.active.count(i)) break;
    if (t.cache.slot_of.size() && static_cast<int>(t.active.size()) >= t.cache.slots / 2 && !t.active.count(i)) break;
    auto claimed = t.active.find(i);
    if (claimed != t.active.end() && claimed->second.got.empty() && claimed->second.remaining == (1 << 30)) continue;  // a web seed has it
    Piece &pc = t.active[i];
    if (pc.got.empty()) {
      const int size = piece_size(t, i);
      pc.data.assign(size, '\0');
      pc.got.assign((size + kBlock - 1) / kBlock, 0);
      pc.asked.assign(pc.got.size(), 0);
      pc.remaining = static_cast<int>(pc.got.size());
    }
    const bool urgent = i <= first + 1;
    for (size_t b = 0; b < pc.got.size() && static_cast<int>(p.inflight.size()) < kPipeline; b++) {
      if (pc.got[b]) continue;
      const bool mine = std::any_of(p.inflight.begin(), p.inflight.end(),
                                    [&](const Request &r) { return r.piece == i && r.offset == static_cast<int>(b) * kBlock; });
      if (mine) continue;
      // Asked of someone else: only again when it is late (urgent pieces after 1.5 s, others 15 s).
      if (pc.asked[b] && now - pc.asked[b] < (urgent ? 1500 : 15000)) continue;
      const int offset = static_cast<int>(b) * kBlock;
      const int length = std::min(kBlock, static_cast<int>(pc.data.size()) - offset);
      std::string req;
      put32(req, static_cast<uint32_t>(i));
      put32(req, static_cast<uint32_t>(offset));
      put32(req, static_cast<uint32_t>(length));
      send_msg(p, 6, req);
      p.inflight.push_back({i, offset, length, now});
      pc.asked[b] = now;
    }
  }
}

void serve_uploads(Peer &p, Torrent &t) {
  while (!p.uploads.empty() && p.out.size() < (256u << 10)) {
    const Request r = p.uploads.front();
    p.uploads.pop_front();
    const int slot = t.cache.slot_of[r.piece];
    if (slot < 0 || r.offset + r.length > piece_size(t, r.piece)) continue;
    std::string block(r.length, '\0');
    if (pread(t.cache.fd, &block[0], r.length, static_cast<off_t>(slot) * t.piece_len + r.offset) != r.length) continue;
    std::string payload;
    put32(payload, static_cast<uint32_t>(r.piece));
    put32(payload, static_cast<uint32_t>(r.offset));
    send_msg(p, 7, payload + block);
    t.up += r.length;
  }
}

// --- sockets --------------------------------------------------------------------------------

bool parse_hostport(const std::string &key, sockaddr_storage &ss, socklen_t &len) {
  const size_t colon = key.rfind(':');
  if (colon == std::string::npos) return false;
  sockaddr_in *sin = reinterpret_cast<sockaddr_in *>(&ss);
  memset(&ss, 0, sizeof ss);
  sin->sin_family = AF_INET;
  sin->sin_port = htons(static_cast<uint16_t>(atoi(key.c_str() + colon + 1)));
  if (inet_pton(AF_INET, key.substr(0, colon).c_str(), &sin->sin_addr) != 1) return false;
  len = sizeof(sockaddr_in);
  return true;
}

void set_nonblocking(int fd) { fcntl(fd, F_SETFL, fcntl(fd, F_GETFL, 0) | O_NONBLOCK); }

void connect_peer(Torrent &t, const std::string &key) {
  auto p = std::make_unique<Peer>();
  if (!parse_hostport(key, p->addr, p->addr_len)) return;
  p->fd = socket(AF_INET, SOCK_STREAM, 0);
  if (p->fd < 0) return;
  set_nonblocking(p->fd);
  const int one = 1;
  setsockopt(p->fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);
  if (connect(p->fd, reinterpret_cast<sockaddr *>(&p->addr), p->addr_len) != 0 && errno != EINPROGRESS) {
    close(p->fd);
    return;
  }
  p->key = key;
  p->t = &t;
  p->opened = p->last_data = now_ms();
  send_handshake(*p, t);
  t.peers.push_back(std::move(p));
}

void drop_peer(Torrent &t, Peer &p) {
  if (p.fd >= 0) close(p.fd);
  p.fd = -1;
  p.dead = true;
  for (const Request &r : p.inflight) {  // free its blocks for others at once
    auto it = t.active.find(r.piece);
    if (it != t.active.end() && r.offset / kBlock < static_cast<int>(it->second.asked.size())) it->second.asked[r.offset / kBlock] = 0;
  }
  p.inflight.clear();
}

// --- trackers -------------------------------------------------------------------------------

std::string url_bytes(const uint8_t *p, size_t n) {
  std::string s;
  char b[4];
  for (size_t i = 0; i < n; i++) {
    if (isalnum(p[i]) || strchr("-_.~", p[i])) s += static_cast<char>(p[i]);
    else { snprintf(b, sizeof b, "%%%02X", p[i]); s += b; }
  }
  return s;
}

std::string announce_http(const std::string &url, const uint8_t *ih, int64_t left, int &interval) {
  std::string full = url + (url.find('?') == std::string::npos ? "?" : "&") + "info_hash=" + url_bytes(ih, 20) +
                     "&peer_id=" + url_bytes(g_peer_id, 20) + "&port=" + std::to_string(g_port ? g_port : 6881) +
                     "&uploaded=0&downloaded=0&left=" + std::to_string(left) + "&compact=1&numwant=100&event=started";
  std::string body, why;
  if (!gp_http_fetch(full, {}, nullptr, body, 2u << 20, why)) return "";
  size_t pos = 0;
  BNode n;
  if (!bdecode(body, pos, n) || n.type != BNode::DICT) return "";
  interval = static_cast<int>(n.num("interval", 1800));
  const BNode *peers = n.get("peers");
  if (peers && peers->type == BNode::STR) return peers->s;
  std::string compact;
  for (const BNode &p : peers && peers->type == BNode::LIST ? peers->list : std::vector<BNode>()) {
    in_addr a{};
    if (inet_pton(AF_INET, p.str("ip").c_str(), &a) != 1) continue;
    const uint16_t port = htons(static_cast<uint16_t>(p.num("port")));
    compact.append(reinterpret_cast<const char *>(&a), 4);
    compact.append(reinterpret_cast<const char *>(&port), 2);
  }
  return compact;
}

std::string announce_udp(const std::string &url, const uint8_t *ih, int64_t left, int &interval) {
  // udp://host:port[/announce]
  std::string hostport = url.substr(6);
  hostport = hostport.substr(0, hostport.find('/'));
  const size_t colon = hostport.rfind(':');
  if (colon == std::string::npos) return "";
  addrinfo hints{}, *res = nullptr;
  hints.ai_family = AF_INET;
  hints.ai_socktype = SOCK_DGRAM;
  if (getaddrinfo(hostport.substr(0, colon).c_str(), hostport.substr(colon + 1).c_str(), &hints, &res) != 0 || !res) return "";
  const int fd = socket(AF_INET, SOCK_DGRAM, 0);
  std::string out;
  if (fd >= 0) {
    timeval tv{4, 0};
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    auto exchange = [&](const std::string &msg, uint8_t *reply, size_t cap) -> ssize_t {
      for (int attempt = 0; attempt < 2; attempt++) {
        sendto(fd, msg.data(), msg.size(), 0, res->ai_addr, res->ai_addrlen);
        const ssize_t n = recv(fd, reply, cap, 0);
        if (n > 0) return n;
      }
      return -1;
    };
    uint32_t tid;
    arc4random_buf(&tid, sizeof tid);
    std::string msg;
    put32(msg, 0x417);
    put32(msg, 0x27101980);
    put32(msg, 0);
    msg.append(reinterpret_cast<const char *>(&tid), 4);
    uint8_t reply[2048];
    ssize_t n = exchange(msg, reply, sizeof reply);
    if (n >= 16 && get32(reinterpret_cast<char *>(reply)) == 0 && memcmp(reply + 4, &tid, 4) == 0) {
      std::string ann(reinterpret_cast<char *>(reply + 8), 8);  // connection id
      put32(ann, 1);
      ann.append(reinterpret_cast<const char *>(&tid), 4);
      ann.append(reinterpret_cast<const char *>(ih), 20);
      ann.append(reinterpret_cast<const char *>(g_peer_id), 20);
      const uint64_t zero = 0, left_be = (static_cast<uint64_t>(htonl(static_cast<uint32_t>(left & 0xffffffff))) << 32) | htonl(static_cast<uint32_t>(left >> 32));
      ann.append(reinterpret_cast<const char *>(&zero), 8);
      ann.append(reinterpret_cast<const char *>(&left_be), 8);
      ann.append(reinterpret_cast<const char *>(&zero), 8);
      put32(ann, 2);   // started
      put32(ann, 0);   // ip
      uint32_t key;
      arc4random_buf(&key, sizeof key);
      ann.append(reinterpret_cast<const char *>(&key), 4);
      put32(ann, 0xffffffff);  // num_want -1
      const uint16_t port = htons(static_cast<uint16_t>(g_port ? g_port : 6881));
      ann.append(reinterpret_cast<const char *>(&port), 2);
      n = exchange(ann, reply, sizeof reply);
      if (n >= 20 && get32(reinterpret_cast<char *>(reply)) == 1) {
        interval = static_cast<int>(get32(reinterpret_cast<char *>(reply + 8)));
        out.assign(reinterpret_cast<char *>(reply + 20), n - 20);
      }
    }
    close(fd);
  }
  freeaddrinfo(res);
  return out;
}

void announce_all(std::shared_ptr<Torrent> t) {
  std::vector<std::string> trackers;
  int64_t left;
  uint8_t ih[20];
  {
    std::lock_guard<std::mutex> lock(g_lock);
    trackers = t->trackers;
    left = t->has_meta ? t->total : 1;
    memcpy(ih, t->ih, 20);
  }
  int interval = 1800;
  std::vector<std::thread> workers;
  for (const std::string &url : trackers) {
    workers.emplace_back([url, ih, left, t, &interval] {
      int iv = 1800;
      const std::string peers = url.rfind("udp://", 0) == 0 ? announce_udp(url, ih, left, iv)
                                : url.rfind("http", 0) == 0  ? announce_http(url, ih, left, iv) : "";
      std::lock_guard<std::mutex> lock(g_lock);
      if (!peers.empty()) {
        add_compact_peers(*t, peers);
        interval = std::min(interval, std::max(120, iv));
      }
    });
    if (workers.size() >= 8) { for (auto &w : workers) w.join(); workers.clear(); }
  }
  for (auto &w : workers) w.join();
  std::lock_guard<std::mutex> lock(g_lock);
  t->announcing = false;
  t->announce_interval = interval;
  t->next_announce = now_ms() + interval * 1000ll;
}

// --- web seeds (BEP 19) ---------------------------------------------------------------------

size_t to_buffer(char *data, size_t size, size_t n, void *user) {
  auto *s = static_cast<std::string *>(user);
  s->append(data, size * n);
  return size * n;
}

std::string encode_path(const std::string &in) {
  std::string out;
  char b[4];
  for (unsigned char c : in) {
    if (isalnum(c) || strchr("/-_.~", c)) out += static_cast<char>(c);
    else { snprintf(b, sizeof b, "%%%02X", c); out += b; }
  }
  return out;
}

// Fetches one piece over HTTP from a web seed: the byte ranges of every file it spans.
bool webseed_piece(const std::string &seed, const std::vector<FileEntry> &files, bool single, int64_t start, int64_t length,
                   std::string &out) {
  out.clear();
  for (const FileEntry &f : files) {
    const int64_t a = std::max(start, f.offset), b = std::min(start + length, f.offset + f.length);
    if (a >= b) continue;
    std::string url = seed;
    if (!single) url += (seed.back() == '/' ? "" : "/") + encode_path(f.path);
    else if (seed.back() == '/') url += encode_path(f.path);
    CURL *c = curl_easy_init();
    std::string body;
    const std::string range = std::to_string(a - f.offset) + "-" + std::to_string(b - f.offset - 1);
    curl_easy_setopt(c, CURLOPT_URL, url.c_str());
    curl_easy_setopt(c, CURLOPT_RANGE, range.c_str());
    curl_easy_setopt(c, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, to_buffer);
    curl_easy_setopt(c, CURLOPT_WRITEDATA, &body);
    curl_easy_setopt(c, CURLOPT_TIMEOUT, 60L);
    curl_easy_setopt(c, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(c, CURLOPT_USERAGENT, "GhostPlay/1.0");
#ifndef GP_HARNESS
    curl_easy_setopt(c, CURLOPT_CAINFO, "/system/common/cert/CA_LIST.cer");
#endif
    const CURLcode rc = curl_easy_perform(c);
    curl_easy_cleanup(c);
    if (rc != CURLE_OK || static_cast<int64_t>(body.size()) != b - a) return false;
    out += body;
  }
  return static_cast<int64_t>(out.size()) == length;
}

void webseed_worker(std::shared_ptr<Torrent> t) {
  for (int failures = 0; failures < 6;) {
    std::string seed;
    std::vector<FileEntry> files;
    int piece = -1;
    int64_t start = 0, length = 0;
    bool single = false;
    {
      std::unique_lock<std::mutex> lock(g_lock);
      if (t->removed || t->webseeds.empty()) break;
      if (!t->has_meta || t->readers == 0) {
        lock.unlock();
        std::this_thread::sleep_for(std::chrono::milliseconds(300));
        continue;
      }
      int first, last, prefetch;
      wanted_range(*t, first, last, prefetch);
      // The first missing piece in the window that no peer is already fetching.
      for (int i = first; i <= last; i++) {
        if (t->have[i] || t->active.count(i)) continue;
        piece = i;
        break;
      }
      if (piece < 0) {
        lock.unlock();
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
        continue;
      }
      seed = t->webseeds[failures % t->webseeds.size()];
      files = t->files;
      single = t->files.size() == 1 && t->info.find("5:files") == std::string::npos;
      start = static_cast<int64_t>(piece) * t->piece_len;
      length = piece_size(*t, piece);
      t->active[piece];  // claim it so peers leave it alone
      t->active[piece].remaining = 1 << 30;
    }
    std::string data;
    const bool ok = webseed_piece(seed, files, single, start, length, data);
    std::lock_guard<std::mutex> lock(g_lock);
    t->active.erase(piece);
    if (ok && !t->have[piece] && verify_and_store(*t, piece, data)) {
      t->down += length;
      g_arrived.notify_all();
      failures = 0;
    } else {
      failures++;
    }
  }
  std::lock_guard<std::mutex> lock(g_lock);
  t->webseeding = false;
}

// --- DHT ------------------------------------------------------------------------------------

void dht_event(void *closure, int event, const unsigned char *info_hash, const void *data, size_t len) {
  if (event != DHT_EVENT_VALUES) return;
  const std::string id = hex(info_hash, 20);
  auto it = g_torrents.find(id);  // called from dht_periodic, under g_lock
  if (it != g_torrents.end()) add_compact_peers(*it->second, std::string(static_cast<const char *>(data), len));
  (void)closure;
}

void start_dht() {
  g_dht = socket(AF_INET, SOCK_DGRAM, 0);
  if (g_dht < 0) return;
  sockaddr_in sin{};
  sin.sin_family = AF_INET;
  sin.sin_port = htons(static_cast<uint16_t>(g_port));
  if (bind(g_dht, reinterpret_cast<sockaddr *>(&sin), sizeof sin) != 0) {
    sin.sin_port = 0;
    bind(g_dht, reinterpret_cast<sockaddr *>(&sin), sizeof sin);
  }
  set_nonblocking(g_dht);
  uint8_t id[20];
  arc4random_buf(id, sizeof id);
  if (dht_init(g_dht, -1, id, reinterpret_cast<const unsigned char *>("GP\x01\x00")) < 0) {
    close(g_dht);
    g_dht = -1;
    return;
  }
  for (const char *host : {"router.bittorrent.com", "dht.transmissionbt.com", "router.utorrent.com", "dht.libtorrent.org"}) {
    addrinfo hints{}, *res = nullptr;
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_DGRAM;
    if (getaddrinfo(host, strcmp(host, "dht.libtorrent.org") ? "6881" : "25401", &hints, &res) == 0 && res) {
      dht_ping_node(res->ai_addr, static_cast<int>(res->ai_addrlen));
      freeaddrinfo(res);
    }
  }
}

// --- the session loop -----------------------------------------------------------------------

void start_listen() {
  for (int port = 6881; port <= 6891 && g_listen < 0; port++) {
    const int fd = socket(AF_INET, SOCK_STREAM, 0);
    const int one = 1;
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    sockaddr_in sin{};
    sin.sin_family = AF_INET;
    sin.sin_port = htons(static_cast<uint16_t>(port));
    if (bind(fd, reinterpret_cast<sockaddr *>(&sin), sizeof sin) == 0 && listen(fd, 16) == 0) {
      set_nonblocking(fd);
      g_listen = fd;
      g_port = port;
    } else {
      close(fd);
    }
  }
}

// An incoming connection does not say which torrent it is for until its handshake: it is parked
// on the first torrent and moved by its info hash once read.
std::vector<std::unique_ptr<Peer>> g_incoming;

void session_loop() {
  std::vector<pollfd> fds;
  std::vector<Peer *> owners;
  // On the heap: a thread's stack on the PS5 can be 64 KB whatever it asked for (forge Ghost-Play #1).
  std::unique_ptr<char[]> buf_mem(new char[64 * 1024]);
  char (&buf)[64 * 1024] = *reinterpret_cast<char (*)[64 * 1024]>(buf_mem.get());
  for (;;) {
    fds.clear();
    owners.clear();
    {
      std::lock_guard<std::mutex> lock(g_lock);
      const int64_t now = now_ms();
      for (auto &[id, tp] : g_torrents) {
        Torrent &t = *tp;
        if (t.removed) continue;
        // Peers: drop the dead and the silent, connect new ones.
        int live = 0, half = 0;
        for (auto &p : t.peers) {
          if (p->dead) continue;
          if (!p->connected && now - p->opened > 8000) { drop_peer(t, *p); continue; }
          if (p->connected && now - p->last_data > 90000) { drop_peer(t, *p); continue; }
          // A peer that holds urgent blocks far too long loses them.
          for (auto it = p->inflight.begin(); it != p->inflight.end();) {
            if (now - it->sent > 30000) {
              auto pc = t.active.find(it->piece);
              if (pc != t.active.end() && it->offset / kBlock < static_cast<int>(pc->second.asked.size())) pc->second.asked[it->offset / kBlock] = 0;
              it = p->inflight.erase(it);
            } else {
              ++it;
            }
          }
          live++;
          if (!p->connected) half++;
        }
        t.peers.erase(std::remove_if(t.peers.begin(), t.peers.end(), [](const std::unique_ptr<Peer> &p) { return p->dead; }), t.peers.end());
        while (live < g_settings.max_peers && half < kMaxHalfOpen && !t.candidates.empty()) {
          const std::string key = t.candidates.front();
          t.candidates.pop_front();
          if (t.tried.insert(key).second) { connect_peer(t, key); live++; half++; }
        }
        if (t.candidates.empty() && live < 10 && t.tried.size() > 50) t.tried.clear();  // retry old peers later
        // Peers from trackers and the DHT.
        if (!t.announcing && now >= t.next_announce && !t.trackers.empty()) {
          t.announcing = true;
          std::thread(announce_all, tp).detach();
        }
        if (g_dht >= 0 && now >= t.next_dht) {
          dht_search(t.ih, g_port, AF_INET, dht_event, nullptr);
          t.next_dht = now + (live < 20 ? 60000 : 300000);
        }
        if (!t.webseeding && !t.webseeds.empty() && t.has_meta && t.readers > 0) {
          t.webseeding = true;
          std::thread(webseed_worker, tp).detach();
        }
        // Rates, once a second.
        if (now - t.rate_at >= 1000) {
          const double secs = (now - t.rate_at) / 1000.0;
          t.rate_down = t.rate_down * 0.5 + 0.5 * (t.down - t.rate_mark_down) / secs;
          t.rate_up = t.rate_up * 0.5 + 0.5 * (t.up - t.rate_mark_up) / secs;
          t.rate_mark_down = t.down;
          t.rate_mark_up = t.up;
          t.rate_at = now;
        }
        // Upload: a few interested peers unchoked, only while sharing is on.
        int unchoked = 0;
        for (auto &p : t.peers) {
          if (!p->handshaken) continue;
          const bool unchoke = g_settings.seed && p->peer_interested && unchoked < 4;
          if (unchoke) unchoked++;
          if (unchoke == p->am_choking) {
            p->am_choking = !unchoke;
            send_msg(*p, unchoke ? 1 : 0);
            if (!unchoke) p->uploads.clear();
          }
          schedule(*p, t, now);
          serve_uploads(*p, t);
        }
        for (auto &p : t.peers) {
          short events = POLLIN;
          if (!p->connected || !p->out.empty()) events |= POLLOUT;
          fds.push_back({p->fd, events, 0});
          owners.push_back(p.get());
        }
      }
      for (auto &p : g_incoming) {
        fds.push_back({p->fd, static_cast<short>(POLLIN | (p->out.empty() ? 0 : POLLOUT)), 0});
        owners.push_back(p.get());
      }
    }
    const size_t fixed = fds.size();
    if (g_listen >= 0) fds.push_back({g_listen, POLLIN, 0});
    if (g_dht >= 0) fds.push_back({g_dht, POLLIN, 0});
    poll(fds.data(), fds.size(), 50);

    std::lock_guard<std::mutex> lock(g_lock);
    const int64_t now = now_ms();
    for (size_t i = 0; i < fixed; i++) {
      Peer &p = *owners[i];
      if (p.dead || !fds[i].revents) continue;
      Torrent &t = *p.t;
      if (!p.connected && (fds[i].revents & (POLLOUT | POLLERR | POLLHUP))) {
        int err = 0;
        socklen_t len = sizeof err;
        getsockopt(p.fd, SOL_SOCKET, SO_ERROR, &err, &len);
        if (err) { drop_peer(t, p); continue; }
        p.connected = true;
        p.last_data = now;
      }
      if (fds[i].revents & POLLIN) {
        for (;;) {
          const ssize_t n = recv(p.fd, buf, sizeof buf, 0);
          if (n > 0) {
            p.in.append(buf, n);
            p.last_data = now;
            if (n < static_cast<ssize_t>(sizeof buf)) break;
          } else {
            if (n == 0 || (errno != EAGAIN && errno != EWOULDBLOCK)) drop_peer(t, p);
            break;
          }
        }
        if (!p.dead && p.incoming && !p.handshaken && p.in.size() >= 48) {
          // Move the incoming peer to its torrent.
          const std::string id = hex(reinterpret_cast<const uint8_t *>(p.in.data() + 28), 20);
          auto it = g_torrents.find(id);
          if (it == g_torrents.end() || it->second->removed) { drop_peer(t, p); continue; }
          p.t = it->second.get();
        }
        if (!p.dead && !on_input(p)) drop_peer(*p.t, p);
        if (!p.dead && p.handshaken && p.incoming) {
          for (auto it = g_incoming.begin(); it != g_incoming.end(); ++it) {
            if (it->get() == &p) {
              p.t->peers.push_back(std::move(*it));
              g_incoming.erase(it);
              break;
            }
          }
        }
        if (!p.dead) {
          Peer *self = &p;
          if (p.t->has_meta && p.has.size() != static_cast<size_t>(p.t->npieces)) p.has.resize(p.t->npieces, 0);
          request_metadata(*self, *p.t);
        }
      }
      if (!p.dead && p.connected && !p.out.empty() && (fds[i].revents & POLLOUT)) {
        const ssize_t n = send(p.fd, p.out.data(), p.out.size(), 0);
        if (n > 0) p.out.erase(0, n);
        else if (n < 0 && errno != EAGAIN && errno != EWOULDBLOCK) drop_peer(*p.t, p);
      }
    }
    g_incoming.erase(std::remove_if(g_incoming.begin(), g_incoming.end(), [](const std::unique_ptr<Peer> &p) { return p->dead; }), g_incoming.end());
    size_t k = fixed;
    if (g_listen >= 0) {
      if (fds[k].revents & POLLIN) {
        sockaddr_storage ss;
        socklen_t len = sizeof ss;
        const int fd = accept(g_listen, reinterpret_cast<sockaddr *>(&ss), &len);
        if (fd >= 0 && !g_torrents.empty() && g_incoming.size() < 16) {
          set_nonblocking(fd);
          auto p = std::make_unique<Peer>();
          p->fd = fd;
          p->connected = p->incoming = true;
          p->t = g_torrents.begin()->second.get();
          p->opened = p->last_data = now;
          g_incoming.push_back(std::move(p));
        } else if (fd >= 0) {
          close(fd);
        }
      }
      k++;
    }
    if (g_dht >= 0) {
      time_t sleep = 0;
      if (fds[k].revents & POLLIN) {
        sockaddr_storage from;
        socklen_t fromlen = sizeof from;
        const ssize_t n = recvfrom(g_dht, buf, sizeof buf - 1, 0, reinterpret_cast<sockaddr *>(&from), &fromlen);
        if (n > 0) {
          buf[n] = 0;
          dht_periodic(buf, n, reinterpret_cast<sockaddr *>(&from), static_cast<int>(fromlen), &sleep, dht_event, nullptr);
          g_dht_sleep_until = now + sleep * 1000;
        }
      } else if (now >= g_dht_sleep_until) {
        dht_periodic(nullptr, 0, nullptr, 0, &sleep, dht_event, nullptr);
        g_dht_sleep_until = now + sleep * 1000;
      }
    }
    // Torrents removed with no reader left are freed here, on the thread that owns their sockets.
    for (auto it = g_torrents.begin(); it != g_torrents.end();) {
      Torrent &t = *it->second;
      if (t.removed && t.readers == 0 && !t.announcing && !t.webseeding) {
        for (auto &p : t.peers) if (p->fd >= 0) close(p->fd);
        for (auto &p : g_incoming) if (p->t == &t) drop_peer(t, *p);
        const std::string cache = t.cache.path;
        it = g_torrents.erase(it);
        unlink(cache.c_str());
      } else {
        ++it;
      }
    }
  }
}

void start_session() {
  if (g_started) return;
  g_started = true;
  curl_global_init(CURL_GLOBAL_DEFAULT);
  memcpy(g_peer_id, "-GP0100-", 8);
  arc4random_buf(g_peer_id + 8, 12);
  for (int i = 8; i < 20; i++) g_peer_id[i] = static_cast<uint8_t>('0' + g_peer_id[i] % 10);
  start_listen();
  start_dht();
  g_thread = std::thread(session_loop);
  g_thread.detach();
  gp_log("torrent: session on port %d, dht %s; threads get %zu KB stacks (setstacksize %d)", g_port,
         g_dht >= 0 ? "on" : "off", gp_thread_stack_kb, gp_thread_stack_set);
}

// --- adding torrents ------------------------------------------------------------------------

std::string pct_decode(const std::string &in) {
  std::string out;
  for (size_t i = 0; i < in.size(); i++) {
    if (in[i] == '%' && i + 2 < in.size()) { out += static_cast<char>(strtol(in.substr(i + 1, 2).c_str(), nullptr, 16)); i += 2; }
    else if (in[i] == '+') out += ' ';
    else out += in[i];
  }
  return out;
}

bool parse_btih(const std::string &v, uint8_t ih[20]) {
  if (v.size() == 40) {
    for (int i = 0; i < 20; i++) ih[i] = static_cast<uint8_t>(strtol(v.substr(i * 2, 2).c_str(), nullptr, 16));
    return true;
  }
  if (v.size() == 32) {  // base32
    uint64_t acc = 0;
    int bits = 0, n = 0;
    for (char c : v) {
      const int x = c >= 'A' && c <= 'Z' ? c - 'A' : c >= 'a' && c <= 'z' ? c - 'a' : c >= '2' && c <= '7' ? c - '2' + 26 : -1;
      if (x < 0) return false;
      acc = (acc << 5) | x;
      bits += 5;
      if (bits >= 8) { ih[n++] = static_cast<uint8_t>(acc >> (bits - 8)); bits -= 8; }
    }
    return n == 20;
  }
  return false;
}

const char *const kDefaultTrackers[] = {
    "udp://tracker.opentrackr.org:1337/announce", "udp://open.demonii.com:1337/announce",
    "udp://tracker.torrent.eu.org:451/announce", "udp://exodus.desync.com:6969/announce",
    "udp://open.stealth.si:80/announce", "udp://tracker.openbittorrent.com:6969/announce",
};

std::shared_ptr<Torrent> add_torrent(const cJSON *args, std::string &why) {
  const cJSON *m = cJSON_GetObjectItemCaseSensitive(args, "magnet");
  const cJSON *u = cJSON_GetObjectItemCaseSensitive(args, "url");
  auto t = std::make_shared<Torrent>();
  if (cJSON_IsString(m)) {
    const std::string magnet = m->valuestring;
    const size_t q = magnet.find('?');
    std::string query = q == std::string::npos ? magnet : magnet.substr(q + 1);
    bool ok = false;
    size_t p = 0;
    while (p <= query.size()) {
      size_t amp = query.find('&', p);
      if (amp == std::string::npos) amp = query.size();
      const std::string kv = query.substr(p, amp - p);
      const size_t eq = kv.find('=');
      const std::string k = kv.substr(0, eq), v = eq == std::string::npos ? "" : pct_decode(kv.substr(eq + 1));
      if (k == "xt" && v.rfind("urn:btih:", 0) == 0) ok = parse_btih(v.substr(9), t->ih);
      else if (k == "dn") t->name = v;
      else if (k == "tr" || k.rfind("tr.", 0) == 0) t->trackers.push_back(v);
      else if (k == "ws") t->webseeds.push_back(v);
      p = amp + 1;
    }
    if (!ok) { why = "not a magnet link"; return nullptr; }
  } else if (cJSON_IsString(u)) {
    std::string data;
    if (!gp_vfs_read_all(u->valuestring, data, 16u << 20, why) &&
        !(std::string(u->valuestring).rfind("/", 0) == 0 && [&] {
          FILE *f = fopen(u->valuestring, "rb");
          if (!f) return false;
          // On the heap: a thread's stack on the PS5 can be 64 KB whatever it asked for (forge Ghost-Play #1).
          std::unique_ptr<char[]> chunk_mem(new char[65536]);
          char (&chunk)[65536] = *reinterpret_cast<char (*)[65536]>(chunk_mem.get());
          size_t n;
          while ((n = fread(chunk, 1, sizeof chunk, f)) > 0) data.append(chunk, n);
          fclose(f);
          return true;
        }()))
      return nullptr;
    size_t pos = 0;
    BNode n;
    if (!bdecode(data, pos, n) || n.type != BNode::DICT || !n.get("info")) { why = "not a .torrent file"; return nullptr; }
    const BNode *info = n.get("info");
    const std::string raw = data.substr(info->start, info->end - info->start);
    SHA1(reinterpret_cast<const uint8_t *>(raw.data()), raw.size(), t->ih);
    if (!n.str("announce").empty()) t->trackers.push_back(n.str("announce"));
    if (const BNode *list = n.get("announce-list"))
      for (const BNode &tier : list->list)
        for (const BNode &url : tier.list) t->trackers.push_back(url.s);
    if (const BNode *ws = n.get("url-list")) {
      if (ws->type == BNode::STR) t->webseeds.push_back(ws->s);
      for (const BNode &url : ws->list) t->webseeds.push_back(url.s);
    }
    t->id = hex(t->ih, 20);
    if (!set_info(*t, raw)) { why = t->error.empty() ? "the .torrent file is damaged" : t->error; return nullptr; }
  } else {
    why = "give a magnet link or a .torrent";
    return nullptr;
  }
  t->id = hex(t->ih, 20);
  for (const char *tr : kDefaultTrackers)
    if (std::find(t->trackers.begin(), t->trackers.end(), tr) == t->trackers.end()) t->trackers.push_back(tr);
  t->added_at = now_ms();
  return t;
}

std::string files_json(const Torrent &t) {
  std::string out = "[";
  for (size_t i = 0; i < t.files.size(); i++)
    out += (i ? "," : "") + std::string("{\"i\":") + std::to_string(i) + ",\"name\":" + quote(t.files[i].path) +
           ",\"size\":" + std::to_string(t.files[i].length) + "}";
  return out + "]";
}

std::string status_json(const Torrent &t) {
  int connected = 0, seeds = 0;
  for (const auto &p : t.peers)
    if (p->handshaken) {
      connected++;
      if (p->has_all || (t.has_meta && std::count(p->has.begin(), p->has.end(), 1) == t.npieces)) seeds++;
    }
  // How much of the selected file, from the reader on, is ready without a gap.
  int64_t ready = 0;
  if (t.has_meta) {
    int first, last, prefetch;
    wanted_range(t, first, last, prefetch);
    for (int i = first; i <= prefetch && t.have[i]; i++) ready += piece_size(t, i);
  }
  return "{\"id\":" + quote(t.id) + ",\"name\":" + quote(t.name) + ",\"meta\":" + (t.has_meta ? "true" : "false") +
         ",\"peers\":" + std::to_string(connected) + ",\"seeds\":" + std::to_string(seeds) +
         ",\"known\":" + std::to_string(t.known.size()) + ",\"down\":" + std::to_string(static_cast<int64_t>(t.rate_down)) +
         ",\"up\":" + std::to_string(static_cast<int64_t>(t.rate_up)) + ",\"downloaded\":" + std::to_string(t.down.load()) +
         ",\"uploaded\":" + std::to_string(t.up.load()) + ",\"pieces\":" + std::to_string(t.npieces) +
         ",\"have\":" + std::to_string(t.have_count) + ",\"ready\":" + std::to_string(ready) +
         ",\"size\":" + std::to_string(t.total) + "}";
}

} // namespace

// --- service calls --------------------------------------------------------------------------

std::string gp_torrent_call(const std::string &name, const cJSON *args) {
  auto error = [](const std::string &m) { return "{\"error\":" + quote(m) + "}"; };
  if (name == "torrent.settings") {
    std::lock_guard<std::mutex> lock(g_lock);
    const cJSON *v;
    if ((v = cJSON_GetObjectItemCaseSensitive(args, "dir")) && cJSON_IsString(v)) g_settings.dir = v->valuestring;
    if ((v = cJSON_GetObjectItemCaseSensitive(args, "cacheMB")) && cJSON_IsNumber(v)) g_settings.cache_bytes = static_cast<int64_t>(v->valuedouble) << 20;
    if ((v = cJSON_GetObjectItemCaseSensitive(args, "seed")) && cJSON_IsBool(v)) g_settings.seed = cJSON_IsTrue(v);
    if ((v = cJSON_GetObjectItemCaseSensitive(args, "maxPeers")) && cJSON_IsNumber(v)) g_settings.max_peers = static_cast<int>(v->valuedouble);
    return "{\"ok\":true}";
  }
  start_session();
  if (name == "torrent.add") {
    std::string why;
    auto t = add_torrent(args, why);
    if (!t) return error(why);
    std::shared_ptr<Torrent> live;
    {
      std::lock_guard<std::mutex> lock(g_lock);
      auto it = g_torrents.find(t->id);
      if (it != g_torrents.end() && !it->second->removed) live = it->second;
      else { g_torrents[t->id] = t; live = t; }
    }
    // Wait for the file list (metadata from peers, for a magnet link) up to `wait` seconds.
    const cJSON *w = cJSON_GetObjectItemCaseSensitive(args, "wait");
    const int wait = cJSON_IsNumber(w) ? static_cast<int>(w->valuedouble) : 45;
    std::unique_lock<std::mutex> lock(g_lock);
    g_arrived.wait_for(lock, std::chrono::seconds(wait), [&] { return live->has_meta || live->removed; });
    if (!live->has_meta)
      return "{\"id\":" + quote(live->id) + ",\"pending\":true,\"peers\":" + std::to_string(live->peers.size()) + "}";
    return "{\"id\":" + quote(live->id) + ",\"name\":" + quote(live->name) + ",\"files\":" + files_json(*live) + "}";
  }
  if (name == "torrent.status" || name == "torrent.remove") {
    const cJSON *id = cJSON_GetObjectItemCaseSensitive(args, "id");
    std::lock_guard<std::mutex> lock(g_lock);
    auto it = cJSON_IsString(id) ? g_torrents.find(id->valuestring) : g_torrents.end();
    if (it == g_torrents.end()) return error("no such torrent");
    if (name == "torrent.remove") {
      it->second->removed = true;
      g_arrived.notify_all();
      return "{\"ok\":true}";
    }
    return status_json(*it->second);
  }
  if (name == "torrent.list") {
    std::lock_guard<std::mutex> lock(g_lock);
    std::string out = "{\"torrents\":[";
    bool first = true;
    for (auto &[id, t] : g_torrents) {
      if (t->removed) continue;
      out += (first ? "" : ",") + status_json(*t);
      first = false;
    }
    return out + "]}";
  }
  return error("unknown call " + name);
}

// --- reading for the player -----------------------------------------------------------------

struct gp_torrent_reader {
  std::shared_ptr<Torrent> t;
  int file;
  int64_t start, length;
};

gp_torrent_reader *gp_torrent_open(const char *url, std::string &why) {
  // torrent://<hex info hash>/<file index>
  const std::string u = url;
  if (u.rfind("torrent://", 0) != 0 || u.size() < 52) { why = "not a torrent address"; return nullptr; }
  const std::string id = u.substr(10, 40);
  const int file = atoi(u.c_str() + 51);
  start_session();
  std::unique_lock<std::mutex> lock(g_lock);
  auto it = g_torrents.find(id);
  if (it == g_torrents.end() || it->second->removed) { why = "add the torrent first"; return nullptr; }
  auto t = it->second;
  g_arrived.wait_for(lock, std::chrono::seconds(60), [&] { return t->has_meta || t->removed; });
  if (!t->has_meta) { why = "no peer has sent the torrent's file list"; return nullptr; }
  if (file < 0 || file >= static_cast<int>(t->files.size())) { why = "no such file in the torrent"; return nullptr; }
  t->selected = file;
  t->head = t->files[file].offset;
  t->readers++;
  return new gp_torrent_reader{t, file, t->files[file].offset, t->files[file].length};
}

int64_t gp_torrent_size(gp_torrent_reader *r) { return r ? r->length : -1; }

int64_t gp_torrent_read(gp_torrent_reader *r, int64_t offset, void *buffer, size_t size) {
  if (!r || offset >= r->length) return 0;
  Torrent &t = *r->t;
  const int64_t at = r->start + offset;
  std::unique_lock<std::mutex> lock(g_lock);
  t.selected = r->file;
  t.head = at;
  const int piece = static_cast<int>(at / t.piece_len);
  // Wait for the piece; a stall of two minutes without it is an error the player can report.
  if (!g_arrived.wait_for(lock, std::chrono::seconds(120), [&] { return t.have[piece] || t.removed; }) || t.removed) return -1;
  const int64_t in_piece = at - static_cast<int64_t>(piece) * t.piece_len;
  const size_t n = static_cast<size_t>(std::min<int64_t>({static_cast<int64_t>(size), piece_size(t, piece) - in_piece, r->length - offset}));
  const int slot = t.cache.slot_of[piece];
  const ssize_t got = pread(t.cache.fd, buffer, n, static_cast<off_t>(slot) * t.piece_len + in_piece);
  return got < 0 ? -1 : got;
}

void gp_torrent_close(gp_torrent_reader *r) {
  if (!r) return;
  {
    std::lock_guard<std::mutex> lock(g_lock);
    r->t->readers--;
  }
  delete r;
}

// --- what jech/dht needs from its host --------------------------------------------------------

extern "C" {
int dht_sendto(int sockfd, const void *buf, int len, int flags, const struct sockaddr *to, int tolen) {
  return static_cast<int>(sendto(sockfd, buf, len, flags, to, tolen));
}
int dht_blacklisted(const struct sockaddr *, int) { return 0; }
void dht_hash(void *hash_return, int hash_size, const void *v1, int len1, const void *v2, int len2, const void *v3, int len3) {
  SHA_CTX ctx;
  uint8_t digest[20];
  SHA1_Init(&ctx);
  SHA1_Update(&ctx, v1, len1);
  SHA1_Update(&ctx, v2, len2);
  SHA1_Update(&ctx, v3, len3);
  SHA1_Final(digest, &ctx);
  memset(hash_return, 0, hash_size);
  memcpy(hash_return, digest, std::min(hash_size, 20));
}
int dht_random_bytes(void *buf, size_t size) {
  arc4random_buf(buf, size);
  return static_cast<int>(size);
}
}
