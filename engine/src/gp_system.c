/*
 * gp_system - closing the app and the helper payload (gp_system.h).
 *
 * sceShellCoreUtilExitApp lives in libSceSystemService's libSceShellCoreUtil
 * library, which an app's import table cannot name (the loader leaves the
 * import NULL), so it is bound by hand: by name when the module answers, else
 * by the firmware's export offset (vr_exports.h, checked by an anchor string),
 * else by asking the helper, which reads the symbol table from the kernel.
 */
#include "gp_system.h"

#include "eng_boot_log.h"
#include "eng_boot_trace.h"

#include <errno.h>
#include <sys/param.h>
#include <sys/mount.h>
#include <fcntl.h>
#include <pthread.h>
#include <time.h>
#include <stdarg.h>
#include <netinet/in.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>
#include <libavutil/base64.h>
#include <libavutil/mem.h>
#include <libavutil/sha.h>

typedef struct { const char *name; uint32_t offset; } export_sig_t;
typedef struct { uint32_t va; const char *text; } export_anchor_t;
typedef struct {
    int fw;
    const export_sig_t *exports;
    size_t count;
    const export_anchor_t *anchor;
} export_table_t;
#define COUNT(a) (sizeof(a) / sizeof *(a))
#include "vr_exports.h"

typedef struct {
    uint64_t size;
    char name[256];
    struct { uint64_t addr; uint32_t size; int32_t prot; } seg[4];
    uint32_t nseg;
    uint8_t fingerprint[20];
} module_info_t; /* 0x160 */

int sceKernelGetModuleInfo(int handle, module_info_t *info);
const char *sceKernelGetFsSandboxRandomWord(void);
int sceKernelLoadStartModule(const char *path, size_t argc, const void *argv, uint32_t flags, void *opt, int *res);
int sceKernelDlsym(int handle, const char *name, void **addr);

#define HELPER_PORT 9089
#define HELPER_VERSION 3   /* the copy in /app0 (VERSION in helper/ghostplay-helper.c) */

static int (*sceShellCoreUtilExitApp)(void);

static uintptr_t module_base(int h, const char *file, module_info_t *mi)
{
    memset(mi, 0, sizeof *mi);
    mi->size = sizeof *mi;
    if (sceKernelGetModuleInfo(h, mi) != 0 || strcmp(mi->name, file) != 0)
        return 0;
    uintptr_t base = 0;
    for (unsigned i = 0; i < mi->nseg && i < 4; i++)
        if (!base || mi->seg[i].addr < base)
            base = mi->seg[i].addr;
    return base;
}

static int anchor_matches(const module_info_t *mi, uintptr_t base, const export_anchor_t *anchor)
{
    const uintptr_t want = base + anchor->va;
    const size_t len = strlen(anchor->text) + 1;
    for (unsigned i = 0; i < mi->nseg && i < 4; i++) {
        const uintptr_t lo = mi->seg[i].addr, hi = lo + mi->seg[i].size;
        if (want >= lo && want + len <= hi && (mi->seg[i].prot & 1))
            return memcmp((const void *)want, anchor->text, len) == 0;
    }
    return 0;
}

/* An export's NID: base64 (+ and -) of the first 8 bytes of sha1(name + suffix), reversed. */
static void nid_of(const char *name, char out[12])
{
    static const uint8_t kSuffix[16] = {0x51, 0x8D, 0x64, 0xA6, 0x35, 0xDE, 0xD8, 0xC1,
                                        0xE6, 0xB0, 0x39, 0xB1, 0xC3, 0xE5, 0x52, 0x30};
    uint8_t d[20], r[8];
    char b[16];
    struct AVSHA *sha = av_sha_alloc();
    out[0] = 0;
    if (!sha)
        return;
    av_sha_init(sha, 160);
    av_sha_update(sha, (const uint8_t *)name, strlen(name));
    av_sha_update(sha, kSuffix, sizeof kSuffix);
    av_sha_final(sha, d);
    av_free(sha);
    for (int i = 0; i < 8; i++)
        r[i] = d[7 - i];
    if (!av_base64_encode(b, sizeof b, r, sizeof r))
        return;
    for (int i = 0; i < 11; i++)
        out[i] = b[i] == '/' ? '-' : b[i];
    out[11] = 0;
}

