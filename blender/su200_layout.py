"""
Single source of truth for Yamaha SU200 physical dimensions and normalized UI layout.
All coordinates are normalized (0.0 .. 1.0) on the 257 mm x 210 mm top face:
  u: 0.0 (left edge) -> 1.0 (right edge)
  v: 0.0 (top edge)  -> 1.0 (bottom edge)
"""

from dataclasses import dataclass
from typing import List, Tuple
import os

CHASSIS_W_MM = 257.0
CHASSIS_D_MM = 210.0
CHASSIS_H_MM = 38.0   # Main desktop profile height (total with knobs ~52-62mm)

# Output UI render resolution (exact 257:210 ratio)
UI_RENDER_W = 1400
UI_RENDER_H = 1144

# Panel texture resolution (high-DPI for crisp Blender UV projection)
TEX_W = 3200
TEX_H = 2616

# Knob sprite sheet parameters
KNOB_FRAMES = 64
KNOB_FRAME_SIZE = 144  # 144x144 px per frame


@dataclass
class ControlRect:
    id: str
    enum_name: str
    cx: float       # center u (0..1)
    cy: float       # center v (0..1)
    w: float        # width u
    h: float        # height v
    kind: str       # 'pad', 'audio_in', 'btn_rect', 'btn_pill', 'btn_dark', 'btn_red', 'btn_fx', 'btn_scratch', 'btn_bank'
    label: str
    sublabel: str = ""
    lit_color: Tuple[float, float, float] = (1.0, 0.88, 0.55)  # RGB 0..1 LED glow color
    z_height_mm: float = 4.2


