#!/usr/bin/env -S uv run --script
# /// script
# requires-python = "==3.13.*"
# dependencies = ["bpy==5.3.1"]
# ///
"""Renders the app's cover: ./scene.py screen.png cover.png [width] [samples]. Units are cm."""
import sys
from math import radians, sin, cos, pi

import bpy
import numpy as np
from mathutils import Vector

screen_path, out = sys.argv[1], sys.argv[2]
width = int(sys.argv[3]) if len(sys.argv) > 3 else 1920
samples = int(sys.argv[4]) if len(sys.argv) > 4 else 384

bpy.ops.wm.read_factory_settings(use_empty=True)
scene = bpy.context.scene


def material(name, color, rough=0.5, metal=0.0, emit=0.0, coat=0.0):
    m = bpy.data.materials.new(name)
    m.use_nodes = True
    b = m.node_tree.nodes["Principled BSDF"]
    b.inputs["Base Color"].default_value = (*color, 1)
    b.inputs["Roughness"].default_value = rough
    b.inputs["Metallic"].default_value = metal
    b.inputs["Coat Weight"].default_value = coat
    if emit:
        b.inputs["Emission Color"].default_value = (*color, 1)
        b.inputs["Emission Strength"].default_value = emit
    return m


def add(obj, mat=None, parent=None):
    if mat:
        obj.data.materials.append(mat)
    if parent:
        obj.parent = parent
    return obj


def smooth(obj):
    for p in obj.data.polygons:
        p.use_smooth = True
    return obj


def box(size, loc, mat, bevel=0.0, parent=None):
    bpy.ops.mesh.primitive_cube_add(size=1, location=loc)
    o = bpy.context.object
    o.scale = size
    bpy.ops.object.transform_apply(location=False, rotation=False, scale=True)
    if bevel:
        mod = o.modifiers.new("bevel", "BEVEL")
        mod.width, mod.segments = bevel, 8
        smooth(o)
        o.modifiers.new("normals", "WEIGHTED_NORMAL")
    return add(o, mat, parent)


def slab(w, h, r, depth, loc, mat, parent=None, bevel=0.0):
    """A rounded rectangle in XZ, facing -Y, with its front at loc's y."""
    pts = []
    for cx, cz, start in ((1, 1, 0), (-1, 1, 90), (-1, -1, 180), (1, -1, 270)):
        for i in range(17):
            a = radians(start + 90 * i / 16)
            pts.append((cx * (w / 2 - r) + r * cos(a), cz * (h / 2 - r) + r * sin(a)))
    n = len(pts)
    verts = [(x, 0, z) for x, z in pts] + [(x, depth, z) for x, z in pts]
    faces = [tuple(reversed(range(n))), tuple(range(n, 2 * n))]
    faces += [(i, (i + 1) % n, n + (i + 1) % n, n + i) for i in range(n)]
    me = bpy.data.meshes.new("slab")
    me.from_pydata(verts, [], faces)
    uv = me.uv_layers.new()
    for loop in me.loops:
        v = me.vertices[loop.vertex_index].co
        uv.data[loop.index].uv = (v.x / w + 0.5, v.z / h + 0.5)
    o = bpy.data.objects.new("slab", me)
    scene.collection.objects.link(o)
    bpy.context.view_layer.objects.active = o
    o.select_set(True)
    bpy.ops.object.mode_set(mode="EDIT")
    bpy.ops.mesh.select_all(action="SELECT")
    bpy.ops.mesh.normals_make_consistent()
    bpy.ops.object.mode_set(mode="OBJECT")
    o.location = loc
    if bevel:
        mod = o.modifiers.new("bevel", "BEVEL")
        mod.width, mod.segments, mod.limit_method = bevel, 5, "ANGLE"
        smooth(o)
        o.modifiers.new("normals", "WEIGHTED_NORMAL")
    return add(o, mat, parent)


