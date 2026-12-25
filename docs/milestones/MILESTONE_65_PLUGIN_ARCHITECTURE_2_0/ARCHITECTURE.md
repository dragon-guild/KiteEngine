# Milestone 65 — Plugin Architecture 2.0 Architecture

- **Milestone:** `M65` (`Phase 94.0`–`94.3`)
- **Status:** Complete (`16/16` checkpoints — `4` Release Waves / `8` Batches `M65-A0`..`M65-D1` / `16` Atomic Checkpoints `M65-A0.1`..`M65-D1.2`, covering `16` Canonical Requirements `C65-01`..`C65-16`; interactive `KiteEditor` GUI walkthrough `NOT RUN`; [Scorecard](../../reviews/M65_PLUGIN_2_0_SCORECARD.md) · [Closure Report](../../reviews/M65_CLOSURE_REPORT.md) — executes immediately ahead of `M66` Modular Vehicle & Contraption System).
- **Plan:** [`PLAN.md`](PLAN.md)
- **Prerequisites:**
  - `M12` / `M24` ([`Engine/Plugin`](../../../Engine/Plugin/include/Kite/Plugin.hpp), [`Engine/PluginRuntime`](../../../Engine/PluginRuntime/include/Kite/PluginRuntime.hpp) `CodeLease` retirement, Dual-Mode DLL / Static Shipping Runtime, `Level4_Plugins` / `Level5_Applications` boundaries in [`scripts/architecture_rules.json`](../../../scripts/architecture_rules.json))
  - `M21` / `M25` ([`PropertyReflection.hpp`](../../../Engine/SceneData/include/Kite/PropertyReflection.hpp) `TypeDescriptor` / `PropertyMeta`, `ReflectedComponentCodec`, `PrefabComposer`, `SceneTransactionHistory` Undo/Redo, `TypeBucket` SoA batch C-ABI)
  - `M33` / `M41` (`SDK::PluginBusServiceId = 10` in [`PluginBus.hpp`](../../../Engine/PluginSDK/include/Kite/SDK/PluginBus.hpp), [`WorldPluginContracts.hpp`](../../../Engine/PluginSDK/include/Kite/Contracts/WorldPluginContracts.hpp), `SDK::EditorPanelServiceId = 12` in [`EditorPanel.hpp`](../../../Engine/PluginSDK/include/Kite/SDK/EditorPanel.hpp))
  - `M63` (`NetworkIdentityComponent`, `PropertyFlags::Replicated` bitmask delta snapshots in `SceneReplicationManager`)

---

## 1. Motivation, Bottleneck Audit & System Data Flow

KiteEngine's C-ABI/POD plugin foundation cleanly hosts 8 first-party `Level4_Plugins` (`Terrain`, `Spline`, `Foliage`, `Water`, `AI`, `Weather`, `NetENet`, `Vehicle`) with zero boundary violations. However, auditing the host and script layers ahead of `M66` (`Plugins/Vehicle` 2.0) and project-local plugins surfaced **five concrete bottlenecks** that multiply boilerplate and runtime overhead:

1. **Oversize Host & Bridge TUs (`> 1,000` Lines) & Monolithic `StopOwner()`:**
   - [`PluginServices.cpp`](../../../Engine/PluginServices/src/PluginServices.cpp) (`1,638` lines), [`PluginServicesInternal.hpp`](../../../Engine/PluginServices/src/PluginServicesInternal.hpp) (`1,491` lines), [`EditorPanelService.cpp`](../../../Engine/PluginServices/src/EditorPanelService.cpp) (`1,483` lines), and [`ScriptableEntity.cpp`](../../../Engine/Scene/src/ScriptableEntity.cpp) (`1,342` lines) exceed the `<= 1,000`-line TU ceiling.
   - `PluginServiceSession::State::StopOwner()` manually hardcodes per-domain teardown calls (Weather, Foliage, Water, Network, etc.) instead of letting each service register its own teardown hook.
2. **String-Bound `GetComponent` & `dynamic_pointer_cast` Overhead:**
   - Every `RuntimeServices::GetComponent(user, owner, ref, typeId)` call performs a UUID lookup, `SceneData::GetExtension` + `std::dynamic_pointer_cast<PluginScene>`, a string-keyed `TypeBucket` hash lookup, an `EntityToSlot` lookup, and two `Registry::PluginIdFor` string lookups inside `OwnsType(...)`.
3. **Opaque `void*` Boilerplate Multiplication:**
   - Because `SDK::ComponentType` exposes only raw `void*` callbacks, every plugin component must hand-author text codecs, `Clone` `EntityRemap` loops, cross-DLL field-pointer C exports (`kite_<module>_<field>`), manual Inspector drawers, Undo transactions, and bespoke M63 replication logic — even for flat POD configuration structs.
