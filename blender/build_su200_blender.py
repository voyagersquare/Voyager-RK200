"""
Blender 4.0 Python script to build a photorealistic 3D Yamaha SU200 hardware model,
save blender/yamaha_su200.blend, and render all UI sprites & beauty shots using Cycles.

Run via:
  blender --background --python blender/build_su200_blender.py
"""

import math
import os
import sys
import bpy
import bmesh
from mathutils import Vector

SCRIPT_DIR = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(SCRIPT_DIR)
if SCRIPT_DIR not in sys.path:
    sys.path.insert(0, SCRIPT_DIR)

from su200_layout import (
    CHASSIS_W_MM, CHASSIS_D_MM, CHASSIS_H_MM,
    UI_RENDER_W, UI_RENDER_H,
    KNOB_FRAMES, KNOB_FRAME_SIZE,
    CONTROLS, KNOBS, LCD_BEZEL, LCD_SCREEN, RIBBON_TROUGH, RIBBON_STRIP,
    uv_to_mm,
)

MM = 0.001  # 1 mm = 0.001 Blender units (meters)
TEX_DIR = os.path.join(ROOT, "blender", "textures")
CAP_DIR = os.path.join(TEX_DIR, "caps")
ASSETS_DIR = os.path.join(ROOT, "assets")
RENDERS_DIR = os.path.join(ROOT, "renders")
BLEND_PATH = os.path.join(ROOT, "blender", "yamaha_su200.blend")

W = CHASSIS_W_MM * MM
D = CHASSIS_D_MM * MM
H = CHASSIS_H_MM * MM


def set_bsdf(bsdf, name, val):
    if name in bsdf.inputs:
        bsdf.inputs[name].default_value = val


def clear_scene():
    bpy.ops.wm.read_factory_settings(use_empty=True)


def setup_render(samples=36, res_x=UI_RENDER_W, res_y=UI_RENDER_H, transparent=False):
    scene = bpy.context.scene
    scene.render.engine = 'CYCLES'
    scene.cycles.device = 'CPU'
    scene.cycles.samples = samples
    scene.cycles.use_adaptive_sampling = True
    scene.cycles.adaptive_threshold = 0.025
    scene.cycles.use_denoising = False
    scene.cycles.max_bounces = 3
    scene.cycles.diffuse_bounces = 2
    scene.cycles.glossy_bounces = 2
    scene.cycles.transmission_bounces = 0
    scene.render.resolution_x = res_x
    scene.render.resolution_y = res_y
    scene.render.resolution_percentage = 100
    scene.render.film_transparent = transparent
    scene.render.image_settings.file_format = 'PNG'
    scene.render.image_settings.color_mode = 'RGBA' if transparent else 'RGB'
    try:
        scene.view_settings.view_transform = 'Standard'
        scene.view_settings.look = 'None'
        scene.view_settings.exposure = 0.05
    except Exception:
        pass


def load_image_cached(path, colorspace='sRGB'):
    name = os.path.basename(path)
    if name in bpy.data.images:
        img = bpy.data.images[name]
    else:
        img = bpy.data.images.load(path)
    try:
        img.colorspace_settings.name = colorspace
    except Exception:
        pass
    return img


def assign_planar_uv_top(mesh, u0, v0, u1, v1, x_min, x_max, y_min, y_max):
    """Map XY top face directly to normalized (u, v) image coordinates."""
    uv_layer = mesh.uv_layers.new(name="UVMap")
    for poly in mesh.polygons:
        for li in poly.loop_indices:
            vtx = mesh.vertices[mesh.loops[li].vertex_index].co
            tu = (vtx.x - x_min) / max(1e-9, (x_max - x_min))
            tv = 1.0 - (vtx.y - y_min) / max(1e-9, (y_max - y_min))
            u = u0 + tu * (u1 - u0)
            v = 1.0 - (v0 + tv * (v1 - v0))
            uv_layer.data[li].uv = (u, v)


def make_rounded_box(name, sx, sy, sz, radius=0.002, bevel_top=0.0008, segments=4):
    """Create a clean 3D rounded-corner box centered on X,Y with bottom at Z=0, top at Z=sz."""
    mesh = bpy.data.meshes.new(name)
    bm = bmesh.new()

    # Build 2D rounded rectangle profile
    r = min(radius, sx * 0.45, sy * 0.45)
    hw, hd = sx * 0.5, sy * 0.5
    pts = []
    corners = [
        (hw - r, hd - r, 0.0, math.pi * 0.5),
        (-hw + r, hd - r, math.pi * 0.5, math.pi),
        (-hw + r, -hd + r, math.pi, math.pi * 1.5),
        (hw - r, -hd + r, math.pi * 1.5, math.pi * 2.0),
    ]
    for cx, cy, a0, a1 in corners:
        for i in range(segments + 1):
            a = a0 + (a1 - a0) * (i / segments)
            pts.append((cx + math.cos(a) * r, cy + math.sin(a) * r))

    bot_verts = [bm.verts.new((px, py, 0.0)) for (px, py) in pts]
    top_verts = [bm.verts.new((px, py, sz)) for (px, py) in pts]

    n = len(pts)
    bm.faces.new(list(reversed(bot_verts)))
    bm.faces.new(top_verts)
    for i in range(n):
        j = (i + 1) % n
        bm.faces.new([bot_verts[i], bot_verts[j], top_verts[j], top_verts[i]])

    bm.normal_update()

    if bevel_top > 0.0:
        top_edges = [e for e in bm.edges if all(abs(v.co.z - sz) < 1e-6 for v in e.verts)]
        bmesh.ops.bevel(
            bm,
            geom=top_edges,
            offset=min(bevel_top, sz * 0.4),
            segments=3,
            profile=0.55,
            affect='EDGES',
            clamp_overlap=True,
        )

    bm.to_mesh(mesh)
    bm.free()
    for p in mesh.polygons:
        p.use_smooth = True

    obj = bpy.data.objects.new(name, mesh)
    bpy.context.collection.objects.link(obj)
    return obj


