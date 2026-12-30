// Network file systems for Ghost Play (gp_vfs.h): libsmb2, libnfs, libssh2 (SFTP), libcurl (FTP,
// FTPS, WebDAV and DLNA's HTTP) and libxml2 (WebDAV and DLNA replies).
#include "gp_vfs.h"
#include "gp_torrent.h"
#include "eng_log_private.h"

#include <curl/curl.h>
#include <libssh2.h>
#include <libssh2_sftp.h>
#include <libxml/parser.h>
#include <libxml/tree.h>
#include <nfsc/libnfs.h>
#include <nfsc/libnfs-raw.h>
#include <nfsc/libnfs-raw-mount.h>
#include <nfsc/libnfs-raw-nfs.h>
#include <smb2/smb2.h>
#include <smb2/libsmb2.h>
#include <smb2/libsmb2-raw.h>
#include <smb2/libsmb2-dcerpc.h>
#include <smb2/libsmb2-dcerpc-srvsvc.h>

#include <arpa/inet.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <memory>
#include <mutex>

extern "C" void gp_log(const char *fmt, ...);

namespace {

// --- URLs -----------------------------------------------------------------------------------

std::string pct_decode(const std::string &in) {
  std::string out;
  for (size_t i = 0; i < in.size(); i++) {
    if (in[i] == '%' && i + 2 < in.size() && isxdigit((unsigned char)in[i + 1]) && isxdigit((unsigned char)in[i + 2])) {
      out += static_cast<char>(std::stoi(in.substr(i + 1, 2), nullptr, 16));
      i += 2;
    } else {
      out += in[i];
    }
  }
  return out;
}

std::string pct_encode_path(const std::string &in) {
  static const char *hex = "0123456789ABCDEF";
  std::string out;
  for (unsigned char c : in) {
    if (isalnum(c) || strchr("/-_.~!$&'()*+,;=:@", c)) out += static_cast<char>(c);
    else { out += '%'; out += hex[c >> 4]; out += hex[c & 15]; }
  }
  return out;
}

struct Url {
  std::string scheme, user, pass, domain, host, path;  // path decoded, starts with '/'
  int port = 0;
};

bool parse(const std::string &url, Url &u) {
  const size_t colon = url.find("://");
  if (colon == std::string::npos) return false;
  u.scheme = url.substr(0, colon);
  std::transform(u.scheme.begin(), u.scheme.end(), u.scheme.begin(), ::tolower);
  std::string rest = url.substr(colon + 3);
  const size_t slash = rest.find('/');
  std::string authority = rest.substr(0, slash);
  u.path = slash == std::string::npos ? "/" : pct_decode(rest.substr(slash));
  const size_t at = authority.rfind('@');
  if (at != std::string::npos) {
    std::string userinfo = authority.substr(0, at);
    authority = authority.substr(at + 1);
    const size_t c = userinfo.find(':');
    u.user = pct_decode(userinfo.substr(0, c));
    if (c != std::string::npos) u.pass = pct_decode(userinfo.substr(c + 1));
    const size_t semi = u.user.find(';');
    if (semi != std::string::npos) { u.domain = u.user.substr(0, semi); u.user = u.user.substr(semi + 1); }
  }
  if (!authority.empty() && authority[0] == '[') {  // [ipv6]:port
    const size_t close = authority.find(']');
    u.host = authority.substr(1, close - 1);
    if (close + 1 < authority.size() && authority[close + 1] == ':') u.port = atoi(authority.c_str() + close + 2);
  } else {
    const size_t c = authority.rfind(':');
    u.host = authority.substr(0, c);
    if (c != std::string::npos) u.port = atoi(authority.c_str() + c + 1);
  }
  return !u.host.empty() || u.scheme == "dlna";
}

std::string join(const std::string &dir, const std::string &name) {
  return dir.empty() || dir.back() != '/' ? dir + "/" + name : dir + name;
}

// --- curl -----------------------------------------------------------------------------------

std::once_flag g_curl_once;
void curl_start() { std::call_once(g_curl_once, [] { curl_global_init(CURL_GLOBAL_DEFAULT); }); }

size_t to_string(char *data, size_t size, size_t n, void *user) {
  auto *s = static_cast<std::pair<std::string *, size_t> *>(user);
  if (s->first->size() + size * n > s->second) return 0;
  s->first->append(data, size * n);
  return size * n;
}

void tls_options(CURL *c, bool verify) {
  curl_easy_setopt(c, CURLOPT_SSL_VERIFYPEER, verify ? 1L : 0L);
  curl_easy_setopt(c, CURLOPT_SSL_VERIFYHOST, verify ? 2L : 0L);
#ifndef GP_HARNESS
  curl_easy_setopt(c, CURLOPT_CAINFO, "/system/common/cert/CA_LIST.cer");
#endif
}

// The URL curl gets for ftp/ftps/dav/davs: credentials go in options, not the URL.
std::string curl_url(const Url &u) {
  std::string scheme = u.scheme == "dav" ? "http" : u.scheme == "davs" ? "https" : u.scheme == "ftps" ? "ftp" : u.scheme;
  std::string host = u.host.find(':') != std::string::npos ? "[" + u.host + "]" : u.host;
  return scheme + "://" + host + (u.port ? ":" + std::to_string(u.port) : "") + pct_encode_path(u.path);
}

CURL *curl_for(const Url &u) {
  curl_start();
  CURL *c = curl_easy_init();
  curl_easy_setopt(c, CURLOPT_URL, curl_url(u).c_str());
  if (!u.user.empty()) {
    curl_easy_setopt(c, CURLOPT_USERNAME, u.user.c_str());
    curl_easy_setopt(c, CURLOPT_PASSWORD, u.pass.c_str());
    curl_easy_setopt(c, CURLOPT_HTTPAUTH, CURLAUTH_BASIC | CURLAUTH_DIGEST);
  }
  if (u.scheme == "ftps") curl_easy_setopt(c, CURLOPT_USE_SSL, CURLUSESSL_ALL);
  // Servers on the user's own network often have self-made certificates.
  tls_options(c, false);
  curl_easy_setopt(c, CURLOPT_CONNECTTIMEOUT, 8L);
  curl_easy_setopt(c, CURLOPT_FOLLOWLOCATION, 1L);
  curl_easy_setopt(c, CURLOPT_NOSIGNAL, 1L);
  curl_easy_setopt(c, CURLOPT_USERAGENT, "GhostPlay/1.0");
  return c;
}

xmlNode *child(xmlNode *n, const char *name) {
  for (xmlNode *c = n ? n->children : nullptr; c; c = c->next)
    if (c->type == XML_ELEMENT_NODE && !strcmp((const char *)c->name, name)) return c;
  return nullptr;
}
xmlNode *find(xmlNode *n, const char *name) {
  for (xmlNode *c = n; c; c = c->next) {
    if (c->type == XML_ELEMENT_NODE && !strcmp((const char *)c->name, name)) return c;
    if (xmlNode *f = find(c->children, name)) return f;
  }
  return nullptr;
}
std::string text_of(xmlNode *n) {
  if (!n) return "";
  xmlChar *t = xmlNodeGetContent(n);
  std::string s = t ? (const char *)t : "";
  xmlFree(t);
  return s;
}
std::string attr_of(xmlNode *n, const char *name) {
  xmlChar *t = n ? xmlGetProp(n, (const xmlChar *)name) : nullptr;
  std::string s = t ? (const char *)t : "";
  xmlFree(t);
  return s;
}

// --- SMB ------------------------------------------------------------------------------------

struct SmbConn {
  smb2_context *ctx = nullptr;
  std::string share, path;  // path inside the share, no leading slash
  // No smb2_disconnect_share first: its sync wrapper can return with the reply's callback still
  // queued, which smb2_destroy_context then runs on a dead stack frame. Destroying closes the socket.
  ~SmbConn() {
    if (ctx) smb2_destroy_context(ctx);
  }
};

// Services the context until `done` turns true or `seconds` pass.
bool smb_wait(smb2_context *ctx, bool &done, int seconds, std::string &error) {
  const time_t until = time(nullptr) + seconds;
  while (!done) {
    if (time(nullptr) >= until) { error = "the server did not answer"; return false; }
    pollfd pfd{smb2_get_fd(ctx), static_cast<short>(smb2_which_events(ctx)), 0};
    if (pfd.fd < 0) { error = "could not reach the server"; return false; }
    if (poll(&pfd, 1, 250) < 0 && errno != EINTR) { error = "connection failed"; return false; }
    if (smb2_service(ctx, pfd.revents) < 0) { error = smb2_get_error(ctx); return false; }
  }
  return true;
}

// "/share/a/b" -> share "share", path "a/b"
bool smb_connect(const Url &u, const std::string &share, SmbConn &c, std::string &error) {
  c.ctx = smb2_init_context();
  if (!c.ctx) { error = "out of memory"; return false; }
  smb2_set_security_mode(c.ctx, SMB2_NEGOTIATE_SIGNING_ENABLED);
  smb2_set_timeout(c.ctx, 10);
  if (!u.user.empty()) smb2_set_user(c.ctx, u.user.c_str());
  if (!u.pass.empty()) smb2_set_password(c.ctx, u.pass.c_str());
  if (!u.domain.empty()) smb2_set_domain(c.ctx, u.domain.c_str());
  std::string server = u.port ? u.host + ":" + std::to_string(u.port) : u.host;
  // The async connect with a deadline of our own: the sync one waits forever on a server that
  // goes quiet after a refused password.
  struct Wait { bool done = false; int status = 0; } wait;
  auto cb = [](smb2_context *, int status, void *, void *user) {
    auto *w = static_cast<Wait *>(user);
    w->done = true;
    w->status = status;
  };
  if (smb2_connect_share_async(c.ctx, server.c_str(), share.c_str(), u.user.empty() ? nullptr : u.user.c_str(), cb, &wait) != 0) {
    error = smb2_get_error(c.ctx);
    return false;
  }
  if (!smb_wait(c.ctx, wait.done, 12, error)) return false;
  if (wait.status) {
    error = wait.status == -EACCES || wait.status == -EPERM ? "the server refused the user name or password" : smb2_get_error(c.ctx);
    return false;
  }
  c.share = share;
  return true;
}

void split_share(const std::string &path, std::string &share, std::string &rest) {
  std::string p = path.substr(path.find_first_not_of('/') == std::string::npos ? path.size() : path.find_first_not_of('/'));
  const size_t s = p.find('/');
  share = p.substr(0, s);
  rest = s == std::string::npos ? "" : p.substr(s + 1);
  while (!rest.empty() && rest.back() == '/') rest.pop_back();
}

struct ShareEnum {
  bool done = false;
  int status = 0;
  std::vector<gp_vfs_entry> *out;
};

void share_cb(smb2_context *smb2, int status, void *data, void *user) {
  auto *e = static_cast<ShareEnum *>(user);
  e->done = true;
  e->status = status;
  if (status) return;
  auto *rep = static_cast<srvsvc_NetrShareEnum_rep *>(data);
  for (uint32_t i = 0; i < rep->ses.ShareInfo.Level1.EntriesRead; i++) {
    const srvsvc_SHARE_INFO_1 &s = rep->ses.ShareInfo.Level1.Buffer->share_info_1[i];
    if ((s.type & 3) != SHARE_TYPE_DISKTREE || (s.type & SHARE_TYPE_HIDDEN)) continue;
    gp_vfs_entry entry;
    entry.name = s.netname.utf8 ? s.netname.utf8 : "";
    entry.dir = true;
    if (!entry.name.empty() && entry.name.back() != '$') e->out->push_back(entry);
  }
  smb2_free_data(smb2, rep);
}

bool smb_list(const Url &u, std::vector<gp_vfs_entry> &out, std::string &error) {
  std::string share, path;
  split_share(u.path, share, path);
  SmbConn c;
  if (share.empty()) {
    if (!smb_connect(u, "IPC$", c, error)) return false;
    ShareEnum e{false, 0, &out};
    if (smb2_share_enum_async(c.ctx, SHARE_INFO_1, share_cb, &e) != 0) { error = smb2_get_error(c.ctx); return false; }
    if (!smb_wait(c.ctx, e.done, 15, error)) return false;
    if (e.status) { error = "the server would not list its shares"; return false; }
    return true;
  }
  if (!smb_connect(u, share, c, error)) return false;
  smb2dir *dir = smb2_opendir(c.ctx, path.c_str());
  if (!dir) { error = smb2_get_error(c.ctx); return false; }
  while (smb2dirent *d = smb2_readdir(c.ctx, dir)) {
    if (!strcmp(d->name, ".") || !strcmp(d->name, "..")) continue;
    gp_vfs_entry entry;
    entry.name = d->name;
    entry.dir = d->st.smb2_type == SMB2_TYPE_DIRECTORY;
    entry.size = entry.dir ? -1 : static_cast<int64_t>(d->st.smb2_size);
    entry.mtime = static_cast<int64_t>(d->st.smb2_mtime);
    out.push_back(entry);
  }
  smb2_closedir(c.ctx, dir);
  return true;
}

// --- NFS ------------------------------------------------------------------------------------

struct NfsConn {
  nfs_context *ctx = nullptr;
  std::string path;  // inside the export
  ~NfsConn() { if (ctx) nfs_destroy_context(ctx); }
};

bool nfs_exports(const std::string &host, std::vector<std::string> &out) {
  exportnode *list = mount_getexports(host.c_str());
  for (exportnode *e = list; e; e = e->ex_next) out.push_back(e->ex_dir);
  if (list) mount_free_export_list(list);
  return list != nullptr;
}

bool nfs_connect(const Url &u, NfsConn &c, std::string &error) {
  std::vector<std::string> exports;
  // nfs://host:port/... names a server without a portmapper (NFS and MOUNT on that port): no export
  // list to ask for, so the export is "/" and the whole path lies inside it.
  if (!u.port) nfs_exports(u.host, exports);
  else exports.push_back("/");
  std::string best;
  for (const std::string &e : exports)
    if ((u.path == e || u.path.rfind(e.back() == '/' ? e : e + "/", 0) == 0) && e.size() > best.size()) best = e;
  if (best.empty()) {  // no export list: take the first path component as the export
    const size_t s = u.path.find('/', 1);
    best = u.path.substr(0, s);
  }
  c.ctx = nfs_init_context();
  if (!c.ctx) { error = "out of memory"; return false; }
  nfs_set_timeout(c.ctx, 10000);
  if (u.port) {
    nfs_set_nfsport(c.ctx, u.port);
    nfs_set_mountport(c.ctx, u.port);
  }
  if (nfs_mount(c.ctx, u.host.c_str(), best.c_str()) != 0) { error = nfs_get_error(c.ctx); return false; }
  c.path = best == "/" ? u.path : u.path.substr(best.size());
  if (c.path.empty()) c.path = "/";
  return true;
}

bool nfs_list(const Url &u, std::vector<gp_vfs_entry> &out, std::string &error) {
  if ((u.path == "/" || u.path.empty()) && !u.port) {
    std::vector<std::string> exports;
    if (!nfs_exports(u.host, exports)) { error = "the server did not list its exports"; return false; }
    for (const std::string &e : exports) {
      gp_vfs_entry entry;
      entry.name = e.substr(1);
      entry.dir = true;
      out.push_back(entry);
    }
    return true;
  }
  NfsConn c;
  if (!nfs_connect(u, c, error)) return false;
  nfsdir *dir = nullptr;
  if (nfs_opendir(c.ctx, c.path.c_str(), &dir) != 0) { error = nfs_get_error(c.ctx); return false; }
  while (nfsdirent *d = nfs_readdir(c.ctx, dir)) {
    if (!strcmp(d->name, ".") || !strcmp(d->name, "..")) continue;
    gp_vfs_entry entry;
    entry.name = d->name;
    entry.dir = d->type == NF3DIR;
    entry.size = entry.dir ? -1 : static_cast<int64_t>(d->size);
    entry.mtime = d->mtime.tv_sec;
    out.push_back(entry);
  }
  nfs_closedir(c.ctx, dir);
  return true;
}

// --- SFTP -----------------------------------------------------------------------------------

std::once_flag g_ssh_once;

struct SshConn {
  int sock = -1;
  LIBSSH2_SESSION *session = nullptr;
  LIBSSH2_SFTP *sftp = nullptr;
  ~SshConn() {
    if (sftp) libssh2_sftp_shutdown(sftp);
    if (session) { libssh2_session_disconnect(session, "bye"); libssh2_session_free(session); }
    if (sock >= 0) close(sock);
  }
};

int tcp_connect(const std::string &host, int port, int timeout_s) {
  addrinfo hints{}, *res = nullptr;
  hints.ai_socktype = SOCK_STREAM;
  if (getaddrinfo(host.c_str(), std::to_string(port).c_str(), &hints, &res) != 0 || !res) return -1;
  int fd = -1;
  for (addrinfo *a = res; a && fd < 0; a = a->ai_next) {
    fd = socket(a->ai_family, a->ai_socktype, a->ai_protocol);
    if (fd < 0) continue;
    timeval tv{timeout_s, 0};
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
    if (connect(fd, a->ai_addr, a->ai_addrlen) != 0) { close(fd); fd = -1; }
  }
  freeaddrinfo(res);
  return fd;
}

bool ssh_connect(const Url &u, SshConn &c, std::string &error) {
  std::call_once(g_ssh_once, [] { libssh2_init(0); });
  c.sock = tcp_connect(u.host, u.port ? u.port : 22, 10);
  if (c.sock < 0) { error = "could not reach the server"; return false; }
  c.session = libssh2_session_init();
  libssh2_session_set_blocking(c.session, 1);
  libssh2_session_set_timeout(c.session, 15000);
  if (libssh2_session_handshake(c.session, c.sock) != 0) { error = "SSH handshake failed"; return false; }
  if (libssh2_userauth_password(c.session, u.user.c_str(), u.pass.c_str()) != 0) {
    error = "the server refused the user name or password";
    return false;
  }
  c.sftp = libssh2_sftp_init(c.session);
  if (!c.sftp) { error = "the server has no SFTP"; return false; }
  return true;
}

bool sftp_list(const Url &u, std::vector<gp_vfs_entry> &out, std::string &error) {
  SshConn c;
  if (!ssh_connect(u, c, error)) return false;
  LIBSSH2_SFTP_HANDLE *dir = libssh2_sftp_opendir(c.sftp, u.path.c_str());
  if (!dir) { error = "the folder could not be opened"; return false; }
  char name[1024];
  LIBSSH2_SFTP_ATTRIBUTES attrs;
  for (int n; (n = libssh2_sftp_readdir(dir, name, sizeof name, &attrs)) > 0;) {
    std::string entry_name(name, n);
    if (entry_name == "." || entry_name == "..") continue;
    gp_vfs_entry entry;
    entry.name = entry_name;
    entry.dir = (attrs.flags & LIBSSH2_SFTP_ATTR_PERMISSIONS) && LIBSSH2_SFTP_S_ISDIR(attrs.permissions);
    entry.size = (attrs.flags & LIBSSH2_SFTP_ATTR_SIZE) && !entry.dir ? static_cast<int64_t>(attrs.filesize) : -1;
    entry.mtime = (attrs.flags & LIBSSH2_SFTP_ATTR_ACMODTIME) ? attrs.mtime : 0;
    out.push_back(entry);
  }
  libssh2_sftp_closedir(dir);
  return true;
}

// --- FTP and WebDAV listings ----------------------------------------------------------------

bool ftp_list(const Url &u, std::vector<gp_vfs_entry> &out, std::string &error) {
  Url dir = u;
  if (dir.path.empty() || dir.path.back() != '/') dir.path += '/';
  for (const char *command : {"MLSD", "LIST"}) {
    CURL *c = curl_for(dir);
    std::string body;
    std::pair<std::string *, size_t> sink{&body, 8u << 20};
    curl_easy_setopt(c, CURLOPT_CUSTOMREQUEST, command);
    curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, to_string);
    curl_easy_setopt(c, CURLOPT_WRITEDATA, &sink);
    curl_easy_setopt(c, CURLOPT_TIMEOUT, 30L);
    const CURLcode rc = curl_easy_perform(c);
    curl_easy_cleanup(c);
    if (rc != CURLE_OK) { error = curl_easy_strerror(rc); continue; }
    size_t start = 0;
    while (start < body.size()) {
      size_t end = body.find('\n', start);
      if (end == std::string::npos) end = body.size();
      std::string line = body.substr(start, end - start);
      start = end + 1;
      if (!line.empty() && line.back() == '\r') line.pop_back();
      if (line.empty()) continue;
      gp_vfs_entry entry;
      if (!strcmp(command, "MLSD")) {  // "type=dir;size=12;modify=20240101120000; name"
        const size_t sp = line.find(' ');
        if (sp == std::string::npos) continue;
        entry.name = line.substr(sp + 1);
        std::string facts = line.substr(0, sp);
        for (char &ch : facts) ch = static_cast<char>(tolower(ch));
        if (facts.find("type=cdir") != std::string::npos || facts.find("type=pdir") != std::string::npos) continue;
        entry.dir = facts.find("type=dir") != std::string::npos;
        const size_t s = facts.find("size=");
        if (s != std::string::npos && !entry.dir) entry.size = atoll(facts.c_str() + s + 5);
      } else {  // unix "drwxr-xr-x 1 user group 4096 Jan 1 12:00 name"
        if (line.size() < 10) continue;
        entry.dir = line[0] == 'd';
        int field = 0;
        size_t i = 0;
        while (i < line.size() && field < 8) {
          while (i < line.size() && line[i] != ' ') i++;
          while (i < line.size() && line[i] == ' ') i++;
          field++;
          if (field == 4 && !entry.dir) entry.size = atoll(line.c_str() + i);
        }
        entry.name = line.substr(i);
        if (line[0] == 'l') entry.name = entry.name.substr(0, entry.name.find(" -> "));
      }
      if (entry.name == "." || entry.name == ".." || entry.name.empty()) continue;
      out.push_back(entry);
    }
    return true;
  }
  return false;
}

