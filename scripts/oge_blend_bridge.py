import bpy
import math
import struct
import sys

MAGIC = b"OGEB"
VERSION = 2

SHAPE_MESH = 4
SHAPE_CURVE = 5
SHAPE_EMPTY = 6

MOTION_STATIC = 0
MOTION_DYNAMIC = 1
MOTION_KINEMATIC = 2

INTERP_CONSTANT = 0
INTERP_LINEAR = 1
INTERP_BEZIER = 2

PROP_LOCATION = 0
PROP_ROTATION_EULER = 1
PROP_ROTATION_QUAT = 2
PROP_SCALE = 3
PROP_COLOR = 4
PROP_PATH_EVAL_TIME = 5

CONSTRAINT_MAP = {
    "COPY_LOCATION": 0,
    "COPY_ROTATION": 1,
    "COPY_SCALE": 2,
    "COPY_TRANSFORMS": 3,
    "TRACK_TO": 4,
    "DAMPED_TRACK": 5,
    "LIMIT_LOCATION": 6,
    "LIMIT_ROTATION": 7,
    "FOLLOW_PATH": 8,
    "CHILD_OF": 9,
}

TRACK_AXIS_MAP = {
    "TRACK_X": 0,
    "TRACK_Y": 1,
    "TRACK_Z": 2,
    "TRACK_NEGATIVE_X": 3,
    "TRACK_NEGATIVE_Y": 4,
    "TRACK_NEGATIVE_Z": 5,
    "FORWARD_X": 0,
    "FORWARD_Y": 1,
    "FORWARD_Z": 2,
}

UP_AXIS_MAP = {
    "UP_X": 0,
    "UP_Y": 1,
    "UP_Z": 2,
}


def pack_str(s: str) -> bytes:
    b = s.encode("utf-8")
    return struct.pack("<I", len(b)) + b


def get_action_fcurves(anim_data):
    if not anim_data or not anim_data.action:
        return []
    action = anim_data.action
    if hasattr(action, "fcurves") and action.fcurves is not None:
        return list(action.fcurves)
    result = []
    if hasattr(action, "layers"):
        slot = getattr(anim_data, "action_slot", None)
        for layer in action.layers:
            for strip in layer.strips:
                bag = None
                if hasattr(strip, "channelbag") and slot is not None:
                    try:
                        bag = strip.channelbag(slot)
                    except Exception:
                        bag = None
                if bag is None and hasattr(strip, "channelbags") and len(strip.channelbags) > 0:
                    bag = strip.channelbags[0]
                if bag is not None and hasattr(bag, "fcurves"):
                    result.extend(bag.fcurves)
    return result


def map_data_path(data_path: str):
    if data_path == "location":
        return PROP_LOCATION
    if data_path == "rotation_euler":
        return PROP_ROTATION_EULER
    if data_path == "rotation_quaternion":
        return PROP_ROTATION_QUAT
    if data_path == "scale":
        return PROP_SCALE
    if data_path == "color":
        return PROP_COLOR
    if data_path == "eval_time":
        return PROP_PATH_EVAL_TIME
    return None


def map_interp(interp: str) -> int:
    if interp == "CONSTANT":
        return INTERP_CONSTANT
    if interp == "BEZIER":
        return INTERP_BEZIER
    return INTERP_LINEAR


def extract_fcurve_samples(fc, frame_start: float, frame_end: float):
    # If FCurve uses modifiers (e.g. GENERATOR from "Animate Path") or has no keyframe points, sample via fc.evaluate()
    if len(fc.modifiers) > 0 or len(fc.keyframe_points) == 0:
        is_linear_gen = (
            len(fc.modifiers) == 1
            and fc.modifiers[0].type == "GENERATOR"
            and getattr(fc.modifiers[0], "poly_order", 1) <= 1
            and not getattr(fc.modifiers[0], "use_restricted_range", False)
        )
        if is_linear_gen:
            return [
                (frame_start, float(fc.evaluate(frame_start)), INTERP_LINEAR, frame_start, 0.0, frame_start, 0.0),
                (frame_end, float(fc.evaluate(frame_end)), INTERP_LINEAR, frame_end, 0.0, frame_end, 0.0),
            ]
        kps = []
        f0 = int(math.floor(frame_start))
        f1 = int(math.ceil(frame_end))
        for f in range(f0, f1 + 1):
            val = float(fc.evaluate(float(f)))
            kps.append((float(f), val, INTERP_LINEAR, float(f), val, float(f), val))
        return kps

    kps = []
    for kp in fc.keyframe_points:
        kps.append((
            float(kp.co[0]),
            float(kp.co[1]),
            map_interp(kp.interpolation),
            float(kp.handle_left[0]),
            float(kp.handle_left[1]),
            float(kp.handle_right[0]),
            float(kp.handle_right[1]),
        ))
    return kps


