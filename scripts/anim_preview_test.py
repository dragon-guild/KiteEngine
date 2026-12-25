#!/usr/bin/env python3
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

"""Automated Animation & Motion Matching Visual Preview + QA Runner.

Drives KiteEditor via --capture-plan to preview animations in both Animation Studio
(with Motion Matching 3D diff gizmos, Rewind Debugger & direct MM asset editor) and
live PIE (with synthetic gameplay keys and per-frame telemetry), then composes labeled
Contact Sheet PNGs (and optional MP4 video via ffmpeg) and writes qa_report.json.
"""

from __future__ import annotations

import argparse
import json
import math
import shutil
import subprocess
import sys
from pathlib import Path
from typing import Any

from PIL import Image, ImageDraw, ImageStat

REPO_ROOT = Path(__file__).resolve().parent.parent


def resolve_path(raw: str, base: Path = REPO_ROOT) -> Path:
    p = Path(raw)
    return p if p.is_absolute() else (base / p)


def build_studio_plan(out_dir: Path, asset: str, mm_asset: str) -> tuple[Path, list[tuple[str, str]]]:
    frames = [
        ("studio_00.png", "Idle (yaw=0, spd=0)"),
        ("studio_01.png", "Walk (yaw=0, spd=2.0)"),
        ("studio_02.png", "Run (yaw=0, spd=4.5)"),
        ("studio_03.png", "Turn+45 (yaw=45, spd=4.2)"),
        ("studio_04.png", "Turn-90 (yaw=-90, spd=3.8)"),
        ("studio_05.png", "Sprint (yaw=0, spd=6.0)"),
    ]
    lines = [
        f"output_dir {out_dir.as_posix()}",
        f"anim_open_asset {asset}",
        "anim_studio_mode controller",
        "anim_gizmos 1 1 1",
        "anim_camera 35 16 1.0",
        "pie_mm_record studio 1",
        "anim_play 1",
        "anim_sample_begin studio",
        "wait 8",
        "anim_sample_mark idle",
        "anim_mm_drive 0 0.0",
        "wait 10",
        f"anim_capture_preview {frames[0][0]}",
        "anim_sample_mark walk",
        "anim_mm_drive 0 2.0",
        "wait 16",
        f"anim_capture_preview {frames[1][0]}",
        "anim_sample_mark run",
        "anim_mm_drive 0 4.5",
        "wait 18",
        f"anim_capture_preview {frames[2][0]}",
        "anim_sample_mark turn_pos45",
        "anim_mm_drive 45 4.2",
        "wait 18",
        f"anim_capture_preview {frames[3][0]}",
        "anim_sample_mark turn_neg90",
        "anim_mm_drive -90 3.8",
        "wait 18",
        f"anim_capture_preview {frames[4][0]}",
        "anim_sample_mark sprint",
        "anim_mm_drive 0 6.0",
        "wait 18",
        f"anim_capture_preview {frames[5][0]}",
        "anim_rewind_scrub studio prev_switch 1",
        "wait 4",
        "capture_editor studio_rewind_editor.png",
        "anim_sample_end studio_metrics.json",
    ]
    if mm_asset:
        lines.extend([
            f"anim_open_asset {mm_asset}",
            "wait 6",
            "capture_editor studio_mm_asset_editor.png",
        ])
    lines.extend([
        "assert_no_errors",
        "quit",
    ])
    plan_path = out_dir / "studio_plan.txt"
    plan_path.write_text("\n".join(lines) + "\n", encoding="utf-8")
    return plan_path, frames


