/* The log a player's report carries: engine/src/eng_boot_log.c and eng_log_private.c as they are, built for the
 * Mac with the log in a folder of the test's own.
 *   test_log write     addresses and logins never reach the file, a big log rolls over at the start only
 *   test_log crash     dies of a real SIGSEGV on a second thread while lines are still queued (run.sh checks the file)
 *   test_log early     the same before the log file was opened: nothing but the handler can write the lines
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include <assert.h>
#include <pthread.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "eng_boot_log.h"
#include "eng_log_private.h"
#include "gp_report.h"

static char s_file[1 << 21];

static const char *file(const char *path)
{
    FILE *f = fopen(path, "rb");
    size_t n = f ? fread(s_file, 1, sizeof s_file - 1, f) : 0;
    if (f)
        fclose(f);
    s_file[n] = 0;
    return s_file;
}

static void is(const char *in, const char *want)
{
    char line[200];
    snprintf(line, sizeof line, "%s", in);
    eng_log_private(line, sizeof line);
    if (strcmp(line, want)) {
        printf("  %s\n  gave %s\n  not  %s\n", in, line, want);
        exit(1);
    }
    eng_log_private(line, sizeof line);     /* a second pass changes nothing */
    assert(!strcmp(line, want));
}

static void place(const char *where, const char *want)
{
    char out[96];
    if (strcmp(eng_log_place(where, out, sizeof out), want)) {
        printf("  %s\n  gave %s\n  not  %s\n", where, out, want);
        exit(1);
    }
}

static void words(void)
{
    is("open smb://me:hunter2@nas.local/Films/a.mkv failed", "open smb://<address>.mkv failed");
    is("Opening 'https://tv.example/live/u1/p1/42.ts?token=abc' for reading", "Opening 'https://<address>.ts' for reading");
    is("two http://a.example/x.m3u8 and http://nas.local", "two http://<address>.m3u8 and http://<address>");
    is("add magnet:?xt=urn:btih:0123456789abcdef&dn=Name now", "add magnet:<link> now");
    is("[tcp @ 0x1] Failed to resolve hostname nas.example.com: not known", "[tcp @ 0x1] Failed to resolve hostname <address>: not known");
    is("net: Could not resolve host: attic", "net: Could not resolve host: <address>");
    is("net: Failed to connect to nas.local port 445", "net: Failed to connect to <address> port 445");
    is("net: Couldn't connect to server; HTTP 0", "net: Couldn't connect to server; HTTP 0");
    is("net: download: attic:8096 refused a connection; new ones spaced", "net: download: <address> refused a connection; new ones spaced");
    is("net: images: art.example.org pinned to 203.0.113.7 from DoH", "net: images: <address> pinned to <address> from DoH");
    is("nothing private: 12.5 s, rc=-5", "nothing private: 12.5 s, rc=-5");
    char tight[24] = "x http://a.b/c.mkv tail";      /* no room to grow: cut, never past the end */
    eng_log_private(tight, sizeof tight);
    assert(strlen(tight) < sizeof tight && !strstr(tight, "a.b"));
    place("smb://me:hunter2@nas/Films/The%20Film.mkv", "smb .mkv, 14 byte name (not plain ASCII)");
    place("/mnt/usb0/Home/Birthday.mp4", "/mnt/usb0 .mp4, 12 byte name");
    place("/data/films/x", "/data, 1 byte name");
    place("torrent://0123456789abcdef0123456789abcdef01234567/3", "torrent, 1 byte name");
    place("magnet:?xt=urn:btih:abc", "magnet");
    place("", "nothing");
}

static void crash_line(void)
{
    /* a stand-in for the handler's ucontext, in FreeBSD's layout and in the padded one */
    char line[320];
    for (int start = 16; start <= 64; start += 48) {
        uint64_t context[64] = {0};
        context[(start + 160) / 8] = 0x4b5a41;
        context[(start + 184) / 8] = (uint64_t)(uintptr_t)line + 4096;
        gp_report_crash_line(11, (void *)0x10, "main:player", context, (void *)0x401000, line, sizeof line);
        assert(strstr(line, "CRASH signal=11 addr=0x10 main thread in main:player rip=0x4b5a41 rsp=0x"));
        assert(strstr(line, " main=0x401000\n"));
    }
    uint64_t nonsense[64] = {0};
    gp_report_crash_line(6, NULL, NULL, nonsense, NULL, line, sizeof line);
    assert(strstr(line, "CRASH signal=6 addr=0x0 main thread in ? main=0x0\n") && !strstr(line, "rip="));
    char tight[40];
    gp_report_crash_line(11, NULL, "main:player", nonsense, NULL, tight, sizeof tight);
    assert(strlen(tight) == sizeof tight - 1 && tight[sizeof tight - 2] == '\n');
}

static void write_log(void)
{
    remove(ENG_LOG_DIR "/engine.log");
    remove(ENG_LOG_DIR "/engine-old.log");
    mkdir(ENG_LOG_DIR, 0777);
    FILE *f = fopen(ENG_LOG_DIR "/engine.log", "w");
    for (int i = 0; i < ENG_LOG_ROLL / 16 + 2; i++)
        fputs("an earlier line\n", f);
    fclose(f);
    eng_boot_log("before the file opens: %s", "ftp://me:secretword@nas/x.iso");
    eng_boot_log_flush();
    eng_boot_log("after: %s", "https://tv.example/get.php?username=me&password=secretword");
    eng_boot_log_flush();
    const char *now = file(ENG_LOG_DIR "/engine.log");
    assert(strstr(now, "before the file opens: ftp://<address>.iso\n") && strstr(now, "after: https://<address>.php\n"));
    assert(!strstr(now, "secretword") && !strstr(now, "tv.example") && !strstr(now, "an earlier line"));
    assert(strstr(file(ENG_LOG_DIR "/engine-old.log"), "an earlier line"));
}

static void on_crash(int sig, siginfo_t *si, void *context)
{
    char line[320];
    gp_report_crash_line(sig, si->si_addr, "main:player", context, (void *)&on_crash, line, sizeof line);
    eng_boot_log_crash(line);
    signal(sig, SIG_DFL);
}

static int s_lines;

static void *die(void *arg)
{
    for (int i = 0; i < s_lines; i++)
        eng_boot_log("queued line %d", i);
    *(volatile int *)arg = 1;
    return NULL;
}

int main(int argc, char **argv)
{
    alarm(20);
    if (argc > 1 && (!strcmp(argv[1], "crash") || !strcmp(argv[1], "early"))) {
        const int early = argv[1][0] == 'e';
        struct sigaction sa;
        memset(&sa, 0, sizeof sa);
        sa.sa_sigaction = on_crash;
        sa.sa_flags = SA_SIGINFO | SA_NODEFER;
        sigaction(SIGSEGV, &sa, NULL);
        sigaction(SIGBUS, &sa, NULL);
        remove(ENG_LOG_DIR "/engine.log");
        eng_boot_log("ghostplay: start");
        if (!early)
            eng_boot_log_flush();
        s_lines = early ? 100 : 2000;       /* a full boot buffer would drop some */
        pthread_t t;
        pthread_create(&t, NULL, die, NULL);
        pthread_join(t, NULL);
        return 1;
    }
    words();
    crash_line();
    write_log();
    puts("log: PASS");
    return 0;
}