def get_object_color(obj):
    if obj.material_slots and obj.material_slots[0].material:
        mat = obj.material_slots[0].material
        if mat.use_nodes and mat.node_tree:
            for node in mat.node_tree.nodes:
                if node.type == "BSDF_PRINCIPLED" and "Base Color" in node.inputs:
                    c = node.inputs["Base Color"].default_value
                    return (float(c[0]), float(c[1]), float(c[2]))
        c = mat.diffuse_color
        return (float(c[0]), float(c[1]), float(c[2]))
    c = obj.color
    return (float(c[0]), float(c[1]), float(c[2]))


# UVs per extracted triangle list, keyed by id() of the list (lists stay alive in the asset table).
_TRI_UVS = {}


def extract_mesh_triangles(mesh):
    tri_verts = []
    if mesh is None or len(mesh.polygons) == 0:
        return tri_verts
    mesh.calc_loop_triangles()
    verts = mesh.vertices
    polys = mesh.polygons
    uv_layer = None
    try:
        if mesh.uv_layers is not None and len(mesh.uv_layers) > 0:
            uv_layer = mesh.uv_layers.active or mesh.uv_layers[0]
    except Exception:
        uv_layer = None
    uvs = [] if uv_layer is not None else None
    for tri in mesh.loop_triangles:
        poly = polys[tri.polygon_index]
        use_smooth = poly.use_smooth
        flat_n = poly.normal
        for corner, vi in enumerate(tri.vertices):
            v = verts[vi]
            n = v.normal if use_smooth else flat_n
            tri_verts.append((
                float(v.co.x), float(v.co.y), float(v.co.z),
                float(n.x), float(n.y), float(n.z),
            ))
            if uvs is not None:
                uv = uv_layer.data[tri.loops[corner]].uv
                uvs.append((float(uv[0]), float(uv[1])))
    if uvs is not None and len(uvs) == len(tri_verts):
        _TRI_UVS[id(tri_verts)] = (tri_verts, uvs)  # keep the list alive so its id() is never reused
    return tri_verts
    mesh.calc_loop_triangles()
    verts = mesh.vertices
    polys = mesh.polygons
    for tri in mesh.loop_triangles:
        poly = polys[tri.polygon_index]
        use_smooth = poly.use_smooth
        flat_n = poly.normal
        for vi in tri.vertices:
            v = verts[vi]
            n = v.normal if use_smooth else flat_n
            tri_verts.append((
                float(v.co.x), float(v.co.y), float(v.co.z),
                float(n.x), float(n.y), float(n.z),
            ))
    return tri_verts


def extract_curve_path_points(eval_obj, edge_verts):
    if eval_obj.type == "CURVE" and hasattr(eval_obj.data, "splines") and len(eval_obj.data.splines) > 0:
        spline = eval_obj.data.splines[0]
        if spline.type == "POLY":
            pts = [(float(p.co.x), float(p.co.y), float(p.co.z)) for p in spline.points]
            return pts, bool(spline.use_cyclic_u)
        if spline.type == "NURBS":
            pts = [(float(p.co.x), float(p.co.y), float(p.co.z)) for p in spline.points]
            return pts, bool(spline.use_cyclic_u)
        if spline.type == "BEZIER" and len(spline.bezier_points) >= 2:
            from mathutils.geometry import interpolate_bezier
            pts = []
            res = max(4, spline.resolution_u)
            bpts = spline.bezier_points
            count = len(bpts)
            cyclic = bool(spline.use_cyclic_u)
            # Blender FollowPath on cyclic Bezier starts at last point (-1 -> 0 -> 1 -> ...)
            start_idx = (count - 1) if cyclic else 0
            segs = count if cyclic else (count - 1)
            for s in range(segs):
                i0 = (start_idx + s) % count
                i1 = (start_idx + s + 1) % count
                p0 = bpts[i0]
                p1 = bpts[i1]
                sub = interpolate_bezier(p0.co, p0.handle_right, p1.handle_left, p1.co, res + 1)
                if s > 0 and len(sub) > 0:
                    sub = sub[1:]
                for p in sub:
                    pts.append((float(p.x), float(p.y), float(p.z)))
            return pts, cyclic

    if len(edge_verts) > 0:
        return edge_verts, False
    return [], False