def cylinder(r, h, loc, mat, bevel=0.0, r2=None):
    bpy.ops.mesh.primitive_cone_add(vertices=96, radius1=r, radius2=r2 or r, depth=h, location=loc)
    o = bpy.context.object
    if bevel:
        mod = o.modifiers.new("bevel", "BEVEL")
        mod.width, mod.segments, mod.limit_method = bevel, 5, "ANGLE"
    smooth(o)
    o.modifiers.new("normals", "WEIGHTED_NORMAL")
    return add(o, mat)


def area(loc, target, size, power, color):
    data = bpy.data.lights.new("area", "AREA")
    data.size, data.energy, data.color = size, power, color
    o = bpy.data.objects.new("area", data)
    scene.collection.objects.link(o)
    o.location = loc
    o.rotation_euler = (Vector(target) - Vector(loc)).to_track_quat("-Z", "Y").to_euler()
    return o


# --- Mosaico: 4.4 cm square, screen 3.88 cm (2.16 inches across), from Espressif's photos
shell = material("shell", (0.88, 0.86, 0.82), 0.4)
glass = material("glass", (0.004, 0.004, 0.005), 0.12, coat=0.3)
orange = material("orange", (1.0, 0.22, 0.03), 0.35, emit=0.5)
dark = material("dark", (0.012, 0.012, 0.013), 0.5)
copper = material("copper", (0.75, 0.12, 0.05), 0.35, metal=0.6)

unit = bpy.data.objects.new("mosaico", None)
scene.collection.objects.link(unit)
S, D = 4.4, 1.35
slab(S, S, 0.42, D, (0, 0, S / 2), shell, unit, bevel=0.07)
slab(4.13, 4.13, 0.615, 0.05, (0, -0.012, S / 2), orange, unit)
slab(4.10, 4.10, 0.60, 0.06, (0, -0.03, S / 2), glass, unit, bevel=0.015)

img = bpy.data.images.load(screen_path)
w, h = img.size
px = np.array(img.pixels[:]).reshape(h, w, 4)
yy, xx = np.mgrid[0:h, 0:w]
R = 72  # the screenshot's corners are the simulator's gray, not part of the screen
dx = np.maximum(np.maximum(R - xx, xx - (w - 1 - R)), 0)
dy = np.maximum(np.maximum(R - yy, yy - (h - 1 - R)), 0)
px[np.hypot(dx, dy) > R - 1, :3] = 0
img.pixels[:] = px.ravel()
img.pack()
lit = material("screen", (0, 0, 0), 0.15)
nodes, links = lit.node_tree.nodes, lit.node_tree.links
tex = nodes.new("ShaderNodeTexImage")
tex.image, tex.interpolation = img, "Cubic"
links.new(tex.outputs["Color"], nodes["Principled BSDF"].inputs["Emission Color"])
nodes["Principled BSDF"].inputs["Emission Strength"].default_value = 1.0
slab(3.88, 3.88, 0.5, 0.004, (0, -0.0335, S / 2), lit, unit)

for side in (-1, 1):  # side grille and connector
    x = side * S / 2
    box((0.02, 0.5, 2.0), (x, 0.72, 1.75), dark, 0.0, unit)
    for i in range(9):
        box((0.03, 0.34, 0.09), (x, 0.72, 0.95 + i * 0.2), copper, 0.0, unit)
    for i in range(4):
        for j in range(3):
            box((0.02, 0.09, 0.09), (x, 0.5 + j * 0.22, 3.1 + i * 0.22), dark, 0.0, unit)
unit.location = (-1.7, 0, 0)
unit.rotation_euler = (radians(-5), 0, radians(24))

