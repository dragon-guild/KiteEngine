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

"""Real OPT-09 export/build/import/player evidence; never substitutes fake players."""
from __future__ import annotations
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile
import time
import uuid
import shutil
import struct
import zlib
from create_project_plugin import create

ROOT = Path(__file__).resolve().parents[1]
CASES = {"world_partition": [], "empty": [], "vehicle": ["kite.vehicle"], "spline": ["kite.spline"],
         "terrain": ["kite.terrain"], "project": ["kite.vehicle", "project.mover"], "animation": [], "audio": [],
         "weather": ["kite.weather"], "network": ["kite.net.enet"],
         "domain_postprocess": [], "domain_decal": [], "domain_lightfunction": [],
         "domain_ui": [], "domain_volume": []}

def verify_weather_ktdc_archive(pak: Path):
    """Read KTPK v2 TOC and verify cooked KTDC WTHR payload is packaged."""
    found = []
    with pak.open("rb") as stream:
        magic, version, flags, count, offset, size, start, length, crc, reserved = struct.unpack(
            "<4sIIIQQQQII", stream.read(56))
        assert (magic, version, flags, reserved) == (b"KTPK", 2, 0, 0)
        stream.seek(offset)
        toc = stream.read(size)
        assert zlib.crc32(toc) == crc
        cursor = 0
        for _ in range(count):
            _, _, n = struct.unpack_from("<QHH", toc, cursor)
            cursor += 12
            name = toc[cursor:cursor+n].decode("utf8")
            cursor += n
            pos, expanded, stored, codec, checksum = struct.unpack_from("<QQQII", toc, cursor)
            cursor += 32
            if not name.startswith("weather/"):
                continue
            stream.seek(pos)
            payload = stream.read(stored)
            if codec == 0:
                if len(payload) >= 16 and payload[:4] == b"KTDC" and payload[8:12] == b"WTHR":
                    found.append(name)
            else:
                probe = payload[:32]
                if b"KTDC" in probe and b"WTHR" in probe:
                    found.append(name)
    assert found, f"Missing cooked KTDC WTHR weather profile payload in {pak}"
    return found

def verify_audio_ktdc_archive(pak: Path):
    """Read KTPK v2 TOC and verify cooked KTDC SCUE payload is packaged."""
    found = []
    with pak.open("rb") as stream:
        magic, version, flags, count, offset, size, start, length, crc, reserved = struct.unpack(
            "<4sIIIQQQQII", stream.read(56))
        assert (magic, version, flags, reserved) == (b"KTPK", 2, 0, 0)
        stream.seek(offset)
        toc = stream.read(size)
        assert zlib.crc32(toc) == crc
        cursor = 0
        for _ in range(count):
            _, _, n = struct.unpack_from("<QHH", toc, cursor)
            cursor += 12
            name = toc[cursor:cursor+n].decode("utf8")
            cursor += n
            pos, expanded, stored, codec, checksum = struct.unpack_from("<QQQII", toc, cursor)
            cursor += 32
            if not name.startswith("audio/"):
                continue
            stream.seek(pos)
            payload = stream.read(stored)
            if codec == 0:
                if len(payload) >= 16 and payload[:4] == b"KTDC" and payload[8:12] == b"SCUE":
                    found.append(name)
            else:
                # KTPK v2 LZ4 payloads retain the uncompressed header literal prefix (KTDC ... SCUE).
                probe = payload[:32]
                if b"KTDC" in probe and b"SCUE" in probe:
                    found.append(name)
    assert found, f"Missing cooked KTDC SCUE sound cue payload in {pak}"
    return found

def verify_animation_ktdc_archive(pak: Path):
    """Read KTPK v2 TOC and verify cooked KTDC MNTG and RIGG payloads are packaged."""
    found = {"MNTG": [], "RIGG": []}
    with pak.open("rb") as stream:
        magic, version, flags, count, offset, size, start, length, crc, reserved = struct.unpack(
            "<4sIIIQQQQII", stream.read(56))
        assert (magic, version, flags, reserved) == (b"KTPK", 2, 0, 0)
        stream.seek(offset)
        toc = stream.read(size)
        assert zlib.crc32(toc) == crc
        cursor = 0
        for _ in range(count):
            _, _, n = struct.unpack_from("<QHH", toc, cursor)
            cursor += 12
            name = toc[cursor:cursor+n].decode("utf8")
            cursor += n
            pos, expanded, stored, codec, checksum = struct.unpack_from("<QQQII", toc, cursor)
            cursor += 32
            if not name.startswith("animations/"):
                continue
            stream.seek(pos)
            payload = stream.read(stored)
            if codec == 0:
                if len(payload) >= 16 and payload[:4] == b"KTDC":
                    domain = payload[8:12].decode("ascii", errors="ignore")
                    if domain in found:
                        found[domain].append(name)
            else:
                # KTPK v2 LZ4 payloads retain the uncompressed header literal prefix (KTDC ... MNTG/RIGG).
                probe = payload[:32]
                if b"KTDC" in probe:
                    for dom in found:
                        if dom.encode("ascii") in probe:
                            found[dom].append(name)
    assert found["MNTG"], f"Missing cooked KTDC MNTG montage payload in {pak}"
    assert found["RIGG"], f"Missing cooked KTDC RIGG rig graph payload in {pak}"
    return found