def build_pie_plan(out_dir: Path, scene: str, entity: str) -> tuple[Path, list[tuple[str, str]]]:
    frames = [
        ("pie_00.png", "Idle"),
        ("pie_01.png", "Walk (Alt+W)"),
        ("pie_02.png", "Run (W)"),
        ("pie_03.png", "Sprint (W+Shift)"),
        ("pie_04.png", "Pivot 180 (S)"),
        ("pie_05.png", "Strafe Left (Tab+A)"),
        ("pie_06.png", "Crouch Walk (C+W)"),
        ("pie_07.png", "Decel / Stop"),
        ("pie_08.png", "Settled Idle"),
    ]
    lines = [
        f"output_dir {out_dir.as_posix()}",
        f"scene {scene}",
        "wait 4",
        "compile_scripts",
        "wait 4",
        "viewport_debug 1 0",
        "play",
        "wait 10",
        f"pie_mm_record {entity} 1",
        f"anim_sample_begin {entity}",
        "anim_sample_mark idle",
        "wait 10",
        f"capture_viewport {frames[0][0]}",
        "anim_sample_mark walk",
        "pie_key_down LeftAlt",
        "pie_key_down W",
        "wait 20",
        f"capture_viewport {frames[1][0]}",
        "anim_sample_mark run",
        "pie_key_up LeftAlt",
        "wait 24",
        f"capture_viewport {frames[2][0]}",
        "anim_sample_mark sprint",
        "pie_key_down LeftShift",
        "wait 26",
        f"capture_viewport {frames[3][0]}",
        "anim_sample_mark pivot_180",
        "pie_key_up LeftShift",
        "pie_key_up W",
        "pie_key_down S",
        "wait 22",
        f"capture_viewport {frames[4][0]}",
        "anim_sample_mark strafe_left",
        "pie_key_up S",
        "pie_key_tap Tab",
        "pie_key_down A",
        "wait 26",
        f"capture_viewport {frames[5][0]}",
        "anim_sample_mark crouch_walk",
        "pie_key_up A",
        "pie_key_tap Tab",
        "pie_key_tap C",
        "pie_key_down W",
        "wait 26",
        f"capture_viewport {frames[6][0]}",
        "anim_sample_mark stop_decel",
        "pie_key_up W",
        "pie_key_tap C",
        "wait 14",
        f"capture_viewport {frames[7][0]}",
        "anim_sample_mark settled_idle",
        "wait 24",
        f"capture_viewport {frames[8][0]}",
        "capture_editor pie_editor.png",
        "pie_keys_clear",
        "anim_sample_end pie_metrics.json",
        "stop",
        "assert_no_errors",
        "quit",
    ]
    plan_path = out_dir / "pie_plan.txt"
    plan_path.write_text("\n".join(lines) + "\n", encoding="utf-8")
    return plan_path, frames


def build_actions_plan(out_dir: Path, scene: str, entity: str) -> tuple[Path, list[tuple[str, str]]]:
    frames = [
        ("act_00.png", "Approach Hurdle"),
        ("act_01.png", "Hurdle Vault Mid"),
        ("act_02.png", "Hurdle Landed"),
        ("act_03.png", "Pistol Equipped (2)"),
        ("act_04.png", "Pistol Fire (F)"),
        ("act_05.png", "Pistol Reload (R)"),
        ("act_06.png", "Rifle Equipped (3)"),
        ("act_07.png", "Rifle Fire+Move"),
        ("act_08.png", "Back Unarmed (1)"),
    ]
    lines = [
        f"output_dir {out_dir.as_posix()}",
        f"scene {scene}",
        "wait 4",
        "compile_scripts",
        "wait 4",
        "viewport_debug 0 0",
        "play",
        "wait 10",
        f"anim_sample_begin {entity}",
        "anim_sample_mark approach_hurdle",
        "pie_key_down LeftShift",
        "pie_key_down W",
        "wait 180",
        f"capture_viewport {frames[0][0]}",
        "anim_sample_mark hurdle_vault",
        "pie_key_tap Space",
        "wait 20",
        f"capture_viewport {frames[1][0]}",
        "anim_sample_mark hurdle_land",
        "pie_key_up LeftShift",
        "pie_key_up W",
        "wait 90",
        f"capture_viewport {frames[2][0]}",
        "anim_sample_mark pistol_equip",
        "pie_key_tap D2",
        "wait 24",
        f"capture_viewport {frames[3][0]}",
        "anim_sample_mark pistol_fire",
        "pie_key_tap F",
        "wait 10",
        f"capture_viewport {frames[4][0]}",
        "anim_sample_mark pistol_reload",
        "pie_key_tap R",
        "wait 30",
        f"capture_viewport {frames[5][0]}",
        "anim_sample_mark rifle_equip",
        "pie_key_tap D3",
        "wait 24",
        f"capture_viewport {frames[6][0]}",
        "anim_sample_mark rifle_fire_move",
        "pie_key_down D",
        "pie_key_tap F",
        "wait 20",
        f"capture_viewport {frames[7][0]}",
        "anim_sample_mark unarmed",
        "pie_key_up D",
        "pie_key_tap D1",
        "wait 24",
        f"capture_viewport {frames[8][0]}",
        "pie_keys_clear",
        "anim_sample_end actions_metrics.json",
        "stop",
        "assert_no_errors",
        "quit",
    ]
    plan_path = out_dir / "actions_plan.txt"
    plan_path.write_text("\n".join(lines) + "\n", encoding="utf-8")
    return plan_path, frames


