"""Bases de Blender: the assets of the procedural generators as an editable .blend.

  blender -b --factory-startup --python oge_base_bridge.py -- create <manifest.json> <out.blend>
  blender -b --factory-startup <base.blend> --python oge_base_bridge.py -- read <out.bin>
  blender -b --factory-startup <base.blend> --python oge_base_bridge.py -- merge <new.blend> <out.blend>

Only what the user changed or added is written by "read": untouched assets keep their built-in version.
In the .blend the front of everything is -Y.
"""
import hashlib
import json
import math
import os
import re
import struct
import sys
import zlib

import bpy
import bmesh
import numpy as np
from mathutils import Matrix, Vector

VERSION = 1
MAX_IMAGE = 512
GEOMETRY = {"MESH", "CURVE", "SURFACE", "META", "FONT"}

README = """BASE DE ASSETS DE OGE

Cada coleccion es un asset del generador. Guarda este archivo (Ctrl+S) y OGE se actualiza solo.

- EDITAR: cambia cualquier modelo, material o textura.
- AGREGAR: pon tu modelo dentro de la coleccion. Si hay varios, OGE los va alternando.
- REEMPLAZAR: borra los modelos que vienen de ejemplo y deja solo los tuyos.
- Si una coleccion queda vacia, OGE usa su version original.
- Un modelo hecho de varias piezas: ponlas en una subcoleccion, o emparentadas a una principal.
- El frente de todo es -Y (la vista frontal, Numpad 1). 1 unidad = 1 metro.
- Da igual en que lugar de la escena esten los modelos.

OGE hace solo las versiones simplificadas para lejos, las colisiones, el viento, las ruedas y la
animacion al caminar. Los materiales con nodos complejos se convierten en textura.

NOMBRES QUE OGE RECONOCE EN TUS MATERIALES (o copia los materiales "OGE ..."):
  vidrio / glass / window     vidrio polarizado en autos; ventana que se enciende de noche en edificios
  pintura / paint             carroceria: cada auto sale de un color distinto
  faro / headlight            luz delantera          freno / taillight   luz trasera
  rueda / wheel / tire        gira (tambien vale en el nombre del objeto)
  hoja / leaf                 cambia con las estaciones
  agua / water                agua
Un material con Emision brilla de noche.

TEXTURAS: cada plano es una textura. Cambia la imagen de su material, usa tu propio shader, o pon otro
plano con la tuya. En las fachadas, las zonas transparentes de la imagen son las ventanas que se encienden.
"""


# ------------------------------------------------------------------------------------------------ Shared

def image_hash(img):
    if img.packed_file is not None:
        return hashlib.md5(img.packed_file.data).hexdigest()
    path = bpy.path.abspath(img.filepath)
    if path and os.path.isfile(path):
        with open(path, "rb") as f:
            return hashlib.md5(f.read()).hexdigest()
    return img.name


def material_signature(mat):
    """What changes the look of a material, independent of the Blender version."""
    if mat is None:
        return "none"
    parts = []
    tree = mat.node_tree
    if tree is None:
        return "flat" + repr([round(v, 3) for v in mat.diffuse_color])
    for n in sorted(tree.nodes, key=lambda n: n.name):
        if n.type == "TEX_IMAGE":
            parts.append("img:" + (image_hash(n.image) if n.image else "-"))
        elif n.type == "RGB":
            parts.append("rgb:" + repr([round(v, 3) for v in n.outputs[0].default_value]))
        elif n.type == "VECT_MATH":
            parts.append("mul:" + repr([round(v, 3) for v in n.inputs[1].default_value]))
        elif n.type == "BSDF_PRINCIPLED":
            base = n.inputs["Base Color"]
            parts.append("base:" + ("linked" if base.is_linked else repr([round(v, 3) for v in base.default_value])))
            e = n.inputs.get("Emission Strength")
            parts.append("emit:%.3f" % (e.default_value if e else 0.0))
        else:
            parts.append(n.type)
    return hashlib.md5("|".join(parts).encode()).hexdigest()


def read_vec(collection, attr, count, size, kind=np.float32):
    a = np.empty(count * size, dtype=kind)
    collection.foreach_get(attr, a)
    return a.reshape(-1, size) if size > 1 else a


def object_hash(obj, dg):
    """Geometry, uv, scale and materials. The place in the scene does not matter."""
    ev = obj.evaluated_get(dg)
    me = ev.to_mesh()
    if me is None:
        return "empty"
    h = hashlib.md5()
    basis = np.array(obj.matrix_world.to_3x3(), dtype=np.float32)
    h.update(np.round(basis * 1000.0).astype(np.int32).tobytes())
    h.update(np.round(read_vec(me.vertices, "co", len(me.vertices), 3) * 2000.0).astype(np.int32).tobytes())
    h.update(read_vec(me.loops, "vertex_index", len(me.loops), 1, np.int32).tobytes())
    if me.uv_layers.active:
        h.update(np.round(read_vec(me.uv_layers.active.data, "uv", len(me.loops), 2) * 2000.0).astype(np.int32).tobytes())
    col = me.color_attributes.get("Color")
    if col is not None:
        h.update(np.round(read_vec(col.data, "color", len(col.data), 4) * 200.0).astype(np.int32).tobytes())
    h.update(read_vec(me.polygons, "material_index", len(me.polygons), 1, np.int32).tobytes())
    for s in obj.material_slots:
        h.update(material_signature(s.material).encode())
    ev.to_mesh_clear()
    return h.hexdigest()


# ------------------------------------------------------------------------------------------------ Create

