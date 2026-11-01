/* disctest: ui/gp_drive.c on the console without the app. Probes every drive, copies the first
 * GB_FIRST of the disc in /dev/cd0 to /data/ghostplay/disctest.iso.part, stops, continues it to
 * GB_SECOND (the resume path), then compares the file with fresh reads of the drive. Log: klog.
 *   cd engine && tools/disctest/build.sh && nc <ps5> 9021 < build-disctest/disctest.elf */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mount.h>
#include <time.h>
#include <fcntl.h>
#include <unistd.h>

#include <ps5/klog.h>

#include "gp_drive.h"

#define OUT "/data/ghostplay/disctest.iso"
#define GB_FIRST  2ull
#define GB_SECOND 3ull

static double now(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec + ts.tv_nsec / 1e9;
}

typedef struct { uint64_t stop_at, last; double t0, tl; } run_t;

static int progress(void *ctx, uint64_t done, uint64_t total, uint32_t bad)
{
    run_t *r = ctx;
    if (!r->t0) { r->t0 = r->tl = now(); r->last = done; klog_printf("[disctest] start at %llu of %llu\n", (unsigned long long)done, (unsigned long long)total); }
    const double t = now();
    if (t - r->tl >= 5) {
        klog_printf("[disctest] %.2f GB, %.1f MB/s now, bad %u\n", done / 1e9, (done - r->last) / (t - r->tl) / 1e6, bad);
        r->tl = t;
        r->last = done;
    }
    return done >= r->stop_at;
}

static int compare(const char *dev, uint64_t bytes)
{
    int a = open(dev, O_RDONLY), b = open(OUT ".part", O_RDONLY);
    if (a < 0 || b < 0) return -1;
    static uint8_t x[1 << 20], y[1 << 20];
    int bad = 0;
    for (uint64_t off = 0; off + sizeof x <= bytes; off += 97ull << 20) {   /* every 97 MiB, and the seam */
        if (pread(a, x, sizeof x, off) != sizeof x || pread(b, y, sizeof y, off) != sizeof y || memcmp(x, y, sizeof x)) bad++;
    }
    const uint64_t seam = (GB_FIRST << 30) - (1 << 19);
    if (pread(a, x, sizeof x, seam) != sizeof x || pread(b, y, sizeof y, seam) != sizeof y || memcmp(x, y, sizeof x)) bad++;
    close(a);
    close(b);
    return bad;
}

int main(void)
{
    char devs[8][GP_DRIVE_PATH];
    const int n = gp_drive_list(devs, 8);
    klog_printf("[disctest] %d drive(s)\n", n);
    for (int i = 0; i < n; i++) {
        gp_drive_info info;
        const int rc = gp_drive_probe(devs[i], &info);
        klog_printf("[disctest] %s rc %d media %d busy %d game %d sectors %u profile 0x%x aacs %d model '%s' error '%s'\n", devs[i],
                    rc, info.media, info.busy, info.game, info.sectors, info.profile, info.aacs, info.model, info.error);
    }
    struct statfs sf;
    if (statfs("/data", &sf) != 0 || (double)sf.f_bavail * sf.f_bsize < 20e9) {
        klog_printf("[disctest] /data has under 20 GB free: no copy\n[disctest] done\n");
        return 0;
    }
    klog_printf("[disctest] /data %s, %.1f GB free\n", sf.f_fstypename, (double)sf.f_bavail * sf.f_bsize / 1e9);
    unlink(OUT ".part");
    char why[256];
    for (int pass = 0; pass < 2; pass++) {
        run_t r = {(pass ? GB_SECOND : GB_FIRST) << 30, 0, 0, 0};
        const double t0 = now();
        const int rc = gp_drive_copy("/dev/cd0", OUT, progress, &r, why, sizeof why);
        const double t = now() - t0;
        klog_printf("[disctest] pass %d rc %d (%s) in %.1f s, %.1f MB/s overall\n", pass, rc, why, t,
                    (r.stop_at - (pass ? GB_FIRST << 30 : 0)) / t / 1e6);
    }
    klog_printf("[disctest] compare: %d mismatching MiB\n", compare("/dev/cd0", GB_SECOND << 30));
    unlink(OUT ".part");
    klog_printf("[disctest] done\n");
    return 0;
}
