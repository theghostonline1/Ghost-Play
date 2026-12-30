/* The helper's answer to "log" (keep() in helper/ghostplay-helper.c, taken from the source by run.sh): one line,
 * the newest lines whole, whatever is said.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "helper_log.inc"

int main(void)
{
    char line[256];
    keep("first");
    assert(!strncmp(s_log, "ok [", 4) && strstr(s_log, "] first\x1f\n"));
    keep("two\nlines");
    assert(strstr(s_log, "] two lines\x1f\n") && strchr(s_log, '\n') == s_log + strlen(s_log) - 1);
    memset(line, 'x', sizeof line - 1);
    line[sizeof line - 1] = 0;
    for (int i = 0; i < 500; i++) {
        snprintf(line, 24, "line %d", i);
        line[strlen(line)] = 'x';
        keep(line);
        assert(strlen(s_log) < sizeof s_log && !strncmp(s_log, "ok [", 4));
        assert(strchr(s_log, '\n') == s_log + strlen(s_log) - 1);
    }
    assert(strstr(s_log, "line 499") && !strstr(s_log, "] first"));
    puts("helper log: PASS");
    return 0;
}