def verify_partition_archive(pak: Path):
    """Read the KTPK v2 directory independently of the player, including store-only payload CRCs."""
    entries = {}
    with pak.open("rb") as stream:
        magic, version, flags, count, offset, size, start, length, crc, reserved = struct.unpack(
            "<4sIIIQQQQII", stream.read(56))
        assert (magic, version, flags, reserved) == (b"KTPK", 2, 0, 0)
        assert 56 <= start <= start + length <= offset and offset + size <= pak.stat().st_size
        stream.seek(offset)
        toc = stream.read(size)
        assert zlib.crc32(toc) == crc
        cursor = 0
        for _ in range(count):
            _, _, n = struct.unpack_from("<QHH", toc, cursor)
            cursor += 12
            name = toc[cursor:cursor+n].decode("utf8")
            cursor += n
            pos, expanded, stored, codec, checksum = struct.unpack_from("<QQQII", toc, cursor)
            cursor += 32
            assert start <= pos <= pos + stored <= start + length
            if not name.startswith("worlds/88/"):
                continue
            assert name not in entries and codec == 0 and expanded == stored and stored
            stream.seek(pos)
            payload = stream.read(stored)
            assert zlib.crc32(payload) == checksum, name
            entries[name] = (pos, stored, hashlib.sha256(payload).hexdigest())
            if name.endswith(".kitetex"):
                assert name.endswith(entries[name][2] + ".kitetex")
            if name.endswith(".kiteworld"):
                digest, body = payload.split(b"\n", 1)
                assert hashlib.sha256(body).hexdigest().encode() == digest
                assert body.splitlines()[0].endswith(b" 256 26")
        assert cursor == len(toc)
    assert len(entries) == 31 and "worlds/88/manifest.kiteworld" in entries
    for ext, count in [(".kitecell", 26), (".kitehlod", 1), (".kitetex", 3)]:
        assert sum(path.endswith(ext) for path in entries) == count
    return entries


