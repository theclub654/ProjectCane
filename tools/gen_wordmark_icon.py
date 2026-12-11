#!/usr/bin/env python3
"""Generate an original ProjectCane app icon from the project name: a heavy
italic "PC" (white P, blue C, black outline, soft blue glow) on a dark tile.
Lettering only; no game or character artwork. Needs Pillow and a heavy italic
font (defaults to Montserrat ExtraBold Italic, OFL licensed).

  tools/gen_wordmark_icon.py --png ios/Assets.xcassets/AppIcon.appiconset/icon-1024.png
"""
import argparse
from pathlib import Path
from PIL import Image, ImageDraw, ImageFilter, ImageFont

FONT = "/usr/share/fonts/truetype/google-fonts/ofl/montserrat/Montserrat-Italic[wght].ttf"
SIZE = 1024


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--png", type=Path, required=True)
    ap.add_argument("--font", default=FONT)
    a = ap.parse_args()

    font = ImageFont.truetype(a.font, 520)
    try:
        font.set_variation_by_axes([800])  # ExtraBold
    except Exception:
        pass

    # Opaque background: dark vertical gradient with a faint blue bloom.
    bg = Image.new("RGB", (SIZE, SIZE))
    px = bg.load()
    for y in range(SIZE):
        t = y / (SIZE - 1)
        for x in range(SIZE):
            px[x, y] = (int(8 + 6 * t), int(12 + 14 * t), int(30 + 30 * t))
    bloom = Image.new("RGB", (SIZE, SIZE), (0, 0, 0))
    ImageDraw.Draw(bloom).ellipse((180, 260, 860, 900), fill=(10, 70, 150))
    bloom = bloom.filter(ImageFilter.GaussianBlur(160))
    bg = Image.composite(Image.blend(bg, bloom, 0.0), bg, Image.new("L", (SIZE, SIZE), 0))
    from PIL import ImageChops
    bg = ImageChops.add(bg, bloom)

    # Letter placement: measure each so the pair is centred.
    d = ImageDraw.Draw(bg)
    pb = d.textbbox((0, 0), "P", font=font)
    cb = d.textbbox((0, 0), "C", font=font)
    gap = 14
    total = (pb[2] - pb[0]) + gap + (cb[2] - cb[0])
    x0 = (SIZE - total) // 2 - pb[0]
    y0 = (SIZE - (pb[3] - pb[1])) // 2 - pb[1]
    xc = x0 + (pb[2] - pb[0]) + gap + pb[0] - cb[0] + (0)

    glow = Image.new("RGB", (SIZE, SIZE), (0, 0, 0))
    gd = ImageDraw.Draw(glow)
    gd.text((xc, y0), "C", font=font, fill=(20, 140, 255), stroke_width=26, stroke_fill=(20, 140, 255))
    glow = glow.filter(ImageFilter.GaussianBlur(36))
    bg = ImageChops.add(bg, glow)

    d = ImageDraw.Draw(bg)
    d.text((x0, y0), "P", font=font, fill=(250, 250, 250), stroke_width=22, stroke_fill=(0, 0, 0))
    d.text((xc, y0), "C", font=font, fill=(24, 144, 255), stroke_width=22, stroke_fill=(0, 0, 0))
    bg.save(a.png)


if __name__ == "__main__":
    main()
