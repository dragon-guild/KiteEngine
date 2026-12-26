# Copyright 2026 Nguyen Phong (phong-nn) <nguyenphong0210pt@gmail.com>
#
# Licensed under the Apache License, Version 2.0 (the "License");
# you may not use this file except in compliance with the License.
# You may obtain a copy of the License at
#
#     http://www.apache.org/licenses/LICENSE-2.0
#
# Unless required by applicable law or agreed to in writing, software
# distributed under the License is distributed on an "AS IS" BASIS,
# WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
# See the License for the specific language governing permissions and
# limitations under the License.

"""Deterministic generator for Samples/ControlRig/Content/characters/Mech/Mech_ControlRig.kiteasset.

Ports all 6 Forward Solve modules from UE5 CR_Mech.json / CR_Mech_Functions.json / IKTwoBone.json:
  1. FWD Root        (root_ctrl -> base_ctrl -> turret_base_ctrl)
  2. FWD Turret Rig  (horizontal turret_base AimConstraint + main_gun AimConstraint -> cannon_ctrl)
  3. FWD Leg Rig     (4x IKThreeBone: FABRIK -> leg_01 AimConstraint -> TwoBoneIK + foot/toe FK + legpump slide)
  4. FWD Piston Rig  (22 hydraulic piston pairs with bidirectional maintain-offset AimConstraints)
  5. FWD FK Rig      (cannon_01..03 recoil + 8 armor hatches)
  6. FWD Jiggle Rig  (19 cords/antenna with model-space SpringStep + root AimConstraint)
"""

from __future__ import annotations

import math
import os
import re
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[3]
SKEL_PATH = REPO_ROOT / "Samples" / "ControlRig" / "Content" / "characters" / "Mech" / "Mech_Skeleton.kiteasset"
OUT_PATH = REPO_ROOT / "Samples" / "ControlRig" / "Content" / "characters" / "Mech" / "Mech_ControlRig.kiteasset"

# Stable file identity for Mech_ControlRig.kiteasset
FILE_IDENTITY = 7300000000002000001
ASSET_ID = "rig-mech-cr-v2"
ASSET_NAME = "Mech_ControlRig"
SKELETON_REF = "characters/Mech/Mech_Skeleton.kiteasset"


# -----------------------------------------------------------------------------
# Minimal pure-Python linear algebra (matching GLM column-major & quat [x,y,z,w])
# -----------------------------------------------------------------------------

def v_add(a, b):
    return (a[0] + b[0], a[1] + b[1], a[2] + b[2])


def v_sub(a, b):
    return (a[0] - b[0], a[1] - b[1], a[2] - b[2])


def v_scale(a, s):
    return (a[0] * s, a[1] * s, a[2] * s)


def v_dot(a, b):
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]


def v_cross(a, b):
    return (
        a[1] * b[2] - a[2] * b[1],
        a[2] * b[0] - a[0] * b[2],
        a[0] * b[1] - a[1] * b[0],
    )


def v_len(a):
    return math.sqrt(v_dot(a, a))


def v_norm(a, fallback=(0.0, 1.0, 0.0)):
    l = v_len(a)
    if l < 1e-10:
        return fallback
    return (a[0] / l, a[1] / l, a[2] / l)


def q_norm(q):
    l = math.sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3])
    if l < 1e-12:
        return (0.0, 0.0, 0.0, 1.0)
    return (q[0] / l, q[1] / l, q[2] / l, q[3] / l)


def q_inv(q):
    q = q_norm(q)
    return (-q[0], -q[1], -q[2], q[3])


def q_mul(a, b):
    ax, ay, az, aw = a
    bx, by, bz, bw = b
    return q_norm((
        aw * bx + ax * bw + ay * bz - az * by,
        aw * by - ax * bz + ay * bw + az * bx,
        aw * bz + ax * by - ay * bx + az * bw,
        aw * bw - ax * bx - ay * by - az * bz,
    ))


def q_rotate(q, v):
    qv = (v[0], v[1], v[2], 0.0)
    r = q_mul(q_mul(q, qv), q_inv(q))
    return (r[0], r[1], r[2])


def q_between(u, v):
    u = v_norm(u, (0.0, 1.0, 0.0))
    v = v_norm(v, u)
    d = max(-1.0, min(1.0, v_dot(u, v)))
    if d > 1.0 - 1e-6:
        return (0.0, 0.0, 0.0, 1.0)
    if d < -1.0 + 1e-6:
        axis = v_cross((1.0, 0.0, 0.0), u)
        if v_dot(axis, axis) < 1e-6:
            axis = v_cross((0.0, 1.0, 0.0), u)
        axis = v_norm(axis, (0.0, 0.0, 1.0))
        return (axis[0], axis[1], axis[2], 0.0)
    axis = v_cross(u, v)
    s = math.sqrt((1.0 + d) * 2.0)
    return q_norm((axis[0] / s, axis[1] / s, axis[2] / s, s * 0.5))


def mat_mul(A, B):
    C = [[0.0] * 4 for _ in range(4)]
    for c in range(4):
        for r in range(4):
            C[c][r] = sum(A[k][r] * B[c][k] for k in range(4))
    return C


def mat3_to_quat(c0, c1, c2):
    # Column-major 3x3 orthonormal basis -> quaternion [x, y, z, w]
    m00, m10, m20 = c0
    m01, m11, m21 = c1
    m02, m12, m22 = c2
    tr = m00 + m11 + m22
    if tr > 0.0:
        s = math.sqrt(tr + 1.0) * 2.0
        return q_norm(((m21 - m12) / s, (m02 - m20) / s, (m10 - m01) / s, 0.25 * s))
    if m00 > m11 and m00 > m22:
        s = math.sqrt(1.0 + m00 - m11 - m22) * 2.0
        return q_norm((0.25 * s, (m01 + m10) / s, (m02 + m20) / s, (m21 - m12) / s))
    if m11 > m22:
        s = math.sqrt(1.0 + m11 - m00 - m22) * 2.0
        return q_norm(((m01 + m10) / s, 0.25 * s, (m12 + m21) / s, (m02 - m20) / s))
    s = math.sqrt(1.0 + m22 - m00 - m11) * 2.0
    return q_norm(((m02 + m20) / s, (m12 + m21) / s, 0.25 * s, (m10 - m01) / s))