def run_editor_plan(editor: Path, project: Path, plan: Path, rhi: str, timeout_s: int, log_path: Path) -> int:
    watchdog = REPO_ROOT / "scripts" / "run_with_watchdog.py"
    cmd = [
        sys.executable,
        str(watchdog),
        "--inactivity-timeout",
        str(timeout_s),
        "--",
        str(editor),
        "--project",
        str(project),
        f"--rhi={rhi}",
        f"--capture-plan={plan}",
    ]
    print(f"[RUN] {' '.join(cmd)}")
    proc = subprocess.run(cmd, cwd=REPO_ROOT, capture_output=True, text=True, encoding="utf-8", errors="replace")
    log_path.write_text((proc.stdout or "") + "\n" + (proc.stderr or ""), encoding="utf-8")
    if proc.returncode != 0:
        print(f"[ERROR] KiteEditor capture failed (exit={proc.returncode}); see {log_path}")
        tail = "\n".join((proc.stdout + "\n" + proc.stderr).splitlines()[-25:])
        print(tail)
    return proc.returncode


def check_image(path: Path) -> dict[str, Any]:
    if not path.is_file() or path.stat().st_size == 0:
        return {"path": str(path), "ok": False, "error": "missing_or_empty"}
    with Image.open(path) as im:
        rgb = im.convert("RGB")
        stat = ImageStat.Stat(rgb)
        mean = [round(x, 2) for x in stat.mean]
        stddev = [round(x, 2) for x in stat.stddev]
        avg_std = sum(stddev) / 3.0
        return {
            "path": str(path),
            "size": [rgb.width, rgb.height],
            "meanRGB": mean,
            "stddevRGB": stddev,
            "ok": avg_std > 2.0,
        }


def make_contact_sheet(
    out_dir: Path,
    frame_specs: list[tuple[str, str]],
    out_name: str,
    cols: int,
    metrics: dict[str, Any] | None = None,
) -> Path | None:
    tiles: list[tuple[Image.Image, str]] = []
    for fname, label in frame_specs:
        p = out_dir / fname
        if p.is_file():
            with Image.open(p) as im:
                tiles.append((im.convert("RGB").copy(), label))
    if not tiles:
        return None

    cell_w, cell_h = 480, 270
    label_h = 34
    pad = 8
    rows = math.ceil(len(tiles) / cols)
    sheet_w = pad + cols * (cell_w + pad)
    sheet_h = pad + rows * (cell_h + label_h + pad)
    sheet = Image.new("RGB", (sheet_w, sheet_h), (24, 26, 30))
    draw = ImageDraw.Draw(sheet)

    meta_by_mark: dict[str, dict[str, Any]] = {}
    if metrics and isinstance(metrics.get("frames"), list):
        for fr in metrics["frames"]:
            mk = fr.get("mark", "")
            if mk:
                meta_by_mark[mk] = fr

    for idx, (img, label) in enumerate(tiles):
        r = idx // cols
        c = idx % cols
        x = pad + c * (cell_w + pad)
        y = pad + r * (cell_h + label_h + pad)
        resized = img.resize((cell_w, cell_h), Image.Resampling.LANCZOS)
        sheet.paste(resized, (x, y))
        draw.rectangle([x, y + cell_h, x + cell_w, y + cell_h + label_h], fill=(38, 41, 48))
        extra = ""
        if metrics:
            frames_list = metrics.get("frames", [])
            mark_key = label.lower()
            sample = None
            for mk, fr in meta_by_mark.items():
                if mk.replace("_", " ") in mark_key or mk in mark_key:
                    sample = fr
                    break
            if sample is None and frames_list:
                sample = frames_list[min(len(frames_list) - 1, int((idx + 0.5) * len(frames_list) / max(1, len(tiles))))]
            if sample:
                db = sample.get("db") or "-"
                pr = sample.get("playRate", 1.0)
                ly = sample.get("layers", 0)
                extra = f" | DB:{db} PR:{pr:.2f} L:{ly}"
        draw.text((x + 8, y + cell_h + 10), f"[{idx:02d}] {label}{extra}", fill=(230, 234, 240))

    out_path = out_dir / out_name
    sheet.save(out_path)
    return out_path


