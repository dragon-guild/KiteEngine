# Milestone 66 — Modular Vehicle, Mechanical Powertrain & In-Game Contraption System Plan

- **Status:** Completed & Verified (`24/24` checkpoints — `Phase 95.0`–`95.5`, `6` Release Waves / `12` Batches `M66-A0`..`M66-F1` / `24` Atomic Checkpoints `M66-A0.1`..`M66-F1.2`; interactive `KiteEditor` GUI walkthrough `NOT RUN`).
- **Prerequisite:** **Milestone 65** ([`Plugin Architecture 2.0`](../MILESTONE_65_PLUGIN_ARCHITECTURE_2_0/PLAN.md)) — provides `ComponentSchemaDescPOD` reflection, `O(1)` `ComponentTypeHandle` / `GetComponentBucketView`, topological `FixedControls` phase ordering (`Weather -> Water -> Vehicle`), and `ScriptableEntity::QueryPluginContract<T>()`.
- **Scope Split:**
  - **Waves 1–5 (`M66-A0.1`..`M66-E1.2`, `20` checkpoints):** Core `VehicleBlueprint` (`KTDC VBLP`) schema, `SDK::PhysicsService` v2 compound dynamics, modular attach/detach assembly, sub-stepped 1D `PowertrainSolver` (`PowerSource`, `Clutch`, `Gearbox`, telescoping `Driveshaft`, `Differential`, cross-device `MechanicalActuator`), arbitrary $N$-wheel suspension/tire solver, realistic tracked vehicles (`CrossDriveGearbox`, `TrackBeltModule`, multi-span contact sweeps, catenary sag, detracking, GPU-instanced 3D track shoes), in-game `ContraptionBuilder` exposed via M65 `QueryPluginContract<VehicleAssemblyInterfaceV1>()`, Editor Garage/Socket Studio, `VehicleCooker`, and `AssetLinter` `D001`–`D005`.
  - **Wave 6 (`M66-F0.1`..`M66-F1.2`, `4` checkpoints — `Phase 95.5`):** M61 Audio, M39 VFX, M49 Terrain wheel/track-rut deformation, M45 foliage crushing, M48 Amphibious Water buoyancy/propeller propulsion, M63 compact `16 B` Multiplayer Vehicle Replication, `verify_runtime_export.py --cases vehicle empty`, and the DIY Contraption Garage Showcase & closure.
- **Architecture Specification:** [`ARCHITECTURE.md`](ARCHITECTURE.md).
- **Watchdog Governance:** Wrap every multi-second build/test/cooker command with `python scripts/run_with_watchdog.py --inactivity-timeout 120 -- ...`; use `-j 8` for builds and pure-CPU CTest (`-L cpu -j 8`), and `-j 1` for GPU tests (`-L gpu -j 1`).

---

## Wave 1 — `VehicleBlueprint` (`KTDC VBLP`), `PhysicsService` v2 & Modular Assembly (`M66-A0.1`..`M66-A1.2`, Phase `95.0`)

- [x] **M66-A0.1 (`C66-01`)** — Add `AssetType::VehicleBlueprint` ([`AssetTypes.hpp`](../../../Engine/Asset/include/Kite/AssetTypes.hpp)) and `AssetKind::VehicleBlueprint` ([`AssetDSL.hpp`](../../../Engine/Asset/include/Kite/AssetDSL.hpp)), `Kite::BlockText` text codec, `KTDC VBLP` sectioned binary codec (`PART`, `SOCK`, `SHFT`, `WIRE`, `PIPE`), typed `MountSocketDef`, and lossless `chassis-v1` / `wheel-v1` migration for [`SampleVehicle.kitescene`](../../../Plugins/Vehicle/Content/Scenes/SampleVehicle.kitescene).
- [x] **M66-A0.2 (`C66-02`)** — Extend [`SDK::PhysicsService`](../../../Engine/PluginSDK/include/Kite/SDK/Physics.hpp) additively (`kPhysicsServiceV2Size`) with `RebuildDynamicCompoundBody`, `SetBodyAssemblyCollisionGroup`, `CreateDynamicJoint` / `DestroyDynamicJoint`, zero-alloc `DrainAssemblyImpactEvents`, and `BatchWheelCast` preserving `SDK::Version == 1` and M65 `RegisterOwnerTeardownHook` teardown safety.
- [x] **M66-A1.1 (`C66-03`)** — Implement `kite.vehicle/VehicleAssembly` and `kite.vehicle/ModularPart` in `Plugins/Vehicle` (`Level4_Plugins`) using M65 `ComponentSchemaDescPOD` reflection and cached `ComponentTypeHandle` lookups: loose-to-bolted dynamic compound merging, exact parallel-axis mass / Center-of-Mass / inertia tensor aggregation, connected-component split on detach or impact shear-off, and rigid-body release velocity inheritance.
- [x] **M66-A1.2 (`C66-04`)** — Add `KiteM66VehicleAssemblyCoreTests` (`-L cpu`) verifying `KTDC VBLP` round-trips, `chassis-v1`/`wheel-v1` migration, parallel-axis mass/CoM/inertia accuracy, connected-component breakoff splitting, self-collision group isolation, M65 auto-serialization/`EntityUUID` remap, and zero private header leakage.

