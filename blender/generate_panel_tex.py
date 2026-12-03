"""
Generates razor-sharp high-DPI textures for the Blender 3D Yamaha SU200 model:
  1. blender/textures/panel_albedo.png     (3200 x 2616 metallic silver panel silkscreen)
  2. blender/textures/panel_roughness.png  (subtle brushed/stippled roughness variation)
  3. blender/textures/lcd_bezel.png        (1200 x 800 glossy black acrylic bezel + SU200 logo)
  4. blender/textures/caps/<id>.png        (individual button & pad cap legends)
"""

import math
import os
import random
from PIL import Image, ImageDraw, ImageFont, ImageFilter

from su200_layout import (
    CONTROLS, KNOBS, LCD_BEZEL, LCD_SCREEN, TEX_W, TEX_H, export_cpp_header
)

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
TEX_DIR = os.path.join(ROOT, "blender", "textures")
CAP_DIR = os.path.join(TEX_DIR, "caps")

FONT_BOLD_PATHS = [
    "/usr/share/fonts/truetype/dejavu/DejaVuSansCondensed-Bold.ttf",
    "/usr/share/fonts/truetype/liberation/LiberationSans-Bold.ttf",
    "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf",
]
FONT_BOLD_ITALIC_PATHS = [
    "/usr/share/fonts/truetype/liberation/LiberationSans-BoldItalic.ttf",
    "/usr/share/fonts/truetype/dejavu/DejaVuSansCondensed-BoldOblique.ttf",
    "/usr/share/fonts/truetype/dejavu/DejaVuSans-BoldOblique.ttf",
]
FONT_REG_PATHS = [
    "/usr/share/fonts/truetype/liberation/LiberationSans-Regular.ttf",
    "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
]


def load_font(paths, size):
    for p in paths:
        if os.path.exists(p):
            return ImageFont.truetype(p, size)
    return ImageFont.load_default()


def uv(u, v):
    return (int(round(u * TEX_W)), int(round(v * TEX_H)))


def draw_centered_text(draw, xy, text, font, fill, anchor="mm", spacing=2):
    draw.multiline_text(xy, text, font=font, fill=fill, anchor=anchor, align="center", spacing=spacing)


def draw_yamaha_emblem(draw, cx, cy, r, ink):
    """Draw the iconic Yamaha three-crossed-tuning-forks circular emblem."""
    # Outer double ring
    draw.ellipse([cx - r, cy - r, cx + r, cy + r], outline=ink, width=max(3, int(r * 0.08)))
    r_in = int(r * 0.86)
    draw.ellipse([cx - r_in, cy - r_in, cx + r_in, cy + r_in], fill=ink)
    r_core = int(r * 0.78)
    draw.ellipse([cx - r_core, cy - r_core, cx + r_core, cy + r_core], fill=(224, 229, 234))

    # Fill dark disc with silver tuning forks
    draw.ellipse([cx - r_in, cy - r_in, cx + r_in, cy + r_in], fill=ink)
    silver = (225, 230, 235)
    for deg in (-90, 30, 150):
        ang = math.radians(deg)
        ca, sa = math.cos(ang), math.sin(ang)
        px, py = -sa, ca  # perpendicular
        # Handle (tail)
        t0 = (-0.75 * r_in, 0.0)
        t1 = (0.12 * r_in, 0.0)
        p0 = (cx + t0[0] * ca, cy + t0[0] * sa)
        p1 = (cx + t1[0] * ca, cy + t1[0] * sa)
        draw.line([p0, p1], fill=silver, width=max(3, int(r * 0.11)))
        # Two prongs
        spread = r * 0.14
        for s in (-1, 1):
            b = (cx + 0.14 * r_in * ca + s * spread * px, cy + 0.14 * r_in * sa + s * spread * py)
            tip = (cx + 0.84 * r_in * ca + s * spread * 0.85 * px, cy + 0.84 * r_in * sa + s * spread * 0.85 * py)
            draw.line([b, tip], fill=silver, width=max(2, int(r * 0.075)))
        # U-bridge connecting handle to prongs
        b_l = (cx + 0.14 * r_in * ca - spread * px, cy + 0.14 * r_in * sa - spread * py)
        b_r = (cx + 0.14 * r_in * ca + spread * px, cy + 0.14 * r_in * sa + spread * py)
        draw.line([b_l, b_r], fill=silver, width=max(3, int(r * 0.10)))
    # Center intersection boss
    cr = int(r * 0.11)
    draw.ellipse([cx - cr, cy - cr, cx + cr, cy + cr], fill=silver)


