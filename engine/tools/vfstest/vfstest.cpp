// Mac test tool for gp_vfs: vfstest list <url> | vfstest read <url> <offset> <bytes> | vfstest md5 <url>
#include "gp_vfs.h"
#include <CommonCrypto/CommonDigest.h>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
extern "C" void gp_log(const char *fmt, ...) { va_list ap; va_start(ap, fmt); vfprintf(stderr, fmt, ap); va_end(ap); fputc('\n', stderr); }
int main(int argc, char **argv) {
  if (argc < 3) return 2;
  const std::string cmd = argv[1], url = argv[2];
  if (cmd == "list") {
    std::vector<gp_vfs_entry> out; std::string err;
    if (!gp_vfs_list(url, out, err)) { printf("ERROR %s\n", err.c_str()); return 1; }
    for (auto &e : out) printf("%s %12lld %s %s\n", e.dir ? "d" : "-", (long long)e.size, e.name.c_str(), e.url.c_str());
    return 0;
  }
  char err[256] = {0};
  gp_vfs_file *f = gp_vfs_open(url.c_str(), err, sizeof err);
  if (!f) { printf("ERROR %s\n", err); return 1; }
  printf("size %lld\n", (long long)gp_vfs_size(f));
  if (cmd == "read") {
    gp_vfs_seek(f, atoll(argv[3]), SEEK_SET);
    std::vector<unsigned char> buf(atoll(argv[4]));
    int64_t n = gp_vfs_read(f, buf.data(), buf.size());
    printf("read %lld:", (long long)n); for (int i = 0; i < n && i < 16; i++) printf(" %02x", buf[i]); printf("\n");
  } else if (cmd == "md5") {  // whole file in 1 MiB reads, with a backwards seek in the middle
    CC_MD5_CTX ctx; CC_MD5_Init(&ctx);
    std::vector<unsigned char> buf(1 << 20); int64_t total = 0;
    gp_vfs_seek(f, 1 << 21, SEEK_SET); gp_vfs_read(f, buf.data(), 4096); gp_vfs_seek(f, 0, SEEK_SET);
    for (int64_t n; (n = gp_vfs_read(f, buf.data(), buf.size())) > 0;) { CC_MD5_Update(&ctx, buf.data(), (CC_LONG)n); total += n; }
    unsigned char d[16]; CC_MD5_Final(d, &ctx);
    printf("bytes %lld md5 ", (long long)total); for (auto c : d) printf("%02x", c); printf("\n");
  }
  gp_vfs_close(f);
  return 0;
}