## Wave 2 — Sub-Stepped 1D Powertrain Graph, Driveshafts & Cross-Device Actuators (`M66-B0.1`..`M66-B1.2`, Phase `95.1`)

- [x] **M66-B0.1 (`C66-05`)** — Implement the zero-alloc sub-stepped 1D `PowertrainSolver` (`4`–`8` internal sub-steps inside `Phase::FixedControls`, topologically ordered after `Plugins/Weather` & `Plugins/Water` via M65 DAG) over cached `ShaftPort` node pointers with implicit damping/compliance coupling, cycle safety (dual-engine / locked 4x4 loops), and `PowertrainRealismMode` (`ArcadeAssist` vs `FullMechanical`).
- [x] **M66-B0.2 (`C66-06`)** — Implement schema-reflected modular drivetrain components (`ComponentSchemaDescPOD`): `kite.vehicle/PowerSource` (ICE torque–RPM curve + Electric motor w/ regen braking), `kite.vehicle/Clutch`, `kite.vehicle/Gearbox` (ratios, final drive, neutral, shift latency), and `kite.vehicle/Differential` (`Open`, `LimitedSlip`, `Locked`, `TransferCase`).
- [x] **M66-B1.1 (`C66-07`)** — Implement `kite.vehicle/Driveshaft` (3D telescoping cardan shaft visuals, U-joint yoke angle calculation, `MaxShaftAngleDeg` / `MaxTorqueNm` shear disconnect) and cross-device `kite.vehicle/MechanicalActuator` (`MarinePropeller`, `AirThruster`, `WinchDrum`, `RotaryJointMotor`, `ElectricGenerator`).
- [x] **M66-B1.2 (`C66-08`)** — Add `KiteM66PowertrainGraphTests` (`-L cpu`) verifying zero-alloc sub-stepping, torque/energy conservation across gear ratios, ICE stall & EV regen, cycle stability, driveshaft gimbal shear, and live engine+gearbox transplant from a wheeled chassis to a marine propeller and generator.

## Wave 3 — Arbitrary $N$-Wheel Suspension, Tire Solver & Control/Resource Bus (`M66-C0.1`..`M66-C1.2`, Phase `95.2`)

- [x] **M66-C0.1 (`C66-09`)** — Implement schema-reflected `kite.vehicle/WheelModule` (`1`–`32` wheels per assembly) using `BatchWheelCast` (`SphereCast` / `CastRay`), spring + asymmetric bump/rebound damper + bump-stop + anti-roll bar, and automatic chassis-clearance validation.
- [x] **M66-C0.2 (`C66-10`)** — Implement the combined-slip Brush / Pacejka-lite tire friction ellipse with low-speed relaxation length, static-stiction hill-hold clamp, and `SurfaceTagId` + M62 `kWeatherStateInterfaceV1` wetness/snow grip scaling.
- [x] **M66-C1.1 (`C66-11`)** — Implement schema-reflected `kite.vehicle/ControlSeat` and `kite.vehicle/ResourceTank` (`Fuel`, `ElectricCharge`), routing `Throttle`/`Brake`/`Steer`/`Handbrake`/`Clutch`/`GearShift`/`AuxChannel[0..7]` with CoM-relative Ackermann and multi-axle/skid-steer computation.
- [x] **M66-C1.2 (`C66-12`)** — Add `KiteM66SuspensionTireAndBusTests` (`-L cpu`) verifying 2-, 3-, 4-, 6-, and 8-wheel assemblies, hill-hold stiction with zero creep, wet/snow grip scaling, fuel/battery depletion & regen, and a `50`-vehicle Release benchmark (`<= 1.0 ms/step`, `0` steady-state heap allocs).