def main():
    sys.stdout.reconfigure(encoding="utf-8")
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("editor", type=Path)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--cases", nargs="+", choices=CASES, default=list(CASES))
    parser.add_argument("--configuration", choices=["Debug", "Release"])
    args = parser.parse_args()
    editor = args.editor.resolve()
    output = args.output.resolve(); output.mkdir(parents=True, exist_ok=True)
    results = []
    def run(name, command, cwd, expected=0, timeout=1200):
        log = output / (name + ".log")
        def current_log_bytes():
            total = log.stat().st_size if log.exists() else 0
            build_p = ROOT / "build" / "p"
            if build_p.exists():
                for extra in build_p.rglob("*.log"):
                    try:
                        total += extra.stat().st_size
                    except OSError:
                        pass
            return total
        with log.open("wb") as stream:
            proc = subprocess.Popen([str(c) for c in command], cwd=cwd, stdout=stream,
                stderr=subprocess.STDOUT, creationflags=subprocess.CREATE_NO_WINDOW)
            start = time.monotonic()
            last_bytes = -1
            while proc.poll() is None:
                if time.monotonic() - start > timeout:
                    proc.kill()
                    proc.wait()
                    raise RuntimeError(f"{name}: timed out after {timeout}s")
                cur_bytes = current_log_bytes()
                if cur_bytes > last_bytes:
                    last_bytes = cur_bytes
                    print(f"[progress] {name}: {cur_bytes} bytes", flush=True)
                time.sleep(5)
        text = log.read_text(encoding="utf-8", errors="replace")
        results.append({"case": name, "exit": proc.returncode, "expected": expected, "log": str(log)})
        (output / "results.json").write_text(json.dumps(results, indent=2), encoding="utf-8")
        print(name, proc.returncode, flush=True)
        if proc.returncode != expected:
            raise RuntimeError(f"{name}: expected {expected}, got {proc.returncode}: {text[-5000:]}")
        if case == "world_partition" and expected == 0 and "Prewarmed shader cache miss" in text:
            raise RuntimeError(f"{name}: missing packaged shader, see {log}")
        return text
    dumpbin = sorted(Path(os.environ["ProgramFiles"]).glob("Microsoft Visual Studio/2022/*/VC/Tools/MSVC/*/bin/Hostx64/x64/dumpbin.exe"))[-1]
    for case in args.cases:
        # External Unicode project exercises absolute paths and ships outside the checkout.
        project = Path(tempfile.gettempdir()) / "KiteEngine" / ("OPT09 đồ " + case + " " + uuid.uuid4().hex[:8])
        assets = project / "assets"; assets.mkdir(parents=True)
        scene = "Scene: ExportFixture\nEntities:\n  - Entity: 42\n    TagComponent:\n      Tag: Authored export content\n    TransformComponent:\n      Translation: [0, 0, 0]\n      Rotation: [1, 0, 0, 0]\n      Scale: [1, 1, 1]\n"
        if case.startswith("domain_"):
            domain_map = {
                "domain_postprocess": ("PostProcess", "DefaultLit", "PostProcess { location: \"BeforeBloom\" priority: 0 }\n  "),
                "domain_decal": ("DeferredDecal", "DefaultLit", "Decal { color: true normal: true roughnessMetallicSpecular: true emissive: false sortPriority: 0 }\n  "),
                "domain_lightfunction": ("LightFunction", "DefaultLit", ""),
                "domain_ui": ("UI", "DefaultLit", ""),
                "domain_volume": ("Volume", "DefaultLit", ""),
            }
            dom_name, shading, extra_blk = domain_map[case]
            mat_dir = assets / "materials"
            mat_dir.mkdir(parents=True, exist_ok=True)
            mat_rel = f"materials/M_{dom_name}_Export.kiteasset"
            mat_id = (uuid.uuid4().int & 0x7FFFFFFFFFFFFFFF) | 1
            mat_text = (
                f"# KiteFileIdentity: 1 {mat_id}\n"
                "Material {\n"
                "  schemaVersion: 2\n"
                f"  name: \"M_{dom_name}_Export\"\n"
                "  type: \"Graph\"\n"
                f"  shadingModel: \"{shading}\"\n"
                "  surfaceType: \"Opaque\"\n"
                "  cullMode: \"Back\"\n"
                "  depthWrite: true\n"
                f"  domain: \"{dom_name}\"\n"
                f"  {extra_blk}Parameters {{}}\n"
                "  Graph {\n"
                "    Node {\n"
                "      id: 1\n"
                "      type: \"PBRMasterOutput\"\n"
                "      editorPos: [0, 0]\n"
                "      inputs {\n"
                "        Pin { name: \"BaseColor\" type: \"Float3\" default: [1, 1, 1] }\n"
                "        Pin { name: \"Metallic\" type: \"Float\" default: 0 }\n"
                "        Pin { name: \"Roughness\" type: \"Float\" default: 0.5 }\n"
                "        Pin { name: \"Normal\" type: \"Float3\" default: [0, 0, 1] }\n"
                "        Pin { name: \"Emission\" type: \"Float3\" default: [0, 0, 0] }\n"
                "        Pin { name: \"AO\" type: \"Float\" default: 1 }\n"
                "        Pin { name: \"SheenColor\" type: \"Float3\" default: [0, 0, 0] }\n"
                "        Pin { name: \"SheenRoughness\" type: \"Float\" default: -1 }\n"
                "        Pin { name: \"SubsurfaceColor\" type: \"Float3\" default: [0, 0, 0] }\n"
                "        Pin { name: \"SubsurfaceRadius\" type: \"Float\" default: 0 }\n"
                "        Pin { name: \"AbsorptionColor\" type: \"Float3\" default: [0, 0, 0] }\n"
                "        Pin { name: \"IOR\" type: \"Float\" default: 1.5 }\n"
                "        Pin { name: \"Dispersion\" type: \"Float\" default: 0 }\n"
                "        Pin { name: \"WorldPositionOffset\" type: \"Float3\" default: [0, 0, 0] }\n"
                "        Pin { name: \"Opacity\" type: \"Float\" default: 1 }\n"
                "        Pin { name: \"TwoSidedFoliage\" type: \"Float\" default: 0 }\n"
                "      }\n"
                "    }\n"
                "    Connections {}\n"
                "  }\n"
                "}\n"
            )
            (mat_dir / f"M_{dom_name}_Export.kiteasset").write_text(mat_text, encoding="utf-8")
            base_ent = (
                "Scene: DomainExportFixture\nEntities:\n"
                "  - Entity: 42\n"
                f"    TagComponent:\n      Tag: {dom_name} export fixture\n"
                "    TransformComponent:\n      Translation: [0, 0, 0]\n      Rotation: [1, 0, 0, 0]\n      Scale: [1, 1, 1]\n"
            )
            if case == "domain_postprocess":
                scene = base_ent + (
                    "    PostProcessVolumeComponent:\n"
                    "      Unbound: true\n"
                    "      Priority: 0\n"
                    "      Weight: 1\n"
                    f"      Blendable: 1 1 0 {mat_rel}\n"
                )
            elif case == "domain_decal":
                scene = base_ent + (
                    "    DecalComponent:\n"
                    "      Enabled: true\n"
                    f"      MaterialPath: {mat_rel}\n"
                )
            elif case == "domain_lightfunction":
                scene = base_ent + (
                    "    DirectionalLightComponent:\n"
                    "      Color: [1, 1, 1]\n"
                    "      Intensity: 2\n"
                    f"      LightFunctionMaterialPath: {mat_rel}\n"
                )
            elif case == "domain_volume":
                scene = base_ent + (
                    "    LocalFogVolumeComponent:\n"
                    "      Enabled: true\n"
                    f"      MaterialPath: {mat_rel}\n"
                )
            elif case == "domain_ui":
                ui_dir = assets / "ui"
                ui_dir.mkdir(parents=True, exist_ok=True)
                ui_id = (uuid.uuid4().int & 0x7FFFFFFFFFFFFFFF) | 1
                (ui_dir / "ExportHUD.kiteui").write_text(
                    f"# KiteFileIdentity: 1 {ui_id}\n"
                    "Canvas {\n"
                    "  Image {\n"
                    "    id: \"hud_mat\"\n"
                    f"    material: \"{mat_rel}\"\n"
                    "  }\n"
                    "}\n",
                    encoding="utf-8",
                )
                scene = base_ent + (
                    "    UICanvasComponent:\n"
                    "      SourcePath: ui/ExportHUD.kiteui\n"
                )
        if case == "audio":
            import math, wave
            audio_dir = assets / "audio"
            audio_dir.mkdir(parents=True, exist_ok=True)
            wav_path = audio_dir / "TestTone.wav"
            with wave.open(str(wav_path), "wb") as wf:
                wf.setnchannels(1)
                wf.setsampwidth(2)
                wf.setframerate(48000)
                frames = bytearray()
                for s in range(2400):
                    val = int(12000.0 * math.sin(2.0 * math.pi * 440.0 * s / 48000.0) * (1.0 - s / 2400.0))
                    frames += struct.pack("<h", val)
                wf.writeframes(bytes(frames))
            (audio_dir / "SC_ExportTest.kiteasset").write_text(
                'SoundCue {\n'
                '  name: "SC_ExportTest"\n'
                '  bus: "SFX"\n'
                '  volume: 0.8\n'
                '  spatialized: true\n'
                '  rootNodeId: 1\n'
                '  Attenuation {\n'
                '    curve: "InverseSquare"\n'
                '    innerRadius: 1.0\n'
                '    maxRadius: 30.0\n'
                '  }\n'
                '  Concurrency {\n'
                '    group: "ExportSFX"\n'
                '    maxVoices: 4\n'
                '    stealPolicy: "Quietest"\n'
                '  }\n'
                '  Node {\n'
                '    id: 1\n'
                '    kind: "WavePlayer"\n'
                '    clip: "audio/TestTone.wav"\n'
                '  }\n'
                '}\n',
                encoding="utf-8",
            )
            scene = (
                "Scene: AudioExportFixture\nEntities:\n"
                "  - Entity: 51\n"
                "    TagComponent:\n      Tag: AudioSource\n"
                "    TransformComponent:\n      Translation: [0, 1, -3]\n      Rotation: [1, 0, 0, 0]\n      Scale: [1, 1, 1]\n"
                "    AudioSourceComponent:\n"
                "      AssetPath: audio/SC_ExportTest.kiteasset\n"
                "      Bus: SFX\n"
                "      IsSoundCue: true\n"
                "      Volume: 0.8\n"
                "      PlayOnAwake: true\n"
                "  - Entity: 52\n"
                "    TagComponent:\n      Tag: ReverbRoom\n"
                "    TransformComponent:\n      Translation: [0, 0, 0]\n      Rotation: [1, 0, 0, 0]\n      Scale: [1, 1, 1]\n"
                "    ReverbZoneComponent:\n"
                "      Enabled: true\n"
                "      Shape: Box\n"
                "      HalfExtents: [10, 5, 10]\n"
                "      TargetBus: SFX\n"
                "      WetMix: 0.35\n"
            )
        if case == "weather":
            weather_dir = assets / "weather"
            weather_dir.mkdir(parents=True, exist_ok=True)
            (weather_dir / "WP_ExportStorm.kiteasset").write_text(
                "WeatherProfile {\n"
                '  name: "ExportStorm"\n'
                '  preset: "Storm"\n'
                "  transitionSeconds: 4.0\n"
                "  Atmosphere {\n"
                "    cloudCoverage: 0.90\n"
                "    cloudDensity: 0.06\n"
                "    fogDensity: 0.018\n"
                "  }\n"
                "  Wind {\n"
                "    baseSpeed: 9.0\n"
                "  }\n"
                "  Precipitation {\n"
                "    rainIntensity: 0.85\n"
                "    wetnessTarget: 1.0\n"
                "    puddleTarget: 0.75\n"
                "  }\n"
                "  Lightning {\n"
                "    probability: 0.65\n"
                "    minIntervalSec: 4.0\n"
                "    maxIntervalSec: 12.0\n"
                "  }\n"
                "}\n",
                encoding="utf-8",
            )
            ctrl_key = "kite.weather/WeatherController".encode().hex()
            ctrl_payload = (
                "TimeOfDay=16.5\nTimeScale=30\nActivePreset=Storm\nTargetPreset=Storm\n"
                "Priority=0\nEnabled=1\nProfilePath=weather/WP_ExportStorm.kiteasset\n"
            ).encode().hex()
            vol_key = "kite.weather/WeatherVolume".encode().hex()
            vol_payload = (
                "Shape=0\nHalfExtents=8,5,8\nRadius=8\nFadeDistance=2\nPriority=1\n"
                "ShelterMode=1\nOcclusionFactor=1.0\nEnabled=1\n"
            ).encode().hex()
            scene = (
                "Scene: WeatherExportFixture\nEntities:\n"
                "  - Entity: 61\n"
                "    TagComponent:\n      Tag: WeatherController\n"
                "    TransformComponent:\n      Translation: [0, 0, 0]\n      Rotation: [1, 0, 0, 0]\n      Scale: [1, 1, 1]\n"
                f"    KitePlugin_{ctrl_key}:\n      Schema: 1\n      Required: false\n"
                f"      EntityReferences: false\n      Payload: {ctrl_payload}\n"
                "  - Entity: 62\n"
                "    TagComponent:\n      Tag: ShelterVolume\n"
                "    TransformComponent:\n      Translation: [0, 2, 0]\n      Rotation: [1, 0, 0, 0]\n      Scale: [1, 1, 1]\n"
                f"    KitePlugin_{vol_key}:\n      Schema: 1\n      Required: false\n"
                f"      EntityReferences: false\n      Payload: {vol_payload}\n"
            )
        if case == "network":
            cfg_dir = project / "Config"
            cfg_dir.mkdir(parents=True, exist_ok=True)
            (cfg_dir / "Network.yaml").write_text(
                "Project:\n"
                "  NetworkSettings:\n"
                "    Backend: enet\n"
                "    BindPort: 47895\n"
                "    MaxPeers: 16\n"
                "    ServerTickRateHz: 60\n"
                "    SnapshotSendRateHz: 20\n"
                "    MaxBandwidthKBpsPerPeer: 64\n",
                encoding="utf-8",
            )
            scene = (
                "Scene: NetworkExportFixture\nEntities:\n"
                "  - Entity: 71\n"
                "    TagComponent:\n      Tag: ReplicatedActor\n"
                "    TransformComponent:\n      Translation: [0, 0, 0]\n      Rotation: [1, 0, 0, 0]\n      Scale: [1, 1, 1]\n"
                "    NetworkIdentityComponent:\n"
                "      StaticNetId: 101\n"
                "      RelevancyRadius: 120\n"
                "      UpdateRateHz: 20\n"
                "    NetworkTransformComponent:\n"
                "      SyncPosition: true\n"
                "      SyncRotation: true\n"
                "      SyncVelocity: true\n"
            )
        if case == "world_partition":
            scene = ("Scene: PartitionFixture\nWorldPartition:\n  Version: 1\n  WorldUUID: 88\n"
                     "  Enabled: true\n  CellSizeMeters: 256\n  StreamInRadiusMeters: 130\n"
                     "  StreamOutRadiusMeters: 175\n  Layers:\n    - Id: 4\n"
                     "      Name: Gameplay\n      SavePolicy: Persistent\n"
                     "    - Id: 5\n      Name: Props\n      SavePolicy: Persistent\nEntities:\n")
            for x in range(-2, 3):
                for z in range(-2, 3):
                    uid = 100 + (x + 2) * 5 + z + 2
                    scene += (f"  - Entity: {uid}\n    TagComponent:\n      Tag: Cell{uid}\n"
                              "    TransformComponent:\n"
                              f"      Translation: [{x*256+5}, 0, {z*256+5}]\n"
                              "      Rotation: [1, 0, 0, 0]\n      Scale: [1, 1, 1]\n"
                              f"    WorldPartitionGroupComponent:\n      WorldPartitionLayer: {4 + uid % 2}\n"
                              "    RigidBody3D:\n      MotionType: Static\n      IsDynamic: false\n      Mass: 1\n"
                              "    CollisionShape3D:\n      ShapeType: Box\n      HalfExtent: [1, 0.5, 1]\n")
                    if uid == 100:
                        scene += ("    KitePlugin_746573742f41:\n      Schema: 1\n      Required: false\n"
                                  "      EntityReferences: false\n      Payload: 41\n")
            for uid in (200, 201):
                scene += (f"  - Entity: {uid}\n    TransformComponent:\n"
                          f"      Translation: [{2050+2*(uid-200)}, 0, 5]\n"
                          "      Rotation: [1, 0, 0, 0]\n      Scale: [1, 1, 1]\n"
                          "    MeshInstance3D:\n      AssetPath: builtin://cube\n      PatternMode: 3\n"
                          "      HLODParticipation: Include\n")
        if "kite.vehicle" in CASES[case]:
            scene = (ROOT / "Plugins/Vehicle/Content/Scenes/SampleVehicle.kitescene").read_text(encoding="utf-8")
        if "project.mover" in CASES[case]:
            key = "project.mover/Mover".encode().hex()
            payload = '2 "Export mover"'.encode().hex()
            scene += f"  - Entity: 42\n    TagComponent:\n      Tag: Export mover\n    KitePlugin_{key}:\n      Schema: 1\n      Required: true\n      EntityReferences: false\n      Payload: {payload}\n"
            scene += (
                "    ScriptStackComponent:\n"
                "      - Slot: 1001\n"
                "        ScriptName: StaticExportScript\n"
                "        Enabled: true\n"
                "        ExecutionOrder: 0\n"
                "      - Slot: 1002\n"
                "        ScriptName: StaticCppExportScript\n"
                "        Enabled: true\n"
                "        ExecutionOrder: 1\n"
            )
            (project / "Scripts").mkdir()
            (project / "Scripts/StaticExportScript.hpp").write_text(
                '#pragma once\n#include <Kite/ScriptableEntity.hpp>\n#include <Kite/ScriptRegistry.hpp>\n#include <Kite/Log.hpp>\n'
                'class StaticExportScript : public Kite::ScriptableEntity { public: void OnCreate() override { KITE_INFO("Static export script created"); } };\n'
                'KITE_REGISTER_SCRIPT(StaticExportScript)\n',
                encoding="utf-8",
            )
            (project / "Scripts/StaticCppExportScript.hpp").write_text(
                '#pragma once\n#include <Kite/ScriptableEntity.hpp>\n'
                'class StaticCppExportScript : public Kite::ScriptableEntity { public: void OnCreate() override; };\n',
                encoding="utf-8",
            )
            (project / "Scripts/StaticCppExportScript.cpp").write_text(
                '#include "StaticCppExportScript.hpp"\n#include <Kite/ScriptRegistry.hpp>\n#include <Kite/Log.hpp>\n'
                'void StaticCppExportScript::OnCreate() { KITE_INFO("Static cpp export script created"); }\n'
                'KITE_REGISTER_SCRIPT(StaticCppExportScript)\n',
                encoding="utf-8",
            )
        if case == "animation":
            anim_dir = assets / "animations"
            anim_dir.mkdir(parents=True, exist_ok=True)
            (anim_dir / "HeroRig.kiteasset").write_text(
                'Skeleton {\n'
                '    id: "export_rig"\n'
                '    name: "ExportRig"\n'
                '    version: 1\n'
                '    Bone {\n'
                '        name: "Hips"\n'
                '        parentId: -1\n'
                '        explicitBindTRS: true\n'
                '        translation: [0, 1, 0]\n'
                '        rotation: [0, 0, 0, 1]\n'
                '        scale: [1, 1, 1]\n'
                '        inverseBind0: [1, 0, 0, 0]\n'
                '        inverseBind1: [0, 1, 0, 0]\n'
                '        inverseBind2: [0, 0, 1, 0]\n'
                '        inverseBind3: [0, -1, 0, 1]\n'
                '    }\n'
                '}\n',
                encoding="utf-8",
            )
            (anim_dir / "Idle.kiteasset").write_text(
                'AnimationClip {\n'
                '    id: "export_idle"\n'
                '    name: "Idle"\n'
                '    version: 1\n'
                '    skeletonRef: "animations/HeroRig.kiteasset"\n'
                '    duration: 1.0\n'
                '    frameRate: 30.0\n'
                '    Channel {\n'
                '        boneName: "Hips"\n'
                '        boneIndex: 0\n'
                '        positionInterpolation: 0\n'
                '        rotationInterpolation: 0\n'
                '        scaleInterpolation: 0\n'
                '        PosKey {\n'
                '            time: 0.0\n'
                '            inTangent: 0.0\n'
                '            outTangent: 0.0\n'
                '            val: [0, 1, 0]\n'
                '        }\n'
                '        PosKey {\n'
                '            time: 1.0\n'
                '            inTangent: 0.0\n'
                '            outTangent: 0.0\n'
                '            val: [0, 1.05, 0]\n'
                '        }\n'
                '    }\n'
                '}\n',
                encoding="utf-8",
            )
            (anim_dir / "AttackMontage.kiteasset").write_text(
                'AnimationMontage {\n'
                '    version: 1\n'
                '    id: "export_mntg"\n'
                '    name: "AttackMontage"\n'
                '    skeletonRef: "animations/HeroRig.kiteasset"\n'
                '    clipRef: "animations/Idle.kiteasset"\n'
                '    slotName: "UpperBody"\n'
                '    blendInSeconds: 0.1\n'
                '    blendOutSeconds: 0.1\n'
                '    blendMode: "Inertialize"\n'
                '    playRate: 1.0\n'
                '    priority: 1\n'
                '    rootMotionDominance: false\n'
                '    Section {\n'
                '        id: "sec_0"\n'
                '        name: "Start"\n'
                '        startTime: 0.0\n'
                '        endTime: 0.9\n'
                '        loop: false\n'
                '        blendMode: "Inertialize"\n'
                '        blendInSeconds: 0.05\n'
                '    }\n'
                '}\n',
                encoding="utf-8",
            )
            (anim_dir / "HeroRigGraph.kiteasset").write_text(
                'AnimationRigGraph {\n'
                '    version: 1\n'
                '    id: "export_rigg"\n'
                '    name: "HeroRigGraph"\n'
                '    skeletonRef: "animations/HeroRig.kiteasset"\n'
                '    RigNode {\n'
                '        id: "get_hips"\n'
                '        opCode: "GetBoneLocal"\n'
                '        primaryBone: "Hips"\n'
                '    }\n'
                '}\n',
                encoding="utf-8",
            )
            (anim_dir / "HeroCtrl.kiteasset").write_text(
                'AnimatorController {\n'
                '    id: "export_ctrl"\n'
                '    name: "HeroCtrl"\n'
                '    version: 1\n'
                '    skeletonRef: "animations/HeroRig.kiteasset"\n'
                '    entryStateId: "st_idle"\n'
                '    State {\n'
                '        id: "st_idle"\n'
                '        name: "Idle"\n'
                '        nodeType: "Clip"\n'
                '        motionRef: "animations/Idle.kiteasset"\n'
                '        speedMultiplier: 1.0\n'
                '        loop: true\n'
                '    }\n'
                '    PoseGraphNode {\n'
                '        id: "pg_slot"\n'
                '        name: "UpperSlot"\n'
                '        nodeType: "EvaluateSlot"\n'
                '        targetRef: "animations/AttackMontage.kiteasset"\n'
                '        cacheName: "UpperBody"\n'
                '    }\n'
                '    PoseGraphNode {\n'
                '        id: "pg_rig"\n'
                '        name: "PostRig"\n'
                '        nodeType: "ExecuteRigGraph"\n'
                '        targetRef: "animations/HeroRigGraph.kiteasset"\n'
                '    }\n'
                '}\n',
                encoding="utf-8",
            )
            scene += (
                "    AnimatorComponent:\n"
                "      ControllerPath: animations/HeroCtrl.kiteasset\n"
            )
        (assets / "Start.kitescene").write_text(scene, encoding="utf-8")
        selected = "".join("    - " + p + "\n" for p in CASES[case])
        config = project / "Project.kiteproj"
        config.write_text("Project:\n  SchemaVersion: 2\n  Name: ExportFixture\n  StartScene: Start.kitescene\n  AssetDirectory: assets\n  Plugins:\n" + selected, encoding="utf-8")
        if "project.mover" in CASES[case]:
            create(config, "project.mover", "Mover", "Project mover")
        exported = project / "Export"
        command = [editor, "--project=" + str(config), "--export", exported]
        if args.configuration:
            command.append("--runtime-configuration=" + args.configuration)
        if case == "world_partition" or case.startswith("domain_"):
            # The frozen project lives in a new directory on every export. Reuse
            # verified content-addressed shader artifacts across these snapshots.
            command.append("--derived-cache=" + str(ROOT / "build" / "world_export_cache"))
        export_log = run(case + "-export", command, ROOT, timeout=3600 if case == "world_partition" else 1200)
        product_build = Path(re.search(r"Runtime product build: (.+?); generation:", export_log)[1])
        player = exported / "KiteRuntime.exe"
        assert player.is_file() and (exported / "Data.kitepak").is_file()
        assert (exported / "KiteExport.receipt").is_file()
        export_receipt_path = exported / "ExportReceipt.json"
        assert export_receipt_path.is_file(), (case, "Missing ExportReceipt.json")
        export_receipt = json.loads(export_receipt_path.read_text(encoding="utf-8"))
        assert export_receipt["schemaVersion"] == 1
        assert export_receipt["packageName"] == "Data.kitepak"
        assert export_receipt["verifiedPackageIntegrity"] is True
        assert export_receipt["verifiedRuntimeContent"] is True
        assert export_receipt["packageEntryCount"] > 0
        assert export_receipt["runtimeSnapshot"]
        assert export_receipt["toolchain"]
        assert export_receipt["packageSHA256"] == hashlib.sha256((exported / "Data.kitepak").read_bytes()).hexdigest()
        assert export_receipt["runtimeExeSHA256"] == hashlib.sha256(player.read_bytes()).hexdigest()
        for out_item in export_receipt["outputs"]:
            out_file = exported / out_item["path"]
            assert out_file.is_file(), (case, out_item["path"])
            out_bytes = out_file.read_bytes()
            assert len(out_bytes) == out_item["sizeBytes"], (case, out_item["path"])
            assert hashlib.sha256(out_bytes).hexdigest() == out_item["sha256"], (case, out_item["path"])
        receipt = (exported / "KiteRuntime.build.receipt").read_text(encoding="utf-8")
        configuration = re.search(r"^configuration=(.+)$", receipt, re.M)[1]
        if args.configuration:
            assert configuration == args.configuration
        selected_modules = {"world_partition": [], "empty": [], "vehicle": ["VehicleRuntime"], "spline": ["SplineRuntime"],
                            "terrain": ["TerrainRuntime"], "project": ["VehicleRuntime", "Mover_Runtime"],
                            "animation": [], "audio": [], "weather": ["WeatherRuntime"], "network": ["NetENetRuntime"],
                            "domain_postprocess": [], "domain_decal": [],
                            "domain_lightfunction": [], "domain_ui": [], "domain_volume": []}[case]
        if (product_build / "KiteEngine.sln").is_file():
            solution = (product_build / "KiteEngine.sln").read_text(encoding="utf-8-sig")
            assert not re.search(r'"(?:KiteEditorUI|KiteUI|KiteEditor|KiteEditorHost|KiteScriptTooling|KiteScripts|KiteCookerLib|KiteCooker|KiteBCnEncode|KiteSplineRuntime|KiteTerrainRuntime|\w+Editor)"', solution)
            for name in ("VehicleRuntime", "SplineRuntime", "TerrainRuntime", "WeatherRuntime", "NetENetRuntime", "Mover_Runtime"):
                assert ('"' + name + '"' in solution) == (name in selected_modules), (case, name)
            runtime_project = (product_build / "Runtime/KiteRuntime.vcxproj").read_text(encoding="utf-8-sig")
            assert not re.search(r"KiteEditorUI\.lib|KiteUI\.lib|KiteEditor|imgui|KiteScripts\.dll|KiteCookerLib\.lib|KiteCooker|KiteBCnEncode", runtime_project, re.I)
        else:
            ninja_config_file = product_build / f"build-{configuration}.ninja"
            ninja_impl_file = product_build / "CMakeFiles" / f"impl-{configuration}.ninja"
            assert ninja_config_file.is_file() and ninja_impl_file.is_file(), (case, product_build)
            ninja_text = (
                ninja_config_file.read_text(encoding="utf-8", errors="replace")
                + "\n"
                + ninja_impl_file.read_text(encoding="utf-8", errors="replace")
            )
            defined_targets = set(re.findall(r"^build ([^\s:]+): phony ", ninja_text, re.M))
            for forbidden in ("KiteEditorUI", "KiteUI", "KiteEditor", "KiteEditorHost", "KiteScriptTooling", "KiteScripts", "KiteCookerLib", "KiteCooker", "KiteBCnEncode", "KiteSplineRuntime", "KiteTerrainRuntime"):
                assert forbidden not in defined_targets, (case, forbidden)
            assert not any(t.endswith("Editor") for t in defined_targets), (case, sorted(t for t in defined_targets if t.endswith("Editor")))
            for name in ("VehicleRuntime", "SplineRuntime", "TerrainRuntime", "WeatherRuntime", "NetENetRuntime", "Mover_Runtime"):
                assert (name in defined_targets) == (name in selected_modules), (case, name)
            runtime_rule = re.search(
                rf"^build [^\r\n]*?KiteRuntime\.exe:\s*CXX_EXECUTABLE_LINKER__KiteRuntime_{re.escape(configuration)}\b[\s\S]*?(?=\nbuild |\Z)",
                ninja_text,
                re.M,
            )
            assert runtime_rule, (case, configuration)
            assert not re.search(r"KiteEditorUI\.lib|KiteUI\.lib|KiteEditor|imgui|KiteScripts\.dll|KiteCookerLib\.lib|KiteCooker|KiteBCnEncode", runtime_rule.group(0), re.I)
        linkmap = product_build / "Runtime" / configuration / "KiteRuntime.map"
        symbols = linkmap.read_text(encoding="utf-8", errors="replace")
        assert "ProfilerSession" not in symbols, f"{case}: ProfilerSession symbol leaked into static KiteRuntime.map"
        for module in ("VehicleRuntime", "SplineRuntime", "TerrainRuntime", "WeatherRuntime", "NetENetRuntime", "Mover_Runtime"):
            symbol = "kite_static_" + module.encode().hex() + "_start"
            assert (symbol in symbols) == (module in selected_modules), (case, module)
        shutil.copy2(linkmap, output / (case + "-link.map"))
        assert not list(exported.glob("Kite*Host.dll")) and not (exported / "KiteScripts.dll").exists()
        assert not (exported / "Resources" / "Icons").exists() and not (exported / "Resources" / "Fonts" / "lucide.ttf").exists()
        text = run(case + "-packaged-preflight", [player, "--check-content"], exported, timeout=60)
        assert "Compiled Runtime content preflight passed" in text
        imported = run(case + "-imports", [dumpbin, "/dependents", player], exported)
        assert not re.search(r"Kite\w*\.dll|glfw3\.dll|Mover_\w+\.dll|Vehicle\w+\.dll|Spline\w+\.dll|Terrain\w+\.dll|Weather\w+\.dll|NetENet\w+\.dll|imgui", imported, re.I)
        # Detached cwd and package lookup prove the source checkout is not an asset fallback.
        for backend in ("dx12", "vulkan"):
            text = run(case + "-" + backend, [player, "--rhi=" + backend, "--no-fallback", "--frames=5"], exported, timeout=120)
            assert "Successfully loaded startup scene" in text and "Simulation lifecycle started successfully" in text
            if case == "project":
                assert "Static export script created" in text
                assert "Static cpp export script created" in text
        if case == "animation":
            anim_found = verify_animation_ktdc_archive(exported / "Data.kitepak")
            (output / "animation-ktdc.json").write_text(json.dumps(anim_found, indent=2), encoding="utf8")
        if case == "audio":
            audio_found = verify_audio_ktdc_archive(exported / "Data.kitepak")
            (output / "audio-ktdc.json").write_text(json.dumps(audio_found, indent=2), encoding="utf8")
        if case == "weather":
            weather_found = verify_weather_ktdc_archive(exported / "Data.kitepak")
            (output / "weather-ktdc.json").write_text(json.dumps(weather_found, indent=2), encoding="utf8")
        if case == "network":
            text = run(case + "-headless-enet-server",
                       [player, "--server", "--headless", "--net-backend=enet", "--port=47895", "--frames=10"],
                       exported, timeout=60)
            assert "NET_HEADLESS_SERVER backend=enet" in text, text[-2000:]
        if case == "world_partition":
            assert not list(exported.rglob("*.kitecell")) and not list(exported.rglob("*.kitescene"))
            pak = exported / "Data.kitepak"
            entries = verify_partition_archive(pak)
            (output / "world-inventory.json").write_text(json.dumps(entries, indent=2), encoding="utf8")
            for backend in ("dx12", "vulkan"):
                args_cells = [player, "--rhi=" + backend, "--no-fallback", "--sync-render", "--verify-world-partition"]
                text = run(case + "-cells-" + backend, args_cells, exported, timeout=120)
                assert "WORLD_PARTITION strict=1 cells=25 store_only=1" in text
                assert "WORLD_HLOD detail=2 proxy=1 reverse=2" in text
            # Corrupt only a byte in this disposable fixture. Restore even on timeout.
            for ext, expected in [(".kitetex", "Missing packaged proxy"), (".kitecell", "World read failed")]:
                pos, _, _ = next(entries[name] for name in sorted(entries) if name.endswith(ext))
                with pak.open("r+b") as f:
                    f.seek(pos)
                    original = f.read(1)
                try:
                    with pak.open("r+b") as f:
                        f.seek(pos)
                        f.write(bytes([original[0] ^ 1]))
                    text = run(case + "-fault" + ext, args_cells, exported, expected=1, timeout=120)
                    assert expected in text, text[-2000:]
                finally:
                    with pak.open("r+b") as f:
                        f.seek(pos)
                        f.write(original)
            assert verify_partition_archive(pak) == entries
            for operation, mode, backend in [("save", 2, "dx12"), ("restore", 3, "vulkan")]:
                text = run(case + "-" + operation, [player, "--rhi=" + backend, "--no-fallback",
                           "--verify-world-" + operation], exported, timeout=100)
                assert f"WORLD_RECOVERY visits=400 generation=1 drained=1 mode={mode}" in text
                assert "WORLD_PARTITION strict=1 cells=400 store_only=1" in text
                journal = (exported / "Saved/PartitionVerification/fixture-88.kws").read_bytes()
                checksum, body = journal.split(b"\n", 1)
                assert hashlib.sha256(body).hexdigest() == checksum.decode("ascii")
                assert b"Tag: persisted" in body and b"KitePlugin_746573742f41:" in body
                records = re.findall(rb"^(\d+) (-?\d+) (-?\d+) (\d+) \d+$", body, re.M)
                expected = [(100 + i, i // 5 - 2, i % 5 - 2, 4 + i % 2) for i in range(25)]
                assert [tuple(map(int, r)) for r in records] == expected
                if operation == "save":
                    saved_journal = journal
                else:
                    assert journal == saved_journal, "Restore changed the save file"
        # Missing package/project must fail before GPU startup.
        pak = exported / "Data.kitepak"; hidden = exported / "Data.kitepak.hidden"
        pak.rename(hidden)
        try:
            text = run(case + "-missing-package", [player, "--rhi=dx12", "--frames=5"], exported, expected=1, timeout=60)
            assert "project is missing" in text
        finally:
            hidden.rename(pak)
        results.append({"case": case + "-artifacts", "project": str(config), "export": str(exported)})
        (output / "results.json").write_text(json.dumps(results, indent=2), encoding="utf-8")
    print("Selected static Runtime exports and detached native startup: PASS", flush=True)

if __name__ == "__main__":
    main()
