/*
 * gp_drive - disc drives: the PS5's own (/dev/cd0) and USB ones (/dev/cd1..), FreeBSD cd(4) under CAM.
 *
 * What is in a drive: the medium's size from cd(4); the drive's model and the disc's MMC profile and
 * AACS state from the drive's pass(4) node (TEST UNIT READY, GET CONFIGURATION; nothing that starts a
 * key exchange). Copying a disc: every 2048-byte sector in order with pread(), a reader thread a few MiB
 * ahead of the writer, so the file is the disc exactly (an .iso). A read that fails is retried sector
 * by sector. A sector the drive refuses for copy protection (sense 5/6F/xx) stops the copy, since the
 * image would lack exactly the protected video; one that is just unreadable (a scratch) is left as zeros
 * and counted.
 *
 * Measured on 13.60 with the PS5's drive (SONY PS-SYSTEM 502R, firmware 1305): the drive answers
 * standard MMC through /dev/pass0 (0666) and a PS5 game disc reads end to end with plain pread() on
 * /dev/cd0 (0640 root:operator, which an app may not open until the helper allows it), 19-22 MB/s at
 * the inner edge to 40 MB/s further out. A chrooted app has neither: its /dev is its sandbox's devfs.
 */
#include "gp_drive.h"

#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mount.h>
#include <sys/param.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#if defined(__FreeBSD__) && !defined(GP_HARNESS)
#include <sys/disk.h>
#include <cam/cam.h>
#include <cam/cam_ccb.h>
#include <cam/scsi/scsi_all.h>
#include <cam/scsi/scsi_message.h>
#include <cam/scsi/scsi_pass.h>
#define HAVE_CAM 1
#else
#define HAVE_CAM 0
#endif

#define SECTOR    2048
#define CHUNK     512           /* sectors a read: 1 MiB */
#define SLOTS     8             /* reads the reader may be ahead of the writer */
#define MAX_BAD   20000         /* unreadable sectors (40 MB) before a copy gives up */

static int (*s_unlock)(void);

void gp_drive_set_unlock(int (*unlock)(void)) { s_unlock = unlock; }

int gp_drive_list(char devs[][GP_DRIVE_PATH], int max)
{
    int n = 0;
    for (int i = 0; i < 8 && n < max; i++) {
        char path[GP_DRIVE_PATH];
        snprintf(path, sizeof path, "/dev/cd%d", i);
        struct stat st;
        if (stat(path, &st) == 0)
            snprintf(devs[n++], GP_DRIVE_PATH, "%s", path);
    }
    return n;
}

static int open_drive(const char *dev)
{
    int fd = open(dev, O_RDONLY);
    if (fd < 0 && (errno == EACCES || errno == EPERM) && s_unlock && s_unlock() == 0)
        fd = open(dev, O_RDONLY);
    return fd;
}

/* Bytes on the medium; an image file stands in for a drive in the Mac harness. */
static int64_t media_bytes(int fd)
{
    struct stat st;
    if (fstat(fd, &st) == 0 && S_ISREG(st.st_mode))
        return st.st_size;
#ifdef DIOCGMEDIASIZE
    off_t bytes = 0;
    if (ioctl(fd, DIOCGMEDIASIZE, &bytes) == 0)
        return bytes;
#endif
    return -1;
}

#if HAVE_CAM
/* The drive's pass(4) node, found from its cd(4) node; else the first CD/DVD/BD pass node. */
static int open_pass(int cdfd)
{
    union ccb ccb;
    memset(&ccb, 0, sizeof ccb);
    ccb.ccb_h.func_code = XPT_GDEVLIST;
    if (ioctl(cdfd, CAMGETPASSTHRU, &ccb) == 0 && !strncmp(ccb.cgdl.periph_name, "pass", 4)) {
        char path[GP_DRIVE_PATH];
        snprintf(path, sizeof path, "/dev/pass%u", ccb.cgdl.unit_number);
        const int fd = open(path, O_RDWR);
        if (fd >= 0)
            return fd;
    }
    for (int i = 0; i < 8; i++) {
        char path[GP_DRIVE_PATH];
        snprintf(path, sizeof path, "/dev/pass%d", i);
        const int fd = open(path, O_RDWR);
        if (fd < 0)
            continue;
        union ccb g;
        memset(&g, 0, sizeof g);
        g.ccb_h.func_code = XPT_GDEV_TYPE;
        if (ioctl(fd, CAMIOCOMMAND, &g) == 0 && (g.ccb_h.status & CAM_STATUS_MASK) == CAM_REQ_CMP &&
            SID_TYPE(&g.cgd.inq_data) == T_CDROM)
            return fd;
        close(fd);
    }
    return -1;
}

