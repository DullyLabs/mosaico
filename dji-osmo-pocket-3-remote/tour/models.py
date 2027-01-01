# /// script
# requires-python = "==3.13.*"
# dependencies = ["bpy==5.3.1"]
# ///
"""Models the Mosaico and a Pocket 3 on its tripod for the page: ./models.py models.glb. Units are cm, fronts face -Y, and materials are only names that scene.js fills in."""
import sys
from math import cos, pi, radians, sin

import bpy
from mathutils import Matrix, Vector

bpy.ops.wm.read_factory_settings(use_empty=True)
CORNER = 12  # points in a quarter turn


def material(name):
    return bpy.data.materials.get(name) or bpy.data.materials.new(name)


def empty(name, parent=None, at=(0, 0, 0)):
    o = bpy.data.objects.new(name, None)
    bpy.context.scene.collection.objects.link(o)
    o.parent, o.location = parent, at
    return o


def mesh(name, verts, faces, mat, parent=None, at=(0, 0, 0), turn=None, smooth=35):
    me = bpy.data.meshes.new(name)
    me.from_pydata(verts, [], faces)
    me.materials.append(material(mat))
    o = bpy.data.objects.new(name, me)
    bpy.context.scene.collection.objects.link(o)
    if turn:
        me.transform(turn)
    me.validate()
    bpy.context.view_layer.objects.active = o
    bpy.ops.object.select_all(action="DESELECT")
    o.select_set(True)
    bpy.ops.object.mode_set(mode="EDIT")
    bpy.ops.mesh.select_all(action="SELECT")
    bpy.ops.mesh.normals_make_consistent()
    bpy.ops.object.mode_set(mode="OBJECT")
    bpy.ops.object.shade_smooth_by_angle(angle=radians(smooth))
    o.parent, o.location = parent, at
    return o


def outline(w, h, r):
    """A rounded rectangle, counterclockwise."""
    r = min(r, w / 2 - 1e-4, h / 2 - 1e-4)
    return [(cx * (w / 2 - r) + r * cos(a), cy * (h / 2 - r) + r * sin(a))
            for cx, cy, start in ((1, 1, 0), (-1, 1, 90), (-1, -1, 180), (1, -1, 270))
            for a in (radians(start + 90 * i / CORNER) for i in range(CORNER + 1))]


def loft(name, rings, mat, parent=None, at=(0, 0, 0), turn=None, smooth=35):
    """Skins rounded rectangles (height, width, depth, radius, x, y) stacked along +Z."""
    verts, faces = [], []
    for z, w, h, r, *off in rings:
        ox, oy = off or (0, 0)
        verts += [(x + ox, y + oy, z) for x, y in outline(w, h, r)]
    n = 4 * (CORNER + 1)
    for k in range(len(rings) - 1):
        faces += [(k * n + i, k * n + (i + 1) % n, (k + 1) * n + (i + 1) % n, (k + 1) * n + i) for i in range(n)]
    faces += [tuple(reversed(range(n))), tuple(range((len(rings) - 1) * n, len(rings) * n))]
    return mesh(name, verts, faces, mat, parent, at, turn, smooth)


def rounded(w, h, r, depth, soft, steps=6):
    """Rings of a slab whose two rims are rounded by `soft`."""
    half = [(soft * (1 - sin(a)), soft * (1 - cos(a))) for a in (pi / 2 * i / steps for i in range(steps + 1))]
    low = [(soft - soft * sin(pi / 2 * i / steps), soft * (1 - cos(pi / 2 * i / steps))) for i in range(steps, -1, -1)]
    rings = [(z, w - 2 * i, h - 2 * i, max(r - i, 0.001)) for z, i in low]
    return rings + [(depth - z, w - 2 * i, h - 2 * i, max(r - i, 0.001)) for z, i in reversed(low)]


