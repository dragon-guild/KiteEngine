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

"""Deterministic generator for M1A1 Abrams Control Rig & Animator Controller.

Controls:
  - cog_ctrl              -> cog_jnt (hull heave/pitch/roll in parent bone-local space)
  - turret_ctrl           -> turret_jnt (turret yaw around bone-local +Z)
  - gun_ctrl              -> gun_jnt (gun elevation/depression around bone-local +Y)
  - gun_recoil_ctrl       -> gun_1_jnt (axial barrel recoil slide along bone-local -X)
  - mg_ctrl               -> mg_jnt (commander .50 cal rotation)
  - lf_susp_02..08_ctrl   -> lf_wheel_02..08_track_jnt (7 left road-wheel vertical travel)
  - rt_susp_02..08_ctrl   -> rt_wheel_02..08_track_jnt (7 right road-wheel vertical travel)
  - lf_wheel_01..09_ctrl  -> lf_wheel_01..09_jnt (9 left wheels spin around bone-local +Y)
  - rt_wheel_01..09_ctrl  -> rt_wheel_01..09_jnt (9 right wheels spin around bone-local +Y)
  - Twin 4-segment whip antennas (lf_antenna_1..4_jnt, rt_antenna_1..4_jnt) via SpringStep + AimConstraint
"""

from __future__ import annotations

import sys
from pathlib import Path

TOOLS_DIR = Path(__file__).resolve().parent
if str(TOOLS_DIR) not in sys.path:
    sys.path.insert(0, str(TOOLS_DIR))

import generate_mech_rig as gmr  # noqa: E402

REPO_ROOT = TOOLS_DIR.parents[2]
SKEL_PATH = REPO_ROOT / "Samples" / "ControlRig" / "Content" / "characters" / "M1A1Abrams" / "M1A1Abrams_Skeleton.kiteasset"
OUT_RIG_PATH = REPO_ROOT / "Samples" / "ControlRig" / "Content" / "characters" / "M1A1Abrams" / "M1A1Abrams_ControlRig.kiteasset"
OUT_CTRL_PATH = REPO_ROOT / "Samples" / "ControlRig" / "Content" / "characters" / "M1A1Abrams" / "M1A1Abrams_Controller.kiteasset"

RIG_FILE_IDENTITY = 7300000000002000110
CTRL_FILE_IDENTITY = 7300000000002000111
RIG_ID = "rig-m1a1-abrams-v1"
RIG_NAME = "M1A1Abrams_ControlRig"
CTRL_ID = "anim-m1a1-abrams-ctrl-v1"
CTRL_NAME = "M1A1Abrams_Controller"
SKELETON_REF = "characters/M1A1Abrams/M1A1Abrams_Skeleton.kiteasset"
RIG_REF = "characters/M1A1Abrams/M1A1Abrams_ControlRig.kiteasset"

IDENTITY_Q = (0.0, 0.0, 0.0, 1.0)


def add_parent_bone_ctrl(controls, bones, by_name, ctrl_name: str, bone_name: str, shape: int, shape_scale: float, color, visible: bool = False):
    b = by_name[bone_name]
    parent_name = bones[b["parent"]]["name"]
    controls.append(gmr.make_ctrl(
        ctrl_name,
        1,  # ParentBone space
        parent_name,
        offset_pos=b["local_pos"],
        offset_rot=b["local_rot"],
        offset_scale=b["local_scl"],
        visible=visible,
        shape=shape,
        shape_scale=shape_scale,
        color=color,
    ))


def add_parent_constraint_chain(nodes, last_id: str | None, tag: str, ctrl_name: str, bone_name: str, rotation_only: bool):
    g_id = f"{tag}_g"
    p_id = f"{tag}_p"
    nodes.append(gmr.make_node(g_id, "GetControl", control=ctrl_name, inputs=[last_id] if last_id else []))
    nodes.append(gmr.make_node(
        p_id,
        "ParentConstraint",
        primary=bone_name,
        scalar_a=1.0,  # preserve local scale under FBX_Node_0 0.01 cm->m scale
        scalar_c=2.0 if rotation_only else 0.0,
        quat_a=IDENTITY_Q,
        inputs=[g_id],
    ))
    return p_id


