// A desktop run of Ghost Play's interface host (tools/ui-harness/build.sh): the PS5 React runtime,
// the interface bundle and ui/gp_ui_backend.c, driven by a script of controller actions, with a
// stand-in for the player. It writes the overlay canvas (premultiplied RGBA, as the player gets it)
// at named points, so the interface's pixels and the holes it leaves for the video can be checked
// on the Mac before the console runs it.
//
//   harness <bundle.js> <out dir> <step>...   step: an action (down, confirm, ...), wait:<frames>,
//                                             shot:<name>
#include "gp_bridge.h"
#include "image_loader.hpp"
#include "network.hpp"
#include "text_shaper.hpp"
#include "gp_report.h"
#include "gp_ui_backend.h"
#include "host_api.hpp"
#include "js_heap.hpp"

#include <chrono>
#include <thread>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>

extern "C" {
#include "er_runtime.h"
#include "er_scene.h"
#include "native_renderer.h"
void er_register_assets(void);
void eng_boot_log_flush(void);
void gp_log(const char *fmt, ...);
}

namespace {

std::int64_t now_us() {
  using namespace std::chrono;
  return duration_cast<microseconds>(steady_clock::now().time_since_epoch()).count();
}

void react_log(const char *line) { gp_log("ui: %s", line); }

void install_globals(JSContext *ctx) {
  ps5_react_install_host_api(ctx);
  gp_bridge_install(ctx);
}

bool dispatch(const char *action) {
  JSContext *ctx = er_runtime_context();
  JSValue global = JS_GetGlobalObject(ctx);
  JSValue fn = JS_GetPropertyStr(ctx, global, "__ps5ReactDispatch");
  JSValue value = JS_NewString(ctx, action);
  JSValue result = JS_Call(ctx, fn, global, 1, &value);
  const bool ok = !JS_IsException(result);
  if (!ok) {
    JSValue error = JS_GetException(ctx);
    const char *message = JS_ToCString(ctx, error);
    std::printf("[harness] input exception: %s\n", message ? message : "?");
    if (message) JS_FreeCString(ctx, message);
    JS_FreeValue(ctx, error);
  }
  JS_FreeValue(ctx, result); JS_FreeValue(ctx, value); JS_FreeValue(ctx, fn); JS_FreeValue(ctx, global);
  return ok;
}

// The player stand-in: a title that plays for ten minutes from where it was asked to open.
double g_position = -1;
std::string g_title, g_music;

void player_frame() {
  if (char *request = gp_bridge_take_open()) {
    std::printf("[harness] player.open %s\n", request);
    g_title = "Big Buck Bunny";
    // A song (an audio file): the engine's music block, tags from the file name.
    g_music.clear();
    if (const char *u = std::strstr(request, "\"url\":\"")) {
      std::string url(u + 7);
      url = url.substr(0, url.find('"'));
      const std::string ext = url.substr(url.rfind('.') + 1);
      if (ext == "mp3" || ext == "flac" || ext == "m4a" || ext == "ogg") {
        std::string name = url.substr(url.rfind('/') + 1);
        name = name.substr(0, name.rfind('.'));
        g_music = ",\"music\":{\"title\":\"" + name + "\",\"artist\":\"Ghost Play\",\"album\":\"Test Album\",\"cover\":\"\"}";
      }
    }
    g_position = 0;
    gp_bridge_set_playing(1);
    std::free(request);
    if (const char *why = std::getenv("GP_HARNESS_PLAY_ERROR")) {   // nothing plays: the page that says so
      g_position = -1;
      gp_log("player: error: %s", why);
      gp_bridge_set_state(("{\"open\":false,\"state\":\"error\",\"position\":0,\"duration\":0,\"error\":\"" + std::string(why) + "\"}").c_str());
      gp_bridge_set_playing(0);
    }
  }
  for (gp_cmd c; gp_bridge_next_command(&c);) {
    std::printf("[harness] command %d index=%d value=%.2f\n", c.kind, c.index, c.value);
    if (c.kind == GP_CMD_STOP) {
      g_position = -1;
      gp_bridge_set_playing(0);
      gp_bridge_set_state("{\"open\":false,\"state\":\"stopped\",\"position\":0,\"duration\":600,\"error\":\"\"}");
    }
  }
  if (g_position < 0) return;
  g_position += 1.0 / 60.0;
  char state[2048];
  std::snprintf(state, sizeof state,
                "{\"open\":true,\"state\":\"playing\",\"position\":%.3f,\"duration\":600,\"buffered\":%.3f,"
                "\"buffering\":false,\"switching\":false,\"view\":0,\"subDelayMs\":0,\"subIndex\":-1,\"audioIndex\":0,"
                "\"title\":\"%s\",\"quality\":\"2160p · HDR10 · HEVC · E-AC-3 5.1\",\"error\":\"\","
                "\"audio\":[{\"lang\":\"eng\",\"title\":\"\",\"codec\":\"E-AC-3\",\"channels\":\"5.1\"}],"
                "\"subs\":[{\"id\":0,\"lang\":\"eng\",\"title\":\"\",\"codec\":\"subrip\",\"forced\":false,\"bitmap\":false}],"
                "\"chapters\":[{\"t\":0,\"title\":\"\"},{\"t\":120,\"title\":\"\"},{\"t\":300,\"title\":\"\"}]%s}",
                g_position, g_position + 30, g_title.c_str(), g_music.c_str());
  gp_bridge_set_state(state);
}

void write_canvas(const std::string &path) {
  std::ofstream out(path, std::ios::binary);
  out.write(reinterpret_cast<const char *>(gp_ui_backend_canvas()), 1920 * 1080 * 4);
}

} // namespace