def make_chassis_material():
    mat = bpy.data.materials.new("SU200_SilverChassis")
    mat.use_nodes = True
    nt = mat.node_tree
    nt.nodes.clear()

    out = nt.nodes.new("ShaderNodeOutputMaterial")
    bsdf = nt.nodes.new("ShaderNodeBsdfPrincipled")
    tex_col = nt.nodes.new("ShaderNodeTexImage")
    tex_col.image = load_image_cached(os.path.join(TEX_DIR, "panel_albedo.png"), 'sRGB')
    tex_rgh = nt.nodes.new("ShaderNodeTexImage")
    tex_rgh.image = load_image_cached(os.path.join(TEX_DIR, "panel_roughness.png"), 'Non-Color')

    map_r = nt.nodes.new("ShaderNodeMapRange")
    map_r.inputs['From Min'].default_value = 0.0
    map_r.inputs['From Max'].default_value = 1.0
    map_r.inputs['To Min'].default_value = 0.24
    map_r.inputs['To Max'].default_value = 0.56

    set_bsdf(bsdf, "Metallic", 0.16)
    set_bsdf(bsdf, "Specular IOR Level", 0.35)
    set_bsdf(bsdf, "Coat Weight", 0.04)
    set_bsdf(bsdf, "Coat Roughness", 0.35)

    nt.links.new(tex_col.outputs["Color"], bsdf.inputs["Base Color"])
    nt.links.new(tex_rgh.outputs["Color"], map_r.inputs["Value"])
    nt.links.new(map_r.outputs["Result"], bsdf.inputs["Roughness"])
    nt.links.new(bsdf.outputs["BSDF"], out.inputs["Surface"])
    return mat


def make_silver_trim_material(name="SU200_SilverTrim", color=(0.64, 0.67, 0.71, 1.0), rough=0.38, metallic=0.22):
    mat = bpy.data.materials.new(name)
    mat.use_nodes = True
    bsdf = mat.node_tree.nodes.get("Principled BSDF")
    set_bsdf(bsdf, "Base Color", color)
    set_bsdf(bsdf, "Metallic", metallic)
    set_bsdf(bsdf, "Roughness", rough)
    set_bsdf(bsdf, "Coat Weight", 0.05)
    return mat


def make_dark_recess_material():
    mat = bpy.data.materials.new("SU200_DarkRecess")
    mat.use_nodes = True
    bsdf = mat.node_tree.nodes.get("Principled BSDF")
    set_bsdf(bsdf, "Base Color", (0.025, 0.028, 0.033, 1.0))
    set_bsdf(bsdf, "Roughness", 0.60)
    return mat


def make_ribbon_material():
    mat = bpy.data.materials.new("SU200_RibbonStrip")
    mat.use_nodes = True
    bsdf = mat.node_tree.nodes.get("Principled BSDF")
    set_bsdf(bsdf, "Base Color", (0.045, 0.052, 0.062, 1.0))
    set_bsdf(bsdf, "Metallic", 0.05)
    set_bsdf(bsdf, "Roughness", 0.36)
    set_bsdf(bsdf, "Specular IOR Level", 0.30)
    set_bsdf(bsdf, "Coat Weight", 0.12)
    set_bsdf(bsdf, "Coat Roughness", 0.28)
    return mat


def make_lcd_bezel_material():
    mat = bpy.data.materials.new("SU200_LCDBezel")
    mat.use_nodes = True
    nt = mat.node_tree
    nt.nodes.clear()
    out = nt.nodes.new("ShaderNodeOutputMaterial")
    bsdf = nt.nodes.new("ShaderNodeBsdfPrincipled")
    tex = nt.nodes.new("ShaderNodeTexImage")
    tex.image = load_image_cached(os.path.join(TEX_DIR, "lcd_bezel.png"), 'sRGB')

    set_bsdf(bsdf, "Roughness", 0.30)
    set_bsdf(bsdf, "Metallic", 0.0)
    set_bsdf(bsdf, "Specular IOR Level", 0.25)
    set_bsdf(bsdf, "Coat Weight", 0.10)
    set_bsdf(bsdf, "Coat Roughness", 0.22)

    nt.links.new(tex.outputs["Color"], bsdf.inputs["Base Color"])
    nt.links.new(bsdf.outputs["BSDF"], out.inputs["Surface"])
    return mat