bool dav_list(const Url &u, std::vector<gp_vfs_entry> &out, std::string &error) {
  Url dir = u;
  if (dir.path.empty() || dir.path.back() != '/') dir.path += '/';
  CURL *c = curl_for(dir);
  std::string body;
  std::pair<std::string *, size_t> sink{&body, 8u << 20};
  static const char kQuery[] = "<?xml version=\"1.0\"?><d:propfind xmlns:d=\"DAV:\"><d:prop><d:resourcetype/>"
                               "<d:getcontentlength/><d:getlastmodified/><d:getcontenttype/></d:prop></d:propfind>";
  curl_slist *headers = curl_slist_append(nullptr, "Depth: 1");
  headers = curl_slist_append(headers, "Content-Type: application/xml");
  curl_easy_setopt(c, CURLOPT_CUSTOMREQUEST, "PROPFIND");
  curl_easy_setopt(c, CURLOPT_HTTPHEADER, headers);
  curl_easy_setopt(c, CURLOPT_POSTFIELDS, kQuery);
  curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, to_string);
  curl_easy_setopt(c, CURLOPT_WRITEDATA, &sink);
  curl_easy_setopt(c, CURLOPT_TIMEOUT, 30L);
  const CURLcode rc = curl_easy_perform(c);
  long status = 0;
  curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &status);
  curl_slist_free_all(headers);
  curl_easy_cleanup(c);
  if (rc != CURLE_OK) { error = curl_easy_strerror(rc); return false; }
  if (status == 401) { error = "the server refused the user name or password"; return false; }
  if (status != 207) { error = "not a WebDAV folder (HTTP " + std::to_string(status) + ")"; return false; }
  xmlDoc *doc = xmlReadMemory(body.data(), static_cast<int>(body.size()), "dav.xml", nullptr, XML_PARSE_NONET | XML_PARSE_NOERROR);
  if (!doc) { error = "the server's folder list could not be read"; return false; }
  const std::string self = pct_encode_path(dir.path);
  for (xmlNode *r = xmlDocGetRootElement(doc)->children; r; r = r->next) {
    if (r->type != XML_ELEMENT_NODE || strcmp((const char *)r->name, "response")) continue;
    std::string href = text_of(child(r, "href"));
    const size_t scheme = href.find("://");
    if (scheme != std::string::npos) href = href.substr(href.find('/', scheme + 3));
    std::string trimmed = href;
    while (trimmed.size() > 1 && trimmed.back() == '/') trimmed.pop_back();
    std::string me = self;
    while (me.size() > 1 && me.back() == '/') me.pop_back();
    if (pct_decode(trimmed) == pct_decode(me)) continue;
    gp_vfs_entry entry;
    entry.name = pct_decode(trimmed.substr(trimmed.rfind('/') + 1));
    xmlNode *prop = find(r, "prop");
    entry.dir = find(child(prop, "resourcetype"), "collection") != nullptr;
    const std::string length = text_of(child(prop, "getcontentlength"));
    entry.size = entry.dir || length.empty() ? -1 : atoll(length.c_str());
    entry.mime = text_of(child(prop, "getcontenttype"));
    const std::string modified = text_of(child(prop, "getlastmodified"));
    if (!modified.empty()) entry.mtime = curl_getdate(modified.c_str(), nullptr);
    if (!entry.name.empty()) out.push_back(entry);
  }
  xmlFreeDoc(doc);
  return true;
}

