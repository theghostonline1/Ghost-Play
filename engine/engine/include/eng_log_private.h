/*
 * eng_log_private.h - what may not be in the log.
 *
 * A player's report carries engine.log to the developer, so addresses, logins,
 * tokens and the names of what was played stay out of it from the start.
 */
#ifndef ENG_LOG_PRIVATE_H
#define ENG_LOG_PRIVATE_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Blanks every address in a log line, in place: "smb://me:pw@nas/Films/a.mkv"
 * becomes "smb://<address>.mkv", a magnet link "magnet:<link>". What stays is
 * what a report needs: the kind of address and of file. `size` is the buffer's;
 * a line that would grow past it is cut. Safe to run twice. */
void eng_log_private(char *line, size_t size);

/* What a path or address is without saying where or what it is called:
 * "smb .mkv, 43 byte name", "/mnt/usb0 .iso, 12 byte name (not ASCII)". For the
 * lines that say what was opened. Returns out. */
const char *eng_log_place(const char *where, char *out, size_t size);

#ifdef __cplusplus
}
#endif

#endif /* ENG_LOG_PRIVATE_H */