4. **Bespoke `ScriptableEntity` Wrapper Bloat & Project-Plugin Dead End:**
   - `KiteScripts.dll` cannot query `SDK::PluginBusService` contracts directly, forcing every first-party plugin (`Spline`, `Water`, `AI`, `Weather`) to append 5–12 bespoke `KITE_API` methods to [`ScriptableEntity.hpp`](../../../Engine/Scene/include/Kite/ScriptableEntity.hpp). Meanwhile, project-local plugins scaffolded with [`create_project_plugin.py`](../../../scripts/create_project_plugin.py) (`Templates/ProjectPlugin`) have **no** sanctioned path to expose APIs to gameplay scripts without modifying engine headers.
5. **Unspecified Intra-Phase Plugin Execution Order:**
   - Within a single `SDK::Phase` (notably `Phase::FixedControls`), `TypeBucket` iteration order follows registration order rather than the `.kiteplugin` `Dependencies` DAG (required when e.g. `Weather` -> `Water` -> `M66 Vehicle` execute within the same fixed step).

```mermaid
flowchart TD
    PLG["Plugin Module (Engine or Project Plugin)"] --> SCH["SDK::ComponentSchemaDescPOD (KITE_SDK_FIELD)"]
    PLG --> HDL["SDK::ComponentTypeHandle (O(1) Owner-Scoped)"]
    SCH --> HOST["Engine/PluginServices (Modular <= 1000L TUs)"]
    HDL --> HOST
    HOST --> DAG["Topological Phase Scheduler (Dependencies + ExecutionOrder)"]
    HOST --> TD["Host TypeDescriptor Synthesis"]
    TD --> SER["Auto Codec (Serialize / Deserialize)"]
    TD --> CLN["Auto Clone EntityUUID Remap"]
    TD --> INS["Auto M40/M56 Undo Inspector & Prefab Overrides"]
    TD --> NET["Auto M63 Replicated Delta Sync"]
    PLG <--> BUS["SDK::PluginBusService (10)"]
    BUS <--> BRG["ScenePluginContractBridge (Engine/Scene)"]
    BRG <--> SCR["ScriptableEntity (ABI v5 — QueryPluginContract<T> / PublishPluginEvent<T>)"]
```

### Hard Architecture Constraints
1. **Pure C-ABI / POD Boundary Preserved:** Zero STL (`std::string`, `std::vector`), exceptions, RTTI, `<entt/...>`, `<Jolt/...>`, or `<imgui.h>` cross [`PluginABI.hpp`](../../../Engine/PluginSDK/include/Kite/PluginABI.hpp) or `Engine/PluginSDK/include/Kite/SDK/*.hpp`. Every new SDK struct passes `static_assert(std::is_standard_layout_v<T> && std::is_trivially_copyable_v<T>)`.
2. **100% Backward Compatibility (`SDK::Version == 1` & `KITE_SCRIPT_ABI_VERSION == 5`):** Existing v1/v2 `ComponentType` registrations (`kComponentTypeV1Size`, `Schema == nullptr`) and all 8 existing `Level4_Plugins` remain valid without modification. All `ScriptableEntity` additions are non-virtual `KITE_API` methods plus header templates.
3. **Strict Cross-Plugin Memory Encapsulation:** `ComponentTypeHandle` and `GetComponentBucketView` validate `OwnsType` at handle-resolution time — sibling modules of the same plugin (`Runtime` + `Editor`) gain `O(1)` typed access, while cross-plugin calls continue routing strictly through `SDK::PluginBusService` POD contracts.
4. **Hot-Unload & `CodeLease` Safety:** Script contract queries borrow POD vtables strictly for the active owner-thread tick (never caching raw DLL pointers across `StopOwner`), and script event subscriptions auto-revoke on `OnDestroy`, `OnRuntimeStop`, and `StopOwner`.
5. **`<= 1,000` Lines/TU Enforcement:** All refactored and new `.cpp` and internal `.hpp` files under `Engine/PluginServices` and `Engine/Scene` stay `<= 1,000` lines (`python scripts/check_architecture.py` `0` violations).

---

## 2. Core Subsystems & Data Contracts

### 2.1 `Engine/PluginServices` Modular Split, `StopOwner` Hook Registry & Topological Phase Scheduler
- **TU Decomposition (`<= 1,000` Lines/TU):**
  - Split [`PluginServicesInternal.hpp`](../../../Engine/PluginServices/src/PluginServicesInternal.hpp) (`1,491`L) into focused internal headers (`PluginHostState.hpp`, `PluginSceneState.hpp`, `PluginServiceHooks.hpp`).
  - Split [`PluginServices.cpp`](../../../Engine/PluginServices/src/PluginServices.cpp) (`1,638`L) into lifecycle/session, component registry/handles, batch dispatch, and host binding TUs.
  - Split [`EditorPanelService.cpp`](../../../Engine/PluginServices/src/EditorPanelService.cpp) (`1,483`L) into panel registry/layout and widget drawing TUs.
  - Split [`ScriptableEntity.cpp`](../../../Engine/Scene/src/ScriptableEntity.cpp) (`1,342`L) into core/physics/hierarchy and domain/plugin bridge TUs.
