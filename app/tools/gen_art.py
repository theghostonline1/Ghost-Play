#!/usr/bin/env python3
"""Bake Ghost Play's brand art and icons.

Ghost Play is Ghost Stream's sibling, so the mark is the same theghostonline.dev ghost
(site/public/assets/img/logo.svg geometry), on the house purple instead of Ghost Stream's gold,
with the eyes replaced by one play triangle cut through the body. Everything is drawn once here at
the exact render-pixel size the app shows it, so the CPU raster only blits it. Outputs:

  ghost-play/assets/*.png     splash plate, ghost, corner mask, small mark, play badge, button glyphs
  ghost-play/assets/i|ib/*.png  white icon masks at two sizes, tinted in the app with tint-* classes
  ghost-play/icons.js         imports of every icon, generated
  ghost-play/art.js           splash placement and icon sizes (render px), generated
  ghost-play/sce_sys/*.png    icon0 (512), pic0 and pic1 (1920x1080)
  ../docs/ghostplay_tile_concept.png and ../docs/ghost_pair.png (both tiles side by side)

Run with a Python that has Pillow, e.g. the ps5-react venv:
  ~/Developer/gc/ps5-react/.venv/bin/python app/tools/gen_art.py
"""
import json
import math
from pathlib import Path

from PIL import Image, ImageChops, ImageDraw, ImageFilter, ImageFont

HERE = Path(__file__).resolve().parent
APP = HERE.parent / "ghost-play"
DOCS = HERE.parent.parent / "docs"
STREAM_ICON = HERE.parents[2] / "ps5stream" / "app" / "ps5-stream" / "sce_sys" / "icon0.png"
SS = 8  # supersampling factor; everything is drawn large and box-filtered down

# Tokens: Ghost Stream's rose to violet wash (user 2026-11-10: same colours, Ghost Play keeps its play face).
BG = (13, 12, 22)
ROSE = (255, 77, 125)
VIOLET = (122, 77, 255)
PLATE_TOP = (159, 136, 255)
PLATE = (132, 102, 255)
PLATE_BOTTOM = (91, 61, 240)
PLAY_TOP = (251, 250, 255)
PLAY_BOTTOM = (236, 232, 250)
SHADOW = (40, 20, 110)
HIGHLIGHT = (246, 243, 255)
EDGE_DARK = (40, 20, 110)
INK = (244, 242, 250)
SOFT = (206, 202, 224)
TILE_RADIUS = 15 / 64  # the theghostonline.dev tile's corner radius

# The play face: height of the cut triangle as a share of the 64-unit tile, its centre, its corners.
PLAY_K = 0.34
PLAY_CY = 33.6 / 64
PLAY_R = 0.042

RENDER = json.loads((APP / "app.json").read_text())["render"]
SPLASH_PLATE = 216  # 144 logical px at the 1920 render
SPLASH_LEFT = (RENDER["width"] - SPLASH_PLATE) // 2
SPLASH_TOP = 354
SMALL_MARK = 48
BADGE = 60
BUTTON = 33  # controller face-button hint glyphs (22 logical px)
ICON = 36    # 24 logical px (drawn down to 20-22 bilinear)
BIG = 60     # 40 logical px


def down(img, size):
    return img.resize(size, Image.Resampling.BOX)


def vertical(size, stops):
    """RGBA vertical gradient through (offset, rgb[, alpha]) stops."""
    w, h = size
    col = Image.new("RGBA", (1, h))
    px = col.load()
    for y in range(h):
        t = y / max(1, h - 1)
        for (o0, c0), (o1, c1) in zip(stops, stops[1:]):
            if o0 <= t <= o1:
                k = (t - o0) / max(1e-9, o1 - o0)
                c = tuple(round(a + (b - a) * k) for a, b in zip(c0, c1))
                px[0, y] = c if len(c) == 4 else c + (255,)
                break
    return col.resize((w, h))


def rounded_mask(size, radius):
    m = Image.new("L", size, 0)
    ImageDraw.Draw(m).rounded_rectangle((0, 0, size[0] - 1, size[1] - 1), radius=radius, fill=255)
    return m


def _lerp(a, b, k):
    return tuple(round(x + (y - x) * k) for x, y in zip(a, b))


