"""Changes the Blender base of Extras Animados the way a user would.

  blender -b --factory-startup "<project> - Base Extras.blend" --python extras_base_style.py

Sword: its model is replaced by an own one (a long red blade that shines, with a dark grip).
Wings: a second, bigger model next to the original, with the "OGE ..." materials.
Makes the base of demo_scenes/extras_2_base_blender.oge and is used by the self test.
"""
import bmesh
import bpy


def material(name, color, emission=0.0):
    m = bpy.data.materials.new(name)
    m.use_nodes = True
    b = next(n for n in m.node_tree.nodes if n.type == "BSDF_PRINCIPLED")
    b.inputs["Base Color"].default_value = (*color, 1.0)
    if emission:
        b.inputs["Emission Color"].default_value = (*color, 1.0)
        b.inputs["Emission Strength"].default_value = emission
    return m


def box(name, lo, hi, mat):
    me = bpy.data.meshes.new(name)
    bm = bmesh.new()
    bmesh.ops.create_cube(bm, size=1.0)
    for v in bm.verts:
        v.co.x = lo[0] + (v.co.x + 0.5) * (hi[0] - lo[0])
        v.co.y = lo[1] + (v.co.y + 0.5) * (hi[1] - lo[1])
        v.co.z = lo[2] + (v.co.z + 0.5) * (hi[2] - lo[2])
    bm.to_mesh(me)
    bm.free()
    me.materials.append(mat)
    return bpy.data.objects.new(name, me)


def slot(key):
    return next(c for c in bpy.data.collections if c.get("oge_slot") == key)


sword = slot("weapon/1")
x = 0.0
for o in list(sword.objects):
    x = o.location.x
    bpy.data.objects.remove(o)
blade = box("Hoja roja", (-0.035, -0.012, 0.12), (0.035, 0.012, 1.25), material("Rojo brillante", (0.9, 0.08, 0.05), 3.0))
grip = box("Mango negro", (-0.02, -0.02, -0.14), (0.02, 0.02, 0.12), material("Cuero", (0.05, 0.04, 0.04)))
guard = box("Guarda", (-0.13, -0.025, 0.1), (0.13, 0.025, 0.14), material("Oro", (0.9, 0.65, 0.2)))
for o in (blade, grip, guard):
    sword.objects.link(o)
for o in (grip, guard):
    o.parent = blade
blade.location.x = x

wings = slot("ornament/1")
original = wings.objects[0]
bigger = bpy.data.objects.new("Alas grandes", original.data.copy())
bigger.scale = (1.5, 1.5, 1.5)
bigger.location = original.location
bigger.location.x += original.dimensions.x + 1.0
wings.objects.link(bigger)

bpy.ops.wm.save_mainfile()
