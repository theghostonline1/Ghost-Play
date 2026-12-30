/*
 * ghostplay-helper - Ghost Play's resident helper payload.
 *
 * An app is jailed: /data and USB drives do not resolve inside it. Ghost Play
 * plays videos from those places, so this helper gives the Ghost Play process
 * (title PPSA99461) the real root directory, the way etaHEN's jailbreak
 * daemon does for homebrew media players.
 *
 * Only when Ghost Play asks: it connects to 127.0.0.1:9089 and sends
 * "unjail <pid>" once it has loaded every system module it needs, and
 * "elevate <pid> <level>" when it starts hand tracking (see elevate()), and
 * "resolve ..." on a firmware it has no export table for (see resolve()), and
 * "disc" when it reads a disc drive (see disc()), and "statfs <path>" for what
 * a title may not ask itself (see space()).
 * "ping" answers "ok", to see that it is running, and "version" "ok <n>", so
 * a newer Ghost Play can replace an older helper (VERSION). "log" answers what
 * this helper has said, for the report a player sends (see keep()). Library
 * loads go through the sandbox's /<random word>/common/lib path, which does
 * not exist under the real root, so a process unjailed while it is still
 * starting fails to start (PRX_PROCESS_STARTUP_FAILURE).
 *
 * Ghost Play carries it (/app0/ghostplay-helper.elf) and sends it to the ELF loader
 * on port 9021 when none is running; loading it by hand (nc <ps5> 9021 <
 * ghostplay-helper.elf, or the autoloader) still works. A second copy replaces
 * the first.
 */
#include <signal.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/mount.h>
#include <sys/stat.h>
#include <sys/sysctl.h>
#include <time.h>
#include <unistd.h>

#include <ps5/kernel.h>
#include <ps5/klog.h>

#define TITLE "PPSA99461"
#define NAME  "ghostplay-helper"
#define PORT  9089
#define VERSION 3   /* 2: disc, 3: log */
#define STR(x) #x
#define TOSTR(x) STR(x)

typedef struct app_info {
    uint32_t app_id;
    uint64_t unknown1;
    char     title_id[14];
    char     unknown2[0x3c];
} app_info_t;
int sceKernelGetAppInfo(pid_t pid, app_info_t *info);
int sceKernelSendNotificationRequest(int, void *, unsigned long, int);

/* The last lines this helper said, for "log": Ghost Play can't read the kernel
 * log, and a file would have to be shared between two users. The reply is one
 * line, so \x1f stands between them. */
static char s_log[8192] = "ok ";
static size_t s_log_len = 3;

static void keep(const char *line)
{
    char entry[320];
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);        /* the clock of Ghost Play's own log */
    int n = snprintf(entry, sizeof entry, "[%lld.%03ld] %s\x1f", (long long)ts.tv_sec, ts.tv_nsec / 1000000L, line);
    if (n <= 0)
        return;
    if (n >= (int)sizeof entry)
        n = (int)sizeof entry - 1;
    for (int i = 0; i < n; i++)
        if (entry[i] == '\n' || entry[i] == '\r')
            entry[i] = ' ';
    while (s_log_len + (size_t)n + 2 > sizeof s_log) {     /* the oldest line goes */
        char *next = memchr(s_log + 3, '\x1f', s_log_len - 3);
        if (!next)
            return;
        const size_t gone = (size_t)(next + 1 - (s_log + 3));
        memmove(s_log + 3, s_log + 3 + gone, s_log_len - 3 - gone);
        s_log_len -= gone;
    }
    memcpy(s_log + s_log_len, entry, (size_t)n);
    s_log_len += (size_t)n;
    s_log[s_log_len] = '\n';
    s_log[s_log_len + 1] = 0;
}

static void say(const char *fmt, ...)
{
    char line[256];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line, sizeof line, fmt, ap);
    va_end(ap);
    printf("[" NAME "] %s\n", line);
    klog_printf("[" NAME "] %s\n", line);
    keep(line);
}

/* Walk the process list: callback(pid, comm) for each. */
static void for_each_proc(void (*fn)(pid_t, const char *, void *), void *arg)
{
    int mib[4] = {1, 14, 8, 0};     /* kern.proc.proc */
    size_t size = 0;
    if (sysctl(mib, 4, NULL, &size, NULL, 0) != 0)
        return;
    uint8_t *buf = malloc(size);
    if (!buf)
        return;
    if (sysctl(mib, 4, buf, &size, NULL, 0) == 0) {
        for (uint8_t *p = buf; p < buf + size;) {
            int structsize = *(int *)p;
            if (structsize <= 0)
                break;
            fn(*(pid_t *)&p[72], (const char *)&p[447], arg);
            p += structsize;
        }
    }
    free(buf);
}