def make_cap_material(ctrl):
    """Create a tactile backlit silicone/plastic material for a button or pad,
    with an easily toggled emission node for lit/unlit Cycles passes."""
    mat = bpy.data.materials.new(f"Mat_{ctrl.id}")
    mat.use_nodes = True
    nt = mat.node_tree
    nt.nodes.clear()

    out = nt.nodes.new("ShaderNodeOutputMaterial")
    bsdf = nt.nodes.new("ShaderNodeBsdfPrincipled")
    tex = nt.nodes.new("ShaderNodeTexImage")
    tex.image = load_image_cached(os.path.join(CAP_DIR, f"{ctrl.id}.png"), 'sRGB')

    # Emission color multiplies the cap texture by the LED glow tint so black printed legends stay crisp & dark!
    mix_em = nt.nodes.new("ShaderNodeMix")
    mix_em.data_type = 'RGBA'
    mix_em.blend_type = 'MULTIPLY'
    mix_em.inputs['Factor'].default_value = 1.0
    mix_em.inputs['B'].default_value = (ctrl.lit_color[0], ctrl.lit_color[1], ctrl.lit_color[2], 1.0)
    mix_em.name = "LED_Tint"

    is_rubber = ctrl.kind in ("pad", "audio_in", "btn_fx", "btn_bank", "btn_scratch", "btn_resmpl", "btn_red")
    set_bsdf(bsdf, "Roughness", 0.42 if is_rubber else 0.36)
    set_bsdf(bsdf, "Metallic", 0.0)
    set_bsdf(bsdf, "Specular IOR Level", 0.32)
    set_bsdf(bsdf, "Coat Weight", 0.05)
    set_bsdf(bsdf, "Emission Strength", 0.0)

    nt.links.new(tex.outputs["Color"], bsdf.inputs["Base Color"])
    nt.links.new(tex.outputs["Color"], mix_em.inputs["A"])
    if "Emission Color" in bsdf.inputs:
        nt.links.new(mix_em.outputs["Result"], bsdf.inputs["Emission Color"])
    nt.links.new(bsdf.outputs["BSDF"], out.inputs["Surface"])
    return mat


