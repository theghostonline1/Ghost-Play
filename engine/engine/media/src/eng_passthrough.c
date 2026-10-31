/* eng_passthrough.c - HDMI bitstream output (see eng_passthrough.h).
 *
 * IEC 61937 framing: a burst is Pa 0xF872, Pb 0x4E1F, Pc (data type), Pd (length), then the
 * payload as 16-bit words, padded with zeros to the burst's repetition period. Each port frame is
 * one S16 stereo sample pair, little-endian, so payload bytes a, b travel as the sample 0xaabb.
 *   AC-3     type 0x01 | bsmod << 8, 1536 samples -> 6144 bytes at 48 kHz, Pd in bits
 *   E-AC-3   type 0x15, six audio blocks -> 24576 bytes at 192 kHz, Pd in bytes
 *   DTS      types 0x0B/0x0C/0x0D for 512/1024/2048 samples, samples x 4 bytes at 48 kHz, Pd in bits
 *            (the core only: a DTS-HD stream's extension substream is skipped)
 *   TrueHD   type 0x16, 24 access units in one 61424-byte MAT frame -> 61440 bytes, 768 kHz port
 * Receivers follow HDMI format changes slowly, so a switch is bracketed by null bursts and spaced
 * from the last reset (the research's settle times). */
#include "eng_passthrough.h"
#ifndef PT_TEST
#include "eng_boot_log.h"
#else
void eng_boot_log(const char *fmt, ...);
#endif

#include <libavcodec/codec_id.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

int sceAudioOutOutput(int handle, const void *ptr);
int sceAudioOutExOpen(int user, int mode);
int sceAudioOutExClose(int handle);
int sceAudioOutExConfigureOutput(int zero, unsigned flags, int mode, int target, uint64_t option);
int sceAudioOutSysOpen(int user, int mode);
int sceAudioOutSysClose(int handle);
int sceAudioOutSysConfigureOutput(int type, unsigned flags, int mode, int target, uint64_t option);
int sceAudioOutSysGetHdmiMonitorInfo(int type, void *info, uint32_t size);

enum { LEAD_IN_MS = 400, LEAD_OUT_MS = 500, AFTER_CLOSE_MS = 250, AFTER_RESET_MS = 400, RESET_GAP_MS = 1000 };
enum { RING = 96 };                       /* grains: ~0.5 s */
enum { STREAM_CAP = 512 * 1024 };         /* compressed bytes waiting to be packed */
enum { MAT_FRAME = 61424, MAT_BURST = 61440, MAT_UNITS = 24, MAT_MIDDLE = 30708, MAT_SECOND = 30720 };

typedef struct {
    int bit;             /* ENG_PT_* */
    int coding;          /* CEA-861 audio coding type, as the sink lists it */
    int mode;            /* Ex / Sys output mode */
    int sys;             /* the Sys port (TrueHD) */
    int grain_frames;    /* port frames per sceAudioOutOutput */
    int frame_bytes;     /* 4 = S16 stereo, 16 = S16 8-channel */
    const char *name;
} carrier_t;

static const carrier_t k_ac3 = {ENG_PT_AC3, 2, 0, 0, 256, 4, "Dolby Digital"};
static const carrier_t k_eac3 = {ENG_PT_EAC3, 10, 3, 0, 1024, 4, "Dolby Digital Plus"};
static const carrier_t k_dts = {ENG_PT_DTS, 7, 2, 0, 256, 4, "DTS"};
static const carrier_t k_truehd = {ENG_PT_TRUEHD, 12, 5, 1, 1024, 16, "Dolby TrueHD"};

static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static volatile int g_allowed = ENG_PT_AC3 | ENG_PT_EAC3 | ENG_PT_DTS;
static const carrier_t *g_c;              /* active carrier, NULL when off */
static int g_handle = -1;
static long long g_last_reset_ms = -100000;