def create(manifest_path, out_blend):
    with open(manifest_path, encoding="utf-8") as f:
        man = json.load(f)
    raw = np.fromfile(os.path.join(os.path.dirname(manifest_path), man["bin"]), dtype=np.uint8)

    def floats(off, n):
        return raw[off:off + n * 4].view(np.float32)

    def ints(off, n):
        return raw[off:off + n * 4].view(np.int32)

    bpy.ops.wm.read_factory_settings(use_empty=True)
    scene = bpy.context.scene
    scene.name = man["title"]
    scene.unit_settings.system = "METRIC"
    txt = bpy.data.texts.new("LEEME")
    txt.write(man.get("readme", README))
    world = bpy.data.worlds.new("OGE")
    scene.world = world
    try:
        world.use_nodes = True
        bg = next(n for n in world.node_tree.nodes if n.type == "BACKGROUND")
        bg.inputs["Color"].default_value = (0.75, 0.82, 0.9, 1.0)
        bg.inputs["Strength"].default_value = 0.9
    except Exception:
        pass

    images = []
    for i in man["images"]:
        img = bpy.data.images.new(i["name"], i["w"], i["h"], alpha=True)
        img.alpha_mode = "CHANNEL_PACKED"
        px = raw[i["off"]:i["off"] + i["w"] * i["h"] * 4].reshape(i["h"], i["w"], 4)[::-1]
        img.pixels.foreach_set((px.astype(np.float32) / 255.0).ravel())
        img.pack()
        images.append(img)

    def new_material(name, image, preview, clip, emit, attribute):
        mat = bpy.data.materials.new(name)
        mat.use_nodes = True
        mat.use_backface_culling = False
        t = mat.node_tree
        bsdf = next(n for n in t.nodes if n.type == "BSDF_PRINCIPLED")
        bsdf.inputs["Roughness"].default_value = 0.9
        last = None
        if image is not None:
            tex = t.nodes.new("ShaderNodeTexImage")
            tex.image = image
            tex.interpolation = "Linear"
            tex.location = (-900, 200)
            last = tex.outputs["Color"]
            if clip:
                t.links.new(tex.outputs["Alpha"], bsdf.inputs["Alpha"])
        if attribute:
            col = t.nodes.new("ShaderNodeVertexColor")
            col.layer_name = "Color"
            col.location = (-900, -120)
            if last is None:
                last = col.outputs["Color"]
            else:
                mul = t.nodes.new("ShaderNodeVectorMath")
                mul.operation = "MULTIPLY"
                mul.location = (-560, 100)
                t.links.new(last, mul.inputs[0])
                t.links.new(col.outputs["Color"], mul.inputs[1])
                last = mul.outputs[0]
        if preview is not None:  # Colour that OGE gives in the game (season, paint...)
            mul = t.nodes.new("ShaderNodeVectorMath")
            mul.name = mul.label = "OGE vista previa"
            mul.operation = "MULTIPLY"
            mul.inputs[1].default_value = preview
            mul.location = (-320, 100)
            if last is not None:
                t.links.new(last, mul.inputs[0])
            else:
                mul.inputs[0].default_value = (1, 1, 1)
            last = mul.outputs[0]
        if last is not None:
            t.links.new(last, bsdf.inputs["Base Color"])
            if emit > 0.0:
                t.links.new(last, bsdf.inputs["Emission Color"])
        bsdf.inputs["Emission Strength"].default_value = emit
        return mat

    materials = []
    for m in man["materials"]:
        mat = new_material(m["name"], images[m["image"]] if m["image"] >= 0 else None, m.get("preview"), m.get("clip", False), m.get("emit", 0.0), True)
        mat["oge_layer"] = m["layer"]
        mat["oge_role"] = m["role"]
        mat.use_fake_user = True
        materials.append(mat)

    labels = bpy.data.collections.new("Nombres (OGE los ignora)")
    scene.collection.children.link(labels)
    label_mat = bpy.data.materials.new("Nombres")
    label_mat.diffuse_color = (0.02, 0.02, 0.02, 1)
    label_mat.use_nodes = True
    next(n for n in label_mat.node_tree.nodes if n.type == "BSDF_PRINCIPLED").inputs["Base Color"].default_value = (0.02, 0.02, 0.02, 1)

    def label(text, x, y, size, align="LEFT"):
        cu = bpy.data.curves.new(text, "FONT")
        cu.body = text
        cu.size = size
        cu.align_x = align
        cu.materials.append(label_mat)
        ob = bpy.data.objects.new(text, cu)
        ob.location = (x, y, 0.01)
        ob.hide_select = True
        labels.objects.link(ob)

    groups = {}
    place = {"x": 0.0}

    def group(name):
        if name not in groups:
            c = bpy.data.collections.new(name)
            scene.collection.children.link(c)
            groups[name] = {"c": c, "slots": []}
        return groups[name]

    for s in man["slots"]:
        g = group(s["group"])
        coll = bpy.data.collections.new(s["name"])
        g["c"].children.link(coll)
        coll["oge_slot"] = s["key"]
        coll["oge_budget"] = s["budget"]
        coll["oge_total"] = len(s["objects"])
        objs = []
        for o in s["objects"]:
            n = o["tris"] * 3
            v = np.array(floats(o["off"], n * 12)).reshape(n, 12)
            mats = np.array(ints(o["mats"], o["tris"]))
            # Shared points, so the mesh can be edited
            pts, inv = np.unique(np.round(v[:, 0:3], 4), axis=0, return_inverse=True)
            inv = inv.reshape(-1)
            tri = inv.reshape(-1, 3)
            ok = (tri[:, 0] != tri[:, 1]) & (tri[:, 1] != tri[:, 2]) & (tri[:, 0] != tri[:, 2])
            keep = np.repeat(ok, 3)
            tri, v, mats, inv = tri[ok], v[keep], mats[ok], inv[keep]
            me = bpy.data.meshes.new(o["name"])
            me.from_pydata(pts.tolist(), [], tri.tolist())
            used, local = np.unique(mats, return_inverse=True)
            for m in used:
                me.materials.append(materials[int(m)])
            me.polygons.foreach_set("material_index", local.reshape(-1).astype(np.int32))
            uv = me.uv_layers.new(name="UVMap")
            uv.data.foreach_set("uv", np.stack([v[:, 6], 1.0 - v[:, 7]], 1).astype(np.float32).ravel())
            col = me.color_attributes.new("Color", "FLOAT_COLOR", "CORNER")
            col.data.foreach_set("color", np.concatenate([np.maximum(v[:, 8:11], 0.0) ** 2.2, np.ones((len(v), 1), np.float32)], 1).astype(np.float32).ravel())
            if v[:, 11].max(initial=0.0) > 0.0:
                sway = np.zeros(len(pts), np.float32)
                np.maximum.at(sway, inv, v[:, 11].astype(np.float32))
                me.attributes.new("viento", "FLOAT", "POINT").data.foreach_set("value", sway)
            me.polygons.foreach_set("use_smooth", np.full(len(tri), bool(o.get("smooth")), dtype=bool))
            me.update()
            if o.get("smooth"):
                me.normals_split_custom_set(v[:, 3:6].tolist())
            ob = bpy.data.objects.new(o["name"], me)
            ob["oge_variant"] = o["variant"]
            coll.objects.link(ob)
            size = pts.max(0) - pts.min(0) if len(pts) else np.ones(3)
            objs.append((ob, pts.min(0) if len(pts) else np.zeros(3), size))
        g["slots"].append((s["name"], objs))

    for s in man["textures"]:
        g = group(s["group"])
        coll = bpy.data.collections.new(s["name"])
        g["c"].children.link(coll)
        coll["oge_texture"] = s["key"]
        img = images[s["image"]]
        mat = new_material("Textura " + s["name"], img, None, s.get("clip", False), 0.0, False)
        w, h = 2.0, 2.0 * img.size[1] / img.size[0]
        me = bpy.data.meshes.new(s["name"])
        me.from_pydata([(0, 0, 0), (w, 0, 0), (w, h, 0), (0, h, 0)], [], [(0, 1, 2, 3)])
        me.uv_layers.new(name="UVMap").data.foreach_set("uv", [0, 0, 1, 0, 1, 1, 0, 1])
        me.materials.append(mat)
        ob = bpy.data.objects.new(s["name"], me)
        ob["oge_variant"] = 0
        coll.objects.link(ob)
        g["slots"].append((s["name"], [(ob, np.zeros(3), np.array([w, h, 0.0]))]))

    # A shelf per group: rows of assets with their names in front
    y = 0.0
    for name, g in groups.items():
        biggest = max((max(o[2][0], o[2][1]) for s in g["slots"] for o in s[1]), default=1.0)
        gap = max(0.8, min(biggest * 0.35, 8.0))
        text = max(0.22, min(biggest * 0.1, 2.2))
        rows, x = [[]], 0.0
        for slot, objs in g["slots"]:
            width = max(sum(o[2][0] + gap for o in objs), len(slot) * text * 0.55 + gap)
            if x > 0.0 and x + width > max(60.0, biggest * 9.0):
                rows.append([])
                x = 0.0
            rows[-1].append((slot, objs, x))
            x += width
        for i, row in enumerate(rows):
            deep = max(o[2][1] for _, objs, _ in row for o in objs)
            tall = max(o[0].dimensions[2] for _, objs, _ in row for o in objs)
            front = y - deep - min(tall * 0.35, 25.0)
            if i == 0:
                label(name.upper(), -gap, front, text * 2.0, "RIGHT")
            for slot, objs, x in row:
                label(slot, x, front - text * 1.6, text)
                for ob, lo, size in objs:
                    ob.location = (x - lo[0], front - lo[1], 0.0)
                    x += size[0] + gap
            y = front - text * 2.0 - gap
        y -= gap * 2.0

    for screen in bpy.data.screens:
        for area in screen.areas:
            for space in area.spaces:
                if space.type == "VIEW_3D":
                    space.shading.type = "MATERIAL"
                    space.clip_end = 5000.0
    bpy.ops.wm.save_as_mainfile(filepath=out_blend, compress=True)
    # The marks of what is original are made from the file as it will be read
    bpy.ops.wm.open_mainfile(filepath=out_blend)
    dg = bpy.context.evaluated_depsgraph_get()
    for ob in bpy.data.objects:
        if "oge_variant" in ob:
            ob["oge_hash"] = object_hash(ob, dg)
    for m in bpy.data.materials:
        if "oge_role" in m:
            m["oge_sig"] = material_signature(m)
    bpy.context.preferences.filepaths.save_version = 0
    bpy.ops.wm.save_as_mainfile(filepath=out_blend, compress=True)