def build_chassis():
    """Build the 3D molded Yamaha SU200 silver chassis with sculpted recesses & details."""
    chassis_mat = make_chassis_material()
    trim_mat = make_silver_trim_material("SU200_SilverTrim", (0.76, 0.79, 0.82, 1.0), rough=0.30, metallic=0.34)
    groove_mat = make_silver_trim_material("SU200_Groove", (0.60, 0.63, 0.67, 1.0), rough=0.40, metallic=0.28)
    dark_mat = make_dark_recess_material()

    # Main chassis body (Z: 0 .. H)
    body = make_rounded_box("SU200_Chassis", W, D, H, radius=4.8 * MM, bevel_top=1.6 * MM, segments=6)
    assign_planar_uv_top(body.data, 0.0, 0.0, 1.0, 1.0, -W * 0.5, W * 0.5, -D * 0.5, D * 0.5)
    body.data.materials.append(chassis_mat)

    # Lower-side dark rubber base rim (visible in 3/4 view)
    base_rim = make_rounded_box("SU200_BaseRim", W * 0.985, D * 0.985, 6.0 * MM, radius=4.5 * MM, bevel_top=0.5 * MM, segments=5)
    base_rim.location = (0.0, 0.0, -4.5 * MM)
    base_rim.data.materials.append(dark_mat)

    # Sculpted horizontal seam groove across left (u=0.005..0.460) and right (u=0.785..0.995) at v=0.506
    for name, u0, u1 in [("Seam_Left", 0.006, 0.459), ("Seam_Right", 0.786, 0.994)]:
        x0, y0 = uv_to_mm(u0, 0.500)
        x1, y1 = uv_to_mm(u1, 0.520)
        sx = abs(x1 - x0) * MM
        sy = abs(y1 - y0) * MM
        seam = make_rounded_box(name, sx, sy, 0.8 * MM, radius=0.4 * MM, bevel_top=0.3 * MM, segments=2)
        seam.location = ((x0 + x1) * 0.5 * MM, (y0 + y1) * 0.5 * MM, H - 0.35 * MM)
        seam.data.materials.append(groove_mat)

    # 3 Molded vertical decorative ribs on left deck (u=0.178, 0.255, 0.330; v=0.476..0.544)
    for idx, ru in enumerate((0.178, 0.255, 0.330)):
        rx, ry0 = uv_to_mm(ru, 0.476)
        _, ry1 = uv_to_mm(ru, 0.544)
        rib = make_rounded_box(f"DeckRib_{idx}", 1.5 * MM, abs(ry0 - ry1) * MM, 1.3 * MM, radius=0.6 * MM, bevel_top=0.45 * MM, segments=3)
        rib.location = (rx * MM, (ry0 + ry1) * 0.5 * MM, H - 0.1 * MM)
        rib.data.materials.append(trim_mat)

    # Recessed Center Effects Bay outer sculpted frame (u=0.461..0.785, v=0.440..0.598)
    # Build 4 raised perimeter bezel rails around the stippled bay so the UV panel texture shines inside cleanly!
    bay_u0, bay_v0, bay_u1, bay_v1 = 0.461, 0.442, 0.785, 0.596
    rail_t = 1.6 * MM
    bx0, by_top = uv_to_mm(bay_u0, bay_v0)
    bx1, by_bot = uv_to_mm(bay_u1, bay_v1)
    bw_m = (bx1 - bx0) * MM
    bh_m = (by_top - by_bot) * MM
    bcx = (bx0 + bx1) * 0.5 * MM
    bcy = (by_top + by_bot) * 0.5 * MM

    for rname, rx, ry, rsx, rsy in [
        ("BayRail_Top",   bcx, by_top * MM, bw_m, rail_t),
        ("BayRail_Bot",   bcx, by_bot * MM, bw_m, rail_t),
        ("BayRail_Left",  bx0 * MM, bcy, rail_t, bh_m),
        ("BayRail_Right", bx1 * MM, bcy, rail_t, bh_m),
    ]:
        rail = make_rounded_box(rname, rsx, rsy, 1.1 * MM, radius=0.5 * MM, bevel_top=0.4 * MM, segments=2)
        rail.location = (rx, ry, H - 0.15 * MM)
        rail.data.materials.append(groove_mat)

    # Two sculpted shoulder tabs above the effects bay (under Knobs 1 and 2)
    for idx, tu in enumerate((0.623, 0.733)):
        tx, ty = uv_to_mm(tu, 0.422)
        tab = make_rounded_box(f"BayTab_{idx}", 14.0 * MM, 8.0 * MM, 0.9 * MM, radius=1.5 * MM, bevel_top=0.35 * MM, segments=3)
        tab.location = (tx * MM, ty * MM, H - 0.1 * MM)
        tab.data.materials.append(groove_mat)

    # Tall sculpted recess well around DELETE / EXTRACT
    dx, dy = uv_to_mm(0.698, 0.728)
    dwell = make_rounded_box("DeleteWell_Frame", 18.5 * MM, 23.0 * MM, 0.7 * MM, radius=1.6 * MM, bevel_top=0.3 * MM, segments=3)
    dwell.location = (dx * MM, dy * MM, H - 0.15 * MM)
    dwell.data.materials.append(groove_mat)

    # Sculpted crescent depression pad under SCRATCH
    sx, sy = uv_to_mm(0.884, 0.594)
    scup = make_rounded_box("ScratchCup", 22.0 * MM, 17.0 * MM, 0.6 * MM, radius=4.5 * MM, bevel_top=0.25 * MM, segments=4)
    scup.location = (sx * MM, sy * MM, H - 0.18 * MM)
    scup.data.materials.append(groove_mat)

    # --- LCD Bezel ---
    lu0, lv0, lu1, lv1 = LCD_BEZEL
    lx0, ly_top = uv_to_mm(lu0, lv0)
    lx1, ly_bot = uv_to_mm(lu1, lv1)
    lw = (lx1 - lx0) * MM
    lh = (ly_top - ly_bot) * MM
    lcd_bezel = make_rounded_box("SU200_LCDBezel", lw, lh, 1.4 * MM, radius=2.4 * MM, bevel_top=0.6 * MM, segments=5)
    lcd_bezel.location = ((lx0 + lx1) * 0.5 * MM, (ly_top + ly_bot) * 0.5 * MM, H - 0.25 * MM)
    assign_planar_uv_top(lcd_bezel.data, 0.0, 0.0, 1.0, 1.0, -lw * 0.5, lw * 0.5, -lh * 0.5, lh * 0.5)
    lcd_bezel.data.materials.append(make_lcd_bezel_material())

    # --- Ribbon Controller Trough + Touch Strip ---
    tu0, tv0, tu1, tv1 = RIBBON_TROUGH
    tx0, ty_top = uv_to_mm(tu0, tv0)
    tx1, ty_bot = uv_to_mm(tu1, tv1)
    trough = make_rounded_box("Ribbon_Trough", (tx1 - tx0) * MM, (ty_top - ty_bot) * MM, 1.0 * MM, radius=2.6 * MM, bevel_top=0.45 * MM, segments=4)
    trough.location = ((tx0 + tx1) * 0.5 * MM, (ty_top + ty_bot) * 0.5 * MM, H - 0.2 * MM)
    trough.data.materials.append(groove_mat)

    ru0, rv0, ru1, rv1 = RIBBON_STRIP
    rx0, ry_top = uv_to_mm(ru0, rv0)
    rx1, ry_bot = uv_to_mm(ru1, rv1)
    ribbon = make_rounded_box("Ribbon_Strip", (rx1 - rx0) * MM, (ry_top - ry_bot) * MM, 1.8 * MM, radius=1.8 * MM, bevel_top=0.55 * MM, segments=4)
    ribbon.location = ((rx0 + rx1) * 0.5 * MM, (ry_top + ry_bot) * 0.5 * MM, H - 0.1 * MM)
    ribbon.data.materials.append(make_ribbon_material())

    # --- Subtle circular mounting wells under the 3 rotary knobs ---
    for kname, _, ku, kv, kru in KNOBS:
        kx, ky = uv_to_mm(ku, kv)
        bpy.ops.mesh.primitive_cylinder_add(
            vertices=48,
            radius=(kru * CHASSIS_W_MM * 0.92) * MM,
            depth=0.9 * MM,
            location=(kx * MM, ky * MM, H + 0.15 * MM),
        )
        well = bpy.context.active_object
        well.name = f"{kname}_Well"
        well.data.materials.append(dark_mat)

    # --- Rear-Panel 3D Connectors (visible in 3/4 beauty render!) ---
    rear_y = D * 0.5 + 0.5 * MM
    jack_z = H * 0.50
    metal_jack = make_silver_trim_material("SU200_ChromeJack", (0.85, 0.87, 0.90, 1.0), rough=0.18, metallic=0.92)
    for jname, ju, jr in [
        ("Jack_Phones", 0.095, 3.2 * MM),
        ("Jack_Mic",    0.165, 4.2 * MM),
        ("Jack_LineL",  0.236, 4.0 * MM),
        ("Jack_LineR",  0.308, 4.0 * MM),
        ("Jack_OutL",   0.380, 4.0 * MM),
        ("Jack_OutR",   0.453, 4.0 * MM),
        ("Jack_MidiIn", 0.728, 7.2 * MM),
        ("Jack_DCIn",   0.812, 4.0 * MM),
    ]:
        jx, _ = uv_to_mm(ju, 0.0)
        bpy.ops.mesh.primitive_cylinder_add(
            vertices=24, radius=jr, depth=4.0 * MM,
            location=(jx * MM, rear_y, jack_z),
            rotation=(math.pi * 0.5, 0.0, 0.0),
        )
        jk = bpy.context.active_object
        jk.name = jname
        jk.data.materials.append(dark_mat if "Midi" in jname or "DC" in jname else metal_jack)

    # SmartMedia 3.3V Card Slot
    cx_sm, _ = uv_to_mm(0.586, 0.0)
    sm_slot = make_rounded_box("Slot_SmartMedia", 38.0 * MM, 3.0 * MM, 3.5 * MM, radius=0.5 * MM, bevel_top=0.2 * MM, segments=2)
    sm_slot.location = (cx_sm * MM, rear_y - 1.5 * MM, jack_z - 1.5 * MM)
    sm_slot.data.materials.append(dark_mat)

    # Power button on rear right
    px_sw, _ = uv_to_mm(0.890, 0.0)
    pwr = make_rounded_box("Switch_Power", 8.0 * MM, 6.0 * MM, 8.0 * MM, radius=1.0 * MM, bevel_top=0.3 * MM, segments=2)
    pwr.location = (px_sw * MM, rear_y + 1.5 * MM, jack_z - 4.0 * MM)
    pwr.data.materials.append(dark_mat)