static uint8_t *g_stream;                 /* compressed bytes not yet packed */
static int g_stream_len;
static uint8_t *g_pending;                /* burst bytes short of a whole grain */
static int g_pending_len;
static uint8_t *g_ring;                   /* RING grains */
static int g_head, g_count;
static uint8_t *g_null;                   /* one grain of null data */
static uint8_t *g_burst;                  /* scratch: the largest burst */
static uint8_t *g_mat;                    /* scratch: one MAT frame */

static long long now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static int grain_bytes(void) { return g_c ? g_c->grain_frames * g_c->frame_bytes : 0; }

/* Port frames consumed per second: 48 kHz, or 192 kHz for the E-AC-3 and MAT ports. */
static int frame_rate(const carrier_t *c) { return c->grain_frames == 256 ? 48000 : 192000; }

static void send_nulls(int ms)
{
    if (g_handle < 1 || !g_c)
        return;
    const int grains = ms * frame_rate(g_c) / 1000 / g_c->grain_frames;
    for (int i = 0; i < grains; i++)
        sceAudioOutOutput(g_handle, g_null);
}

void eng_pt_set_allowed(int mask) { g_allowed = mask; }

static volatile int g_reopen;
void eng_pt_request_reopen(void) { g_reopen = 1; }
int eng_pt_take_reopen(void) { const int r = g_reopen; g_reopen = 0; return r; }

/* ---- the HDMI sink ------------------------------------------------------------------------ */

static int sink_query(char *name, int name_cap, int *listed)
{
    uint8_t info[0x180];
    memset(info, 0, sizeof info);
    *listed = 0;
    if (name_cap > 0)
        name[0] = 0;
    if (sceAudioOutSysGetHdmiMonitorInfo(1, info, sizeof info) < 0)
        return -1;
    if (name_cap > 14) {
        memcpy(name, info + 0x0B, 13);
        name[13] = 0;
        for (int i = 0; i < 13; i++)
            if (name[i] && (name[i] < 0x20 || name[i] > 0x7E)) name[i] = 0;
        for (int i = (int)strlen(name) - 1; i >= 0 && name[i] == ' '; i--) name[i] = 0;
    }
    /* Short audio descriptors: a count at 0x94, then 8-byte entries [coding, channels, ...]. */
    uint32_t count = 0;
    memcpy(&count, info + 0x94, sizeof count);
    int mask = 0;
    for (uint32_t i = 0; i < count && 0x98 + (i + 1) * 8 <= sizeof info; i++) {
        const int coding = info[0x98 + i * 8];
        if (coding == 0 || coding > 15)
            break;
        (*listed)++;
        mask |= coding == k_ac3.coding ? ENG_PT_AC3 : coding == k_eac3.coding ? ENG_PT_EAC3
              : coding == k_dts.coding || coding == 11 ? ENG_PT_DTS : coding == k_truehd.coding ? ENG_PT_TRUEHD : 0;
    }
    return mask;
}

const char *eng_pt_sink_json(void)
{
    static char out[256];
    char name[32];
    int listed = 0;
    const int mask = sink_query(name, sizeof name, &listed);
    if (mask < 0) {
        snprintf(out, sizeof out, "{\"name\":\"\",\"formats\":[],\"mask\":0,\"known\":false}");
        return out;
    }
    snprintf(out, sizeof out, "{\"name\":\"%s\",\"formats\":[%s%s%s%s],\"mask\":%d,\"known\":%s}", name,
             mask & ENG_PT_AC3 ? "\"Dolby Digital\"," : "", mask & ENG_PT_EAC3 ? "\"Dolby Digital Plus\"," : "",
             mask & ENG_PT_DTS ? "\"DTS\"," : "", mask & ENG_PT_TRUEHD ? "\"Dolby TrueHD\"," : "", mask,
             listed ? "true" : "false");
    char *comma = strstr(out, ",]");
    if (comma)
        memmove(comma, comma + 1, strlen(comma));
    return out;
}

