# Milestone 63 — Multiplayer & Networking Foundation Architecture

- **Milestone:** `M63` (`Phase 92.0`–`92.3`)
- **Status:** Proposed (`0/16` checkpoints — scheduled after `M62`)
- **Plan:** [`PLAN.md`](PLAN.md)
- **Prerequisites:**
  - `M22` / `M43` / `M50` (`SimulationClock` fixed tick, LWC `glm::dvec3`, `SceneSpatialGrid`, `WorldPartitionSystem`)
  - `M25` (`Engine/SceneData` `PropertyReflection` / `TypeDescriptor`)
  - `M27` (`CharacterControllerComponent` & Jolt deterministic fixed-step)
  - `M60` (`Plugins/AI` server-authoritative ticking)
  - `M61` (`AudioEngine` headless `NoDevice = true` + `SoundCue`)
  - `M62` (`Plugins/Weather` deterministic fixed-tick clock & seed)

---

## 1. System Data Flow & Architectural Boundaries

```mermaid
flowchart TD
    ENET["ENetTransport (ThirdParty/enet — Default)"] --> IT["INetworkTransport + NetworkTransportRegistry"]
    LOOP["LoopbackTransport (Fault Injector / CPU CTest)"] --> IT
    GNS["Future GnsTransport (Valve GameNetworkingSockets Seam)"] -.-> IT
    IT --> NS["NetworkSession (Host / Listen / Dedicated / Client)"]
    NS --> SRM["SceneReplicationManager (Engine/Scene)"]
    M25["M25 PropertyReflection (Replicated Bitmask Delta)"] --> SRM
    AOI["SceneSpatialGrid / M50 WorldPartition AOI"] --> SRM
    PRED["ClientInputBuffer (Prediction / Reconciliation)"] <--> SRM
    RPC["Typed RPC Dispatch (Server / Client / Multicast)"] <--> SRM
    SRM --> SCR["ScriptableEntity (ABI v5 Network Helpers)"]
    SRM --> SYS["M60 AI (Server-Only) / M61 Audio / M62 Weather"]
    NS --> SRV["KiteRuntime --server --headless (No RHI / NoDevice Audio)"]
    NS --> MON["Editor NetworkMonitorPanel (view.network_monitor)"]
```

### Hard Architecture Constraints
1. **`Engine/Network` (`Kite::Network`) at `Level1_Hardware_Services`:** Registered in [`scripts/architecture_rules.json`](../../../scripts/architecture_rules.json) linking **only** `Kite::Core` and static `KiteENet` (`ThirdParty/enet/`, MIT License; `ws2_32`/`winmm` on Windows, POSIX sockets on Linux). Zero dependencies on `Scene`, `RHI`, `Physics`, `Audio`, `ImGui`, or `Editor` (mirroring `Engine/Audio`).
2. **Strict Backend Encapsulation (`GnsTransport`-Ready):** `<enet/enet.h>` is strictly private to `Engine/Network/src/ENetTransport.cpp` and **never** included in any public header. `INetworkTransport` exposes only backend-agnostic primitives so a future Valve `GameNetworkingSockets` backend (`GnsTransport`) plugs into `NetworkTransportRegistry` with **zero changes** to `Engine/Scene`, `Runtime`, `Editor`, or scripts.
3. **Static Shipping Export Parity:** `KiteENet` builds as a compact static C library (~10 `.c` files) with zero external DLL dependencies, cleanly satisfying `scripts/verify_runtime_export.py` `dumpbin /dependents` checks.
4. **ABI Stability & Deterministic Headless Testing:** Preserves `KITE_SCRIPT_ABI_VERSION == 5` (additive non-virtual `ScriptableEntity` helpers). All transport, delta replication, prediction/reconciliation, and 32-peer soak tests run deterministically under `-L cpu` using `LoopbackTransport` without opening OS sockets.
5. **TU Modularity:** Every new `.cpp` translation unit stays `<= 1,000` lines.

---

## 2. Core Subsystems

### 2.1 `Engine/Network`: `INetworkTransport`, `ENetTransport`, `LoopbackTransport` & `GnsTransport` Seam
- **`BitWriter` / `BitReader`:** Bounds-checked bit-packing resilient to truncated/malformed/hostile packets; supports zigzag varints, quantized `float`/`vec3`, origin-rebased LWC `glm::dvec3`, and smallest-3 48-bit quaternion encoding.
- **`INetworkTransport` (`GnsTransport`-Ready Contract):**
  - Opaque `ConnectionHandle` (`uint64_t`) decoupling peer identity from `ENetPeer*` or `HSteamNetConnection`.
  - String/identity-capable `NetworkEndpoint` supporting both IPv4/IPv6 `host:port` and future relay/platform identities (e.g., `steamid:...`, ICE/SDR tickets).
  - `TransportCapabilities` bitmask (`SupportsEncryption`, `SupportsNatTraversal`, `SupportsRelay`, `SupportsChannels`, `SupportsPacketStats`).
  - Channel-based `SendFlags` (`Unreliable`, `UnreliableSequenced`, `Reliable`, `ReliableOrdered`) mapped cleanly to ENet channels/flags now and `k_nSteamNetworkingSend_*` lanes later.
  - Event-polling lifecycle (`PollEvents`) returning `Connected`, `Disconnected`, `PacketReceived`, and `StatsUpdated` events.