def has_animated_geometry(obj) -> bool:
    for m in obj.modifiers:
        if m.type == "NODES" and m.node_group:
            ng = m.node_group
            if ng.animation_data and (ng.animation_data.action or len(ng.animation_data.drivers) > 0):
                return True
            for n in ng.nodes:
                if n.type in {"OBJECT_INFO", "COLLECTION_INFO", "SCENE_TIME"}:
                    return True
    if obj.animation_data:
        for d in obj.animation_data.drivers:
            if d.data_path.startswith("modifiers[") or "shape_keys" in d.data_path:
                return True
        for fc in get_action_fcurves(obj.animation_data):
            if fc.data_path.startswith("modifiers[") or "shape_keys" in fc.data_path:
                return True
    if obj.type == "MESH" and obj.data and getattr(obj.data, "shape_keys", None):
        sk = obj.data.shape_keys
        if sk.animation_data and (sk.animation_data.action or len(sk.animation_data.drivers) > 0):
            return True
    return False


def mat4_to_cols(m):
    return (
        float(m[0][0]), float(m[1][0]), float(m[2][0]), float(m[3][0]),
        float(m[0][1]), float(m[1][1]), float(m[2][1]), float(m[3][1]),
        float(m[0][2]), float(m[1][2]), float(m[2][2]), float(m[3][2]),
        float(m[0][3]), float(m[1][3]), float(m[2][3]), float(m[3][3]),
    )