int gp_helper_ask(const char *req, char *reply, size_t size)
{
    reply[0] = 0;
    const int sk = socket(AF_INET, SOCK_STREAM, 0);
    if (sk < 0)
        return -1;
    struct sockaddr_in a;
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    a.sin_port = htons(HELPER_PORT);
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    struct timeval tv = {2, 0};
    setsockopt(sk, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    int n = -1;
    if (connect(sk, (struct sockaddr *)&a, sizeof a) == 0 && send(sk, req, strlen(req), 0) == (ssize_t)strlen(req)) {
        n = 0;
        while (n < (int)size - 1 && !memchr(reply, '\n', (size_t)n)) {
            const int k = (int)recv(sk, reply + n, size - 1 - (size_t)n, 0);
            if (k <= 0)
                break;
            n += k;
        }
    }
    close(sk);
    if (n > 0)
        reply[n] = 0;
    return n > 0 ? 0 : -1;
}

static int helper_answers(void)
{
    char reply[16];
    return gp_helper_ask("ping\n", reply, sizeof reply) == 0 && !strncmp(reply, "ok", 2);
}

/* The running helper's version, 1 for one older than the question, 0 for none. */
static int helper_version(void)
{
    char reply[32];
    if (!helper_answers())
        return 0;
    if (gp_helper_ask("version\n", reply, sizeof reply) != 0)
        return 1;
    return !strncmp(reply, "ok ", 3) ? atoi(reply + 3) : 1;
}

/* The copy in /app0 goes to the ELF loader, which runs what it reads; the
 * connection stays open until the helper answers. An older helper (an earlier
 * Ghost Play left it running) is replaced: the new copy stops it. */
int gp_helper_start(void)
{
    const int running = helper_version();
    if (running >= HELPER_VERSION) {
        eng_bt("ghostplay: helper is running");
        return 0;
    }
    if (running)
        eng_bt("ghostplay: helper %d is running, replacing it with %d", running, HELPER_VERSION);
    const int elf = open("/app0/ghostplay-helper.elf", O_RDONLY);
    if (elf < 0) {
        eng_bt("ghostplay: no /app0/ghostplay-helper.elf");
        return running ? 0 : GP_HELPER_SILENT;
    }
    const int sk = socket(AF_INET, SOCK_STREAM, 0);
    struct sockaddr_in a;
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    a.sin_port = htons(9021);
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    struct timeval tv = {5, 0};
    if (sk >= 0)
        setsockopt(sk, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
    int sent = sk >= 0 && connect(sk, (struct sockaddr *)&a, sizeof a) == 0;
    static char buf[16384];
    for (ssize_t r; sent && (r = read(elf, buf, sizeof buf)) > 0;)
        for (ssize_t off = 0; sent && off < r;) {
            const ssize_t w = send(sk, buf + off, (size_t)(r - off), 0);
            if (w <= 0)
                sent = 0;
            else
                off += w;
        }
    close(elf);
    int up = 0;
    for (int i = 0; sent && i < 40 && !up; i++) {   /* up to 10 s */
        usleep(250 * 1000);
        up = helper_version() >= HELPER_VERSION;
    }
    if (sk >= 0)
        close(sk);
    eng_bt("ghostplay: helper %s", up ? "started through the ELF loader"
                                     : sent ? "sent to the ELF loader, but it does not answer"
                                            : "not started (no ELF loader on port 9021)");
    return up || running ? 0 : sent ? GP_HELPER_SILENT : GP_HELPER_NO_LOADER;
}

/* A payload ends before main() on a firmware its SDK does not know, so a loader
 * that took the helper and a helper that never answers mean a firmware newer
 * than this build (tools/payload_firmware.py), not a missing loader. */
const char *gp_helper_problem(int started)
{
    if (started == 0)
        return NULL;
    return started == GP_HELPER_SILENT
        ? "Ghost Play's helper didn't start, so drives and network may be missing. Look for a newer Ghost Play"
        : "Ghost Play needs your ELF loader (port 9021) for drives and network. Start it, then open Ghost Play again";
}

/* The helper's answer for one export of a loaded module, by its NID. */
static void *helper_resolve(int h, const char *name)
{
    char nid[12], req[128], reply[128];
    nid_of(name, nid);
    if (!nid[0])
        return NULL;
    snprintf(req, sizeof req, "resolve %d %d %s\n", (int)getpid(), h, nid);
    if (gp_helper_ask(req, reply, sizeof reply) != 0 || strncmp(reply, "ok", 2))
        return NULL;
    return (void *)(uintptr_t)strtoull(reply + 2, NULL, 16);
}

static void *bind_system_service(const char *name)
{
    char path[128];
    snprintf(path, sizeof path, "/%s/common/lib/libSceSystemService.sprx", sceKernelGetFsSandboxRandomWord());
    int res = 0;
    const int h = sceKernelLoadStartModule(path, 0, NULL, 0, NULL, &res);
    if (h < 0)
        return NULL;
    void *f = NULL;
    if (sceKernelDlsym(h, name, &f) == 0 && f)
        return f;
    module_info_t mi;
    const uintptr_t base = module_base(h, "libSceSystemService.sprx", &mi);
    for (size_t k = 0; base && k < COUNT(klibSceSystemServiceTables); k++) {
        const export_table_t *t = &klibSceSystemServiceTables[k];
        if (!anchor_matches(&mi, base, t->anchor))
            continue;
        for (size_t j = 0; j < t->count; j++)
            if (!strcmp(t->exports[j].name, name)) {
                eng_bt("ghostplay: %s by export offset (table %d.%02d)", name, t->fw / 100, t->fw % 100);
                return (void *)(base + t->exports[j].offset);
            }
    }
    f = helper_resolve(h, name);
    eng_bt("ghostplay: %s %s", name, f ? "found by the helper" : "not found");
    return f;
}

void gp_system_preload(void)
{
    *(void **)&sceShellCoreUtilExitApp = bind_system_service("sceShellCoreUtilExitApp");
}

int gp_system_exit_app(void)
{
    return sceShellCoreUtilExitApp ? sceShellCoreUtilExitApp() : -1;
}

/* eng_bt for the interface host, which is built outside the engine's headers. */
void gp_log(const char *fmt, ...)
{
    char line[1024];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line, sizeof line, fmt, ap);
    va_end(ap);
    eng_bt("%s", line);
}

/* -- watchdog ------------------------------------------------------------------- */

static const char *volatile s_phase = "start";
static volatile int64_t s_since;    /* when the main thread entered s_phase, us */

static int64_t mono_us(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000000 + ts.tv_nsec / 1000;
}

void gp_phase(const char *phase)
{
    s_phase = phase;
    s_since = mono_us();
}

const char *gp_phase_now(void)
{
    return s_phase;
}

static void *watchdog(void *arg)
{
    (void)arg;
    const char *stalled = NULL;
    int64_t stalled_since = 0, reported = 0;
    for (;;) {
        usleep(250 * 1000);
        const char *phase = s_phase;
        const int64_t since = s_since, now = mono_us();
        if (stalled && (phase != stalled || since != stalled_since)) {
            eng_bt("watchdog: main thread left %s after %.1f s", stalled, (since - stalled_since) / 1e6);
            stalled = NULL;
        }
        if (now - since >= 2000000 && (!stalled || now - reported >= 5000000)) {
            if (!stalled) {
                stalled = phase;
                stalled_since = since;
            }
            reported = now;
            eng_bt("watchdog: main thread in %s for %.1f s", phase, (now - since) / 1e6);
            eng_boot_log_flush();
        }
    }
    return NULL;
}

void gp_watchdog_start(void)
{
    pthread_t t;
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setstacksize(&attr, 256 * 1024);
    s_since = mono_us();
    if (pthread_create(&t, &attr, watchdog, NULL) == 0)
        pthread_detach(t);
    pthread_attr_destroy(&attr);
}

/* -- fcntl -------------------------------------------------------------------- */

/*
 * The console refuses a title two things libraries ask of fcntl (measured in a
 * title by OpenNOW's probe): F_SETFD fails with EINVAL, and F_SETFL with
 * O_NONBLOCK fails on a socket, whose own switch is SO_NBIO. The SDK's pipe2 gives
 * up on the first, and libmicrohttpd cannot start without its wake-up pipe, so the
 * companion and the thumbnail server never came up. Linked with --wrap=fcntl
 * (scripts/build.sh), so every library's fcntl lands here. A title never execs,
 * which leaves close-on-exec meaningless.
 */
#define SO_NBIO 0x1200

int __real_fcntl(int fd, int cmd, ...);

int __wrap_fcntl(int fd, int cmd, ...)
{
    va_list ap;
    va_start(ap, cmd);
    const long arg = va_arg(ap, long);
    va_end(ap);
    const int r = __real_fcntl(fd, cmd, arg);
    if (r != -1)
        return r;
    if (cmd == F_SETFD && errno == EINVAL)
        return 0;
    if (cmd == F_SETFL) {
        const int saved = errno;
        const int on = (arg & O_NONBLOCK) != 0;
        if (setsockopt(fd, SOL_SOCKET, SO_NBIO, &on, sizeof on) == 0)
            return 0;
        errno = saved;
    }
    return r;
}

/* A thread created without attributes gets the system's small default stack,
 * and std::thread can't ask for more. The torrent session keeps a 64 KB buffer
 * on its stack, so it died on its first call: a write just past the stack, which
 * the crash screen showed as SIGILL. Linked with --wrap=pthread_create
 * (scripts/build.sh), so every library's threads land here too.
 */
int gp_thread_stack_set = -1;  /* pthread_attr_setstacksize's answer for 1 MB, -1 before the first thread */
size_t gp_thread_stack_kb;     /* what the attribute held after it */

int __real_pthread_create(pthread_t *thread, const pthread_attr_t *attr,
                          void *(*start)(void *), void *arg);

int __wrap_pthread_create(pthread_t *thread, const pthread_attr_t *attr,
                          void *(*start)(void *), void *arg)
{
    if (attr)
        return __real_pthread_create(thread, attr, start, arg);
    pthread_attr_t big;
    pthread_attr_init(&big);
    const int set = pthread_attr_setstacksize(&big, 1024 * 1024);
    const int r = __real_pthread_create(thread, &big, start, arg);
    /* once: whether the PS5 took the size. Recorded, not logged: logging here re-entered the log's own
     * thread start (its first thread is the log sender) and started a second sender, whose trim of the
     * shared buffer went negative (SYSTEM_WRITE_ADDRESS_WRAPAROUND in nl_thread). The torrent session's
     * start line reports it. */
    if (gp_thread_stack_set == -1) {
        size_t got = 0;
        pthread_attr_getstacksize(&big, &got);
        gp_thread_stack_kb = got >> 10;
        gp_thread_stack_set = set;
    }
    pthread_attr_destroy(&big);
    return r;
}

/* getfsstat from a title dies at once (SYSTEM_ILLEGAL_FUNCTION_CALL), and
 * libbluray calls it on every disc image and drive it opens, only to tidy the
 * path into a mount point. An error sends it on with the path it was given.
 * Linked with --wrap=getfsstat (scripts/build.sh). */
int __wrap_getfsstat(void *buf, long size, int mode)
{
    (void)buf, (void)size, (void)mode;
    errno = ENOSYS;
    return -1;
}

/* statfs dies the same way, and the room on a drive is worth knowing before a
 * disc is copied there, so the helper asks instead: linked with --wrap=statfs. */
int __wrap_statfs(const char *path, struct statfs *out)
{
    char req[1100], reply[1400], type[32], on[1100];
    unsigned long long avail, bsize;
    snprintf(req, sizeof req, "statfs %s\n", path);
    if (gp_helper_ask(req, reply, sizeof reply) != 0 ||
        sscanf(reply, "ok %llu %llu %31s %1099[^\n]", &avail, &bsize, type, on) != 4) {
        errno = ENOSYS;
        return -1;
    }
    memset(out, 0, sizeof *out);
    out->f_bavail = (int64_t)avail;
    out->f_bsize = bsize;
    snprintf(out->f_fstypename, sizeof out->f_fstypename, "%s", type);
    snprintf(out->f_mntonname, sizeof out->f_mntonname, "%s", on);
    return 0;
}
