"""
Applies a clean photographic studio exposure/tone curve to the Blender Cycles renders
so the brushed silver Yamaha SU200 chassis matches the bright studio silver of the
reference hardware photo while keeping deep blacks (LCD bezel, knobs, text) crisp.
"""

import os
from PIL import Image

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def build_lut(gamma=0.66, black_clip=6, white_clip=220):
    lut = []
    span = max(1, white_clip - black_clip)
    for i in range(256):
        t = (i - black_clip) / float(span)
        t = max(0.0, min(1.0, t))
        # Smooth studio highlight lift preserving deep blacks
        v = pow(t, gamma)
        lut.append(int(round(max(0.0, min(255.0, v * 255.0)))))
    return lut


def grade_image(path, gamma=0.66, black_clip=6, white_clip=218):
    if not os.path.exists(path):
        return
    im = Image.open(path)
    lut = build_lut(gamma=gamma, black_clip=black_clip, white_clip=white_clip)
    if im.mode == "RGBA":
        r, g, b, a = im.split()
        r = r.point(lut)
        g = g.point(lut)
        b = b.point(lut)
        out = Image.merge("RGBA", (r, g, b, a))
    else:
        im = im.convert("RGB")
        out = im.point(lut * 3)
    out.save(path)
    print(f"Studio-graded {path}")


def main():
    assets = os.path.join(ROOT, "assets")
    renders = os.path.join(ROOT, "renders")
    grade_image(os.path.join(assets, "ui_base.png"),    gamma=0.68, black_clip=5, white_clip=214)
    grade_image(os.path.join(assets, "ui_lit.png"),     gamma=0.68, black_clip=5, white_clip=214)
    grade_image(os.path.join(assets, "ui_pressed.png"), gamma=0.68, black_clip=5, white_clip=214)
    if not os.environ.get("SKIP_KNOBS"):
        grade_image(os.path.join(assets, "knob_strip.png"), gamma=0.76, black_clip=4, white_clip=230)
    grade_image(os.path.join(renders, "su200_3d_beauty.png"), gamma=0.72, black_clip=6, white_clip=224)

    # Refresh Windows 11 .ico from graded beauty shot
    beauty = os.path.join(renders, "su200_3d_beauty.png")
    if os.path.exists(beauty):
        im = Image.open(beauty).convert("RGBA")
        w, h = im.size
        side = min(w, h)
        sq = im.crop(((w - side) // 2, (h - side) // 2, (w + side) // 2, (h + side) // 2))
        sq.save(os.path.join(assets, "su200.ico"), format="ICO",
                sizes=[(256, 256), (128, 128), (64, 64), (48, 48), (32, 32), (16, 16)])
        print("Updated assets/su200.ico from graded beauty render")


if __name__ == "__main__":
    main()