## Wave 4 — Tracked Vehicles, Multi-Span Ground Contact, Catenary Sag & 3D Track Shoes (`M66-D0.1`..`M66-D1.2`, Phase `95.3`)

- [x] **M66-D0.1 (`C66-13`)** — Implement schema-reflected `kite.vehicle/CrossDriveGearbox` (double-differential drive + steer mixing, gear-scaled turning radius, neutral-gear in-place pivot turn) and 1D coupled `kite.vehicle/TrackBeltModule` node integration inside `PowertrainSolver`.
- [x] **M66-D0.2 (`C66-14`)** — Implement multi-span tracked ground contact in `VehicleTrackSolver.cpp`: road-wheel `BatchWheelCast` suspension, inter-wheel mid-span & front/rear approach segment sweeps (belt-tension load sharing and vertical step climbing), low ground-pressure footprint distribution, and anisotropic grouser friction.
- [x] **M66-D1.1 (`C66-15`)** — Implement `VehicleTrackVisuals.cpp`: zero-alloc 2D circle-to-circle bitangent + mid-span apex hull solver, damped catenary upper-run sag oscillator, high-impulse impact detracking (`DrainAssemblyImpactEvents`), and chord-oriented 3D track-shoe GPU instancing via `ProceduralGeometryService::UpsertInstancedBatch`.
- [x] **M66-D1.2 (`C66-16`)** — Add `KiteM66TrackedVehicleTests` (`-L cpu`) verifying neutral pivot turn kinematics, mid-span sharp-ridge non-penetration, vertical step climbing, pinned-to-ground bottom shoe zero-slip accuracy, half-track hybrid builds, and impact detracking/repair.

## Wave 5 — In-Game `ContraptionBuilder`, Editor Studio, Cooker & Linter (`M66-E0.1`..`M66-E1.2`, Phase `95.4`)

- [x] **M66-E0.1 (`C66-17`)** — Expose `kVehicleAssemblyInterfaceV1` and `kVehicleTopologyChangedTopic` in [`WorldPluginContracts.hpp`](../../../Engine/PluginSDK/include/Kite/Contracts/WorldPluginContracts.hpp) and implement runtime `ContraptionBuilder` (socket snapping, OBB/sphere clearance check, driveshaft geometry validation, ghost preview state, blueprint save/spawn), consumed directly by `KiteScripts.dll` through M65 `ScriptableEntity::QueryPluginContract<VehicleAssemblyInterfaceV1>()` with zero bespoke wrappers in `ScriptableEntity.hpp`.
- [x] **M66-E0.2 (`C66-18`)** — Build Activity Rail drawer `"kite.vehicle/GarageStudioPanel"` (preserving `"kite.vehicle/TelemetryPanel"` alias, delegating flat property drawers to M65 auto-Inspector), exclusive Viewport Mode `"kite.vehicle/SocketEditMode"` (`SDK::EditorViewportToolServiceId = 8`, Undo/Redo), and default-off M24 debug overlays (`ShowVehicleSockets`, `ShowPowertrainFlow`, `ShowSuspensionAndSlip`, `ShowTrackHullAndSag`).
- [x] **M66-E1.1 (`C66-19`)** — Implement `VehicleCooker` (`KTDC VBLP` inside `KTPK` v2 + transitive `CookGraphBuilder` dependencies), `AssetLinter` rules `D001`–`D005`, and headless `KiteCooker vehicle-inspect <blueprint_or_scene>` CLI subcommand.
- [x] **M66-E1.2 (`C66-20`)** — Add `KiteM66CraftingCookerAndToolingTests` (`-L cpu`) exercising end-to-end build -> drive -> detach -> transplant -> save/reload blueprint loops via `QueryPluginContract<T>()`, `D001`–`D005` diagnostics, `vehicle-inspect` output, `KiteCooker` strict VFS loading, and `audit_editor_ui_colors.py` (`0` violations).

## Wave 6 — Ecosystem Couplings, M63 Replication & DIY Garage Showcase (`M66-F0.1`..`M66-F1.2`, Phase `95.5`)

