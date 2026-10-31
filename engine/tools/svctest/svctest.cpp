// Mac test tool for Ghost Play's service calls: svctest <call> '<json args>'
#include "gp_services.h"
#include "gp_vfs.h"
#include <chrono>
#include <vector>
#include <unistd.h>
#include <cstdarg>
#include <cstdio>
#include <string>
extern "C" {
#include "cJSON.h"
void gp_log(const char *fmt, ...) { va_list ap; va_start(ap, fmt); vfprintf(stderr, fmt, ap); va_end(ap); fputc('\n', stderr); }
}
int main(int argc, char **argv) {
  for (int i = 1; i + 1 < argc; i += 2) {  // several calls in one process: call json call json ...
    cJSON *args = cJSON_Parse(argv[i + 1]);
    if (std::string(argv[i]) == "read") {  // read {"url","at":[offsets],"bytes"}: timed reads through gp_vfs
      const cJSON *u = cJSON_GetObjectItem(args, "url"), *at = cJSON_GetObjectItem(args, "at"), *b = cJSON_GetObjectItem(args, "bytes");
      char err[256] = {0};
      auto t0 = std::chrono::steady_clock::now();
      gp_vfs_file *f = gp_vfs_open(u->valuestring, err, sizeof err);
      auto ms = [&] { return (long)std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count(); };
      if (!f) { printf("open failed: %s (%ld ms)\n", err, ms()); continue; }
      printf("open %ld ms, size %lld\n", ms(), (long long)gp_vfs_size(f));
      std::vector<char> buf((size_t)b->valuedouble);
      for (const cJSON *o = at->child; o; o = o->next) {
        t0 = std::chrono::steady_clock::now();
        gp_vfs_seek(f, (int64_t)o->valuedouble, SEEK_SET);
        size_t got = 0;
        while (got < buf.size()) { int64_t n = gp_vfs_read(f, buf.data() + got, buf.size() - got); if (n <= 0) break; got += n; }
        printf("read %zu bytes at %.0f in %ld ms: %02x %02x %02x %02x %02x %02x %02x %02x\n", got, o->valuedouble, ms(),
               (unsigned char)buf[0], (unsigned char)buf[1], (unsigned char)buf[2], (unsigned char)buf[3], (unsigned char)buf[4], (unsigned char)buf[5], (unsigned char)buf[6], (unsigned char)buf[7]);
      }
      gp_vfs_close(f);
      cJSON_Delete(args);
      continue;
    }
    if (std::string(argv[i]) == "sleep") { sleep((unsigned)cJSON_GetObjectItem(args, "s")->valuedouble); cJSON_Delete(args); continue; }
    const std::string out = gp_service_call(argv[i], args);
    cJSON_Delete(args);
    printf("%s\n", out.size() > 3000 ? (out.substr(0, 3000) + " ...[" + std::to_string(out.size()) + " bytes]").c_str() : out.c_str());
  }
}