// --- DLNA -----------------------------------------------------------------------------------

struct DlnaServer {
  std::string name, control, base;
};
std::mutex g_dlna_lock;
std::vector<DlnaServer> g_dlna;

std::string resolve_url(const std::string &base, const std::string &rel) {
  if (rel.find("://") != std::string::npos) return rel;
  const size_t root = base.find('/', base.find("://") + 3);
  const std::string origin = base.substr(0, root);
  if (!rel.empty() && rel[0] == '/') return origin + rel;
  return base.substr(0, base.rfind('/') + 1) + rel;
}

// M-SEARCH for media servers, then each one's description for its name and ContentDirectory.
void dlna_discover() {
  std::vector<std::string> locations;
  const int fd = socket(AF_INET, SOCK_DGRAM, 0);
  if (fd < 0) return;
  timeval tv{0, 300000};
  setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
  sockaddr_in to{};
  to.sin_family = AF_INET;
  to.sin_port = htons(1900);
  inet_pton(AF_INET, "239.255.255.250", &to.sin_addr);
  static const char kSearch[] = "M-SEARCH * HTTP/1.1\r\nHOST: 239.255.255.250:1900\r\nMAN: \"ssdp:discover\"\r\nMX: 2\r\n"
                                "ST: urn:schemas-upnp-org:device:MediaServer:1\r\n\r\n";
  for (int i = 0; i < 2; i++) sendto(fd, kSearch, sizeof kSearch - 1, 0, reinterpret_cast<sockaddr *>(&to), sizeof to);
  const time_t until = time(nullptr) + 3;
  char buffer[2048];
  while (time(nullptr) < until) {
    const ssize_t n = recv(fd, buffer, sizeof buffer - 1, 0);
    if (n <= 0) continue;
    buffer[n] = 0;
    for (char *line = strtok(buffer, "\r\n"); line; line = strtok(nullptr, "\r\n")) {
      if (strncasecmp(line, "LOCATION:", 9)) continue;
      std::string loc = line + 9;
      loc.erase(0, loc.find_first_not_of(' '));
      if (std::find(locations.begin(), locations.end(), loc) == locations.end()) locations.push_back(loc);
    }
  }
  close(fd);
  std::vector<DlnaServer> found;
  for (const std::string &loc : locations) {
    std::string body, error;
    if (!gp_http_fetch(loc, {}, nullptr, body, 1u << 20, error)) continue;
    xmlDoc *doc = xmlReadMemory(body.data(), static_cast<int>(body.size()), "desc.xml", nullptr, XML_PARSE_NONET | XML_PARSE_NOERROR);
    if (!doc) continue;
    xmlNode *root = xmlDocGetRootElement(doc);
    DlnaServer s;
    s.name = text_of(find(root, "friendlyName"));
    const std::string base = text_of(find(root, "URLBase"));
    s.base = base.empty() ? loc : base;
    for (xmlNode *svc = find(root, "serviceList") ? find(root, "serviceList")->children : nullptr; svc; svc = svc->next) {
      if (svc->type != XML_ELEMENT_NODE) continue;
      if (text_of(child(svc, "serviceType")).find("ContentDirectory") != std::string::npos)
        s.control = resolve_url(s.base, text_of(child(svc, "controlURL")));
    }
    xmlFreeDoc(doc);
    if (!s.control.empty()) found.push_back(s);
  }
  std::lock_guard<std::mutex> lock(g_dlna_lock);
  g_dlna = found;
}