/* ---- port lifetime ------------------------------------------------------------------------ */

static void release_buffers(void)
{
    free(g_stream); free(g_pending); free(g_ring); free(g_null); free(g_burst); free(g_mat);
    g_stream = g_pending = g_ring = g_null = g_burst = g_mat = NULL;
    g_stream_len = g_pending_len = g_head = g_count = 0;
}

int eng_pt_begin(int av_codec_id)
{
    const carrier_t *c = av_codec_id == AV_CODEC_ID_AC3 ? &k_ac3 : av_codec_id == AV_CODEC_ID_EAC3 ? &k_eac3
                       : av_codec_id == AV_CODEC_ID_DTS ? &k_dts : av_codec_id == AV_CODEC_ID_TRUEHD ? &k_truehd : NULL;
    if (!c || !(g_allowed & c->bit) || g_c)
        return 0;
    char name[32];
    int listed = 0;
    const int sink = sink_query(name, sizeof name, &listed);
    /* A sink that lists its formats must list this one; one that lists none (a splitter, a
     * capture card) gets the attempt. */
    if (sink >= 0 && listed && !(sink & c->bit)) {
        eng_boot_log("passthrough: %s not offered by '%s' (mask %d), decoding", c->name, name, sink);
        return 0;
    }
    const int gb = c->grain_frames * c->frame_bytes;
    g_stream = malloc(STREAM_CAP);
    g_pending = malloc(MAT_BURST + gb);
    g_ring = malloc((size_t)RING * gb);
    g_null = calloc(1, gb);
    g_burst = malloc(MAT_BURST);
    g_mat = malloc(MAT_FRAME);
    if (!g_stream || !g_pending || !g_ring || !g_null || !g_burst || !g_mat) {
        release_buffers();
        return 0;
    }
    /* Null data (type 0): keeps the receiver locked between frames. */
    g_null[0] = 0x72; g_null[1] = 0xF8; g_null[2] = 0x1F; g_null[3] = 0x4E;

    const long long since = now_ms() - g_last_reset_ms;
    if (since < RESET_GAP_MS)
        usleep((useconds_t)(RESET_GAP_MS - since) * 1000);
    /* The port first, then the switch (the system's own order). */
    const int h = c->sys ? sceAudioOutSysOpen(0xFF, c->mode) : sceAudioOutExOpen(0xFF, c->mode);
    if (h < 1) {
        eng_boot_log("passthrough: open mode %d -> 0x%08x, decoding", c->mode, (unsigned)h);
        release_buffers();
        return 0;
    }
    const int rc = c->sys ? sceAudioOutSysConfigureOutput(1, 0, c->mode, 1, 0)
                          : sceAudioOutExConfigureOutput(0, 0, c->mode, 1, 0);
    if (rc < 0) {
        eng_boot_log("passthrough: configure mode %d -> 0x%08x, decoding", c->mode, (unsigned)rc);
        c->sys ? sceAudioOutSysClose(h) : sceAudioOutExClose(h);
        sceAudioOutExConfigureOutput(0, 0, 0xFF, 0xFF, 0);
        g_last_reset_ms = now_ms();
        release_buffers();
        return 0;
    }
    pthread_mutex_lock(&g_lock);
    g_handle = h;
    g_c = c;
    pthread_mutex_unlock(&g_lock);
    send_nulls(LEAD_IN_MS);
    eng_boot_log("passthrough: %s on '%s' (mode %d, handle %d)", c->name, name, c->mode, h);
    return 1;
}

