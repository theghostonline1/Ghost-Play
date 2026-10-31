// The console side of PS5 React's host API for Ghost Play (host_api.hpp). Ghost Play runs with the
// sandbox opened by its helper, so paths are the console's own. Network, remote images and interface
// sounds are PS5 React's own modules (gp_net_platform.cpp); archives, packages and browser capture
// are not used by Ghost Play and answer with empty objects.
#include "host_api.hpp"
#include "directory_records.hpp"
#include "gp_ui.h"
#include "text_shaper.hpp"
#ifndef GP_HARNESS
#include "platform/ps5/audio_out.hpp"
#endif

#include <sys/mount.h>
#include <sys/stat.h>
#include <atomic>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <vector>

extern "C" {
void gp_log(const char *fmt, ...);
int sceKernelOpen(const char *path, int flags, int mode);
int sceKernelGetdents(int fd, char *buffer, int size);
int sceKernelClose(int fd);
int sceUserServiceGetForegroundUser(int *user);
int sceUserServiceGetUserName(int user, char *name, std::size_t size);
}

namespace {
struct NotifyRequest {
  char pad[45];
  char message[3075];
};
}

extern "C" int sceKernelSendNotificationRequest(int device, NotifyRequest *request, std::size_t size, int blocking);

namespace host {

const char *platform_name() { return "ps5"; }

// The app's data (FileSystem.dataDir, /download0) lives in /data/ghostplay: once the helper gives
// the process the console's root, the sandbox's own mounts are no longer where /download0 points.
bool resolve_path(const char *path, char *out, std::size_t size) {
  if (path[0] != '/') return false;
  for (const char *part = path; part; part = std::strchr(part + 1, '/'))
    if (part[1] == '.' && part[2] == '.' && (part[3] == '/' || part[3] == '\0')) return false;
  static const char kData[] = "/download0", kCache[] = "/cache0";
#ifdef GP_HARNESS
  static const char kRoot[] = "/tmp/ghostplay-harness";
#else
  static const char kRoot[] = "/data/ghostplay";
#endif
  if (!std::strncmp(path, kData, sizeof kData - 1) && (path[sizeof kData - 1] == '/' || !path[sizeof kData - 1])) {
    mkdir(kRoot, 0777);
    return std::snprintf(out, size, "%s%s", kRoot, path + sizeof kData - 1) < static_cast<int>(size);
  }
  if (!std::strncmp(path, kCache, sizeof kCache - 1) && (path[sizeof kCache - 1] == '/' || !path[sizeof kCache - 1])) {
    char cache[64];
    std::snprintf(cache, sizeof cache, "%s/cache", kRoot);
    mkdir(kRoot, 0777);
    mkdir(cache, 0777);
    return std::snprintf(out, size, "%s%s", cache, path + sizeof kCache - 1) < static_cast<int>(size);
  }
  return std::snprintf(out, size, "%s", path) < static_cast<int>(size);
}

int list_mounts(MountEntry *mounts, int max) {
  struct statfs list[64];
  const int count = getfsstat(list, sizeof list, MNT_NOWAIT);
  int n = 0;
  for (int i = 0; i < count && n < max; i++) {
    std::snprintf(mounts[n].device, sizeof mounts[n].device, "%s", list[i].f_mntfromname);
    std::snprintf(mounts[n].path, sizeof mounts[n].path, "%s", list[i].f_mntonname);
    std::snprintf(mounts[n].type, sizeof mounts[n].type, "%s", list[i].f_fstypename);
    n++;
  }
  return n;
}

bool read_dir(const char *real_path, void (*visit)(const char *name, void *user), void *user) {
  const int fd = sceKernelOpen(real_path, O_RDONLY | O_DIRECTORY, 0);
  if (fd < 0) return false;
  std::vector<char> buffer(64 * 1024);
  int read = 0;
  while ((read = sceKernelGetdents(fd, buffer.data(), static_cast<int>(buffer.size()))) > 0) {
    if (read > static_cast<int>(buffer.size()) ||
        !visit_directory_records(buffer.data(), static_cast<std::size_t>(read), visit, user)) {
      read = -1;
      break;
    }
  }
  sceKernelClose(fd);
  return read == 0;
}

bool disk_usage(const char *real_path, double &total, double &free) {
  struct statfs info;
  if (statfs(real_path, &info) != 0) return false;
  total = static_cast<double>(info.f_blocks) * static_cast<double>(info.f_bsize);
  free = static_cast<double>(info.f_bavail) * static_cast<double>(info.f_bsize);
  return true;
}

void trace(const char *call) { gp_log("ui: native %s", call); }

bool arrange_relaunch(char *error, std::size_t size) {
  std::snprintf(error, size, "Relaunching is not available in Ghost Play");
  return false;
}

void device_info(DeviceInfo &info) { std::snprintf(info.language, sizeof info.language, "en-US"); }

bool foreground_user(User &user) {
  if (sceUserServiceGetForegroundUser(&user.id) != 0) return false;
  sceUserServiceGetUserName(user.id, user.name, sizeof user.name);
  return true;
}

int logged_in_users(User *users, int max) {
  if (max < 1 || !foreground_user(users[0])) return 0;
  return 1;
}

bool notify(const char *message, const char *sub_message) {
  NotifyRequest request;
  std::memset(&request, 0, sizeof request);
  std::snprintf(request.message, sizeof request.message, "%s%s%s", message, sub_message && *sub_message ? "\n" : "",
                sub_message ? sub_message : "");
  return sceKernelSendNotificationRequest(0, &request, sizeof request, 0) == 0;
}

bool open_url(const char *) { return false; }

void set_light_bar(std::uint8_t, std::uint8_t, std::uint8_t) {}
void reset_light_bar() {}
void vibrate(float strength, float seconds) { gp_ui_vibrate(strength, seconds); }
void keep_awake(bool) {}

#ifdef GP_HARNESS
bool start_audio(hui::audio::Mixer &) { return false; }
void stop_audio() {}
#else
// Interface sounds get their own audio port beside the player's.
hui::ps5::AudioOut audio_out;
bool start_audio(hui::audio::Mixer &mixer) { return audio_out.start(mixer); }
void stop_audio() { audio_out.stop(); }
#endif

} // namespace host


JSValue ps5_react_archive_api(JSContext *ctx) { return JS_NewObject(ctx); }
JSValue ps5_react_package_api(JSContext *ctx) { return JS_NewObject(ctx); }
JSValue ps5_react_browser_capture_api(JSContext *ctx) { return JS_NewObject(ctx); }

// The platform layer calls this weak hook when the splash should go; the player hides it itself.
extern "C" void hui_release_splash(void) {}