def draw_condensed_text(img, xy, text, font, fill, scale_x=0.82, anchor="lm"):
    """Render horizontally condensed text (like Yamaha's signature typography)."""
    tmp = Image.new("RGBA", (1200, 300), (0, 0, 0, 0))
    td = ImageDraw.Draw(tmp)
    td.text((40, 150), text, font=font, fill=fill + (255,), anchor="lm")
    bbox = tmp.getbbox()
    if not bbox:
        return
    crop = tmp.crop(bbox)
    nw = max(1, int(round(crop.width * scale_x)))
    crop = crop.resize((nw, crop.height), Image.Resampling.LANCZOS)
    x, y = xy
    if anchor == "lm":
        px, py = x, y - crop.height // 2
    elif anchor == "mm":
        px, py = x - crop.width // 2, y - crop.height // 2
    else:
        px, py = x, y
    img.paste(crop, (int(px), int(py)), crop)


def draw_panel_textures():
    os.makedirs(TEX_DIR, exist_ok=True)
    os.makedirs(CAP_DIR, exist_ok=True)

    # Metallic silver base with super-fine metallic flake grain
    base_rgb = (223, 228, 232)
    img = Image.new("RGB", (TEX_W, TEX_H), base_rgb)

    # Add ultra-subtle brushed metallic flake texture
    rng = random.Random(2000)
    noise = Image.new("L", (TEX_W // 2, TEX_H // 2))
    noise.putdata([rng.randint(122, 134) for _ in range((TEX_W // 2) * (TEX_H // 2))])
    noise = noise.resize((TEX_W, TEX_H), Image.Resampling.BILINEAR)
    # Blend subtle metallic grain
    px_base = img.load()
    px_n = noise.load()
    for y in range(TEX_H):
        # Gentle vertical gradient mimicking real Yamaha silver anodizing
        grad = int((0.5 - y / TEX_H) * 6)
        for x in range(TEX_W):
            d = (px_n[x, y] - 128) + grad
            r = max(0, min(255, base_rgb[0] + d))
            g = max(0, min(255, base_rgb[1] + d))
            b = max(0, min(255, base_rgb[2] + d))
            px_base[x, y] = (r, g, b)

    # Roughness map (lower roughness = smoother satin metallic, higher in stippled bay)
    rough = Image.new("L", (TEX_W, TEX_H), 82)
    rdraw = ImageDraw.Draw(rough)

    draw = ImageDraw.Draw(img)
    ink = (26, 30, 35)
    ink_soft = (42, 47, 54)
    white = (242, 246, 250)

    # --- Stippled / micro-dotted texture inside center Effects Bay ---
    bx0, by0 = uv(0.466, 0.456)
    bx1, by1 = uv(0.779, 0.592)
    draw.rounded_rectangle([bx0, by0, bx1, by1], radius=16, fill=(214, 219, 224))
    rdraw.rounded_rectangle([bx0, by0, bx1, by1], radius=16, fill=145)
    step = 11
    for yy in range(by0 + 8, by1 - 6, step):
        offset = (step // 2) if ((yy // step) % 2) else 0
        for xx in range(bx0 + 8 + offset, bx1 - 6, step):
            draw.ellipse([xx - 2, yy - 2, xx + 2, yy + 2], fill=(195, 200, 206))

    # --- Top Edge I/O Legends ---
    f_io = load_font(FONT_BOLD_ITALIC_PATHS, 34)
    f_io_sm = load_font(FONT_BOLD_ITALIC_PATHS, 29)
    y_io = int(0.032 * TEX_H)
    draw_centered_text(draw, (int(0.095 * TEX_W), y_io), "PHONES", f_io, ink)
    draw_centered_text(draw, (int(0.165 * TEX_W), y_io), "MIC INPUT", f_io, ink)
    draw_centered_text(draw, (int(0.272 * TEX_W), int(0.029 * TEX_H)), "LINE INPUT", f_io, ink)
    draw_centered_text(draw, (int(0.236 * TEX_W), int(0.044 * TEX_H)), "L", f_io_sm, ink)
    draw_centered_text(draw, (int(0.308 * TEX_W), int(0.044 * TEX_H)), "R", f_io_sm, ink)
    draw_centered_text(draw, (int(0.417 * TEX_W), int(0.029 * TEX_H)), "STEREO OUTPUT", f_io, ink)
    draw_centered_text(draw, (int(0.380 * TEX_W), int(0.044 * TEX_H)), "L", f_io_sm, ink)
    draw_centered_text(draw, (int(0.453 * TEX_W), int(0.044 * TEX_H)), "R", f_io_sm, ink)

    # SmartMedia 3.3V CARD icon + label
    cx_card = int(0.562 * TEX_W)
    draw.polygon([
        (cx_card - 16, y_io - 16), (cx_card + 10, y_io - 16),
        (cx_card + 18, y_io - 8), (cx_card + 18, y_io + 16),
        (cx_card - 16, y_io + 16)
    ], fill=ink)
    draw.rectangle([cx_card - 10, y_io - 10, cx_card + 6, y_io + 4], fill=base_rgb)
    draw_centered_text(draw, (int(0.576 * TEX_W), y_io - 4), "3.3V", load_font(FONT_BOLD_ITALIC_PATHS, 21), ink)
    draw_centered_text(draw, (int(0.606 * TEX_W), y_io), "CARD", f_io, ink)

    draw_centered_text(draw, (int(0.728 * TEX_W), y_io), "MIDI IN", f_io, ink)
    draw_centered_text(draw, (int(0.812 * TEX_W), y_io), "DC IN", f_io, ink)

    # STANDBY / ON icon + label
    sx = int(0.871 * TEX_W)
    draw.rectangle([sx - 12, y_io - 18, sx + 12, y_io + 2], fill=ink)
    draw.rectangle([sx - 20, y_io + 2, sx + 20, y_io + 8], fill=ink)
    draw.rectangle([sx - 16, y_io + 20, sx + 16, y_io + 28], fill=ink)
    draw.rectangle([sx - 22, y_io + 28, sx + 22, y_io + 34], fill=ink)
    draw.text((int(0.885 * TEX_W), int(0.029 * TEX_H)), "STANDBY", font=f_io_sm, fill=ink, anchor="lm")
    draw.text((int(0.885 * TEX_W), int(0.044 * TEX_H)), "ON", font=f_io_sm, fill=ink, anchor="lm")

    # --- YAMAHA Emblem + Wordmark ---
    ex, ey = uv(0.112, 0.098)
    draw_yamaha_emblem(draw, ex, ey, int(0.022 * TEX_W), ink)
    f_yam = load_font(FONT_BOLD_PATHS, 134)
    draw_condensed_text(img, uv(0.138, 0.099), "YAMAHA", f_yam, ink, scale_x=0.78, anchor="lm")

    # --- EFFECT TYPE Legend Matrix ---
    f_fx_hdr = load_font(FONT_BOLD_ITALIC_PATHS, 27)
    f_fx_row = load_font(FONT_BOLD_ITALIC_PATHS, 29)
    draw_centered_text(draw, uv(0.513, 0.066), "EFFECT TYPE", f_fx_hdr, ink)

    fx_rows = [
        ("LOOP REMIX", "TYPE",        "VARI",      True),
        ("SLICE",      "TYPE",        "GATE TIME", False),
        ("TECHMOD",    "LFO",         "MOD SPEED", True),
        ("DIST/LO-FI", "LO-FI",       "DRIVE",     False),
        ("DELAY",      "DELAY LEVEL", "TIME",      True),
        ("FILTER",     "RESONANCE",   "CUTOFF",    False),
    ]
    col_ranges = [(0.462, 0.566), (0.571, 0.677), (0.681, 0.786)]
    row_top = 0.075
    row_h = 0.0165
    for idx, (c0, c1, c2, dark) in enumerate(fx_rows):
        v0 = row_top + idx * row_h
        v1 = v0 + row_h - 0.0012
        vm = (v0 + v1) * 0.5
        vals = [c0, c1, c2]
        for ci, (u0, u1) in enumerate(col_ranges):
            p0 = uv(u0, v0)
            p1 = uv(u1, v1)
            if dark:
                draw.rectangle([p0, p1], fill=ink)
                txt_col = white
            else:
                txt_col = ink
            if ci == 0:
                draw.text((int((u0 + 0.014) * TEX_W), int(vm * TEX_H)), vals[ci], font=f_fx_row, fill=txt_col, anchor="lm")
            else:
                draw_centered_text(draw, (int(((u0 + u1) * 0.5) * TEX_W), int(vm * TEX_H)), vals[ci], f_fx_row, txt_col)

    # Bottom underline of EFFECT TYPE matrix + vertical lines down to Knob 1 & Knob 2
    y_mat_bot = int((row_top + 6 * row_h + 0.001) * TEX_H)
    for (u0, u1) in col_ranges:
        draw.line([(int(u0 * TEX_W), y_mat_bot), (int(u1 * TEX_W), y_mat_bot)], fill=ink, width=4)
    # Drop lines to Knobs 1 and 2
    draw.line([(int(0.623 * TEX_W), y_mat_bot), (int(0.623 * TEX_W), int(0.228 * TEX_H))], fill=ink, width=4)
    draw.line([(int(0.733 * TEX_W), y_mat_bot), (int(0.733 * TEX_W), int(0.228 * TEX_H))], fill=ink, width=4)

    # DATA and REC TRGLVL labels above knobs 1 & 2
    f_knob_top = load_font(FONT_BOLD_ITALIC_PATHS, 32)
    draw_centered_text(draw, uv(0.597, 0.209), "DATA", f_knob_top, ink)
    draw_centered_text(draw, uv(0.688, 0.209), "REC TRGLVL", f_knob_top, ink)

    # --- Knob Graduation Markings ---
    # Knob 0: VOLUME (radial thin ticks from -135 deg to +135 deg around top)
    k0x, k0y = uv(KNOBS[0][2], KNOBS[0][3])
    r_in_0 = int(0.041 * TEX_W)
    r_out_0 = int(0.053 * TEX_W)
    for i in range(21):
        deg = -225.0 + i * (270.0 / 20.0)
        rad = math.radians(deg)
        w_line = 5 if (i % 5 == 0) else 3
        r_ext = r_out_0 + (6 if i % 5 == 0 else 0)
        x0 = k0x + math.cos(rad) * r_in_0
        y0 = k0y + math.sin(rad) * r_in_0
        x1 = k0x + math.cos(rad) * r_ext
        y1 = k0y + math.sin(rad) * r_ext
        draw.line([(x0, y0), (x1, y1)], fill=ink, width=w_line)

    # Knobs 1 & 2: Bold progressive wedge segments (thin on left, thick on right)
    for k_idx in (1, 2):
        kx, ky = uv(KNOBS[k_idx][2], KNOBS[k_idx][3])
        r_in_k = int(0.041 * TEX_W)
        n_seg = 18
        for i in range(n_seg):
            t = i / (n_seg - 1)
            a0 = math.radians(-225.0 + i * (270.0 / n_seg) + 1.5)
            a1 = math.radians(-225.0 + (i + 1) * (270.0 / n_seg) - 1.5)
            r_out_k = int((0.046 + 0.0085 * (0.2 + 0.8 * t)) * TEX_W)
            pts = [
                (kx + math.cos(a0) * r_in_k, ky + math.sin(a0) * r_in_k),
                (kx + math.cos(a0) * r_out_k, ky + math.sin(a0) * r_out_k),
                (kx + math.cos(a1) * r_out_k, ky + math.sin(a1) * r_out_k),
                (kx + math.cos(a1) * r_in_k, ky + math.sin(a1) * r_in_k),
            ]
            draw.polygon(pts, fill=ink)

    # Knob Bottom Labels: VOLUME, [1] EFFECT CONTROL [2]
    f_klbl = load_font(FONT_BOLD_ITALIC_PATHS, 38)
    draw_centered_text(draw, uv(0.513, 0.361), "VOLUME", f_klbl, ink)
    draw_centered_text(draw, uv(0.678, 0.351), "EFFECT", f_klbl, ink)
    draw_centered_text(draw, uv(0.678, 0.371), "CONTROL", f_klbl, ink)

    # Black square badges [1] and [2]
    f_badge = load_font(FONT_BOLD_PATHS, 38)
    for b_u, b_txt in [(0.623, "1"), (0.733, "2")]:
        bx, by = uv(b_u, 0.360)
        draw.rounded_rectangle([bx - 26, by - 26, bx + 26, by + 26], radius=6, fill=ink)
        draw_centered_text(draw, (bx, by), b_txt, f_badge, white)

    # --- BPM Bracket under -1/NO and +1/YES ---
    y_br = int(0.618 * TEX_H)
    x_bl = int(0.225 * TEX_W)
    x_br = int(0.362 * TEX_W)
    draw.line([(x_bl, y_br - 16), (x_bl, y_br), (int(0.273 * TEX_W), y_br)], fill=ink, width=5)
    draw.line([(int(0.314 * TEX_W), y_br), (x_br, y_br), (x_br, y_br - 16)], fill=ink, width=5)
    draw_centered_text(draw, (int(0.2935 * TEX_W), y_br), "BPM", load_font(FONT_BOLD_ITALIC_PATHS, 32), ink)

    # --- Grouping bars under BANK A/B/C, RESMPL/REC/START STOP, START/END/CLEAR, TIME ---
    def draw_group_bar(u0, u1, v_top, h_px=22, up_ticks=True, notches=()):
        x0, y0 = uv(u0, v_top)
        x1 = int(u1 * TEX_W)
        draw.rectangle([x0, y0, x1, y0 + h_px], fill=ink)
        if up_ticks:
            draw.rectangle([x0, y0 - 26, x0 + 6, y0 + h_px], fill=ink)
            draw.rectangle([x1 - 6, y0 - 26, x1, y0 + h_px], fill=ink)
        for nu in notches:
            nx = int(nu * TEX_W)
            draw.rectangle([nx - 4, y0 + 2, nx + 4, y0 + h_px - 2], fill=base_rgb)

    draw_group_bar(0.056, 0.284, 0.688, h_px=16, up_ticks=True)
    draw_group_bar(0.400, 0.628, 0.688, h_px=16, up_ticks=True)
    draw_group_bar(0.400, 0.628, 0.761, h_px=26, up_ticks=False, notches=(0.4765, 0.5515))
    draw_group_bar(0.758, 0.848, 0.761, h_px=26, up_ticks=False)

    # Bracket + labels STEREO/MONO and GRADE under GATE/TRIGGER and ONE SHOT/LOOP
    f_sub = load_font(FONT_BOLD_ITALIC_PATHS, 32)
    draw_centered_text(draw, uv(0.214, 0.770), "STEREO/MONO", f_sub, ink)
    draw_centered_text(draw, uv(0.289, 0.770), "GRADE", f_sub, ink)
    # Thin bracket line around STEREO/MONO + GRADE + NORMAL/REVERSE
    draw.line([uv(0.161, 0.748), uv(0.161, 0.781), uv(0.398, 0.781)], fill=ink, width=4)
    draw.line([uv(0.848, 0.781), uv(0.946, 0.781)], fill=ink, width=4)

    # --- JOB Connector Line -> Bottom Dark Pill Legends ---
    j_x = int(0.044 * TEX_W)
    j_y_top = int(0.586 * TEX_H)
    j_y_bot = int(0.918 * TEX_H)
    draw.line([(int(0.062 * TEX_W), j_y_top), (j_x, j_y_top), (j_x, j_y_bot), (int(0.066 * TEX_W), j_y_bot)], fill=ink, width=6)

    # Dark rounded pill bars under Pads 1-4, 5-7, 8
    pill_v0, pill_v1 = 0.905, 0.929
    pills = [
        (0.066, 0.443),
        (0.461, 0.738),
        (0.757, 0.837),
    ]
    for u0, u1 in pills:
        draw.rounded_rectangle([uv(u0, pill_v0), uv(u1, pill_v1)], radius=24, fill=ink)
    # Connectors between pills
    draw.line([uv(0.443, 0.917), uv(0.461, 0.917)], fill=ink, width=6)
    draw.line([uv(0.738, 0.917), uv(0.757, 0.917)], fill=ink, width=6)

    f_pill = load_font(FONT_BOLD_ITALIC_PATHS, 38)
    pill_labels = [
        (0.106, "SCALE"),
        (0.205, "TIME STRETCH"),
        (0.304, "COPY"),
        (0.403, "PAD VOL"),
        (0.501, "SAVE"),
        (0.600, "LOAD"),
        (0.698, "DELETE"),
        (0.797, "MIDI"),
    ]
    for lu, txt in pill_labels:
        draw_centered_text(draw, uv(lu, 0.917), txt, f_pill, white)

    f_grp = load_font(FONT_BOLD_ITALIC_PATHS, 44)
    draw_centered_text(draw, uv(0.254, 0.946), "PAD", f_grp, ink)
    draw_centered_text(draw, uv(0.600, 0.946), "CARD", f_grp, ink)

    panel_path = os.path.join(TEX_DIR, "panel_albedo.png")
    rough_path = os.path.join(TEX_DIR, "panel_roughness.png")
    img.save(panel_path)
    rough.save(rough_path)
    print(f"Generated {panel_path} ({TEX_W}x{TEX_H})")


def draw_lcd_bezel_texture():
    """Generate glossy black LCD bezel glass texture with 'SAMPLING UNIT SU200' logo."""
    bw, bh = 1280, 740
    img = Image.new("RGB", (bw, bh), (10, 12, 14))
    draw = ImageDraw.Draw(img)

    # Compute screen cutout region relative to LCD_BEZEL
    bu0, bv0, bu1, bv1 = LCD_BEZEL
    su0, sv0, su1, sv1 = LCD_SCREEN
    sx0 = int((su0 - bu0) / (bu1 - bu0) * bw)
    sy0 = int((sv0 - bv0) / (bv1 - bv0) * bh)
    sx1 = int((su1 - bu0) / (bu1 - bu0) * bw)
    sy1 = int((sv1 - bv0) / (bv1 - bv0) * bh)

    # Subtle recessed shadow frame around green LCD window
    draw.rectangle([sx0 - 6, sy0 - 6, sx1 + 6, sy1 + 6], fill=(5, 7, 6))
    # Default LCD green tint inside the cutout (live C++ UI draws dynamic LCD over this exact rect)
    draw.rectangle([sx0, sy0, sx1, sy1], fill=(86, 178, 102))

    # Draw authentic retro LCD layout inside the green window (visible in Blender .blend & beauty render!)
    lcd_dark = (22, 56, 30)
    lcd_w = sx1 - sx0
    lcd_h = sy1 - sy0
    # Top status bar horizontal grid lines
    y_g1 = sy0 + int(lcd_h * 0.19)
    y_g2 = sy0 + int(lcd_h * 0.36)
    y_g3 = sy0 + int(lcd_h * 0.56)
    draw.line([(sx0 + 6, y_g1), (sx1 - 6, y_g1)], fill=lcd_dark, width=3)
    draw.line([(sx0 + 6, y_g2), (sx1 - 6, y_g2)], fill=lcd_dark, width=3)
    draw.line([(sx0 + 6, y_g3), (sx1 - 6, y_g3)], fill=lcd_dark, width=3)
    # Vertical dividers in top rows
    draw.line([(sx0 + int(lcd_w * 0.36), sy0 + 6), (sx0 + int(lcd_w * 0.36), y_g1)], fill=lcd_dark, width=3)
    draw.line([(sx0 + int(lcd_w * 0.72), sy0 + 6), (sx0 + int(lcd_w * 0.72), y_g1)], fill=lcd_dark, width=3)
    draw.line([(sx0 + int(lcd_w * 0.28), y_g1), (sx0 + int(lcd_w * 0.28), y_g2)], fill=lcd_dark, width=3)
    draw.line([(sx0 + int(lcd_w * 0.60), y_g1), (sx0 + int(lcd_w * 0.60), y_g2)], fill=lcd_dark, width=3)
    draw.line([(sx0 + int(lcd_w * 0.22), y_g2), (sx0 + int(lcd_w * 0.22), y_g3)], fill=lcd_dark, width=3)

    f_lcd_sm = load_font(FONT_BOLD_PATHS, 26)
    draw_centered_text(draw, (sx0 + int(lcd_w * 0.23), (sy0 + y_g1) // 2 + 2), "MONO", f_lcd_sm, lcd_dark)
    draw_centered_text(draw, (sx0 + int(lcd_w * 0.48), (sy0 + y_g1) // 2 + 2), "STD", f_lcd_sm, lcd_dark)
    draw_centered_text(draw, (sx0 + int(lcd_w * 0.87), (sy0 + y_g1) // 2 + 2), "LINE", f_lcd_sm, lcd_dark)
    draw_centered_text(draw, (sx0 + int(lcd_w * 0.18), (y_g1 + y_g2) // 2 + 2), "TRG", f_lcd_sm, lcd_dark)
    draw_centered_text(draw, (sx0 + int(lcd_w * 0.50), (y_g1 + y_g2) // 2 + 2), "LOOP", f_lcd_sm, lcd_dark)
    draw_centered_text(draw, (sx0 + int(lcd_w * 0.72), (y_g1 + y_g2) // 2 - 4), "NORMAL", load_font(FONT_BOLD_PATHS, 22), lcd_dark)
    # Arrow under NORMAL
    ay = (y_g1 + y_g2) // 2 + 16
    draw.line([(sx0 + int(lcd_w * 0.65), ay), (sx0 + int(lcd_w * 0.78), ay)], fill=lcd_dark, width=4)
    draw.polygon([(sx0 + int(lcd_w * 0.78), ay - 8), (sx0 + int(lcd_w * 0.81), ay), (sx0 + int(lcd_w * 0.78), ay + 8)], fill=lcd_dark)

    f_lcd_big = load_font(["/usr/share/fonts/truetype/dejavu/DejaVuSansMono-Bold.ttf"], 72)
    draw.text((sx0 + 28, y_g3 + 12), "LoopTr", font=f_lcd_big, fill=lcd_dark)
    draw.text((sx0 + 180, y_g3 + 88), "120  A-1", font=f_lcd_big, fill=lcd_dark)

    # SAMPLING UNIT text (muted crimson/rose-silver)
    f_su = load_font(FONT_BOLD_PATHS, 31)
    y_logo = int((sy1 + bh) * 0.50)
    draw.text((sx0 + 6, y_logo + 2), "SAMPLING UNIT", font=f_su, fill=(195, 72, 82), anchor="lm")

    # Iconic stylized outlined futuristic 'SU200' red logo
    # Drawn cleanly with bold rounded geometric vector strokes!
    ox = sx0 + 360
    oy = y_logo - 24
    ch = 48
    cw = 68
    gap = 12
    red_out = (225, 48, 56)
    red_in = (28, 14, 16)

    def thick_outline_poly(pts, closed=True):
        if closed:
            draw.line(pts + [pts[0]], fill=red_out, width=10, joint="curve")
            draw.line(pts + [pts[0]], fill=red_in, width=4, joint="curve")
        else:
            draw.line(pts, fill=red_out, width=11, joint="curve")
            draw.line(pts, fill=red_in, width=4, joint="curve")

    # 'S'
    x = ox
    thick_outline_poly([
        (x + cw, oy + 4), (x + 8, oy + 4), (x + 4, oy + 10),
        (x + 4, oy + ch // 2 - 2), (x + cw - 4, oy + ch // 2 + 2),
        (x + cw - 4, oy + ch - 4), (x, oy + ch - 4)
    ], closed=False)

    # 'U'
    x += cw + gap
    thick_outline_poly([
        (x + 4, oy + 2), (x + 4, oy + ch - 6),
        (x + 12, oy + ch - 2), (x + cw - 12, oy + ch - 2),
        (x + cw - 4, oy + ch - 6), (x + cw - 4, oy + 2)
    ], closed=False)

    # '2'
    x += cw + gap
    thick_outline_poly([
        (x + 2, oy + 4), (x + cw - 6, oy + 4), (x + cw - 2, oy + 12),
        (x + cw - 2, oy + ch // 2 - 2), (x + 6, oy + ch // 2 + 2),
        (x + 2, oy + ch // 2 + 10), (x + 2, oy + ch - 4), (x + cw, oy + ch - 4)
    ], closed=False)

    # '0'
    for _ in range(2):
        x += cw + gap
        draw.rounded_rectangle([x + 2, oy + 2, x + cw - 2, oy + ch - 2], radius=14, outline=red_out, width=9)
        draw.rounded_rectangle([x + 6, oy + 6, x + cw - 6, oy + ch - 6], radius=10, outline=red_in, width=3)

    bezel_path = os.path.join(TEX_DIR, "lcd_bezel.png")
    img.save(bezel_path)
    print(f"Generated {bezel_path}")


def draw_pad_numeral(draw, num, cx, cy, size, col):
    """Draw Yamaha SU200's iconic futuristic wide squared-off numerals 1..8."""
    w = int(size * 1.05)
    h = int(size * 0.90)
    x0 = cx - w // 2
    y0 = cy - h // 2
    x1 = cx + w // 2
    y1 = cy + h // 2
    ym = cy
    t = max(14, int(size * 0.17))

    def hbar(xa, xb, y):
        draw.rectangle([xa, y - t // 2, xb, y + t // 2], fill=col)

    def vbar(x, ya, yb):
        draw.rectangle([x - t // 2, ya, x + t // 2, yb], fill=col)

    if num == "1":
        vbar(cx + w // 12, y0, y1)
        hbar(cx - w // 5, cx + w // 12, y0 + t // 2)
    elif num == "2":
        hbar(x0, x1, y0 + t // 2)
        vbar(x1 - t // 2, y0, ym + t // 2)
        hbar(x0, x1, ym)
        vbar(x0 + t // 2, ym - t // 2, y1)
        hbar(x0, x1, y1 - t // 2)
    elif num == "3":
        hbar(x0, x1, y0 + t // 2)
        hbar(x0 + w // 6, x1, ym)
        hbar(x0, x1, y1 - t // 2)
        vbar(x1 - t // 2, y0, y1)
    elif num == "4":
        vbar(x0 + t // 2, y0, ym + t // 2)
        hbar(x0, x1, ym)
        vbar(x1 - w // 5, y0, y1)
    elif num == "5":
        hbar(x0, x1, y0 + t // 2)
        vbar(x0 + t // 2, y0, ym + t // 2)
        hbar(x0, x1, ym)
        vbar(x1 - t // 2, ym - t // 2, y1)
        hbar(x0, x1, y1 - t // 2)
    elif num == "6":
        hbar(x0, x1, y0 + t // 2)
        vbar(x0 + t // 2, y0, y1)
        hbar(x0, x1, ym)
        vbar(x1 - t // 2, ym - t // 2, y1)
        hbar(x0, x1, y1 - t // 2)
    elif num == "7":
        hbar(x0, x1, y0 + t // 2)
        vbar(x0 + t // 2, y0, y0 + h // 4)
        # Diagonal stroke down to lower center-left
        draw.polygon([
            (x1 - t, y0 + t // 2), (x1, y0 + t // 2),
            (cx - w // 10 + t // 2, y1), (cx - w // 10 - t // 2, y1)
        ], fill=col)
    elif num == "8":
        hbar(x0, x1, y0 + t // 2)
        hbar(x0, x1, ym)
        hbar(x0, x1, y1 - t // 2)
        vbar(x0 + t // 2, y0, y1)
        vbar(x1 - t // 2, y0, y1)


def draw_button_cap_textures():
    """Generate crisp individual cap textures for every single button and pad."""
    for c in CONTROLS:
        cw, ch = 360, int(round(360 * (c.h / c.w) * (210.0 / 257.0)))
        cw = max(cw, 240)
        ch = max(ch, 180)
        ink = (18, 22, 26)
        white = (242, 246, 250)

        if c.kind == "btn_red":
            bg = (218, 42, 46)
            fg = white
        elif c.kind in ("btn_dark", "btn_pill_dk"):
            bg = (26, 29, 34)
            fg = white
        elif c.kind == "btn_resmpl":
            bg = (232, 237, 242)
            fg = (196, 36, 44)
        elif c.kind in ("pad", "audio_in"):
            bg = (244, 248, 251)
            fg = (16, 19, 24)
        elif c.kind == "btn_scratch":
            bg = (242, 236, 232)
            fg = (24, 24, 28)
        else:
            bg = (232, 238, 244)
            fg = ink

        img = Image.new("RGB", (cw, ch), bg)
        draw = ImageDraw.Draw(img)

        # Special inner borders matching the real Yamaha SU200 buttons!
        if c.kind == "btn_dark":
            # HOLD and TAP: dark button with crisp white inner outline rectangle
            pad = 24
            draw.rounded_rectangle([pad, pad, cw - pad, ch - pad], radius=24, outline=(228, 234, 240), width=7)
            f = load_font(FONT_BOLD_ITALIC_PATHS, 78)
            draw_centered_text(draw, (cw // 2, ch // 2), c.label, f, (238, 244, 248))
        elif c.kind == "btn_pill_dk":
            pad = 22
            draw.rounded_rectangle([pad, pad, cw - pad, ch - pad], radius=ch // 2 - pad, outline=(232, 236, 240), width=7)
            f = load_font(FONT_BOLD_ITALIC_PATHS, 64)
            draw_centered_text(draw, (cw // 2, ch // 2), c.label, f, white)
        elif c.kind == "btn_loop":
            # LOOP TR PLAY: dark framed inner inset on light backlit button
            pad = 26
            draw.rounded_rectangle([pad, pad, cw - pad, ch - pad], radius=18, fill=(28, 32, 38))
            f = load_font(FONT_BOLD_ITALIC_PATHS, 50)
            draw_centered_text(draw, (cw // 2, ch // 2), c.label, f, white, spacing=4)
        elif c.kind == "btn_resmpl":
            pad = 26
            draw.rounded_rectangle([pad, pad, cw - pad, ch - pad], radius=16, outline=(196, 36, 44), width=6)
            f = load_font(FONT_BOLD_ITALIC_PATHS, 52)
            draw_centered_text(draw, (cw // 2, ch // 2), c.label, f, fg)
        elif c.kind == "btn_bank":
            # BANK (small) over big futuristic A/B/C!
            lines = c.label.split("\n")
            f_sm = load_font(FONT_BOLD_ITALIC_PATHS, 42)
            f_lg = load_font(FONT_BOLD_PATHS, 92)
            draw_centered_text(draw, (cw // 2, int(ch * 0.30)), lines[0], f_sm, fg)
            draw_centered_text(draw, (cw // 2, int(ch * 0.66)), lines[1], f_lg, fg)
        elif c.kind == "pad":
            # Iconic large futuristic numeral positioned in upper-middle of pad
            draw_pad_numeral(draw, c.label, cw // 2, int(ch * 0.36), int(min(cw, ch) * 0.40), fg)
        elif c.kind == "audio_in":
            f = load_font(FONT_BOLD_ITALIC_PATHS, 56)
            draw_centered_text(draw, (cw // 2, int(ch * 0.38)), c.label, f, fg, spacing=8)
        elif c.kind == "btn_scratch":
            f = load_font(FONT_BOLD_ITALIC_PATHS, 54)
            draw_centered_text(draw, (cw // 2, ch // 2), c.label, f, fg)
        else:
            lines = c.label.split("\n")
            if len(lines) == 1:
                fsize = 64 if len(c.label) <= 5 else 54
                f = load_font(FONT_BOLD_ITALIC_PATHS, fsize)
                draw_centered_text(draw, (cw // 2, ch // 2), c.label, f, fg)
            else:
                max_len = max(len(x) for x in lines)
                fsize = 54 if max_len <= 6 else (46 if max_len <= 7 else 42)
                f = load_font(FONT_BOLD_ITALIC_PATHS, fsize)
                draw_centered_text(draw, (cw // 2, ch // 2), c.label, f, fg, spacing=6)

        cap_path = os.path.join(CAP_DIR, f"{c.id}.png")
        img.save(cap_path)

    print(f"Generated {len(CONTROLS)} button/pad cap textures in {CAP_DIR}")


if __name__ == "__main__":
    export_cpp_header(os.path.join(ROOT, "src", "layout_coords.h"))
    draw_panel_textures()
    draw_lcd_bezel_texture()
    draw_button_cap_textures()
