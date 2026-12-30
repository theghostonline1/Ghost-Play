// The PS5 calls the interface host makes, answered on the Mac for the harness.
#include <cstddef>
#include <cstdio>
#include <cstdarg>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <fcntl.h>
#include <set>
#include <unistd.h>

extern "C" {
int sceKernelOpen(const char *path, int flags, int mode) { return open(path, flags, mode); }
// The whole directory in one call, in the PS5's record layout (u32 fileno, u16 reclen, u8 type,
// u8 namlen, name), then 0.
int sceKernelGetdents(int fd, char *buffer, int size) {
  static std::set<int> done;
  if (done.count(fd)) { done.erase(fd); return 0; }
  done.insert(fd);
  DIR *dir = fdopendir(dup(fd));
  if (!dir) return -1;
  int used = 0;
  while (struct dirent *e = readdir(dir)) {
    const int namlen = static_cast<int>(std::strlen(e->d_name));
    const int reclen = (8 + namlen + 1 + 7) & ~7;
    if (used + reclen > size) break;
    char *r = buffer + used;
    std::memset(r, 0, reclen);
    *reinterpret_cast<unsigned *>(r) = 1;
    *reinterpret_cast<unsigned short *>(r + 4) = static_cast<unsigned short>(reclen);
    r[6] = static_cast<char>(e->d_type);
    r[7] = static_cast<char>(namlen);
    std::memcpy(r + 8, e->d_name, namlen);
    used += reclen;
  }
  closedir(dir);
  return used;
}
int sceKernelClose(int fd) { return close(fd); }
int sceUserServiceGetForegroundUser(int *user) { *user = 1; return 0; }
int sceUserServiceGetUserName(int, char *name, std::size_t size) { std::snprintf(name, size, "harness"); return 0; }
int sceKernelSendNotificationRequest(int, void *, std::size_t, int) { return 0; }
int sceKernelGetSystemSwVersion(void *version) { *reinterpret_cast<unsigned *>(static_cast<char *>(version) + 36) = 0x14230000; return 0; }
// The helper, as far as a report asks it (GP_HARNESS_NO_HELPER=1: nothing on its port).
int gp_helper_ask(const char *request, char *reply, std::size_t size) {
  if (std::getenv("GP_HARNESS_NO_HELPER") || std::strcmp(request, "log\n")) return -1;
  std::snprintf(reply, size, "ok helper 3 on firmware 14.23\x1f" "disc: drive opened\x1f" "disc: read stopped at 1048576: Input/output error");
  return 0;
}
void eng_boot_log(const char *fmt, ...);
// Time zone 0 (UTC), no summer time, 24-hour clock.
int sceSystemServiceParamGetInt(int id, int *value) { *value = id == 3 ? 1 : 0; return 0; }
void gp_log(const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  char line[1024];
  std::vsnprintf(line, sizeof line, fmt, ap);
  va_end(ap);
  std::printf("[log] %s\n", line);
  eng_boot_log("GhostPlay: %s", line);   // into the log a report sends, as on the console
}
void gp_ui_vibrate(float, float) {}
}

// The picture controls live in the AGC runtime, which the harness does not have.
extern "C" void eng_agc_set_view_adjust(float, float) {}
extern "C" void eng_agc_upscale_set_mode(int) {}
extern "C" int eng_agc_runtime_set_120hz(int) { return 0; }

// No HDMI on the Mac: a receiver that takes Dolby Digital and DTS, for the Settings line.
extern "C" const char *eng_pt_sink_json(void)
{
  return "{\"name\":\"Harness AVR\",\"formats\":[\"Dolby Digital\",\"DTS\"],\"mask\":5,\"known\":true}";
}
extern "C" void eng_pt_set_allowed(int) {}
extern "C" void eng_pt_request_reopen(void) {}
extern "C" void app_subs_select_second(int) {}
extern "C" void app_subs_set_ass_override(int) {}
extern "C" { volatile int pp_step_frames = 0; }
extern "C" int app_subs_add_external(const char *, const char *, const char *, const char *) { return 1; }
extern "C" void app_subs_select(int) {}

// src/gp_system.c's __wrap_pthread_create records these on the PS5; the Mac keeps its own stacks.
int gp_thread_stack_set = -1;
size_t gp_thread_stack_kb = 0;
