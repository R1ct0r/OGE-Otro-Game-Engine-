"""Changes the Blender bases the way a user would: own models, own textures and edited originals.

  blender -b --factory-startup <base.blend> --python base_style.py -- <land|city>

Makes the style of demo_scenes/bases_1_estilo_propio.oge. Also used by the self test.
"""
import math
import random
import sys

import bpy
from mathutils import Matrix, Vector

random.seed(5)
mats = {}


def material(name, color, emission=0.0, image=None, clip=False):
    if name in mats:
        return mats[name]
    m = bpy.data.materials.new(name)
    m.use_nodes = True
    t = m.node_tree
    b = next(n for n in t.nodes if n.type == "BSDF_PRINCIPLED")
    b.inputs["Base Color"].default_value = (*color, 1.0)
    if emission:
        b.inputs["Emission Color"].default_value = (*color, 1.0)
        b.inputs["Emission Strength"].default_value = emission
    if image:
        n = t.nodes.new("ShaderNodeTexImage")
        n.image = image
        t.links.new(n.outputs["Color"], b.inputs["Base Color"])
        if clip:
            t.links.new(n.outputs["Alpha"], b.inputs["Alpha"])
    mats[name] = m
    return m


def swirl(name, a, b):
    """A material that only Blender understands: OGE has to bake it."""
    m = material(name, a)
    t = m.node_tree
    s = next(n for n in t.nodes if n.type == "BSDF_PRINCIPLED")
    v = t.nodes.new("ShaderNodeTexVoronoi")
    v.inputs["Scale"].default_value = 7.0
    r = t.nodes.new("ShaderNodeValToRGB")
    r.color_ramp.elements[0].color = (*a, 1)
    r.color_ramp.elements[1].color = (*b, 1)
    t.links.new(v.outputs["Distance"], r.inputs["Fac"])
    t.links.new(r.outputs["Color"], s.inputs["Base Color"])
    return m


def add(kind, name, mat, loc=(0, 0, 0), scale=(1, 1, 1), rot=(0, 0, 0), **kw):
    getattr(bpy.ops.mesh, "primitive_%s_add" % kind)(location=loc, rotation=rot, **kw)
    o = bpy.context.object
    o.name = name
    o.scale = scale
    o.data.materials.append(mat)
    return o


def collection(key, prop="oge_slot"):
    return next(c for c in bpy.data.collections if c.get(prop) == key)


def put(key, name, parts, keep=False, at=(0, 0, 0), parent=False):
    """One model in its collection: joined pieces, or a main piece with children."""
    c = collection(key)
    if not keep:
        for o in list(c.objects):
            bpy.data.objects.remove(o)
    if parent:
        for o in parts[1:]:
            o.parent = parts[0]
            o.matrix_parent_inverse = parts[0].matrix_world.inverted()
    else:
        for o in bpy.context.selected_objects:
            o.select_set(False)
        for o in parts:
            o.select_set(True)
        bpy.context.view_layer.objects.active = parts[0]
        bpy.ops.object.join()
        parts = [bpy.context.object]
    for o in parts:
        for k in list(o.users_collection):
            k.objects.unlink(o)
        c.objects.link(o)
    parts[0].name = name
    parts[0].location += Vector(at)


def texture(key, name, make):
    """Replaces the picture of a texture plane."""
    o = collection(key, "oge_texture").objects[0]
    img = bpy.data.images.new(name, 128, 128)
    px = []
    for y in range(128):
        for x in range(128):
            px += [*make(x / 128.0, y / 128.0), 1.0]
    img.pixels = px
    img.pack()
    m = o.active_material
    next(n for n in m.node_tree.nodes if n.type == "TEX_IMAGE").image = img


def crown(mat, balls, detail=2):
    out = []
    for x, y, z, r in balls:
        out.append(add("ico_sphere", "copa", mat, (x, y, z), (r, r, r * 0.85), subdivisions=detail, radius=1.0))
    return out


def trunk(h, r, mat):
    return add("cone", "tronco", mat, (0, 0, h / 2), vertices=8, radius1=r * 1.4, radius2=r * 0.8, depth=h)