- **Modular `StopOwner` Hook Registry:** Introduce `RegisterOwnerTeardownHook(ServiceTeardownFn)` so each host service registers its own `(state, owner)` cleanup handler during initialization instead of hardcoding domain-specific cleanups inside `StopOwner()`.
- **Fast-Slot `PluginScene*` Access:** Cache a direct typed `PluginScene*` pointer slot on `SceneData` so `Pool(entity)` eliminates per-call `SceneData::GetExtension` string lookup and `std::dynamic_pointer_cast<PluginScene>`.
- **Deterministic Topological Phase Scheduler:** Recompute each `Phase`'s ordered `TypeBucket` dispatch list only when component types register or unregister (`0` per-frame sort allocations), ordering by the `.kiteplugin` `Dependencies` DAG with an additive `int32_t ExecutionOrder = 0` tie-breaker on `SDK::ComponentType`.

### 2.2 `O(1)` `ComponentTypeHandle` & Contiguous `TypeBucket` Views (`SDK::RuntimeServices` v3)
Extend [`CoreTypes.hpp`](../../../Engine/PluginSDK/include/Kite/SDK/CoreTypes.hpp) additively via `StructSize`-tiering (`kRuntimeServicesV3Size`):

- **New POD Types:**
  - `using ComponentTypeHandle = std::uint32_t;` (`0` = invalid handle).
  - `struct ComponentBucketViewPOD { void* const* Instances; const EntityRef* Entities; std::uint32_t ActiveCount; std::uint32_t TotalCount; };`
- **Appended Host Functions (`SDK::RuntimeServices` v3):**
  - `RegisterComponentEx(user, owner, const ComponentType* type, ComponentTypeHandle* outHandle)`
  - `ResolveComponentType(user, owner, const char* typeId, ComponentTypeHandle* outHandle)` *(checks `OwnsType` once at startup)*
  - `GetComponentByHandle(user, owner, EntityRef entity, ComponentTypeHandle handle)` *(`O(1)` indexed slot lookup; zero string ops or `dynamic_pointer_cast`)*
  - `HasComponentByHandle(user, owner, EntityRef entity, ComponentTypeHandle handle)`
  - `RemoveComponentByHandle(user, owner, EntityRef entity, ComponentTypeHandle handle)`
  - `GetComponentBucketView(user, owner, std::uint64_t sceneId, ComponentTypeHandle handle, ComponentBucketViewPOD* outView)`

### 2.3 Opt-In POD Component Property Schema (`Engine/PluginSDK/include/Kite/SDK/ComponentSchema.hpp`)
Introduce a pure-POD reflection descriptor header (zero STL, zero `<entt/...>`):

- **`SDK::PropertyKind`:** `Bool`, `Int32`, `Int64`, `UInt32`, `UInt64`, `Float`, `Double`, `Vec2`, `Vec3`, `Vec4`, `QuatWxyz`, `Color3`, `Color4`, `Enum`, `Bitmask`, `EntityUUID`, `AssetPath`, `FixedUtf8`.
- **`SDK::PropertyFlagBits`:** Mirrors `Kite::PropertyFlags` (`Serialized`, `Editable`, `PrefabOverridable`, `EntityRef`, `AssetRef`, `ReadOnly`, `AngleDegrees`, `Normalized`, `HiddenInInspector`, `Replicated`).
- **`SDK::EnumEntryPOD` & `SDK::PropertyFieldDescPOD`:** `Name`, `DisplayName`, `Category`, `Tooltip`, `AssetKindFilter`, `Kind`, `Flags`, `ByteOffset`, `ByteSize`, `MinValue`, `MaxValue`, `Step`, `HasBounds`, `EnumEntries`, `EnumEntryCount`.
- **`SDK::ComponentSchemaDescPOD`:** `StructSize`, `Version`, `ComponentByteSize`, `Fields`, `FieldCount`, plus C++20 `KITE_SDK_FIELD(...)` helper macro using `offsetof` inside plugin code.
- **Additive `SDK::ComponentType` v2 (`kComponentTypeV2Size`):** Adds `const ComponentSchemaDescPOD* Schema`, `std::int32_t ExecutionOrder`, and `void (*PostDeserializeValidate)(void* user, void* instance)`.
- **Host-Synthesized `Kite::TypeDescriptor` (Owner-Leased, Auto-Unregistered on `StopOwner`):** When `Schema != nullptr`, `PluginServices` bridges the POD table into an internal `Kite::TypeDescriptor`, providing four capabilities automatically:
  1. **Text Serialization (`Serialize` / `Deserialize`):** Keyed field codec with schema defaults and forward/backward key tolerance (custom `Serialize` becomes optional).
  2. **`EntityUUID` Remapping on `Clone`:** Remaps every field tagged `EntityRef` during duplicate/prefab instantiation (custom `Clone` becomes optional for copyable layouts).
  3. **M40/M56 Matte Graphite Inspector, Undo/Redo & Prefab Overrides:** Renders reflected property widgets wrapped in `SceneTransactionHistory` commands without manual `dllimport` field-pointer exports (custom `RegisterInspector` remains supported as an override).
  4. **M63 Network Delta Replication:** Integrates fields tagged `Replicated` directly into `SceneReplicationManager` bitmask delta snapshots alongside native ECS components.

