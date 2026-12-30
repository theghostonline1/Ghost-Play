#pragma once
/*
 * Ghost Play's system pieces: closing the app the way the PS menu does, and
 * the helper payload that opens the sandbox (/data, USB drives) and finds
 * exports on firmware without a table.
 */
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Binds what the import table cannot name. Run before the sandbox opens:
 * the libraries load through the sandbox's own path. */
void gp_system_preload(void);

/* sceShellCoreUtilExitApp, or -1 when it could not be bound. */
int gp_system_exit_app(void);

/* One line to the helper (127.0.0.1:9089), its one-line answer in reply. */
int gp_helper_ask(const char *req, char *reply, size_t size);

/* Starts the helper carried in /app0 through the ELF loader (port 9021) when
 * none answers. 0 once one answers, else why there is none. */
enum { GP_HELPER_NO_LOADER = -1, GP_HELPER_SILENT = -2 };
int gp_helper_start(void);

/* What the TV says about gp_helper_start's answer, NULL for 0. */
const char *gp_helper_problem(int started);

/* A line in the app's log (eng_bt), for code built outside the engine's headers. */
void gp_log(const char *fmt, ...);

/* The main thread's watchdog: gp_phase marks what the main thread is doing; a
 * thread logs the phase once the main thread has stayed in one for 2 s, and how
 * long it stayed when it moves on. */
void gp_watchdog_start(void);
void gp_phase(const char *phase);
const char *gp_phase_now(void);

#ifdef __cplusplus
}
#endif