bool dlna_list(const Url &u, std::vector<gp_vfs_entry> &out, std::string &error) {
  if (u.host.empty()) {  // dlna:// - the servers on the network
    dlna_discover();
    std::lock_guard<std::mutex> lock(g_dlna_lock);
    for (size_t i = 0; i < g_dlna.size(); i++) {
      gp_vfs_entry entry;
      entry.name = g_dlna[i].name;
      entry.dir = true;
      entry.url = "dlna://" + std::to_string(i) + "/0";
      out.push_back(entry);
    }
    return true;
  }
  DlnaServer server;
  {
    std::lock_guard<std::mutex> lock(g_dlna_lock);
    const size_t i = static_cast<size_t>(atoi(u.host.c_str()));
    if (i >= g_dlna.size()) { error = "that server is no longer on the network"; return false; }
    server = g_dlna[i];
  }
  const std::string object = u.path.size() > 1 ? u.path.substr(1) : "0";
  std::string escaped;
  for (char ch : object) escaped += ch == '&' ? "&amp;" : ch == '<' ? "&lt;" : std::string(1, ch);
  const std::string soap =
      "<?xml version=\"1.0\"?><s:Envelope xmlns:s=\"http://schemas.xmlsoap.org/soap/envelope/\" "
      "s:encodingStyle=\"http://schemas.xmlsoap.org/soap/encoding/\"><s:Body>"
      "<u:Browse xmlns:u=\"urn:schemas-upnp-org:service:ContentDirectory:1\"><ObjectID>" + escaped +
      "</ObjectID><BrowseFlag>BrowseDirectChildren</BrowseFlag><Filter>*</Filter><StartingIndex>0</StartingIndex>"
      "<RequestedCount>2000</RequestedCount><SortCriteria></SortCriteria></u:Browse></s:Body></s:Envelope>";
  std::string body;
  if (!gp_http_fetch(server.control, {"Content-Type: text/xml; charset=\"utf-8\"",
                                      "SOAPACTION: \"urn:schemas-upnp-org:service:ContentDirectory:1#Browse\""},
                     &soap, body, 16u << 20, error)) return false;
  xmlDoc *doc = xmlReadMemory(body.data(), static_cast<int>(body.size()), "soap.xml", nullptr, XML_PARSE_NONET | XML_PARSE_NOERROR);
  if (!doc) { error = "the server's answer could not be read"; return false; }
  const std::string didl = text_of(find(xmlDocGetRootElement(doc), "Result"));
  xmlFreeDoc(doc);
  xmlDoc *items = xmlReadMemory(didl.data(), static_cast<int>(didl.size()), "didl.xml", nullptr, XML_PARSE_NONET | XML_PARSE_NOERROR | XML_PARSE_HUGE);
  if (!items) return true;
  for (xmlNode *n = xmlDocGetRootElement(items)->children; n; n = n->next) {
    if (n->type != XML_ELEMENT_NODE) continue;
    gp_vfs_entry entry;
    entry.name = text_of(child(n, "title"));
    if (!strcmp((const char *)n->name, "container")) {
      entry.dir = true;
      entry.url = "dlna://" + u.host + "/" + attr_of(n, "id");
    } else {
      for (xmlNode *r = n->children; r; r = r->next) {
        if (r->type != XML_ELEMENT_NODE || strcmp((const char *)r->name, "res")) continue;
        const std::string protocol = attr_of(r, "protocolInfo");
        if (protocol.find("http-get") == std::string::npos) continue;
        entry.url = text_of(r);
        entry.size = attr_of(r, "size").empty() ? -1 : atoll(attr_of(r, "size").c_str());
        const size_t m = protocol.find(':', protocol.find(':') + 1) + 1;
        entry.mime = protocol.substr(m, protocol.find(':', m) - m);
        break;
      }
      if (entry.url.empty()) continue;
    }
    out.push_back(entry);
  }
  xmlFreeDoc(items);
  return true;
}

} // namespace