void eng_pt_end(void)
{
    if (!g_c)
        return;
    send_nulls(LEAD_OUT_MS);
    sceAudioOutOutput(g_handle, NULL);
    const int sys = g_c->sys;
    pthread_mutex_lock(&g_lock);
    const int h = g_handle;
    g_c = NULL;
    g_handle = -1;
    pthread_mutex_unlock(&g_lock);
    sys ? sceAudioOutSysClose(h) : sceAudioOutExClose(h);
    usleep(AFTER_CLOSE_MS * 1000);
    sceAudioOutExConfigureOutput(0, 0, 0xFF, 0xFF, 0);
    g_last_reset_ms = now_ms();
    usleep(AFTER_RESET_MS * 1000);
    pthread_mutex_lock(&g_lock);
    release_buffers();
    pthread_mutex_unlock(&g_lock);
    eng_boot_log("passthrough: off, PCM restored");
}

void eng_pt_flush(void)
{
    pthread_mutex_lock(&g_lock);
    g_stream_len = g_pending_len = g_head = g_count = 0;
    pthread_mutex_unlock(&g_lock);
}

int eng_pt_active(void) { return g_c != NULL; }
const char *eng_pt_name(void) { const carrier_t *c = g_c; return c ? c->name : ""; }

/* ---- packing ------------------------------------------------------------------------------ */

static const uint16_t k_ac3_words[38][3] = {
    {64, 69, 96}, {64, 70, 96}, {80, 87, 120}, {80, 88, 120}, {96, 104, 144}, {96, 105, 144},
    {112, 121, 168}, {112, 122, 168}, {128, 139, 192}, {128, 140, 192}, {160, 174, 240}, {160, 175, 240},
    {192, 208, 288}, {192, 209, 288}, {224, 243, 336}, {224, 244, 336}, {256, 278, 384}, {256, 279, 384},
    {320, 348, 480}, {320, 349, 480}, {384, 417, 576}, {384, 418, 576}, {448, 487, 672}, {448, 488, 672},
    {512, 557, 768}, {512, 558, 768}, {640, 696, 960}, {640, 697, 960}, {768, 835, 1152}, {768, 836, 1152},
    {896, 975, 1344}, {896, 976, 1344}, {1024, 1114, 1536}, {1024, 1115, 1536}, {1152, 1253, 1728},
    {1152, 1254, 1728}, {1280, 1393, 1920}, {1280, 1394, 1920},
};

typedef struct { int size, samples, blocks, dependent, bsmod; } frame_t;

static int ac3_sync(const uint8_t *d, int n, int at) { return at + 6 <= n && d[at] == 0x0B && d[at + 1] == 0x77; }
static int dts_sync(const uint8_t *d, int n, int at)
{
    return at + 10 <= n && d[at] == 0x7F && d[at + 1] == 0xFE && d[at + 2] == 0x80 && d[at + 3] == 0x01;
}

/* The frame at `at`; size 0 when it is not whole yet (or not a frame). */
static frame_t parse(const uint8_t *d, int n, int at)
{
    frame_t f = {0};
    if (g_c == &k_ac3 || g_c == &k_eac3) {
        if (!ac3_sync(d, n, at))
            return f;
        const int bsid = d[at + 5] >> 3;
        if (bsid <= 10) {
            const int fscod = d[at + 4] >> 6, frmsizecod = d[at + 4] & 0x3F;
            if (fscod > 2 || frmsizecod > 37)
                return f;
            f.size = k_ac3_words[frmsizecod][fscod] * 2;
            f.samples = 1536;
            f.blocks = 6;
            f.bsmod = d[at + 5] & 7;
        } else {
            static const int blocks[4] = {1, 2, 3, 6};
            const int fscod = d[at + 4] >> 6;
            f.size = ((((d[at + 2] & 7) << 8) | d[at + 3]) + 1) * 2;
            f.blocks = fscod == 3 ? 6 : blocks[(d[at + 4] >> 4) & 3];
            f.samples = f.blocks * 256;
            f.dependent = (d[at + 2] >> 6) == 1;
        }
    } else if (g_c == &k_dts) {
        if (!dts_sync(d, n, at))
            return f;
        f.samples = ((((d[at + 4] & 1) << 6) | (d[at + 5] >> 2)) + 1) * 32;
        f.size = (((d[at + 5] & 3) << 12) | (d[at + 6] << 4) | (d[at + 7] >> 4)) + 1;
    } else if (g_c == &k_truehd) {
        /* An access unit opens with 4 check bits and its length in 16-bit words. */
        if (at + 2 > n)
            return f;
        f.size = (((d[at] & 0x0F) << 8) | d[at + 1]) * 2;
        f.samples = 40;
    }
    if (f.size <= 0 || at + f.size > n)
        f.size = 0;
    return f;
}

