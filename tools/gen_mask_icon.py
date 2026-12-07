#!/usr/bin/env python3
"""Compose the ProjectCane app icon: "Project" over the fan-logo mask over "Cane".

The mask is cut from a fan-logo image you supply (--logo); this script does not
draw it. Needs Pillow and a heavy italic font (Montserrat ExtraBold Italic, OFL).

  tools/gen_mask_icon.py --logo fan_logo.png --png ios/Assets.xcassets/AppIcon.appiconset/icon-1024.png

--mask-box is the mask's pixel box in the logo (left,top,right,bottom).
"""
import argparse
from pathlib import Path
from PIL import Image, ImageChops, ImageDraw, ImageFilter, ImageFont

FONT = "/usr/share/fonts/truetype/google-fonts/ofl/montserrat/Montserrat-Italic[wght].ttf"
S = 1024


def font_at(path, size):
    f = ImageFont.truetype(path, size)
    try:
        f.set_variation_by_axes([800])
    except Exception:
        pass
    return f


def fit_text(d, text, path, width):
    size = 300
    while size > 40:
        f = font_at(path, size)
        b = d.textbbox((0, 0), text, font=f, stroke_width=int(size * 0.045))
        if b[2] - b[0] <= width:
            return f, b
        size -= 4
    return f, b


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--logo", type=Path, required=True)
    ap.add_argument("--png", type=Path, required=True)
    ap.add_argument("--font", default=FONT)
    ap.add_argument("--mask-box", default="1530,200,2110,530")
    a = ap.parse_args()

    src = Image.open(a.logo).convert("RGBA")
    white = Image.new("RGBA", src.size, (255, 255, 255, 255))
    flat = Image.alpha_composite(white, src).convert("RGB")
    crop = flat.crop(tuple(int(v) for v in a.mask_box.split(",")))
    r, g, b = crop.split()
    mn = ImageChops.darker(ImageChops.darker(r, g), b)
    alpha = mn.point(lambda v: max(0, min(255, int((255 - v) * 1.6))))
    mask = crop.convert("RGBA")
    mask.putalpha(alpha)
    mask = mask.crop(alpha.point(lambda v: 255 if v > 40 else 0).getbbox())

    bg = Image.new("RGB", (S, S))
    px = bg.load()
    for y in range(S):
        t = y / (S - 1)
        for x in range(S):
            px[x, y] = (int(10 + 10 * t), int(40 + 70 * t), int(110 + 90 * t))
    bloom = Image.new("RGB", (S, S), (0, 0, 0))
    ImageDraw.Draw(bloom).ellipse((180, 300, 844, 724), fill=(40, 150, 255))
    bloom = bloom.filter(ImageFilter.GaussianBlur(120))
    bg = ImageChops.add(bg, bloom.point(lambda v: v // 2))

    # Mask in the middle band.
    mw = 640
    mh = int(mask.height * mw / mask.width)
    m = mask.resize((mw, mh), Image.LANCZOS)
    my = (S - mh) // 2
    bg.paste(m, ((S - mw) // 2, my), m)

    d = ImageDraw.Draw(bg)
    for text, colour, cy in (("Project", (250, 250, 250), (my) // 2 + 6),
                             ("Cane", (24, 144, 255), my + mh + (S - my - mh) // 2 - 6)):
        f, bb = fit_text(d, text, a.font, 760)
        sw = int(f.size * 0.045)
        x = (S - (bb[2] - bb[0])) // 2 - bb[0]
        y = cy - (bb[3] - bb[1]) // 2 - bb[1]
        if text == "Cane":
            glow = Image.new("RGB", (S, S), (0, 0, 0))
            ImageDraw.Draw(glow).text((x, y), text, font=f, fill=(20, 140, 255),
                                      stroke_width=sw + 8, stroke_fill=(20, 140, 255))
            bg = ImageChops.add(bg, glow.filter(ImageFilter.GaussianBlur(26)))
            d = ImageDraw.Draw(bg)
        d.text((x, y), text, font=f, fill=colour, stroke_width=sw, stroke_fill=(0, 0, 0))
    bg.save(a.png)


if __name__ == "__main__":
    main()
