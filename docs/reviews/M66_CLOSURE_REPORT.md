# Milestone 66 — Modular Vehicle, Mechanical Powertrain & In-Game Contraption System Closure Report

- **Milestone:** M66 (`Phase 95.0`–`95.5`) — Modular Vehicle, Mechanical Powertrain & In-Game Contraption System (`Plugins/Vehicle` 2.0)
- **Status:** **Completed & Verified (`24/24` checkpoints — Waves 1–6)** — interactive `KiteEditor` Garage Studio / `SocketEditMode` GUI walkthrough **`NOT RUN`**
- **Date:** 2026-12-25
- **Branch:** `feat/m66-modular-vehicle` (worktree `D:\WorkSpace\SkiesStudio\KiteEngine-m65-m67`, branched from M65 `53aa8c89`, local commits, not pushed)
- **Scorecard:** [`M66_VEHICLE_SCORECARD.md`](M66_VEHICLE_SCORECARD.md)
- **Plan / Architecture:** [`PLAN.md`](../milestones/MILESTONE_66_MODULAR_VEHICLE_AND_CONTRAPTION_SYSTEM/PLAN.md) · [`ARCHITECTURE.md`](../milestones/MILESTONE_66_MODULAR_VEHICLE_AND_CONTRAPTION_SYSTEM/ARCHITECTURE.md)

## Delivered Capabilities (Waves 1–6)

1. **Wave 1 — `VehicleBlueprint` (`KTDC VBLP`), `PhysicsService` Assemblies & Modular Core (`Phase 95.0`, `4/4`)**
   - Added `AssetType::VehicleBlueprint` / `AssetKind::VehicleBlueprint`, BlockText & sectioned binary `KTDC VBLP` (`PART`, `SOCK`, `SHFT`, `WIRE`, `PIPE`) codec (`Engine/Asset/include/Kite/VehicleBlueprint.hpp`, `src/VehicleBlueprint.cpp`), and typed `MountSocketDef` compatibility checks.
   - Extended `SDK::PhysicsService` additively (`Engine/PluginServices/src/PhysicsService_Assemblies.cpp`) with `RebuildDynamicCompoundBody`, `SetBodyAssemblyCollisionGroup`, `CreateDynamicJoint` / `DestroyDynamicJoint`, `DrainAssemblyImpactEvents`, and `BatchWheelCast` preserving `SDK::Version == 1` and M65 teardown safety.
   - Removed legacy `VehicleChassis` / `VehicleWheel` and unified `Plugins/Vehicle` around M65 POD-reflected `kite.vehicle/VehicleAssembly` + `kite.vehicle/ModularPart` (parallel-axis mass/CoM/inertia aggregation, connected-component split on detach/shear, `SampleVehicle.kitescene` migrated cleanly), verified by `KiteM66VehicleAssemblyCoreTests`.

2. **Wave 2 — Sub-Stepped 1D Powertrain Graph, Driveshafts & Cross-Device Actuators (`Phase 95.1`, `4/4`)**
   - Built zero-alloc sub-stepped (`4`–`8`) 1D `PowertrainSolver` supporting `ArcadeAssist` and `FullMechanical` modes, cycle-safe loops, and compliance damping.
   - Registered schema-reflected `PowerSource` (ICE + EV w/ regen), `Clutch`, `Gearbox`, `Differential` (`Open`/`LimitedSlip`/`Locked`/`TransferCase`), `Driveshaft` (gimbal angle / torque shear), and cross-device `MechanicalActuator` (`MarinePropeller`, `AirThruster`, `WinchDrum`, `RotaryJointMotor`, `ElectricGenerator`), verified by `KiteM66PowertrainGraphTests`.

3. **Wave 3 — Arbitrary $N$-Wheel Suspension, Combined-Slip Tire Solver & Control/Resource Bus (`Phase 95.2`, `4/4`)**
   - Implemented `WheelModule`, `ControlSeat`, and `ResourceTank` (`Fuel`, `ElectricCharge`) with `BatchWheelCast`, asymmetric bump/rebound dampers, bump-stop, anti-roll bar, Brush/Pacejka-lite combined-slip friction ellipse, hill-hold stiction, M62 `kWeatherStateInterfaceV1` surface wetness/snow grip scaling, and CoM-relative Ackermann multi-axle steering.
   - Verified by `KiteM66SuspensionTireAndBusTests` — Release 50-vehicle benchmark: **`0.049405 ms/step`, `allocs=0`** (`<= 1.0 ms/step` target).