/* One command reading len bytes (0: none). 0 on good status; else -1 with *sense = key << 16 | asc << 8 | ascq. */
static int scsi(int pfd, const uint8_t *cdb, int cdb_len, void *buf, uint32_t len, int *sense)
{
    union ccb ccb;
    memset(&ccb, 0, sizeof ccb);
    ccb.ccb_h.func_code = XPT_SCSI_IO;
    ccb.ccb_h.flags = len ? CAM_DIR_IN : CAM_DIR_NONE;
    ccb.ccb_h.timeout = 20000;
    ccb.csio.data_ptr = buf;
    ccb.csio.dxfer_len = len;
    ccb.csio.sense_len = SSD_FULL_SIZE;
    ccb.csio.cdb_len = (uint8_t)cdb_len;
    ccb.csio.tag_action = MSG_SIMPLE_Q_TAG;
    memcpy(ccb.csio.cdb_io.cdb_bytes, cdb, (size_t)cdb_len);
    *sense = -1;
    if (ioctl(pfd, CAMIOCOMMAND, &ccb) != 0)
        return -1;
    if ((ccb.ccb_h.status & CAM_STATUS_MASK) == CAM_REQ_CMP)
        return 0;
    const uint8_t *s = (const uint8_t *)&ccb.csio.sense_data;
    if ((s[0] & 0x7f) == 0x72 || (s[0] & 0x7f) == 0x73)
        *sense = (s[1] & 0xf) << 16 | s[2] << 8 | s[3];
    else if ((s[0] & 0x7f) == 0x70 || (s[0] & 0x7f) == 0x71)
        *sense = (s[2] & 0xf) << 16 | s[12] << 8 | s[13];
    return -1;
}

static void drive_facts(int pfd, gp_drive_info *info)
{
    union ccb g;
    memset(&g, 0, sizeof g);
    g.ccb_h.func_code = XPT_GDEV_TYPE;
    if (ioctl(pfd, CAMIOCOMMAND, &g) == 0 && (g.ccb_h.status & CAM_STATUS_MASK) == CAM_REQ_CMP) {
        char v[9] = {0}, p[17] = {0}, r[5] = {0};
        memcpy(v, g.cgd.inq_data.vendor, 8);
        memcpy(p, g.cgd.inq_data.product, 16);
        memcpy(r, g.cgd.inq_data.revision, 4);
        char *parts[] = {v, p, r};
        for (int i = 0; i < 3; i++)
            for (size_t n = strlen(parts[i]); n && parts[i][n - 1] == ' ';)
                parts[i][--n] = 0;
        snprintf(info->model, sizeof info->model, "%s %s %s", v, p, r);
    }
    int sense;
    const uint8_t tur[6] = {0x00};
    if (scsi(pfd, tur, 6, NULL, 0, &sense) != 0 && (sense >> 8 & 0xffff) == 0x0401)
        info->busy = 1;    /* 2/04/01: becoming ready */
    uint8_t b[16];
    const uint8_t profile[10] = {0x46, 0x01, 0, 0, 0, 0, 0, 0, 8, 0};
    memset(b, 0, sizeof b);
    if (scsi(pfd, profile, 10, b, 8, &sense) == 0)
        info->profile = b[6] << 8 | b[7];
    const uint8_t aacs[10] = {0x46, 0x02, 0x01, 0x0d, 0, 0, 0, 0, 16, 0};
    memset(b, 0, sizeof b);
    if (scsi(pfd, aacs, 10, b, 16, &sense) == 0 && (b[8] << 8 | b[9]) == 0x010d)
        info->aacs = b[10] & 1;
    /* A BD's disc information names its type: BDO a Blu-ray, BDU a 4K Ultra HD one */
    if (info->profile >= 0x40 && info->profile <= 0x43) {
        uint8_t di[112];
        const uint8_t ds[12] = {0xad, 0x01, 0, 0, 0, 0, 0, 0x00, 0, sizeof di, 0, 0};
        memset(di, 0, sizeof di);
        if (scsi(pfd, ds, 12, di, sizeof di, &sense) == 0 && di[4] == 'D' && di[5] == 'I')
            info->uhd = !memcmp(di + 12, "BDU", 3);
    }
}

