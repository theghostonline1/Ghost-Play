/*
 * eng_audio_fx (eng_audio_fx.h): Ghost Play's sound processing on the audio output thread.
 *
 * Speed uses WSOLA: 40 ms Hann windows overlapped by half (they sum to one), each taken from the
 * input near where the speed says it should be, at the offset (within +-10 ms) that best continues
 * the previous window, found on a mono mix, first coarsely then sample by sample. The pitch stays.
 */
#include "eng_audio_fx.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#define RATE      48000.0
#define WIN       1920            /* 40 ms */
#define HOP       (WIN / 2)       /* synthesis hop: 20 ms */
#define SEARCH    480             /* +-10 ms */
#define MAX_CH    8
#define IN_CAP    (48000 * 6)     /* frames of input the stretcher may hold */
#define OUT_CAP   (48000 * 2)

/* --- settings (any thread) ----------------------------------------------------------------- */

volatile int eng_audio_force_stereo = 0;
static volatile double s_speed = 1.0;
static volatile int    s_boost = 100;
static volatile int    s_night = 0;
static volatile int    s_delay_ms = 0;
static float           s_eq_db[ENG_EQ_BANDS];
static volatile int    s_eq_on = 0;
static volatile int    s_eq_generation = 0;
static volatile int    s_reset_gen = 0;   /* bumped by eng_audio_fx_reset; each stage keeps the last it saw */
static int stretch_gen = 0, fx_gen = 0;

void eng_audio_fx_set_speed(double speed)
{
    if (speed < 0.25) speed = 0.25;
    if (speed > 4.0) speed = 4.0;
    s_speed = speed;
}
double eng_audio_fx_speed(void) { return s_speed; }
void eng_audio_fx_set_boost(int percent) { s_boost = percent < 100 ? 100 : percent > 200 ? 200 : percent; }
void eng_audio_fx_set_night(int level) { s_night = level < 0 ? 0 : level > 2 ? 2 : level; }
void eng_audio_fx_set_delay_ms(int ms) { s_delay_ms = ms < -2000 ? -2000 : ms > 2000 ? 2000 : ms; }
double eng_audio_fx_delay_s(void) { return s_delay_ms / 1000.0; }

void eng_audio_fx_set_eq(const float *gains_db)
{
    int on = 0;
    for (int b = 0; b < ENG_EQ_BANDS; b++) {
        float g = gains_db ? gains_db[b] : 0.0f;
        if (g < -12.0f) g = -12.0f;
        if (g > 12.0f) g = 12.0f;
        s_eq_db[b] = g;
        if (fabsf(g) > 0.05f) on = 1;
    }
    s_eq_on = on;
    s_eq_generation++;
}

int eng_audio_fx_active(void)
{
    return fabs(s_speed - 1.0) > 0.001 || s_boost != 100 || s_night || s_eq_on;
}

void eng_audio_fx_reset(void) { s_reset_gen++; }

/* --- the stretcher (audio thread) --------------------------------------------------------- */

static float  *in_buf;            /* interleaved, in_frames valid from index 0 */
static int     in_frames;
static int     in_ch;
static double  analysis;          /* where the next window should start, in in_buf frames */
static int     prev_start = -1;   /* the last window's start, in in_buf frames */
static float  *acc;               /* overlap-add accumulator, WIN frames */
static float  *out_buf;           /* finished frames waiting to be pulled */
static int     out_frames;
static float   hann[WIN];
static int     ready_init;

static void stretch_init(int channels)
{
    if (!ready_init) {
        for (int n = 0; n < WIN; n++) hann[n] = 0.5f - 0.5f * cosf(2.0f * (float)M_PI * n / WIN);
        in_buf = (float *)calloc((size_t)IN_CAP * MAX_CH, sizeof(float));
        acc = (float *)calloc((size_t)WIN * MAX_CH, sizeof(float));
        out_buf = (float *)calloc((size_t)OUT_CAP * MAX_CH, sizeof(float));
        ready_init = 1;
    }
    if (channels != in_ch) {
        in_ch = channels;
        in_frames = out_frames = 0;
        analysis = 0.0;
        prev_start = -1;
        memset(acc, 0, sizeof(float) * WIN * MAX_CH);
    }
}

static void stretch_clear(void)
{
    in_frames = out_frames = 0;
    analysis = 0.0;
    prev_start = -1;
    if (acc) memset(acc, 0, sizeof(float) * WIN * MAX_CH);
}