def choose_up_ref(aim_dir, preferred=(0.0, 1.0, 0.0), fallback_pos=None):
    """Returns a stable world-up reference vector strictly perpendicular to aim_dir."""
    aim_dir = v_norm(aim_dir)
    proj = v_sub(preferred, v_scale(aim_dir, v_dot(preferred, aim_dir)))
    if v_len(proj) < 0.2:
        # Nearly vertical bone (e.g. piston_3): use horizontal radial outward direction.
        alt = (0.0, 0.0, 1.0)
        if fallback_pos is not None:
            horiz = (fallback_pos[0], 0.0, fallback_pos[2])
            if v_len(horiz) > 1e-3:
                alt = v_norm(horiz)
        proj = v_sub(alt, v_scale(aim_dir, v_dot(alt, aim_dir)))
    return v_norm(proj, (0.0, 0.0, 1.0))


def compute_pole_vector(pos_a, pos_b, pos_c, offset_factor=2.0):
    """Matches UE5 StandardFunctionLibrary::ComputePoleVector."""
    mid = v_scale(v_add(pos_a, pos_c), 0.5)
    ac = v_norm(v_sub(pos_c, pos_a))
    ab = v_sub(pos_b, pos_a)
    proj = v_add(pos_a, v_scale(ac, v_dot(ab, ac)))
    knee_dir = v_sub(pos_b, proj)
    dist = v_len(knee_dir)
    if dist < 1e-4:
        knee_dir = v_norm((pos_b[0], 0.0, pos_b[2]), (0.0, 0.0, 1.0))
        dist = 0.5
    else:
        knee_dir = v_scale(knee_dir, 1.0 / dist)
    return v_add(proj, v_scale(knee_dir, dist * offset_factor))


# -----------------------------------------------------------------------------
# Parse Mech_Skeleton.kiteasset
# -----------------------------------------------------------------------------

def load_skeleton(path: Path):
    txt = path.read_text(encoding="utf-8")
    sig = re.search(r'signature:\s*"([^"]+)"', txt).group(1)
    bones = []
    for m in re.finditer(r"Bone\s*\{([^}]*)\}", txt, re.S):
        blk = m.group(1)
        name = re.search(r'name:\s*"([^"]+)"', blk).group(1)
        pid = int(re.search(r"parentId:\s*(-?\d+)", blk).group(1))
        pos = tuple(float(x) for x in re.search(r"translation:\s*\[([^\]]+)\]", blk).group(1).split(","))
        rot = tuple(float(x) for x in re.search(r"rotation:\s*\[([^\]]+)\]", blk).group(1).split(","))
        scl = tuple(float(x) for x in re.search(r"scale:\s*\[([^\]]+)\]", blk).group(1).split(","))
        cols = [
            [float(x) for x in re.search(rf"local{ci}:\s*\[([^\]]+)\]", blk).group(1).split(",")]
            for ci in range(4)
        ]
        bones.append({
            "idx": len(bones),
            "name": name,
            "parent": pid,
            "local_pos": pos,
            "local_rot": q_norm(rot),
            "local_scl": scl,
            "local_mat": cols,
        })

    globals_m = [None] * len(bones)
    for b in bones:
        if b["parent"] < 0:
            globals_m[b["idx"]] = b["local_mat"]
        else:
            globals_m[b["idx"]] = mat_mul(globals_m[b["parent"]], b["local_mat"])
        gm = globals_m[b["idx"]]
        b["model_pos"] = (gm[3][0], gm[3][1], gm[3][2])
        c0 = v_norm((gm[0][0], gm[0][1], gm[0][2]), (1.0, 0.0, 0.0))
        c1 = v_norm((gm[1][0], gm[1][1], gm[1][2]), (0.0, 1.0, 0.0))
        c2 = v_norm((gm[2][0], gm[2][1], gm[2][2]), (0.0, 0.0, 1.0))
        b["model_rot"] = mat3_to_quat(c0, c1, c2)

    by_name = {b["name"]: b for b in bones}
    return sig, bones, by_name


# -----------------------------------------------------------------------------
# KiteEngine AnimationRigGraph DSL serializer
# -----------------------------------------------------------------------------

def fmt_f(v: float) -> str:
    if abs(v) < 1e-12:
        return "0"
    return f"{v:.9g}"


def fmt_vec(v) -> str:
    return "[" + ", ".join(fmt_f(x) for x in v) + "]"


def emit_block_lines(lines, indent, block_type, props):
    pad = "    " * indent
    lines.append(f"{pad}{block_type} {{")
    for k, v in props:
        if v is None:
            continue
        lines.append(f"{pad}    {k}: {v}")
    lines.append(f"{pad}}}")


def make_ctrl(
    name: str,
    parent_space: int,
    parent_name: str = "",
    value_type: int = 0,
    offset_pos=(0.0, 0.0, 0.0),
    offset_rot=(0.0, 0.0, 0.0, 1.0),
    offset_scale=(1.0, 1.0, 1.0),
    default_bool: bool = False,
    visible: bool = True,
    shape: int = 0,
    shape_scale: float = 0.3,
    color=(0.95, 0.72, 0.22, 1.0),
):
    return {
        "name": name,
        "parentSpace": parent_space,
        "parentName": parent_name,
        "valueType": value_type,
        "offsetPos": offset_pos,
        "offsetRot": offset_rot,
        "offsetScale": offset_scale,
        "defaultBool": default_bool,
        "visible": visible,
        "shape": shape,
        "shapeScale": shape_scale,
        "shapeColor": color,
    }