/* Why one sector won't read, from the drive itself; fills buf when it reads after all. */
static int sector_sense(int pfd, uint32_t lba, uint8_t *buf)
{
    if (pfd < 0)
        return -1;
    const uint8_t read10[10] = {0x28, 0, (uint8_t)(lba >> 24), (uint8_t)(lba >> 16), (uint8_t)(lba >> 8), (uint8_t)lba,
                                0, 0, 1, 0};
    int sense;
    return scsi(pfd, read10, 10, buf, SECTOR, &sense) == 0 ? 0 : sense;
}
#else
static int sector_sense(int pfd, uint32_t lba, uint8_t *buf)
{
    (void)pfd, (void)lba, (void)buf;
    return -1;
}
#endif

int gp_drive_probe(const char *dev, gp_drive_info *info)
{
    memset(info, 0, sizeof *info);
    info->profile = info->aacs = -1;
    const int fd = open_drive(dev);
    if (fd < 0) {
        snprintf(info->error, sizeof info->error, "Can't open the disc drive (%s)", strerror(errno));
        return -1;
    }
#if HAVE_CAM
    const int pfd = strncmp(dev, "/dev/", 5) ? -1 : open_pass(fd);
    if (pfd >= 0) {
        drive_facts(pfd, info);
        close(pfd);
    }
#endif
    const int64_t bytes = media_bytes(fd);
    if (bytes < SECTOR) {
        snprintf(info->error, sizeof info->error, "%s", info->busy ? "The disc is spinning up" : "No disc in the drive");
        close(fd);
        return 0;
    }
    info->media = 1;
    info->busy = 0;
    info->sectors = (uint32_t)(bytes / SECTOR);
    /* PlayStation game discs have their own profiles; without one (a drive that won't say), PS5 discs have an
     * ISO 9660 bridge named PS5VOLUME. Nothing is read otherwise, so asking often doesn't keep the disc spinning. */
    uint8_t s[SECTOR];
    if (info->profile >= 0xff00)
        info->game = 1;
    else if (info->profile < 0 && pread(fd, s, SECTOR, 16 * SECTOR) == SECTOR && !memcmp(s + 1, "CD001", 5) &&
             (!memcmp(s + 40, "PS5VOLUME", 9) || !memcmp(s + 40, "PS4VOLUME", 9)))
        info->game = 1;
    close(fd);
    return 0;
}

/* --- copying ------------------------------------------------------------------------------------ */

typedef struct {
    int fd, pfd;
    uint32_t total;                 /* sectors */
    uint32_t next;                  /* the next sector the reader reads */
    uint8_t *buf[SLOTS];
    uint32_t len[SLOTS];            /* bytes in each filled slot */
    int head, tail, count, eof, stop, fatal;
    uint32_t bad;
    char why[200];
    pthread_mutex_t lock;
    pthread_cond_t cond;
} copy_t;