def plate_rose(s):
    """Rose top left through violet to deep indigo bottom right (Ghost Stream's plate), lit top left."""
    small = 256
    img = Image.new("RGB", (small, small))
    px = img.load()
    stops = [(255, 120, 150), ROSE, (178, 70, 220), VIOLET, (64, 38, 178)]
    for y in range(small):
        for x in range(small):
            t = (x * 0.9 + y * 1.1) / (2 * (small - 1)) * (len(stops) - 1)
            i = min(int(t), len(stops) - 2)
            px[x, y] = _lerp(stops[i], stops[i + 1], min(1.0, t - i))
    img = img.resize((s, s), Image.Resampling.BICUBIC).convert("RGBA")
    g = Image.new("L", (s, s), 0)
    rr = 0.42 * s
    ImageDraw.Draw(g).ellipse((0.18 * s - rr, 0.12 * s - rr, 0.18 * s + rr, 0.12 * s + rr), fill=round(255 * 0.55))
    g = g.filter(ImageFilter.GaussianBlur(rr * 0.5))
    glow_l = Image.new("RGBA", (s, s), (255, 170, 190, 255))
    glow_l.putalpha(g)
    return Image.alpha_composite(img, glow_l)


def plate_layer(s, radius_k=TILE_RADIUS):
    """The rose to violet plate at s x s (already supersampled), and its coverage mask."""
    mask = rounded_mask((s, s), round(s * radius_k)) if radius_k else Image.new("L", (s, s), 255)
    body = plate_rose(s)
    # Soft light from the upper left, no glossy stripe.
    light = Image.new("L", (s, s), 0)
    ImageDraw.Draw(light).ellipse((-0.25 * s, -0.55 * s, 0.85 * s, 0.45 * s), fill=64)
    light = light.filter(ImageFilter.GaussianBlur(s * 0.12))
    body = Image.composite(Image.new("RGBA", (s, s), HIGHLIGHT + (255,)), body, light)
    if not radius_k:  # full-bleed (icon0): no edge, or it reads as a frame
        return body, mask
    # A hairline inner edge: light along the top, a touch darker along the bottom.
    edge = max(1, round(s / 110))
    inner = rounded_mask((s - 2 * edge, s - 2 * edge), max(1, round(s * radius_k) - edge))
    ring = mask.copy()
    ring.paste(ImageChops.subtract(ring.crop((edge, edge, s - edge, s - edge)), inner), (edge, edge))
    top = vertical((s, s), [(0, (255, 255, 255, 110)), (0.45, (255, 255, 255, 0)), (1, (255, 255, 255, 0))])
    bottom = vertical((s, s), [(0, EDGE_DARK + (0,)), (0.6, EDGE_DARK + (0,)), (1, EDGE_DARK + (80,))])
    for tone in (top, bottom):
        a = ImageChops.multiply(tone.getchannel("A"), ring)
        body = Image.composite(tone.convert("RGB").convert("RGBA"), body, a)
    body.putalpha(mask)
    return body, mask


def triangle_points(s, height_k, cy_k=0.5):
    """A right-pointing equilateral triangle, centred optically (bbox nudged toward the centroid)."""
    h = s * height_k
    w = h * math.sqrt(3) / 2
    x0 = s / 2 - w / 2 + w * 0.13
    y0 = s * cy_k - h / 2
    return [(x0, y0), (x0 + w, s * cy_k), (x0, y0 + h)]


def rounded_triangle_mask(size, pts, r):
    cx = sum(p[0] for p in pts) / 3
    cy = sum(p[1] for p in pts) / 3
    # For 60-degree corners the inset vertex sits 2r along the bisector, toward the centroid.
    inset = []
    for x, y in pts:
        d = math.hypot(cx - x, cy - y)
        inset.append((x + (cx - x) / d * 2 * r, y + (cy - y) / d * 2 * r))
    m = Image.new("L", size, 0)
    d = ImageDraw.Draw(m)
    d.polygon(inset, fill=255)
    for i, (x, y) in enumerate(inset):
        d.ellipse((x - r, y - r, x + r, y + r), fill=255)
        d.line([inset[i], inset[(i + 1) % 3]], fill=255, width=round(2 * r))
    return m


# theghostonline.dev's ghost in its 64-unit tile: a domed head over a zig-zag hem.
GHOST_HEAD = (32, 31, 16)  # centre x, centre y, radius
GHOST_HEM = [(48, 52.5), (42.67, 48.5), (37.33, 52.5), (32, 48.5), (26.67, 52.5), (21.33, 48.5), (16, 52.5)]


def ghost_mask(s):
    """The ghost with its face as one play triangle, cut through so the plate shows in it."""
    k = s / 64
    cx, cy, r = GHOST_HEAD
    head = [(cx + r * math.cos(a), cy + r * math.sin(a))
            for a in (math.pi + math.pi * i / 96 for i in range(97))]
    pts = [(x * k, y * k) for x, y in head + GHOST_HEM]
    m = Image.new("L", (s, s), 0)
    ImageDraw.Draw(m).polygon(pts, fill=255)
    face = rounded_triangle_mask((s, s), triangle_points(s, PLAY_K, PLAY_CY), s * PLAY_R)
    return ImageChops.subtract(m, face)