# Exact normalized coordinates derived from the reference hardware panel
CONTROLS: List[ControlRect] = [
    # --- 6 Effect Buttons (in center recessed bay) ---
    ControlRect("fx_loop_remix", "BTN_FX_LOOP_REMIX", 0.547, 0.523, 0.059, 0.044, "btn_fx", "LOOP\nREMIX", "", (1.0, 0.34, 0.08), 5.2),
    ControlRect("fx_slice",      "BTN_FX_SLICE",      0.623, 0.523, 0.059, 0.044, "btn_fx", "SLICE",       "", (1.0, 0.34, 0.08), 5.2),
    ControlRect("fx_tech_mod",   "BTN_FX_TECH_MOD",   0.698, 0.523, 0.059, 0.044, "btn_fx", "TECH\nMOD",   "", (1.0, 0.34, 0.08), 5.2),
    ControlRect("fx_dist_lofi",  "BTN_FX_DIST_LOFI",  0.547, 0.586, 0.059, 0.044, "btn_fx", "DIST/\nLO-FI","", (1.0, 0.34, 0.08), 5.2),
    ControlRect("fx_delay",      "BTN_FX_DELAY",      0.623, 0.586, 0.059, 0.044, "btn_fx", "DELAY",       "", (1.0, 0.34, 0.08), 5.2),
    ControlRect("fx_filter",     "BTN_FX_FILTER",     0.698, 0.586, 0.059, 0.044, "btn_fx", "FILTER",      "", (1.0, 0.34, 0.08), 5.2),

    # --- Row 1 (Left + Scratch) ---
    ControlRect("job",       "BTN_JOB",       0.095, 0.586, 0.060, 0.045, "btn_rect",    "JOB",     "", (1.0, 0.36, 0.08), 5.4),
    ControlRect("exit",      "BTN_EXIT",      0.181, 0.586, 0.058, 0.036, "btn_pill_dk", "EXIT",    "", (0.95, 0.96, 1.0), 5.2),
    ControlRect("dec_no",    "BTN_DEC_NO",    0.256, 0.586, 0.058, 0.036, "btn_pill",    "-1/NO",   "", (1.0, 0.42, 0.12), 5.2),
    ControlRect("inc_yes",   "BTN_INC_YES",   0.331, 0.586, 0.058, 0.036, "btn_pill",    "+1/YES",  "", (1.0, 0.42, 0.12), 5.2),
    ControlRect("scratch",   "BTN_SCRATCH",   0.884, 0.586, 0.060, 0.045, "btn_scratch", "SCRATCH", "", (1.0, 0.34, 0.08), 5.4),

    # --- Row 2 (Banks & Transport) ---
    ControlRect("bank_a",      "BTN_BANK_A",      0.095, 0.658, 0.060, 0.045, "btn_bank", "BANK\nA",       "", (1.0, 0.34, 0.08), 5.4),
    ControlRect("bank_b",      "BTN_BANK_B",      0.170, 0.658, 0.060, 0.045, "btn_bank", "BANK\nB",       "", (1.0, 0.34, 0.08), 5.4),
    ControlRect("bank_c",      "BTN_BANK_C",      0.245, 0.658, 0.060, 0.045, "btn_bank", "BANK\nC",       "", (1.0, 0.34, 0.08), 5.4),
    ControlRect("loop_tr_play","BTN_LOOP_TR_PLAY",0.342, 0.658, 0.060, 0.045, "btn_loop", "LOOP TR\nPLAY", "", (1.0, 0.38, 0.10), 5.4),
    ControlRect("resmpl",      "BTN_RESMPL",      0.439, 0.658, 0.060, 0.045, "btn_resmpl","RESMPL",       "", (1.0, 0.18, 0.06), 5.4),
    ControlRect("rec",         "BTN_REC",         0.514, 0.658, 0.060, 0.045, "btn_red",  "REC",           "", (1.0, 0.08, 0.05), 5.4),
    ControlRect("start_stop",  "BTN_START_STOP",  0.589, 0.658, 0.060, 0.045, "btn_rect", "START\nSTOP",   "", (1.0, 0.36, 0.08), 5.4),

    # --- Row 3 (Edit & Mode) ---
    ControlRect("hold",        "BTN_HOLD",        0.106, 0.741, 0.078, 0.064, "btn_dark", "HOLD",           "", (1.0, 0.85, 0.65), 6.0),
    ControlRect("gate_trig",   "BTN_GATE_TRIG",   0.214, 0.731, 0.060, 0.045, "btn_rect", "GATE\nTRIGGER",  "", (1.0, 0.36, 0.08), 5.4),
    ControlRect("oneshot_loop","BTN_ONESHOT_LOOP",0.289, 0.731, 0.060, 0.045, "btn_rect", "ONE SHOT\nLOOP", "", (1.0, 0.36, 0.08), 5.4),
    ControlRect("norm_rev",    "BTN_NORM_REV",    0.364, 0.731, 0.060, 0.045, "btn_rect", "NORMAL\nREVERSE","", (1.0, 0.36, 0.08), 5.4),
    ControlRect("start_pt",    "BTN_START_PT",    0.439, 0.731, 0.060, 0.045, "btn_rect", "START\nPOINT",   "", (1.0, 0.36, 0.08), 5.4),
    ControlRect("end_pt",      "BTN_END_PT",      0.514, 0.731, 0.060, 0.045, "btn_rect", "END\nPOINT",     "", (1.0, 0.36, 0.08), 5.4),
    ControlRect("pt_clear",    "BTN_PT_CLEAR",    0.589, 0.731, 0.060, 0.045, "btn_rect", "POINT\nCLEAR",   "", (1.0, 0.36, 0.08), 5.4),
    ControlRect("del_extract", "BTN_DEL_EXTRACT", 0.698, 0.731, 0.060, 0.045, "btn_rect", "DELETE\nEXTRACT","", (1.0, 0.36, 0.08), 5.4),
    ControlRect("time",        "BTN_TIME",        0.797, 0.731, 0.060, 0.045, "btn_rect", "TIME",           "", (1.0, 0.36, 0.08), 5.4),
    ControlRect("tap",         "BTN_TAP",         0.896, 0.741, 0.078, 0.064, "btn_dark", "TAP",            "", (1.0, 0.45, 0.12), 6.0),

    # --- Row 4 (Main Performance Pads 1-8 + AUDIO IN — warm tangerine-orange silicone LED glow!) ---
    ControlRect("pad_1",    "BTN_PAD_1",    0.106, 0.845, 0.080, 0.094, "pad",      "1", "", (1.0, 0.32, 0.07), 7.4),
    ControlRect("pad_2",    "BTN_PAD_2",    0.205, 0.845, 0.080, 0.094, "pad",      "2", "", (1.0, 0.32, 0.07), 7.4),
    ControlRect("pad_3",    "BTN_PAD_3",    0.304, 0.845, 0.080, 0.094, "pad",      "3", "", (1.0, 0.32, 0.07), 7.4),
    ControlRect("pad_4",    "BTN_PAD_4",    0.403, 0.845, 0.080, 0.094, "pad",      "4", "", (1.0, 0.32, 0.07), 7.4),
    ControlRect("pad_5",    "BTN_PAD_5",    0.501, 0.845, 0.080, 0.094, "pad",      "5", "", (1.0, 0.32, 0.07), 7.4),
    ControlRect("pad_6",    "BTN_PAD_6",    0.600, 0.845, 0.080, 0.094, "pad",      "6", "", (1.0, 0.32, 0.07), 7.4),
    ControlRect("pad_7",    "BTN_PAD_7",    0.698, 0.845, 0.080, 0.094, "pad",      "7", "", (1.0, 0.32, 0.07), 7.4),
    ControlRect("pad_8",    "BTN_PAD_8",    0.797, 0.845, 0.080, 0.094, "pad",      "8", "", (1.0, 0.32, 0.07), 7.4),
    ControlRect("audio_in", "BTN_AUDIO_IN", 0.896, 0.845, 0.079, 0.094, "audio_in", "AUDIO\nIN", "", (1.0, 0.32, 0.07), 7.4),
]