def build_buttons_and_pads():
    """Build every 3D button and silicone pad with recessed dark socket bezel."""
    socket_mat = make_dark_recess_material()
    ctrl_objects = []

    for ctrl in CONTROLS:
        cx_mm, cy_mm = uv_to_mm(ctrl.cx, ctrl.cy)
        bw = ctrl.w * CHASSIS_W_MM * MM
        bd = ctrl.h * CHASSIS_D_MM * MM
        bh = ctrl.z_height_mm * MM

        is_pill = ctrl.kind in ("btn_pill", "btn_pill_dk")
        is_pad = ctrl.kind in ("pad", "audio_in")
        corner_r = (bd * 0.46) if is_pill else (2.4 * MM if is_pad else 1.5 * MM)
        bevel_t = 0.85 * MM if is_pad else 0.55 * MM

        # Dark recessed bezel socket slightly wider than the cap
        sock = make_rounded_box(
            f"Socket_{ctrl.id}",
            bw + 1.3 * MM, bd + 1.3 * MM, 0.9 * MM,
            radius=corner_r + 0.4 * MM, bevel_top=0.2 * MM, segments=4
        )
        sock.location = (cx_mm * MM, cy_mm * MM, H - 0.25 * MM)
        sock.data.materials.append(socket_mat)

        # Actual 3D movable cap
        cap = make_rounded_box(
            f"Cap_{ctrl.id}",
            bw, bd, bh,
            radius=corner_r, bevel_top=bevel_t, segments=5
        )
        base_z = H + 0.1 * MM
        cap.location = (cx_mm * MM, cy_mm * MM, base_z)
        assign_planar_uv_top(cap.data, 0.0, 0.0, 1.0, 1.0, -bw * 0.5, bw * 0.5, -bd * 0.5, bd * 0.5)
        mat = make_cap_material(ctrl)
        cap.data.materials.append(mat)
        ctrl_objects.append((ctrl, cap, mat, base_z))

    return ctrl_objects