def make_node(
    nid: str,
    op: str,
    *,
    math_op: int = 0,
    primary: str = "",
    secondary: str = "",
    end_bone: str = "",
    target_name: str = "",
    control: str = "",
    weight: float = 1.0,
    scalar_a: float = 0.0,
    scalar_b: float = 1.0,
    scalar_c: float = 0.0,
    scalar_d: float = 1.0,
    clamp_min: float = 0.0,
    clamp_max: float = 1.0,
    spring_k: float = 120.0,
    spring_d: float = 14.0,
    iterations: int = 8,
    vec_a=(0.0, 0.0, 0.0),
    vec_b=(0.0, 1.0, 0.0),
    vec_c=(0.0, 0.0, 0.0),
    quat_a=(0.0, 0.0, 0.0, 1.0),
    quat_b=(0.0, 0.0, 0.0, 1.0),
    chain=None,
    inputs=None,
):
    return {
        "id": nid,
        "opCode": op,
        "mathOp": math_op,
        "primaryBone": primary,
        "secondaryBone": secondary,
        "endBone": end_bone,
        "targetName": target_name,
        "controlName": control,
        "weight": weight,
        "scalarA": scalar_a,
        "scalarB": scalar_b,
        "scalarC": scalar_c,
        "scalarD": scalar_d,
        "clampMin": clamp_min,
        "clampMax": clamp_max,
        "springStiffness": spring_k,
        "springDamping": spring_d,
        "iterations": iterations,
        "vecA": vec_a,
        "vecB": vec_b,
        "vecC": vec_c,
        "quatA": quat_a,
        "quatB": quat_b,
        "chain": list(chain or []),
        "inputs": list(inputs or []),
    }


def make_aim_node(nid: str, bone_name: str, by_name: dict, target_pos, *, secondary: str = "", inputs=None, preferred_up=(0.0, 1.0, 0.0)):
    """Builds a UE5-faithful maintain-offset AimConstraint node with 0.000 deg bind-pose drift."""
    b = by_name[bone_name]
    b_pos = b["model_pos"]
    b_rot = b["model_rot"]
    aim_dir = v_norm(v_sub(target_pos, b_pos), (0.0, 0.0, 1.0))
    up_ref = choose_up_ref(aim_dir, preferred=preferred_up, fallback_pos=b_pos)
    inv_b = q_inv(b_rot)
    local_aim = v_norm(q_rotate(inv_b, aim_dir), (1.0, 0.0, 0.0))
    local_up = v_norm(q_rotate(inv_b, up_ref), (0.0, 1.0, 0.0))
    quat_up = q_between((0.0, 1.0, 0.0), up_ref)
    return make_node(
        nid,
        "AimConstraint",
        primary=bone_name,
        secondary=secondary,
        weight=1.0,
        vec_a=(0.0, 0.0, 0.0),
        vec_b=local_aim,
        vec_c=local_up,
        quat_a=quat_up,
        inputs=inputs,
    )