static int burst(uint16_t type, uint16_t length, const uint8_t *payload, int size, int burst_bytes)
{
    uint8_t *b = g_burst;
    memset(b, 0, (size_t)burst_bytes);
    b[0] = 0x72; b[1] = 0xF8; b[2] = 0x1F; b[3] = 0x4E;
    b[4] = type & 0xFF; b[5] = type >> 8; b[6] = length & 0xFF; b[7] = length >> 8;
    for (int i = 0; i < size; i += 2) {
        b[8 + i] = i + 1 < size ? payload[i + 1] : 0;
        b[8 + i + 1] = payload[i];
    }
    return burst_bytes;
}

/* One burst from the front of the stream: its length (0 = wait for more), and how many stream
 * bytes it used in *used. */
static int next_burst(int *used)
{
    const uint8_t *d = g_stream;
    const int n = g_stream_len;
    int at = 0;
    *used = 0;
    if (g_c != &k_truehd) {
        while (at < n && !(g_c == &k_dts ? dts_sync(d, n, at) : ac3_sync(d, n, at)))
            at++;
        *used = at;   /* bytes before a sync word are dropped */
    }
    const frame_t first = parse(d, n, at);
    if (!first.size)
        return 0;
    if (g_c == &k_ac3) {
        *used = at + first.size;
        return first.size + 8 > 6144 ? -1 : burst((uint16_t)(0x01 | first.bsmod << 8), (uint16_t)(first.size * 8), d + at, first.size, 6144);
    }
    if (g_c == &k_eac3) {
        int end = at, blocks = 0;
        for (;;) {
            const frame_t f = parse(d, n, end);
            if (!f.size)
                return 0;   /* the burst's six blocks are not all here yet */
            if (!f.dependent && blocks >= 6)
                break;      /* the next independent frame opens the next burst */
            if (!f.dependent)
                blocks += f.blocks;
            end += f.size;
        }
        *used = end;
        return end - at + 8 > 24576 ? -1 : burst(0x15, (uint16_t)(end - at), d + at, end - at, 24576);
    }
    if (g_c == &k_dts) {
        const uint16_t type = first.samples == 512 ? 0x0B : first.samples == 1024 ? 0x0C : first.samples == 2048 ? 0x0D : 0;
        *used = at + first.size;
        if (!type || first.size + 8 > first.samples * 4)
            return -1;
        return burst(type, (uint16_t)(first.size * 8), d + at, first.size, first.samples * 4);
    }
    /* TrueHD: 24 access units, the first twelve before the middle code, in one MAT frame. */
    int cur = 0, units = 0;
    while (units < MAT_UNITS) {
        const frame_t f = parse(d, n, cur);
        if (!f.size)
            return 0;
        cur += f.size;
        units++;
    }
    static const uint8_t start[20] = {0x07, 0x9E, 0x00, 0x03, 0x84, 0x01, 0x01, 0x01, 0x80, 0x00,
                                      0x56, 0xA5, 0x3B, 0xF4, 0x81, 0x83, 0x49, 0x80, 0x77, 0xE0};
    static const uint8_t middle[12] = {0xC3, 0xC1, 0x42, 0x49, 0x3B, 0xFA, 0x82, 0x83, 0x49, 0x80, 0x77, 0xE0};
    static const uint8_t end_code[16] = {0xC3, 0xC2, 0xC0, 0xC4, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x97, 0x11};
    memset(g_mat, 0, MAT_FRAME);
    memcpy(g_mat, start, sizeof start);
    memcpy(g_mat + MAT_MIDDLE, middle, sizeof middle);
    memcpy(g_mat + MAT_FRAME - sizeof end_code, end_code, sizeof end_code);
    int pos = sizeof start, packed = 0;
    cur = 0;
    while (packed < MAT_UNITS) {
        const frame_t f = parse(d, n, cur);
        if (packed == 12 && pos < MAT_SECOND)
            pos = MAT_SECOND;
        int limit = pos < MAT_MIDDLE ? MAT_MIDDLE : MAT_FRAME - (int)sizeof end_code;
        if (pos + f.size > limit && pos < MAT_MIDDLE) {
            pos = MAT_SECOND;
            limit = MAT_FRAME - (int)sizeof end_code;
        }
        if (pos + f.size > limit)
            break;   /* the rest open the next frame */
        memcpy(g_mat + pos, d + cur, (size_t)f.size);
        pos += f.size;
        cur += f.size;
        packed++;
    }
    if (!packed) {
        *used = parse(d, n, 0).size;   /* a unit no MAT frame can hold: skip it */
        return -1;
    }
    *used = cur;
    return burst(0x16, MAT_FRAME, g_mat, MAT_FRAME, MAT_BURST);
}