def build_single_knob_mesh(name, radius_mm=9.6, height_mm=14.5, flutes=20):
    """Build an authentic 3D Yamaha fluted rotary knob with white pointer notch."""
    r_bot = radius_mm * MM
    r_top = radius_mm * 0.80 * MM
    h = height_mm * MM

    mesh = bpy.data.meshes.new(name + "_Mesh")
    bm = bmesh.new()

    n_seg = flutes * 4
    rings = [
        (0.0,      r_bot,        0.045),
        (h * 0.12, r_bot * 0.99, 0.055),
        (h * 0.86, r_top * 1.04, 0.055),
        (h * 0.94, r_top * 0.96, 0.015),
        (h,        r_top * 0.86, 0.0),
    ]

    ring_verts = []
    for rz, rr, amp in rings:
        rv = []
        for i in range(n_seg):
            a = 2.0 * math.pi * i / n_seg
            wave = math.cos(a * flutes) * amp
            rad = rr * (1.0 + wave)
            rv.append(bm.verts.new((math.cos(a) * rad, math.sin(a) * rad, rz)))
        ring_verts.append(rv)

    for ri in range(len(ring_verts) - 1):
        r0 = ring_verts[ri]
        r1 = ring_verts[ri + 1]
        for i in range(n_seg):
            j = (i + 1) % n_seg
            bm.faces.new([r0[i], r0[j], r1[j], r1[i]])

    bm.faces.new(list(reversed(ring_verts[0])))
    bm.faces.new(ring_verts[-1])
    bm.normal_update()
    bm.to_mesh(mesh)
    bm.free()

    for p in mesh.polygons:
        p.use_smooth = True

    knob_obj = bpy.data.objects.new(name, mesh)
    bpy.context.collection.objects.link(knob_obj)

    # Dark charcoal fluted rubber/metal material (authentic Yamaha black-charcoal rubber!)
    kmat = bpy.data.materials.new(name + "_Mat")
    kmat.use_nodes = True
    bsdf = kmat.node_tree.nodes.get("Principled BSDF")
    set_bsdf(bsdf, "Base Color", (0.032, 0.036, 0.044, 1.0))
    set_bsdf(bsdf, "Metallic", 0.12)
    set_bsdf(bsdf, "Roughness", 0.44)
    set_bsdf(bsdf, "Specular IOR Level", 0.35)
    set_bsdf(bsdf, "Coat Weight", 0.05)
    knob_obj.data.materials.append(kmat)

    # Recessed metallic inner top dish
    bpy.ops.mesh.primitive_cylinder_add(
        vertices=36, radius=r_top * 0.72, depth=0.6 * MM,
        location=(0.0, 0.0, h - 0.1 * MM),
    )
    cap_disc = bpy.context.active_object
    cap_disc.name = name + "_CapDisc"
    cap_disc.parent = knob_obj
    cmat = bpy.data.materials.new(name + "_CapMat")
    cmat.use_nodes = True
    cbsdf = cmat.node_tree.nodes.get("Principled BSDF")
    set_bsdf(cbsdf, "Base Color", (0.065, 0.075, 0.090, 1.0))
    set_bsdf(cbsdf, "Metallic", 0.35)
    set_bsdf(cbsdf, "Roughness", 0.36)
    cap_disc.data.materials.append(cmat)

    # Bright white pointer indicator notch (pointing +Y at 0 rad = 12 o'clock)
    ind = make_rounded_box(name + "_Indicator", 1.7 * MM, r_top * 0.82, 1.0 * MM, radius=0.5 * MM, bevel_top=0.25 * MM, segments=2)
    ind.location = (0.0, r_top * 0.42, h - 0.25 * MM)
    ind.parent = knob_obj
    wmat = bpy.data.materials.new(name + "_WhiteMat")
    wmat.use_nodes = True
    wbsdf = wmat.node_tree.nodes.get("Principled BSDF")
    set_bsdf(wbsdf, "Base Color", (0.95, 0.96, 0.98, 1.0))
    set_bsdf(wbsdf, "Roughness", 0.25)
    if "Emission Color" in wbsdf.inputs:
        wbsdf.inputs["Emission Color"].default_value = (0.95, 0.96, 0.98, 1.0)
        wbsdf.inputs["Emission Strength"].default_value = 0.20
    ind.data.materials.append(wmat)

    return knob_obj


def build_panel_knobs():
    knobs = []
    default_angles_deg = [135.0, 35.0, -35.0]  # matching photo positions for beauty render
    for idx, (kname, _, ku, kv, kru) in enumerate(KNOBS):
        kx, ky = uv_to_mm(ku, kv)
        kobj = build_single_knob_mesh(kname, radius_mm=kru * CHASSIS_W_MM * 0.96, height_mm=14.0)
        kobj.location = (kx * MM, ky * MM, H + 0.4 * MM)
        kobj.rotation_euler = (0.0, 0.0, math.radians(-default_angles_deg[idx]))
        knobs.append(kobj)
    return knobs


def set_knob_hierarchy_visible(knob_obj, visible):
    knob_obj.hide_render = not visible
    knob_obj.hide_viewport = not visible
    for ch in knob_obj.children:
        ch.hide_render = not visible
        ch.hide_viewport = not visible