4. **Wave 4 — Tracked Vehicles, Multi-Span Contact, Catenary Sag & 3D Track Shoes (`Phase 95.3`, `4/4`)**
   - Added `CrossDriveGearbox` (double-differential drive/steer mixing, neutral-gear pivot turn) and `TrackBeltModule` with road-wheel + mid-span ridge + front/rear approach sweeps, belt-tension load sharing, vertical step climbing, ground pressure (kPa), and anisotropic grouser friction.
   - Added zero-alloc 2D bitangent hull + mid-span apex solver, damped catenary sag oscillator, impact detracking/repair, and GPU-instanced 3D track shoes via `ProceduralGeometryService::UpsertInstancedBatch`, verified by `KiteM66TrackedVehicleTests`.

5. **Wave 5 — In-Game `ContraptionBuilder`, Garage Studio UI, Cooker & Linter (`Phase 95.4`, `4/4`)**
   - Exposed `kVehicleAssemblyInterfaceV1` and `kVehicleTopologyChangedTopic` in `WorldPluginContracts.hpp` (zero edits to `ScriptableEntity.hpp`, preserving `KITE_SCRIPT_ABI_VERSION == 5`) and implemented runtime `ContraptionBuilder`.
   - Built Activity Rail `"kite.vehicle/GarageStudioPanel"` (keeping `"kite.vehicle/TelemetryPanel"` alias), exclusive Viewport Mode `"kite.vehicle/SocketEditMode"` (with `PushPluginUndoCommand`), and default-off debug overlays (`ShowVehicleSockets`, `ShowPowertrainFlow`, `ShowSuspensionAndSlip`, `ShowTrackHullAndSag`).
   - Added `VehicleCooker` (`KTDC VBLP`), `AssetLinter` rules `D001`–`D005`, and `KiteCooker vehicle-inspect`, verified by `KiteM66CraftingCookerAndToolingTests` and `audit_editor_ui_colors.py` (`0` unexplained literals).

6. **Wave 6 — Ecosystem Couplings, M63 `16 B` Replication & DIY Contraption Garage Showcase (`Phase 95.5`, `4/4`)**
   - Added `VehicleEcosystemCoupling.hpp/.cpp`: M61/M39 audio-VFX synthesis (incl. $f_{\text{shoe}} = |v_{\text{track}}| / p$ and shear one-shots), M49 `TerrainDeformEventV1` rut/pivot-trench emission, M45 `FoliageBendStampPOD` submission, and M48 pontoon buoyancy + `WaterWakeStampPOD`.
   - Added `VehicleNetReplication.hpp/.cpp`: exact `16 B` `VehicleDynamicStatePacket16B`, `68 B` `VehicleTopologyDeltaRpc` encode/decode, and `ReconcileDriverPrediction`, verified by `KiteM66EcosystemAndNetTests`.
   - Authored showcase assets (`Pickup4x4.kiteasset`, `TrackedTank.kiteasset`, `AmphibiousBoat.kiteasset`, `DIYContraptionGarage.kitescene`), passed Release `KiteCooker vehicle-inspect` (`5/5`), passed Release `verify_runtime_export.py --cases vehicle empty` (`dx12` + `vulkan` + zero `VehicleRuntime` leakage in `empty`), passed `check_architecture.py` (`1,700` files, `41` CMake files), and verified `44/44` M66 TUs `<= 666` lines.

## Checkpoint Commit Ledger (`18` Commits, `24/24` Checkpoints)