/* An older helper still running: stop it, this one takes over. */
static void stop_other(pid_t pid, const char *comm, void *arg)
{
    if (pid != getpid() && !strcmp(comm, NAME)) {
        say("stopping previous helper pid %d", pid);
        kill(pid, SIGKILL);
    }
}

/* Give pid the real root if it is Ghost Play. Returns the reply line. */
static const char *unjail(pid_t pid)
{
    app_info_t ai;
    memset(&ai, 0, sizeof ai);
    if (pid <= 0 || sceKernelGetAppInfo(pid, &ai) != 0 || strncmp(ai.title_id, TITLE, 9))
        return "fail: not Ghost Play\n";
    const intptr_t root = kernel_get_root_vnode();
    if (!root)
        return "fail: no root vnode\n";
    if (kernel_get_proc_rootdir(pid) == root)
        return "ok\n";
    int r1 = kernel_set_proc_rootdir(pid, root);
    int r2 = kernel_set_proc_jaildir(pid, root);
    say("Ghost Play pid %d: real root %s (rootdir %d, jaildir %d)", pid,
        (r1 == 0 && r2 == 0) ? "given" : "FAILED", r1, r2);
    return (r1 == 0 && r2 == 0) ? "ok\n" : "fail: kernel\n";
}

/* Hand tracking: an app may not open the headset cameras (/dev/hmd2_image),
 * this payload may. Give Ghost Play this payload's own credentials, one step at a
 * time - 1 capabilities, 2 also attributes, 3 also the auth id - so it gets no
 * more than the cameras need. */
static const char *elevate(pid_t pid, int level)
{
    static char reply[160];
    app_info_t ai;
    memset(&ai, 0, sizeof ai);
    if (pid <= 0 || level < 1 || level > 3 || sceKernelGetAppInfo(pid, &ai) != 0 ||
        strncmp(ai.title_id, TITLE, 9))
        return "fail: not Ghost Play\n";
    uint8_t caps[16], attrs[32], mine[32];
    kernel_get_ucred_caps(pid, caps);
    kernel_get_ucred_attrs(pid, attrs);
    const uint64_t authid = kernel_get_ucred_authid(pid);
    int r1 = 0, r2 = 0, r3 = 0;
    kernel_get_ucred_caps(getpid(), mine);
    r1 = kernel_set_ucred_caps(pid, mine);
    if (level >= 2) {
        kernel_get_ucred_attrs(getpid(), mine);
        r2 = kernel_set_ucred_attrs(pid, mine);
    }
    if (level >= 3)
        r3 = kernel_set_ucred_authid(pid, kernel_get_ucred_authid(getpid()));
    snprintf(reply, sizeof reply,
             "%s level %d (was authid 0x%016llx caps %016llx%016llx attrs %02x%02x%02x%02x)\n",
             (r1 | r2 | r3) ? "fail" : "ok", level, (unsigned long long)authid,
             *(unsigned long long *)(caps + 8), *(unsigned long long *)caps, attrs[0], attrs[1],
             attrs[2], attrs[3]);
    say("Ghost Play pid %d: %s", pid, reply);
    return reply;
}

/* "resolve <pid> <handle> <nid>...": where each export of one of Ghost Play's
 * loaded libraries is, from the kernel's copy of its symbol table. Lets the app
 * run on a firmware it has no export table for. Answers "ok <hex>..." (0 = not
 * exported). */
static const char *resolve(char *args)
{
    static char reply[4096];
    char *save = NULL;
    const char *p = strtok_r(args, " \r\n", &save);
    const char *hs = p ? strtok_r(NULL, " \r\n", &save) : NULL;
    const pid_t pid = p ? (pid_t)atoi(p) : 0;
    app_info_t ai;
    memset(&ai, 0, sizeof ai);
    if (!hs || pid <= 0 || sceKernelGetAppInfo(pid, &ai) != 0 || strncmp(ai.title_id, TITLE, 9))
        return "fail: not Ghost Play\n";
    const int handle = (int)strtol(hs, NULL, 0);
    size_t len = (size_t)snprintf(reply, sizeof reply, "ok");
    int found = 0, asked = 0;
    for (const char *nid; (nid = strtok_r(NULL, " \r\n", &save)) && len + 20 < sizeof reply; asked++) {
        const intptr_t a = strlen(nid) == 11 ? kernel_dynlib_resolve(pid, handle, nid) : 0;
        found += a != 0;
        len += (size_t)snprintf(reply + len, sizeof reply - len, " %lx", (unsigned long)a);
    }
    snprintf(reply + len, sizeof reply - len, "\n");
    say("Ghost Play pid %d: resolved %d of %d exports of handle 0x%x", pid, found, asked, handle);
    return reply;
}