- [x] **M66-F0.1 (`C66-21`)** — Wire M61 `SoundCue` engine RPM/load modulation, metallic shoe-pass track clatter ($f_{\text{shoe}} = |v_{\text{track}}| / p$) & pivot squeal, mechanical shift/bolt/shear one-shots, `SurfaceAudioTable` tire rolling/slip beds, and M39 GPU VFX exhaust smoke/backfire, rooster-tail dust/mud, and impact sparks.
- [x] **M66-F0.2 (`C66-22`)** — Wire M49 `TerrainDeformEventV1` (`WheelTrack` / `MudSink` incl. pivot-turn shear trenches), M45 `FoliageBendStampPOD` grass-crushing footprints along tracked contact patches, plus M48 multi-pontoon buoyancy, `MechanicalActuator::MarinePropeller` thrust, and `WaterWakeMap` wake stamps for amphibious and boat builds.
- [x] **M66-F1.1 (`C66-23`)** — Implement M63 compact multiplayer vehicle replication (`1` `AssemblyRoot` `NetworkTransformComponent`, `16 B` quantized dynamic state packet incl. sprocket phase/velocity & `IsDetracked` flags, M65-reflected `Replicated` metadata for sparse config fields, reliable attach/detach/breakoff delta RPCs, driver prediction/reconciliation) and add `vehicle` case to [`scripts/verify_runtime_export.py`](../../../scripts/verify_runtime_export.py) (DX12 + Vulkan + zero `VehicleRuntime` footprint in `empty`).
- [x] **M66-F1.2 (`C66-24`)** — Author the DIY Contraption Garage Showcase scene (loose-parts bench, 4x4 pickup, modular Tracked Tank / Half-Track, amphibious boat hull, stationary generator, live crafting script via `QueryPluginContract<VehicleAssemblyInterfaceV1>()`), verify Debug/Release builds (`-j 8`), pure-CPU CTest (`-L cpu -j 8`), `python scripts/check_architecture.py` (`0` violations), TU line-count audit (`<= 1,000`L/TU), and publish `docs/reviews/M66_VEHICLE_SCORECARD.md` and `docs/reviews/M66_CLOSURE_REPORT.md`.

---

## Verification Matrix

| Gate | Target / Command | Status |
| :--- | :--- | :---: |
| Assembly, Compound CoM/Inertia & Blueprint Core | `KiteM66VehicleAssemblyCoreTests` (Release `0.13s`, `-L cpu`) | `PASS` |
| 1D Powertrain DAG, Driveshaft Shear & Cross-Device Transplant | `KiteM66PowertrainGraphTests` (Release `0.22s`, `-L cpu`) | `PASS` |
| $N$-Wheel Suspension, Slope Stiction & Control/Resource Bus | `KiteM66SuspensionTireAndBusTests` (Release `0.08s`, `-L cpu`) | `PASS` |
| Tracked Vehicles, Mid-Span Climb, Detrack & 3D Shoe Instancing | `KiteM66TrackedVehicleTests` (Release `0.26s`, `-L cpu`) | `PASS` |
| In-Game DIY Build-Drive-Transplant Loop, Cooker & Linter (`D001`–`D005`) | `KiteM66CraftingCookerAndToolingTests` (Release `0.46s`), `KiteCooker vehicle-inspect` (`5/5` exit `0`) | `PASS` |
| `50`-Vehicle Simulation Benchmark | Release `0.049405 ms/step`, `allocs=0` (target `<= 1.0 ms/step`) | `PASS` |
| Ecosystem Couplings, M63 `16 B` Net Sync & Shipping Export | `KiteM66EcosystemAndNetTests` (Release `0.08s` / Debug `0.09s`), `verify_runtime_export.py --cases vehicle empty --configuration Release` (`596.67s`, DX12 + Vulkan) | `PASS` |
| Architecture & TU Hygiene Audit | `check_architecture.py` (`1700` files, `41` CMake, `0` violations), `audit_editor_ui_colors.py` (`0` violations), `44/44` M66 TUs `<= 666` lines | `PASS` |
| Interactive Garage Studio & In-Game Crafting Walkthrough | Live `"kite.vehicle/GarageStudioPanel"`, `"kite.vehicle/SocketEditMode"` & DIY Sandbox Play test in `KiteEditor` | `NOT RUN` |
