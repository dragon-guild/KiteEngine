# Milestone 65 — Plugin Architecture 2.0 Plan

- **Status:** Complete (`16/16` checkpoints — `Phase 94.0`–`94.3`, `4` Release Waves / `8` Batches `M65-A0`..`M65-D1` / `16` Atomic Checkpoints `M65-A0.1`..`M65-D1.2`; interactive `KiteEditor` GUI walkthrough `NOT RUN`; [Scorecard](../../reviews/M65_PLUGIN_2_0_SCORECARD.md) · [Closure Report](../../reviews/M65_CLOSURE_REPORT.md)).
- **Execution Slot:** Sequenced immediately ahead of **Milestone 66** (`Plugins/Vehicle` 2.0 — Modular Vehicle & Contraption System) so M66 and all Project Plugins inherit zero-boilerplate POD reflection, `O(1)` handle lookups, topological `FixedControls` ordering, and generic `ScriptableEntity` contract access.
- **Architecture Specification:** [`ARCHITECTURE.md`](ARCHITECTURE.md).
- **Watchdog Governance:** Wrap every multi-second build/test/cooker command with `python scripts/run_with_watchdog.py --inactivity-timeout 120 -- ...`; use `-j 8` for builds and pure-CPU CTest (`-L cpu -j 8`), and `-j 1` for GPU tests (`-L gpu -j 1`).

---

## Wave 1 — `PluginServices` & `ScriptableEntity` Split, `StopOwner` Hooks & Phase DAG (`M65-A0.1`..`M65-A1.2`, Phase `94.0`)

- [x] **M65-A0.1 (`C65-01`)** — Decompose [`PluginServices.cpp`](../../../Engine/PluginServices/src/PluginServices.cpp) (`1,638`L), [`PluginServicesInternal.hpp`](../../../Engine/PluginServices/src/PluginServicesInternal.hpp) (`1,491`L), [`EditorPanelService.cpp`](../../../Engine/PluginServices/src/EditorPanelService.cpp) (`1,483`L), and [`ScriptableEntity.cpp`](../../../Engine/Scene/src/ScriptableEntity.cpp) (`1,342`L) into focused domain TUs `<= 1,000` lines each with zero behavioral regressions.
- [x] **M65-A0.2 (`C65-02`)** — Replace hardcoded domain cleanups in `PluginServiceSession::State::StopOwner()` with a modular `RegisterOwnerTeardownHook(ServiceTeardownFn)` registry, and cache a typed `PluginScene*` fast-slot on `SceneData` to remove per-call `std::dynamic_pointer_cast<PluginScene>` in `Pool(entity)`.
- [x] **M65-A1.1 (`C65-03`)** — Implement deterministic topological `TypeBucket` dispatch ordering per `SDK::Phase` from `.kiteplugin` `Dependencies` plus additive `int32_t ExecutionOrder = 0` tie-breaking (`0` per-frame sort allocations; recomputed only on type register/unregister), rejecting dependency cycles cleanly.
- [x] **M65-A1.2 (`C65-04`)** — Add `KiteM65PluginHostHygieneTests` (`-L cpu`) verifying modular `StopOwner` teardown ordering across owners/services, deterministic topological phase dispatch (`Weather -> Water -> Consumer`), cycle rejection, and zero residual state across Play/Stop cycles.

## Wave 2 — `O(1)` `ComponentTypeHandle` & Contiguous `TypeBucket` Views (`M65-B0.1`..`M65-B1.2`, Phase `94.1`)

- [x] **M65-B0.1 (`C65-05`)** — Extend [`CoreTypes.hpp`](../../../Engine/PluginSDK/include/Kite/SDK/CoreTypes.hpp) additively (`kRuntimeServicesV3Size`, preserving `SDK::Version == 1`) with `ComponentTypeHandle`, `ComponentBucketViewPOD`, `RegisterComponentEx`, and `ResolveComponentType` (validating `OwnsType` once at startup).
- [x] **M65-B0.2 (`C65-06`)** — Implement `GetComponentByHandle`, `HasComponentByHandle`, `RemoveComponentByHandle`, and `GetComponentBucketView` in `Engine/PluginServices` backed by direct dense slot indexing (zero string hashing or `dynamic_pointer_cast`).
- [x] **M65-B1.1 (`C65-07`)** — Enforce strict owner/plugin isolation on handles (rejecting foreign-plugin handles and revoked/unloaded handles safely) and preserve `CodeLease` pinning semantics for active views.
- [x] **M65-B1.2 (`C65-08`)** — Add `KiteM65HandleLookupBenchmarkTests` (`-L cpu`) verifying `>= 10x` faster `GetComponentByHandle` vs string `GetComponent`, `0` steady-state heap allocations, cross-plugin rejection, and stale-handle safety after unload.

## Wave 3 — Opt-In POD Component Property Schema & Host Reflection Bridge (`M65-C0.1`..`M65-C1.2`, Phase `94.2`)

