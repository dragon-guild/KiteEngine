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

"""Audit Editor/UI/src and Editor/src for unexplained hardcoded color literals.

Transparent ImVec4(0, 0, 0, 0) / IM_COL32(0, 0, 0, 0) are permitted.
Legitimate 3D gizmos, node-graph/curve data visualizations, and splash artwork
are listed explicitly in ALLOWLIST with a justification.
"""

from __future__ import annotations

import pathlib
import re
import sys

REPO_ROOT = pathlib.Path(__file__).resolve().parent.parent
SCAN_DIRS = [
    REPO_ROOT / "Editor" / "UI" / "src",
    REPO_ROOT / "Editor" / "src",
]

# Relative POSIX path -> documented reason for retaining domain-specific literals.
ALLOWLIST: dict[str, str] = {
    "Editor/UI/src/EditorTheme.cpp": "Canonical theme token definition file",
    "Editor/UI/src/AnimationRigView.cpp": "3D orientation cube face colors and L/R/Center bone dots",
    "Editor/UI/src/AnimationStudioPreview.cpp": "3D skeleton/bone viewport debug visualization",
    "Editor/UI/src/RectTransformGizmo.cpp": "2D/3D RectTransform viewport manipulation gizmo",
    "Editor/UI/src/NodeCanvasWidget.cpp": "Node graph canvas grid, pin type hues, and wires",
    "Editor/UI/src/CurveEditorWidget.cpp": "Curve editor grid, tangent handles, and channel curves",
    "Editor/UI/src/VFXEditorPanel_NodeGraph.cpp": "VFX node graph category headers and wires",
    "Editor/UI/src/AnimationControllerModel.cpp": "FSM state node category headers and pins",
    "Editor/UI/src/AnimationControllerGraphView.cpp": "BlendSpace 2D triangulation visualization",
    "Editor/UI/src/MaterialGraphStudioPanel.cpp": "Material graph node category header colors",
    "Editor/UI/src/ProfilerPanel.cpp": "Profiler flamegraph category bars",
    "Editor/UI/src/UICanvasDesignerPanel.cpp": "Canvas artboard checkerboard/grid visualization",
    "Editor/src/Services/ViewportSceneWindow.cpp": "3D audio radius/cone viewport gizmos",
    "Editor/src/Services/ViewportSunOrbitHelper.cpp": "3D sun/moon orbit viewport gizmo",
    "Editor/src/Services/WorldPartitionPanel.cpp": "World partition cell occupancy map",
    "Editor/src/EditorSplashScreen.cpp": "Startup splash screen brand artwork",
}

IMVEC4_RE = re.compile(
    r"\bImVec4\s*\(\s*([0-9]*\.?[0-9]+f?)\s*,\s*([0-9]*\.?[0-9]+f?)\s*,\s*([0-9]*\.?[0-9]+f?)\s*,\s*([0-9]*\.?[0-9]+f?)\s*\)"
)
IMCOL32_RE = re.compile(
    r"\bIM_COL32\s*\(\s*([0-9]+)\s*,\s*([0-9]+)\s*,\s*([0-9]+)\s*,\s*([0-9]+)\s*\)"
)


def is_all_zero(groups: tuple[str, ...]) -> bool:
    for g in groups:
        val = float(g.rstrip("fF"))
        if val != 0.0:
            return False
    return True


def strip_line_comment(line: str) -> str:
    idx = line.find("//")
    return line if idx < 0 else line[:idx]


def main() -> int:
    violations: list[str] = []
    allowlisted_hits: dict[str, int] = {}

    for scan_dir in SCAN_DIRS:
        if not scan_dir.exists():
            continue
        for path in sorted(scan_dir.rglob("*.cpp")):
            rel = path.relative_to(REPO_ROOT).as_posix()
            text = path.read_text(encoding="utf-8", errors="ignore")
            in_block_comment = False
            for lineno, raw_line in enumerate(text.splitlines(), 1):
                line = raw_line
                if in_block_comment:
                    end = line.find("*/")
                    if end < 0:
                        continue
                    line = line[end + 2 :]
                    in_block_comment = False
                while "/*" in line:
                    start = line.find("/*")
                    end = line.find("*/", start + 2)
                    if end < 0:
                        line = line[:start]
                        in_block_comment = True
                        break
                    line = line[:start] + line[end + 2 :]
                code = strip_line_comment(line)

                matched = False
                for m in IMVEC4_RE.finditer(code):
                    if not is_all_zero(m.groups()):
                        matched = True
                        break
                if not matched:
                    for m in IMCOL32_RE.finditer(code):
                        if not is_all_zero(m.groups()):
                            matched = True
                            break

                if matched:
                    if rel in ALLOWLIST:
                        allowlisted_hits[rel] = allowlisted_hits.get(rel, 0) + 1
                    else:
                        violations.append(f"{rel}:{lineno}: {raw_line.strip()}")

    if violations:
        print(f"[FAIL] Found {len(violations)} unexplained hardcoded UI color literal(s):")
        for v in violations:
            print(f"  {v}")
        return 1

    print(
        f"[PASS] Editor UI color audit: 0 unexplained literals "
        f"({len(allowlisted_hits)} allowlisted domain/gizmo files, "
        f"{sum(allowlisted_hits.values())} documented hits)"
    )
    return 0


if __name__ == "__main__":
    sys.exit(main())