/* Disc drives: cd(4) nodes are 0640 root:operator, and apps run as uid 1.
 * Ghost Play reads the disc in a drive to play it and to copy it to an image,
 * so let everyone read them (until the next boot). Nothing else changes. */
static const char *disc(void)
{
    int opened = 0;
    for (int i = 0; i < 8; i++) {
        char dev[32];
        snprintf(dev, sizeof dev, "/dev/cd%d", i);
        struct stat st;
        if (stat(dev, &st) != 0)
            continue;
        if ((st.st_mode & 0004) || chmod(dev, (st.st_mode & 07777) | 0444) == 0)
            opened++;
        else
            say("%s: chmod failed", dev);
    }
    if (opened)
        say("disc drives readable for Ghost Play (%d)", opened);
    return opened ? "ok\n" : "fail: no disc drive\n";
}

/* statfs kills a title that calls it, and Ghost Play needs to know the room on
 * a drive before it copies a disc there. Answers "ok <free blocks> <block size>
 * <filesystem> <mounted on>". */
static const char *space(char *path)
{
    static char reply[1400];
    path[strcspn(path, "\r\n")] = 0;
    struct statfs sf;
    if (statfs(path, &sf) != 0)
        return "fail: statfs\n";
    snprintf(reply, sizeof reply, "ok %lld %llu %s %s\n", (long long)sf.f_bavail,
             (unsigned long long)sf.f_bsize, sf.f_fstypename, sf.f_mntonname);
    return reply;
}

int main(void)
{
    signal(SIGPIPE, SIG_IGN);
    for_each_proc(stop_other, NULL);
    /* the payload's own name, so a later copy can find and replace it */
    syscall(0x1d0 /* thr_set_name */, -1, NAME);
    int srv = -1;
    for (int tries = 0; srv < 0 && tries < 20; tries++) {   /* the old copy's port */
        srv = socket(AF_INET, SOCK_STREAM, 0);
        int one = 1;
        setsockopt(srv, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
        struct sockaddr_in a;
        memset(&a, 0, sizeof a);
        a.sin_family = AF_INET;
        a.sin_port = htons(PORT);
        a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        if (bind(srv, (struct sockaddr *)&a, sizeof a) != 0 || listen(srv, 4) != 0) {
            close(srv);
            srv = -1;
            sleep(1);
        }
    }
    if (srv < 0) {
        say("port %d is taken - not running", PORT);
        return 1;
    }
    const unsigned fw = kernel_get_fw_version();
    say("version " TOSTR(VERSION) " on firmware %x.%02x", fw >> 24, fw >> 16 & 0xff);
    say("running: Ghost Play (" TITLE ") gets /data and USB access when it asks (127.0.0.1:%d)", PORT);
    for (;;) {
        int c = accept(srv, NULL, NULL);
        if (c < 0)
            continue;
        struct timeval tv = {2, 0};
        setsockopt(c, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
        char line[2048] = {0};
        ssize_t n = 0;
        while (n < (ssize_t)sizeof line - 1 && !memchr(line, '\n', (size_t)n)) {
            const ssize_t k = recv(c, line + n, sizeof line - 1 - (size_t)n, 0);
            if (k <= 0)
                break;
            n += k;
        }
        int pid = 0;
        const char *reply = "fail: bad request\n";
        int level = 0;
        if (n >= 4 && !strncmp(line, "ping", 4))
            reply = "ok\n";
        else if (n >= 7 && !strncmp(line, "version", 7))
            reply = "ok " TOSTR(VERSION) "\n";
        else if (n >= 3 && !strncmp(line, "log", 3))
            reply = s_log;
        else if (n >= 4 && !strncmp(line, "disc", 4))
            reply = disc();
        else if (n > 7 && !strncmp(line, "statfs ", 7))
            reply = space(line + 7);
        else if (n > 0 && sscanf(line, "unjail %d", &pid) == 1)
            reply = unjail(pid);
        else if (n > 0 && sscanf(line, "elevate %d %d", &pid, &level) == 2)
            reply = elevate(pid, level);
        else if (n > 8 && !strncmp(line, "resolve ", 8))
            reply = resolve(line + 8);
        send(c, reply, strlen(reply), 0);
        close(c);
    }
    return 0;
}
