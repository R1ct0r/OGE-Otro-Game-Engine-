"""
OGE Blender FBX Bridge
Imports Mixamo / Blender rigged characters (.fbx) and folders of Mixamo animations (.fbx)
into OGE Z-up metric coordinates cleanly.
"""
import math
import os
import struct
import sys
import bpy
from mathutils import Matrix, Quaternion, Vector


def _rigid_world_trs(mat_world: Matrix):
    loc = mat_world.to_translation()
    rot_q = mat_world.to_3x3().normalized().to_quaternion().normalized()
    return Vector((loc.x, loc.y, loc.z)), rot_q


def _mat_from_trs(pos: Vector, rot_q: Quaternion) -> Matrix:
    m = rot_q.to_matrix().to_4x4()
    m.translation = pos
    return m


def _classify_bone_region(name: str) -> int:
    low = name.lower()
    if any(k in low for k in ("upleg", "leg", "thigh", "calf", "shin", "foot", "toe", "ankle")):
        return 4 if ("left" in low or "_l" in low or ".l" in low) else 5
    if any(k in low for k in ("shoulder", "arm", "forearm", "hand", "thumb", "index", "middle", "ring", "pinky")):
        return 2 if ("left" in low or "_l" in low or ".l" in low) else 3
    if any(k in low for k in ("spine", "chest", "neck", "head")):
        return 1
    return 0


def _material_base_color(mat) -> tuple:
    if mat is None:
        return (0.78, 0.78, 0.80)
    if getattr(mat, "use_nodes", False) and mat.node_tree:
        for node in mat.node_tree.nodes:
            if node.type == "BSDF_PRINCIPLED":
                bc = node.inputs.get("Base Color")
                if bc is not None:
                    c = bc.default_value
                    return (float(c[0]), float(c[1]), float(c[2]))
    dc = getattr(mat, "diffuse_color", (0.78, 0.78, 0.80, 1.0))
    return (float(dc[0]), float(dc[1]), float(dc[2]))


