# Milestone 65 — Plugin Architecture 2.0 Closure Report

- **Milestone:** M65 (`Phase 94.0`–`94.3`) — Plugin Architecture 2.0
- **Status:** **Completed & Verified (`16/16` checkpoints — Waves 1–4)** — interactive `KiteEditor` GUI walkthrough **`NOT RUN`**
- **Date:** 2026-12-25
- **Branch:** `feat/m65-plugin-arch-2.0` (worktree `D:\WorkSpace\SkiesStudio\KiteEngine-m65-m67`, local commits, not pushed)
- **Scorecard:** [`M65_PLUGIN_2_0_SCORECARD.md`](M65_PLUGIN_2_0_SCORECARD.md)
- **Plan / Architecture:** [`PLAN.md`](../milestones/MILESTONE_65_PLUGIN_ARCHITECTURE_2_0/PLAN.md) · [`ARCHITECTURE.md`](../milestones/MILESTONE_65_PLUGIN_ARCHITECTURE_2_0/ARCHITECTURE.md)

## Delivered Capabilities (Waves 1–4)

1. **Wave 1 — TU Split, `StopOwner` Hooks & Topological Phase DAG (`Phase 94.0`, `4/4`)**
   - Decomposed `PluginServices.cpp`, `PluginServicesInternal.hpp`, `EditorPanelService.cpp`, and `ScriptableEntity.cpp` into focused TUs all `<= 1,000` lines (`MAX=978` across split targets).
   - Replaced hardcoded domain cleanups in `PluginServiceSession::State::StopOwner()` with a modular `RegisterOwnerTeardownHook` registry and added `SceneExtensionSlot::NativePlugins` on `SceneData` to remove per-call `std::dynamic_pointer_cast<PluginScene>`.
   - Added deterministic topological `TypeBucket` dispatch ordering (Kahn + min-heap tie-breaking on `ExecutionOrder`, `PluginId`, `Owner`, `Id`) with DFS cycle rejection and zero per-frame allocations.
   - Added `KiteM65PluginHostHygieneTests` verifying teardown ordering, topological dispatch, cycle rejection, and Play/Stop hygiene.

2. **Wave 2 — `O(1)` `ComponentTypeHandle` & Contiguous `TypeBucket` Views (`Phase 94.1`, `4/4`)**
   - Extended `SDK::RuntimeServices` additively (`kRuntimeServicesV3Size`, preserving `SDK::Version == 1`) with `ComponentTypeHandle`, `ComponentBucketViewPOD`, `RegisterComponentEx`, `ResolveComponentType`, `GetComponentByHandle`, `HasComponentByHandle`, `RemoveComponentByHandle`, and `GetComponentBucketView`.
   - Enforced strict plugin/sibling owner isolation, `CodeLease` pinning, and stale-handle revocation after unload.
   - Backed `GetComponentByHandle` / `HasComponentByHandle` with a flat open-addressed `TypeBucket::UuidIndex` (Knuth backward-shift deletion, zero tombstones) and single-entry `CachedPluginScene` on `State`, achieving **`21.1831x` Release speedup** (`1.2844ms` vs `27.2076ms` for `128,000` lookups, `handleAllocs=0`) and **`158.593x` Debug speedup** (`0.4243ms` vs `67.2912ms`).

3. **Wave 3 — Opt-In POD Component Property Schema & Reflection Bridge (`Phase 94.2`, `4/4`)**
   - Added pure-POD `Engine/PluginSDK/include/Kite/SDK/ComponentSchema.hpp` (`18` `PropertyKind`s, `PropertyFlagBits`, `EnumEntryPOD`, `PropertyFieldDescPOD`, `ComponentSchemaDescPOD`, `KITE_SDK_FIELD` / `KITE_SDK_FIELD_EX`, `ValidateComponentSchemaLayout`) and additive `SDK::ComponentType` v2 (`Schema`, `ExecutionOrder`, `PostDeserializeValidate`) preserving v1 parity.
   - Built `PluginSchemaBridge.cpp` synthesizing owner-leased host `TypeDescriptor`s and `PropertyComponentCodec`s for automatic text `Serialize`/`Deserialize`, schema defaults, unknown-key tolerance, and automatic `EntityUUID` remapping on `Clone`.
   - Wired reflected POD components into the M40/M56 Matte Graphite Inspector (`SceneTransactionHistory` Undo/Redo, Prefab variant overrides, `HasInspector` override precedence) and M63 `SceneReplicationManager` (`ReplicationPacketKind::ReflectedComponentDelta = 6` with per-field bitmask delta sync).
   - Added `KiteM65PodReflectionTests` covering all `18` `PropertyKind`s, validation clamps, invalid schema rejection, auto `Clone` remap, Undo/Redo, Prefab overrides, single-copy `.kitescene` persistence, M63 replication, `StopOwner` cleanup, and v1 parity.