static void fail(copy_t *c, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static void fail(copy_t *c, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    pthread_mutex_lock(&c->lock);
    if (!c->fatal) {
        vsnprintf(c->why, sizeof c->why, fmt, ap);
        c->fatal = 1;
    }
    c->stop = 1;
    pthread_cond_broadcast(&c->cond);
    pthread_mutex_unlock(&c->lock);
    va_end(ap);
}

/* n sectors from lba into buf: one read, else sector by sector with retries. 0, or -1 once it gave up. */
static int read_sectors(copy_t *c, uint32_t lba, uint32_t n, uint8_t *buf)
{
    if (pread(c->fd, buf, (size_t)n * SECTOR, (off_t)lba * SECTOR) == (ssize_t)n * SECTOR)
        return 0;
    for (uint32_t i = 0; i < n && !c->stop; i++) {
        uint8_t *s = buf + (size_t)i * SECTOR;
        int ok = 0;
        for (int tries = 0; tries < 3 && !ok; tries++)
            ok = pread(c->fd, s, SECTOR, (off_t)(lba + i) * SECTOR) == SECTOR;
        if (ok)
            continue;
        const int sense = sector_sense(c->pfd, lba + i, s);
        if (sense == 0)
            continue;
        const int key = sense >> 16 & 0xf, asc = sense >> 8 & 0xff, ascq = sense & 0xff;
        if (sense > 0 && asc == 0x6f) {
            fail(c, "The drive won't hand over this disc's protected sectors without a player's handshake "
                    "(sector %u, sense %X/%02X/%02X)", lba + i, key, asc, ascq);
            return -1;
        }
        if (sense > 0 && asc == 0x3a) {
            fail(c, "The disc came out of the drive");
            return -1;
        }
        memset(s, 0, SECTOR);
        if (++c->bad > MAX_BAD) {
            fail(c, "Too many sectors won't read (%u so far, from sector %u): the disc may be damaged", c->bad, lba + i);
            return -1;
        }
    }
    return 0;
}

static void *reader(void *arg)
{
    copy_t *c = arg;
    while (!c->stop && !c->fatal && c->next < c->total) {
        pthread_mutex_lock(&c->lock);
        while (c->count == SLOTS && !c->stop)
            pthread_cond_wait(&c->cond, &c->lock);
        const int slot = c->head;
        pthread_mutex_unlock(&c->lock);
        if (c->stop)
            break;
        const uint32_t n = c->total - c->next < CHUNK ? c->total - c->next : CHUNK;
        if (read_sectors(c, c->next, n, c->buf[slot]) != 0)
            break;
        pthread_mutex_lock(&c->lock);
        c->len[slot] = n * SECTOR;
        c->head = (c->head + 1) % SLOTS;
        c->count++;
        c->next += n;
        pthread_cond_broadcast(&c->cond);
        pthread_mutex_unlock(&c->lock);
    }
    pthread_mutex_lock(&c->lock);
    c->eof = 1;
    pthread_cond_broadcast(&c->cond);
    pthread_mutex_unlock(&c->lock);
    return NULL;
}

int gp_drive_room(const char *out, uint64_t need, uint64_t total, char *why, size_t why_size)
{
    char dir[1100];
    snprintf(dir, sizeof dir, "%s", out);
    char *slash = strrchr(dir, '/');
    if (slash && slash != dir)
        *slash = 0;
    struct statfs sf;
    if (statfs(dir, &sf) != 0)
        return 0;
    if (strstr(sf.f_fstypename, "msdos") && total >= (4ull << 30)) {
        snprintf(why, why_size, "This drive is FAT32, which can't hold a file over 4 GB. Use an exFAT drive");
        return -1;
    }
    const uint64_t free_bytes = (uint64_t)sf.f_bavail * sf.f_bsize;
    if (free_bytes < need + (64ull << 20)) {
        snprintf(why, why_size, "Not enough space: this needs %.1f GB, there are %.1f GB free", need / 1e9, free_bytes / 1e9);
        return -1;
    }
    return 0;
}

int gp_drive_copy(const char *dev, const char *out, gp_drive_progress progress, void *ctx, char *why, size_t why_size)
{
    copy_t c;
    memset(&c, 0, sizeof c);
    c.pfd = -1;
    why[0] = 0;
    c.fd = open_drive(dev);
    if (c.fd < 0) {
        snprintf(why, why_size, "Can't open the disc drive (%s)", strerror(errno));
        return -1;
    }
    const int64_t bytes = media_bytes(c.fd);
    if (bytes < SECTOR) {
        snprintf(why, why_size, "No disc in the drive");
        close(c.fd);
        return -1;
    }
    c.total = (uint32_t)(bytes / SECTOR);
#if HAVE_CAM
    if (!strncmp(dev, "/dev/", 5))
        c.pfd = open_pass(c.fd);
#endif
    char part[1100];
    snprintf(part, sizeof part, "%s.part", out);
    /* An earlier copy of this disc to here that was interrupted: continue it from its last whole chunk. */
    uint32_t start = 0;
    struct stat st;
    if (stat(part, &st) == 0 && st.st_size > 0 && st.st_size < bytes)
        start = (uint32_t)(st.st_size / SECTOR) / CHUNK * CHUNK;
    const uint64_t total = (uint64_t)c.total * SECTOR;
#ifndef GP_DRIVE_TEST   /* tools/disctest copies part of a disc bigger than the console's free space */
    if (gp_drive_room(out, total - (uint64_t)start * SECTOR, total, why, why_size) != 0)
        goto out;
#endif
    const int wfd = open(part, O_WRONLY | O_CREAT | (start ? 0 : O_TRUNC), 0666);
    if (wfd < 0) {
        snprintf(why, why_size, "Can't write %s (%s)", part, strerror(errno));
        goto out;
    }
    if (start && (ftruncate(wfd, (off_t)start * SECTOR) != 0 || lseek(wfd, (off_t)start * SECTOR, SEEK_SET) < 0))
        start = 0, ftruncate(wfd, 0), lseek(wfd, 0, SEEK_SET);
    c.next = start;
    for (int i = 0; i < SLOTS; i++)
        if (!(c.buf[i] = malloc((size_t)CHUNK * SECTOR))) {
            snprintf(why, why_size, "Out of memory");
            for (int j = 0; j < i; j++)
                free(c.buf[j]);
            close(wfd);
            goto out;
        }
    pthread_mutex_init(&c.lock, NULL);
    pthread_cond_init(&c.cond, NULL);
    pthread_t thread;
    int stopped = 0;
    uint64_t done = (uint64_t)start * SECTOR;
    if (pthread_create(&thread, NULL, reader, &c) != 0) {
        snprintf(why, why_size, "Can't start the reader (%s)", strerror(errno));
        c.fatal = 1;
    } else {
        if (progress && progress(ctx, done, total, 0))
            c.stop = stopped = 1;
        for (;;) {
            pthread_mutex_lock(&c.lock);
            while (!c.count && !c.eof && !c.fatal)
                pthread_cond_wait(&c.cond, &c.lock);
            if (!c.count || c.fatal || c.stop) {
                pthread_mutex_unlock(&c.lock);
                break;
            }
            const int slot = c.tail;
            const uint32_t len = c.len[slot];
            pthread_mutex_unlock(&c.lock);
            size_t off = 0;
            while (off < len) {
                const ssize_t w = write(wfd, c.buf[slot] + off, len - off);
                if (w <= 0) {
                    if (w < 0 && errno == EINTR)
                        continue;
                    fail(&c, "%s", errno == EFBIG ? "This drive can't hold a file this big (FAT32?). Use an exFAT drive"
                                   : errno == ENOSPC ? "The drive filled up" : strerror(errno));
                    break;
                }
                off += (size_t)w;
            }
            if (off < len)
                break;
            done += len;
            pthread_mutex_lock(&c.lock);
            c.tail = (c.tail + 1) % SLOTS;
            c.count--;
            pthread_cond_broadcast(&c.cond);
            pthread_mutex_unlock(&c.lock);
            if (progress && progress(ctx, done, total, c.bad)) {
                pthread_mutex_lock(&c.lock);
                c.stop = stopped = 1;
                pthread_cond_broadcast(&c.cond);
                pthread_mutex_unlock(&c.lock);
                break;
            }
        }
        pthread_join(thread, NULL);
    }
    for (int i = 0; i < SLOTS; i++)
        free(c.buf[i]);
    pthread_mutex_destroy(&c.lock);
    pthread_cond_destroy(&c.cond);
    const int synced = fsync(wfd) == 0;
    close(wfd);
    if (c.fatal) {
        if (!why[0])
            snprintf(why, why_size, "%s", c.why);
    } else if (!stopped && done == total) {
        if (!synced || rename(part, out) != 0)
            snprintf(why, why_size, "Can't finish %s (%s)", out, strerror(errno));
    } else if (!stopped) {
        snprintf(why, why_size, "The copy ended early (%llu of %llu bytes)", (unsigned long long)done,
                 (unsigned long long)total);
    }
    if (c.pfd >= 0)
        close(c.pfd);
    close(c.fd);
    return why[0] ? -1 : stopped ? 1 : 0;
out:
    if (c.pfd >= 0)
        close(c.pfd);
    close(c.fd);
    return -1;
}