// --- public: listing ------------------------------------------------------------------------

// What failed, for the log: the kind of address and the reason, which the libraries like to write with
// the server's name, the account or the folder in it.
static void log_failure(const char *what, const Url &u, const std::string &url, std::string error) {
  std::vector<std::string> parts = {u.path, u.host, u.user, u.pass};
  for (size_t at = 1, end; at < u.path.size(); at = end + 1) {   // a share's or a folder's name by itself
    end = std::min(u.path.find('/', at), u.path.size());
    if (end - at > 2) parts.push_back(u.path.substr(at, end - at));
  }
  for (const std::string &part : parts) {
    if (part.size() < 2) continue;
    for (size_t at = 0; (at = error.find(part, at)) != std::string::npos; at += 9) error.replace(at, part.size(), "<private>");
  }
  char place[96];
  gp_log("vfs: %s %s failed: %s", what, eng_log_place(url.c_str(), place, sizeof place), error.c_str());
}

bool gp_vfs_list(const std::string &url, std::vector<gp_vfs_entry> &out, std::string &error) {
  Url u;
  if (!parse(url, u)) { error = "not an address Ghost Play can open"; return false; }
  bool ok = false;
  if (u.scheme == "smb") ok = smb_list(u, out, error);
  else if (u.scheme == "nfs") ok = nfs_list(u, out, error);
  else if (u.scheme == "sftp") ok = sftp_list(u, out, error);
  else if (u.scheme == "ftp" || u.scheme == "ftps") ok = ftp_list(u, out, error);
  else if (u.scheme == "dav" || u.scheme == "davs") ok = dav_list(u, out, error);
  else if (u.scheme == "dlna") ok = dlna_list(u, out, error);
  else error = "unsupported address: " + u.scheme;
  if (!ok) log_failure("list", u, url, error);
  return ok;
}

