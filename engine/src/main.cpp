/*
 * Ghost Play (PPSA99461) - the media player of theghostonline.
 *
 * The playback engine (engine/) decodes on the console's hardware and draws
 * the picture with sceAgc. Ghost Play's interface (app/ghost-play, PS5 React)
 * runs in the same process (ui/gp_ui.cpp) and is composited over everything as
 * the overlay layer; it asks for playback through __ghost (ui/gp_bridge.cpp),
 * and keeps running inside the player's loop while a title plays.
 */
#include "eng_jailbreak.h"
#include "app_player.h"
#include "gp_bridge.h"
#include "gp_report.h"
#include "gp_system.h"
#include "gp_ui.h"
#include "ui_canvas.h"
#include "ui_text.h"

#include "eng_adec.h"
#include "eng_agc_runtime.h"
#include "eng_boot_log.h"
#include "eng_boot_trace.h"
#include "eng_direct_mem.h"
#include "eng_hw.h"
#include "eng_vdec.h"
#include "pp_playback.h"

#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <pthread.h>
#include <signal.h>
#include <sys/stat.h>
#include <unistd.h>

extern "C" {
#include <libavutil/cpu.h>
#include <libavutil/log.h>

int sceUserServiceInitialize(void *params);
int sceUserServiceGetLoginUserIdList(int user_ids[4]);
int scePadInit(void);
int sceKernelSendNotificationRequest(int, void *, unsigned long, int);
int sceSystemServiceHideSplashScreen(void);
int sceKernelDebugOutText(int, const char *);
extern int g_ps5_user_id;
extern pp_playback g_pp_pb;
}

namespace engine {
extern int DisplayWidth;
extern int DisplayHeight;
}

namespace {

/* 128 MiB of direct memory for decode surfaces, as the engine sizes it. */
constexpr size_t kDirectMemPool = 128u * 1024u * 1024u;

void notify(const char *text)
{
    struct { char pad[45]; char msg[3075]; } n;
    std::memset(&n, 0, sizeof n);
    std::snprintf(n.msg, sizeof n.msg, "%s", text);
    sceKernelSendNotificationRequest(0, &n, sizeof n, 0);
}

void av_log_to_boot_log(void *, int level, const char *fmt, va_list vl)
{
    if (level > AV_LOG_WARNING)
        return;
    char line[512];
    int n = std::vsnprintf(line, sizeof line, fmt, vl);
    if (n <= 0)
        return;
    if (n >= (int)sizeof line)
        n = (int)sizeof line - 1;
    while (n > 0 && (line[n - 1] == '\n' || line[n - 1] == '\r'))
        line[--n] = '\0';
    if (n)
        eng_bt("ffmpeg[%d]: %s", level, line);
}

void *app_main(void *);

/* The line goes straight into the log file, after everything still queued: a
 * player's report has it, the kernel's own crash report (klog) it has not.
 * With the default action back, the faulting instruction then runs again and
 * that kernel report (registers, backtrace) describes the real fault.
 * Not _exit(): that faults in an app process (SIGSYS). */
void crash_handler(int sig, siginfo_t *si, void *context)
{
    static volatile sig_atomic_t s_told;
    if (!s_told) {      /* a fault in here must not come back here */
        s_told = 1;
        char line[320];
        gp_report_crash_line(sig, si ? si->si_addr : nullptr, gp_phase_now(), context,
                             reinterpret_cast<const void *>(&app_main), line, sizeof line);
        eng_boot_log_crash(line);
        sceKernelDebugOutText(0, line);
    }
    signal(sig, SIG_DFL);
}

void install_crash_handler()
{
    struct sigaction sa;
    std::memset(&sa, 0, sizeof sa);
    sa.sa_sigaction = crash_handler;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = SA_SIGINFO | SA_NODEFER;
    sigaction(SIGSEGV, &sa, nullptr);
    sigaction(SIGBUS, &sa, nullptr);
    sigaction(SIGABRT, &sa, nullptr);
    sigaction(SIGILL, &sa, nullptr);
    sigaction(SIGFPE, &sa, nullptr);
}

/* Display, decoders and controller, in the engine's order: the decoder probes
 * and module loads run before anything else touches the process. */
int init_hardware()
{
    eng_vdec_probe();
    eng_adec_native_probe();
    eng_hw_probe();

    if (eng_agc_runtime_init(engine::DisplayWidth, engine::DisplayHeight, 0) != 0) {
        eng_bt("ghostplay: display init failed");
        return -1;
    }
    eng_agc_runtime_get_size(&engine::DisplayWidth, &engine::DisplayHeight);
    eng_agc_runtime_frame_begin();
    eng_agc_runtime_present();
    eng_bt("ghostplay: display %dx%d", engine::DisplayWidth, engine::DisplayHeight);
    eng_bt("ghostplay: hide splash -> %d", sceSystemServiceHideSplashScreen());

    av_log_set_callback(av_log_to_boot_log);
    av_log_set_level(AV_LOG_WARNING);
    av_force_cpu_flags(0);
    eng_direct_mem_init(kDirectMemPool);

    sceUserServiceInitialize(nullptr);
    scePadInit();
    int users[4] = {0};
    sceUserServiceGetLoginUserIdList(users);
    g_ps5_user_id = users[0];
    eng_bt("ghostplay: user %s", users[0] > 0 ? "signed in" : "not known");
    app_player_init(users[0]);
    return 0;
}

/* Imports the console left NULL (see scripts/build.sh). The weak stand-ins
 * cover the first link pass, before the generated table exists. */
extern "C" __attribute__((weak)) int app_import_count(void) { return 0; }
extern "C" __attribute__((weak)) const char *app_import_null(int) { return nullptr; }

void check_imports()
{
    int missing = 0;
    for (int i = 0; i < app_import_count(); i++)
        if (const char *name = app_import_null(i)) {
            eng_bt("ghostplay: import %s is NULL on this console", name);
            missing++;
        }
    eng_bt("ghostplay: %d imports, %d NULL", app_import_count(), missing);
}

/* Leave the way the PS menu closes an app: playback stopped, the GPU drained
 * and VideoOut closed first. Returning from main runs the libraries' exit
 * code, which faults. */
[[noreturn]] void shutdown_app()
{
    eng_bt("ghostplay: quit");
    pp_playback_shutdown(&g_pp_pb);
    eng_agc_runtime_shutdown();
    eng_boot_log_flush();
    usleep(1000 * 1000);
    const int rc = gp_system_exit_app();
    eng_bt("ghostplay: exit app -> 0x%08x", rc);
    eng_boot_log_flush();
    for (int i = 0; rc == 0 && i < 100; i++)
        usleep(100 * 1000);                     /* ShellUI ends the process */
    kill(getpid(), SIGKILL);
    for (;;)
        usleep(1000 * 1000);
}

/* A plain frame when the interface cannot start. */
void draw_placeholder()
{
    static ui_canvas c;
    static bool ready = c.px || (ui_canvas_init(&c, 1920, 1080) == 0 && ui_text_init() == 0);
    if (!ready)
        return;
    ui_fill_rect(&c, 0, 0, 1920, 1080, UI_RGBA(16, 15, 25, 255));
    ui_fill_rrect(&c, 960 - 72, 400, 144, 144, 34, UI_RGBA(132, 102, 255, 255));
    ui_text_draw_aligned(&c, UI_BOLD, 64.0f, 960, 640, 1, UI_RGBA(244, 242, 250, 255), "Ghost Play", 0);
    eng_agc_runtime_frame_begin();
    eng_agc_runtime_clear_black();
    eng_agc_composite_overlay(1, c.px, 1920, 1080, 1, 1.0f);
    eng_agc_runtime_present();
}

} // namespace