FRONT = Matrix.Rotation(pi / 2, 4, "X")     # +Z becomes -Y
TOP = Matrix.Identity(4)
BOTTOM = Matrix.Rotation(pi, 4, "X")
RIGHT = Matrix.Rotation(pi / 2, 4, "Y")     # +Z becomes +X, X becomes -Z
LEFT = Matrix.Rotation(-pi / 2, 4, "Y")
BACK = Matrix.Rotation(-pi / 2, 4, "X")


def slab(name, w, h, r, depth, soft, mat, parent=None, at=(0, 0, 0), turn=FRONT, smooth=35):
    return loft(name, rounded(w, h, r, depth, soft), mat, parent, at, turn, smooth)


def disc(name, r, depth, soft, mat, parent=None, at=(0, 0, 0), turn=TOP):
    return slab(name, 2 * r, 2 * r, r, depth, soft, mat, parent, at, turn)


def cut(o, cutters, how="DIFFERENCE"):
    """Cuts all at once; the walls keep the cutters' materials."""
    bpy.ops.object.select_all(action="DESELECT")
    for c in cutters:
        c.select_set(True)
    bpy.context.view_layer.objects.active = cutters[0]
    if len(cutters) > 1:
        bpy.ops.object.join()
    m = o.modifiers.new("cut", "BOOLEAN")
    m.operation, m.object, m.solver, m.material_mode = how, cutters[0], "EXACT", "TRANSFER"
    bpy.context.view_layer.objects.active = o
    bpy.ops.object.modifier_apply(modifier="cut")
    bpy.data.objects.remove(cutters[0])
    # Flat faces keep flat shading next to rounded rims.
    m = o.modifiers.new("normals", "WEIGHTED_NORMAL")
    m.keep_sharp, m.weight = True, 100
    bpy.ops.object.shade_smooth_by_angle(angle=radians(30))
    bpy.ops.object.modifier_apply(modifier="normals")


def decal(name, w, h, parent, at, turn):
    """A flat picture, with the texture upright."""
    o = mesh(name, [(-w / 2, -h / 2, 0), (w / 2, -h / 2, 0), (w / 2, h / 2, 0), (-w / 2, h / 2, 0)], [(0, 1, 2, 3)], name, parent, at)
    uv = o.data.uv_layers.new()
    for loop in o.data.loops:
        v = o.data.vertices[loop.vertex_index].co
        uv.data[loop.index].uv = (v.x / w + 0.5, v.y / h + 0.5)
    o.data.transform(turn)
    return o


# --- The Mosaico: 4.4 cm square, 1.35 deep, a 3.88 cm screen. Centred on the middle of its body.
S, D = 4.4, 1.35
H = S / 2
F = -D / 2      # y of the front
unit = empty("mosaico")
body = slab("body", S, S, 0.5, D, 0.075, "case", unit, (0, D / 2, 0))
cuts = [slab("cut", 4.13, 4.13, 0.61, 1, 0.001, "case", at=(0, F + 0.07, 0))]
def depth(y): return F + y
for side, turn in ((-1, LEFT), (1, RIGHT)):
    for i in range(10):
        for y in (0.82, 1.074):
            cuts.append(slab("cut", 0.1, 0.1, 0.012, 1, 0.001, "hole", at=(side * (H - 0.35), depth(y), (i - 4.5) * 0.254), turn=turn))
    cuts.append(slab("cut", 2.62, 0.4, 0.03, 1, 0.001, "case", at=(side * (H - 0.012), depth(0.47), 0), turn=turn))
for i in range(7):
    cuts.append(slab("cut", 0.07, 0.17, 0.012, 1, 0.001, "hole", at=(-1.1 + i * 0.235, depth(0.68), H - 0.35), turn=TOP))
    cuts.append(slab("cut", 0.085, 0.085, 0.012, 1, 0.001, "hole", at=((i - 3) * 0.2, depth(0.42), -H + 0.35), turn=BOTTOM))