def setup_studio_lighting():
    scene = bpy.context.scene
    world = bpy.data.worlds.new("StudioWorld")
    scene.world = world
    world.use_nodes = True
    bg = world.node_tree.nodes.get("Background")
    if bg:
        bg.inputs[0].default_value = (0.55, 0.58, 0.62, 1.0)
        bg.inputs[1].default_value = 0.22

    # Physically calibrated tabletop studio lighting (zero overexposure, crisp bevel shading!)
    def add_area(name, loc, rot_deg, energy, size_x, size_y, color=(1.0, 1.0, 1.0)):
        ldata = bpy.data.lights.new(name, type='AREA')
        ldata.energy = energy
        ldata.shape = 'RECTANGLE'
        ldata.size = size_x
        ldata.size_y = size_y
        ldata.color = color
        lobj = bpy.data.objects.new(name, ldata)
        lobj.location = loc
        lobj.rotation_euler = tuple(math.radians(a) for a in rot_deg)
        bpy.context.collection.objects.link(lobj)
        return lobj

    add_area("KeyLight",  (-0.46,  0.38, 0.62), (34.0, -38.0, 0.0),  1.85, 0.42, 0.36, (1.0, 0.99, 0.98))
    add_area("FillLight", ( 0.48, -0.36, 0.58), (-32.0, 40.0, 0.0),  0.95, 0.48, 0.38, (0.94, 0.97, 1.0))
    add_area("RimLight",  ( 0.00,  0.50, 0.36), (56.0,  0.0,  0.0),  0.80, 0.46, 0.18, (1.0, 1.0, 1.0))


def create_ortho_camera():
    cdata = bpy.data.cameras.new("OrthoUI_Cam")
    cdata.type = 'ORTHO'
    cdata.ortho_scale = W  # Exact width of 257 mm chassis -> 1400x1144 matches 257:210!
    cdata.clip_start = 0.01
    cdata.clip_end = 5.0
    cobj = bpy.data.objects.new("OrthoUI_Cam", cdata)
    cobj.location = (0.0, 0.0, 0.65)
    cobj.rotation_euler = (0.0, 0.0, 0.0)
    bpy.context.collection.objects.link(cobj)
    return cobj


def create_beauty_camera():
    cdata = bpy.data.cameras.new("Beauty_Cam")
    cdata.type = 'PERSP'
    cdata.lens = 46.0
    cobj = bpy.data.objects.new("Beauty_Cam", cdata)
    cobj.location = (0.195, -0.355, 0.300)
    direction = Vector((0.0, -0.005, H * 0.45)) - cobj.location
    cobj.rotation_euler = direction.to_track_quat('-Z', 'Y').to_euler()
    bpy.context.collection.objects.link(cobj)
    return cobj


def set_all_controls_lit(ctrl_objects, lit_strength):
    for ctrl, cap, mat, base_z in ctrl_objects:
        bsdf = mat.node_tree.nodes.get("Principled BSDF")
        if not bsdf:
            continue
        if lit_strength > 0.0:
            s = lit_strength
            if ctrl.kind in ("btn_dark", "btn_pill_dk"):
                s = lit_strength * 0.45
            elif ctrl.kind == "btn_red":
                s = lit_strength * 1.35
            set_bsdf(bsdf, "Emission Strength", s)
        else:
            set_bsdf(bsdf, "Emission Strength", 0.0)


def set_all_controls_pressed(ctrl_objects, pressed):
    for ctrl, cap, mat, base_z in ctrl_objects:
        cap.location.z = base_z - (1.8 * MM if pressed else 0.0)


def render_knob_sprite_sheet():
    """Render a 64-frame horizontal sprite sheet of the 3D fluted rotary knob rotating -135..+135 deg."""
    from PIL import Image
    tmp_dir = os.path.join(ASSETS_DIR, "_knob_frames")
    os.makedirs(tmp_dir, exist_ok=True)

    scene = bpy.context.scene
    hidden_state = {}
    for obj in bpy.data.objects:
        if obj.type not in ('LIGHT',):
            hidden_state[obj.name] = obj.hide_render
            obj.hide_render = True

    solo_knob = build_single_knob_mesh("SoloKnob_Render", radius_mm=9.8, height_mm=14.0)
    solo_knob.location = (0.0, 0.0, 0.0)

    cdata = bpy.data.cameras.new("Knob_Cam")
    cdata.type = 'ORTHO'
    cdata.ortho_scale = 23.0 * MM
    cobj = bpy.data.objects.new("Knob_Cam", cdata)
    cobj.location = (0.0, 0.0, 0.25)
    cobj.rotation_euler = (0.0, 0.0, 0.0)
    bpy.context.collection.objects.link(cobj)
    scene.camera = cobj

    setup_render(samples=14, res_x=KNOB_FRAME_SIZE, res_y=KNOB_FRAME_SIZE, transparent=True)

    strip = Image.new("RGBA", (KNOB_FRAMES * KNOB_FRAME_SIZE, KNOB_FRAME_SIZE), (0, 0, 0, 0))
    for i in range(KNOB_FRAMES):
        t = i / (KNOB_FRAMES - 1)
        deg = -135.0 + 270.0 * t
        solo_knob.rotation_euler = (0.0, 0.0, math.radians(-deg))
        fpath = os.path.join(tmp_dir, f"k_{i:02d}.png")
        scene.render.filepath = fpath
        bpy.ops.render.render(write_still=True)
        fr = Image.open(fpath).convert("RGBA")
        strip.paste(fr, (i * KNOB_FRAME_SIZE, 0))

    strip_path = os.path.join(ASSETS_DIR, "knob_strip.png")
    strip.save(strip_path)
    print(f"Saved 3D knob sprite sheet: {strip_path} ({strip.size})")

    for ch in list(solo_knob.children):
        bpy.data.objects.remove(ch, do_unlink=True)
    bpy.data.objects.remove(solo_knob, do_unlink=True)
    bpy.data.objects.remove(cobj, do_unlink=True)
    for name, was_hidden in hidden_state.items():
        if name in bpy.data.objects:
            bpy.data.objects[name].hide_render = was_hidden
    for f in os.listdir(tmp_dir):
        os.remove(os.path.join(tmp_dir, f))
    os.rmdir(tmp_dir)


