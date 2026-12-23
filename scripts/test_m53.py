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

"""M53 Material Expression, Domains & Shading Fidelity contract suite."""

from __future__ import annotations

import json
import re
import unittest
from pathlib import Path
from typing import Any


REPO_ROOT = Path(__file__).resolve().parent.parent
M53_DIR = (
    REPO_ROOT
    / "docs"
    / "milestones"
    / "MILESTONE_53_MATERIAL_EXPRESSION_DOMAINS_AND_SHADING"
)
ARCH_MD = M53_DIR / "ARCHITECTURE.md"
PLAN_MD = M53_DIR / "PLAN.md"
HERO_MANIFEST_JSON = M53_DIR / "evidence" / "s01_hero_manifest.json"
CAPABILITY_MATRIX_JSON = M53_DIR / "evidence" / "s01_capability_matrix.json"
BASELINE_REPORT_JSON = M53_DIR / "evidence" / "s03_baseline_report.json"

REQUIRED_HERO_IDS = (
    "skin_head",
    "hero_eye",
    "hair_cards",
    "car_paint_flakes",
    "thin_glass_bottle",
    "wet_asphalt_decals",
    "layered_rock_moss_16tex",
    "single_layer_water_pool",
    "velvet_cloth",
    "stencil_outline_window_light",
)

REQUIRED_PROBE_IDS = (
    "schema_v2_fields",
    "value_types_texture_objects",
    "sampling_nodes_cube_array_3d_grad",
    "space9_bindless_tables_and_param_heap",
    "bindless_16_texture_budget",
    "bindless_heap_devicelocal_dirty_upload",
    "custom_hlsl_node",
    "switches_derivatives_custom_data",
    "gbuffer_meta_5bit_and_cpp_sync",
    "multiscatter_energy_compensation",
    "shading_models_character_water_thin",
    "subsurface_profile_asset_kind",
    "blend_modes_extended",
    "material_domains_extended",
    "lint_codes_m013_vs_m014_m021",
)

EXPECTED_CHECKPOINTS = (
    "S01", "S02", "S03", "S03B",
    "S04", "S05", "S06", "S07", "S08", "S09",
    "S10", "S11", "S12", "S13", "S14", "S15",
    "S16", "S17", "S18",
    "S19", "S20", "S21", "S22", "S23", "S24",
    "S25", "S26", "S27",
    "S28", "S29", "S30",
)

M52_RESERVED_LINT = "M013"
M53_LINT_CODES = ("M014", "M015", "M016", "M017", "M018", "M019", "M020", "M021")
VALID_PROBE_STATUSES = {"confirmed_gap", "already_present", "partial"}
FORBIDDEN_PATH_PATTERNS = (
    re.compile(r"[A-Za-z]:\\"),
    re.compile(r"(?:^|[\s\"'])/(?:Users|home)/"),
)


def _has_forbidden_workstation_path(text: str) -> bool:
    return any(p.search(text) for p in FORBIDDEN_PATH_PATTERNS)


def validate_hero_manifest(doc: dict[str, Any]) -> list[str]:
    errors: list[str] = []
    if doc.get("milestone") != "M53" or doc.get("checkpoint") != "S01":
        errors.append("Hero manifest must identify milestone=M53, checkpoint=S01")
    if doc.get("licensed_bytes_committed") is not False:
        errors.append("Hero manifest must declare licensed_bytes_committed=false")

    raw_dump = json.dumps(doc)
    if _has_forbidden_workstation_path(raw_dump):
        errors.append("Hero manifest contains a forbidden workstation path")

    heroes = doc.get("heroes")
    if not isinstance(heroes, list):
        return errors + ["Hero manifest missing heroes list"]

    seen_ids: set[str] = set()
    for entry in heroes:
        hid = entry.get("id", "")
        if not hid:
            errors.append("Hero entry missing id")
            continue
        seen_ids.add(hid)
        for req in (
            "title",
            "source_class",
            "license_class",
            "intended_shading_model",
            "intended_domain",
            "required_checkpoints",
            "acceptance_gates",
        ):
            if req not in entry or not entry[req]:
                errors.append(f"Hero '{hid}' missing required field '{req}'")
        if "source_sha256" not in entry:
            errors.append(f"Hero '{hid}' missing source_sha256 field (may be null)")

    missing = [hid for hid in REQUIRED_HERO_IDS if hid not in seen_ids]
    if missing:
        errors.append(f"Hero manifest missing required heroes: {missing}")
    return errors