def export_character_fbx(fbx_path: str, out_path: str):
    bpy.ops.wm.read_factory_settings(use_empty=True)
    bpy.ops.import_scene.fbx(filepath=fbx_path, automatic_bone_orientation=False)

    armatures = [o for o in bpy.data.objects if o.type == "ARMATURE"]
    meshes = [o for o in bpy.data.objects if o.type == "MESH"]
    if not armatures or not meshes:
        raise RuntimeError("El archivo FBX no contiene un Armature y una Malla 3D riggeada.")

    arm = armatures[0]
    # Force REST pose before computing bind matrices and rest vertices so skinning matches inv_bind 1:1
    # even when Mixamo/Blender FBX files store an active T-pose in pose_position='POSE'.
    arm.data.pose_position = "REST"
    bpy.context.view_layer.update()

    # Prefer meshes bound to the armature so unrigged stray placeholder geometry (e.g. default Cube) is skipped.
    rigged_meshes = [
        o for o in meshes
        if any(m.type == "ARMATURE" for m in o.modifiers) or len(o.vertex_groups) > 0
    ]
    if rigged_meshes:
        meshes = rigged_meshes

    bones = list(arm.data.bones)
    bone_name_to_idx = {b.name: i for i, b in enumerate(bones)}

    arm_world = arm.matrix_world.copy()
    rest_world_mats = []
    rest_world_pos = []
    rest_world_rot = []

    for b in bones:
        bw = arm_world @ b.matrix_local
        pos, rot = _rigid_world_trs(bw)
        rest_world_pos.append(pos)
        rest_world_rot.append(rot)
        rest_world_mats.append(_mat_from_trs(pos, rot))

    depsgraph = bpy.context.evaluated_depsgraph_get()
    vertices_packed = []
    bmin = [1e9, 1e9, 1e9]
    bmax = [-1e9, -1e9, -1e9]

    for mobj in meshes:
        eval_obj = mobj.evaluated_get(depsgraph)
        me = eval_obj.to_mesh()
        me.calc_loop_triangles()

        m_world = mobj.matrix_world.copy()
        n_mat = m_world.to_3x3().inverted().transposed()
        mat_colors = [_material_base_color(m) for m in me.materials] if len(me.materials) > 0 else [(0.78, 0.78, 0.80)]

        # Precompute top 4 normalized skin weights per vertex
        v_skin = []
        vgroups = mobj.vertex_groups
        for v in me.vertices:
            pairs = []
            for g in v.groups:
                if 0 <= g.group < len(vgroups):
                    bname = vgroups[g.group].name
                    if bname in bone_name_to_idx and g.weight > 1e-5:
                        pairs.append((bone_name_to_idx[bname], float(g.weight)))
            pairs.sort(key=lambda x: x[1], reverse=True)
            pairs = pairs[:4]
            wsum = sum(p[1] for p in pairs)
            ids = [0, 0, 0, 0]
            ws = [0.0, 0.0, 0.0, 0.0]
            if wsum > 1e-6:
                for k, (bid, w) in enumerate(pairs):
                    ids[k] = bid
                    ws[k] = w / wsum
            else:
                ws[0] = 1.0
            v_skin.append((ids, ws))

        for tri in me.loop_triangles:
            m_idx = tri.material_index if 0 <= tri.material_index < len(mat_colors) else 0
            col = mat_colors[m_idx]
            tri_n = (n_mat @ tri.normal).normalized()
            use_smooth = tri.use_smooth

            for loop_idx in tri.loops:
                vi = me.loops[loop_idx].vertex_index
                co = m_world @ me.vertices[vi].co
                no = (n_mat @ me.vertices[vi].normal).normalized() if use_smooth else tri_n
                if no.length < 1e-5:
                    no = Vector((0.0, 0.0, 1.0))

                for ax in range(3):
                    bmin[ax] = min(bmin[ax], float(co[ax]))
                    bmax[ax] = max(bmax[ax], float(co[ax]))

                ids, ws = v_skin[vi]
                vertices_packed.append((
                    float(co.x), float(co.y), float(co.z),
                    float(no.x), float(no.y), float(no.z),
                    float(col[0]), float(col[1]), float(col[2]),
                    ids[0], ids[1], ids[2], ids[3],
                    ws[0], ws[1], ws[2], ws[3]
                ))

        eval_obj.to_mesh_clear()

    if not vertices_packed:
        raise RuntimeError("No se encontraron triangulos en el personaje FBX.")

    char_name = os.path.splitext(os.path.basename(fbx_path))[0].encode("utf-8")

    with open(out_path, "wb") as f:
        f.write(b"OGEC")
        f.write(struct.pack("<I", 1))
        f.write(struct.pack("<I", len(char_name)))
        f.write(char_name)
        f.write(struct.pack("<6f", bmin[0], bmin[1], bmin[2], bmax[0], bmax[1], bmax[2]))
        f.write(struct.pack("<I", len(bones)))

        for i, b in enumerate(bones):
            bname_bytes = b.name.encode("utf-8")
            pidx = bone_name_to_idx[b.parent.name] if b.parent and b.parent.name in bone_name_to_idx else -1
            if pidx >= 0:
                local_m = rest_world_mats[pidx].inverted() @ rest_world_mats[i]
                lpos, lrot = _rigid_world_trs(local_m)
            else:
                lpos, lrot = rest_world_pos[i], rest_world_rot[i]
            inv_bind = rest_world_mats[i].inverted()
            region = _classify_bone_region(b.name)

            f.write(struct.pack("<I", len(bname_bytes)))
            f.write(bname_bytes)
            f.write(struct.pack("<iB", pidx, region))
            f.write(struct.pack("<3f4f", lpos.x, lpos.y, lpos.z, lrot.w, lrot.x, lrot.y, lrot.z))
            # Column-major 4x4 for GLM
            for col_idx in range(4):
                for row_idx in range(4):
                    f.write(struct.pack("<f", float(inv_bind[row_idx][col_idx])))

        f.write(struct.pack("<I", len(vertices_packed)))
        for vp in vertices_packed:
            f.write(struct.pack("<9f4i4f", *vp))


