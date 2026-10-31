/* Ghost Play's network file systems: list folders and read files on SMB, NFS, SFTP, FTP/FTPS,
 * WebDAV and DLNA servers by URL, for the interface (browse) and the player (a seekable input).
 *
 *   smb://[domain;]user:pass@host/share/path     nfs://host/export/path
 *   sftp://user:pass@host[:port]/path             ftp:// ftps:// (explicit TLS) user:pass@host/path
 *   dav:// davs:// user:pass@host[:port]/path     dlna:// (servers) dlna://<server>/<object id>
 *
 * Every call blocks; each open file has its own connection, so the player's thread and the
 * interface never share one. */
#pragma once
#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
#include <string>
#include <vector>

struct gp_vfs_entry {
  std::string name;
  std::string url;    /* for DLNA items, the server's direct http URL; otherwise empty */
  bool dir = false;
  int64_t size = -1;
  int64_t mtime = 0;  /* seconds since the epoch, 0 when unknown */
  std::string mime;
};

bool gp_vfs_list(const std::string &url, std::vector<gp_vfs_entry> &out, std::string &error);
/* A whole small file (subtitles, playlists, NFO) as bytes, up to max_bytes. */
bool gp_vfs_read_all(const std::string &url, std::string &out, size_t max_bytes, std::string &error);
/* HTTP(S) GET (or POST with a body) into memory, with extra "Name: value" header lines. */
bool gp_http_fetch(const std::string &url, const std::vector<std::string> &headers, const std::string *body,
                   std::string &out, size_t max_bytes, std::string &error, long *status = nullptr);
extern "C" {
#endif

typedef struct gp_vfs_file gp_vfs_file;
/* 1 when the player should read this URL through gp_vfs rather than FFmpeg's own protocols. */
int gp_vfs_handles(const char *url);
gp_vfs_file *gp_vfs_open(const char *url, char *error, size_t error_size);
/* Bytes read, 0 at the end, negative on error. */
int64_t gp_vfs_read(gp_vfs_file *file, void *buffer, size_t size);
/* whence: SEEK_SET, SEEK_CUR or SEEK_END; returns the new position or negative. */
int64_t gp_vfs_seek(gp_vfs_file *file, int64_t offset, int whence);
int64_t gp_vfs_size(gp_vfs_file *file);
void gp_vfs_close(gp_vfs_file *file);

#ifdef __cplusplus
}
#endif