4. **Wave 4 — `ScriptableEntity` Contract Bridge, Template 2.0, Linter & CLI (`Phase 94.3`, `4/4`)**
   - Added `ScenePluginContractBridge` (`Engine/Scene`) plus additive non-virtual `ABI v5` `ScriptableEntity` helpers (`QueryPluginContract<T>`, `PublishPluginEvent<T>`, `SubscribePluginEventRaw`, `UnsubscribePluginEvents`) with automatic cleanup on `OnPreScriptReload`, `OnRuntimeStop`, and `Scene::~Scene()`, preserving `KITE_SCRIPT_ABI_VERSION == 5`.
   - Upgraded `Templates/ProjectPlugin` (`Include/Contracts.hpp`, `Runtime/Mover.cpp`, `Editor/Inspector.cpp`) to Plugin 2.0 (removing `dllimport` field-pointer coupling) and migrated `Plugins/Vehicle` v1 (`VehicleChassis`, `VehicleWheel`) onto `ComponentSchemaDescPOD` + `ComponentTypeHandle` while preserving legacy `"chassis-v1"`/`"wheel-v1"` scene compatibility.
   - Added `AssetLinter` rules `P006`–`P008` (`AssetLinter_Plugin.cpp`) and headless `KiteCooker plugin-inspect` (`PluginCli.cpp`, text & JSON formats).
   - Added `KiteM65ScriptContractAndTemplateTests` and verified `empty`, `vehicle`, and `project` static Shipping exports (`dx12` & `vulkan`).

## Checkpoint Commit Ledger (`11` Commits, `16/16` Checkpoints)

| Commit | Checkpoints | Summary |
| :---: | :--- | :--- |
| `3c6b4986` | `M65-A0.1` | Decompose oversize `PluginServices`, `EditorPanelService`, and `ScriptableEntity` TUs |
| `15ab9867` | `M65-A0.2` | Add `StopOwner` teardown hook registry and `SceneData` fast-slot extension |
| `92b0b312` | `M65-A1.1`, `M65-A1.2` | Add deterministic topological phase scheduler and `KiteM65PluginHostHygieneTests` |
| `1766d28c` | `M65-B0.1`, `M65-B0.2`, `M65-B1.1` | Add `O(1)` `ComponentTypeHandle` and `TypeBucket` views to `RuntimeServices` v3 |
| `613d68cf` | `M65-B1.2` | Add `KiteM65HandleLookupBenchmarkTests` for `O(1)` handles and isolation |
| `aee32d4f` | `M65-C0.1` | Add pure-POD `ComponentSchema.hpp` and `SDK::ComponentType` v2 |
| `612b0b49` | `M65-C0.2`, `M65-C1.1` | Synthesize host `TypeDescriptor`, auto codec, Inspector Undo/Prefab, and M63 sync |
| `3b2f309c` | `M65-C1.2` | Add `KiteM65PodReflectionTests` for schema reflection, Undo, Prefabs, and M63 sync |
| `6cb1ca74` | `M65-D0.1` | Add `ScenePluginContractBridge` and `ScriptableEntity` ABI v5 plugin contract helpers |
| `08b12101` | `M65-D0.2`, `M65-D1.1` | Upgrade `ProjectPlugin` template and `Vehicle` v1 to Plugin 2.0, add `P006`–`P008` and `plugin-inspect` |
| *(this commit)* | `M65-D1.2` | Optimize `O(1)` `UuidIndex` + `CachedPluginScene`, fix project plugin discovery roots, add Wave 4 tests, Release scorecard & closure report |

## Notable Fixes Surfaced During Closure Verification

1. **Project plugin discovery roots (`AssetLinter_Plugin.cpp` & `PluginCli.cpp`):** `Plugin::Discover` only scans `options.Roots` (`options.ProjectRoots` tags `Origin::Project`). Both files now push project plugin directories into `discOpts.Roots` (deduplicated via `std::filesystem::equivalent`) alongside `discOpts.ProjectRoots`, enabling real `P007` cycle detection and `plugin-inspect` discovery for project plugins.
2. **`GetComponentByHandle` hot-path optimization (`PluginServicesInternal.hpp`, `PluginScene.cpp`, `PluginServices.cpp`):** Replaced cross-DLL `SceneData::FindInstance` + `FindEntityHandleByUUID` + `std::unordered_map` lookups in `GetComponentByHandle`/`HasComponentByHandle` with a flat open-addressed `TypeBucket::UuidIndex` and single-entry `CachedPluginScene` on `State`, lifting Release speedup from `6.35523x` (`5.0069ms`) to **`21.1831x` (`1.2844ms`, `handleAllocs=0`)**.
3. **Wave 4 test portability (`Test_M65ScriptContractAndTemplate.cpp`):** Switched `SceneScriptBridge::*` calls to exported `Scene::OnPreScriptReload()` / `Scene::OnRuntimeStop()`, checked `__declspec(dllimport)` rather than comments, wrapped Windows `_popen` command strings for `cmd.exe /c` quote preservation, added `SchemaVersion: 2` to synthetic `.kiteproj` fixtures, and tightened `P007` assertions to verify `cycle` messages.

## Honest `NOT RUN` Ledger

- **Interactive Auto-Inspector GUI Walkthrough:** Live manual Undo/Redo and Prefab override editing of a schema-reflected plugin component in `KiteEditor` was **`NOT RUN`** (requires an interactive desktop session).
- All local commits remain on `feat/m65-plugin-arch-2.0` and have **not** been pushed.