def maybe_encode_video(out_dir: Path, frame_specs: list[tuple[str, str]], out_name: str) -> str | None:
    ffmpeg = shutil.which("ffmpeg")
    if not ffmpeg:
        return None
    concat_file = out_dir / "_ffmpeg_frames.txt"
    lines = []
    for fname, _ in frame_specs:
        p = out_dir / fname
        if p.is_file():
            lines.append(f"file '{p.as_posix()}'")
            lines.append("duration 0.65")
    if not lines:
        return None
    last_img = (out_dir / frame_specs[-1][0]).as_posix()
    lines.append(f"file '{last_img}'")
    concat_file.write_text("\n".join(lines) + "\n", encoding="utf-8")
    out_video = out_dir / out_name
    proc = subprocess.run(
        [ffmpeg, "-y", "-f", "concat", "-safe", "0", "-i", str(concat_file),
         "-vf", "pad=ceil(iw/2)*2:ceil(ih/2)*2", "-pix_fmt", "yuv420p", str(out_video)],
        capture_output=True, text=True
    )
    return str(out_video) if proc.returncode == 0 and out_video.is_file() else None


def evaluate_metrics(name: str, path: Path, checks: list[dict[str, Any]]) -> dict[str, Any] | None:
    if not path.is_file():
        checks.append({"name": f"{name}_metrics_exists", "ok": False, "detail": str(path)})
        return None
    data = json.loads(path.read_text(encoding="utf-8"))
    fc = int(data.get("frameCount", 0))
    nans = int(data.get("nanBoneCount", 0))
    overflows = int(data.get("blendStackOverflows", 0))
    checks.append({"name": f"{name}_frame_count", "ok": fc > 0, "value": fc})
    checks.append({"name": f"{name}_zero_nans", "ok": nans == 0, "value": nans})
    checks.append({"name": f"{name}_zero_blend_overflows", "ok": overflows == 0, "value": overflows})
    for key in ("maxPelvisDeltaM", "maxFootDeltaM", "maxLockedFootSlideM"):
        val = float(data.get(key, 0.0))
        checks.append({"name": f"{name}_{key}_finite", "ok": math.isfinite(val), "value": val})
    return data