def land():
    bark = material("Madera violeta", (0.23, 0.12, 0.17))
    pink = material("Hoja rosa", (0.85, 0.30, 0.42))
    mint = material("Hoja menta", (0.22, 0.55, 0.40))
    put("plant/0", "Cerezo redondo", [trunk(3.4, 0.28, bark)] + crown(pink, [(0, 0, 4.6, 1.9), (1.3, 0.4, 4.0, 1.2), (-1.2, -0.5, 4.1, 1.3), (0.2, 1.2, 4.3, 1.1)]))
    # Far too detailed for a game: OGE has to simplify it
    put("plant/0", "Cerezo alto", [trunk(4.6, 0.25, bark)] + crown(pink, [(0, 0, 5.4, 1.5), (0.2, 0.1, 6.9, 1.0)], 6), keep=True, at=(9, 0, 0))
    put("plant/1", "Árbol burbuja", [trunk(3.0, 0.2, bark)] + crown(mint, [(0, 0, 3.6, 1.2), (0, 0, 5.0, 0.8)]))
    # Pine: the originals are edited
    for o in collection("plant/2").objects:
        for v in o.data.vertices:
            v.co.x *= 0.65
            v.co.y *= 0.65
            v.co.z *= 1.25
    put("plant/7", "Roca de colores", [add("ico_sphere", "roca", swirl("Piedra de colores", (0.20, 0.16, 0.42), (0.55, 0.75, 0.80)), (0, 0, 0.7), (1.3, 1.0, 0.9), subdivisions=3, radius=1.0)])
    star = [add("cone", "petalo", material("Pétalo", (0.95, 0.75, 0.15)), (0.16 * math.cos(a), 0.16 * math.sin(a), 0.42), (1, 1, 1), (0, math.pi / 2, a), vertices=4, radius1=0.07, radius2=0.0, depth=0.26)
            for a in [k * math.tau / 6 for k in range(6)]]
    put("plant/15", "Flor estrella", [add("cylinder", "tallo", mint, (0, 0, 0.2), vertices=4, radius=0.02, depth=0.4)] + star)
    texture("ground/0", "Pasto turquesa", lambda x, y: (0.30 + 0.05 * math.sin(x * 50.3) * math.sin(y * 37.7), 0.62 + 0.06 * math.sin((x + y) * 50.3), 0.52))
    texture("ground/6", "Camino de damero", lambda x, y: (0.86, 0.74, 0.62) if (int(x * 8) + int(y * 8)) % 2 else (0.66, 0.48, 0.50))