# Knobs (normalized center u, v, and radius in normalized U)
KNOBS = [
    ("knob_volume", "KNOB_VOLUME", 0.513, 0.284, 0.039),
    ("knob_fx1",    "KNOB_FX1",    0.623, 0.284, 0.039),
    ("knob_fx2",    "KNOB_FX2",    0.733, 0.284, 0.039),
]

# LCD Bezel and active green display screen (u0, v0, u1, v1)
LCD_BEZEL = (0.092, 0.175, 0.412, 0.398)
LCD_SCREEN = (0.140, 0.213, 0.364, 0.359)

# Ribbon Controller strip (u0, v0, u1, v1)
RIBBON_TROUGH = (0.832, 0.073, 0.942, 0.474)
RIBBON_STRIP  = (0.842, 0.089, 0.931, 0.457)

# Top-edge interactive I/O hotspots (for picking Windows Audio/MIDI/Card folders!)
IO_HOTSPOTS = [
    ("IO_PHONES",  0.060, 0.005, 0.130, 0.050),
    ("IO_MIC_IN",  0.132, 0.005, 0.205, 0.050),
    ("IO_LINE_IN", 0.210, 0.005, 0.335, 0.050),
    ("IO_OUT",     0.355, 0.005, 0.475, 0.050),
    ("IO_CARD",    0.535, 0.005, 0.645, 0.050),
    ("IO_MIDI_IN", 0.685, 0.005, 0.775, 0.050),
    ("IO_POWER",   0.855, 0.005, 0.955, 0.050),
]


def uv_to_mm(u: float, v: float) -> Tuple[float, float]:
    """Convert normalized (u, v) to Blender XY in millimeters (centered at origin)."""
    x = (u - 0.5) * CHASSIS_W_MM
    y = (0.5 - v) * CHASSIS_D_MM
    return x, y