def export_blend_to_ogeb(output_path: str):
    scene = bpy.context.scene
    fps = float(scene.render.fps) / max(float(scene.render.fps_base), 1e-5)
    frame_start = float(scene.frame_start)
    frame_end = float(scene.frame_end)
    frame_current = float(scene.frame_current)
    orig_frame = scene.frame_current

    supported_types = {"MESH", "CURVE", "SURFACE", "FONT", "META", "EMPTY"}
    objects = [o for o in scene.objects if o.type in supported_types and not o.hide_viewport]

    # Global asset registry (1-based IDs) so prototypes & meshes are shared efficiently
    assets = []  # list of (tri_verts, curve_segs, curve_path, curve_closed)
    proto_cache = {}  # signature -> asset_id
    ptr_cache = {}    # (frame_idx, data_ptr) -> asset_id

    def register_asset(tri_verts, curve_segs, curve_path, curve_closed):
        assets.append((tri_verts, curve_segs, curve_path, curve_closed))
        return len(assets)

    def get_or_register_instance_proto(inst_obj, frame_key):
        data = getattr(inst_obj, "data", None)
        if data is None:
            return 0
        ptr_key = (frame_key, data.as_pointer())
        cached_ptr = ptr_cache.get(ptr_key)
        if cached_ptr is not None:
            return cached_ptr

        mesh = inst_obj.to_mesh()
        if mesh is None or len(mesh.polygons) == 0:
            if mesh is not None:
                inst_obj.to_mesh_clear()
            ptr_cache[ptr_key] = 0
            return 0
        v0 = mesh.vertices[0].co if len(mesh.vertices) > 0 else (0.0, 0.0, 0.0)
        sig = (len(mesh.vertices), len(mesh.polygons), round(float(v0[0]), 4), round(float(v0[1]), 4), round(float(v0[2]), 4))
        cached = proto_cache.get(sig)
        if cached is not None:
            inst_obj.to_mesh_clear()
            ptr_cache[ptr_key] = cached
            return cached
        tris = extract_mesh_triangles(mesh)
        inst_obj.to_mesh_clear()
        if not tris:
            ptr_cache[ptr_key] = 0
            return 0
        aid = register_asset(tris, [], [], False)
        proto_cache[sig] = aid
        ptr_cache[ptr_key] = aid
        return aid

    # Per-object geometry capture containers
    obj_primary_asset = {o.name: 0 for o in objects}
    obj_shape_type = {o.name: SHAPE_EMPTY for o in objects}
    obj_instance_frames = {o.name: [] for o in objects}  # list of (frame, proto_id, flat_mat_floats)
    obj_mesh_frames = {o.name: [] for o in objects}      # list of (frame, asset_id)

    anim_geom_objs = {o.name: o for o in objects if has_animated_geometry(o)}
    static_geom_objs = [o for o in objects if o.name not in anim_geom_objs]

    # 1. Extract static geometry / static Geometry Nodes instances at current frame
    depsgraph = bpy.context.evaluated_depsgraph_get()
    for obj in static_geom_objs:
        if obj.type == "EMPTY":
            continue
        eval_obj = obj.evaluated_get(depsgraph)
        tri_verts = []
        curve_segs = []
        curve_path = []
        curve_closed = False

        mesh = None
        try:
            mesh = eval_obj.to_mesh(preserve_all_data_layers=False, depsgraph=depsgraph)
        except Exception:
            mesh = None

        if mesh is not None:
            if len(mesh.polygons) > 0:
                obj_shape_type[obj.name] = SHAPE_MESH
                tri_verts = extract_mesh_triangles(mesh)
            elif len(mesh.edges) > 0:
                obj_shape_type[obj.name] = SHAPE_CURVE
                verts = mesh.vertices
                for edge in mesh.edges:
                    v0 = verts[edge.vertices[0]].co
                    v1 = verts[edge.vertices[1]].co
                    curve_segs.append((float(v0.x), float(v0.y), float(v0.z)))
                    curve_segs.append((float(v1.x), float(v1.y), float(v1.z)))

            if obj.type == "CURVE":
                edge_pts = [(float(v.co.x), float(v.co.y), float(v.co.z)) for v in mesh.vertices]
                curve_path, curve_closed = extract_curve_path_points(eval_obj, edge_pts)
                if obj_shape_type[obj.name] == SHAPE_EMPTY and len(curve_path) >= 2:
                    obj_shape_type[obj.name] = SHAPE_CURVE
                    for i in range(len(curve_path) - 1):
                        curve_segs.append(curve_path[i])
                        curve_segs.append(curve_path[i + 1])
                    if curve_closed:
                        curve_segs.append(curve_path[-1])
                        curve_segs.append(curve_path[0])
            eval_obj.to_mesh_clear()

        # Always check Geometry Nodes instances too (supports pure instance emitters AND Join Geometry hybrids)
        obj_inv = eval_obj.matrix_world.inverted()
        proto_id = 0
        flat_mats = []
        for inst in depsgraph.object_instances:
            if inst.is_instance and inst.parent and inst.parent.original == obj:
                pid = get_or_register_instance_proto(inst.object, -1)
                if pid != 0:
                    if proto_id == 0:
                        proto_id = pid
                    if pid == proto_id:
                        flat_mats.extend(mat4_to_cols(obj_inv @ inst.matrix_world))
        if proto_id != 0 and flat_mats:
            obj_shape_type[obj.name] = SHAPE_MESH
            raw_bytes = struct.pack(f"<{len(flat_mats)}f", *flat_mats)
            obj_instance_frames[obj.name].append((frame_start, proto_id, len(flat_mats) // 16, raw_bytes))

        if tri_verts or curve_segs or curve_path:
            obj_primary_asset[obj.name] = register_asset(tri_verts, curve_segs, curve_path, curve_closed)

    # 2. Sample animated Geometry Nodes / animated Modifiers / Shape Keys across timeline
    if anim_geom_objs:
        f0 = int(math.floor(frame_start))
        f1 = int(math.ceil(frame_end))
        for f in range(f0, f1 + 1):
            scene.frame_set(f)
            dg = bpy.context.evaluated_depsgraph_get()

            # Group instances per animated parent object
            per_obj_inv = {}
            per_obj_proto = {}
            per_obj_mats = {}
            for name, o in anim_geom_objs.items():
                eo = o.evaluated_get(dg)
                per_obj_inv[name] = eo.matrix_world.inverted()
                per_obj_proto[name] = 0
                per_obj_mats[name] = []

            ptr_cache.clear()
            for inst in dg.object_instances:
                if not (inst.is_instance and inst.parent):
                    continue
                pname = inst.parent.original.name
                if pname not in anim_geom_objs:
                    continue
                pid = get_or_register_instance_proto(inst.object, f)
                if pid == 0:
                    continue
                if per_obj_proto[pname] == 0:
                    per_obj_proto[pname] = pid
                if pid == per_obj_proto[pname]:
                    m = per_obj_inv[pname] @ inst.matrix_world
                    per_obj_mats[pname].append(m)

            for name, o in anim_geom_objs.items():
                eo = o.evaluated_get(dg)
                if per_obj_proto[name] != 0 and per_obj_mats[name]:
                    obj_shape_type[name] = SHAPE_MESH
                    mats = per_obj_mats[name]
                    # Pack all 4x4 matrices fast via numpy transpose (row-major -> column-major float32)
                    import numpy as np
                    arr = np.asarray(mats, dtype=np.float32).transpose(0, 2, 1).tobytes()
                    obj_instance_frames[name].append((float(f), per_obj_proto[name], len(mats), arr))
                else:
                    mesh = None
                    try:
                        mesh = eo.to_mesh(preserve_all_data_layers=False, depsgraph=dg)
                    except Exception:
                        mesh = None
                    if mesh is not None:
                        tris = extract_mesh_triangles(mesh)
                        eo.to_mesh_clear()
                        if tris:
                            obj_shape_type[name] = SHAPE_MESH
                            aid = register_asset(tris, [], [], False)
                            if obj_primary_asset[name] == 0:
                                obj_primary_asset[name] = aid
                            obj_mesh_frames[name].append((float(f), aid))

        scene.frame_set(orig_frame)

    # 3. Serialize .ogeb v2 payload
    buf = bytearray()
    buf += MAGIC
    buf += struct.pack("<I", VERSION)
    buf += pack_str(scene.name or "Escena Blender")
    buf += struct.pack("<ffff", frame_start, frame_end, frame_current, fps)

    # Write shared MeshAsset table
    buf += struct.pack("<I", len(assets))
    for tri_verts, curve_segs, curve_path, curve_closed in assets:
        buf += struct.pack("<I", len(tri_verts))
        if tri_verts:
            flat = [x for v in tri_verts for x in v]
            buf += struct.pack(f"<{len(flat)}f", *flat)
        buf += struct.pack("<I", len(curve_segs))
        if curve_segs:
            flat = [x for p in curve_segs for x in p]
            buf += struct.pack(f"<{len(flat)}f", *flat)
        buf += struct.pack("<I?", len(curve_path), curve_closed)
        if curve_path:
            flat = [x for p in curve_path for x in p]
            buf += struct.pack(f"<{len(flat)}f", *flat)

    # Write objects
    buf += struct.pack("<I", len(objects))
    for obj in objects:
        parent_name = obj.parent.name if obj.parent else ""
        pi_cols = mat4_to_cols(obj.matrix_parent_inverse)

        loc = obj.location
        if obj.rotation_mode == "QUATERNION":
            euler = obj.rotation_quaternion.to_euler("XYZ")
            quat = obj.rotation_quaternion
            has_quat = True
        else:
            euler = obj.rotation_euler.to_matrix().to_euler("XYZ")
            quat = euler.to_quaternion()
            has_quat = False
        scale = obj.scale
        color = get_object_color(obj)

        path_duration = float(getattr(obj.data, "path_duration", 100.0)) if obj.type == "CURVE" else 100.0
        eval_time = float(getattr(obj.data, "eval_time", 0.0)) if obj.type == "CURVE" else 0.0

        rb = getattr(obj, "rigid_body", None)
        physics_enabled = rb is not None
        if rb is not None:
            if rb.type == "PASSIVE":
                motion = MOTION_STATIC
            elif rb.kinematic:
                motion = MOTION_KINEMATIC
            else:
                motion = MOTION_DYNAMIC
            mass_kg = float(rb.mass)
            friction = float(rb.friction)
            restitution = float(rb.restitution)
            lin_damp = float(rb.linear_damping)
            ang_damp = float(rb.angular_damping)
        else:
            motion = MOTION_STATIC
            mass_kg = 1.0
            friction = 0.5
            restitution = 0.2
            lin_damp = 0.04
            ang_damp = 0.04

        anim_channels = []
        for fc in get_action_fcurves(obj.animation_data):
            prop = map_data_path(fc.data_path)
            if prop is None:
                continue
            kps = extract_fcurve_samples(fc, frame_start, frame_end)
            if kps:
                anim_channels.append((prop, int(fc.array_index), kps))

        if obj.type == "CURVE" and obj.data and getattr(obj.data, "animation_data", None):
            for fc in get_action_fcurves(obj.data.animation_data):
                prop = map_data_path(fc.data_path)
                if prop is None:
                    continue
                kps = extract_fcurve_samples(fc, frame_start, frame_end)
                if kps:
                    anim_channels.append((prop, int(fc.array_index), kps))

        drivers = []
        if obj.animation_data and obj.animation_data.drivers:
            for drv_fc in obj.animation_data.drivers:
                prop = map_data_path(drv_fc.data_path)
                if prop is None:
                    continue
                expr = drv_fc.driver.expression or ""
                if expr.strip():
                    drivers.append((prop, int(drv_fc.array_index), expr.strip()))

        if obj.type == "CURVE" and obj.data and getattr(obj.data, "animation_data", None):
            for drv_fc in obj.data.animation_data.drivers:
                prop = map_data_path(drv_fc.data_path)
                if prop is None:
                    continue
                expr = drv_fc.driver.expression or ""
                if expr.strip():
                    drivers.append((prop, int(drv_fc.array_index), expr.strip()))

        constraints = []
        for c in obj.constraints:
            if c.mute or c.type not in CONSTRAINT_MAP:
                continue
            ctype = CONSTRAINT_MAP[c.type]
            target_name = c.target.name if getattr(c, "target", None) else ""
            influence = float(c.influence)

            use_axis = [
                bool(getattr(c, "use_x", True)),
                bool(getattr(c, "use_y", True)),
                bool(getattr(c, "use_z", True)),
            ]
            invert_axis = [
                bool(getattr(c, "invert_x", False)),
                bool(getattr(c, "invert_y", False)),
                bool(getattr(c, "invert_z", False)),
            ]
            use_offset = bool(getattr(c, "use_offset", False))

            track_str = getattr(c, "track_axis", getattr(c, "forward_axis", "TRACK_Y"))
            track_axis = TRACK_AXIS_MAP.get(track_str, 1)
            up_axis = UP_AXIS_MAP.get(getattr(c, "up_axis", "UP_Z"), 2)

            if c.type == "LIMIT_ROTATION":
                use_min = [bool(c.use_limit_x), bool(c.use_limit_y), bool(c.use_limit_z)]
                use_max = [bool(c.use_limit_x), bool(c.use_limit_y), bool(c.use_limit_z)]
                min_v = [float(c.min_x), float(c.min_y), float(c.min_z)]
                max_v = [float(c.max_x), float(c.max_y), float(c.max_z)]
            else:
                use_min = [
                    bool(getattr(c, "use_min_x", False)),
                    bool(getattr(c, "use_min_y", False)),
                    bool(getattr(c, "use_min_z", False)),
                ]
                use_max = [
                    bool(getattr(c, "use_max_x", False)),
                    bool(getattr(c, "use_max_y", False)),
                    bool(getattr(c, "use_max_z", False)),
                ]
                min_v = [
                    float(getattr(c, "min_x", 0.0)),
                    float(getattr(c, "min_y", 0.0)),
                    float(getattr(c, "min_z", 0.0)),
                ]
                max_v = [
                    float(getattr(c, "max_x", 0.0)),
                    float(getattr(c, "max_y", 0.0)),
                    float(getattr(c, "max_z", 0.0)),
                ]

            use_fixed_loc = bool(getattr(c, "use_fixed_location", False))
            path_offset_factor = float(getattr(c, "offset_factor", 0.0))
            path_offset_frames = float(getattr(c, "offset", 0.0))
            follow_orient = bool(getattr(c, "use_curve_follow", False))
            child_inv_cols = mat4_to_cols(c.inverse_matrix) if c.type == "CHILD_OF" else (
                1.0, 0.0, 0.0, 0.0,
                0.0, 1.0, 0.0, 0.0,
                0.0, 0.0, 1.0, 0.0,
                0.0, 0.0, 0.0, 1.0,
            )

            constraints.append((
                ctype, target_name, influence,
                use_axis, invert_axis, use_offset,
                track_axis, up_axis,
                use_min, use_max, min_v, max_v,
                path_offset_factor, path_offset_frames, use_fixed_loc, follow_orient,
                child_inv_cols,
            ))

        buf += pack_str(obj.name)
        buf += pack_str(parent_name)
        buf += struct.pack("<BB?I", obj_shape_type[obj.name], motion, physics_enabled, obj_primary_asset[obj.name])
        buf += struct.pack("<16f", *pi_cols)
        buf += struct.pack("<3f", float(loc.x), float(loc.y), float(loc.z))
        buf += struct.pack("<3f", float(euler.x), float(euler.y), float(euler.z))
        buf += struct.pack("<4f", float(quat.w), float(quat.x), float(quat.y), float(quat.z))
        buf += struct.pack("<3f?", float(scale.x), float(scale.y), float(scale.z), has_quat)
        buf += struct.pack("<3f", *color)
        buf += struct.pack("<ff", path_duration, eval_time)
        buf += struct.pack("<5f", mass_kg, friction, restitution, lin_damp, ang_damp)

        # Instance frames
        iframes = obj_instance_frames[obj.name]
        buf += struct.pack("<I", len(iframes))
        for fr, pid, count, raw_bytes in iframes:
            buf += struct.pack("<fII", fr, pid, count)
            if raw_bytes:
                buf += raw_bytes

        # Deforming mesh frames
        mframes = obj_mesh_frames[obj.name]
        buf += struct.pack("<I", len(mframes))
        for fr, aid in mframes:
            buf += struct.pack("<fI", fr, aid)

        # Keyframes
        buf += struct.pack("<I", len(anim_channels))
        for prop, arr_idx, kps in anim_channels:
            buf += struct.pack("<BiI", prop, arr_idx, len(kps))
            for kp in kps:
                buf += struct.pack("<ffBffff", *kp)

        # Drivers
        buf += struct.pack("<I", len(drivers))
        for prop, arr_idx, expr in drivers:
            buf += struct.pack("<Bi", prop, arr_idx)
            buf += pack_str(expr)

        # Constraints
        buf += struct.pack("<I", len(constraints))
        for (
            ctype, target_name, influence,
            use_axis, invert_axis, use_offset,
            track_axis, up_axis,
            use_min, use_max, min_v, max_v,
            path_offset_factor, path_offset_frames, use_fixed_loc, follow_orient,
            child_inv_cols,
        ) in constraints:
            buf += struct.pack("<B", ctype)
            buf += pack_str(target_name)
            buf += struct.pack("<f", influence)
            buf += struct.pack("<3?3??BB", *use_axis, *invert_axis, use_offset, track_axis, up_axis)
            buf += struct.pack("<3?3?3f3f", *use_min, *use_max, *min_v, *max_v)
            buf += struct.pack("<ff??", path_offset_factor, path_offset_frames, use_fixed_loc, follow_orient)
            buf += struct.pack("<16f", *child_inv_cols)

    # Optional trailing UV block (read by OGE >= v22; older OGE builds ignore trailing bytes)
    buf += b"UVS1"
    buf += struct.pack("<I", len(assets))
    for tri_verts, _segs, _path, _closed in assets:
        entry = _TRI_UVS.get(id(tri_verts)) if tri_verts else None
        uvs = entry[1] if (entry is not None and entry[0] is tri_verts) else None
        if uvs and len(uvs) == len(tri_verts):
            buf += struct.pack("<I", len(uvs))
            flat = [x for uv in uvs for x in uv]
            buf += struct.pack(f"<{len(flat)}f", *flat)
        else:
            buf += struct.pack("<I", 0)

    with open(output_path, "wb") as f:
        f.write(buf)


def main():
    argv = sys.argv
    if "--" not in argv:
        raise RuntimeError("Missing '-- <output_path>' argument")
    idx = argv.index("--")
    output_path = argv[idx + 1]
    export_blend_to_ogeb(output_path)


if __name__ == "__main__":
    main()