bool gp_http_fetch(const std::string &url, const std::vector<std::string> &headers, const std::string *body,
                   std::string &out, size_t max_bytes, std::string &error, long *status) {
  curl_start();
  CURL *c = curl_easy_init();
  curl_easy_setopt(c, CURLOPT_URL, url.c_str());
  curl_slist *list = nullptr;
  for (const std::string &h : headers) list = curl_slist_append(list, h.c_str());
  if (list) curl_easy_setopt(c, CURLOPT_HTTPHEADER, list);
  if (body) {
    curl_easy_setopt(c, CURLOPT_POSTFIELDS, body->c_str());
    curl_easy_setopt(c, CURLOPT_POSTFIELDSIZE, static_cast<long>(body->size()));
  }
  std::pair<std::string *, size_t> sink{&out, max_bytes};
  curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, to_string);
  curl_easy_setopt(c, CURLOPT_WRITEDATA, &sink);
  curl_easy_setopt(c, CURLOPT_FOLLOWLOCATION, 1L);
  curl_easy_setopt(c, CURLOPT_ACCEPT_ENCODING, "");
  curl_easy_setopt(c, CURLOPT_CONNECTTIMEOUT, 10L);
  curl_easy_setopt(c, CURLOPT_TIMEOUT, 120L);
  curl_easy_setopt(c, CURLOPT_NOSIGNAL, 1L);
  curl_easy_setopt(c, CURLOPT_USERAGENT, "GhostPlay/1.0");
  tls_options(c, url.rfind("https://", 0) == 0);
  const CURLcode rc = curl_easy_perform(c);
  long code = 0;
  curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &code);
  if (status) *status = code;
  curl_slist_free_all(list);
  curl_easy_cleanup(c);
  if (rc == CURLE_WRITE_ERROR && out.size() >= max_bytes) { error = "the reply is too large"; return false; }
  if (rc != CURLE_OK) { error = curl_easy_strerror(rc); return false; }
  if (code >= 400) { error = "HTTP " + std::to_string(code); return false; }
  return true;
}

// --- public: reading ------------------------------------------------------------------------

struct gp_vfs_file {
  virtual ~gp_vfs_file() = default;
  virtual int64_t read(void *buffer, size_t size) = 0;
  virtual int64_t size() = 0;
  int64_t pos = 0;
};