# --- Desk
desk = material("desk", (0.3, 0.15, 0.07), 0.5)
nodes, links = desk.node_tree.nodes, desk.node_tree.links
coord, mapping = nodes.new("ShaderNodeTexCoord"), nodes.new("ShaderNodeMapping")
mapping.inputs["Scale"].default_value = (0.05, 0.9, 1)
noise, ramp = nodes.new("ShaderNodeTexNoise"), nodes.new("ShaderNodeValToRGB")
noise.inputs["Scale"].default_value, noise.inputs["Detail"].default_value = 1.6, 9
noise.inputs["Distortion"].default_value = 0.7
ramp.color_ramp.elements[0].position, ramp.color_ramp.elements[1].position = 0.32, 0.7
ramp.color_ramp.elements[0].color = (0.17, 0.075, 0.03, 1)
ramp.color_ramp.elements[1].color = (0.42, 0.22, 0.105, 1)
links.new(coord.outputs["Object"], mapping.inputs["Vector"])
links.new(mapping.outputs["Vector"], noise.inputs["Vector"])
links.new(noise.outputs["Fac"], ramp.inputs["Fac"])
links.new(ramp.outputs["Color"], nodes["Principled BSDF"].inputs["Base Color"])
box((240, 90, 3), (0, 25, -1.5), desk, 0.3)

# --- Wall and aircon, 3 m behind
WALL = 300
box((900, 4, 700), (0, WALL + 2, 0), material("wall", (0.045, 0.15, 0.2), 0.9))
white = material("aircon", (0.86, 0.88, 0.9), 0.35)
gap = material("vent", (0.02, 0.025, 0.03), 0.6)
ac = bpy.data.objects.new("aircon", None)
scene.collection.objects.link(ac)
W, H, T = 88, 29, 22
box((W, T, H), (0, -T / 2, 0), white, 3.2, ac)
box((W - 7, 5, 5.4), (0, -T + 1.6, -H / 2 + 4.6), gap, 0.6, ac)
flap = box((W - 9, 7.5, 0.7), (0, -T - 1.6, -H / 2 + 2.4), white, 0.3, ac)
flap.rotation_euler = (radians(28), 0, 0)
box((W - 1.5, 0.3, 0.35), (0, -T - 0.02, -H / 2 + 8.8), gap, 0, ac)
curve = bpy.data.curves.new("24", "FONT")
curve.body, curve.size, curve.align_x = "24°", 8.5, "CENTER"
led = add(bpy.data.objects.new("24", curve), material("led", (0.02, 0.35, 0.9), emit=1), ac)
scene.collection.objects.link(led)
led.location, led.rotation_euler = (W / 2 - 14, -T - 0.15, -1), (pi / 2, 0, 0)
ac.location = (39, WALL, 21.5)

# --- Cool air: ribbons that fade in and out along their length
air = bpy.data.materials.new("air")
air.use_nodes = True
nodes, links = air.node_tree.nodes, air.node_tree.links
nodes.clear()
uvn, sep = nodes.new("ShaderNodeUVMap"), nodes.new("ShaderNodeSeparateXYZ")
links.new(uvn.outputs["UV"], sep.inputs["Vector"])
fades = []
for axis in ("X", "Y"):
    r = nodes.new("ShaderNodeValToRGB")
    r.color_ramp.interpolation = "EASE"
    r.color_ramp.elements[0].color = r.color_ramp.elements[1].color = (0, 0, 0, 1)
    r.color_ramp.elements.new(0.5 if axis == "X" else 0.15).color = (1, 1, 1, 1)
    links.new(sep.outputs[axis], r.inputs["Fac"])
    fades.append(r)
mul, opacity = nodes.new("ShaderNodeMath"), nodes.new("ShaderNodeMath")
mul.operation = opacity.operation = "MULTIPLY"
opacity.inputs[1].default_value = 0.42
links.new(fades[0].outputs["Color"], mul.inputs[0])
links.new(fades[1].outputs["Color"], mul.inputs[1])
links.new(mul.outputs[0], opacity.inputs[0])
glow, clear, mix = (nodes.new(f"ShaderNode{n}") for n in ("Emission", "BsdfTransparent", "MixShader"))
glow.inputs["Color"].default_value, glow.inputs["Strength"].default_value = (0.55, 0.85, 1, 1), 0.9
links.new(opacity.outputs[0], mix.inputs["Fac"])
links.new(clear.outputs[0], mix.inputs[1])
links.new(glow.outputs[0], mix.inputs[2])
links.new(mix.outputs[0], nodes.new("ShaderNodeOutputMaterial").inputs["Surface"])
N = 60
for k in range(6):
    x0 = -31 + k * 12.4
    verts, faces, uvs = [], [], []
    for i in range(N + 1):
        t = i / N
        y, z = -T - 3 - 46 * t, -H / 2 + 1 - 33 * t ** 1.25
        x = x0 - 13 * t + 2.6 * sin(t * 5.5 + k * 0.8)
        half = 3 + 4 * t
        verts += [(x - half, y, z), (x + half, y, z)]
        uvs += [(0, t), (1, t)]
        if i:
            a = 2 * i
            faces.append((a - 2, a - 1, a + 1, a))
    me = bpy.data.meshes.new("air")
    me.from_pydata(verts, [], faces)
    uv = me.uv_layers.new()
    for loop in me.loops:
        uv.data[loop.index].uv = uvs[loop.vertex_index]
    o = add(bpy.data.objects.new("air", me), air, ac)
    scene.collection.objects.link(o)
    o.visible_shadow = o.visible_diffuse = o.visible_glossy = False