def export_cpp_header(out_path: str) -> None:
    os.makedirs(os.path.dirname(out_path), exist_ok=True)
    lines = [
        "#pragma once",
        "// Auto-generated by blender/su200_layout.py — DO NOT EDIT MANUALLY",
        "// Exact normalized coordinates synchronized with Blender 3D renders.",
        "",
        "namespace su200_ui {",
        "",
        f"constexpr int UI_RENDER_W = {UI_RENDER_W};",
        f"constexpr int UI_RENDER_H = {UI_RENDER_H};",
        f"constexpr int KNOB_FRAMES = {KNOB_FRAMES};",
        f"constexpr int KNOB_FRAME_SIZE = {KNOB_FRAME_SIZE};",
        "",
        "enum ControlId {",
    ]
    for idx, c in enumerate(CONTROLS):
        lines.append(f"    {c.enum_name} = {idx},")
    lines.append(f"    BTN_COUNT = {len(CONTROLS)}")
    lines.append("};")
    lines.append("")
    lines.append("enum KnobId {")
    for idx, (_, ename, _, _, _) in enumerate(KNOBS):
        lines.append(f"    {ename} = {idx},")
    lines.append(f"    KNOB_COUNT = {len(KNOBS)}")
    lines.append("};")
    lines.append("")
    lines.append("enum IoHotspotId {")
    for idx, (iname, _, _, _, _) in enumerate(IO_HOTSPOTS):
        lines.append(f"    {iname} = {idx},")
    lines.append(f"    IO_COUNT = {len(IO_HOTSPOTS)}")
    lines.append("};")
    lines.append("")
    lines.append("struct NormRect { float u0, v0, u1, v1; };")
    lines.append("struct KnobSpec { float cu, cv, radius_u; };")
    lines.append("")
    lines.append(f"constexpr NormRect LCD_BEZEL_RECT  = {{{LCD_BEZEL[0]:.5f}f, {LCD_BEZEL[1]:.5f}f, {LCD_BEZEL[2]:.5f}f, {LCD_BEZEL[3]:.5f}f}};")
    lines.append(f"constexpr NormRect LCD_SCREEN_RECT = {{{LCD_SCREEN[0]:.5f}f, {LCD_SCREEN[1]:.5f}f, {LCD_SCREEN[2]:.5f}f, {LCD_SCREEN[3]:.5f}f}};")
    lines.append(f"constexpr NormRect RIBBON_RECT     = {{{RIBBON_STRIP[0]:.5f}f, {RIBBON_STRIP[1]:.5f}f, {RIBBON_STRIP[2]:.5f}f, {RIBBON_STRIP[3]:.5f}f}};")
    lines.append("")
    lines.append("constexpr NormRect CONTROL_RECTS[BTN_COUNT] = {")
    for c in CONTROLS:
        u0 = c.cx - c.w * 0.5
        v0 = c.cy - c.h * 0.5
        u1 = c.cx + c.w * 0.5
        v1 = c.cy + c.h * 0.5
        lines.append(f"    {{{u0:.5f}f, {v0:.5f}f, {u1:.5f}f, {v1:.5f}f}}, // {c.enum_name}")
    lines.append("};")
    lines.append("")
    lines.append("constexpr KnobSpec KNOB_SPECS[KNOB_COUNT] = {")
    for _, ename, cu, cv, ru in KNOBS:
        lines.append(f"    {{{cu:.5f}f, {cv:.5f}f, {ru:.5f}f}}, // {ename}")
    lines.append("};")
    lines.append("")
    lines.append("constexpr NormRect IO_HOTSPOT_RECTS[IO_COUNT] = {")
    for iname, u0, v0, u1, v1 in IO_HOTSPOTS:
        lines.append(f"    {{{u0:.5f}f, {v0:.5f}f, {u1:.5f}f, {v1:.5f}f}}, // {iname}")
    lines.append("};")
    lines.append("")
    lines.append("} // namespace su200_ui")
    lines.append("")

    with open(out_path, "w", encoding="utf-8") as f:
        f.write("\n".join(lines))
    print(f"Exported {out_path} ({len(CONTROLS)} controls, {len(KNOBS)} knobs)")


if __name__ == "__main__":
    root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    export_cpp_header(os.path.join(root, "src", "layout_coords.h"))