# -------------------------------------------------------------------------------------------------- Read

messages = []
out_images, image_index = [], {}
out_materials, material_index = [], {}


def png(px):
    """px: h x w x 4 uint8, first row on top."""
    h, w = px.shape[:2]
    rows = np.concatenate([np.zeros((h, 1), np.uint8), px.reshape(h, w * 4)], 1).tobytes()

    def chunk(kind, data):
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data) & 0xFFFFFFFF)
    return b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 6, 0, 0, 0)) + chunk(b"IDAT", zlib.compress(rows, 6)) + chunk(b"IEND", b"")


def add_pixels(key, px):
    cut = float(np.mean(px[:, :, 3] < 110)) > 0.004
    image_index[key] = len(out_images)
    out_images.append((px.shape[1], px.shape[0], 1 if cut else 0, png(px)))
    return image_index[key]


def add_image(img, invert=None):
    key = image_hash(img)
    if key in image_index:
        return image_index[key]
    w, h = img.size
    if w == 0 or h == 0:
        messages.append("No se encontro la imagen '%s'" % img.name)
        return -1
    tmp = img
    if max(w, h) > MAX_IMAGE:
        tmp = img.copy()
        k = MAX_IMAGE / max(w, h)
        tmp.scale(max(1, int(w * k)), max(1, int(h * k)))
        w, h = tmp.size
    a = np.empty(w * h * 4, np.float32)
    tmp.pixels.foreach_get(a)
    a = a.reshape(h, w, 4)[::-1]
    if img.is_float or img.colorspace_settings.name.startswith("Linear"):  # To screen colours
        rgb = np.clip(a[:, :, :3], 0.0, 1.0)
        a = np.concatenate([np.where(rgb <= 0.0031308, rgb * 12.92, 1.055 * np.power(rgb, 1 / 2.4) - 0.055), a[:, :, 3:4]], 2)
    px = (np.clip(a, 0.0, 1.0) * 255.0 + 0.5).astype(np.uint8)
    if tmp is not img:
        bpy.data.images.remove(tmp)
    return add_pixels(key, px)


def srgb(c):
    return [12.92 * v if v <= 0.0031308 else 1.055 * max(v, 0.0) ** (1 / 2.4) - 0.055 for v in c[:3]]


SIMPLE = {"TEX_IMAGE", "VECT_MATH", "MIX", "MIX_RGB", "VERTEX_COLOR", "ATTRIBUTE", "RGB", "REROUTE", "UVMAP", "TEX_COORD", "MAPPING"}

ROLES = [
    ("wheel", r"rueda|wheel|llanta|tire|tyre|neumat|\brim"),
    ("tail", r"freno|tail.?light|brake|trasera|rear.?light|stop.?light"),
    ("head", r"faro|head.?light|head.?lamp|front.?light"),
    ("glass", r"vidrio|cristal|glass|window|windshield|windscreen|ventana|parabrisa"),
    ("paint", r"pintura|carrocer|car.?paint|paint|body.?color"),
    ("leaf", r"hoja|leaf|leaves|foliage|follaje|frond"),
    ("water", r"agua|water"),
]


def role_of(*names):
    text = " ".join(n.lower() for n in names if n)
    for role, pattern in ROLES:
        if re.search(pattern, text):
            return role
    return ""


