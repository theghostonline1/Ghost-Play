/*
 * gp_ui_backend - the interface's pixels for the player's overlay layer.
 *
 * Embedded React's software backend keeps its framebuffer opaque (every blend
 * forces alpha to 255), which is right for a screen of its own but leaves no
 * holes for the video under Ghost Play's player controls. This backend uses
 * the engine's banded mode instead: for every damaged band of rows the engine
 * calls band_begin (the band is cleared to transparent here), re-composites
 * every layer into it, then band_flush. Blending keeps real premultiplied
 * alpha (Porter-Duff over, alpha included), so a flushed band is exactly what
 * the overlay wants: premultiplied colour where the interface draws, zero
 * where the video shows. Bands land in the canvas as 0xAABBGGRR (bytes R, G, B,
 * A), the order eng_agc_composite_overlay takes.
 */
#include "gp_ui_backend.h"

#include "native_renderer.h"

#include <limits.h>
#include <stdlib.h>
#include <string.h>

#define BAND_ROWS 120

static EmbeddedRenderBackend s_backend;
static uint32_t *s_band;              /* full-width band, premultiplied 0xAARRGGBB */
static uint32_t *s_canvas;            /* the overlay canvas, premultiplied 0xAABBGGRR */
static int s_w, s_h;
static int s_band_y, s_band_h;        /* the band being drawn, screen rows */
static int s_dirty_y0 = INT_MAX, s_dirty_y1 = -1;

/* d * a / 255 for the four bytes of a pixel at once, rounded. */
static inline uint32_t scale(uint32_t p, uint32_t a)
{
    uint32_t rb = (p & 0x00FF00FFu) * a + 0x00800080u;
    rb = ((rb + ((rb >> 8) & 0x00FF00FFu)) >> 8) & 0x00FF00FFu;
    uint32_t ag = ((p >> 8) & 0x00FF00FFu) * a + 0x00800080u;
    ag = ((ag + ((ag >> 8) & 0x00FF00FFu)) >> 8) & 0x00FF00FFu;
    return rb | (ag << 8);
}

/* Premultiplied source over premultiplied destination, alpha included. */
static inline uint32_t over(uint32_t s, uint32_t d)
{
    const uint32_t sa = s >> 24;
    if (sa == 255u)
        return s;
    if (s == 0u)
        return d;
    return s + scale(d, 255u - sa);
}

/* Straight ARGB to premultiplied. */
static inline uint32_t premultiply(uint32_t argb)
{
    const uint32_t a = argb >> 24;
    if (a == 255u)
        return argb;
    return (scale(argb, a) & 0x00FFFFFFu) | (a << 24);
}

/* Clamp [x, x+w) x [y, y+h) (band-local y) to the band; 0 when nothing is left. */
static int clip(int *x, int *y, int *w, int *h, int *sx, int *sy)
{
    if (*x < 0) { *sx -= *x; *w += *x; *x = 0; }
    if (*y < 0) { *sy -= *y; *h += *y; *y = 0; }
    if (*x + *w > s_w)
        *w = s_w - *x;
    if (*y + *h > s_band_h)
        *h = s_band_h - *y;
    return *w > 0 && *h > 0;
}

static void fill_rect_cb(uint32_t argb, int x, int y, int w, int h, void *ctx)
{
    (void)ctx;
    int sx = 0, sy = 0;
    if ((argb >> 24) == 0 || !clip(&x, &y, &w, &h, &sx, &sy))
        return;
    const uint32_t s = premultiply(argb);
    for (int row = 0; row < h; row++) {
        uint32_t *d = s_band + (size_t)(y + row) * (size_t)s_w + (size_t)x;
        if ((s >> 24) == 255u)
            for (int col = 0; col < w; col++)
                d[col] = s;
        else
            for (int col = 0; col < w; col++)
                d[col] = over(s, d[col]);
    }
}

static void copy_rect_cb(const void *src, int stride, int x, int y, int w, int h, void *ctx)
{
    (void)ctx;
    int sx = 0, sy = 0;
    if (!clip(&x, &y, &w, &h, &sx, &sy))
        return;
    for (int row = 0; row < h; row++) {
        const uint32_t *s = (const uint32_t *)((const uint8_t *)src + (size_t)(sy + row) * (size_t)stride) + sx;
        uint32_t *d = s_band + (size_t)(y + row) * (size_t)s_w + (size_t)x;
        for (int col = 0; col < w; col++)
            d[col] = over(s[col], d[col]);
    }
}