### 2.4 `ScriptableEntity` (`ABI v5`) Generic `PluginBus` Contract & Event Bridge
- **`ScenePluginContractBridge` (`Engine/Scene`, `Level3_Scene_Simulation`):** Lightweight host-bound callback table wired by `PluginServices` (`Level5_Applications`) on session start and cleared on shutdown — preserving strict one-way layer dependencies.
- **Non-Virtual `KITE_API` Methods & Type-Safe Templates on [`ScriptableEntity`](../../../Engine/Scene/include/Kite/ScriptableEntity.hpp) (`KITE_SCRIPT_ABI_VERSION == 5` preserved):**
  - `QueryPluginContractRaw(std::string_view interfaceName, uint32_t minStructSize) const`
  - `template<typename TContract> const TContract* QueryPluginContract(std::string_view interfaceName) const` *(enforces `std::is_standard_layout_v && std::is_trivially_copyable_v`)*
  - `PublishPluginEventRaw(std::string_view topic, const void* payloadBytes, uint32_t byteSize) const`
  - `template<typename TPayload> bool PublishPluginEvent(std::string_view topic, const TPayload& payload) const`
  - `SubscribePluginEventRaw(std::string_view topic, PluginScriptEventFn callback, void* userData)` / `UnsubscribePluginEvents()` *(slot-scoped; auto-cleaned on `OnDestroy` and Play Stop)*
- Existing M33–M62 convenience helpers stay intact for compatibility; all new engine plugins (starting with `M66` `Plugins/Vehicle` 2.0) and all project-local plugins expose APIs to `KiteScripts.dll` strictly through this bridge with zero further `Engine/Scene` edits.

### 2.5 `Templates/ProjectPlugin` 2.0, `Plugins/Vehicle` v1 Dogfood, `AssetLinter` (`P006`–`P008`) & CLI
- **`Templates/ProjectPlugin` 2.0:** Upgrade [`Mover.cpp`](../../../Templates/ProjectPlugin/Runtime/Mover.cpp), [`Inspector.cpp`](../../../Templates/ProjectPlugin/Editor/Inspector.cpp), and add `Include/@MODULE@Contracts.hpp` demonstrating `KITE_SDK_FIELD` POD schema registration, `ComponentTypeHandle` + `UpdateBatch`, automatic Undo-safe Inspector (removing `dllimport` field-pointer hacks), and `QueryPluginContract<T>()` script access.
- **`Plugins/Vehicle` v1 Migration Proof:** Migrate the existing `VehicleChassis` / `VehicleWheel` foundation ([`VehicleComponents.hpp`](../../../Plugins/Vehicle/Runtime/include/KiteVehicle/VehicleComponents.hpp)) onto `ComponentSchemaDescPOD` + `ComponentTypeHandle` ahead of `M66`.
- **Headless CLI (`KiteCooker plugin-inspect <project_or_scene>`):** Prints discovered plugins, topological phase execution order, registered component schemas, `Replicated` fields, and active `PluginBus` interfaces.
- **`AssetLinter` Rules (`P006`–`P008`):** *(Continues existing Project/Plugin `P001`–`P005` sequence.)*
  - `P006` *(Error)*: Invalid `ComponentSchemaDescPOD` layout (overlapping or out-of-bounds `[ByteOffset, ByteOffset + ByteSize)`, misaligned field offset, or mismatched `PropertyKind` byte size).
  - `P007` *(Error)*: Cyclic `.kiteplugin` module/plugin dependency or duplicate `ComponentType` / `PluginBus` interface registration.
  - `P008` *(Warning)*: Serialized plugin component carrying unknown/deprecated field keys or referencing an unloaded optional plugin during lint.
