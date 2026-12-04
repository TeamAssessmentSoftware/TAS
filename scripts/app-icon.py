# Builds the application icons from a logo.

import sys
from pathlib import Path

from PIL import Image, ImageChops, ImageDraw, ImageFilter

ROOT = Path(__file__).resolve().parent.parent
BRIGHT = 60
SEAL = 7
FADE_FROM = 8
FADE_SPAN = 52
ICO_SIZES = [16, 20, 24, 32, 40, 48, 64, 96, 128, 256]


def frame_hull(lum: Image.Image) -> Image.Image:
    w, h = lum.size
    rows = {}
    for y in range(h):
        xs = [x for x in range(0, w, 2) if lum.getpixel((x, y)) > BRIGHT]
        if xs:
            rows[y] = (xs[0], xs[-1])
    hull = Image.new("L", (w, h), 0)
    draw = ImageDraw.Draw(hull)
    top = min(rows)
    bottom = max(rows)
    cols = {}
    for x in range(0, w, 2):
        ys = [y for y in range(top, bottom + 1, 2) if lum.getpixel((x, y)) > BRIGHT]
        if ys:
            cols[x] = (ys[0], ys[-1])
    for y, (left, right) in rows.items():
        inner = [x for x, (t, b) in cols.items() if t <= y <= b]
        if inner:
            draw.line([(max(left, min(inner)), y), (min(right, max(inner)), y)], fill=255)
    return hull.filter(ImageFilter.MinFilter(SEAL + 6)).filter(ImageFilter.GaussianBlur(2))


def cut_out(source: Image.Image) -> Image.Image:
    rgb = source.convert("RGB")
    lum = rgb.convert("L")
    hull = frame_hull(lum)
    fade = lum.point(lambda v: max(0, min(255, (v - FADE_FROM) * 255 // FADE_SPAN)))
    alpha = ImageChops.lighter(hull, fade)
    out = rgb.copy()
    out.putalpha(alpha)
    return out


def squared(image: Image.Image, margin: float = 0.02) -> Image.Image:
    box = image.getchannel("A").point(lambda v: 255 if v > 16 else 0).getbbox()
    cropped = image.crop(box)
    side = int(max(cropped.size) * (1.0 + 2.0 * margin))
    canvas = Image.new("RGBA", (side, side), (0, 0, 0, 0))
    canvas.paste(cropped, ((side - cropped.width) // 2, (side - cropped.height) // 2))
    return canvas


def main() -> int:
    if len(sys.argv) != 2:
        print("usage: python scripts/app-icon.py LOGO")
        return 2
    master = squared(cut_out(Image.open(sys.argv[1])))
    big = master.resize((1024, 1024), Image.LANCZOS)
    (ROOT / "assets" / "logo").mkdir(parents=True, exist_ok=True)
    big.save(ROOT / "assets" / "logo" / "logo-1024.png", optimize=True)
    big.resize((256, 256), Image.LANCZOS).save(ROOT / "src" / "app" / "ui" / "app-icon.png", optimize=True)
    big.save(ROOT / "src" / "app" / "app.ico", sizes=[(s, s) for s in ICO_SIZES])
    alpha = ImageChops.invert(big.getchannel("A"))
    print(f"icons written; transparent share {sum(alpha.histogram()[200:]) / (1024 * 1024):.0%}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
