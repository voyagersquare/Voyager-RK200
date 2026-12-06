"""
Applies a subtle commercial studio S-curve and crispness pass to the Blender Cycles renders,
preserving DEEP 3D shadows while enhancing bright metallic highlights and glowing orange LEDs.
"""

import math
import os
from PIL import Image, ImageFilter

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def build_scurve_lut(contrast=0.14, lift=0.0, gain=1.06):
    """Smooth S-curve that deepens shadows slightly and boosts specular metallic highlights."""
    lut = []
    for i in range(256):
        x = i / 255.0
        # Gentle S-curve around 0.45 pivot: deep shadows stay deep, highlights pop!
        s = x + contrast * math.sin(2.0 * math.pi * x) * (-0.5)
        v = (s * gain) + lift
        lut.append(int(round(max(0.0, min(255.0, v * 255.0)))))
    return lut


def grade_image(path, contrast=0.14, gain=1.06, sharpen=True):
    if not os.path.exists(path):
        return
    im = Image.open(path)
    lut = build_scurve_lut(contrast=contrast, gain=gain)
    if im.mode == "RGBA":
        r, g, b, a = im.split()
        r = r.point(lut)
        g = g.point(lut)
        b = b.point(lut)
        rgb = Image.merge("RGB", (r, g, b))
        if sharpen:
            rgb = rgb.filter(ImageFilter.UnsharpMask(radius=1.2, percent=55, threshold=2))
        r2, g2, b2 = rgb.split()
        out = Image.merge("RGBA", (r2, g2, b2, a))
    else:
        im = im.convert("RGB")
        out = im.point(lut * 3)
        if sharpen:
            out = out.filter(ImageFilter.UnsharpMask(radius=1.2, percent=55, threshold=2))
    out.save(path)
    print(f"Studio-graded (3D high-contrast) {path}")


def main():
    assets = os.path.join(ROOT, "assets")
    renders = os.path.join(ROOT, "renders")
    grade_image(os.path.join(assets, "ui_base.png"),    contrast=0.14, gain=1.08, sharpen=True)
    grade_image(os.path.join(assets, "ui_lit.png"),     contrast=0.14, gain=1.08, sharpen=True)
    grade_image(os.path.join(assets, "ui_pressed.png"), contrast=0.14, gain=1.08, sharpen=True)
    if not os.environ.get("SKIP_KNOBS"):
        grade_image(os.path.join(assets, "knob_strip.png"), contrast=0.16, gain=1.12, sharpen=True)
    grade_image(os.path.join(renders, "su200_3d_beauty.png"), contrast=0.12, gain=1.05, sharpen=True)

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