def main() -> int:
    parser = argparse.ArgumentParser(description="Automated Animation & Motion Matching visual preview + QA tool.")
    parser.add_argument("--project", default="Samples/GASPAniGym/GASPAniGym.kiteproj")
    parser.add_argument("--editor", default="build/Editor/Release/KiteEditor.exe")
    parser.add_argument("--output", default="build/anim_preview_out")
    parser.add_argument("--mode", choices=["studio", "pie", "actions", "full"], default="full")
    parser.add_argument("--scene", default="scenes/GASPAniGym.kitescene")
    parser.add_argument("--entity", default="GASPHero")
    parser.add_argument("--asset", default="characters/UEFN_Mannequin/GASP_Mannequin_Controller.kiteasset")
    parser.add_argument("--mm-asset", default="characters/UEFN_Mannequin/PSNS_GASP_Locomotion.kiteasset")
    parser.add_argument("--rhi", choices=["dx12", "vulkan"], default="dx12")
    parser.add_argument("--plan", default="", help="Optional custom capture plan path.")
    parser.add_argument("--timeout", type=int, default=120)
    parser.add_argument("--video", action="store_true", help="Encode MP4 video if ffmpeg is available.")
    args = parser.parse_args()

    project = resolve_path(args.project)
    editor = resolve_path(args.editor)
    out_dir = resolve_path(args.output)
    out_dir.mkdir(parents=True, exist_ok=True)

    if not editor.is_file():
        print(f"[ERROR] Editor executable not found: {editor}")
        return 2
    if not project.is_file():
        print(f"[ERROR] Project file not found: {project}")
        return 2

    if args.plan:
        custom_plan = resolve_path(args.plan)
        return run_editor_plan(editor, project, custom_plan, args.rhi, args.timeout, out_dir / "custom.log")

    checks: list[dict[str, Any]] = []
    images: list[dict[str, Any]] = []
    report: dict[str, Any] = {
        "project": str(project),
        "rhi": args.rhi,
        "mode": args.mode,
        "checks": checks,
        "images": images,
        "artifacts": {},
    }

    if args.mode in ("studio", "full"):
        studio_plan, studio_frames = build_studio_plan(out_dir, args.asset, args.mm_asset)
        rc = run_editor_plan(editor, project, studio_plan, args.rhi, args.timeout, out_dir / "studio.log")
        checks.append({"name": "studio_editor_exit_zero", "ok": rc == 0, "value": rc})
        studio_metrics = evaluate_metrics("studio", out_dir / "studio_metrics.json", checks)
        for fname, _ in studio_frames:
            info = check_image(out_dir / fname)
            images.append(info)
            checks.append({"name": f"img_{fname}", "ok": info["ok"], "detail": info})
        for extra in ("studio_rewind_editor.png", "studio_mm_asset_editor.png"):
            if extra == "studio_mm_asset_editor.png" and not args.mm_asset:
                continue
            info = check_image(out_dir / extra)
            images.append(info)
            checks.append({"name": f"img_{extra}", "ok": info["ok"], "detail": info})
        sheet = make_contact_sheet(out_dir, studio_frames, "contact_sheet_studio.png", cols=3, metrics=studio_metrics)
        if sheet:
            report["artifacts"]["contact_sheet_studio"] = str(sheet)

    if args.mode in ("pie", "full"):
        pie_plan, pie_frames = build_pie_plan(out_dir, args.scene, args.entity)
        rc = run_editor_plan(editor, project, pie_plan, args.rhi, args.timeout, out_dir / "pie.log")
        checks.append({"name": "pie_editor_exit_zero", "ok": rc == 0, "value": rc})
        pie_metrics = evaluate_metrics("pie", out_dir / "pie_metrics.json", checks)
        if pie_metrics:
            obs = set(pie_metrics.get("observedDatabases", []))
            pr_min = float(pie_metrics.get("minPlayRate", 1.0))
            pr_max = float(pie_metrics.get("maxPlayRate", 1.0))
            checks.append({"name": "pie_playrate_bounded", "ok": (0.79 <= pr_min <= 1.26 and 0.79 <= pr_max <= 1.26), "value": [pr_min, pr_max]})
            checks.append({"name": "pie_saw_crouch_db", "ok": ("PSDB_GASP_Crouch" in obs or "PSDB_GASP_Crouch_Strafe" in obs), "value": sorted(obs)})
            checks.append({"name": "pie_saw_strafe_db", "ok": any("Strafe" in db for db in obs), "value": sorted(obs)})
        for fname, _ in pie_frames:
            info = check_image(out_dir / fname)
            images.append(info)
            checks.append({"name": f"img_{fname}", "ok": info["ok"], "detail": info})
        info_ed = check_image(out_dir / "pie_editor.png")
        images.append(info_ed)
        checks.append({"name": "img_pie_editor.png", "ok": info_ed["ok"], "detail": info_ed})
        sheet = make_contact_sheet(out_dir, pie_frames, "contact_sheet_pie.png", cols=3, metrics=pie_metrics)
        if sheet:
            report["artifacts"]["contact_sheet_pie"] = str(sheet)
        if args.video:
            vid = maybe_encode_video(out_dir, pie_frames, "pie_preview.mp4")
            report["artifacts"]["pie_video"] = vid if vid else "NOT_RUN (ffmpeg not found on PATH)"

    if args.mode in ("actions", "full"):
        act_plan, act_frames = build_actions_plan(out_dir, args.scene, args.entity)
        rc = run_editor_plan(editor, project, act_plan, args.rhi, args.timeout, out_dir / "actions.log")
        checks.append({"name": "actions_editor_exit_zero", "ok": rc == 0, "value": rc})
        act_metrics = evaluate_metrics("actions", out_dir / "actions_metrics.json", checks)
        if act_metrics:
            min_z = min((float(fr.get("pos", [0, 0, 0])[2]) for fr in act_metrics.get("frames", [])), default=0.0)
            max_y = max((float(fr.get("pos", [0, 0, 0])[1]) for fr in act_metrics.get("frames", [])), default=0.0)
            checks.append({"name": "actions_crossed_hurdle_z", "ok": min_z < -6.3, "value": min_z})
            checks.append({"name": "actions_hurdle_vertical_arc", "ok": max_y > 0.25, "value": max_y})
        for fname, _ in act_frames:
            info = check_image(out_dir / fname)
            images.append(info)
            checks.append({"name": f"img_{fname}", "ok": info["ok"], "detail": info})
        sheet = make_contact_sheet(out_dir, act_frames, "contact_sheet_actions.png", cols=3, metrics=act_metrics)
        if sheet:
            report["artifacts"]["contact_sheet_actions"] = str(sheet)

    passed = all(c["ok"] for c in checks)
    report["passed"] = passed
    report_path = out_dir / "qa_report.json"
    report_path.write_text(json.dumps(report, indent=2), encoding="utf-8")

    ok_count = sum(1 for c in checks if c["ok"])
    print(f"[{'PASS' if passed else 'FAIL'}] anim_preview_test: {ok_count}/{len(checks)} checks passed -> {report_path}")
    for c in checks:
        if not c["ok"]:
            print(f"  FAIL: {c['name']} -> {c.get('value', c.get('detail', ''))}")
    return 0 if passed else 1


if __name__ == "__main__":
    raise SystemExit(main())