def base_socket(mat):
    """Socket holding the colour of the material, and its emission strength."""
    tree = mat.node_tree
    if tree is None:
        return None, 0.0
    best = None
    for n in tree.nodes:
        if n.type == "BSDF_PRINCIPLED":
            e = n.inputs.get("Emission Strength")
            ec = n.inputs.get("Emission Color")
            lit = e is not None and ec is not None and (ec.is_linked or max(ec.default_value[:3]) > 0.01)
            strength = e.default_value if lit else 0.0
            dark = not n.inputs["Base Color"].is_linked and max(n.inputs["Base Color"].default_value[:3]) < 0.02
            return (ec if strength > 0.0 and (dark or ec.is_linked and not n.inputs["Base Color"].is_linked) else n.inputs["Base Color"]), strength
        if n.type == "EMISSION":
            best = (n.inputs["Color"], n.inputs["Strength"].default_value)
        elif n.type.startswith("BSDF") and best is None and "Color" in n.inputs:
            best = (n.inputs["Color"], 0.0)
    return best if best else (None, 0.0)


def upstream(socket, found):
    for l in socket.links:
        if l.from_node not in found:
            found.append(l.from_node)
            for i in l.from_node.inputs:
                upstream(i, found)
    return found


def describe(mat):
    """dict(image, color, emission, vertex, complex, uv) of a material."""
    d = {"image": None, "color": [1.0, 1.0, 1.0], "emission": 0.0, "vertex": False, "complex": False, "scale": (1.0, 1.0), "offset": (0.0, 0.0)}
    if mat is None:
        d["color"] = [0.8, 0.8, 0.8]
        return d
    socket, d["emission"] = base_socket(mat)
    if socket is None:
        d["color"] = srgb(mat.diffuse_color)
        return d
    if not socket.is_linked:
        d["color"] = srgb(socket.default_value)
        return d
    nodes = upstream(socket, [])
    tex = [n for n in nodes if n.type == "TEX_IMAGE"]
    if len(tex) > 1 or any(n.type not in SIMPLE for n in nodes) or any(n.type in {"MIX", "MIX_RGB"} and getattr(n, "blend_type", "MIX") != "MULTIPLY" for n in nodes):
        d["complex"] = True
        return d
    if tex:
        d["image"] = tex[0].image
    for n in nodes:
        if n.type == "RGB":
            d["color"] = [a * b for a, b in zip(d["color"], srgb(n.outputs[0].default_value))]
        elif n.type in {"VERTEX_COLOR", "ATTRIBUTE"}:
            d["vertex"] = True
        elif n.type == "MAPPING":
            s, o = n.inputs["Scale"].default_value, n.inputs["Location"].default_value
            d["scale"], d["offset"] = (s[0], s[1]), (o[0], o[1])
        elif n.type == "TEX_COORD" and any(n.outputs[k].is_linked for k in n.outputs.keys() if k != "UV"):
            d["complex"] = True
    return d


def add_material(name, layer, role, color, emission, image):
    key = (name, layer, role, tuple(round(c, 3) for c in color), round(emission, 3), image)
    if key not in material_index:
        material_index[key] = len(out_materials)
        out_materials.append(key)
    return material_index[key]


def bake(obj, uv_name, size):
    """Colour of the object (any nodes) painted into one image."""
    scene = bpy.context.scene
    scene.render.engine = "CYCLES"
    scene.cycles.device = "CPU"
    scene.cycles.samples = 4
    img = bpy.data.images.new("OGE_bake", size, size, alpha=True)
    undo = []
    for s in obj.material_slots:
        mat = s.material
        if mat is None or mat.node_tree is None:
            continue
        t = mat.node_tree
        socket, _ = base_socket(mat)
        output = next((n for n in t.nodes if n.type == "OUTPUT_MATERIAL" and n.is_active_output), None)
        if output is None:
            continue
        before = [l.from_socket for l in output.inputs["Surface"].links]
        e = t.nodes.new("ShaderNodeEmission")
        if socket is not None:
            if socket.is_linked:
                t.links.new(socket.links[0].from_socket, e.inputs["Color"])
            else:
                e.inputs["Color"].default_value = socket.default_value
        t.links.new(e.outputs[0], output.inputs["Surface"])
        n = t.nodes.new("ShaderNodeTexImage")
        n.image = img
        t.nodes.active = n
        undo.append((t, output, before, e, n))
    for o in bpy.context.view_layer.objects:
        o.select_set(False)
    obj.select_set(True)
    bpy.context.view_layer.objects.active = obj
    obj.data.uv_layers.active = obj.data.uv_layers[uv_name]
    ok = True
    try:
        bpy.ops.object.bake(type="EMIT", margin=6, use_clear=True, uv_layer=uv_name)
    except Exception as ex:
        ok = False
        messages.append("No se pudo convertir el material de '%s' en textura: %s" % (obj.name, ex))
    for t, output, before, e, n in undo:
        t.nodes.remove(e)
        t.nodes.remove(n)
        for b in before:
            t.links.new(b, output.inputs["Surface"])
    if not ok:
        return -1
    a = np.empty(size * size * 4, np.float32)
    img.pixels.foreach_get(a)
    px = (np.clip(a.reshape(size, size, 4)[::-1], 0, 1) * 255.0 + 0.5).astype(np.uint8)
    px[:, :, 3] = 255
    bpy.data.images.remove(img)
    return add_pixels(hashlib.md5(px.tobytes()).hexdigest(), px)


CONVERT = None  # Settings of the "Materiales de Blender" addon, when it is installed
PROCEDURAL = {"TEX_NOISE", "TEX_VORONOI", "TEX_WAVE", "TEX_MAGIC", "TEX_MUSGRAVE", "TEX_GABOR", "TEX_BRICK", "TEX_CHECKER", "TEX_GRADIENT", "TEX_WHITE_NOISE"}


def all_trees(tree, found):
    if tree is not None and tree not in found:
        found.append(tree)
        for n in tree.nodes:
            if n.type == "GROUP":
                all_trees(n.node_tree, found)
    return found


def is_animated(mat):
    for t in all_trees(mat.node_tree, []):
        a = t.animation_data
        if a and (len(a.drivers) or a.action):
            return True
    return False


def surface_of(mat):
    out = next((n for n in mat.node_tree.nodes if n.type == "OUTPUT_MATERIAL" and n.is_active_output), None)
    return out.inputs["Surface"] if out else None


def look_of(mat):
    """(shine, transparency) of a material: 0..1."""
    metal = clear = 0.0
    root = surface_of(mat)
    for n in upstream(root, []) if root else []:
        if n.type == "BSDF_PRINCIPLED":
            smooth = 1.0 if n.inputs["Roughness"].is_linked or n.inputs["Roughness"].default_value < 0.35 else 0.0
            t = n.inputs.get("Transmission Weight") or n.inputs.get("Transmission")
            clear = max(clear, smooth * t.default_value if t else 0.0)
            metal = max(metal, smooth * n.inputs["Metallic"].default_value)
        elif n.type in {"BSDF_GLASS", "BSDF_REFRACTION"}:
            clear = 1.0
        elif n.type in {"BSDF_GLOSSY", "BSDF_ANISOTROPIC", "BSDF_METALLIC"} and not n.inputs["Roughness"].is_linked and n.inputs["Roughness"].default_value < 0.35:
            metal = max(metal, 0.7)
    return max(metal, clear), clear