namespace {

struct SmbFile : gp_vfs_file {
  SmbConn conn;
  smb2fh *fh = nullptr;
  int64_t length = -1;
  uint32_t chunk = 1u << 20;
  ~SmbFile() override { if (fh) smb2_close(conn.ctx, fh); }
  int64_t read(void *buffer, size_t size) override {
    size_t done = 0;
    while (done < size) {
      const uint32_t want = static_cast<uint32_t>(std::min<size_t>(size - done, chunk));
      const int n = smb2_pread(conn.ctx, fh, static_cast<uint8_t *>(buffer) + done, want, pos + done);
      if (n < 0) return done ? static_cast<int64_t>(done) : -1;
      if (n == 0) break;
      done += n;
      if (static_cast<uint32_t>(n) < want) break;
    }
    pos += done;
    return static_cast<int64_t>(done);
  }
  int64_t size() override { return length; }
};

struct NfsFile : gp_vfs_file {
  NfsConn conn;
  nfsfh *fh = nullptr;
  int64_t length = -1;
  ~NfsFile() override { if (fh) nfs_close(conn.ctx, fh); }
  int64_t read(void *buffer, size_t size) override {
    const size_t want = std::min<size_t>(size, 1u << 20);
#ifdef LIBNFS_API_V2
    const int n = nfs_pread(conn.ctx, fh, buffer, want, pos);
#else
    const int n = nfs_pread(conn.ctx, fh, pos, want, buffer);
#endif
    if (n < 0) return -1;
    pos += n;
    return n;
  }
  int64_t size() override { return length; }
};

struct SftpFile : gp_vfs_file {
  SshConn conn;
  LIBSSH2_SFTP_HANDLE *fh = nullptr;
  int64_t length = -1;
  int64_t at = -1;  // where the handle's own offset is
  ~SftpFile() override { if (fh) libssh2_sftp_close(fh); }
  int64_t read(void *buffer, size_t size) override {
    if (at != pos) { libssh2_sftp_seek64(fh, static_cast<libssh2_uint64_t>(pos)); at = pos; }
    size_t done = 0;
    while (done < size) {
      const ssize_t n = libssh2_sftp_read(fh, static_cast<char *>(buffer) + done, size - done);
      if (n < 0) return done ? static_cast<int64_t>(done) : -1;
      if (n == 0) break;
      done += n;
    }
    pos += done;
    at = pos;
    return static_cast<int64_t>(done);
  }
  int64_t size() override { return length; }
};

// FTP, FTPS and WebDAV through one curl transfer that starts again at the new offset after a seek;
// the transfer is paused when the reader has enough and resumed on the next read.
struct CurlFile : gp_vfs_file {
  Url url;
  CURLM *multi = nullptr;
  CURL *easy = nullptr;
  std::string buffer;   // bytes received, not yet handed out
  int64_t at = -1;      // file offset of buffer[0]
  bool finished = false, paused = false;
  CURLcode result = CURLE_OK;
  int64_t length = -1;

  ~CurlFile() override { stop(); if (multi) curl_multi_cleanup(multi); }
  void stop() {
    if (!easy) return;
    curl_multi_remove_handle(multi, easy);
    curl_easy_cleanup(easy);
    easy = nullptr;
  }
  static size_t sink(char *data, size_t size, size_t n, void *user) {
    auto *self = static_cast<CurlFile *>(user);
    if (self->buffer.size() > (4u << 20)) { self->paused = true; return CURL_WRITEFUNC_PAUSE; }
    self->buffer.append(data, size * n);
    return size * n;
  }
  void start(int64_t offset) {
    stop();
    buffer.clear();
    finished = paused = false;
    easy = curl_for(url);
    curl_easy_setopt(easy, CURLOPT_WRITEFUNCTION, sink);
    curl_easy_setopt(easy, CURLOPT_WRITEDATA, this);
    curl_easy_setopt(easy, CURLOPT_RESUME_FROM_LARGE, static_cast<curl_off_t>(offset));
    curl_easy_setopt(easy, CURLOPT_LOW_SPEED_LIMIT, 1L);
    curl_easy_setopt(easy, CURLOPT_LOW_SPEED_TIME, 30L);
    curl_multi_add_handle(multi, easy);
    at = offset;
  }
  bool probe(std::string &error) {
    CURL *c = curl_for(url);
    curl_easy_setopt(c, CURLOPT_NOBODY, 1L);
    curl_easy_setopt(c, CURLOPT_TIMEOUT, 20L);
    const CURLcode rc = curl_easy_perform(c);
    curl_off_t len = -1;
    long code = 0;
    curl_easy_getinfo(c, CURLINFO_CONTENT_LENGTH_DOWNLOAD_T, &len);
    curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &code);
    curl_easy_cleanup(c);
    if (rc != CURLE_OK) { error = curl_easy_strerror(rc); return false; }
    if (code >= 400) { error = "HTTP " + std::to_string(code); return false; }
    length = len;
    multi = curl_multi_init();
    return true;
  }
  int64_t read(void *out, size_t size) override {
    if (length >= 0 && pos >= length) return 0;
    if (!easy || pos < at || pos > at + static_cast<int64_t>(buffer.size()) + (2 << 20)) start(pos);
    for (;;) {
      if (pos >= at && pos < at + static_cast<int64_t>(buffer.size())) {
        const size_t skip = static_cast<size_t>(pos - at);
        const size_t n = std::min(size, buffer.size() - skip);
        memcpy(out, buffer.data() + skip, n);
        buffer.erase(0, skip + n);
        at = pos + n;
        pos += n;
        if (paused) { paused = false; curl_easy_pause(easy, CURLPAUSE_CONT); }
        return static_cast<int64_t>(n);
      }
      if (pos > at && !buffer.empty()) { at += buffer.size(); buffer.clear(); }  // reading ahead to a near offset
      if (finished) return result == CURLE_OK ? 0 : -1;
      if (paused) { paused = false; curl_easy_pause(easy, CURLPAUSE_CONT); }
      int running = 0;
      curl_multi_perform(multi, &running);
      if (!running) {
        int left = 0;
        while (CURLMsg *m = curl_multi_info_read(multi, &left))
          if (m->msg == CURLMSG_DONE) result = m->data.result;
        finished = true;
        continue;
      }
      curl_multi_poll(multi, nullptr, 0, 200, nullptr);
    }
  }
  int64_t size() override { return length; }
};