# --- Plant
cylinder(4.6, 8, (-17, 44, 4), material("pot", (0.75, 0.72, 0.68), 0.7), 0.3, 5.4)
leaf = material("leaf", (0.05, 0.2, 0.07), 0.45)
rng = np.random.default_rng(4)
for k in range(17):
    a, lean, L = k * 2.4, rng.uniform(0.15, 0.8), rng.uniform(13, 22)
    verts, faces = [], []
    for i in range(13):
        t = i / 12
        out_ = lean * L * t ** 1.5
        half = 1.5 * sin(pi * min(1, 0.08 + t * 0.92)) ** 0.8
        c = Vector((cos(a) * out_, sin(a) * out_, L * t * (1 - 0.3 * lean * t)))
        s = Vector((-sin(a), cos(a), 0)) * half
        verts += [c - s, c + Vector((0, 0, -0.25 * half)), c + s]
        if i:
            b = 3 * i
            faces += [(b - 3, b - 2, b + 1, b), (b - 2, b - 1, b + 2, b + 1)]
    me = bpy.data.meshes.new("leaf")
    me.from_pydata(verts, [], faces)
    o = smooth(add(bpy.data.objects.new("leaf", me), leaf))
    scene.collection.objects.link(o)
    o.location = (-17, 44, 7)

# --- Light: warm lamp from the left, cool window from the right
area((-45, -25, 50), (0, 5, 0), 22, 52000, (1, 0.72, 0.45))
area((50, -30, 35), (0, 0, 2), 40, 30000, (0.6, 0.8, 1))
area((-90, WALL - 120, 130), (30, WALL, 10), 60, 330000, (1, 0.8, 0.6))
area((130, WALL - 130, 60), (40, WALL, 20), 60, 170000, (0.55, 0.8, 1))
world = bpy.data.worlds.new("world")
scene.world = world
world.use_nodes = True
world.node_tree.nodes["Background"].inputs["Color"].default_value = (0.25, 0.4, 0.5, 1)
world.node_tree.nodes["Background"].inputs["Strength"].default_value = 0.3

# --- Camera
cam = bpy.data.cameras.new("cam")
cam.lens, cam.sensor_width, cam.clip_end = 55, 36, 2000
eye = bpy.data.objects.new("cam", cam)
scene.collection.objects.link(eye)
eye.location = (0, -17.6, 4.3)
eye.rotation_euler = (radians(90 - 3.9), 0, 0)
cam.dof.use_dof, cam.dof.focus_distance, cam.dof.aperture_fstop = True, 17.2, 0.4
scene.camera = eye

r = scene.render
r.engine = "CYCLES"
r.resolution_x, r.resolution_y = width, width * 10 // 16
r.filepath = out
r.image_settings.file_format = "PNG"
prefs = bpy.context.preferences.addons["cycles"].preferences
prefs.compute_device_type = "METAL"
prefs.get_devices()
for d in prefs.devices:
    d.use = True
scene.cycles.device = "GPU"
scene.cycles.samples = samples
scene.cycles.use_denoising = True
scene.view_settings.view_transform = "Standard"
bpy.ops.render.render(write_still=True)
