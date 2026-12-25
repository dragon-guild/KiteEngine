# Milestone 67 — Aerodynamics, Fixed-Wing & Rotary-Wing Flight Systems Plan

- **Status:** Completed & Verified (`20/20` checkpoints — `Phase 96.0`–`96.4`, `5` Release Waves / `10` Batches `M67-A0`..`M67-E1` / `20` Atomic Checkpoints `M67-A0.1`..`M67-E1.2`; interactive `KiteEditor` Airfield & Wind-Tunnel GUI walkthrough `NOT RUN`).
- **Scorecard / Closure:** [`M67_AERODYNAMICS_SCORECARD.md`](../../reviews/M67_AERODYNAMICS_SCORECARD.md) · [`M67_CLOSURE_REPORT.md`](../../reviews/M67_CLOSURE_REPORT.md).
- **Prerequisites:** **Milestone 65** ([`Plugin Architecture 2.0`](../MILESTONE_65_PLUGIN_ARCHITECTURE_2_0/PLAN.md)) and **Milestone 66** ([`Modular Vehicle & Contraption System`](../MILESTONE_66_MODULAR_VEHICLE_AND_CONTRAPTION_SYSTEM/PLAN.md)) — extends `Plugins/Vehicle` (`v2.5`) reusing `VehicleAssembly`, `PowertrainSolver`, `ComponentSchemaDescPOD`, `ComponentTypeHandle`, and `QueryPluginContract<T>()`.
- **Scope Split:**
  - **Waves 1–4 (`M67-A0.1`..`M67-D1.2`, `16` checkpoints):** `AirfoilProfile` (`KTDC AFOL`) 360° polars & ISA atmosphere, fixed-wing spanwise strip solver (`AeroWingModule`, `ControlSurfaceModule`, `LandingGearModule`), rotary-wing BEMT/swashplate/freewheeling autorotation (`RotorDiskModule`, `FreewheelingClutch`, blurred disk proxy), propulsion & FCS (`AeroPropellerModule`, `JetTurbineModule`, `FlightControlComputer`), Garage Studio Aero tab + `ShowAerodynamicsVectors`, `VehicleCooker`, and `AssetLinter` `D006`–`D009`.
  - **Wave 5 (`M67-E0.1`..`M67-E1.2`, `4` checkpoints — `Phase 96.4`):** Downwash M45 grass / M48 water wake / M39 dust & wingtip VFX, M61 blade-slap/Doppler/turbine audio, seaplane water takeoff/landing, M63 `16 B` flight state replication, `verify_runtime_export.py --cases vehicle empty`, and Airfield + Helipad + Lagoon Showcase & closure.
- **Architecture Specification:** [`ARCHITECTURE.md`](ARCHITECTURE.md).
- **Watchdog Governance:** Wrap every multi-second build/test/cooker command with `python scripts/run_with_watchdog.py --inactivity-timeout 120 -- ...`; use `-j 8` for builds and pure-CPU CTest (`-L cpu -j 8`), and `-j 1` for GPU tests (`-L gpu -j 1`).

---

## Wave 1 — `AirfoilProfile` (`KTDC AFOL`), ISA Atmosphere & Fixed-Wing Strip Solver (`M67-A0.1`..`M67-A1.2`, Phase `96.0`)

- [x] **M67-A0.1 (`C67-01`)** — Add `AssetType::AirfoilProfile` ([`AssetTypes.hpp`](../../../Engine/Asset/include/Kite/AssetTypes.hpp)) and `AssetKind::AirfoilProfile` ([`AssetDSL.hpp`](../../../Engine/Asset/include/Kite/AssetDSL.hpp)), `Kite::BlockText` text codec, `KTDC AFOL` binary codec (`POLR` 360° $(C_L, C_D, C_M)$ lookup table), and 5 canonical presets (`NACA_0012`, `NACA_2412`, `Clark_Y`, `Delta_Supersonic`, `Rotor_NACA_23012`).
- [x] **M67-A0.2 (`C67-02`)** — Implement ISA atmospheric density $\rho(h)$ / speed-of-sound $a(h)$ solver (aligned with M46 altitude) and zero-alloc batched `SDK::EnvironmentService::BatchSampleWind` relative-airflow evaluation inside `Plugins/Vehicle`.
- [x] **M67-A1.1 (`C67-03`)** — Implement schema-reflected `kite.vehicle/AeroWingModule`, `kite.vehicle/ControlSurfaceModule` (`Aileron`, `Elevator`, `Rudder`, `Flap`, `Spoiler`, `Elevon`/`V-Tail`), and `kite.vehicle/LandingGearModule` in `VehicleAeroWing.cpp` with spanwise strip forces at quarter-chord CoP, finite-span induced drag, Ground Effect, Propwash slipstream, and `BreakImpulseThreshold` $G$-load wing rip.
- [x] **M67-A1.2 (`C67-04`)** — Add `KiteM67FixedWingAerodynamicsTests` (`-L cpu`) verifying 360° polar continuity, glide ratio $L/D$, static pitch stability (`CoL` behind `CoM`), Ground Effect drag reduction, asymmetric stall/flat-spin emergence, and mid-flight wing-rip connected-component detachment.