def validate_capability_matrix(doc: dict[str, Any]) -> list[str]:
    errors: list[str] = []
    if doc.get("milestone") != "M53" or doc.get("checkpoint") != "S01":
        errors.append("Capability matrix must identify milestone=M53, checkpoint=S01")

    lint_res = doc.get("lint_reservations", {})
    if M52_RESERVED_LINT not in lint_res.get("m52_owned", []):
        errors.append("Capability matrix must record M013 under lint_reservations.m52_owned")
    if tuple(lint_res.get("m53_reserved", [])) != M53_LINT_CODES:
        errors.append(f"Capability matrix m53_reserved must match {M53_LINT_CODES}")

    probes = doc.get("probes")
    if not isinstance(probes, list):
        return errors + ["Capability matrix missing probes list"]

    seen: set[str] = set()
    for probe in probes:
        pid = probe.get("id", "")
        status = probe.get("status", "")
        if not pid:
            errors.append("Probe entry missing id")
            continue
        seen.add(pid)
        if status not in VALID_PROBE_STATUSES:
            errors.append(f"Probe '{pid}' has invalid status '{status}'")
        if not probe.get("target_checkpoint") or not probe.get("summary"):
            errors.append(f"Probe '{pid}' missing target_checkpoint or summary")

    missing = [pid for pid in REQUIRED_PROBE_IDS if pid not in seen]
    if missing:
        errors.append(f"Capability matrix missing required probes: {missing}")
    return errors


def validate_plan_and_arch() -> list[str]:
    errors: list[str] = []
    arch_text = ARCH_MD.read_text(encoding="utf-8")
    plan_text = PLAN_MD.read_text(encoding="utf-8")

    for cid in EXPECTED_CHECKPOINTS:
        if f"| {cid} |" not in plan_text and f"| [x] {cid} |" not in plan_text:
            errors.append(f"PLAN.md missing checkpoint row for {cid}")

    for code in M53_LINT_CODES:
        if code not in arch_text:
            errors.append(f"ARCHITECTURE.md missing reserved lint code {code}")

    if "M013 missing usage" in arch_text or "Lint `M013`." in arch_text:
        errors.append("Stale M013 missing-usage reference remains in ARCHITECTURE.md")

    for md_path, content in ((ARCH_MD, arch_text), (PLAN_MD, plan_text)):
        for match in re.finditer(r"\[[^\]]+\]\(([^)#]+)(?:#[^)]+)?\)", content):
            rel = match.group(1)
            if rel.startswith("http://") or rel.startswith("https://"):
                continue
            resolved = (md_path.parent / rel).resolve()
            if not resolved.exists():
                errors.append(f"Broken relative link in {md_path.name}: {rel}")
    return errors


def validate_baseline_report(doc: dict[str, Any]) -> list[str]:
    errors: list[str] = []
    for key in ("milestone", "revision", "hardware", "backend", "samples", "budgets", "permutation_ledger"):
        if key not in doc or not doc[key]:
            errors.append(f"Baseline report missing required field: {key}")
    return errors


def check_budget_regression(
    baseline_ms: float,
    candidate_ms: float,
    max_regression_fraction: float = 0.02,
) -> bool:
    if baseline_ms <= 0.0 or candidate_ms < 0.0:
        return False
    return candidate_ms <= baseline_ms * (1.0 + max_regression_fraction)


class M53ContractsTests(unittest.TestCase):
    def test_hero_manifest_contract(self) -> None:
        self.assertTrue(HERO_MANIFEST_JSON.exists(), f"Missing {HERO_MANIFEST_JSON}")
        doc = json.loads(HERO_MANIFEST_JSON.read_text(encoding="utf-8"))
        self.assertEqual(validate_hero_manifest(doc), [])

    def test_capability_matrix_contract(self) -> None:
        self.assertTrue(CAPABILITY_MATRIX_JSON.exists(), f"Missing {CAPABILITY_MATRIX_JSON}")
        doc = json.loads(CAPABILITY_MATRIX_JSON.read_text(encoding="utf-8"))
        self.assertEqual(validate_capability_matrix(doc), [])

    def test_plan_and_architecture_consistency(self) -> None:
        self.assertEqual(validate_plan_and_arch(), [])

    def test_rejects_workstation_path_in_manifest(self) -> None:
        doc = json.loads(HERO_MANIFEST_JSON.read_text(encoding="utf-8"))
        doc["heroes"][0]["source_sha256"] = "D:\\Private\\skin.fbx"
        errs = validate_hero_manifest(doc)
        self.assertTrue(any("workstation path" in e for e in errs))

    def test_baseline_and_regression_helpers(self) -> None:
        sample = {
            "milestone": "M53",
            "revision": "d35f3efd",
            "hardware": "RTX 3070",
            "backend": "d3d12",
            "samples": 1000,
            "budgets": {"legacy_p95_ms": 5.0},
            "permutation_ledger": {"total": 841},
        }
        self.assertEqual(validate_baseline_report(sample), [])
        self.assertTrue(check_budget_regression(10.0, 10.19))
        self.assertFalse(check_budget_regression(10.0, 10.25))

    def test_committed_s03_baseline_report(self) -> None:
        if not BASELINE_REPORT_JSON.exists():
            self.skipTest("s03_baseline_report.json not yet emitted")
        doc = json.loads(BASELINE_REPORT_JSON.read_text(encoding="utf-8"))
        self.assertEqual(validate_baseline_report(doc), [])
        self.assertGreater(doc["permutation_ledger"].get("total_descs", 0), 0)
        for backend in ("d3d12", "vulkan"):
            self.assertIn(backend, doc.get("gpu_baselines", {}))
            self.assertEqual(doc["gpu_baselines"][backend]["nri_errors"], 0)


if __name__ == "__main__":
    unittest.main()