def convertible(mat):
    if CONVERT is None or mat is None or mat.node_tree is None or surface_of(mat) is None:
        return False
    return is_animated(mat) or look_of(mat)[1] > 0.3 or any(n.type in PROCEDURAL for t in all_trees(mat.node_tree, []) for n in t.nodes)


def flat_colour(tree, shader, made):
    """Output socket with the plain colour of a shader, mixing as the Mix and Add Shader nodes do."""
    n = shader.node
    if n.type == "REROUTE" and n.inputs[0].is_linked:
        return flat_colour(tree, n.inputs[0].links[0].from_socket, made)
    if n.type in {"MIX_SHADER", "ADD_SHADER"}:
        m = tree.nodes.new("ShaderNodeMixRGB")
        made.append(m)
        first = 1 if n.type == "MIX_SHADER" else 0
        m.blend_type = "MIX" if first else "ADD"
        m.inputs[0].default_value = n.inputs[0].default_value if first else 1.0
        if first and n.inputs[0].is_linked:
            tree.links.new(n.inputs[0].links[0].from_socket, m.inputs[0])
        for k in (0, 1):
            s = n.inputs[first + k]
            m.inputs[1 + k].default_value = (0, 0, 0, 1)
            if s.is_linked:
                tree.links.new(flat_colour(tree, s.links[0].from_socket, made), m.inputs[1 + k])
        return m.outputs[0]
    source = n.inputs.get("Base Color") or n.inputs.get("Color")
    if n.type == "BSDF_PRINCIPLED" and n.inputs["Emission Strength"].default_value > 0.0:
        e = n.inputs["Emission Color"]
        if e.is_linked or (max(e.default_value[:3]) > 0.01 and not source.is_linked and max(source.default_value[:3]) < 0.02):
            source = e
    if source is not None and source.is_linked:
        return source.links[0].from_socket
    c = tree.nodes.new("ShaderNodeRGB")
    made.append(c)
    c.outputs[0].default_value = tuple(source.default_value) if source is not None else (0.8, 0.8, 0.8, 1)
    return c.outputs[0]


def bake_look(obj, uv_name):
    """Colour, relief and reflections of any nodes painted into one image per moment. (first image, how many)"""
    scene = bpy.context.scene
    size = int(CONVERT.get("resolution", 512))
    mats = [s.material for s in obj.material_slots if s.material and s.material.node_tree and surface_of(s.material)]
    mats = list({m.name: m for m in mats}.values())
    count = max(1, min(32, int(CONVERT.get("frames", 24)))) if any(is_animated(m) for m in mats) else 1
    step = float(CONVERT.get("seconds", 3.0)) * scene.render.fps / scene.render.fps_base / count
    scene.render.engine = "CYCLES"
    scene.cycles.device = "CPU"
    scene.cycles.samples = 4
    img = bpy.data.images.new("OGE_look", size, size, alpha=True, float_buffer=True)
    img.colorspace_settings.name = "Non-Color"
    for o in bpy.context.view_layer.objects:
        o.select_set(False)
    obj.select_set(True)
    bpy.context.view_layer.objects.active = obj
    obj.data.uv_layers.active = obj.data.uv_layers[uv_name]
    targets, wired, start = [], [], scene.frame_current
    for m in mats:
        n = m.node_tree.nodes.new("ShaderNodeTexImage")
        n.image = img
        m.node_tree.nodes.active = n
        targets.append((m.node_tree, n))

    def shot(kind, moment):
        scene.frame_set(int(math.floor(moment)), subframe=moment - math.floor(moment))
        bpy.ops.object.bake(type=kind, margin=6, use_clear=True, uv_layer=uv_name)
        a = np.empty(size * size * 4, np.float32)
        img.pixels.foreach_get(a)
        return a.reshape(size, size, 4)[::-1, :, :3].copy()

    def film(kind):
        """The end melts into what came before the start: the loop has no jump."""
        frames, tail = [], count // 4
        for i in range(count):
            f = shot(kind, scene.frame_start + i * step)
            k = (i - (count - tail) + 1) / (tail + 1.0) if count > 1 else 0.0
            if k > 0.0:
                f = f * (1.0 - k) + shot(kind, scene.frame_start + (i - count) * step) * k
            frames.append(f)
        return frames

    first = -1
    try:
        relief = film("NORMAL")
        for m in mats:
            t, root = m.node_tree, surface_of(m)
            before, made = [l.from_socket for l in root.links], []
            e = t.nodes.new("ShaderNodeEmission")
            made.append(e)
            wired.append((t, root, before, made))
            if before:
                t.links.new(flat_colour(t, before[0], made), e.inputs["Color"])
            t.links.new(e.outputs[0], root)
        colour = film("EMIT")
        for (t, root, before, made), m in zip(wired, mats):
            t.links.new(before[0], root) if before else None
            shine, clear = look_of(m)
            e = made[0]
            for l in list(e.inputs["Color"].links):
                t.links.remove(l)
            e.inputs["Color"].default_value = (shine, clear, 0, 1)
            t.links.new(e.outputs[0], root)
        mask = shot("EMIT", scene.frame_start)
        shine, clear = np.clip(mask[:, :, :1], 0, 1), np.clip(mask[:, :, 1:2], 0, 1)
        slope = [(f[:, :, :1] * 2 - 1) * 0.6 + (f[:, :, 1:2] * 2 - 1) * 0.8 for f in relief]
        wet = shine[:, :, 0] > 0.3
        spread = float(np.std(slope[0][wet])) if wet.any() else 0.0
        first = len(out_images)
        for i in range(count):
            c = np.clip(colour[i], 0, 1)
            c = np.where(c <= 0.0031308, c * 12.92, 1.055 * np.maximum(c, 1e-6) ** (1 / 2.4) - 0.055)
            matte = c * np.clip(1.0 + slope[i] * 1.2, 0.5, 1.5)
            # Reflections painted as on PS2: dark, middle and sky tones follow the relief
            s = np.clip(0.42 + slope[i] / (spread * 4.5), 0, 1)[:, :, 0] if spread > 1e-5 else np.full((size, size), 0.42)
            stops = [0.0, 0.45, 0.75, 1.0]
            water = np.stack([np.interp(s, stops, v) for v in ([0.10, 0.24, 0.42, 0.86], [0.20, 0.39, 0.58, 0.94], [0.25, 0.47, 0.68, 0.98])], -1)
            metal = np.interp(s, stops, [0.30, 0.70, 0.95, 1.30])[:, :, None]
            glossy = c * (water * clear + metal * (1.0 - clear))
            px = np.full((size, size, 4), 255, np.uint8)
            px[:, :, :3] = np.clip((matte * (1 - shine) + glossy * shine) * 255 + 0.5, 0, 255).astype(np.uint8)
            add_pixels("look %d %d" % (first, i), px)  # One after another, always
    except Exception as ex:
        del out_images[first if first >= 0 else len(out_images):]
        first = -1
        messages.append("No se pudo convertir el material de '%s': %s" % (obj.name, ex))
    for t, root, before, made in wired:
        for n in made:
            t.nodes.remove(n)
        if before:
            t.links.new(before[0], root)
    for t, n in targets:
        t.nodes.remove(n)
    scene.frame_set(start)
    bpy.data.images.remove(img)
    return first, count