static float mono(int frame)
{
    const float *f = in_buf + (size_t)frame * in_ch;
    float s = 0.0f;
    for (int c = 0; c < in_ch; c++) s += f[c];
    return s;
}

/* Normalised similarity of the input at a and at b over `len` frames, every `step`th frame. */
static float similarity(int a, int b, int len, int step)
{
    float xy = 0.0f, xx = 1e-9f, yy = 1e-9f;
    for (int i = 0; i < len; i += step) {
        const float x = mono(a + i), y = mono(b + i);
        xy += x * y;
        xx += x * x;
        yy += y * y;
    }
    return xy / sqrtf(xx * yy);
}

/* Drops input no future window can reach. */
static void stretch_compact(void)
{
    int keep_from = (int)analysis - SEARCH - 4;
    if (prev_start >= 0 && prev_start < keep_from) keep_from = prev_start;
    if (keep_from <= 0) return;
    if (keep_from > in_frames) keep_from = in_frames;
    memmove(in_buf, in_buf + (size_t)keep_from * in_ch, sizeof(float) * (size_t)(in_frames - keep_from) * in_ch);
    in_frames -= keep_from;
    analysis -= keep_from;
    if (prev_start >= 0) prev_start -= keep_from;
}

/* Makes as many hops as the input allows. */
static void stretch_run(void)
{
    const double speed = s_speed;
    for (;;) {
        if (out_frames + HOP > OUT_CAP) return;
        const int target = (int)(analysis + 0.5);
        int start = target;
        if (prev_start >= 0) {
            const int natural = prev_start + HOP;
            const int lo = target - SEARCH < 0 ? 0 : target - SEARCH;
            const int hi = target + SEARCH;
            if (hi + WIN > in_frames || natural + HOP > in_frames) return;
            /* Coarse: every 4th offset on every 4th frame; then the best +-4, frame by frame. */
            float best = -2.0f;
            for (int s = lo; s <= hi; s += 4) {
                const float v = similarity(s, natural, HOP, 4);
                if (v > best) { best = v; start = s; }
            }
            const int around = start;
            best = -2.0f;
            for (int s = around - 4; s <= around + 4; s++) {
                if (s < 0 || s + WIN > in_frames) continue;
                const float v = similarity(s, natural, HOP, 1);
                if (v > best) { best = v; start = s; }
            }
        } else if (start + WIN > in_frames) {
            return;
        }
        /* Overlap-add the window; its first half completes the accumulator's first half. */
        const float *src = in_buf + (size_t)start * in_ch;
        for (int n = 0; n < WIN; n++)
            for (int c = 0; c < in_ch; c++) acc[(size_t)n * in_ch + c] += src[(size_t)n * in_ch + c] * hann[n];
        memcpy(out_buf + (size_t)out_frames * in_ch, acc, sizeof(float) * HOP * in_ch);
        out_frames += HOP;
        memmove(acc, acc + (size_t)HOP * in_ch, sizeof(float) * HOP * in_ch);
        memset(acc + (size_t)HOP * in_ch, 0, sizeof(float) * HOP * in_ch);
        prev_start = start;
        analysis += HOP * speed;
        stretch_compact();
    }
}

void eng_audio_stretch_push(const float *in, int frames, int channels)
{
    if (stretch_gen != s_reset_gen) { stretch_clear(); stretch_gen = s_reset_gen; }
    stretch_init(channels);
    if (in_frames + frames > IN_CAP) frames = IN_CAP - in_frames;
    if (frames <= 0) return;
    memcpy(in_buf + (size_t)in_frames * channels, in, sizeof(float) * (size_t)frames * channels);
    in_frames += frames;
    if (fabs(s_speed - 1.0) <= 0.001) {
        /* Speed 1: straight through, after whatever the stretcher already made. */
        const int room = OUT_CAP - out_frames;
        const int take = in_frames < room ? in_frames : room;
        memcpy(out_buf + (size_t)out_frames * channels, in_buf, sizeof(float) * (size_t)take * channels);
        out_frames += take;
        memmove(in_buf, in_buf + (size_t)take * channels, sizeof(float) * (size_t)(in_frames - take) * channels);
        in_frames -= take;
        analysis = 0.0;
        prev_start = -1;
        memset(acc, 0, sizeof(float) * WIN * MAX_CH);
        return;
    }
    stretch_run();
}

int eng_audio_stretch_ready(void) { return stretch_gen != s_reset_gen ? 0 : out_frames; }