def city():
    wall = [material("Muro %d" % i, c) for i, c in enumerate([(0.90, 0.50, 0.36), (0.36, 0.62, 0.70), (0.93, 0.78, 0.40)])]
    roof = material("Techo", (0.30, 0.14, 0.26))
    glass = material("Vidrio", (0.2, 0.3, 0.4))
    white = material("Blanco", (0.85, 0.83, 0.78))
    for i, w in enumerate(wall):
        h = 3.0 + i
        parts = [add("cube", "casa", w, (0, 0, h / 2), (9, 8, h), size=1.0), add("cone", "techo", roof, (0, 0, h + 1.3), (1.0, 0.92, 1), (0, 0, math.pi / 4), vertices=4, radius1=7.4, radius2=0.0, depth=2.6)]
        parts.append(add("cube", "puerta", roof, (0, -4.02, 1.1), (1.1, 0.1, 2.2), size=1.0))
        for x in (-2.8, 2.8):
            parts.append(add("cube", "marco", white, (x, -4.0, 1.7), (1.9, 0.12, 1.6), size=1.0))
            parts.append(add("cube", "ventana", glass, (x, -4.05, 1.7), (1.6, 0.12, 1.3), size=1.0))
        put("building/0", "Casa pastel %d" % (i + 1), parts, keep=i > 0, at=(14 * i, 0, 0))
    for i, w in enumerate(wall):  # Round towers, with windows as an array modifier
        n = 9 + 4 * i
        body = add("cylinder", "torre", w, (0, 0, n * 1.75), vertices=20, radius=9.0, depth=n * 3.5)
        ring = add("cylinder", "ventanas", glass, (0, 0, 2.2), vertices=20, radius=9.1, depth=1.7, end_fill_type="NOTHING")
        mod = ring.modifiers.new("Pisos", "ARRAY")
        mod.use_relative_offset = False
        mod.use_constant_offset = True
        mod.constant_offset_displace = (0, 0, 3.5)
        mod.count = n - 1
        top = add("uv_sphere", "cupula", white, (0, 0, n * 3.5), (8.0, 8.0, 5.0), segments=20, ring_count=10, radius=1.0)
        put("building/5", "Torre redonda %d" % (i + 1), [body, ring, top], keep=i > 0, at=(24 * i, 0, 0), parent=True)
    # A toy car with four wheels of its own
    paint, tire = material("Pintura", (0.8, 0.1, 0.1)), material("Goma", (0.03, 0.03, 0.03))
    body = add("cube", "carroceria", paint, (0, 0, 0.62), (1.7, 3.6, 0.6), size=1.0)
    mod = body.modifiers.new("Suave", "BEVEL")
    mod.width = 0.12
    mod.segments = 2
    car = [body, add("uv_sphere", "cabina", glass, (0, 0.2, 0.9), (0.74, 1.15, 0.72), segments=14, ring_count=8, radius=1.0)]
    for x in (-0.55, 0.55):
        car.append(add("uv_sphere", "luz", material("Faro", (0.95, 0.9, 0.7)), (x, -1.80, 0.70), (0.17, 0.06, 0.17), segments=10, ring_count=6, radius=1.0))
        car.append(add("cube", "luz", material("Freno", (0.7, 0.02, 0.02)), (x, 1.80, 0.70), (0.3, 0.06, 0.14), size=1.0))
    for x in (-0.82, 0.82):
        for y in (-1.15, 1.15):
            car.append(add("cylinder", "Rueda", tire, (x, y, 0.34), rot=(0, math.pi / 2, 0), vertices=14, radius=0.34, depth=0.24))
            car.append(add("cube", "Rueda tapa", white, (x * 1.15, y, 0.34), (0.04, 0.36, 0.09), size=1.0))
    for key in ("car/0", "car/1", "car/4"):
        copies = []
        for o in car:
            c = o.copy()
            c.data = o.data.copy()
            bpy.context.scene.collection.objects.link(c)
            copies.append(c)
        bpy.context.view_layer.update()
        put(key, "Auto de juguete", copies, parent=True)
    for o in car:
        bpy.data.objects.remove(o)
    # A person with open arms
    skin, suit = material("Cara", (0.80, 0.52, 0.36)), material("Traje", (0.20, 0.30, 0.65))
    p = [add("uv_sphere", "cabeza", skin, (0, 0, 1.55), (0.19, 0.19, 0.22), segments=12, ring_count=8, radius=1.0), add("cube", "nariz", skin, (0, -0.2, 1.55), (0.05, 0.08, 0.05), size=1.0),
         add("cube", "cuerpo", suit, (0, 0, 1.10), (0.36, 0.24, 0.56), size=1.0)]
    for s in (-1, 1):
        p.append(add("cube", "brazo", suit, (s * 0.46, 0, 1.30), (0.60, 0.10, 0.10), size=1.0))
        p.append(add("cube", "mano", skin, (s * 0.80, 0, 1.30), (0.12, 0.10, 0.08), size=1.0))
        leg = add("cube", "pierna", roof, (s * 0.10, 0, 0.42), (0.15, 0.17, 0.84), size=1.0)
        bpy.ops.object.mode_set(mode="EDIT")
        bpy.ops.mesh.subdivide(number_cuts=3)
        bpy.ops.object.mode_set(mode="OBJECT")
        p.append(leg)
    put("person/0", "Peatón de bloques", p)
    # A lamp, a bench kept next to the original, and a bigger model in centimetres by mistake
    put("prop/0", "Farola esfera", [add("cylinder", "poste", roof, (0, 0, 1.9), vertices=8, radius=0.07, depth=3.8), add("uv_sphere", "globo", material("Luz cálida", (1.0, 0.75, 0.4), 3.0), (0, 0, 4.0), (0.32, 0.32, 0.32), segments=12, ring_count=8, radius=1.0)])
    put("prop/3", "Banco gigante", [add("cube", "asiento", wall[1], (0, 0, 45), (180, 50, 12), size=1.0), add("cube", "base", white, (0, 0, 20), (120, 40, 40), size=1.0)], keep=True, at=(300, 0, 0))
    texture("layer/6", "Vereda crema", lambda x, y: (0.88, 0.82, 0.70) if (x * 4) % 1 > 0.04 and (y * 4) % 1 > 0.04 else (0.60, 0.50, 0.46))


if __name__ == "__main__":
    {"land": land, "city": city}[sys.argv[-1]]()
    bpy.context.preferences.filepaths.save_version = 0
    bpy.ops.wm.save_mainfile(compress=True)
