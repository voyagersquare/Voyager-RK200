"""
Renders a pixel-accurate preview of the live Windows 11 standalone app UI
by compositing ui_base.png + selected lit LED overlays from ui_lit.png +
3 rotating 3D Blender knobs from knob_strip.png, saving renders/su200_ui_preview.png.
"""

import os
from PIL import Image
from su200_layout import CONTROLS, KNOBS, KNOB_FRAMES, KNOB_FRAME_SIZE, UI_RENDER_W, UI_RENDER_H

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def main():
    assets = os.path.join(ROOT, "assets")
    renders = os.path.join(ROOT, "renders")
    os.makedirs(renders, exist_ok=True)

    base = Image.open(os.path.join(assets, "ui_base.png")).convert("RGBA")
    lit  = Image.open(os.path.join(assets, "ui_lit.png")).convert("RGBA")
    knobs = Image.open(os.path.join(assets, "knob_strip.png")).convert("RGBA")

    w, h = base.size
    aspect = w / float(h)

    # Match the illuminated pads/buttons visible in the reference Yamaha SU200 photo!
    demo_lit_ids = {
        "bank_a", "loop_tr_play", "scratch",
        "pad_1", "pad_2", "pad_3", "pad_4", "pad_5", "pad_6", "pad_7", "pad_8", "audio_in",
        "fx_filter"
    }

    for c in CONTROLS:
        if c.id not in demo_lit_ids:
            continue
        pad_u = 0.0045
        pad_v = 0.0045 * aspect
        u0 = max(0.0, c.cx - c.w * 0.5 - pad_u)
        v0 = max(0.0, c.cy - c.h * 0.5 - pad_v)
        u1 = min(1.0, c.cx + c.w * 0.5 + pad_u)
        v1 = min(1.0, c.cy + c.h * 0.5 + pad_v)
        box = (int(u0 * w), int(v0 * h), int(u1 * w), int(v1 * h))
        patch = lit.crop(box)
        base.paste(patch, (box[0], box[1]))

    # Composite the 3 Blender 3D fluted knobs at photo positions (VOLUME ~80%, FX1 ~55%, FX2 ~40%)
    knob_vals = [0.95, 0.58, 0.40]
    diam_px = int(round((23.0 / 257.0) * w))
    for idx, (_, _, cu, cv, _) in enumerate(KNOBS):
        frame = int(round(knob_vals[idx] * (KNOB_FRAMES - 1)))
        k_crop = knobs.crop((frame * KNOB_FRAME_SIZE, 0, (frame + 1) * KNOB_FRAME_SIZE, KNOB_FRAME_SIZE))
        k_crop = k_crop.resize((diam_px, diam_px), Image.Resampling.LANCZOS)
        cx = int(round(cu * w))
        cy = int(round(cv * h))
        base.alpha_composite(k_crop, (cx - diam_px // 2, cy - diam_px // 2))

    out = os.path.join(renders, "su200_ui_preview.png")
    base.convert("RGB").save(out)
    print(f"Saved live Win32 UI composite preview: {out}")


if __name__ == "__main__":
    main()