def shape_layer(s, mask, shadow=True):
    """A light shape in the play-button style: pale lilac-white fill and a soft drop shadow."""
    out = Image.new("RGBA", (s, s), SHADOW + (0,))
    if shadow:
        sh = mask.filter(ImageFilter.GaussianBlur(s * 0.022))
        out.putalpha(ImageChops.offset(sh, 0, round(s * 0.016)).point(lambda v: int(v * 0.5)))
    fill = vertical((s, s), [(0, PLAY_TOP), (1, PLAY_BOTTOM)])
    fill.putalpha(mask)
    return Image.alpha_composite(out, fill)


def mark(size, ghost=True, radius_k=TILE_RADIUS):
    s = size * SS
    body, _ = plate_layer(s, radius_k)
    if ghost:
        body = Image.alpha_composite(body, shape_layer(s, ghost_mask(s)))
    return down(body, (size, size))


def font(weight, px):
    return ImageFont.truetype(str(APP / "assets" / f"Inter-{weight}.ttf"), px)


def wordmark(draw, cx, top, px, text, fill=INK):
    f = font("Bold", px)
    draw.text((cx - draw.textlength(text, font=f) / 2, top), text, font=f, fill=fill)


def glow(size, center, radius, rgb, alpha):
    g = Image.new("L", size, 0)
    cx, cy = center
    ImageDraw.Draw(g).ellipse((cx - radius, cy - radius, cx + radius, cy + radius), fill=round(255 * alpha))
    g = g.filter(ImageFilter.GaussianBlur(radius * 0.45))
    layer = Image.new("RGBA", size, rgb + (255,))
    layer.putalpha(g)
    return layer


# ---------------------------------------------------------------------------------------------
# Icons. Each is drawn white on a 24-unit grid with a 2-unit round stroke (the common icon grid),
# so the set reads as one family; the app tints them (tint-soft, tint-snow, tint-ink, …).

class Pen:
    def __init__(self, s):
        self.s = s
        self.u = s / 24
        self.w = 2 * self.u
        self.m = Image.new("L", (s, s), 0)
        self.d = ImageDraw.Draw(self.m)

    def p(self, x, y):
        return (x * self.u, y * self.u)

    def dot(self, x, y, r=None):
        r = (r if r is not None else 1) * self.u
        cx, cy = self.p(x, y)
        self.d.ellipse((cx - r, cy - r, cx + r, cy + r), fill=255)

    def line(self, *pts, closed=False, width=None):
        w = (width or 2) * self.u
        q = [self.p(x, y) for x, y in pts]
        if closed:
            q = q + [q[0]]
        self.d.line(q, fill=255, width=round(w), joint="curve")
        for x, y in q:  # round caps and joins
            self.d.ellipse((x - w / 2, y - w / 2, x + w / 2, y + w / 2), fill=255)

    def arc(self, cx, cy, r, a0, a1, width=None):
        """Stroke an arc, angles in degrees clockwise from 3 o'clock, with round caps."""
        w = (width or 2) * self.u
        x, y = self.p(cx, cy)
        R = r * self.u
        self.d.arc((x - R - w / 2, y - R - w / 2, x + R + w / 2, y + R + w / 2), a0, a1, fill=255, width=round(w))
        for a in (a0, a1):
            ex, ey = x + R * math.cos(math.radians(a)), y + R * math.sin(math.radians(a))
            self.d.ellipse((ex - w / 2, ey - w / 2, ex + w / 2, ey + w / 2), fill=255)

    def circle(self, cx, cy, r, fill=False, width=None):
        x, y = self.p(cx, cy)
        R = r * self.u
        if fill:
            self.d.ellipse((x - R, y - R, x + R, y + R), fill=255)
        else:
            w = (width or 2) * self.u
            self.d.ellipse((x - R - w / 2, y - R - w / 2, x + R + w / 2, y + R + w / 2), outline=255, width=round(w))

    def rect(self, x0, y0, x1, y1, r, fill=False, width=None):
        w = (width or 2) * self.u
        a, b = self.p(x0, y0)
        c, d = self.p(x1, y1)
        if fill:
            self.d.rounded_rectangle((a, b, c, d), radius=r * self.u, fill=255)
        else:
            self.d.rounded_rectangle((a - w / 2, b - w / 2, c + w / 2, d + w / 2), radius=r * self.u + w / 2,
                                     outline=255, width=round(w))

    def poly(self, *pts):
        self.d.polygon([self.p(x, y) for x, y in pts], fill=255)

    def cut(self, other):
        self.m = ImageChops.subtract(self.m, other)
        self.d = ImageDraw.Draw(self.m)

    def text(self, cx, cy, size, text):
        f = font("Bold", round(size * self.u))
        x, y = self.p(cx, cy)
        l, t, r, b = self.d.textbbox((0, 0), text, font=f)
        self.d.text((x - (l + r) / 2, y - (t + b) / 2), text, font=f, fill=255)