AI_X, KEY_X, KEY_Y = 1.22, 1.33, 0.76
cuts.append(slab("cut", 0.68, 0.6, 0.11, 1, 0.001, "hole", at=(AI_X, depth(0.68), H - 0.2), turn=TOP))
for side in (-1, 1):
    cuts.append(slab("cut", 1.0, 0.34, 0.17, 1, 0.001, "hole", at=(side * KEY_X, depth(KEY_Y), -H + 0.2), turn=BOTTOM))
cuts.append(slab("cut", 0.98, 0.38, 0.19, 1, 0.001, "hole", at=(0, depth(KEY_Y), -H + 0.6), turn=BOTTOM))
cuts.append(slab("cut", 4.0, 4.0, 0.42, 1, 0.001, "case", at=(0, D / 2 - 0.05, 0), turn=BACK))
cut(body, cuts)

slab("glass", 4.10, 4.10, 0.60, 0.1, 0.03, "glass", unit, (0, F + 0.075, 0))
decal("screen", 3.88, 3.88, unit, (0, F - 0.0265, 0), FRONT)
for side, name, turn in ((-1, "pins_left", LEFT), (1, "pins_right", RIGHT)):
    # Both read upwards from the bottom, as on the real one.
    decal(name, 2.56, 0.34, unit, (side * (H - 0.009), depth(0.47), 0), Matrix.Rotation(radians(90 if side > 0 else -90), 4, "Z") @ FRONT @ Matrix.Rotation(radians(90), 4, "Z"))


def key(name, w, h, r, ribs, at, turn):
    """A button that stands just proud of the case, with ridges across it."""
    o = slab(name, w, h, r, 0.19, 0.03, "orange", unit, at, turn)
    pitch = w / (ribs + 0.5)
    ridges = [slab("rib", 0.04, h * 1.2, 0.012, 1, 0.001, "orange", at=(Vector(at) + turn @ Vector(((i - (ribs - 1) / 2) * pitch, 0, 0.16))), turn=turn) for i in range(ribs)]
    for r_ in ridges:
        r_.parent = unit
    cut(o, ridges)
    return o


key("ai", 0.62, 0.54, 0.09, 5, (AI_X, depth(0.68), H - 0.165), TOP)
key("power", 0.95, 0.29, 0.145, 10, (KEY_X, depth(KEY_Y), -H + 0.165), BOTTOM)
key("boot", 0.95, 0.29, 0.145, 10, (-KEY_X, depth(KEY_Y), -H + 0.165), BOTTOM)
usb = slab("usb", 0.95, 0.35, 0.175, 0.5, 0.02, "steel", unit, (0, depth(KEY_Y), -H + 0.52), BOTTOM)
cut(usb, [slab("cut", 0.86, 0.26, 0.13, 1, 0.001, "hole", at=(0, depth(KEY_Y), -H + 0.5), turn=BOTTOM)])
slab("tongue", 0.64, 0.07, 0.03, 0.4, 0.01, "hole", unit, (0, depth(KEY_Y), -H + 0.5), BOTTOM)
back = slab("plate", 3.96, 3.96, 0.4, 0.06, 0.015, "plate", unit, (0, D / 2 - 0.06, 0), BACK)
for x in (-1, 1):
    for z in (-1, 1):
        disc("screw", 0.17, 0.05, 0.02, "steel", unit, (x * 1.68, D / 2 - 0.01, z * 1.68), BACK)
for i in range(7):
    slab("pad", 0.24, 0.24, 0.03, 0.012, 0.004, "gold", unit, ((i - 3) * 0.3, D / 2 - 0.006, -1.25), BACK)

# --- The Pocket 3, 14 cm tall, on its small tripod. It stands on z = 0.
camera = empty("pocket3")
LIFT = 3.4
handle = empty("handle", camera, (0, 0, LIFT))
W, T = 3.75, 2.95
loft("grip", [(0, W - 0.5, T - 0.5, 0.7), (0.06, W - 0.22, T - 0.22, 0.8), (0.22, W - 0.04, T - 0.04, 0.86), (0.4, W, T, 0.88), (8.5, W, T, 0.88),
              (8.85, W - 0.12, T - 0.06, 0.95), (9.1, W - 0.45, T - 0.1, 1.15), (9.3, 2.95, 2.75, 1.3), (9.5, 2.66, 2.62, 1.31), (9.62, 2.56, 2.56, 1.28)], "grip", handle, smooth=40)
