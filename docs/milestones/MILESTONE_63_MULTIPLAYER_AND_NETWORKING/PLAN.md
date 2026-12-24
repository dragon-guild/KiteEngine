# Milestone 63 — Multiplayer & Networking Foundation Plan

- **Status:** Completed & Verified (`16/16` checkpoints — Waves 1–4; `Phase 92.0`–`92.3`; interactive `KiteEditor` GUI `NetworkMonitorPanel` walkthrough `NOT RUN`).
- **Scorecard & Closure:** [`M63_NETWORKING_SCORECARD.md`](../../reviews/M63_NETWORKING_SCORECARD.md) · [`M63_CLOSURE_REPORT.md`](../../reviews/M63_CLOSURE_REPORT.md).
- **Architecture Specification:** [`ARCHITECTURE.md`](ARCHITECTURE.md).
- **Execution Structure:** **4 Release Waves / 8 Batches / 16 Atomic Checkpoints**, delivering `0`-dep `Engine/Network`, `BitStream`, `LoopbackTransport`, `SDK::NetworkTransportServiceId = 13` & `100%` SDK-native `Plugins/NetENet` (`kite.net.enet`) proving the `GnsTransport` seam (Wave 1), M25-reflected `NetworkIdentity`/`NetworkTransform`, delta replication & spatial AOI budgeting (Wave 2), fixed-tick client prediction/reconciliation, typed RPC, ABI-v5 helpers & M60/M61/M62 sync (Wave 3), and `Config/Network.yaml`, headless dedicated server, `NetworkMonitorPanel`, `AssetLinter` `N001`–`N004`, `verify_runtime_export.py --cases network`, 32-peer soak & closure (Wave 4).
- **Watchdog Governance:** Wrap every multi-second build/test/cooker command with `python scripts/run_with_watchdog.py --inactivity-timeout 120 -- ...`; use `-j 8` for builds and pure-CPU CTest (`-L cpu -j 8`), and `-j 1` for GPU tests.

---

## Wave 1 — `0`-Dep `Engine/Network`, `NetworkTransportServiceId = 13` & `Plugins/NetENet` (`M63-A0.1`..`M63-A1.2`)

- [x] **M63-A0.1 (`C63-01`)** — Scaffold `0`-dependency `Engine/Network` (`Kite::Network`, linking only `Kite::Core`) under `Level1_Hardware_Services` in [`scripts/architecture_rules.json`](../../../scripts/architecture_rules.json), and implement bounds-checked `BitWriter`/`BitReader` (zigzag varints, quantized float/vec3, origin-rebased LWC `glm::dvec3`, smallest-3 48-bit quaternion).
- [x] **M63-A0.2 (`C63-02`)** — Implement `INetworkTransport` (`ConnectionHandle`, identity-capable `NetworkEndpoint`, `TransportCapabilities`, `SendFlags`, `PollEvents`), `NetworkTransportRegistry`, built-in fault-injecting `LoopbackTransport`, `NetworkSession`, and POD C-ABI `SDK::NetworkTransportServiceId = 13` ([`CoreTypes.hpp`](../../../Engine/PluginSDK/include/Kite/SDK/CoreTypes.hpp), `NetworkTransport.hpp`, `PluginServices` owner-scoped registration/teardown).
- [x] **M63-A1.1 (`C63-03`)** — Vendor `ThirdParty/enet/` (MIT) as static `KiteENet` (zero external DLLs) and build `100%` SDK-native `Plugins/NetENet` (`kite.net.enet`, `NetENet.kiteplugin`, registered under `Level4_Plugins` in [`scripts/architecture_rules.json`](../../../scripts/architecture_rules.json)) registering backend `"enet"` via `SDK::NetworkTransportServiceId = 13` (`<enet/enet.h>` strictly private to `Plugins/NetENet`).
- [x] **M63-A1.2 (`C63-04`)** — Add `KiteM63TransportTests` (`-L cpu`) verifying `BitStream` fuzz/bounds safety, `LoopbackTransport` delivery under `10%` loss + `120 ms` jitter/reordering, `NetworkTransportServiceId = 13` registration/unload safety (`CodeLease`), and a localhost `Plugins/NetENet` handshake/round-trip smoke test.

## Wave 2 — ECS `NetworkIdentity`, M25 Reflection Delta & Spatial AOI (`M63-B0.1`..`M63-B1.2`)

- [x] **M63-B0.1 (`C63-05`)** — Add M25-reflected `NetworkIdentityComponent` and `NetworkTransformComponent`, plus additive `PropertyDescriptor::Replicated` metadata flag in `Engine/SceneData` (`PropertyReflection`).
- [x] **M63-B0.2 (`C63-06`)** — Implement `SceneReplicationManager` handling synchronized spawn/despawn, reflection-driven bitmask delta snapshots, per-peer ACK baseline tracking, and automatic resync on packet loss.
- [x] **M63-B1.1 (`C63-07`)** — Integrate `SceneSpatialGrid` / M50 `WorldPartition` spatial relevancy (AOI) filtering and `PriorityAccumulator` per-peer KB/s bandwidth budgeting.
- [x] **M63-B1.2 (`C63-08`)** — Add `KiteM63ReplicationTests` (`-L cpu`) verifying reflection delta savings, spawn/despawn convergence across simulated packet loss, AOI culling, and strict per-peer bandwidth capping.