def outline_of(fill_fn, s, inset):
    """Outline a union shape: draw it filled, then cut the same shape drawn `inset` units smaller."""
    outer = Pen(s)
    fill_fn(outer, 0)
    inner = Pen(s)
    fill_fn(inner, inset)
    outer.cut(inner.m)
    return outer


def tri(pen, cx, cy, h, r=1.2):
    """A filled, rounded, right-pointing play triangle of height h, optically centred on (cx, cy)."""
    s = pen.s
    k = h * pen.u / s
    pts = triangle_points(s, k, cy * pen.u / s)
    dx = cx * pen.u - s / 2
    pts = [(x + dx, y) for x, y in pts]
    pen.m = ImageChops.lighter(pen.m, rounded_triangle_mask((s, s), pts, r * pen.u))
    pen.d = ImageDraw.Draw(pen.m)


def icon_play(p):
    tri(p, 12.5, 12, 16)


def icon_pause(p):
    p.rect(6, 4.5, 10, 19.5, 1.5, fill=True)
    p.rect(14, 4.5, 18, 19.5, 1.5, fill=True)


def icon_stop(p):
    p.rect(5.5, 5.5, 18.5, 18.5, 2.5, fill=True)


def icon_prev(p):
    p.rect(4.5, 5, 7.5, 19, 1.2, fill=True)
    tri(p, 13, 12, 13, 1)
    p.m = p.m.transpose(Image.Transpose.FLIP_LEFT_RIGHT)
    p.d = ImageDraw.Draw(p.m)


def icon_next(p):
    p.rect(16.5, 5, 19.5, 19, 1.2, fill=True)
    tri(p, 10.5, 12, 13, 1)


def icon_back10(p):
    p.arc(12, 13, 8, 200, 470)  # open at the top left
    p.line((4.3, 6.5), (4.6, 10.6), (8.6, 10.2))
    p.text(12.3, 13.6, 7, "10")


def icon_fwd10(p):
    p.arc(12, 13, 8, 70, 340)
    p.line((19.7, 6.5), (19.4, 10.6), (15.4, 10.2))
    p.text(11.7, 13.6, 7, "10")


def icon_audio(p):
    p.poly((3, 9), (7, 9), (12, 4.5), (12, 19.5), (7, 15), (3, 15))
    p.arc(13, 12, 3.6, -50, 50)
    p.arc(13, 12, 7.4, -50, 50)


def icon_subs(p):
    p.rect(3, 5, 21, 19, 2.5)
    p.line((7, 12), (11, 12))
    p.line((14, 12), (17, 12))
    p.line((7, 15.5), (17, 15.5))


def icon_speed(p):
    p.arc(12, 14, 8.5, 180, 360)
    p.line((12, 14), (16.2, 9.4))
    p.dot(12, 14, 1.8)


def icon_chapters(p):
    for y in (6, 12, 18):
        p.dot(4.5, y, 1.4)
        p.line((9, y), (20.5, y))


def icon_picture(p):
    p.rect(2.5, 5, 21.5, 19, 2.5)
    p.line((6.5, 11), (6.5, 8.8), (8.8, 8.8))
    p.line((17.5, 13), (17.5, 15.2), (15.2, 15.2))


def icon_stats(p):
    p.line((6, 19), (6, 13))
    p.line((12, 19), (12, 6))
    p.line((18, 19), (18, 10))


def icon_more(p):
    for x in (5.5, 12, 18.5):
        p.dot(x, 12, 1.9)


def icon_settings(p):
    pts = []
    teeth = 8
    for i in range(teeth * 4):
        a = math.tau * (i / (teeth * 4)) - math.pi / 2
        r = 9.2 if (i % 4) in (1, 2) else 7
        pts.append((12 + r * math.cos(a), 12 + r * math.sin(a)))
    p.line(*pts, closed=True, width=1.9)
    p.circle(12, 12, 2.8, width=1.9)


def icon_folder(p):
    p.line((3, 18), (3, 6.5), (4, 5), (9, 5), (11, 7.5), (20, 7.5), (21, 8.5), (21, 18), (20, 19), (4, 19), closed=True)


def icon_file(p):
    p.line((6, 3), (14, 3), (19, 8), (19, 20), (18, 21), (6, 21), (5, 20), (5, 4), closed=True)
    p.line((14, 3), (14, 8), (19, 8))
    tri(p, 12, 14.8, 6.4, 0.7)


def icon_music(p):
    p.line((9, 17.5), (9, 5.5), (20, 3.5), (20, 15.5))
    p.line((9, 9.5), (20, 7.5))
    p.circle(6.4, 17.6, 2.6)
    p.circle(17.4, 15.6, 2.6)