def islands(me):
    """Connected piece of every vertex."""
    n = len(me.vertices)
    e = read_vec(me.edges, "vertices", len(me.edges), 2, np.int32)
    lab = np.arange(n, dtype=np.int32)
    for _ in range(200):
        low = np.minimum(lab[e[:, 0]], lab[e[:, 1]])
        new = lab.copy()
        np.minimum.at(new, e[:, 0], low)
        np.minimum.at(new, e[:, 1], low)
        new = new[new]
        if np.array_equal(new, lab):
            break
        lab = new
    return lab


def simplified(me, target):
    """Copy of the mesh with about that many triangles."""
    me.calc_loop_triangles()
    total = len(me.loop_triangles)
    if total <= target:
        return me
    copy = me.copy()
    lab = islands(copy)
    tv = read_vec(copy.loop_triangles, "vertices", total, 3, np.int32) if len(copy.loop_triangles) else None
    if tv is None or len(tv) != total:
        copy.calc_loop_triangles()
        tv = read_vec(copy.loop_triangles, "vertices", total, 3, np.int32)
    count = np.bincount(lab[tv[:, 0]], minlength=len(copy.vertices))
    small = count[lab] <= 12                        # Leaves, blades...
    leaves = int(small[tv[:, 0]].sum())
    if leaves > total * 0.4:
        # Fewer leaves, but bigger, keep the volume of the crown
        share = max(0.02, min(1.0, target / total))
        ids = np.unique(lab[small])
        keep = np.zeros(len(copy.vertices), bool)
        step = np.random.default_rng(7).random(len(ids)) < share
        keep[ids[step]] = True
        co = read_vec(copy.vertices, "co", len(copy.vertices), 3).astype(np.float64)
        centre = np.zeros_like(co)
        num = np.bincount(lab, minlength=len(co)).astype(np.float64)
        for k in range(3):
            centre[:, k] = np.bincount(lab, weights=co[:, k], minlength=len(co)) / np.maximum(num, 1.0)
        grow = min(math.sqrt(1.0 / share), 2.6)
        chosen = small & keep[lab]
        co[chosen] = centre[lab][chosen] + (co[chosen] - centre[lab][chosen]) * grow
        copy.vertices.foreach_set("co", co.astype(np.float32).ravel())
        bm = bmesh.new()
        bm.from_mesh(copy)
        bm.verts.ensure_lookup_table()
        bmesh.ops.delete(bm, geom=[bm.verts[int(i)] for i in np.nonzero(small & ~keep[lab])[0]], context="VERTS")
        bm.to_mesh(copy)
        bm.free()
        copy.calc_loop_triangles()
        total = len(copy.loop_triangles)
    for _ in range(2):
        if total <= target * 1.1:
            break
        ob = bpy.data.objects.new("OGE_lod", copy)
        bpy.context.scene.collection.objects.link(ob)
        mod = ob.modifiers.new("d", "DECIMATE")
        mod.ratio = max(target / total, 0.001)
        dg = bpy.context.evaluated_depsgraph_get()
        new = bpy.data.meshes.new_from_object(ob.evaluated_get(dg), preserve_all_data_layers=True, depsgraph=dg)
        bpy.data.objects.remove(ob)
        copy = new
        copy.calc_loop_triangles()
        if len(copy.loop_triangles) >= total:
            break
        total = len(copy.loop_triangles)
    return copy


def extract(me, infos, baked):
    """Triangle corners: position, normal, uv, colour, wind. And the material of every triangle."""
    me.calc_loop_triangles()
    n = len(me.loop_triangles)
    if n == 0:
        return np.zeros((0, 12), np.float32), np.zeros(0, np.int32)
    loops = read_vec(me.loop_triangles, "loops", n, 3, np.int32).ravel()
    verts = read_vec(me.loop_triangles, "vertices", n, 3, np.int32).ravel()
    mi = read_vec(me.loop_triangles, "material_index", n, 1, np.int32)
    mi = np.clip(mi, 0, len(infos) - 1)
    out = np.zeros((n * 3, 12), np.float32)
    out[:, 0:3] = read_vec(me.vertices, "co", len(me.vertices), 3)[verts]
    out[:, 3:6] = read_vec(me.corner_normals, "vector", len(me.loops), 3)[loops]
    layers = [l for l in me.uv_layers if l.name != "OGE_bake"]
    uv = read_vec(layers[0].data, "uv", len(me.loops), 2)[loops] if layers else np.zeros((n * 3, 2), np.float32)
    corner = np.repeat(mi, 3)
    scale = np.array([i["scale"] for i in infos], np.float32)
    offset = np.array([i["offset"] for i in infos], np.float32)
    uv = uv * scale[corner] + offset[corner]
    if baked and "OGE_bake" in me.uv_layers:
        b = read_vec(me.uv_layers["OGE_bake"].data, "uv", len(me.loops), 2)[loops]
        cx = np.array([i["complex"] for i in infos])[corner]
        uv[cx] = b[cx]
    out[:, 6] = uv[:, 0]
    out[:, 7] = 1.0 - uv[:, 1]
    out[:, 8:11] = 1.0
    col = me.color_attributes.get("Color") or (me.color_attributes[0] if len(me.color_attributes) else None)
    if col is not None:
        c = read_vec(col.data, "color", len(col.data), 4)[:, :3]
        c = c[loops] if col.domain == "CORNER" else c[verts]
        use = np.array([i["vertex"] for i in infos])[corner]
        out[use, 8:11] = np.maximum(c[use], 0.0) ** (1.0 / 2.2)
    out[:, 11] = -1.0  # Without painted wind OGE decides
    wind = me.attributes.get("viento")
    if wind is not None and wind.domain == "POINT" and wind.data_type == "FLOAT":
        out[:, 11] = read_vec(wind.data, "value", len(me.vertices), 1)[verts]
    ids = np.array([i["id"] for i in infos], np.int32)
    return out, ids[mi]