- [x] **M65-C0.1 (`C65-09`)** — Add pure-POD `Engine/PluginSDK/include/Kite/SDK/ComponentSchema.hpp` (`PropertyKind`, `PropertyFlagBits`, `EnumEntryPOD`, `PropertyFieldDescPOD`, `ComponentSchemaDescPOD`, `KITE_SDK_FIELD`), plus additive `Schema`, `ExecutionOrder`, and `PostDeserializeValidate` on `SDK::ComponentType` (`kComponentTypeV2Size`) preserving full v1 backward compatibility.
- [x] **M65-C0.2 (`C65-10`)** — Build the owner-leased `Kite::TypeDescriptor` bridge in `Engine/PluginServices` translating `ComponentSchemaDescPOD` into automatic text `Serialize`/`Deserialize` (with schema-version defaults and validation) and automatic `EntityUUID` remapping during `Clone` / duplicate / prefab instantiation.
- [x] **M65-C1.1 (`C65-11`)** — Wire schema-reflected plugin components into the automatic M40/M56 Matte Graphite Inspector (`SceneTransactionHistory` Undo/Redo + Prefab property overrides, allowing `RegisterInspector` to override selectively) and M63 `SceneReplicationManager` bitmask delta snapshots for `Replicated` fields.
- [x] **M65-C1.2 (`C65-12`)** — Add `KiteM65PodReflectionTests` (`-L cpu`) verifying all `PropertyKind` round-trips, `EntityUUID` remap without custom `Clone`, Undo/Redo property edits, Prefab delta overrides, M63 `Replicated` bitmask sync, `StopOwner` descriptor cleanup, and `Schema == nullptr` v1 parity.

## Wave 4 — `ScriptableEntity` Contract Bridge, Project Plugin Template, Linter & Dogfood (`M65-D0.1`..`M65-D1.2`, Phase `94.3`)

- [x] **M65-D0.1 (`C65-13`)** — Implement `ScenePluginContractBridge` (`Engine/Scene`) and additive non-virtual `ABI v5` `ScriptableEntity` helpers (`QueryPluginContract<T>`, `PublishPluginEvent<T>`, and slot-scoped `SubscribePluginEventRaw` / `UnsubscribePluginEvents` with auto-cleanup on `OnDestroy` and Play Stop) preserving `KITE_SCRIPT_ABI_VERSION == 5`.
- [x] **M65-D0.2 (`C65-14`)** — Upgrade `Templates/ProjectPlugin` (`Mover.cpp`, `Inspector.cpp`, shared POD contract header) to v2.0 using `KITE_SDK_FIELD` schema reflection, `ComponentTypeHandle` + `UpdateBatch`, Undo-safe auto Inspector, and `QueryPluginContract<T>()`; migrate [`Plugins/Vehicle`](../../../Plugins/Vehicle/README.md) v1 baseline (`VehicleChassis` / `VehicleWheel`) onto `ComponentSchemaDescPOD` + `ComponentTypeHandle`.
- [x] **M65-D1.1 (`C65-15`)** — Add `AssetLinter` rules `P006`–`P008` (POD schema bounds/overlap/alignment, cyclic plugin dependencies/duplicate IDs, unknown keys/optional plugins) and headless `KiteCooker plugin-inspect <project_or_scene>` CLI subcommand.
- [x] **M65-D1.2 (`C65-16`)** — Add `KiteM65ScriptContractAndTemplateTests` (`-L cpu`), verify Debug/Release builds (`-j 8`), pure-CPU CTest (`-L cpu -j 8`), `verify_runtime_export.py` (`empty` + plugin-enabled cases), `python scripts/check_architecture.py` (`0` violations), TU line-count audit (`<= 1,000`L/TU across `PluginServices`/`ScriptableEntity`), and publish `docs/reviews/M65_PLUGIN_2_0_SCORECARD.md` and `docs/reviews/M65_CLOSURE_REPORT.md`.

---

## Verification Matrix

| Gate | Target / Command | Status |
| :--- | :--- | :---: |
| Host Hygiene, `StopOwner` Hooks & Phase DAG | `KiteM65PluginHostHygieneTests` (Debug `0.08s` & Release `0.16s`, `-L cpu`) | `PASS` |
| `ComponentTypeHandle` Speedup & Encapsulation | `KiteM65HandleLookupBenchmarkTests` (Release **`21.1831x`**, Debug **`158.593x`**, `handleAllocs=0`) | `PASS` |
| POD Schema Reflection, Undo, Prefab & M63 Sync | `KiteM65PodReflectionTests` (Debug `0.14s` & Release `0.09s`, `-L cpu`) | `PASS` |
| `ScriptableEntity` Contract Bridge & Template 2.0 | `KiteM65ScriptContractAndTemplateTests` (Debug `0.68s` & Release `0.39s`), `KiteCooker plugin-inspect`, `P006`–`P008` lint | `PASS` |
| `Plugins/Vehicle` v1 Dogfood & Shipping Export | `verify_runtime_export.py --cases empty vehicle project` (Release, D3D12 + Vulkan, `683.23s`) | `PASS` |
| Architecture & TU Hygiene Audit | `python scripts/check_architecture.py` (`1,667` files, `0` violations), `14/14` M65 TUs `<= 993`L | `PASS` |
| Interactive Auto-Inspector Walkthrough | Manual Undo/Redo & Prefab override test on schema-reflected plugin component in `KiteEditor` | `NOT RUN` |