int eng_audio_stretch_pull(float *out, int frames, int channels)
{
    if (stretch_gen != s_reset_gen) { stretch_clear(); stretch_gen = s_reset_gen; return 0; }
    if (channels != in_ch || out_frames < frames) return 0;
    memcpy(out, out_buf, sizeof(float) * (size_t)frames * channels);
    memmove(out_buf, out_buf + (size_t)frames * channels, sizeof(float) * (size_t)(out_frames - frames) * channels);
    out_frames -= frames;
    return frames;
}

/* --- equaliser, night mode, boost, limiter -------------------------------------------------- */

typedef struct { float b0, b1, b2, a1, a2; } biquad;
static biquad eq[ENG_EQ_BANDS];
static float  eq_z[ENG_EQ_BANDS][MAX_CH][2];
static int    eq_generation = -1;
static const float kBands[ENG_EQ_BANDS] = {31, 62, 125, 250, 500, 1000, 2000, 4000, 8000, 16000};

static void eq_design(void)
{
    for (int b = 0; b < ENG_EQ_BANDS; b++) {
        /* RBJ peaking EQ, Q 1.0 */
        const double A = pow(10.0, s_eq_db[b] / 40.0), w = 2.0 * M_PI * kBands[b] / RATE;
        const double alpha = sin(w) / 2.0, cw = cos(w);
        const double a0 = 1.0 + alpha / A;
        eq[b].b0 = (float)((1.0 + alpha * A) / a0);
        eq[b].b1 = (float)((-2.0 * cw) / a0);
        eq[b].b2 = (float)((1.0 - alpha * A) / a0);
        eq[b].a1 = (float)((-2.0 * cw) / a0);
        eq[b].a2 = (float)((1.0 - alpha / A) / a0);
    }
    eq_generation = s_eq_generation;
}

static float env = 0.0f;   /* night mode's level follower */

void eng_audio_fx_process(float *buf, int frames, int ch)
{
    if (fx_gen != s_reset_gen) { memset(eq_z, 0, sizeof eq_z); env = 0.0f; fx_gen = s_reset_gen; }
    if (s_eq_on) {
        if (eq_generation != s_eq_generation) eq_design();
        for (int b = 0; b < ENG_EQ_BANDS; b++) {
            if (fabsf(s_eq_db[b]) <= 0.05f) continue;
            const biquad q = eq[b];
            for (int c = 0; c < ch; c++) {
                float z1 = eq_z[b][c][0], z2 = eq_z[b][c][1];
                for (int n = 0; n < frames; n++) {
                    float *x = &buf[(size_t)n * ch + c];
                    const float y = q.b0 * *x + z1;   /* transposed direct form II */
                    z1 = q.b1 * *x - q.a1 * y + z2;
                    z2 = q.b2 * *x - q.a2 * y;
                    *x = y;
                }
                eq_z[b][c][0] = z1;
                eq_z[b][c][1] = z2;
            }
        }
    }
    const float boost = s_boost / 100.0f;
    const int night = s_night;
    /* Night mode: -24 dB threshold, 2.5:1 (low) or 4:1 (high), 5 ms attack, 250 ms release, +4/+8 dB make-up. */
    const float ratio = night == 1 ? 2.5f : 4.0f, makeup = night == 1 ? 4.0f : 8.0f;
    const float attack = 1.0f - expf(-1.0f / (0.005f * (float)RATE));
    const float release = 1.0f - expf(-1.0f / (0.250f * (float)RATE));
    for (int n = 0; n < frames; n++) {
        float *f = &buf[(size_t)n * ch];
        float gain = boost;
        if (night) {
            float peak = 0.0f;
            for (int c = 0; c < ch; c++) peak = fmaxf(peak, fabsf(f[c]));
            env += (peak > env ? attack : release) * (peak - env);
            const float level_db = 20.0f * log10f(env + 1e-9f);
            const float over = level_db + 24.0f;
            const float reduce_db = over > 0.0f ? over * (1.0f - 1.0f / ratio) : 0.0f;
            gain *= powf(10.0f, (makeup - reduce_db) / 20.0f);
        }
        for (int c = 0; c < ch; c++) {
            float x = f[c] * gain;
            /* Soft limiter above -1 dBFS: smooth, never past full scale. */
            const float t = 0.89f;
            if (x > t) x = t + (1.0f - t) * tanhf((x - t) / (1.0f - t));
            else if (x < -t) x = -t - (1.0f - t) * tanhf((-x - t) / (1.0f - t));
            f[c] = x;
        }
    }
}