def build_model(name, parts, budget):
    """parts: [(mesh, matrix, materials, object name)]. One mesh with its simplified versions."""
    mats, infos, bm = [], [], bmesh.new()
    for me, matrix, slots, owner in parts:
        me.transform(matrix)
        if matrix.determinant() < 0.0:
            me.flip_normals()
        for i, l in enumerate(list(me.uv_layers)):
            l.name = "UVMap" if i == 0 else "x%d" % i
        while len(me.uv_layers) > 1:
            me.uv_layers.remove(me.uv_layers[-1])
        col = me.color_attributes.get("Color") or (me.color_attributes[0] if len(me.color_attributes) else None)
        if col is not None:
            col.name = "Color"
        table = []
        for m in (slots or [None]):
            wheel = role_of(owner) == "wheel"
            key = (m, wheel)
            if key not in mats:
                mats.append(key)
                d = describe(m)
                builtin = m is not None and m.get("oge_sig") == material_signature(m) and "oge_layer" in m
                role = m["oge_role"] if m is not None and "oge_role" in m else (role_of(m.name) if m is not None else "")
                if wheel and not role.startswith("k"):
                    role = "wheel"
                d["role"], d["builtin"], d["name"] = role, builtin, m.name if m else ""
                if builtin:
                    d.update(complex=False, vertex=True, scale=(1.0, 1.0), offset=(0.0, 0.0))
                infos.append(d)
            table.append(mats.index(key))
        idx = read_vec(me.polygons, "material_index", len(me.polygons), 1, np.int32)
        me.polygons.foreach_set("material_index", np.array(table, np.int32)[np.clip(idx, 0, len(table) - 1)])
        bm.from_mesh(me)
    joined = bpy.data.meshes.new(name)
    bm.to_mesh(joined)
    bm.free()
    for m, _ in mats:
        joined.materials.append(m)
    joined.calc_loop_triangles()
    total = len(joined.loop_triangles)
    if total == 0:
        return None
    near = simplified(joined, budget[0])
    baked, frames, converted = -1, 1, False
    for (m, _), i in zip(mats, infos):
        i["look"] = not i["builtin"] and (i["role"] in {"", "water"} or re.match(r"k\d", i["role"]) is not None) and convertible(m)
        if i["look"]:
            i["complex"] = converted = True
    if any(i["complex"] for i in infos):
        ob = bpy.data.objects.new(name, near)
        bpy.context.scene.collection.objects.link(ob)
        bpy.context.view_layer.update()
        for o in bpy.context.view_layer.objects:
            o.select_set(False)
        ob.select_set(True)
        bpy.context.view_layer.objects.active = ob
        near.uv_layers.new(name="OGE_bake", do_init=True)
        near.uv_layers.active = near.uv_layers["OGE_bake"]
        bpy.ops.object.mode_set(mode="EDIT")
        bpy.ops.mesh.select_all(action="SELECT")
        bpy.ops.uv.smart_project(angle_limit=math.radians(66), island_margin=0.01)
        bpy.ops.object.mode_set(mode="OBJECT")
        if converted:
            baked, frames = bake_look(ob, "OGE_bake")
        if baked < 0:
            converted = False
            baked = bake(ob, "OGE_bake", MAX_IMAGE)
        near = ob.data.copy()
        bpy.data.objects.remove(ob)
    for i in infos:
        if i["builtin"]:
            i["id"] = add_material(i["name"], int(next(m for (m, _), q in zip(mats, infos) if q is i)["oge_layer"]), i["role"], [1, 1, 1], 0.0, -1)
        else:
            img = baked if i["complex"] else (add_image(i["image"]) if i["image"] else -1)
            role = i["role"]
            if converted and i["look"]:  # "anim:<frames>:<tenths of a second>:<shiny>"
                shiny = look_of(next(m for (m, _), q in zip(mats, infos) if q is i))[0] > 0.3
                role = "anim:%d:%d:%d" % (frames, max(1, min(255, round(float(CONVERT.get("seconds", 3.0)) * 10))), shiny)
            i["id"] = add_material(i["name"], -1, role, i["color"], i["emission"], img)
    lods = [extract(near, infos, baked >= 0)]
    lods.append(extract(simplified(near, budget[1]), infos, baked >= 0))
    if total > budget[0] * 1.1:
        messages.append("'%s': simplificado de %d a %d triangulos" % (name, total, len(lods[0][1])))
    return name, lods


def merge(new_blend, out_blend):
    """Adds to the open base the slots of new_blend it does not have yet, to the right of everything."""
    have = {c["oge_slot"] for c in bpy.data.collections if "oge_slot" in c}
    with bpy.data.libraries.load(new_blend) as (src, dst):
        dst.collections = list(src.collections)
    scene = bpy.context.scene
    right = max((o.matrix_world.translation.x + max(o.dimensions) for o in scene.objects), default=0.0) + 2.0
    labels = next((c for c in bpy.data.collections if c.name.startswith("Nombres") and c not in dst.collections), None)
    added = 0
    for c in dst.collections:
        if c is None or "oge_slot" not in c or c["oge_slot"] in have:
            continue
        group_name = next((g.name for g in dst.collections if g is not None and c.name in g.children), "Nuevos")
        group = next((g for g in scene.collection.children if g.name.split(".")[0] == group_name.split(".")[0]), None)
        if group is None:
            group = bpy.data.collections.new(group_name.split(".")[0])
            scene.collection.children.link(group)
        group.children.link(c)
        width = 0.0
        for o in c.all_objects:
            lo = min((v[0] for v in o.bound_box), default=0.0)
            o.location.x = right - lo
            o.location.y = 0.0
            width = max(width, max(o.dimensions[0], 0.5))
        if labels is not None:
            cu = bpy.data.curves.new(c.name, "FONT")
            cu.body = c.name
            cu.size = 0.25
            ob = bpy.data.objects.new(c.name, cu)
            ob.location = (right, -0.8, 0.01)
            ob.hide_select = True
            labels.objects.link(ob)
        right += width + 1.0
        added += 1
    # Materials that came twice: the copy of the base is used
    for m in list(bpy.data.materials):
        if "oge_role" not in m or "." not in m.name:
            continue
        twin = next((o for o in bpy.data.materials if o is not m and o.name == m.name.rsplit(".", 1)[0] and o.get("oge_role") == m.get("oge_role")), None)
        if twin is not None:
            m.user_remap(twin)
    for c in dst.collections:  # What was loaded and not used
        if c is not None and c.users == 0:
            bpy.data.collections.remove(c)
    bpy.data.orphans_purge(do_recursive=True)
    bpy.context.preferences.filepaths.save_version = 0
    bpy.ops.wm.save_as_mainfile(filepath=out_blend, compress=True, copy=True)
    print("OGE: %d nuevos" % added)