loft("face", rounded(3.0, 2.5, 0.35, 0.07, 0.03), "grip_dark", handle, (0, -T / 2 - 0.01, 1.55), FRONT)
for z, h in ((4.55, 1.6), (8.35, 0.75)):
    plate = slab("hatch", 3.0, h, 0.22, 0.09, 0.03, "grip", handle, (0, -T / 2 + 0.02, z))
    lines = [slab("cut", 0.07, 4, 0.01, 1, 0.001, "grip_dark", at=(x * 0.19, -T / 2 - 0.03, z), turn=FRONT @ Matrix.Rotation(radians(-45), 4, "Z")) for x in range(-13, 14)]
    for line in lines:
        line.parent = handle
    cut(plate, lines)
disc("led", 0.07, 0.04, 0.02, "led", handle, (-0.75, -T / 2 - 0.0, 3.45), FRONT)
slab("mic", 0.9, 0.17, 0.08, 0.05, 0.02, "hole", handle, (0.15, -T / 2, 3.45))
disc("well", 0.66, 0.1, 0.03, "grip_dark", handle, (-0.72, -T / 2 - 0.05, 2.45), FRONT)
loft("thumb", [(0, 0.5, 0.5, 0.25), (0.14, 0.55, 0.55, 0.27), (0.17, 1.0, 1.0, 0.5), (0.27, 1.02, 1.02, 0.51), (0.34, 0.9, 0.9, 0.45), (0.3, 0.6, 0.6, 0.3), (0.28, 0.1, 0.1, 0.05)], "rubber", handle, (-0.72, -T / 2 - 0.1, 2.45), FRONT)
disc("record_well", 0.5, 0.1, 0.03, "grip_dark", handle, (0.78, -T / 2 - 0.05, 2.3), FRONT)
disc("record_ring", 0.33, 0.16, 0.03, "record", handle, (0.78, -T / 2 - 0.05, 2.3), FRONT)
disc("record", 0.25, 0.19, 0.04, "grip", handle, (0.78, -T / 2 - 0.05, 2.3), FRONT)
slab("side_mic", 0.1, 0.5, 0.05, 0.05, 0.02, "hole", handle, (W / 2 - 0.02, -0.3, 7.6), RIGHT)

SCREEN = 6.55
slab("screen_case", 5.15, 3.0, 0.32, 0.5, 0.08, "grip", handle, (0, -T / 2 - 0.06, SCREEN))
slab("screen_glass", 5.0, 2.85, 0.26, 0.05, 0.02, "glass", handle, (0, -T / 2 - 0.53, SCREEN))
decal("pocket_screen", 4.44, 2.5, handle, (0.0, -T / 2 - 0.584, SCREEN), FRONT)

disc("neck", 1.2, 0.45, 0.05, "head_dark", handle, (0, 0, 9.5))
pan = empty("pan", handle, (0, 0, 9.9))
loft("rotor", rounded(2.5, 2.5, 1.25, 0.5, 0.1), "head", pan, (0, 0, 0.07))
HEAD_Z, ROLL_Y = 2.72, 1.62
# The arm leans back from the rotor to the roll motor behind the head.
loft("arm", [(0.25, 1.5, 0.6, 0.28, 0, 0.72), (0.75, 1.45, 0.55, 0.26, 0, 0.95), (1.3, 1.25, 0.5, 0.24, 0, 1.5), (1.8, 1.3, 0.5, 0.24, 0, 1.9), (2.5, 1.6, 0.5, 0.24, 0, 2.06), (3.1, 1.4, 0.45, 0.2, 0, 2.06)], "head", pan, smooth=60)
roll = empty("roll", pan, (0, ROLL_Y, HEAD_Z))
disc("roll_motor", 1.02, 0.95, 0.12, "head", pan, (0, ROLL_Y - 0.15, HEAD_Z), BACK)
disc("roll_rim", 0.9, 0.3, 0.04, "head_dark", roll, (0, 0.0, 0), FRONT)
# The fork from the roll motor to the sides of the head.
for side in (1,):
    loft("fork", [(0, 1.5, 0.34, 0.16, 0, 0), (0.9, 1.5, 0.34, 0.16, 0, 0), (1.5, 1.45, 0.34, 0.16, 0, 0), (1.9, 1.2, 0.3, 0.14, 0, 0)], "head", roll,
         (side * 1.05, -0.05, 0), Matrix.Rotation(side * radians(58), 4, "Z") @ FRONT @ Matrix.Rotation(radians(90), 4, "Z"), smooth=60)
