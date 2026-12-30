/* The crash line (gp_report.h). Runs inside the signal handler, so it formats by hand. */
#include "gp_report.h"

#include <stdint.h>
#include <string.h>

typedef struct { char *at, *end; } line_t;

static void put(line_t *l, const char *text)
{
    while (*text && l->at < l->end)
        *l->at++ = *text++;
}

static void put_hex(line_t *l, uint64_t value)
{
    char digits[17];
    int n = 0;
    do {
        digits[n++] = "0123456789abcdef"[value & 15];
        value >>= 4;
    } while (value);
    put(l, "0x");
    while (n && l->at < l->end)
        *l->at++ = digits[--n];
}

static void put_number(line_t *l, int value)
{
    char digits[12];
    int n = 0;
    unsigned v = value < 0 ? 0u - (unsigned)value : (unsigned)value;
    if (value < 0)
        put(l, "-");
    do {
        digits[n++] = (char)('0' + v % 10);
        v /= 10;
    } while (v);
    while (n && l->at < l->end)
        *l->at++ = digits[--n];
}

/* Where the machine context starts in the handler's ucontext: FreeBSD has it after a 16-byte signal
 * mask, the console may pad that to 64. Neither is taken on trust: the handler runs on the crashed
 * thread's stack, so the right one holds a stack pointer just above our own frame. */
static int registers(const void *context, uint64_t frame, uint64_t *rip, uint64_t *rsp)
{
    static const int starts[] = {16, 64};
    enum { RIP = 160, RSP = 184 };      /* in FreeBSD's amd64 mcontext */
    for (int i = 0; context && i < 2; i++) {
        uint64_t sp;
        memcpy(&sp, (const char *)context + starts[i] + RSP, sizeof sp);
        if (sp <= frame || sp - frame > 0x10000)
            continue;
        memcpy(rip, (const char *)context + starts[i] + RIP, sizeof *rip);
        *rsp = sp;
        return 1;
    }
    return 0;
}

const char *gp_report_crash_line(int signal, const void *address, const char *phase, const void *context,
                                 const void *code, char *out, unsigned long size)
{
    line_t l = {out, out + size - 2};
    uint64_t rip = 0, rsp = 0;
    put(&l, "GhostPlay: ghostplay: CRASH signal=");
    put_number(&l, signal);
    put(&l, " addr=");
    put_hex(&l, (uint64_t)(uintptr_t)address);
    put(&l, " main thread in ");
    put(&l, phase ? phase : "?");
    if (registers(context, (uint64_t)(uintptr_t)&l, &rip, &rsp)) {
        put(&l, " rip=");
        put_hex(&l, rip);
        put(&l, " rsp=");
        put_hex(&l, rsp);
    }
    put(&l, " main=");                  /* the image may have moved: rip is read against it */
    put_hex(&l, (uint64_t)(uintptr_t)code);
    *l.at++ = '\n';
    *l.at = 0;
    return out;
}