static void blend_rect_cb(const void *src, int stride, uint8_t alpha, int x, int y, int w, int h, void *ctx)
{
    (void)ctx;
    int sx = 0, sy = 0;
    if (alpha == 0 || !clip(&x, &y, &w, &h, &sx, &sy))
        return;
    for (int row = 0; row < h; row++) {
        const uint32_t *s = (const uint32_t *)((const uint8_t *)src + (size_t)(sy + row) * (size_t)stride) + sx;
        uint32_t *d = s_band + (size_t)(y + row) * (size_t)s_w + (size_t)x;
        if (alpha == 255)
            for (int col = 0; col < w; col++)
                d[col] = over(s[col], d[col]);
        else
            for (int col = 0; col < w; col++)
                d[col] = over(scale(s[col], alpha), d[col]);
    }
}

/* A source the engine proved opaque: replace. */
static void copy_rect_fmt_cb(const void *src, int stride, ERImageFormat fmt, int x, int y, int w, int h, void *ctx)
{
    (void)ctx;
    int sx = 0, sy = 0;
    if (!clip(&x, &y, &w, &h, &sx, &sy))
        return;
    for (int row = 0; row < h; row++) {
        uint32_t *d = s_band + (size_t)(y + row) * (size_t)s_w + (size_t)x;
        const uint8_t *line = (const uint8_t *)src + (size_t)(sy + row) * (size_t)stride;
        if (fmt == ER_IMG_RGB565) {
            const uint16_t *s = (const uint16_t *)line + sx;
            for (int col = 0; col < w; col++) {
                const uint32_t p = s[col];
                const uint32_t r = (p >> 11) & 31u, g = (p >> 5) & 63u, b = p & 31u;
                d[col] = 0xFF000000u | (((r << 3) | (r >> 2)) << 16) | (((g << 2) | (g >> 4)) << 8) | ((b << 3) | (b >> 2));
            }
        } else {
            memcpy(d, (const uint32_t *)line + sx, (size_t)w * 4u);
        }
    }
}

static void band_begin_cb(int x, int y, int w, int h, void *ctx)
{
    (void)x; (void)w; (void)ctx;
    s_band_y = y;
    s_band_h = h > BAND_ROWS ? BAND_ROWS : h;
    memset(s_band, 0, (size_t)s_w * (size_t)s_band_h * 4u);
}

static void band_flush_cb(void *ctx)
{
    (void)ctx;
    const int rows = s_band_y + s_band_h > s_h ? s_h - s_band_y : s_band_h;
    for (int row = 0; row < rows; row++) {
        const uint32_t *s = s_band + (size_t)row * (size_t)s_w;
        uint32_t *d = s_canvas + (size_t)(s_band_y + row) * (size_t)s_w;
        for (int col = 0; col < s_w; col++) {
            const uint32_t p = s[col];
            d[col] = (p & 0xFF00FF00u) | ((p >> 16) & 0xFFu) | ((p & 0xFFu) << 16);
        }
    }
    if (rows > 0) {
        if (s_band_y < s_dirty_y0)
            s_dirty_y0 = s_band_y;
        if (s_band_y + rows > s_dirty_y1)
            s_dirty_y1 = s_band_y + rows;
    }
}

int gp_ui_backend_init(int width, int height)
{
    s_w = width;
    s_h = height;
    s_band = (uint32_t *)malloc((size_t)width * BAND_ROWS * 4u);
    s_canvas = (uint32_t *)calloc((size_t)width * (size_t)height, 4u);
    if (!s_band || !s_canvas)
        return -1;
    memset(&s_backend, 0, sizeof s_backend);
    s_backend.fill_rect = fill_rect_cb;
    s_backend.copy_rect = copy_rect_cb;
    s_backend.blend_rect = blend_rect_cb;
    s_backend.copy_rect_fmt = copy_rect_fmt_cb;
    s_backend.band_height = BAND_ROWS;
    s_backend.band_begin = band_begin_cb;
    s_backend.band_flush = band_flush_cb;
    embedded_renderer_set_backend(&s_backend);
    return 0;
}

const uint32_t *gp_ui_backend_canvas(void)
{
    return s_canvas;
}

int gp_ui_backend_take_dirty(int *y0, int *y1)
{
    if (s_dirty_y1 < 0)
        return 0;
    *y0 = s_dirty_y0;
    *y1 = s_dirty_y1;
    s_dirty_y0 = INT_MAX;
    s_dirty_y1 = -1;
    return 1;
}

void gp_ui_backend_destroy(void)
{
    free(s_band);
    free(s_canvas);
    s_band = NULL;
    s_canvas = NULL;
}
