// The platform part of PS5 React's network transport (network.hpp) for Ghost Play: a libSceNet
// pool and the console's certificate store. The helper has already opened the sandbox, so there
// is no elevation step. The Mac harness uses the system's curl and certificates.
#include "network.hpp"

extern "C" void gp_log(const char *fmt, ...);

#ifdef GP_HARNESS
namespace network {
bool platform_start(std::string &) { return true; }
void platform_stop() {}
const char *ca_path() { return nullptr; }
void platform_log(const char *line) { gp_log("net: %s", line); }
} // namespace network
#else
#include <cerrno>
#include <fcntl.h>
#include <unistd.h>

extern "C" {
int sceNetInit(void);
int sceNetTerm(void);
int sceNetPoolCreate(const char *, int, int);
int sceNetPoolDestroy(int);
}

namespace network {
namespace {
int pool = -1;
bool initialized = false;
constexpr const char *kCaList = "/system/common/cert/CA_LIST.cer";
} // namespace

bool platform_start(std::string &error) {
  // Opened, not asked: access() is refused to a title (EPERM) whatever the file, which kept the network
  // (and every remote image) off on the console.
  const int ca = open(kCaList, O_RDONLY);
  if (ca < 0) {
    error = "the system certificate store is not readable (errno " + std::to_string(errno) + ")";
    return false;
  }
  close(ca);
  initialized = sceNetInit() == 0;
  pool = sceNetPoolCreate("ghostplay-http", 1024 * 1024, 0);
  if (pool < 0) {
    if (initialized) sceNetTerm();
    initialized = false;
    error = "no libSceNet pool";
    return false;
  }
  return true;
}

void platform_stop() {
  if (pool >= 0) sceNetPoolDestroy(pool);
  if (initialized) sceNetTerm();
  pool = -1;
  initialized = false;
}

const char *ca_path() { return kCaList; }
void platform_log(const char *line) { gp_log("net: %s", line); }
} // namespace network
#endif

#ifndef GP_HARNESS
// zstd (curl's content decoding) declares optional trace hooks as weak symbols; the PS5 converter
// refuses an undefined weak symbol, so they get empty definitions.
extern "C" {
unsigned long long ZSTD_trace_compress_begin(const void *) { return 0; }
void ZSTD_trace_compress_end(unsigned long long, const void *) {}
unsigned long long ZSTD_trace_decompress_begin(const void *) { return 0; }
void ZSTD_trace_decompress_end(unsigned long long, const void *) {}
}
#endif