// A file inside a torrent: reads wait for the engine's pieces (gp_torrent.cpp).
struct TorrentFile : gp_vfs_file {
  gp_torrent_reader *reader = nullptr;
  ~TorrentFile() override { gp_torrent_close(reader); }
  int64_t read(void *buffer, size_t size) override {
    const int64_t n = gp_torrent_read(reader, pos, buffer, size);
    if (n > 0) pos += n;
    return n;
  }
  int64_t size() override { return gp_torrent_size(reader); }
};

} // namespace

int gp_vfs_handles(const char *url) {
  static const char *const kSchemes[] = {"smb://", "nfs://", "sftp://", "ftps://", "dav://", "davs://", "torrent://"};
  for (const char *s : kSchemes)
    if (!strncasecmp(url, s, strlen(s))) return 1;
  return 0;
}

gp_vfs_file *gp_vfs_open(const char *raw, char *error_out, size_t error_size) {
  std::string error;
  Url u;
  gp_vfs_file *result = nullptr;
  if (!strncmp(raw, "torrent://", 10)) {
    auto f = std::make_unique<TorrentFile>();
    f->reader = gp_torrent_open(raw, error);
    if (f->reader) result = f.release();
    u.scheme = "torrent";
  } else if (!parse(raw, u)) {
    error = "not an address Ghost Play can open";
  } else if (u.scheme == "smb") {
    auto f = std::make_unique<SmbFile>();
    std::string share, path;
    split_share(u.path, share, path);
    if (smb_connect(u, share, f->conn, error)) {
      f->fh = smb2_open(f->conn.ctx, path.c_str(), O_RDONLY);
      smb2_stat_64 st{};
      if (!f->fh) error = smb2_get_error(f->conn.ctx);
      else {
        if (smb2_fstat(f->conn.ctx, f->fh, &st) == 0) f->length = static_cast<int64_t>(st.smb2_size);
        f->chunk = std::max<uint32_t>(64u << 10, std::min<uint32_t>(smb2_get_max_read_size(f->conn.ctx), 4u << 20));
        result = f.release();
      }
    }
  } else if (u.scheme == "nfs") {
    auto f = std::make_unique<NfsFile>();
    if (nfs_connect(u, f->conn, error)) {
      if (nfs_open(f->conn.ctx, f->conn.path.c_str(), O_RDONLY, &f->fh) != 0) error = nfs_get_error(f->conn.ctx);
      else {
        nfs_stat_64 st{};
        if (nfs_fstat64(f->conn.ctx, f->fh, &st) == 0) f->length = static_cast<int64_t>(st.nfs_size);
        result = f.release();
      }
    }
  } else if (u.scheme == "sftp") {
    auto f = std::make_unique<SftpFile>();
    if (ssh_connect(u, f->conn, error)) {
      f->fh = libssh2_sftp_open(f->conn.sftp, u.path.c_str(), LIBSSH2_FXF_READ, 0);
      if (!f->fh) error = "the file could not be opened";
      else {
        LIBSSH2_SFTP_ATTRIBUTES attrs{};
        if (libssh2_sftp_fstat(f->fh, &attrs) == 0 && (attrs.flags & LIBSSH2_SFTP_ATTR_SIZE)) f->length = static_cast<int64_t>(attrs.filesize);
        f->at = 0;
        result = f.release();
      }
    }
  } else if (u.scheme == "ftp" || u.scheme == "ftps" || u.scheme == "dav" || u.scheme == "davs") {
    auto f = std::make_unique<CurlFile>();
    f->url = u;
    if (f->probe(error)) result = f.release();
  } else {
    error = "unsupported address: " + u.scheme;
  }
  if (!result) {
    log_failure("open", u, raw, error);
    if (error_out && error_size) snprintf(error_out, error_size, "%s", error.c_str());
  }
  return result;
}

int64_t gp_vfs_read(gp_vfs_file *f, void *buffer, size_t size) { return f ? f->read(buffer, size) : -1; }

int64_t gp_vfs_seek(gp_vfs_file *f, int64_t offset, int whence) {
  if (!f) return -1;
  int64_t next = whence == SEEK_SET ? offset : whence == SEEK_CUR ? f->pos + offset : f->size() >= 0 ? f->size() + offset : -1;
  if (next < 0) return -1;
  f->pos = next;
  return next;
}

int64_t gp_vfs_size(gp_vfs_file *f) { return f ? f->size() : -1; }
void gp_vfs_close(gp_vfs_file *f) { delete f; }

bool gp_vfs_read_all(const std::string &url, std::string &out, size_t max_bytes, std::string &error) {
  if (url.rfind("http://", 0) == 0 || url.rfind("https://", 0) == 0) return gp_http_fetch(url, {}, nullptr, out, max_bytes, error);
  if (!url.empty() && url[0] == '/') {   // a file on a drive (playlists, subtitles)
    FILE *f = std::fopen(url.c_str(), "rb");
    if (!f) { error = "cannot open the file"; return false; }
    // On the heap: a thread's stack on the PS5 can be 64 KB whatever it asked for (forge Ghost-Play #1).
    std::unique_ptr<char[]> chunk_mem(new char[64 * 1024]);
    char (&chunk)[64 * 1024] = *reinterpret_cast<char (*)[64 * 1024]>(chunk_mem.get());
    size_t n;
    while ((n = std::fread(chunk, 1, sizeof chunk, f)) > 0) {
      if (out.size() + n > max_bytes) { error = "the file is too large"; std::fclose(f); return false; }
      out.append(chunk, n);
    }
    std::fclose(f);
    return true;
  }
  char message[256] = {0};
  gp_vfs_file *f = gp_vfs_open(url.c_str(), message, sizeof message);
  if (!f) { error = message; return false; }
  // On the heap: a thread's stack on the PS5 can be 64 KB whatever it asked for (forge Ghost-Play #1).
  std::unique_ptr<char[]> chunk_mem(new char[64 * 1024]);
  char (&chunk)[64 * 1024] = *reinterpret_cast<char (*)[64 * 1024]>(chunk_mem.get());
  for (;;) {
    const int64_t n = gp_vfs_read(f, chunk, sizeof chunk);
    if (n < 0) { error = "read failed"; gp_vfs_close(f); return false; }
    if (n == 0) break;
    if (out.size() + n > max_bytes) { error = "the file is too large"; gp_vfs_close(f); return false; }
    out.append(chunk, n);
  }
  gp_vfs_close(f);
  return true;
}
