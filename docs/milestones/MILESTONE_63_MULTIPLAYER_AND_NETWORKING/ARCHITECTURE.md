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
    ENET["Plugins/NetENet (kite.net.enet — ThirdParty/enet)"] --> ABI["SDK::NetworkTransportService (13)"]
    GNS["Future Plugins/NetGNS (kite.net.gns — Valve GNS)"] -.-> ABI
    OTHER["Future Plugins/NetEOS / NetWebRTC"] -.-> ABI
    ABI --> REG["NetworkTransportRegistry (Engine/Network)"]
    LOOP["LoopbackTransport (Built-in Fault Injector)"] --> REG
    REG --> NS["NetworkSession (Host / Listen / Dedicated / Client)"]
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
1. **Zero-Dependency `Engine/Network` (`Kite::Network`, `Level1_Hardware_Services`):** Registered in [`scripts/architecture_rules.json`](../../../scripts/architecture_rules.json) linking **only `Kite::Core`** — zero third-party networking libraries and zero OS socket dependencies inside the core engine module. Zero dependencies on `Scene`, `RHI`, `Physics`, `Audio`, `ImGui`, or `Editor`.
2. **Plugin Transport Architecture (`SDK::NetworkTransportServiceId = 13`):** All external UDP transports live in `100%` SDK-native plugins under `Level4_Plugins` and register through the new POD, zero-alloc C-ABI service `SDK::NetworkTransportServiceId = 13` ([`NetworkTransport.hpp`](../../../Engine/PluginSDK/include/Kite/SDK/NetworkTransport.hpp), preserving `SDK::Version == 1`).
3. **Proven `GnsTransport` Seam:** `Plugins/NetENet` (`kite.net.enet`) privately links static `KiteENet` (`ThirdParty/enet/`, MIT License) and exercises the exact same `SDK::NetworkTransportServiceId = 13` C-ABI contract that future `Plugins/NetGNS` (Valve `GameNetworkingSockets` / Steam Datagram Relay), `Plugins/NetEOS`, or `Plugins/NetWebRTC` will plug into — with **zero changes** to `Engine/Network`, `Engine/Scene`, `Runtime`, `Editor`, or scripts. `<enet/enet.h>` never leaks outside `Plugins/NetENet`.
4. **Single-Player Zero-Footprint Static Export:** Projects that do not list `kite.net.enet` in `.kiteproj` ship static `KiteRuntime.exe` with **zero ENet code linked** (verified via `verify_runtime_export.py` link-map check, matching `VehicleRuntime`/`SplineRuntime`/`TerrainRuntime`).
5. **ABI Stability, Determinism & TU Modularity:** Preserves `KITE_SCRIPT_ABI_VERSION == 5` (additive non-virtual `ScriptableEntity` helpers). All transport, delta replication, prediction/reconciliation, and 32-peer soak tests run deterministically under `-L cpu` via built-in `LoopbackTransport` without opening OS sockets. Every new `.cpp` translation unit stays `<= 1,000` lines.

---

## 2. Core Subsystems

### 2.1 `Engine/Network` (0-Dep Core), `SDK::NetworkTransportServiceId = 13` & `Plugins/NetENet`
- **`BitWriter` / `BitReader` (`Engine/Network`):** Bounds-checked bit-packing resilient to truncated/malformed/hostile packets; supports zigzag varints, quantized `float`/`vec3`, origin-rebased LWC `glm::dvec3`, and smallest-3 48-bit quaternion encoding.
- **`INetworkTransport` & `NetworkTransportRegistry` (`Engine/Network`):**
  - Opaque `ConnectionHandle` (`uint64_t`) decoupling peer identity from `ENetPeer*` or `HSteamNetConnection`.
  - String/identity-capable `NetworkEndpoint` supporting IPv4/IPv6 `host:port` and future relay/platform identities (e.g., `steamid:...`, ICE/SDR tickets).
  - `TransportCapabilities` bitmask (`SupportsEncryption`, `SupportsNatTraversal`, `SupportsRelay`, `SupportsChannels`, `SupportsPacketStats`).
  - Channel-based `SendFlags` (`Unreliable`, `UnreliableSequenced`, `Reliable`, `ReliableOrdered`) mapped cleanly to ENet channels/flags now and `k_nSteamNetworkingSend_*` lanes later.
  - Event-polling lifecycle (`PollEvents`) emitting `Connected`, `Disconnected`, `PacketReceived`, and `StatsUpdated` events.