## Wave 2 — Rotary-Wing BEMT, Swashplate, Freewheeling Clutch & Autorotation (`M67-B0.1`..`M67-B1.2`, Phase `96.1`)

- [x] **M67-B0.1 (`C67-05`)** — Implement schema-reflected `kite.vehicle/FreewheelingClutch` (one-way sprag overrun node in M66 `PowertrainSolver`) and Newtonian equal-and-opposite hub anti-torque reaction applied to the `VehicleAssembly` body.
- [x] **M67-B0.2 (`C67-06`)** — Implement `kite.vehicle/RotorDiskModule` in `VehicleRotorBEMT.cpp` (`MainRotor`, `TailRotor`, `Coaxial`, `Tiltrotor`, `Multirotor`): `8`–`12` azimuth $\times$ `4` radial BEMT sampling, `Swashplate` collective/cyclic mixing, Glauert induced inflow $v_i$, tip-path-plane flapping/coning, ETL, retreating blade stall, VRS, and ground cushion.
- [x] **M67-B1.1 (`C67-07`)** — Implement articulated 3D blade coning/flapping <-> tilted motion-blurred rotor disk proxy crossfade (`< 250 RPM` transition) submitted via `SDK::ProceduralGeometryService`.
- [x] **M67-B1.2 (`C67-08`)** — Add `KiteM67RotaryWingBEMTTests` (`-L cpu`) verifying hover power vs disk loading, tail-rotor/driveshaft shear-off yaw spin, ETL forward climb lift gain, VRS sink-rate drop, and a full engine-cut **Autorotation** descent and flare landing.

## Wave 3 — Variable-Pitch Propellers, Jet Turbines & Flight Control Computer (`M67-C0.1`..`M67-C1.2`, Phase `96.2`)

- [x] **M67-C0.1 (`C67-09`)** — Implement schema-reflected `kite.vehicle/AeroPropellerModule` in `VehicleJetAndFCS.cpp`: fixed-pitch and constant-speed governor variable-pitch propellers (with feathering and reverse beta pitch) coupled directly to M66 `PowertrainSolver`.
- [x] **M67-C0.2 (`C67-10`)** — Implement schema-reflected `kite.vehicle/JetTurbineModule`: spool-lag turbojet/turbofan/afterburner thrust, ISA altitude/Mach lapse, `ResourceTank` fuel draw, and optional thrust-vectoring gimbal.
- [x] **M67-C1.1 (`C67-11`)** — Implement schema-reflected `kite.vehicle/FlightControlComputer` (`RawMechanical`, `RateDampingSAS`, `AttitudeAndHoverHold`, and automatic CoM-aware $N$-rotor quadcopter/VTOL mixer) feeding control-bus surfaces, swashplates, and throttles.
- [x] **M67-C1.2 (`C67-12`)** — Add `KiteM67PropulsionAndFCSTests` (`-L cpu`) verifying constant-speed prop governing, jet spool/altitude lapse, quadcopter CoM-shifted hover stability, and a `50`-aircraft Release benchmark (`<= 1.0 ms/step`, `0` steady-state heap allocs).

## Wave 4 — Wind-Tunnel Studio UI, Cooker, CLI & `AssetLinter` (`D006`–`D009`) (`M67-D0.1`..`M67-D1.2`, Phase `96.3`)