def icon_usb(p):
    p.rect(7, 9, 17, 21, 2)
    p.line((9, 9), (9, 3.5), (15, 3.5), (15, 9))
    p.rect(10.6, 5.6, 11.4, 6.6, 0.2, fill=True)
    p.rect(12.6, 5.6, 13.4, 6.6, 0.2, fill=True)


def icon_disc(p):
    p.circle(12, 12, 9)
    p.circle(12, 12, 2.2)
    p.arc(12, 12, 5.6, 200, 250, width=1.6)


def icon_drive(p):
    p.rect(3, 6, 21, 18, 2.5)
    p.line((3, 13), (21, 13))
    p.dot(7, 15.6, 1.1)
    p.dot(10.5, 15.6, 1.1)


def icon_share(p):
    p.line((3, 13), (3, 4.5), (4, 3.5), (8, 3.5), (9.6, 5.5), (19, 5.5), (20, 6.5), (20, 13), (19, 14), (4, 14), closed=True)
    p.line((11.5, 14), (11.5, 18))
    p.line((4, 20.5), (9.5, 20.5))
    p.line((13.5, 20.5), (19, 20.5))
    p.circle(11.5, 20.5, 1.8)


def icon_send(p):
    p.line((21, 3), (2.8, 9.6), (10.6, 13.4), (14.4, 21.2), closed=True)
    p.line((21, 3), (10.6, 13.4))


def icon_cast(p):
    p.line((3, 9.5), (3, 6), (4, 5), (20, 5), (21, 6), (21, 18), (20, 19), (14, 19))
    p.arc(3, 19, 4, 270, 360)
    p.arc(3, 19, 8, 270, 360)
    p.dot(3.6, 18.4, 1.4)


def icon_cloud(p):
    def shape(q, inset):
        q.circle(8.3, 14.2, 4.6 - inset, fill=True)
        q.circle(13.2, 10.6, 6.0 - inset, fill=True)
        q.circle(17.4, 14.6, 4.2 - inset, fill=True)
        q.rect(8.3, 13.5 + inset * 0.2, 17.4, 18.8 - inset, 0.1, fill=True)
    o = outline_of(shape, p.s, 2)
    p.m, p.d = o.m, o.d


def icon_magnet(p):
    p.arc(12, 12.5, 6.5, 0, 180, width=4)
    p.line((5.5, 12.5), (5.5, 4.5), width=4)
    p.line((18.5, 12.5), (18.5, 4.5), width=4)
    gap = Pen(p.s)
    gap.line((3, 8.2), (8, 8.2), width=1.2)
    gap.line((16, 8.2), (21, 8.2), width=1.2)
    p.cut(gap.m)


def icon_tv(p):
    p.rect(2.5, 7.5, 21.5, 20, 2.5)
    p.line((8, 2.5), (12, 6.5), (16, 2.5))


def icon_server(p):
    p.rect(3, 3.5, 21, 10.5, 2)
    p.rect(3, 13.5, 21, 20.5, 2)
    p.dot(7, 7, 1.1)
    p.dot(7, 17, 1.1)
    p.line((12, 7), (17, 7))
    p.line((12, 17), (17, 17))


def icon_addon(p):
    p.rect(3.5, 3.5, 10.5, 10.5, 1.8)
    p.rect(13.5, 13.5, 20.5, 20.5, 1.8)
    p.rect(3.5, 13.5, 10.5, 20.5, 1.8)
    p.line((17, 3.5), (17, 10.5))
    p.line((13.5, 7), (20.5, 7))


def icon_globe(p):
    p.circle(12, 12, 9)
    p.line((3.5, 12), (20.5, 12))
    x, y = p.p(12, 12)
    rx, ry, w = 4.2 * p.u, 9 * p.u, 2 * p.u
    p.d.ellipse((x - rx - w / 2, y - ry - w / 2, x + rx + w / 2, y + ry + w / 2), outline=255, width=round(w))


def icon_rss(p):
    p.dot(5.5, 18.5, 2)
    p.arc(4, 20, 7.5, 270, 360)
    p.arc(4, 20, 13.5, 270, 360)


def icon_plus(p):
    p.line((12, 5), (12, 19))
    p.line((5, 12), (19, 12))


def icon_search(p):
    p.circle(10.5, 10.5, 6.5)
    p.line((15.5, 15.5), (20.5, 20.5))


def icon_check(p):
    p.line((5, 12.5), (10, 17.5), (19.5, 7))


def icon_lock(p):
    p.rect(5, 11, 19, 21, 2.5, fill=True)
    p.arc(12, 9.5, 4.2, 180, 360)
    p.line((7.8, 9.5), (7.8, 11))
    p.line((16.2, 9.5), (16.2, 11))


def icon_star(p):
    pts = []
    for i in range(10):
        a = -math.pi / 2 + i * math.pi / 5
        r = 9 if i % 2 == 0 else 4
        pts.append((12 + r * math.cos(a), 12.6 + r * math.sin(a)))
    p.line(*pts, closed=True)