tilt = empty("tilt", roll, (0, -ROLL_Y, 0))
for side, turn in ((-1, LEFT), (1, RIGHT)):
    disc("cap", 1.13, 0.52, 0.11, "head", roll, (side * 1.4, -ROLL_Y, 0), turn)
    disc("cap_face", 0.93, 0.03, 0.01, "head_dark", roll, (side * 1.9, -ROLL_Y, 0), turn)
slab("barrel", 2.5, 2.5, 1.12, 2.74, 0.14, "head", tilt, (-1.37, 0, 0), RIGHT, 50)
loft("snout", [(0, 2.45, 2.2, 0.7), (1.0, 2.42, 2.1, 0.62), (1.28, 2.3, 1.86, 0.5), (1.42, 2.2, 1.7, 0.46), (1.45, 2.1, 1.6, 0.42)], "head", tilt, (0, 0, 0), FRONT, 40)
slab("lens_rim", 2.02, 1.5, 0.42, 0.06, 0.02, "steel_dark", tilt, (0, -1.42, 0))
slab("lens_glass", 1.9, 1.38, 0.38, 0.07, 0.02, "lens_window", tilt, (0, -1.425, 0))
for i, (r, mat) in enumerate(((0.56, "ring"), (0.5, "hole"), (0.4, "ring"), (0.36, "hole"))):
    disc("lens", r, 0.006, 0.002, mat, tilt, (0.14, -1.494 - i * 0.004, 0), FRONT)
dome = [(0.13 * sin(a), 0.62 * cos(a), 0.62 * cos(a), 0.31 * cos(a)) for a in (pi / 2 * i / 10 for i in range(10))]
loft("lens_dome", dome, "lens", tilt, (0.14, -1.506, 0), FRONT, 60)

foot = empty("tripod", camera)
loft("socket", [(0, 2.5, 2.3, 0.8), (0.1, 2.9, 2.6, 0.85), (1.9, 3.1, 2.75, 0.88), (2.3, W - 0.06, T - 0.06, 0.86), (LIFT + 0.02, W - 0.04, T - 0.04, 0.86)], "grip", foot, (0, 0, 0))
bpy.data.objects["socket"].location.z = 0
for i in range(3):
    a = radians(-90 + 120 * i)
    # A leg: flat, rounded, leaning down to the ground.
    leg = loft("leg", [(0, 1.2, 0.62, 0.28), (0.5, 1.5, 0.7, 0.32), (3.2, 1.65, 0.6, 0.28), (5.2, 1.6, 0.5, 0.24), (5.7, 1.3, 0.42, 0.2), (5.85, 0.8, 0.3, 0.14)], "grip", foot, (0, 0, 0),
               Matrix.Rotation(a - pi / 2, 4, "Z") @ Matrix.Translation((0, 0.9, 1.35)) @ Matrix.Rotation(radians(-101), 4, "X"), 50)

bpy.ops.export_scene.gltf(filepath=sys.argv[1], export_format="GLB", export_apply=True, export_yup=True, export_materials="EXPORT", export_cameras=False, export_lights=False, export_animations=False)
