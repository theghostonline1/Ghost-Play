#!/usr/bin/env python3
"""Turn the harness's canvas dumps (premultiplied RGBA, 1920x1080) into PNGs: <name>.png is the
interface alone over a checkerboard, <name>-video.png is it over a stand-in picture, as the player
composites it. Prints how much of the canvas is fully transparent (where the video shows)."""
import sys
from pathlib import Path
from PIL import Image, ImageDraw

for path in map(Path, sys.argv[1:]):
    raw = path.read_bytes()
    ui = Image.frombytes("RGBa", (1920, 1080), raw).convert("RGBA")
    alpha = ui.getchannel("A")
    hist = alpha.histogram()
    total = 1920 * 1080
    print(f"{path.stem}: transparent {hist[0] / total:.1%}, opaque {hist[255] / total:.1%}, partial {1 - (hist[0] + hist[255]) / total:.1%}")
    checker = Image.new("RGBA", (1920, 1080), (90, 90, 90, 255))
    d = ImageDraw.Draw(checker)
    for y in range(0, 1080, 60):
        for x in range(0, 1920, 60):
            if (x // 60 + y // 60) % 2:
                d.rectangle((x, y, x + 59, y + 59), fill=(140, 140, 140, 255))
    Image.alpha_composite(checker, ui).convert("RGB").resize((960, 540)).save(path.with_suffix(".png"))
    video = Image.new("RGBA", (1920, 1080))
    vd = ImageDraw.Draw(video)
    for y in range(1080):
        vd.line([(0, y), (1920, y)], fill=(40 + y // 8, 120, 200 - y // 10, 255))
    vd.ellipse((700, 300, 1220, 820), fill=(250, 200, 60, 255))
    Image.alpha_composite(video, ui).convert("RGB").resize((960, 540)).save(path.with_name(path.stem + "-video.png"))