- **Built-In `LoopbackTransport` (`Engine/Network`):** In-process deterministic transport with configurable fault injection (latency ms, jitter ms, packet drop %, duplication %, reorder %) for `-L cpu` CTest and single-process Editor PIE.
- **`SDK::NetworkTransportServiceId = 13` (`Engine/PluginSDK/include/Kite/SDK/NetworkTransport.hpp`):**
  - Appended right after `EditorPanelServiceId = 12` in [`CoreTypes.hpp`](../../../Engine/PluginSDK/include/Kite/SDK/CoreTypes.hpp) (`SDK::Version == 1` preserved).
  - Exposes `RegisterTransportProvider(owner, desc)` / `UnregisterTransportProvider(owner, id)` with automatic `StopOwner` teardown and `CodeLease` lifetime safety.
  - POD `NetworkTransportProviderV1` vtable: `CreateInstance`, `DestroyInstance`, `Listen`, `Connect`, `Disconnect`, `SendPacket`, `PollEvents`, `GetConnectionStats`, `Capabilities`.
- **`Plugins/NetENet` (`kite.net.enet`, `NetENet.kiteplugin`, `Level4_Plugins`):**
  - `100%` SDK-native transport plugin privately linking static `KiteENet` (`ThirdParty/enet/`, MIT, `ws2_32`/`winmm` on Windows, POSIX sockets on Linux, zero external DLLs).
  - Registers backend `"enet"` with 8 reserved channels (`Control`, `Snapshots`, `Inputs`, `ReliableRPC`, `UnreliableRPC`, `Bulk`, plus 2 user channels) and live RTT/jitter/loss/bandwidth stats.
- **`NetworkSession` (`Engine/Network`):** Manages `Client`, `ListenServer`, and `DedicatedServer` states, protocol/version handshake, peer table, heartbeat timeout, and graceful disconnect notifications over any registered backend (`"loopback"`, `"enet"`, or future `"gns"`).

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
- **`ProjectNetworkSettings` (`Config/Network.yaml`):** Selected transport backend (`"enet"` default, `"loopback"` for local tests, or future `"gns"`), bind port, max peers, server tick rate, snapshot send rate, per-peer bandwidth cap (KB/s), and interpolation delay (ms).
- **`KiteRuntime` CLI Modes:**
  - `--server --headless --port=7777` (skips RHI initialization, forces `AudioEngine::NoDevice = true`).
  - `--listen --port=7777` (host player + server in one process).
  - `--connect=host:port` (client connection using `NetworkEndpoint`).
- **Editor `NetworkMonitorPanel` (`Editor/UI`):** Command palette `view.network_monitor`; displays active transport backend, connected peers, RTT/loss/bandwidth graphs, live `LoopbackTransport` lag & loss sliders, and quick Listen-Server / Client launcher.
- **`AssetLinter` Rules (`N001`–`N004`):**
  - `N001` *(Error)*: Duplicate static `NetId` or replicated entity missing `NetworkIdentityComponent`.
  - `N002` *(Error)*: Invalid `Config/Network.yaml` (unsupported backend, missing required transport plugin such as `kite.net.enet`, out-of-range port, zero/negative tick rate or bandwidth cap).
  - `N003` *(Warning)*: Excessive `UpdateRateHz` exceeding server snapshot rate or zero `RelevancyRadius` on replicated actors.
  - `N004` *(Warning)*: Estimated scene replication baseline exceeding configured per-peer bandwidth budget.