void eng_pt_push(const uint8_t *data, int size)
{
    pthread_mutex_lock(&g_lock);
    if (!g_c || !data || size <= 0) {
        pthread_mutex_unlock(&g_lock);
        return;
    }
    if (g_stream_len + size > STREAM_CAP)
        g_stream_len = 0;   /* lost sync somewhere: start over at the next frame */
    memcpy(g_stream + g_stream_len, data, (size_t)size);
    g_stream_len += size;
    const int gb = grain_bytes();
    for (;;) {
        int used = 0;
        const int len = next_burst(&used);
        if (used > 0) {
            memmove(g_stream, g_stream + used, (size_t)(g_stream_len - used));
            g_stream_len -= used;
        }
        if (len == 0)
            break;
        if (len < 0) {
            eng_boot_log("passthrough: a frame that does not fit its burst, skipped");
            continue;
        }
        /* Whole grains go to the ring; a burst that is not a whole number of them (MAT is 3.75)
         * carries its tail into the next one. */
        memcpy(g_pending + g_pending_len, g_burst, (size_t)len);
        g_pending_len += len;
        int off = 0;
        while (g_pending_len - off >= gb && g_count < RING) {
            memcpy(g_ring + (size_t)((g_head + g_count) % RING) * gb, g_pending + off, (size_t)gb);
            g_count++;
            off += gb;
        }
        if (g_pending_len - off >= gb)
            off = g_pending_len - g_pending_len % gb;   /* ring full: the oldest audio is lost */
        memmove(g_pending, g_pending + off, (size_t)(g_pending_len - off));
        g_pending_len -= off;
    }
    pthread_mutex_unlock(&g_lock);
}

int eng_pt_queued(void)
{
    return g_count;
}

int eng_pt_output(int media)
{
    static uint8_t *grain;
    static int grain_cap;
    pthread_mutex_lock(&g_lock);
    if (!g_c) {
        pthread_mutex_unlock(&g_lock);
        return -1;
    }
    const int gb = grain_bytes(), h = g_handle;
    if (grain_cap < gb) {
        free(grain);
        grain = malloc((size_t)gb);
        grain_cap = grain ? gb : 0;
    }
    const int have = media && g_count > 0 && grain;
    if (have) {
        memcpy(grain, g_ring + (size_t)g_head * gb, (size_t)gb);
        g_head = (g_head + 1) % RING;
        g_count--;
    } else if (grain) {
        memcpy(grain, g_null, (size_t)gb);
    }
    pthread_mutex_unlock(&g_lock);
    if (grain)
        sceAudioOutOutput(h, grain);
    return have;
}