def icon_clock(p):
    p.circle(12, 12, 9)
    p.line((12, 7), (12, 12), (15.5, 14))


def icon_phone(p):
    p.rect(6.5, 2.5, 17.5, 21.5, 2.5)
    p.line((10.5, 18.2), (13.5, 18.2))


def icon_moon(p):
    q = Pen(p.s)
    q.circle(11.5, 12.5, 8.5, fill=True)
    c = Pen(p.s)
    c.circle(16.5, 8.2, 7, fill=True)
    q.cut(c.m)
    p.m, p.d = q.m, q.d


def icon_sliders(p):
    for x, y in ((6, 15), (12, 8), (18, 13)):
        p.line((x, 4), (x, 20))
        p.circle(x, y, 2.1, fill=True)


def icon_download(p):
    p.line((12, 3.5), (12, 14.5))
    p.line((7.5, 10.5), (12, 15), (16.5, 10.5))
    p.line((4, 16.5), (4, 19.5), (20, 19.5), (20, 16.5))


def icon_repeat(p):
    p.line((4, 11), (4, 8), (5, 7), (19, 7))
    p.line((16, 4), (19, 7), (16, 10))
    p.line((20, 13), (20, 16), (19, 17), (5, 17))
    p.line((8, 14), (5, 17), (8, 20))


def icon_shuffle(p):
    p.line((3, 7), (7, 7), (17, 17), (20, 17))
    p.line((3, 17), (7, 17), (10.5, 13.5))
    p.line((13.5, 10.5), (17, 7), (20, 7))
    p.line((17.5, 4.5), (20, 7), (17.5, 9.5))
    p.line((17.5, 14.5), (20, 17), (17.5, 19.5))


def icon_image(p):
    p.rect(3, 4, 21, 20, 2.5)
    p.circle(8.5, 9.5, 1.8)
    p.line((3.5, 18), (10, 12), (14, 15.5), (16.5, 13.5), (20.5, 17))


def icon_trash(p):
    p.line((4, 6.5), (20, 6.5))
    p.line((9, 6.5), (9, 4), (15, 4), (15, 6.5))
    p.line((6.2, 6.5), (7, 20), (8, 21), (16, 21), (17, 20), (17.8, 6.5))


def icon_info(p):
    p.circle(12, 12, 9)
    p.line((12, 11), (12, 16.5))
    p.dot(12, 7.6, 1.3)


def icon_home(p):
    p.line((3.5, 11), (12, 3.8), (20.5, 11))
    p.line((6, 9.5), (6, 19.5), (10, 19.5), (10, 14), (14, 14), (14, 19.5), (18, 19.5), (18, 9.5))


def icon_library(p):
    p.rect(3, 6.5, 17.5, 21, 2.2)
    p.line((7, 3), (19.5, 3), (21, 4.5), (21, 17))
    tri(p, 10.3, 13.75, 6.4, 0.8)


def icon_layers(p):
    p.line((12, 3), (21, 7.8), (12, 12.6), (3, 7.8), closed=True)
    p.line((3, 12.2), (12, 17), (21, 12.2))
    p.line((3, 16.4), (12, 21.2), (21, 16.4))


def icon_close(p):
    p.line((6, 6), (18, 18))
    p.line((18, 6), (6, 18))


def icon_eye(p):
    p.arc(12, 19, 11, 220, 320)
    p.arc(12, 5, 11, 40, 140)
    p.circle(12, 12, 3)


def icon_eyeoff(p):
    icon_eye(p)
    gap = Pen(p.s)
    gap.line((3.4, 2.6), (21.4, 20.6), width=5)
    p.cut(gap.m)
    p.line((4, 3.2), (20.8, 20))


def icon_refresh(p):
    p.arc(12, 12, 8, 300, 590)
    p.line((20.2, 3.6), (20, 8.3), (15.4, 8))


def icon_replay(p):
    p.arc(12, 13, 8, 200, 470)
    p.line((4.3, 6.5), (4.6, 10.6), (8.6, 10.2))
    tri(p, 12.4, 13, 6.4, 0.7)


def icon_person(p):
    p.circle(12, 8, 4)
    p.arc(12, 21, 8, 200, 340)


def icon_chevron(p):
    p.line((9, 5.5), (15.5, 12), (9, 18.5))


def icon_back(p):
    p.line((20, 12), (4.5, 12))
    p.line((10.5, 6), (4.5, 12), (10.5, 18))


def icon_warning(p):
    p.line((12, 3.5), (21.5, 20), (2.5, 20), closed=True)
    p.line((12, 9.5), (12, 14))
    p.dot(12, 17, 1.2)


def icon_space(p):
    p.line((4, 10), (4, 15), (20, 15), (20, 10))


