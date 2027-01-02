#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Builds web/assets/deluge.glb and web/assets/faceplate.webp with Blender (pip install bpy==5.3.1 pillow).

Only needed to change the model. Coordinates are the panel space of shared/layout.js, in metres: the tops of the
pads and buttons are at z = 0 and the tops of the knobs at 14 mm, which touch.js and encoder.js rely on.

    python tools/build_panel.py [--preview preview.png]
"""
import json
import math
import subprocess
import sys
from pathlib import Path

import bpy  # has to come first, it provides bmesh
import bmesh  # isort: skip
import numpy as np
from PIL import Image

ROOT = Path(__file__).resolve().parent.parent
ASSETS = ROOT / "web" / "assets"
L = json.loads(
    subprocess.check_output(
        [
            "node",
            "--input-type=module",
            "-e",
            """
import * as L from "./shared/layout.js";
const pads = [];
for (let x = 0; x < L.COLS; x++) for (let y = 0; y < L.ROWS; y++) pads.push(L.padCentre(x, y));
console.log(JSON.stringify({ ...L, pads }));
""",
        ],
        cwd=ROOT,
    )
)

PLATE = -0.0025  # the pads and buttons stand out of the plate by this much
KNOB_TOP = 0.014
BODY_BOTTOM = KNOB_TOP - 0.046
W, H, PX = L["PANEL_W"], L["PANEL_H"], L["M_PER_PX"]


def new_object(name, bm, shade=None, smooth_angle=None):
    """Mesh object from a bmesh. shade(co, normal) -> brightness, stored as vertex colour."""
    bm.normal_update()
    mesh = bpy.data.meshes.new(name)
    bm.to_mesh(mesh)
    bm.free()
    obj = bpy.data.objects.new(name, mesh)
    bpy.context.collection.objects.link(obj)
    if smooth_angle is not None:
        mesh.shade_smooth()
        mesh.set_sharp_from_angle(angle=math.radians(smooth_angle))
    if shade:
        col = mesh.color_attributes.new("Color", "FLOAT_COLOR", "POINT")
        for i, v in enumerate(mesh.vertices):
            b = shade(v.co, v.normal)
            col.data[i].color = (b, b, b, 1)
    return obj


def loft(rings, cap_bottom=False):
    """Skin a stack of equally long point rings and close the top."""
    bm = bmesh.new()
    vs = [[bm.verts.new(p) for p in ring] for ring in rings]
    n = len(vs[0])
    for a, b in zip(vs, vs[1:]):
        for i in range(n):
            bm.faces.new((a[i], a[(i + 1) % n], b[(i + 1) % n], b[i]))
    bm.faces.new(vs[-1])
    if cap_bottom:
        bm.faces.new(reversed(vs[0]))
    return bm


def rounded_rect(w, h, r, z, steps):
    out = []
    for cx, cy, a0 in ((w / 2 - r, h / 2 - r, 0), (r - w / 2, h / 2 - r, 90), (r - w / 2, r - h / 2, 180), (w / 2 - r, r - h / 2, 270)):
        for i in range(steps + 1):
            a = math.radians(a0 + 90 * i / steps)
            out.append((cx + r * math.cos(a), cy + r * math.sin(a), z))
    return out


def circle(r, z, n):
    return [(r * math.cos(2 * math.pi * i / n), r * math.sin(2 * math.pi * i / n), z) for i in range(n)]


def build_pad():
    s, r = L["PAD_SIZE"], 10 * PX
    rings = [rounded_rect(s - 2 * i, s - 2 * i, max(r - i, 0.0004), z, 3)
             for i, z in ((0, PLATE), (0, -0.0011), (0.0004, -0.0004), (0.0012, -0.0001), (0.003, 0.0))]
    # Lit from inside: bright on top, falling off over the edge.
    tone = {PLATE: 0.3, -0.0011: 0.5, -0.0004: 0.72, -0.0001: 0.9, 0.0: 1.0}
    return new_object("pad", loft(rings), lambda co, n: tone[min(tone, key=lambda z: abs(z - co.z))], 60)


def build_button():
    r = L["BUTTON_R"] * 0.92
    rings = [circle(r, PLATE, 20), circle(r, -0.0008, 20), circle(r - 0.0003, -0.0002, 20), circle(r - 0.0009, 0, 20)]
    return new_object("button", loft(rings), lambda co, n: 0.42 if co.z < -0.002 else 0.62 if co.z < -0.0005 else 0.85 if co.z < -0.0001 else 1, 60)


def build_knob():
    flutes, n = 24, 96
    r0, r1 = L["ENCODER_R"] * 0.97, L["ENCODER_R"] * 0.88

    def ring(r, z, depth):
        out = []
        for i in range(n):
            a = 2 * math.pi * i / n
            rr = r - depth * (0.5 - 0.5 * math.cos(flutes * a))
            out.append((rr * math.cos(a), rr * math.sin(a), z))
        return out

    rings = [
        ring(r0, PLATE, 0),
        ring(r0, PLATE + 0.0018, 0),
        ring(r0 - 0.0006, PLATE + 0.0024, 0.0007),
        ring(r1, KNOB_TOP - 0.0014, 0.0007),
        ring(r1 - 0.0005, KNOB_TOP - 0.0003, 0),
        ring(r1 - 0.0013, KNOB_TOP, 0),
        ring(r1 - 0.0021, KNOB_TOP - 0.0004, 0),
    ]
    return new_object("knob", loft(rings), lambda co, n: 0.55 if co.z < 0 else 1, 35)


def build_mark():
    r = L["ENCODER_R"] * 0.88
    bm = loft([rounded_rect(0.0012, 0.0045, 0.0005, z, 2) for z in (KNOB_TOP - 0.0008, KNOB_TOP + 0.0001)])
    bmesh.ops.translate(bm, verts=bm.verts, vec=(0, r - 0.0044, 0))
    return new_object("mark", bm)


def build_body():
    """The housing below the plate, with sockets on the back and a frame around the display."""
    r = 0.005
    bm = loft(
        [
            rounded_rect(W - 0.004, H - 0.004, r - 0.002, BODY_BOTTOM, 5),
            rounded_rect(W, H, r, BODY_BOTTOM + 0.002, 5),
            rounded_rect(W, H, r, PLATE - 0.0012, 5),
            rounded_rect(W - 0.0016, H - 0.0016, r - 0.0008, PLATE - 0.0002, 5),
        ],
        cap_bottom=True,
    )

    def socket(px, radius):
        ring = loft([circle(radius, 0, 20), circle(radius, 0.0016, 20), circle(radius * 0.72, 0.0016, 20), circle(radius * 0.66, -0.001, 20)])
        x = (px - L["IMAGE_W"] / 2) * PX
        z = (BODY_BOTTOM + PLATE) / 2
        for v in ring.verts:
            v.co = (x - v.co.x, H / 2 + v.co.z, z + v.co.y)
        tmp = bpy.data.meshes.new("tmp")
        ring.to_mesh(tmp)
        ring.free()
        bm.from_mesh(tmp)
        bpy.data.meshes.remove(tmp)

    for px in (397, 498, 597, 703, 807, 908, 1009, 1457, 1643, 1751, 1905):
        socket(px, 0.0045)
    for px in (1142, 1310):
        socket(px, 0.0088)

    return new_object("body", bm, lambda co, n: 0.35 if co.y > H / 2 and abs(n.y) < 0.5 else 1, 30)


def build_plate():
    bm = bmesh.new()
    inset = 0.0008
    ring = rounded_rect(W - 2 * inset, H - 2 * inset, 0.005 - inset, PLATE, 5)
    face = bm.faces.new([bm.verts.new(p) for p in ring])
    uv = bm.loops.layers.uv.new("UVMap")
    for loop in face.loops:
        loop[uv].uv = (loop.vert.co.x / W + 0.5, loop.vert.co.y / H + 0.5)
    return new_object("plate", bm)


def build_frame():
    o = L["OLED"]
    t = 0.0016
    bm = bmesh.new()
    rings = [
        rounded_rect(o["w"] + 2 * t, o["h"] + 2 * t, 0.0016, PLATE, 3),
        rounded_rect(o["w"] + 2 * t, o["h"] + 2 * t, 0.0016, PLATE + 0.0008, 3),
        rounded_rect(o["w"], o["h"], 0.0004, PLATE + 0.0008, 3),
        rounded_rect(o["w"], o["h"], 0.0004, PLATE, 3),
    ]
    vs = [[bm.verts.new((x + o["x"], y + o["y"], z)) for x, y, z in ring] for ring in rings]
    n = len(vs[0])
    for a, b in zip(vs, vs[1:]):
        for i in range(n):
            bm.faces.new((a[i], a[(i + 1) % n], b[(i + 1) % n], b[i]))
    return new_object("frame", bm, lambda co, n: 1, 30)


def place(obj, points):
    for p in points:
        c = obj.copy()
        c.location = (p["x"], p["y"], 0)
        bpy.context.collection.objects.link(c)
        yield c


def material(name, color, rough=0.6, metal=0.0, emit=0.0):
    m = bpy.data.materials.new(name)
    b = m.node_tree.nodes["Principled BSDF"]
    b.inputs["Base Color"].default_value = (*color, 1)
    b.inputs["Roughness"].default_value = rough
    b.inputs["Metallic"].default_value = metal
    b.inputs["Emission Color"].default_value = (*color, 1)
    b.inputs["Emission Strength"].default_value = emit
    return m


def bake_faceplate(plate):
    """Contact shadows of everything standing on the plate, under the lettering."""
    size = (1024, round(1024 * H / W))
    img = bpy.data.images.new("ao", *size, float_buffer=True)
    m = material("bake", (1, 1, 1))
    node = m.node_tree.nodes.new("ShaderNodeTexImage")
    node.image = img
    m.node_tree.nodes.active = node
    plate.data.materials.append(m)
    scene = bpy.context.scene
    scene.render.engine = "CYCLES"
    scene.cycles.samples = 64
    scene.world = bpy.data.worlds.new("w")
    scene.world.light_settings.distance = 0.012
    bpy.ops.object.select_all(action="DESELECT")
    plate.select_set(True)
    bpy.context.view_layer.objects.active = plate
    bpy.ops.object.bake(type="AO", margin=8)
    ao = np.array(img.pixels, dtype=np.float32).reshape(size[1], size[0], 4)[::-1, :, 0]
    ao = Image.fromarray((np.clip(ao, 0, 1) * 255).astype(np.uint8)).resize((L["IMAGE_W"], L["IMAGE_H"]), Image.BICUBIC)
    ink = np.asarray(Image.open(ROOT / "tools" / "panel.png").convert("RGB"), dtype=np.float32) / 255
    shade = (np.asarray(ao, dtype=np.float32) / 255)[..., None]
    # The drawing is white on black. Lift the black to dark anodised metal, so that shadows show on it.
    metal = np.array([0.145, 0.15, 0.165], dtype=np.float32) * (0.25 + 0.75 * shade)
    out = metal * (1 - ink.max(axis=2, keepdims=True)) + ink * 0.92
    Image.fromarray((np.clip(out, 0, 1) * 255).astype(np.uint8)).save(ASSETS / "faceplate.webp", quality=88, method=6)
    plate.data.materials.clear()


def preview(path, objs, copies):
    import mathutils

    colors = {
        "body": ((0.018, 0.019, 0.022), 0.45, 0.6),
        "frame": ((0.01, 0.01, 0.012), 0.3, 0),
        "button": ((0.5, 0.48, 0.44), 0.6, 0),
        "mark": ((0.9, 0.9, 0.85), 0.5, 0),
    }
    for name, (c, rough, metal) in colors.items():
        objs[name].data.materials.append(material(name, c, rough, metal))
    plate = material("plate", (1, 1, 1), 0.55)
    tex = plate.node_tree.nodes.new("ShaderNodeTexImage")
    tex.image = bpy.data.images.load(str(ASSETS / "faceplate.webp"))
    plate.node_tree.links.new(tex.outputs["Color"], plate.node_tree.nodes["Principled BSDF"].inputs["Base Color"])
    objs["plate"].data.materials.append(plate)
    dark = material("dark", (0.03, 0.03, 0.035), 0.6)
    gold = material("gold", (0.62, 0.38, 0.09), 0.3, 1)
    for name in ("pad", "knob"):
        objs[name].data.materials.append(dark)
    for i, c in enumerate(copies["pad"]):
        c.material_slots[0].link = "OBJECT"
        lit = [(0.9, 0.05, 0.03), (0.02, 0.8, 0.1), (0.1, 0.1, 0.9)][i % 3]
        c.material_slots[0].material = material("lit", lit, 0.5, 0, 1.2) if i % 7 == 0 else dark
    for c, e in zip(copies["knob"], [*L["ENCODERS"], {"gold": True}]):
        c.material_slots[0].link = "OBJECT"
        c.material_slots[0].material = gold if e["gold"] else dark
    for o in ("pad", "button", "knob", "mark"):
        objs[o].hide_render = True
    scene = bpy.context.scene
    cam = bpy.data.objects.new("cam", bpy.data.cameras.new("cam"))
    scene.collection.objects.link(cam)
    cam.location = (0.12, -0.34, 0.27)
    cam.rotation_euler = (mathutils.Vector((0.01, -0.01, -0.01)) - cam.location).to_track_quat("-Z", "Y").to_euler()
    cam.data.lens = 42
    scene.camera = cam
    for loc, power, size in (((-0.3, 0.3, 0.5), 9, 0.4), ((0.4, -0.2, 0.4), 4, 0.3)):
        light = bpy.data.objects.new("l", bpy.data.lights.new("l", "AREA"))
        light.data.energy, light.data.size = power, size
        light.location = loc
        light.rotation_euler = (-mathutils.Vector(loc)).to_track_quat("-Z", "Y").to_euler()
        scene.collection.objects.link(light)
    scene.world.color = (0.05, 0.05, 0.055)
    scene.cycles.samples = 48
    scene.cycles.use_denoising = True
    scene.render.resolution_x, scene.render.resolution_y = 1200, 850
    scene.render.filepath = str(Path(path).resolve())
    bpy.ops.render.render(write_still=True)


def main():
    bpy.ops.wm.read_factory_settings(use_empty=True)
    objs = {o.name: o for o in (build_pad(), build_button(), build_knob(), build_mark(), build_body(), build_plate(), build_frame())}
    knobs = [*L["ENCODERS"], L["MASTER_VOL"]]
    bpy.ops.object.select_all(action="SELECT")
    bpy.ops.export_scene.gltf(
        filepath=str(ASSETS / "deluge.glb"),
        export_format="GLB",
        export_yup=False,
        export_materials="NONE",
        export_vertex_color="ACTIVE",
        export_animations=False,
    )
    copies = {
        "pad": list(place(objs["pad"], L["pads"])),
        "button": list(place(objs["button"], L["BUTTONS"])),
        "knob": list(place(objs["knob"], knobs)),
        "mark": list(place(objs["mark"], knobs)),
    }
    for name in copies:
        objs[name].hide_render = True
    bake_faceplate(objs["plate"])
    if "--preview" in sys.argv:
        preview(sys.argv[sys.argv.index("--preview") + 1], objs, copies)


main()