- **`NetworkTransportRegistry`:** Factory registry mapping `TransportBackendKind::Loopback`, `TransportBackendKind::ENet`, and reserved `TransportBackendKind::GameNetworkingSockets` (plus runtime custom registration hook for plugin/platform transports).
- **`ENetTransport` (Default Backend):** Wraps vendored `ThirdParty/enet/` privately with 8 reserved channels (`Control`, `Snapshots`, `Inputs`, `ReliableRPC`, `UnreliableRPC`, `Bulk`, plus 2 user channels) and live RTT/jitter/loss/bandwidth telemetry.
- **`LoopbackTransport`:** In-process deterministic transport with configurable fault injection (latency ms, jitter ms, packet drop %, duplication %, reorder %).
- **`NetworkSession`:** Manages `Client`, `ListenServer`, and `DedicatedServer` states, protocol/version handshake, peer table, heartbeat timeout, and graceful disconnect notifications.

### 2.2 ECS Replication, M25 Reflection Delta Compression & Spatial AOI (`Engine/Scene`)
- **M25-Reflected Components:**
  - `NetworkIdentityComponent`: `NetId`, `OwnerPeerId`, `AuthorityRole` (`Server`, `AutonomousProxy`, `SimulatedProxy`), `RelevancyRadius`, `UpdateRateHz`, `ReplicationChannelMask`.
  - `NetworkTransformComponent`: quantized LWC position, smallest-3 rotation, linear/angular velocity, and bounded snapshot ring buffer for remote interpolation.
- **Reflection-Driven Delta Compression:** Additive `bool Replicated = false;` metadata flag on `PropertyDescriptor` (`Engine/SceneData`) enables automatic bitmask-delta serialization for replicated properties with per-peer ACK baseline tracking and automatic full-state resync on packet loss.
- **`SceneReplicationManager`:** Replicates entity spawn/despawn lifecycles, filters peers via `SceneSpatialGrid` / M50 `WorldPartition` spatial relevancy (AOI), and enforces per-peer KB/s bandwidth budgets using a `PriorityAccumulator`.

### 2.3 Client-Side Prediction, Reconciliation, Typed RPC & Subsystem Sync
- **Prediction & Reconciliation:** Fixed-tick `ClientInputBuffer` stamped with `SimulationClock::TickIndex` (`FixedDt = 1/60s`). Owning clients predict `CharacterControllerComponent` locally, compare authoritative `ServerAckTick` states on arrival, rewind/replay unacknowledged inputs when diverged, and apply smooth visual error damping.
- **Remote Proxy Interpolation:** Buffered snapshot interpolation with configurable `interpDelayMs` and bounded extrapolation clamp to prevent overshoot on packet loss.
- **Typed RPC Dispatch & `ScriptableEntity` (`ABI v5`):** Supports `Server`, `Client`, and `Multicast` RPCs (reliable or unreliable) alongside additive non-virtual helpers (`IsServer`, `IsClient`, `HasAuthority`, `GetLocalPeerId`, `SendServerRPC`, `SendClientRPC`, `SendMulticastRPC`).
- **Server-Authoritative Cross-System Sync:**
  - **M62 Weather:** Replicates global `TimeOfDay`, active/target preset hashes, `BlendAlpha`, `ForecastSeed`, and lightning trigger events (~32 bytes/s).
  - **M61 Audio:** Multicast one-shot cue triggers; headless dedicated servers force `AudioEngine::NoDevice = true`.
  - **M60 AI:** BehaviorTree & Perception tick strictly on the server; clients receive replicated transforms, blackboard flags, and animator states.

### 2.4 Dedicated Headless Server, `Config/Network.yaml`, Editor Tools & `AssetLinter` (`N001`–`N004`)
- **`ProjectNetworkSettings` (`Config/Network.yaml`):** Transport backend (`ENet` default), bind port, max peers, server tick rate, snapshot send rate, per-peer bandwidth cap (KB/s), and interpolation delay (ms).
- **`KiteRuntime` CLI Modes:**
  - `--server --headless --port=7777` (skips RHI initialization, forces `AudioEngine::NoDevice = true`).
  - `--listen --port=7777` (host player + server in one process).
  - `--connect=host:port` (client connection using `NetworkEndpoint`).
- **Editor `NetworkMonitorPanel` (`Editor/UI`):** Command palette `view.network_monitor`; displays connected peers, RTT/loss/bandwidth graphs, live `LoopbackTransport` / simulated lag & loss sliders, and quick Listen-Server / Client launcher.
- **`AssetLinter` Rules (`N001`–`N004`):**
  - `N001` *(Error)*: Duplicate static `NetId` or replicated entity missing `NetworkIdentityComponent`.
  - `N002` *(Error)*: Invalid `Config/Network.yaml` (unsupported backend, out-of-range port, zero/negative tick rate or bandwidth cap).
  - `N003` *(Warning)*: Excessive `UpdateRateHz` exceeding server snapshot rate or zero `RelevancyRadius` on replicated actors.
  - `N004` *(Warning)*: Estimated scene replication baseline exceeding configured per-peer bandwidth budget.
