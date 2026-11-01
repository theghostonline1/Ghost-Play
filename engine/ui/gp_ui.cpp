// Ghost Play's interface host (gp_ui.h): PS5 React's PS5 render loop - controller, script, layout,
// raster - with the pixels going to the player's overlay layer instead of a GL presenter.
#include "image_loader.hpp"
#include "network.hpp"
#include "text_shaper.hpp"
#include <sys/stat.h>
#include <unistd.h>
#include "gp_ui.h"
#include "gp_ui_backend.h"
#include "gp_bridge.h"

#include "actions.hpp"
#include "input_script.hpp"
#include "app_config.hpp"
#include "core/input.hpp"
#include "host_api.hpp"
#include "js_heap.hpp"
#include "platform/ps5/pad.hpp"
#include "platform/ps5/system.hpp"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <sys/stat.h>
#include <iterator>
#include <span>
#include <utility>

extern "C" {
#include "er_runtime.h"
#include "er_scene.h"
#include "native_renderer.h"
void er_register_assets(void);
void gp_log(const char *fmt, ...);
void gp_phase(const char *phase);
extern const char proof_bundle[];
extern const unsigned long proof_bundle_length;
int app_shot_write(const char *path);
}

bool ps5_react_start_images();
bool ps5_react_start_sound();

namespace {

hui::ps5::Pad g_pad;
hui::InputTracker g_tracker;
hui::PadSample g_samples[64];
GcScheduler g_gc(hui::sys::monotonic_us);
bool g_ready = false;
std::int64_t g_previous = 0;

void react_log(const char *line) { gp_log("ui: %s", line); }

// Indexed like kButtonNames.
constexpr hui::Action kButtonActions[] = {
  hui::Action::up, hui::Action::down, hui::Action::left, hui::Action::right,
  hui::Action::confirm, hui::Action::back, hui::Action::north, hui::Action::west,
  hui::Action::page_prev, hui::Action::page_next, hui::Action::jump_prev, hui::Action::jump_next,
  hui::Action::l3, hui::Action::r3, hui::Action::menu, hui::Action::touch,
};
static_assert(std::size(kButtonActions) == std::size(kButtonNames));

// Buttons delivered to the interface as actions; the D-pad and left stick come through input.nav.
constexpr std::pair<hui::Action, HostAction> kExtraActions[] = {
  {hui::Action::confirm, HostAction::confirm}, {hui::Action::back, HostAction::back},
  {hui::Action::page_prev, HostAction::l1}, {hui::Action::page_next, HostAction::r1},
  {hui::Action::jump_prev, HostAction::l2}, {hui::Action::jump_next, HostAction::r2},
  {hui::Action::north, HostAction::triangle}, {hui::Action::west, HostAction::square},
  {hui::Action::menu, HostAction::options},
};

GamepadState gamepad_state(const hui::InputFrame &input) {
  GamepadState state;
  state.connected = input.connected;
  state.left_x = input.stick_x; state.left_y = input.stick_y;
  state.right_x = input.stick2_x; state.right_y = input.stick2_y;
  state.l2 = input.trigger_l; state.r2 = input.trigger_r;
  for (std::size_t i = 0; i < std::size(kButtonActions); ++i)
    if (input.is_held(kButtonActions[i])) state.buttons |= 1u << i;
  return state;
}

const char *nav_action(hui::Direction direction) {
  switch (direction) {
    case hui::Direction::up: return action_name(HostAction::up);
    case hui::Direction::down: return action_name(HostAction::down);
    case hui::Direction::left: return action_name(HostAction::left);
    case hui::Direction::right: return action_name(HostAction::right);
    default: return nullptr;
  }
}

bool dispatch(const char *action) {
  g_gc.input(hui::sys::monotonic_us());
  JSContext *ctx = er_runtime_context();
  JSValue global = JS_GetGlobalObject(ctx);
  JSValue fn = JS_GetPropertyStr(ctx, global, "__ps5ReactDispatch");
  JSValue value = JS_NewString(ctx, action);
  JSValue result = JS_Call(ctx, fn, global, 1, &value);
  const bool ok = !JS_IsException(result);
  if (!ok) {
    JSValue error = JS_GetException(ctx);
    const char *message = JS_ToCString(ctx, error);
    gp_log("ui: input exception: %s", message ? message : "unknown");
    if (message) JS_FreeCString(ctx, message);
    JS_FreeValue(ctx, error);
  }
  JS_FreeValue(ctx, result); JS_FreeValue(ctx, value);
  JS_FreeValue(ctx, fn); JS_FreeValue(ctx, global);
  return ok;
}

// Test runs: an app folder with a dev/ directory (a build never has one) takes commands from
// dev/commands.txt, lines "<sequence> <steps>" in PS5 React's InputScript syntax (actions, wait:<ms>,
// shot:<name> for dev/<name>.bmp of the whole frame, quit), as PS5 React's own host does. Lines
// present at launch are skipped.
std::string g_dev;
InputScript g_script;
unsigned long long g_last_sequence = 0;
std::int64_t g_next_poll = 0;
std::string g_pending;
bool g_quit = false;

void read_commands(bool queue) {
  FILE *file = std::fopen((g_dev + "/commands.txt").c_str(), "rb");
  if (!file) return;
  char text[4096] = {};
  text[std::fread(text, 1, sizeof text - 1, file)] = '\0';
  std::fclose(file);
  for (char *line = std::strtok(text, "\n"); line; line = std::strtok(nullptr, "\n")) {
    char *steps = nullptr;
    const unsigned long long sequence = std::strtoull(line, &steps, 10);
    if (steps == line || sequence <= g_last_sequence) continue;
    steps += std::strspn(steps, " \t");
    g_last_sequence = sequence;
    if (!queue) continue;
    gp_log("ui: command: %s", steps);
    g_pending += steps;
    g_pending += ' ';
  }
}

void dev_start() {
  static const char *const dirs[] = {"/data/homebrew/PPSA99461/dev", "/app0/dev"};
  for (const char *dir : dirs) {
    struct stat info;
    if (stat(dir, &info) == 0 && S_ISDIR(info.st_mode)) {
      g_dev = dir;
      read_commands(false);
      gp_log("ui: test commands from %s", dir);
      return;
    }
  }
}

// The next scripted action due now, or nullptr.
const char *dev_poll(std::int64_t now) {
  if (g_dev.empty()) return nullptr;
  if (now >= g_next_poll) {
    g_next_poll = now + 1000000;
    read_commands(true);
    if (!g_pending.empty() && g_script.done()) {
      char error[160];
      if (!g_script.parse(g_pending.c_str(), error, sizeof error)) gp_log("ui: command ignored: %s", error);
      g_pending.clear();
    }
  }
  return g_script.next(static_cast<std::uint64_t>(now / 1000));
}

// The PS5 React host API, then Ghost Play's own: the player and the console's files (__ghost).
void install_globals(JSContext *ctx) {
  ps5_react_install_host_api(ctx);
  gp_bridge_install(ctx);
}

} // namespace