def build_rig():
    sig, bones, by_name = load_skeleton(SKEL_PATH)
    controls = []
    nodes = []

    # Colors matching UE5 CR_Mech reference viewport
    COL_CENTER = (0.98, 0.85, 0.16, 1.0)
    COL_BODY = (0.98, 0.56, 0.16, 1.0)
    COL_TURRET = (0.18, 0.88, 0.96, 1.0)
    COL_CANNON = (0.96, 0.88, 0.20, 1.0)
    COL_LEFT = (0.20, 0.92, 0.36, 1.0)
    COL_RIGHT = (0.96, 0.24, 0.24, 1.0)
    COL_FK = (0.88, 0.68, 0.98, 1.0)

    # SpaceType enum: RigModel=0, ParentBone=1, ParentControl=2, NullAnchor=3
    # Shape enum: Circle=0, Box=1, Sphere=2, Diamond=3, Arrow=4
    # MathSubOp: Add=0, Sub=1, Mul=2, Div=3, Min=4, Max=5, Lerp=10, Normalize=11, Slerp=14, Length=18

    base_pos = by_name["base"]["model_pos"]
    turret_pos = by_name["turret_base"]["model_pos"]
    gun_pos = by_name["main_gun"]["model_pos"]
    cannon1_pos = by_name["cannon_01"]["model_pos"]
    bind_gun_fwd = v_norm(v_sub(cannon1_pos, gun_pos), (0.0, 0.0, 1.0))
    cannon_ctrl_pos = v_add(gun_pos, v_scale(bind_gun_fwd, 5.0))

    # -------------------------------------------------------------------------
    # CONTROLS
    # -------------------------------------------------------------------------
    controls.append(make_ctrl("root_ctrl", 0, offset_pos=(0.0, 0.0, 0.0), shape=4, shape_scale=1.6, color=COL_CENTER))
    controls.append(make_ctrl("base_ctrl", 2, "root_ctrl", offset_pos=base_pos, shape=3, shape_scale=1.4, color=COL_BODY))
    controls.append(make_ctrl("turret_base_ctrl", 2, "base_ctrl", offset_pos=v_sub(turret_pos, base_pos), shape=0, shape_scale=0.85, color=COL_TURRET))
    controls.append(make_ctrl("cannon_ctrl", 2, "root_ctrl", offset_pos=cannon_ctrl_pos, shape=3, shape_scale=0.45, color=COL_CANNON))
    controls.append(make_ctrl("enable_ground_ik", 0, value_type=4, default_bool=True, visible=False, shape=2, shape_scale=0.1, color=COL_CENTER))
    controls.append(make_ctrl("enable_scene_target", 0, value_type=4, default_bool=True, visible=False, shape=2, shape_scale=0.1, color=COL_TURRET))

    legs = [
        ("fr", "l", COL_LEFT),
        ("fr", "r", COL_RIGHT),
        ("bk", "l", COL_LEFT),
        ("bk", "r", COL_RIGHT),
    ]
    for side, lr, col in legs:
        l2 = by_name[f"leg_{side}_02_{lr}"]["model_pos"]
        l3 = by_name[f"leg_{side}_03_{lr}"]["model_pos"]
        l4 = by_name[f"leg_{side}_04_{lr}"]["model_pos"]
        f1 = by_name[f"foot_{side}_01_{lr}"]["model_pos"]
        t1 = by_name[f"toe_{side}_01_{lr}"]["model_pos"]
        pv_pos = compute_pole_vector(l2, l3, l4, offset_factor=2.0)

        l4_ctrl = f"leg_{side}_04_{lr}_ctrl"
        pv_ctrl = f"leg_{side}_04_{lr}_pv"
        f_ctrl = f"foot_{side}_01_{lr}_ctrl"
        t_ctrl = f"toe_{side}_01_{lr}_ctrl"
        controls.append(make_ctrl(l4_ctrl, 2, "root_ctrl", offset_pos=l4, shape=1, shape_scale=0.45, color=col))
        controls.append(make_ctrl(pv_ctrl, 2, l4_ctrl, offset_pos=v_sub(pv_pos, l4), shape=2, shape_scale=0.25, color=col))
        controls.append(make_ctrl(f_ctrl, 2, l4_ctrl, offset_pos=v_sub(f1, l4), shape=1, shape_scale=0.30, color=col))
        controls.append(make_ctrl(t_ctrl, 2, f_ctrl, offset_pos=v_sub(t1, f1), visible=False, shape=2, shape_scale=0.15, color=col))

        for ti in ("1", "2"):
            b1_name = f"toe_{ti}_{side}_01_{lr}"
            b2_name = f"toe_{ti}_{side}_02_{lr}"
            b1_pos = by_name[b1_name]["model_pos"]
            b2_pos = by_name[b2_name]["model_pos"]
            controls.append(make_ctrl(f"{b1_name}_ctrl", 2, t_ctrl, offset_pos=v_sub(b1_pos, t1), visible=False, shape=2, shape_scale=0.10, color=col))
            controls.append(make_ctrl(f"{b2_name}_ctrl", 2, f"{b1_name}_ctrl", offset_pos=v_sub(b2_pos, b1_pos), visible=False, shape=2, shape_scale=0.08, color=col))

    # FK controls (ParentBone space so FBX_Node_0 0.01 scale maps ShapeScale=25 -> 0.25m)
    fk_bones = ["cannon_01", "cannon_02", "cannon_03"] + [
        b["name"] for b in bones if "hatch" in b["name"]
    ]
    for bname in fk_bones:
        b = by_name[bname]
        p_name = bones[b["parent"]]["name"]
        controls.append(make_ctrl(
            f"{bname}_ctrl",
            1,
            p_name,
            offset_pos=b["local_pos"],
            offset_rot=b["local_rot"],
            offset_scale=b["local_scl"],
            visible=False,
            shape=2 if "hatch" in bname else 1,
            shape_scale=18.0 if "hatch" in bname else 28.0,
            color=COL_FK,
        ))

    # -------------------------------------------------------------------------
    # MODULE 1: FWD Root (root, base, turret_base)
    # -------------------------------------------------------------------------
    last_id = None
    for bname, cname in [
        ("root", "root_ctrl"),
        ("base", "base_ctrl"),
        ("turret_base", "turret_base_ctrl"),
    ]:
        g_id = f"fwd_root_g_{bname}"
        p_id = f"fwd_root_p_{bname}"
        nodes.append(make_node(g_id, "GetControl", control=cname, inputs=[last_id] if last_id else []))
        nodes.append(make_node(
            p_id,
            "ParentConstraint",
            primary=bname,
            scalar_a=1.0,  # preserve bone local scale under 0.01 FBX_Node_0
            quat_a=by_name[bname]["model_rot"],
            inputs=[g_id],
        ))
        last_id = p_id

    # -------------------------------------------------------------------------
    # MODULE 2: FWD Turret Rig (tracks TargetMarker_Aim entity when cannon_ctrl is untouched)
    # -------------------------------------------------------------------------
    nodes.append(make_node("tur_g_cannon", "GetControl", control="cannon_ctrl", inputs=[last_id]))
    nodes.append(make_node("tur_ent", "ReadSceneEntity", target_name="TargetMarker_Aim", vec_a=cannon_ctrl_pos, inputs=[last_id]))
    nodes.append(make_node("tur_en_tgt", "GetControl", control="enable_scene_target", inputs=[last_id]))
    nodes.append(make_node("tur_c_diff", "MathVec3", math_op=1, vec_b=cannon_ctrl_pos, inputs=["tur_g_cannon"]))
    nodes.append(make_node("tur_c_len", "MathVec3", math_op=18, inputs=["tur_c_diff"]))
    nodes.append(make_node("tur_c_man_r", "Remap", scalar_a=0.01, scalar_b=0.02, clamp_min=0.0, clamp_max=1.0, inputs=["tur_c_len"]))
    nodes.append(make_node("tur_c_man", "Clamp", clamp_min=0.0, clamp_max=1.0, inputs=["tur_c_man_r"]))
    nodes.append(make_node("tur_not_man", "MathScalar", math_op=1, scalar_a=1.0, inputs=["tur_c_man"]))
    # Wait: MathScalar Sub takes a = SrcRegA, b = SrcRegB; compute (1 - man) using Remap [0,1]->[1,0] or Mul(-1)+1:
    nodes[-1] = make_node("tur_neg_man", "MathScalar", math_op=2, scalar_b=-1.0, inputs=["tur_c_man"])
    nodes.append(make_node("tur_not_man", "MathScalar", math_op=0, scalar_b=1.0, inputs=["tur_neg_man"]))
    nodes.append(make_node("tur_use_ent_0", "MathScalar", math_op=2, inputs=["tur_ent", "tur_en_tgt"]))
    nodes.append(make_node("tur_use_ent", "MathScalar", math_op=2, inputs=["tur_use_ent_0", "tur_not_man"]))
    nodes.append(make_node("tur_aim_pos", "MathVec3", math_op=10, inputs=["tur_g_cannon", "tur_ent", "tur_use_ent"]))

    nodes.append(make_node("tur_g_tb", "GetBoneModel", primary="turret_base", inputs=[last_id]))
    nodes.append(make_node("tur_bx", "BreakVec3", scalar_a=0.0, inputs=["tur_aim_pos"]))
    nodes.append(make_node("tur_by", "BreakVec3", scalar_a=1.0, inputs=["tur_g_tb"]))
    nodes.append(make_node("tur_bz", "BreakVec3", scalar_a=2.0, inputs=["tur_aim_pos"]))
    nodes.append(make_node("tur_flat_tgt", "MakeVec3", inputs=["tur_bx", "tur_by", "tur_bz"]))
    flat_bind_tgt = (cannon_ctrl_pos[0], turret_pos[1], cannon_ctrl_pos[2])
    nodes.append(make_aim_node("tur_aim_yaw", "turret_base", by_name, flat_bind_tgt, inputs=["tur_flat_tgt"]))

    # Guarantee main_gun aims AFTER turret_base rotates, with explicit world up (0,1,0)
    nodes.append(make_node("gun_up_dep", "MakeVec3", vec_a=(0.0, 1.0, 0.0), inputs=[]))
    nodes.append(make_node("gun_aim_dep", "MathVec3", math_op=0, vec_b=(0.0, 0.0, 0.0), inputs=["tur_aim_pos", "tur_aim_yaw"]))
    nodes[-1] = make_node("gun_tgt_wait", "MathVec3", math_op=10, scalar_c=0.0, inputs=["tur_aim_pos", "tur_aim_yaw"])
    nodes.append(make_aim_node("gun_aim_pitch", "main_gun", by_name, cannon_ctrl_pos, inputs=["gun_tgt_wait", "gun_up_dep"]))
    last_id = "gun_aim_pitch"

    # -------------------------------------------------------------------------
    # MODULE 3: FWD Leg Rig (4x WorldTrace + UE5 CCDIK + TwoBoneIK + Zero-Detach Foot/Toes + legpump)
    # -------------------------------------------------------------------------
    nodes.append(make_node("leg_en_gik", "GetControl", control="enable_ground_ik", inputs=[last_id]))
    nodes.append(make_node("leg_id_quat", "ComposeTransform", quat_a=(0.0, 0.0, 0.0, 1.0), inputs=[]))
    leg_end_ids = []
    for side, lr, _ in legs:
        tag = f"leg_{side}_{lr}"
        b1 = f"leg_{side}_01_{lr}"
        b2 = f"leg_{side}_02_{lr}"
        b3 = f"leg_{side}_03_{lr}"
        b4 = f"leg_{side}_04_{lr}"
        f1 = f"foot_{side}_01_{lr}"
        pump = f"legpump_{side}_{lr}"
        bind_l1 = by_name[b1]["model_pos"]
        bind_l2 = by_name[b2]["model_pos"]
        bind_l3 = by_name[b3]["model_pos"]
        bind_l4 = by_name[b4]["model_pos"]

        g_tgt = f"{tag}_g_tgt"
        g_pv = f"{tag}_g_pv"
        nodes.append(make_node(g_tgt, "GetControl", control=f"{b4}_ctrl", inputs=[last_id]))
        nodes.append(make_node(g_pv, "GetControl", control=f"{b4}_pv", inputs=[last_id]))

        # Step 3.0: WorldTrace sphere cast down from above ankle to adapt to ramps/steps
        n_trace = f"{tag}_wtrace"
        nodes.append(make_node(
            n_trace, "WorldTrace",
            vec_b=(0.0, -1.0, 0.0),
            scalar_a=3.4,   # max trace distance (m)
            scalar_b=0.06,  # sphere radius (m)
            scalar_c=1.7,   # start 1.7m above ankle
            scalar_d=0.0,   # output hit position in VecReg
            inputs=[g_tgt],
        ))
        n_tx = f"{tag}_tx"
        n_ty = f"{tag}_ty"
        n_tz = f"{tag}_tz"
        n_hy = f"{tag}_hy"
        n_gy = f"{tag}_gy"
        n_ay = f"{tag}_ay"
        n_gact = f"{tag}_gact"
        n_fy = f"{tag}_fy"
        n_tgt_ad = f"{tag}_tgt_ad"
        nodes.append(make_node(n_tx, "BreakVec3", scalar_a=0.0, inputs=[g_tgt]))
        nodes.append(make_node(n_ty, "BreakVec3", scalar_a=1.0, inputs=[g_tgt]))
        nodes.append(make_node(n_tz, "BreakVec3", scalar_a=2.0, inputs=[g_tgt]))
        nodes.append(make_node(n_hy, "BreakVec3", scalar_a=1.0, inputs=[n_trace]))
        nodes.append(make_node(n_gy, "MathScalar", math_op=0, scalar_b=bind_l4[1], inputs=[n_hy]))
        nodes.append(make_node(n_ay, "MathScalar", math_op=5, inputs=[n_ty, n_gy]))  # Max(ctrl_y, hit_y + bind_l4.y)
        nodes.append(make_node(n_gact, "MathScalar", math_op=2, inputs=[n_trace, "leg_en_gik"]))
        nodes.append(make_node(n_fy, "MathScalar", math_op=10, inputs=[n_ty, n_ay, n_gact]))
        nodes.append(make_node(n_tgt_ad, "MakeVec3", inputs=[n_tx, n_fy, n_tz]))

        # Shift pole vector vertically by adapted deltaY
        n_px = f"{tag}_px"
        n_py = f"{tag}_py"
        n_pz = f"{tag}_pz"
        n_dy = f"{tag}_dy"
        n_pvy = f"{tag}_pvy"
        n_pv_ad = f"{tag}_pv_ad"
        nodes.append(make_node(n_px, "BreakVec3", scalar_a=0.0, inputs=[g_pv]))
        nodes.append(make_node(n_py, "BreakVec3", scalar_a=1.0, inputs=[g_pv]))
        nodes.append(make_node(n_pz, "BreakVec3", scalar_a=2.0, inputs=[g_pv]))
        nodes.append(make_node(n_dy, "MathScalar", math_op=1, inputs=[n_fy, n_ty]))
        nodes.append(make_node(n_pvy, "MathScalar", math_op=0, inputs=[n_py, n_dy]))
        nodes.append(make_node(n_pv_ad, "MakeVec3", inputs=[n_px, n_pvy, n_pz]))

        # Slope contact tilt weight (1.0 when planted within 5cm, smoothly fades to 0 by 25cm lift)
        n_clr = f"{tag}_clr"
        n_clr_r = f"{tag}_clr_r"
        n_clr_c = f"{tag}_clr_c"
        n_clr_neg = f"{tag}_clr_neg"
        n_cw = f"{tag}_cw"
        n_sw = f"{tag}_sw"
        n_slope_q = f"{tag}_slope_q"
        nodes.append(make_node(n_clr, "MathScalar", math_op=1, inputs=[n_ty, n_gy]))
        nodes.append(make_node(n_clr_r, "Remap", scalar_a=0.05, scalar_b=0.25, clamp_min=0.0, clamp_max=1.0, inputs=[n_clr]))
        nodes.append(make_node(n_clr_c, "Clamp", clamp_min=0.0, clamp_max=1.0, inputs=[n_clr_r]))
        nodes.append(make_node(n_clr_neg, "MathScalar", math_op=2, scalar_b=-1.0, inputs=[n_clr_c]))
        nodes.append(make_node(n_cw, "MathScalar", math_op=0, scalar_b=1.0, inputs=[n_clr_neg]))
        nodes.append(make_node(n_sw, "MathScalar", math_op=2, inputs=[n_gact, n_cw]))
        nodes.append(make_node(n_slope_q, "MathQuat", math_op=14, inputs=["leg_id_quat", n_trace, n_sw]))

        # Step 3a: UE5-style CCDIK on 4-bone chain [leg_01..leg_04] (bStartFromTail=true, BaseRotationLimit=30 deg)
        n_ccd = f"{tag}_ccdik"
        nodes.append(make_node(
            n_ccd,
            "CCDIK",
            iterations=10,
            weight=1.0,
            scalar_a=30.0,  # BaseRotationLimit (deg) matching UE5 IKThreeBone
            scalar_b=1.0,   # bStartFromTail = true
            chain=[b1, b2, b3, b4],
            inputs=[n_tgt_ad],
        ))

        # Step 3b: Roll-stabilized AimConstraint on leg_01 (Bone A) toward leg_02 (Bone B)
        # matching UE5 IKThreeBone AimItem (prevents hip roll when stepping).
        n_l1_aim = f"{tag}_l1_aim"
        nodes.append(make_aim_node(
            n_l1_aim, b1, by_name, bind_l2,
            secondary=b2,
            preferred_up=(0.0, 1.0, 0.0),
            inputs=[n_ccd],
        ))

        # Step 3c: TwoBoneIK on [leg_02, leg_03, leg_04] with pole-plane twist stabilization
        # matching UE5 RigUnit_TwoBoneIKSimplePerItem (3rd input enforces order after leg_01 aim).
        bind_pv = compute_pole_vector(bind_l2, bind_l3, bind_l4, offset_factor=2.0)
        bind_dir24 = v_norm(v_sub(bind_l4, bind_l2))
        bind_pole_dir = v_norm(v_sub(bind_pv, bind_l2))
        bind_bn = v_norm(v_cross(bind_dir24, bind_pole_dir))
        local_hinge_b2 = v_norm(q_rotate(q_inv(by_name[b2]["model_rot"]), bind_bn), (0.0, -1.0, 0.0))

        n_ik2 = f"{tag}_ik2"
        nodes.append(make_node(
            n_ik2,
            "TwoBoneIK",
            primary=b2,
            secondary=b3,
            end_bone=b4,
            weight=1.0,
            scalar_a=0.0,  # ankle housing rotation is locked explicitly below
            scalar_b=0.0,
            scalar_c=1.0,  # enable pole-plane twist stabilization
            vec_c=local_hinge_b2,
            inputs=[n_tgt_ad, n_pv_ad, n_l1_aim],
        ))

        # Step 3d: Lock leg_04 (ankle housing) rotation to (slopeTilt * leg_04_ctrl) with maintain-offset
        # (rotation-only: position ALWAYS stays locked to leg_03 tip!).
        g_b4_rot = f"{tag}_g_b4_rot"
        q_b4_rot = f"{tag}_q_b4_rot"
        x_b4_rot = f"{tag}_x_b4_rot"
        p_b4_rot = f"{tag}_p_b4_rot"
        nodes.append(make_node(g_b4_rot, "GetControl", control=f"{b4}_ctrl", inputs=[n_ik2]))
        nodes.append(make_node(q_b4_rot, "MathQuat", math_op=2, inputs=[n_slope_q, g_b4_rot]))
        nodes.append(make_node(x_b4_rot, "ComposeTransform", inputs=["leg_id_quat", q_b4_rot]))
        nodes.append(make_node(
            p_b4_rot,
            "ParentConstraint",
            primary=b4,
            scalar_a=1.0,  # preserve bone local scale under 0.01 FBX_Node_0
            scalar_c=2.0,  # rotation-only filter
            quat_a=by_name[b4]["model_rot"],
            inputs=[x_b4_rot],
        ))

        # Step 3e: ZERO-DETACH Foot & Toe rotation-only constraints (positions follow skeleton hierarchy!)
        prev_fk = p_b4_rot
        for child_b in [
            f1,
            f"toe_{side}_01_{lr}",
            f"toe_1_{side}_01_{lr}",
            f"toe_1_{side}_02_{lr}",
            f"toe_2_{side}_01_{lr}",
            f"toe_2_{side}_02_{lr}",
        ]:
            gc = f"{tag}_g_{child_b}"
            qc = f"{tag}_q_{child_b}"
            xc = f"{tag}_x_{child_b}"
            pc = f"{tag}_p_{child_b}"
            nodes.append(make_node(gc, "GetControl", control=f"{child_b}_ctrl", inputs=[prev_fk]))
            nodes.append(make_node(qc, "MathQuat", math_op=2, inputs=[n_slope_q, gc]))
            nodes.append(make_node(xc, "ComposeTransform", inputs=["leg_id_quat", qc]))
            nodes.append(make_node(
                pc,
                "ParentConstraint",
                primary=child_b,
                scalar_a=1.0,
                scalar_c=2.0,  # rotation-only: IMPOSSIBLE to detach from leg_04 even when over-extended!
                quat_a=by_name[child_b]["model_rot"],
                inputs=[xc],
            ))
            prev_fk = pc

        # Step 3e: legpump slide matching UE5 AnimEvalRichCurve (dist / initDist -> [signedMax, 0] cm)
        init_dist = max(1e-4, v_len(v_sub(bind_l4, bind_l1)))
        pump_bone = by_name[pump]
        signed_max_slide = -50.0 if pump_bone["local_pos"][0] < 0.0 else 50.0
        n_pl1 = f"{tag}_pump_l1"
        n_pl4 = f"{tag}_pump_l4"
        n_pdiff = f"{tag}_pump_diff"
        n_plen = f"{tag}_pump_len"
        n_pdiv = f"{tag}_pump_ratio"
        n_pclamp = f"{tag}_pump_clamp"
        n_premap = f"{tag}_pump_remap"
        n_padd = f"{tag}_pump_x"
        n_pmake = f"{tag}_pump_pos"
        n_pcomp = f"{tag}_pump_xf"
        n_pset = f"{tag}_pump_set"
        nodes.append(make_node(n_pl1, "GetBoneModel", primary=b1, inputs=[prev_fk]))
        nodes.append(make_node(n_pl4, "GetBoneModel", primary=b4, inputs=[prev_fk]))
        nodes.append(make_node(n_pdiff, "MathVec3", math_op=1, inputs=[n_pl4, n_pl1]))
        nodes.append(make_node(n_plen, "MathVec3", math_op=18, inputs=[n_pdiff]))
        nodes.append(make_node(n_pdiv, "MathScalar", math_op=3, scalar_b=init_dist, inputs=[n_plen]))
        nodes.append(make_node(n_pclamp, "Clamp", clamp_min=0.0, clamp_max=1.0, inputs=[n_pdiv]))
        nodes.append(make_node(
            n_premap, "Remap",
            scalar_a=0.0, scalar_b=1.0,
            clamp_min=signed_max_slide, clamp_max=0.0,
            inputs=[n_pclamp],
        ))
        nodes.append(make_node(n_padd, "MathScalar", math_op=0, scalar_b=pump_bone["local_pos"][0], inputs=[n_premap]))
        nodes.append(make_node(n_pmake, "MakeVec3", vec_a=pump_bone["local_pos"], inputs=[n_padd]))
        nodes.append(make_node(
            n_pcomp, "ComposeTransform",
            quat_a=pump_bone["local_rot"],
            vec_c=pump_bone["local_scl"],
            inputs=[n_pmake],
        ))
        nodes.append(make_node(n_pset, "SetBoneLocal", primary=pump, weight=1.0, inputs=[n_pcomp]))
        last_id = n_pset
        leg_end_ids.append(n_pset)

    # -------------------------------------------------------------------------
    # MODULE 5 (FK controls on cannon_01..03 and hatches) runs before pistons/jiggle
    # so cannon_01 recoil drives topcord spring goals and piston attachments stay exact.
    # FK controls live in ParentBone space with OffsetTransform=bindLocal(bone), so
    # GetControl already carries bindModelRot(bone) -> quat_a MUST be identity.
    # -------------------------------------------------------------------------
    for bname in fk_bones:
        g_id = f"fk_g_{bname}"
        p_id = f"fk_p_{bname}"
        nodes.append(make_node(g_id, "GetControl", control=f"{bname}_ctrl", inputs=[last_id]))
        nodes.append(make_node(
            p_id,
            "ParentConstraint",
            primary=bname,
            scalar_a=1.0,
            scalar_c=2.0,  # rotation-only so FK controls can never detach muzzle/hatches
            quat_a=(0.0, 0.0, 0.0, 1.0),
            inputs=[g_id],
        ))
        last_id = p_id

    # -------------------------------------------------------------------------
    # MODULE 4: FWD Piston Rig (22 hydraulic pairs, bidirectional maintain-offset AimConstraint)
    # -------------------------------------------------------------------------
    piston_starts = [b["name"] for b in bones if "piston" in b["name"] and "_01" in b["name"]]
    for start_name in piston_starts:
        end_name = start_name.replace("_01_", "_02_") if "_01_" in start_name else start_name.replace("_01", "_02")
        if end_name not in by_name:
            continue
        s_pos = by_name[start_name]["model_pos"]
        e_pos = by_name[end_name]["model_pos"]
        n_s = f"pis_a_{start_name}"
        n_e = f"pis_a_{end_name}"
        nodes.append(make_aim_node(n_s, start_name, by_name, e_pos, secondary=end_name, inputs=[last_id]))
        nodes.append(make_aim_node(n_e, end_name, by_name, s_pos, secondary=start_name, inputs=[n_s]))
        last_id = n_e

    # -------------------------------------------------------------------------
    # MODULE 6: FWD Jiggle Rig (19 cords & antenna, model-space SpringStep + root AimConstraint)
    # UE5 Add Jiggle params: Strength=4.0, CriticalDamping=0.4 ->
    #   omega_n = 2*pi*4.0 = 25.133, k = omega_n^2 = 631.65, c = 2*0.4*omega_n = 20.11
    # -------------------------------------------------------------------------
    jiggle_tips = [b for b in bones if ("cord" in b["name"] or "antenna" in b["name"]) and "_02_" in b["name"]]
    for slot_idx, tip_b in enumerate(jiggle_tips):
        tip_name = tip_b["name"]
        root_name = bones[tip_b["parent"]]["name"]
        sp_id = f"jig_sp_{tip_name}"
        aim_id = f"jig_aim_{root_name}"
        nodes.append(make_node(
            sp_id,
            "SpringStep",
            primary=tip_name,
            scalar_a=1.0,  # model-space spring
            scalar_c=0.0,  # read goalPos from tip's own current model-space position
            spring_k=631.65,
            spring_d=20.11,
            clamp_max=0.35,
            iterations=slot_idx,
            weight=1.0,
            inputs=[last_id],
        ))
        nodes.append(make_aim_node(aim_id, root_name, by_name, tip_b["model_pos"], inputs=[sp_id]))
        last_id = aim_id

    # -------------------------------------------------------------------------
    # Pose Presets
    # -------------------------------------------------------------------------
    presets = [
        ("Default", []),
        ("CrouchCombat", [
            ("base_ctrl", (0.0, -0.55, 0.0), (0.0, 0.0, 0.0, 1.0)),
            ("cannon_ctrl", (1.5, -0.35, 0.0), (0.0, 0.0, 0.0, 1.0)),
        ]),
        ("AimLeftHigh", [
            ("base_ctrl", (0.0, -0.20, 0.0), (0.0, 0.0, 0.0, 1.0)),
            ("cannon_ctrl", (-3.5, 1.80, -1.0), (0.0, 0.0, 0.0, 1.0)),
        ]),
        ("StepFrontLeft", [
            ("base_ctrl", (-0.15, -0.15, -0.10), (0.0, 0.0, 0.0, 1.0)),
            ("leg_fr_04_l_ctrl", (0.20, 0.85, 0.50), (0.0, 0.0, 0.0, 1.0)),
        ]),
    ]

    # -------------------------------------------------------------------------
    # Serialize KiteEngine AnimationRigGraph DSL
    # -------------------------------------------------------------------------
    lines = [
        f"# KiteFileIdentity: 1 {FILE_IDENTITY}",
        "AnimationRigGraph {",
        "    version: 2",
        f'    id: "{ASSET_ID}"',
        f'    name: "{ASSET_NAME}"',
        f'    skeletonRef: "{SKELETON_REF}"',
        f'    signature: "{sig}"',
    ]

    for c in controls:
        lines.append("")
        emit_block_lines(lines, 1, "RigControl", [
            ("name", f'"{c["name"]}"'),
            ("parentName", f'"{c["parentName"]}"' if c["parentName"] else None),
            ("parentSpace", str(c["parentSpace"])),
            ("valueType", str(c["valueType"])),
            ("offsetPos", fmt_vec(c["offsetPos"])),
            ("offsetRot", fmt_vec(c["offsetRot"])),
            ("offsetScale", fmt_vec(c["offsetScale"])),
            ("defaultPos", "[0, 0, 0]"),
            ("defaultRot", "[0, 0, 0, 1]"),
            ("defaultScale", "[1, 1, 1]"),
            ("defaultScalar", "0"),
            ("defaultBool", "true" if c["defaultBool"] else "false"),
            ("clampTrans", "false"),
            ("minTrans", "[-10, -10, -10]"),
            ("maxTrans", "[10, 10, 10]"),
            ("clampRot", "false"),
            ("minRotDeg", "[-180, -180, -180]"),
            ("maxRotDeg", "[180, 180, 180]"),
            ("clampScale", "false"),
            ("minScale", "[0.01, 0.01, 0.01]"),
            ("maxScale", "[10, 10, 10]"),
            ("clampScalar", "false"),
            ("minScalar", "0"),
            ("maxScalar", "1"),
            ("shape", str(c["shape"])),
            ("shapeScale", fmt_f(c["shapeScale"])),
            ("shapeColor", fmt_vec(c["shapeColor"])),
            ("visible", "true" if c["visible"] else "false"),
        ])

    for n in nodes:
        lines.append("")
        props = [
            ("id", f'"{n["id"]}"'),
            ("opCode", f'"{n["opCode"]}"'),
            ("mathOp", str(n["mathOp"])),
            ("primaryBone", f'"{n["primaryBone"]}"' if n["primaryBone"] else None),
            ("secondaryBone", f'"{n["secondaryBone"]}"' if n["secondaryBone"] else None),
            ("endBone", f'"{n["endBone"]}"' if n["endBone"] else None),
            ("targetName", f'"{n["targetName"]}"' if n["targetName"] else None),
            ("controlName", f'"{n["controlName"]}"' if n["controlName"] else None),
            ("weight", fmt_f(n["weight"])),
            ("scalarA", fmt_f(n["scalarA"])),
            ("scalarB", fmt_f(n["scalarB"])),
            ("scalarC", fmt_f(n["scalarC"])),
            ("scalarD", fmt_f(n["scalarD"])),
            ("clampMin", fmt_f(n["clampMin"])),
            ("clampMax", fmt_f(n["clampMax"])),
            ("coneAngleDegrees", "45"),
            ("springStiffness", fmt_f(n["springStiffness"])),
            ("springDamping", fmt_f(n["springDamping"])),
            ("iterations", str(n["iterations"])),
            ("vecA", fmt_vec(n["vecA"])),
            ("vecB", fmt_vec(n["vecB"])),
            ("vecC", fmt_vec(n["vecC"])),
            ("quatA", fmt_vec(n["quatA"])),
            ("quatB", fmt_vec(n["quatB"])),
        ]
        if n["chain"]:
            props.append(("chainCount", str(len(n["chain"]))))
            for ci, cb in enumerate(n["chain"]):
                props.append((f"chain_{ci}", f'"{cb}"'))
        if n["inputs"]:
            props.append(("inputCount", str(len(n["inputs"]))))
            for ii, inp in enumerate(n["inputs"]):
                props.append((f"input_{ii}", f'"{inp}"'))
        emit_block_lines(lines, 1, "RigNode", props)

    for pname, entries in presets:
        lines.append("")
        lines.append("    RigPosePreset {")
        lines.append(f'        name: "{pname}"')
        for cname, pos, rot in entries:
            emit_block_lines(lines, 2, "Entry", [
                ("controlName", f'"{cname}"'),
                ("xfPos", fmt_vec(pos)),
                ("xfRot", fmt_vec(rot)),
                ("xfScale", "[1, 1, 1]"),
                ("scalar", "0"),
            ])
        lines.append("    }")

    lines.append("}")
    OUT_PATH.write_text("\n".join(lines) + "\n", encoding="utf-8")
    print(f"Wrote {OUT_PATH}")
    print(f"  controls={len(controls)}, nodes={len(nodes)}, pistons={len(piston_starts)}, jiggles={len(jiggle_tips)}, fk={len(fk_bones)}")
    print(f"  cannon_ctrl bind offset (m): {[round(x, 4) for x in cannon_ctrl_pos]}")
    print(f"  base_ctrl bind offset (m):   {[round(x, 4) for x in base_pos]}")


if __name__ == "__main__":
    build_rig()
