// What a player's report is made of, as far as the engine has it: the log, the helper's own lines and
// the firmware. The interface (app/ghost-play/src/data/report.js) picks from it, blanks and sends it.
#pragma once

#ifdef __cplusplus
extern "C" {
#endif

// The first line of a run in engine.log: version, build and firmware. A report reads only runs that
// begin with it, because an older Ghost Play still wrote addresses and names into the log.
void gp_report_start(void);

// The line for a crash: the signal, the address, what the main thread was doing, and where the code was
// when that can be told. context is the handler's third argument. No allocation, no locks, no stdio.
// Returns out, which ends with a newline.
const char *gp_report_crash_line(int signal, const void *address, const char *phase, const void *context,
                                 const void *code, char *out, unsigned long size);

#ifdef __cplusplus
}

#include <string>
// report.logs {} -> {"firmware","log","cut","helper"}, cut when the log begins earlier than what is here:
// runs on a worker thread.
std::string gp_report_logs();
#endif