extern "C" int gp_ui_init(void) {
  if (gp_ui_backend_init(GP_UI_W, GP_UI_H) != 0) {
    gp_log("ui: no memory for the canvas");
    return -1;
  }
  gp_log("ui: pad open=%d", g_pad.open());
  // PS5 React's network transport, remote images (cached under /data/ghostplay/cache) and sounds.
  images::set_cache_bytes(48u << 20);
  const bool net = network::start();
  if (!net) {
    std::string why;  // a refused request carries the reason the transport did not start
    network::enqueue({}, why);
    gp_log("ui: network failed: %s", why.c_str());
  }
  gp_log("ui: network=%d images=%d sound=%d", net, net && ps5_react_start_images(), ps5_react_start_sound());
  ErRuntimeConfig config = {};
  config.screen_width = GP_UI_W;
  config.screen_height = GP_UI_H;
  config.screen_scale = 2;
  config.log = react_log;
  config.max_stack_size = 1024 * 1024;
  config.memory_limit = kJsMemoryLimit;
  config.malloc_functions = js_heap_functions();
  config.install_host_globals = install_globals;
  config.extra_intrinsics = PS5_REACT_JS_INTRINSICS;  // app.json "jsIntrinsics"
  if (!er_runtime_init(&config)) {
    gp_log("ui: runtime init failed");
    return -1;
  }
  er_register_assets();
  // Fonts for text the baked ones cannot draw, packaged in the title folder. Fonts load on first use,
  // after the helper has changed the process root: /app0 is gone then and /mnt/sandbox is root's only
  // (0770), so the title folder is looked for where ShadowMount+ installs from.
  static const char *const kFonts[] = {
      "/data/homebrew/PPSA99461/fonts", "/mnt/ext1/homebrew/PPSA99461/fonts", "/mnt/ext0/homebrew/PPSA99461/fonts",
      "/mnt/usb0/homebrew/PPSA99461/fonts", "/mnt/usb1/homebrew/PPSA99461/fonts", "/mnt/usb2/homebrew/PPSA99461/fonts",
      "/mnt/usb3/homebrew/PPSA99461/fonts", "/mnt/sandbox/PPSA99461_000/app0/fonts", "/app0/fonts"};
  for (const char *dir : kFonts) {
    struct stat st;   // not access(): a title gets EPERM from it for any path
    if (stat(dir, &st) != 0 || !S_ISDIR(st.st_mode)) continue;
    text_shaper::install(dir, [](const char *line) { gp_log("ui: %s", line); });
    gp_log("ui: fonts from %s", dir);
    break;
  }
  if (!er_runtime_load_source(proof_bundle, proof_bundle_length, "app.jsx.bundle")) {
    gp_log("ui: bundle failed: %s", er_runtime_last_error());
    return -1;
  }
  g_previous = hui::sys::monotonic_us();
  dev_start();
  g_ready = true;
  gp_log("ui: ready");
  return 0;
}