def export_animations_fbx(fbx_paths: list, target_bone_names: list, out_path: str):
    clips_data = []
    target_set = set(target_bone_names)

    for fbx_path in fbx_paths:
        try:
            bpy.ops.wm.read_factory_settings(use_empty=True)
            bpy.ops.import_scene.fbx(filepath=fbx_path, automatic_bone_orientation=False)

            arms = [o for o in bpy.data.objects if o.type == "ARMATURE"]
            if not arms:
                continue
            arm = arms[0]
            act = arm.animation_data.action if arm.animation_data else None
            if not act:
                continue

            f_start = int(math.floor(act.frame_range[0]))
            f_end = int(math.ceil(act.frame_range[1]))
            if f_end <= f_start:
                f_end = f_start + 1
            fps = float(bpy.context.scene.render.fps)
            frame_count = (f_end - f_start) + 1

            arm_world = arm.matrix_world.copy()
            pbones = arm.pose.bones
            anim_bone_map = {}
            for tname in target_bone_names:
                if tname in pbones:
                    anim_bone_map[tname] = pbones[tname]
                else:
                    short = tname.split(":")[-1].lower()
                    for pb in pbones:
                        if pb.name.split(":")[-1].lower() == short:
                            anim_bone_map[tname] = pb
                            break

            if not anim_bone_map:
                continue

            frames_poses = []
            rhand_head_dists = []

            for fr in range(f_start, f_end + 1):
                bpy.context.scene.frame_set(fr)
                world_mats = {}
                for pb in pbones:
                    pos, rot = _rigid_world_trs(arm_world @ pb.matrix)
                    world_mats[pb.name] = _mat_from_trs(pos, rot)

                frame_bones = []
                for tname in target_bone_names:
                    pb = anim_bone_map.get(tname)
                    if pb is None:
                        frame_bones.append((0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, False))
                        continue
                    if pb.parent and pb.parent.name in world_mats:
                        local_m = world_mats[pb.parent.name].inverted() @ world_mats[pb.name]
                    else:
                        local_m = world_mats[pb.name]
                    lpos, lrot = _rigid_world_trs(local_m)
                    frame_bones.append((lpos.x, lpos.y, lpos.z, lrot.w, lrot.x, lrot.y, lrot.z, True))
                frames_poses.append(frame_bones)

                rh = None
                hd = None
                for pb in pbones:
                    ln = pb.name.lower()
                    if "righthand" in ln and rh is None:
                        rh = world_mats[pb.name].to_translation()
                    elif "head" in ln and "top" not in ln and hd is None:
                        hd = world_mats[pb.name].to_translation()
                if rh is not None and hd is not None:
                    rhand_head_dists.append((rh - hd).length)

            clip_name = os.path.splitext(os.path.basename(fbx_path))[0]
            suggested_hold = -1.0
            if len(rhand_head_dists) >= 20:
                i0 = max(2, int(len(rhand_head_dists) * 0.25))
                i1 = min(len(rhand_head_dists) - 4, int(len(rhand_head_dists) * 0.72))
                if i1 > i0:
                    best_i = min(range(i0, i1), key=lambda idx: rhand_head_dists[idx])
                    suggested_hold = float(best_i)

            clips_data.append((clip_name, fps, frame_count, suggested_hold, frames_poses))
        except Exception:
            continue

    with open(out_path, "wb") as f:
        f.write(b"OGEA")
        f.write(struct.pack("<II", 1, len(clips_data)))
        f.write(struct.pack("<I", len(target_bone_names)))
        for clip_name, fps, frame_count, suggested_hold, frames_poses in clips_data:
            nb = clip_name.encode("utf-8")
            f.write(struct.pack("<I", len(nb)))
            f.write(nb)
            f.write(struct.pack("<fIf", fps, frame_count, suggested_hold))
            for frame_bones in frames_poses:
                for (px, py, pz, qw, qx, qy, qz, has_track) in frame_bones:
                    f.write(struct.pack("<3f4fB", px, py, pz, qw, qx, qy, qz, 1 if has_track else 0))


def main():
    args = sys.argv[sys.argv.index("--") + 1:]
    mode = args[0]
    if mode == "--character":
        export_character_fbx(args[1], args[2])
    elif mode == "--animations":
        out_path = args[1]
        req_file = args[2]
        with open(req_file, "r", encoding="utf-8") as rf:
            lines = [line.strip() for line in rf if line.strip()]
        bone_count = int(lines[0])
        bone_names = lines[1:1 + bone_count]
        fbx_paths = lines[1 + bone_count:]
        export_animations_fbx(fbx_paths, bone_names, out_path)
    else:
        raise RuntimeError(f"Modo desconocido: {mode}")


if __name__ == "__main__":
    main()