def icon_backspace(p):
    p.line((8, 5), (21, 5), (21, 19), (8, 19), (2.5, 12), closed=True)
    p.line((11.5, 9), (17, 15))
    p.line((17, 9), (11.5, 15))


ICONS = {name[5:]: fn for name, fn in globals().items() if name.startswith("icon_") and callable(fn)}


def icons(assets):
    """White masks at two sizes, i/<name>.png (ICON) and ib/<name>.png (BIG), and icons.js importing them."""
    for sub, size in (("i", ICON), ("ib", BIG)):
        out = assets / sub
        out.mkdir(exist_ok=True)
        for name, fn in ICONS.items():
            pen = Pen(size * SS)
            fn(pen)
            img = Image.new("RGBA", (size, size), (255, 255, 255, 0))
            img.putalpha(down(pen.m, (size, size)))
            img.save(out / f"{name}.png")
    names = sorted(ICONS)
    ident = {n: n.replace("10", "Ten") for n in names}
    lines = ["// Generated by app/tools/gen_art.py - do not edit. White masks; tint them with tint-* classes."]
    lines += [f"import {ident[n]} from './assets/i/{n}.png';" for n in names]
    lines += [f"import {ident[n]}Big from './assets/ib/{n}.png';" for n in names]
    lines.append("export const ICONS = {")
    lines += [f"  {n}: [{ident[n]}, {ident[n]}Big]," for n in names]
    lines.append("};")
    (APP / "icons.js").write_text("\n".join(lines) + "\n")
    # Contact sheet for review (not shipped).
    cols = 10
    rows = math.ceil(len(ICONS) / cols)
    sheet = Image.new("RGBA", (cols * 120, rows * 120), BG + (255,))
    d = ImageDraw.Draw(sheet)
    f = font("SemiBold", 13)
    for i, name in enumerate(ICONS):
        x, y = (i % cols) * 120, (i // cols) * 120
        big = Image.open(assets / "ib" / f"{name}.png")
        tint = Image.new("RGBA", big.size, SOFT + (255,))
        tint.putalpha(big.getchannel("A"))
        sheet.alpha_composite(tint, (x + 30, y + 14))
        small = Image.open(assets / "i" / f"{name}.png")
        tint = Image.new("RGBA", small.size, INK + (255,))
        tint.putalpha(small.getchannel("A"))
        sheet.alpha_composite(tint, (x + 96, y + 8))
        d.text((x + 60 - d.textlength(name, font=f) / 2, y + 92), name, font=f, fill=SOFT)
    sheet.convert("RGB").save(DOCS / "icon_sheet.png")


def buttons(assets):
    """Face-button glyphs for the hint bar. Drawn, not set in a font, so each mark sits dead centre."""
    s = BUTTON * SS
    ring = s * 3 / BUTTON  # 3 render px, the same as border-2
    c = s / 2
    for name in ("cross", "circle", "triangle", "square"):
        btn = Image.new("RGBA", (s, s), (0, 0, 0, 0))
        d = ImageDraw.Draw(btn)
        d.ellipse((ring / 2, ring / 2, s - ring / 2, s - ring / 2), outline=SOFT, width=round(ring))
        if name == "cross":
            arm, half = s * 0.17, s * 0.045
            for sx in (1, -1):
                d.line([(c - arm, c - sx * arm), (c + arm, c + sx * arm)], fill=SOFT, width=round(2 * half))
                for x, y in ((c - arm, c - sx * arm), (c + arm, c + sx * arm)):
                    d.ellipse((x - half, y - half, x + half, y + half), fill=SOFT)
        elif name == "circle":
            r = s * 0.17
            d.ellipse((c - r, c - r, c + r, c + r), outline=SOFT, width=round(s * 0.085))
        elif name == "triangle":
            r = s * 0.2
            pts = [(c + r * math.cos(math.radians(a)), c + 0.02 * s + r * math.sin(math.radians(a)))
                   for a in (-90, 30, 150)]
            d.line(pts + [pts[0]], fill=SOFT, width=round(s * 0.075), joint="curve")
        else:
            h = s * 0.15
            d.rounded_rectangle((c - h, c - h, c + h, c + h), radius=s * 0.02, outline=SOFT, width=round(s * 0.075))
        down(btn, (BUTTON, BUTTON)).save(assets / f"btn-{name}.png")


def snap_box(alpha):
    """Bounding box of the visible pixels."""
    return alpha.getbbox()


def main():
    assets = APP / "assets"
    sce = APP / "sce_sys"
    sce.mkdir(exist_ok=True)
    DOCS.mkdir(exist_ok=True)

    # Splash: the plate alone (the ghost materialises over it), the ghost cropped to its box,
    # and a mask that repaints the plate's rounded corners in the background colour so the light
    # sweep, clipped only to the plate's rectangle, never shows outside the rounded shape.
    s = SPLASH_PLATE * SS
    body, cover = plate_layer(s)
    down(body, (SPLASH_PLATE,) * 2).save(assets / "splash-plate.png")
    ghost = down(shape_layer(s, ghost_mask(s)), (SPLASH_PLATE,) * 2)
    box = snap_box(ghost.getchannel("A"))
    ghost.crop(box).save(assets / "splash-ghost.png")
    corners = Image.new("RGBA", (SPLASH_PLATE,) * 2, BG + (255,))
    corners.putalpha(ImageChops.invert(down(cover, (SPLASH_PLATE,) * 2)))
    corners.save(assets / "splash-corners.png")

    mark(SMALL_MARK).save(assets / "mark-small.png")

    # Play badge: an ink disc with a light play triangle (the Play buttons' icon, not the mark).
    b = BADGE * SS
    disc = Image.new("RGBA", (b, b), (0, 0, 0, 0))
    ImageDraw.Draw(disc).ellipse((0, 0, b - 1, b - 1), fill=BG + (230,))
    tri_mask = rounded_triangle_mask((b, b), triangle_points(b, 0.42), b * 0.045)
    disc = Image.alpha_composite(disc, shape_layer(b, tri_mask, shadow=False))
    down(disc, (BADGE, BADGE)).save(assets / "play-badge.png")

    buttons(assets)
    icons(assets)

    (APP / "art.js").write_text(
        "// Generated by app/tools/gen_art.py - do not edit. Render px at the "
        f"{RENDER['width']}x{RENDER['height']} render.\n"
        f"export const SPLASH = {{plate: {{left: {SPLASH_LEFT}, top: {SPLASH_TOP}, size: {SPLASH_PLATE}}}, "
        f"ghost: {{left: {box[0]}, top: {box[1]}, width: {box[2] - box[0]}, height: {box[3] - box[1]}}}}};\n"
        f"export const SMALL_MARK = {SMALL_MARK};\n"
        f"export const BADGE = {BADGE};\n"
        f"export const BUTTON = {BUTTON};\n"
        f"export const ICON = {ICON};\n"
        f"export const BIG = {BIG};\n")

    # Console artwork. icon0 is full-bleed: the home screen rounds tiles itself.
    icon0 = mark(512, radius_k=0)
    icon0.save(sce / "icon0.png")

    W, H = 1920, 1080
    pic0 = Image.new("RGBA", (W, H), BG + (255,))
    for (x, y), rgb, a in (((1220, 380), ROSE, 0.20), ((1560, 700), VIOLET, 0.22), ((900, 900), (64, 38, 178), 0.18)):
        pic0 = Image.alpha_composite(pic0, glow((W, H), (x, y), 520, rgb, a))
    pic0.alpha_composite(mark(420), (1380 - 210, 470 - 210))
    pic0.convert("RGB").save(sce / "pic0.png")

    # pic1 is shown until the first frame, so it is the splash's first frame: the plate alone.
    pic1 = Image.new("RGBA", (W, H), BG + (255,))
    pic1.alpha_composite(Image.open(assets / "splash-plate.png"), (SPLASH_LEFT, SPLASH_TOP))
    pic1.convert("RGB").save(sce / "pic1.png")

    # Repo/site tile concept for the docs.
    tile = Image.new("RGBA", (600, 340), BG + (255,))
    tile = Image.alpha_composite(tile, glow((600, 340), (300, 140), 150, ROSE, 0.16))
    tile.alpha_composite(mark(200), (200, 40))
    wordmark(ImageDraw.Draw(tile), 300, 262, 40, "Ghost Play")
    tile.convert("RGB").save(DOCS / "ghostplay_tile_concept.png")

    # The pair as the home screen shows them, at three tile sizes.
    pair = Image.new("RGBA", (1180, 560), (24, 24, 30, 255))
    d = ImageDraw.Draw(pair)
    stream = Image.open(STREAM_ICON).convert("RGBA") if STREAM_ICON.exists() else None
    x = 40
    for size in (256, 128, 64):
        for i, img in enumerate((stream, icon0)):
            if img is None:
                continue
            t = img.resize((size, size), Image.Resampling.LANCZOS)
            t.putalpha(ImageChops.multiply(t.getchannel("A"), rounded_mask((size, size), round(size * 0.12))))
            pair.alpha_composite(t, (x + i * (size + 24), 120 + (256 - size)))
            if size == 256:
                wordmark(d, x + i * (size + 24) + size / 2, 400, 26, ("Ghost Stream", "Ghost Play")[i], SOFT)
        x += 2 * size + 24 + 56
    pair.convert("RGB").save(DOCS / "ghost_pair.png")

    print("splash ghost box", box, "icons", len(ICONS))


if __name__ == "__main__":
    main()