bool ps5_react_start_images();

int main(int argc, char **argv) {
  if (argc < 3) {
    std::fprintf(stderr, "usage: harness <bundle.js> <out dir> <step>...\n");
    return 2;
  }
  setvbuf(stdout, nullptr, _IOLBF, 0);  // line by line, so a log file shows progress while it runs
  std::ifstream file(argv[1], std::ios::binary);
  std::stringstream bundle;
  bundle << file.rdbuf();
  const std::string source = bundle.str();
  const std::string out = argv[2];

  gp_report_start();
  eng_boot_log_flush();
  if (gp_ui_backend_init(1920, 1080) != 0) return 1;
  images::set_cache_bytes(48u << 20);
  const bool net = network::start();
  std::printf("[harness] network=%d images=%d\n", net, net && ps5_react_start_images());
  ErRuntimeConfig config = {};
  config.screen_width = 1920;
  config.screen_height = 1080;
  config.screen_scale = 2;
  config.log = react_log;
  config.max_stack_size = 1024 * 1024;
  config.memory_limit = kJsMemoryLimit;
  config.malloc_functions = js_heap_functions();
  config.install_host_globals = install_globals;
  config.extra_intrinsics = 1;  // date
  if (!er_runtime_init(&config)) return 1;
  er_register_assets();
  text_shaper::install(GP_HARNESS_FONTS, [](const char *line) { std::printf("[harness] %s\n", line); });
  if (!er_runtime_load_source(source.c_str(), source.size(), "app.jsx.bundle")) {
    std::printf("[harness] bundle failed: %s\n", er_runtime_last_error());
    return 1;
  }
  int frames = 0, redrawn = 0;
  // GP_HARNESS_REALTIME=1 paces frames at 60 a second, so network replies arrive in step with the
  // interface's timers as on the console; without it the harness runs as fast as it can.
  const bool realtime = std::getenv("GP_HARNESS_REALTIME") != nullptr;
  auto frame = [&]() {
    if (realtime) {
      static auto next = std::chrono::steady_clock::now();
      next += std::chrono::microseconds(16667);
      std::this_thread::sleep_until(next);
    }
    er_runtime_pump();
    ps5_react_frame(er_runtime_context(), 1000.0 / 60.0);
    er_commit();
    if (*er_runtime_last_error()) std::printf("[harness] error: %s\n", er_runtime_last_error());
    embedded_renderer_tick(16);
    player_frame();
    int y0 = 0, y1 = 0;
    if (gp_ui_backend_take_dirty(&y0, &y1)) redrawn++;
    frames++;
  };
  for (int i = 0; i < 150; i++) frame();  // the splash
  for (int a = 3; a < argc; a++) {
    const std::string step = argv[a];
    if (step.rfind("wait:", 0) == 0) {
      for (int i = 0, n = std::atoi(step.c_str() + 5); i < n; i++) frame();
    } else if (step.rfind("shot:", 0) == 0) {
      write_canvas(out + "/" + step.substr(5) + ".rgba");
      std::printf("[harness] shot %s after %d frames (%d redrawn)\n", step.c_str() + 5, frames, redrawn);
    } else {
      dispatch(step.c_str());
      for (int i = 0; i < 20; i++) frame();
    }
  }
  er_runtime_shutdown();
  eng_boot_log_flush();
  std::fflush(stdout);
  std::_Exit(0);  // the picture loader's thread still runs: it must not outlive its own mutex
}