def main():
    os.makedirs(ASSETS_DIR, exist_ok=True)
    os.makedirs(RENDERS_DIR, exist_ok=True)

    clear_scene()
    setup_studio_lighting()
    build_chassis()
    ctrl_objects = build_buttons_and_pads()
    panel_knobs = build_panel_knobs()

    ortho_cam = create_ortho_camera()
    beauty_cam = create_beauty_camera()
    scene = bpy.context.scene

    # 1. Save complete .blend file with all knobs visible and beauty camera active
    scene.camera = beauty_cam
    demo_lit = {"bank_a", "loop_tr_play", "scratch", "pad_1", "pad_2", "pad_3", "pad_4", "pad_6", "pad_8", "fx_filter"}
    for ctrl, cap, mat, base_z in ctrl_objects:
        bsdf = mat.node_tree.nodes.get("Principled BSDF")
        if bsdf:
            set_bsdf(bsdf, "Emission Strength", 0.85 if ctrl.id in demo_lit else 0.0)

    bpy.ops.wm.save_as_mainfile(filepath=BLEND_PATH)
    print(f"Saved Blender 4.0 scene: {BLEND_PATH}")

    # 2. Render 3/4 studio beauty shot!
    bpy.ops.mesh.primitive_plane_add(size=2.0, location=(0.0, 0.0, -5.0 * MM))
    floor = bpy.context.active_object
    floor.name = "StudioFloor"
    fmat = bpy.data.materials.new("StudioFloor_Mat")
    fmat.use_nodes = True
    set_bsdf(fmat.node_tree.nodes.get("Principled BSDF"), "Base Color", (0.78, 0.80, 0.84, 1.0))
    set_bsdf(fmat.node_tree.nodes.get("Principled BSDF"), "Roughness", 0.72)
    floor.data.materials.append(fmat)

    setup_render(samples=24, res_x=1400, res_y=980, transparent=False)
    scene.camera = beauty_cam
    scene.render.filepath = os.path.join(RENDERS_DIR, "su200_3d_beauty.png")
    bpy.ops.render.render(write_still=True)
    print("Rendered renders/su200_3d_beauty.png")
    bpy.data.objects.remove(floor, do_unlink=True)

    # 3. Render Orthographic UI layers (hide the 3 panel knobs so 64-frame dynamic knobs composite cleanly!)
    for kobj in panel_knobs:
        set_knob_hierarchy_visible(kobj, False)

    scene.camera = ortho_cam
    setup_render(samples=20, res_x=UI_RENDER_W, res_y=UI_RENDER_H, transparent=False)

    # 3a. Base unlit panel
    set_all_controls_lit(ctrl_objects, 0.0)
    set_all_controls_pressed(ctrl_objects, False)
    scene.render.filepath = os.path.join(ASSETS_DIR, "ui_base.png")
    bpy.ops.render.render(write_still=True)
    print("Rendered assets/ui_base.png")

    # 3b. Lit LED pass (all backlit pads & buttons illuminated!)
    set_all_controls_lit(ctrl_objects, 0.95)
    set_all_controls_pressed(ctrl_objects, False)
    scene.render.filepath = os.path.join(ASSETS_DIR, "ui_lit.png")
    bpy.ops.render.render(write_still=True)
    print("Rendered assets/ui_lit.png")

    # 3c. Pressed + Lit physical depressed pass
    set_all_controls_lit(ctrl_objects, 0.72)
    set_all_controls_pressed(ctrl_objects, True)
    scene.render.filepath = os.path.join(ASSETS_DIR, "ui_pressed.png")
    bpy.ops.render.render(write_still=True)
    print("Rendered assets/ui_pressed.png")

    for kobj in panel_knobs:
        set_knob_hierarchy_visible(kobj, True)
    set_all_controls_pressed(ctrl_objects, False)

    # 4. Render 64-frame 3D rotating knob sprite sheet
    if not os.environ.get("SKIP_KNOBS"):
        render_knob_sprite_sheet()
    print("ALL BLENDER 3D ASSETS COMPLETE!")


if __name__ == "__main__":
    main()