## Wave 3 — Client Prediction, Reconciliation, Typed RPC & Subsystem Sync (`M63-C0.1`..`M63-C1.2`)

- [x] **M63-C0.1 (`C63-09`)** — Implement fixed-tick `ClientInputBuffer` (`SimulationClock::TickIndex`), `CharacterControllerComponent` client-side prediction/rewind/replay reconciliation with smooth visual error damping, and remote proxy snapshot interpolation (`interpDelayMs` + clamped extrapolation).
- [x] **M63-C0.2 (`C63-10`)** — Implement typed RPC dispatch (`Server`, `Client`, `Multicast`; reliable/unreliable) and additive non-virtual ABI-v5 `ScriptableEntity` helpers (`IsServer`, `IsClient`, `HasAuthority`, `GetLocalPeerId`, `SendServerRPC`, `SendClientRPC`, `SendMulticastRPC`).
- [x] **M63-C1.1 (`C63-11`)** — Wire server-authoritative synchronization for **M62 Weather** (`TimeOfDay`, presets, `BlendAlpha`, `ForecastSeed`, lightning ~32 B/s), **M61 Audio** (multicast one-shots + server `NoDevice = true`), and **M60 AI** (server-only BT/Perception ticking).
- [x] **M63-C1.2 (`C63-12`)** — Add `KiteM63PredictionAndRpcTests` (`-L cpu`) verifying rewind/replay convergence under injected lag/loss, RPC routing & authority guards, Weather/Audio/AI sync consistency, and zero `KITE_SCRIPT_ABI_VERSION` regression.

## Wave 4 — Headless Server, Editor Monitor, Linter, Export & Soak (`M63-D0.1`..`M63-D1.2`)

- [x] **M63-D0.1 (`C63-13`)** — Add `ProjectNetworkSettings` (`Config/Network.yaml`) and `KiteRuntime` CLI modes: `--server --headless --port=7777` (no RHI, `AudioEngine::NoDevice = true`), `--listen --port=7777`, and `--connect=host:port`.
- [x] **M63-D0.2 (`C63-14`)** — Build Editor `NetworkMonitorPanel` (`Editor/UI`, command palette `view.network_monitor`) showing active transport backend, connected peers, RTT/loss/bandwidth telemetry, simulated lag/loss controls, and quick Listen-Server/Client launcher.
- [x] **M63-D1.1 (`C63-15`)** — Implement `AssetLinter` rules `N001`–`N004` and add `network` case to [`scripts/verify_runtime_export.py`](../../../scripts/verify_runtime_export.py) verifying: (a) `network` enables `kite.net.enet`, statically links `NetENetRuntime` + `KiteENet` (zero external DLLs), and boots headless server/client; and (b) non-network cases (`empty`, etc.) contain **zero** `NetENetRuntime` symbols in `KiteRuntime.map`.
- [x] **M63-D1.2 (`C63-16`)** — Run 32-peer / 200-entity `LoopbackTransport` soak test (`80 ms` RTT, `3%` packet loss), Debug & Release builds (`-j 8`), pure-CPU CTest (`-L cpu -j 8`), `python scripts/check_architecture.py` (`0` violations), TU line-count audit (`<= 1,000`L/TU), and publish `docs/reviews/M63_NETWORKING_SCORECARD.md` and `docs/reviews/M63_CLOSURE_REPORT.md`.

---

## Verification Matrix

| Gate | Command / Evidence | Status |
| :--- | :--- | :---: |
| `0`-Dep `Engine/Network`, `Service 13` & `Plugins/NetENet` | `KiteM63TransportTests` (Release `0.09s` proc & Debug `0.14s`, `-L cpu`, `Loopback` + localhost `NetENet` + unload safety) | **PASS** |
| Reflection Delta, AOI & Bandwidth Budgeting | `KiteM63ReplicationTests` (Release `0.07s` proc & Debug `0.16s`, `-L cpu`) | **PASS** |
| Prediction, Reconciliation, RPC & M60/M61/M62 Sync | `KiteM63PredictionAndRpcTests` (Release `0.06s` proc & Debug `0.09s`, `-L cpu`) | **PASS** |
| `M60–M63` Release Regression Suite | `ctest -C Release -R "^KiteM6[0123]" -L cpu -j 8` (`15/15`, `0.91s` real) | **PASS** |
| 32-Peer / 200-Entity Soak (`80 ms` RTT, `3%` Loss) | `KiteM63NetworkCookerAndSoakTests.exe --ticks=600` (`avg_tick_ms=2.887`, `spawns=6319`, `deltas=12190`, `acks=146149`, `1.83s`) | **PASS** |
| Cooker Linter (`N001`–`N004`) & Static `NetENet` Export | `KiteCooker lint` on `LyraAniGym` (`0 errors, 0 warnings`), `verify_runtime_export.py --cases network empty` (`508.47s`, `NET_HEADLESS_SERVER backend=enet port=47895 ticks=10 peers=0 audio_device=0`, zero `NetENetRuntime` in `empty`) | **PASS** |
| Architecture & TU Audit | `python scripts/check_architecture.py` (`1635` files, `41` CMake files, `KITE_ARCH_CHECK PASS`, zero `<enet/enet.h>` outside `Plugins/NetENet`) & `16/16` M63 `.cpp` TUs `<= 552L` | **PASS** |
| Interactive `NetworkMonitorPanel` Walkthrough | Manual Listen-Server + Client playtest in `KiteEditor` | **`NOT RUN`** |