extern "C" int gp_ui_tick(void) {
  if (!g_ready) return 0;
  const std::int64_t now = hui::sys::monotonic_us();
  // One interface frame per display frame: the player's loop comes round every few milliseconds.
  if (now - g_previous < 15000) return 0;
  gp_phase("ui:pad");
  const auto count = g_pad.read(g_samples);
  const auto input = g_tracker.update(std::span<const hui::PadSample>(g_samples, count), now);
  g_pad.tick(static_cast<float>(now - g_previous) / 1000000.0f);
  ps5_react_set_gamepad(gamepad_state(input));
  bool ok = true;
  gp_phase("ui:dispatch");
  if (const char *direction = nav_action(input.nav)) ok = dispatch(direction);
  for (const auto &[button, action] : kExtraActions)
    if (ok && input.is_pressed(button)) ok = dispatch(action_name(action));
  gp_phase("ui:script");
  if (const char *action = dev_poll(now)) {
    gp_log("ui: script: %s", action);
    if (!std::strcmp(action, "quit")) g_quit = true;
    else if (!std::strncmp(action, "shot:", 5)) app_shot_write((g_dev + "/" + (action + 5) + ".bmp").c_str());
    else dispatch(action);
  }
  gp_phase("ui:pump");
  er_runtime_pump();
  gp_phase("ui:frame");
  // Motion advances by whole vblanks, not by the loop's jittery wall-clock interval.
  const std::int64_t vblanks = std::max<std::int64_t>(1, (now - g_previous + 8333) / 16667);
  if (!ps5_react_frame(er_runtime_context(), vblanks * 1000.0 / 60.0)) gp_log("ui: frame callback exception");
  gp_phase("ui:commit");
  er_commit();
  if (*er_runtime_last_error()) gp_log("ui: %s", er_runtime_last_error());
  gp_phase("ui:gc");
  if (const char *line = g_gc.frame(JS_GetRuntime(er_runtime_context()), hui::sys::monotonic_us()))
    gp_log("ui: %s", line);
  gp_phase("ui:tick");
  embedded_renderer_tick(static_cast<std::uint32_t>(std::clamp<std::int64_t>((now - g_previous) / 1000, 0, 50)));
  g_previous = now;
  int y0 = 0, y1 = 0;
  return gp_ui_backend_take_dirty(&y0, &y1);
}

extern "C" const uint32_t *gp_ui_canvas(void) { return gp_ui_backend_canvas(); }

extern "C" int gp_ui_exit_requested(void) { return ps5_react_exit_requested() || g_quit ? 1 : 0; }

extern "C" void gp_ui_vibrate(float strength, float seconds) { g_pad.rumble(strength, seconds); }

extern "C" void gp_ui_shutdown(void) {
  if (!g_ready) return;
  g_ready = false;
  er_runtime_shutdown();
  gp_ui_backend_destroy();
  g_pad.close();
}