/* Everything runs on one thread with an 8 MiB stack, as PS5 React's own host does: the
 * interface's layout and commit recurse deeply. main itself only waits. */
int main()
{
    install_crash_handler();
    pthread_attr_t attr;
    pthread_t thread;
    pthread_attr_init(&attr);
    pthread_attr_setstacksize(&attr, 8u * 1024u * 1024u);
    const int rc = pthread_create(&thread, &attr, app_main, nullptr);
    pthread_attr_destroy(&attr);
    if (rc != 0)
        notify("Ghost Play: could not start");
    for (;;)
        usleep(1000 * 1000);
}

namespace {

void *app_main(void *)
{
    gp_report_start();
    check_imports();
    if (init_hardware() != 0) {
        notify("Ghost Play: the display could not be started");
        for (;;)
            usleep(1 * 1000 * 1000);
    }
    /* Module loads first (they go through the sandbox's own path), then the
     * helper opens /data and the USB drives. */
    gp_system_preload();
    const int helper = gp_helper_start();
    eng_bt("ghostplay: sandbox %s", eng_jailbreak_self() ? "open" : "closed (retrying)");
    /* Without the helper another jailbreak daemon may have given the real root.
     * /system says so: a sandbox can have /data and still lack the rest. */
    struct stat st;
    if (helper != 0 && stat("/system/common/cert/CA_LIST.cer", &st) != 0)
        notify(gp_helper_problem(helper));
    if (gp_ui_init() != 0) {
        notify("Ghost Play: the interface could not start");
        draw_placeholder();
        for (;;)
            usleep(1000 * 1000);
    }
    bool first = true;
    gp_watchdog_start();
    for (;;) {
        gp_phase("main:ui");
        const bool changed = gp_ui_tick() != 0;
        if (char *request = gp_bridge_take_open()) {
            /* Blocks for the whole playback; the interface keeps running inside it. */
            gp_phase("main:player");
            app_player_run(request);
            std::free(request);
            first = true;
            continue;
        }
        if (gp_ui_exit_requested())
            shutdown_app();
        if (changed || first) {
            gp_phase("main:present");
            eng_agc_runtime_frame_begin();
            eng_agc_runtime_clear_black();
            eng_agc_composite_overlay(1, gp_ui_canvas(), GP_UI_W, GP_UI_H, 1, 1.0f);
            eng_agc_runtime_present();
            first = false;
        } else {
            gp_phase("main:idle");
            usleep(8 * 1000);
        }
        gp_phase("main:jailbreak");
        eng_jailbreak_poll();
    }
    return nullptr;
}

} // namespace