def build_abrams_rig():
    sig, bones, by_name = gmr.load_skeleton(SKEL_PATH)
    controls = []
    nodes = []

    COL_HULL = (0.98, 0.62, 0.18, 1.0)
    COL_TURRET = (0.18, 0.88, 0.96, 1.0)
    COL_GUN = (0.96, 0.88, 0.20, 1.0)
    COL_LEFT = (0.20, 0.92, 0.36, 1.0)
    COL_RIGHT = (0.96, 0.24, 0.24, 1.0)

    # 1. Hull / Turret / Gun / Recoil / MG controls
    add_parent_bone_ctrl(controls, bones, by_name, "cog_ctrl", "cog_jnt", shape=1, shape_scale=120.0, color=COL_HULL, visible=True)
    add_parent_bone_ctrl(controls, bones, by_name, "turret_ctrl", "turret_jnt", shape=0, shape_scale=110.0, color=COL_TURRET, visible=True)
    add_parent_bone_ctrl(controls, bones, by_name, "gun_ctrl", "gun_jnt", shape=3, shape_scale=45.0, color=COL_GUN, visible=True)
    add_parent_bone_ctrl(controls, bones, by_name, "gun_recoil_ctrl", "gun_1_jnt", shape=1, shape_scale=24.0, color=COL_GUN, visible=False)
    add_parent_bone_ctrl(controls, bones, by_name, "mg_ctrl", "mg_jnt", shape=3, shape_scale=22.0, color=COL_TURRET, visible=False)

    # 2. 14 track road-wheel vertical suspension controls (children of root_jnt)
    for side, col in (("lf", COL_LEFT), ("rt", COL_RIGHT)):
        for i in range(2, 9):
            ctrl_name = f"{side}_susp_0{i}_ctrl"
            bone_name = f"{side}_wheel_0{i}_track_jnt"
            add_parent_bone_ctrl(controls, bones, by_name, ctrl_name, bone_name, shape=1, shape_scale=28.0, color=col, visible=False)

    # 3. 18 wheel spin controls (9 left + 9 right; 01=sprocket, 02..08=road wheels, 09=idler)
    for side, col in (("lf", COL_LEFT), ("rt", COL_RIGHT)):
        for i in range(1, 10):
            ctrl_name = f"{side}_wheel_0{i}_ctrl"
            bone_name = f"{side}_wheel_0{i}_jnt"
            add_parent_bone_ctrl(controls, bones, by_name, ctrl_name, bone_name, shape=0, shape_scale=35.0, color=col, visible=False)

    # -------------------------------------------------------------------------
    # Rig graph evaluation order (strictly parent -> child)
    # -------------------------------------------------------------------------
    last_id = None
    last_id = add_parent_constraint_chain(nodes, last_id, "hull_cog", "cog_ctrl", "cog_jnt", rotation_only=False)
    last_id = add_parent_constraint_chain(nodes, last_id, "turret", "turret_ctrl", "turret_jnt", rotation_only=True)
    last_id = add_parent_constraint_chain(nodes, last_id, "gun", "gun_ctrl", "gun_jnt", rotation_only=True)
    last_id = add_parent_constraint_chain(nodes, last_id, "gun_recoil", "gun_recoil_ctrl", "gun_1_jnt", rotation_only=False)
    last_id = add_parent_constraint_chain(nodes, last_id, "mg", "mg_ctrl", "mg_jnt", rotation_only=True)

    # Road-wheel suspension bones BEFORE road-wheel spin bones
    for side in ("lf", "rt"):
        for i in range(2, 9):
            last_id = add_parent_constraint_chain(
                nodes, last_id, f"susp_{side}_{i}", f"{side}_susp_0{i}_ctrl", f"{side}_wheel_0{i}_track_jnt", rotation_only=False
            )

    # All 18 wheel spin bones
    for side in ("lf", "rt"):
        for i in range(1, 10):
            last_id = add_parent_constraint_chain(
                nodes, last_id, f"whl_{side}_{i}", f"{side}_wheel_0{i}_ctrl", f"{side}_wheel_0{i}_jnt", rotation_only=True
            )

    # Twin 4-segment whip antennas via SpringStep + maintain-offset AimConstraint
    jiggle_slot = 0
    for side in ("lf", "rt"):
        for seg in (1, 2, 3):
            root_b = f"{side}_antenna_{seg}_jnt"
            tip_b = f"{side}_antenna_{seg + 1}_jnt"
            sp_id = f"ant_sp_{side}_{seg}"
            aim_id = f"ant_aim_{side}_{seg}"
            # Tip grows stiffer near base, looser toward top whip
            stiff = 560.0 - 110.0 * (seg - 1)
            damp = 19.0 - 3.0 * (seg - 1)
            nodes.append(gmr.make_node(
                sp_id,
                "SpringStep",
                primary=tip_b,
                scalar_a=1.0,  # model-space spring
                scalar_c=0.0,  # goalPos = tip's own current model-space position
                spring_k=stiff,
                spring_d=damp,
                clamp_max=0.22,
                iterations=jiggle_slot,
                weight=1.0,
                inputs=[last_id],
            ))
            nodes.append(gmr.make_aim_node(
                aim_id,
                root_b,
                by_name,
                by_name[tip_b]["model_pos"],
                preferred_up=(0.0, 0.0, 1.0),
                inputs=[sp_id],
            ))
            last_id = aim_id
            jiggle_slot += 1

    # Serialize AnimationRigGraph
    lines = [
        f"# KiteFileIdentity: 1 {RIG_FILE_IDENTITY}",
        "AnimationRigGraph {",
        "    version: 2",
        f'    id: "{RIG_ID}"',
        f'    name: "{RIG_NAME}"',
        f'    skeletonRef: "{SKELETON_REF}"',
        f'    signature: "{sig}"',
    ]
    for c in controls:
        lines.append("")
        gmr.emit_block_lines(lines, 1, "RigControl", [
            ("name", f'"{c["name"]}"'),
            ("parentName", f'"{c["parentName"]}"' if c["parentName"] else None),
            ("parentSpace", str(c["parentSpace"])),
            ("valueType", str(c["valueType"])),
            ("offsetPos", gmr.fmt_vec(c["offsetPos"])),
            ("offsetRot", gmr.fmt_vec(c["offsetRot"])),
            ("offsetScale", gmr.fmt_vec(c["offsetScale"])),
            ("defaultPos", "[0, 0, 0]"),
            ("defaultRot", "[0, 0, 0, 1]"),
            ("defaultScale", "[1, 1, 1]"),
            ("defaultScalar", "0"),
            ("defaultBool", "true" if c["defaultBool"] else "false"),
            ("clampTrans", "false"),
            ("minTrans", "[-100, -100, -100]"),
            ("maxTrans", "[100, 100, 100]"),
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
            ("shapeScale", gmr.fmt_f(c["shapeScale"])),
            ("shapeColor", gmr.fmt_vec(c["shapeColor"])),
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
            ("weight", gmr.fmt_f(n["weight"])),
            ("scalarA", gmr.fmt_f(n["scalarA"])),
            ("scalarB", gmr.fmt_f(n["scalarB"])),
            ("scalarC", gmr.fmt_f(n["scalarC"])),
            ("scalarD", gmr.fmt_f(n["scalarD"])),
            ("clampMin", gmr.fmt_f(n["clampMin"])),
            ("clampMax", gmr.fmt_f(n["clampMax"])),
            ("coneAngleDegrees", "45"),
            ("springStiffness", gmr.fmt_f(n["springStiffness"])),
            ("springDamping", gmr.fmt_f(n["springDamping"])),
            ("iterations", str(n["iterations"])),
            ("vecA", gmr.fmt_vec(n["vecA"])),
            ("vecB", gmr.fmt_vec(n["vecB"])),
            ("vecC", gmr.fmt_vec(n["vecC"])),
            ("quatA", gmr.fmt_vec(n["quatA"])),
            ("quatB", gmr.fmt_vec(n["quatB"])),
        ]
        if n["inputs"]:
            props.append(("inputCount", str(len(n["inputs"]))))
            for ii, inp in enumerate(n["inputs"]):
                props.append((f"input_{ii}", f'"{inp}"'))
        gmr.emit_block_lines(lines, 1, "RigNode", props)

    lines.append("")
    lines.append("    RigPosePreset {")
    lines.append('        name: "Default"')
    lines.append("    }")
    lines.append("}")
    OUT_RIG_PATH.write_text("\n".join(lines) + "\n", encoding="utf-8")

    # Serialize AnimatorController (BindPose -> ExecuteRigGraph -> OutputPose)
    ctrl_lines = [
        f"# KiteFileIdentity: 1 {CTRL_FILE_IDENTITY}",
        "AnimatorController {",
        f'    id: "{CTRL_ID}"',
        f'    name: "{CTRL_NAME}"',
        "    version: 1",
        f'    skeletonRef: "{SKELETON_REF}"',
        f'    signature: "{sig}"',
        '    entryStateId: "st_idle"',
        "",
        "    State {",
        '        id: "st_idle"',
        '        name: "Idle"',
        '        nodeType: "BindPose"',
        '        speedMultiplier: 1',
        "        loop: true",
        "        graphPosition: [240, 160]",
        "    }",
        "",
        "    PoseGraphNode {",
        '        id: "n_bind"',
        '        name: "BindPose"',
        '        nodeType: "BindPose"',
        '        targetRef: ""',
        "        graphPosition: [160, 320]",
        "    }",
        "",
        "    PoseGraphNode {",
        '        id: "n_rig"',
        '        name: "AbramsControlRig"',
        '        nodeType: "ExecuteRigGraph"',
        f'        targetRef: "{RIG_REF}"',
        "        graphPosition: [440, 320]",
        "    }",
        "",
        "    PoseGraphNode {",
        '        id: "n_out"',
        '        name: "OutputPose"',
        '        nodeType: "OutputPose"',
        '        targetRef: ""',
        "        graphPosition: [740, 320]",
        "    }",
        "",
        "    PoseGraphLink {",
        '        id: "l_bind_to_rig"',
        '        fromNodeId: "n_bind"',
        '        toNodeId: "n_rig"',
        '        inputPin: "Input"',
        "    }",
        "",
        "    PoseGraphLink {",
        '        id: "l_rig_to_out"',
        '        fromNodeId: "n_rig"',
        '        toNodeId: "n_out"',
        '        inputPin: "Input"',
        "    }",
        "}",
    ]
    OUT_CTRL_PATH.write_text("\n".join(ctrl_lines) + "\n", encoding="utf-8")

    print(f"Wrote {OUT_RIG_PATH} (controls={len(controls)}, nodes={len(nodes)}, jiggles={jiggle_slot})")
    print(f"Wrote {OUT_CTRL_PATH}")


if __name__ == "__main__":
    build_abrams_rig()