| Commit | Checkpoints | Summary |
| :---: | :--- | :--- |
| `0b3a80c7` | `M66-A0.1` | Add `VehicleBlueprint` asset kind, BlockText/`KTDC VBLP` codec, and v1 migration |
| `8d0026e5` | `M66-A0.2` | Extend `SDK::PhysicsService` for compound dynamics, assembly groups, joints, impacts, and batch wheel casts |
| `d55f95a0` | `M66-A1.1`, `M66-A1.2` | Unify modular vehicle assembly, fix compound CoM unwrap, remove legacy chassis/wheel (Option A clean naming) |
| `af419efe` | `M66-B0.1` | Add zero-alloc sub-stepped 1D `PowertrainSolver` |
| `7824db4f` | `M66-B0.2`, `M66-B1.1` | Register modular powertrain, driveshaft, and cross-device actuator components |
| `d1224019` | `M66-B1.2` | Add `KiteM66PowertrainGraphTests` for 1D solver, shear, and actuator transplant |
| `da1fe645` | `M66-C0.1`, `M66-C0.2` | Add `WheelModule` types, suspension solver, and combined-slip tire model |
| `47b7aae1` | `M66-C1.1` | Register `WheelModule`, `ControlSeat`, and `ResourceTank` with `BatchWheelCast` and M62 weather coupling |
| `1159d728` | `M66-C1.2` | Add `KiteM66SuspensionTireAndBusTests` and `50`-vehicle Release benchmark |
| `c6220225` | `M66-D0.1`, `M66-D0.2` | Add `CrossDriveGearbox`, `TrackBeltModule`, and multi-span ground contact solver |
| `fcec5e36` | `M66-D1.1` | Add 2D bitangent track hull, catenary sag, detracking, and 3D shoe instancing |
| `d018b51b` | `M66-D1.2` | Add `KiteM66TrackedVehicleTests` for pivot turn, mid-span climb, shoe pinning, and detracking |
| `e1adb547` | `M66-E0.1` | Expose `kVehicleAssemblyInterfaceV1` and runtime `ContraptionBuilder` |
| `6d2bbbba` | `M66-E0.2` | Add `GarageStudioPanel`, `SocketEditMode` viewport tool, and default-off debug overlays |
| `d4abd772` | `M66-E1.1`, `M66-E1.2` | Add `VehicleCooker`, `AssetLinter` `D001`–`D005`, `vehicle-inspect` CLI, and crafting/tooling tests |
| `aaf2dcc4` | `M66-F0.1`, `M66-F0.2` | Add M61/M39 audio-VFX synthesis, M49 terrain ruts, M45 foliage crush, and M48 amphibious water couplings |
| `6b78b80f` | `M66-F1.1` | Add M63 16-byte vehicle replication and `KiteM66EcosystemAndNetTests` |
| *(this commit)* | `M66-F1.2` | Add DIY Contraption Garage showcase, verify Release exports, publish M66 scorecard and closure report |

## Notable Fixes Surfaced During Closure Verification

1. **Entity UUID overflow in `DIYContraptionGarage.kitescene`:** Initial showcase generator used UUID base `20000000000000000001` (`> UINT64_MAX`), which caused `std::stoull` inside `SceneDataDocument::Deserialize` to throw `std::out_of_range` during `verify_runtime_export.py` product preflight. Rebasing showcase entity UUIDs to `12000000000000000xxx` resolved preflight immediately and both `vehicle` and `empty` static Shipping exports passed end-to-end (`596.67s`).
2. **Track torque wiring note:** `UpdateTracksBatch` in `VehicleTrackRuntime.cpp` currently supplies `0.0f` for external `driveTorqueNm`/`brakeTorqueNm` while direct `CrossDriveGearbox` + `TrackBeltModule` solver kinematics are exercised by `KiteM66TrackedVehicleTests`.
3. **Clean unified naming (User Option A):** No legacy `VehicleChassis`/`VehicleWheel` compatibility wrappers or `V1`/`V2` suffixes remain on new M66 filenames or types (keeping only existing SDK contract versioning such as `kVehicleAssemblyInterfaceV1` matching `WorldPluginContracts.hpp`).

## Honest `NOT RUN` Ledger

- **Interactive Garage Studio & `SocketEditMode` GUI Walkthrough:** Live manual editing inside `"kite.vehicle/GarageStudioPanel"`, `"kite.vehicle/SocketEditMode"`, and interactive DIY Sandbox Play in `KiteEditor` was **`NOT RUN`** (requires an interactive desktop session).
- All local commits remain on `feat/m66-modular-vehicle` and have **not** been pushed.