- [x] **M67-D0.1 (`C67-13`)** — Extend `kVehicleAssemblyInterfaceV1` ([`WorldPluginContracts.hpp`](../../../Engine/PluginSDK/include/Kite/Contracts/WorldPluginContracts.hpp)) with live `CoL`, static pitch margin, wing/disk loading, and trim/SAS telemetry accessible from `KiteScripts.dll` via M65 `QueryPluginContract<T>()`.
- [x] **M67-D0.2 (`C67-14`)** — Add the **Aerodynamics & CoM/CoL Balance** tab to `"kite.vehicle/GarageStudioPanel"` (static-margin indicator, 360° Polar $L/D$ preview, wind-tunnel airspeed slider) and default-off M24 debug overlay `ShowAerodynamicsVectors` (Lift/Drag arrows, `CoM`/`CoL` markers, stall tint, rotor inflow/coning cone).
- [x] **M67-D1.1 (`C67-15`)** — Extend `VehicleCooker` (`KTDC AFOL` inside `KTPK` v2), implement `AssetLinter` rules `D006`–`D009`, and extend `KiteCooker vehicle-inspect` with wing area, static pitch margin, estimated stall speed $V_s$, and rotor disk loading output.
- [x] **M67-D1.2 (`C67-16`)** — Add `KiteM67AeroToolingAndCookerTests` (`-L cpu`) verifying `CoM`/`CoL` calculation parity, `D006`–`D009` diagnostics, `vehicle-inspect` aero report, strict VFS `KTDC AFOL` loading, and `audit_editor_ui_colors.py` (`0` violations).

## Wave 5 — Downwash Couplings, M63 Flight Replication & Airfield Showcase (`M67-E0.1`..`M67-E1.2`, Phase `96.4`)

- [x] **M67-E0.1 (`C67-17`)** — Wire rotor downwash radial M45 `FoliageBendStampPOD` grass flattening, M48 `WaterWakeMap` depressions & spray, M39 dust vortex rings / wingtip trails / high-G vapor / afterburners, and M61 `SoundCue` blade-vortex slap, Doppler flyby, stall horn, and turbine whine.
- [x] **M67-E0.2 (`C67-18`)** — Wire `LandingGearModule` seaplane pontoons/floats to M48 hydrodynamic buoyancy and step-planing drag for smooth water takeoff and landing transitions.
- [x] **M67-E1.1 (`C67-19`)** — Extend M63 compact `16 B` vehicle replication with quantized control surfaces, swashplate collective/cyclic, rotor RPM, jet spool, and sheared wing/tail flags; verify `scripts/verify_runtime_export.py --cases vehicle empty` (DX12 + Vulkan).
- [x] **M67-E1.2 (`C67-20`)** — Author the Airfield, Helipad & Coastal Lagoon Flight Showcase (hangar crafting bench, taildragger prop plane, seaplane, single-rotor helicopter w/ engine-cut autorotation test, 4-motor quadcopter), verify Debug/Release builds (`-j 8`), pure-CPU CTest (`-L cpu -j 8`), `python scripts/check_architecture.py` (`0` violations), TU line-count audit (`<= 1,000`L/TU), and publish `docs/reviews/M67_AERODYNAMICS_SCORECARD.md` and `docs/reviews/M67_CLOSURE_REPORT.md`.

---

## Verification Matrix

| Gate | Target / Command | Status |
| :--- | :--- | :---: |
| `AirfoilProfile`, ISA Density & Fixed-Wing Strip Solver | `KiteM67FixedWingAerodynamicsTests` (Debug & Release, `-L cpu`) | **PASS** (Release `0.09s`) |
| Rotary-Wing BEMT, Tail-Loss Spin & Autorotation | `KiteM67RotaryWingBEMTTests` (Debug & Release, `-L cpu`) | **PASS** (Release `0.06s`) |
| Propellers, Jets, FCS/Multirotor & `50`-Aircraft Perf | `KiteM67PropulsionAndFCSTests` (`<= 1.0 ms/step`, `0` steady-state allocs) | **PASS** (`0.0173075 ms/step`, `allocs=0`) |
| Wind-Tunnel UI, `KTDC AFOL` Cooker & `D006`–`D009` Lint | `KiteM67AeroToolingAndCookerTests`, `KiteCooker vehicle-inspect`, `KiteCooker lint` | **PASS** (Release `0.35s`, `10/10` inspect) |
| Downwash, Seaplane, M63 `16 B` Sync & Shipping Export | `verify_runtime_export.py --cases vehicle empty` (DX12 + Vulkan) | **PASS** (`676.84s`, zero leakage) |
| Architecture & TU Hygiene Audit | `python scripts/check_architecture.py` (`0` violations), `audit_editor_ui_colors.py` (`0` violations), all TUs `<= 1,000`L | **PASS** (`1711` files, `0` color hits, `35/35` M67 TUs `<= 827L`) |
| Interactive Airfield & Wind-Tunnel Walkthrough | Live `"kite.vehicle/GarageStudioPanel"` Aero tab, `ShowAerodynamicsVectors` & Autorotation flight test in `KiteEditor` | **`NOT RUN`** |