def read(out_path):
    scene = bpy.context.scene
    with open(out_path + ".keys", "w", encoding="utf-8") as f:  # Every slot of the file, changed or not
        f.write("\n".join(c["oge_slot"] for c in bpy.data.collections if "oge_slot" in c))
    if bpy.context.mode != "OBJECT" and bpy.context.view_layer.objects.active:
        bpy.ops.object.mode_set(mode="OBJECT")

    def show(lc):
        lc.exclude = False
        lc.hide_viewport = False
        lc.collection.hide_viewport = False
        for c in lc.children:
            show(c)
    show(bpy.context.view_layer.layer_collection)  # What is hidden while working still counts
    for o in bpy.context.view_layer.objects:
        o.hide_viewport = False
        o.hide_set(False)
    bpy.context.view_layer.update()
    dg = bpy.context.evaluated_depsgraph_get()

    # Geometry that other objects create with instances
    extra = {}
    for inst in dg.object_instances:
        if inst.is_instance and inst.parent is not None and inst.object.type in GEOMETRY:
            extra.setdefault(inst.parent.original.name, []).append((inst.object.original.name, inst.matrix_world.copy()))

    def pieces(obj, origin):
        res = []
        to = Matrix.Translation(-origin)

        def one(o, matrix):
            me = bpy.data.meshes.new_from_object(o.evaluated_get(dg), preserve_all_data_layers=True, depsgraph=dg)
            if me is not None and len(me.polygons):
                res.append((me, to @ matrix, [s.material for s in o.material_slots], o.name))
        if obj.type in GEOMETRY:
            one(obj, obj.matrix_world)
        for name, matrix in extra.get(obj.name, []):
            one(bpy.data.objects[name], matrix)
        return res

    def models_of(coll):
        """[(name, root object or None, objects)]"""
        res = []
        here = set(coll.objects)
        for o in sorted(coll.objects, key=lambda o: o.name):
            if o.parent in here or (o.type not in GEOMETRY and o.type != "EMPTY" and o.type != "ARMATURE"):
                continue
            family = [o] + [c for c in o.children_recursive]
            if any(f.type in GEOMETRY or f.name in extra for f in family):
                res.append((o.name, o, family))
        for c in sorted(coll.children, key=lambda c: c.name):
            objs = [o for o in c.all_objects]
            if any(o.type in GEOMETRY or o.name in extra for o in objs):
                res.append((c.name, None, objs))
        return res

    work, textures = [], []
    for coll in bpy.data.collections:
        if "oge_slot" in coll:
            originals, own = 0, []
            for name, root, family in models_of(coll):
                if root is not None and len(family) == 1 and "oge_hash" in root and root["oge_hash"] == object_hash(root, dg):
                    originals |= 1 << int(root["oge_variant"])
                    continue
                origin = root.matrix_world.translation.copy() if root is not None else Vector((0, 0, 0))
                own.append((name, [p for o in family for p in pieces(o, origin)]))
            if own or originals != (1 << int(coll["oge_total"])) - 1:
                if own or originals:  # An empty collection means the built-in assets
                    work.append((coll["oge_slot"], originals, own, list(coll["oge_budget"])))
        elif "oge_texture" in coll:
            for o in sorted(coll.all_objects, key=lambda o: o.name):
                if o.type == "MESH" and not ("oge_hash" in o and o["oge_hash"] == object_hash(o, dg)):
                    textures.append((coll["oge_texture"], o.name, o.active_material, o.name))

    slots = []
    for key, originals, own, budget in work:
        models = []
        for name, parts in own:
            try:
                m = build_model(name, parts, budget)
                if m:
                    models.append(m)
            except Exception as ex:
                messages.append("No se pudo leer '%s': %s" % (name, ex))
        if models or originals:
            slots.append((key, originals, models))
    tex = []
    for key, name, mat, obj in textures:
        d = describe(mat)
        if d["complex"]:
            o = bpy.data.objects[obj]
            ob = bpy.data.objects.new("plano", o.data.copy())
            scene.collection.objects.link(ob)
            bpy.context.view_layer.update()
            if not ob.data.uv_layers:
                ob.data.uv_layers.new(name="UVMap")
            i = bake(ob, ob.data.uv_layers[0].name, MAX_IMAGE)
            bpy.data.objects.remove(ob)
        elif d["image"]:
            i = add_image(d["image"])
        else:
            c = [int(max(0.0, min(1.0, v)) * 255 + 0.5) for v in d["color"]] + [255]
            i = add_pixels(repr(c), np.tile(np.array(c, np.uint8), (8, 8, 1)))
        if i >= 0:
            tex.append((key, i))

    if not slots and not tex:  # Everything is still the built-in style
        open(out_path, "wb").close()
        return
    b = bytearray()

    def u32(v):
        b.extend(struct.pack("<I", v & 0xFFFFFFFF))

    def text(s):
        e = s.encode("utf-8")[:400]
        u32(len(e))
        b.extend(e)
    u32(len(out_images))
    for w, h, cut, data in out_images:
        u32(w), u32(h), u32(cut), u32(len(data))
        b.extend(data)
    u32(len(out_materials))
    for name, layer, role, color, emission, image in out_materials:
        text(name)
        text(role)
        b.extend(struct.pack("<iffffi", layer, color[0], color[1], color[2], emission, image))
    u32(len(slots))
    for key, originals, models in slots:
        text(key)
        u32(originals)
        u32(len(models))
        for name, lods in models:
            text(name)
            for v, m in lods:
                u32(len(m))
                b.extend(v.astype("<f4").tobytes())
                b.extend(m.astype("<i4").tobytes())
    u32(len(tex))
    for key, i in tex:
        text(key)
        u32(i)
    u32(len(messages))
    for m in messages:
        text(m)
    with open(out_path, "wb") as f:
        f.write(b"OGEK" + struct.pack("<II", VERSION, len(b)) + zlib.compress(bytes(b), 6))


if __name__ == "__main__":
    try:
        a = sys.argv[sys.argv.index("--") + 1:]
        if a[0] == "create":
            create(a[1], a[2])
        elif a[0] == "merge":
            merge(a[1], a[2])
        else:
            if len(a) > 2:
                import json
                with open(a[2], encoding="utf-8-sig") as f:
                    CONVERT = json.load(f)
            read(a[1])
    except Exception:
        import traceback
        traceback.print_exc()
        sys.stdout.flush()
        os._exit(1)
