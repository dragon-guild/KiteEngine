# Milestone 67 — Aerodynamics, Fixed-Wing & Rotary-Wing Flight Systems Closure Report

- **Milestone:** M67 (`Phase 96.0`–`96.4`) — Aerodynamics, Fixed-Wing & Rotary-Wing Flight Systems (`Plugins/Vehicle` v2.5)
- **Status:** **Completed & Verified (`20/20` checkpoints — Waves 1–5)** — interactive `KiteEditor` Airfield & Wind-Tunnel GUI walkthrough **`NOT RUN`**
- **Date:** 2026-12-25
- **Branch:** `feat/m67-aerodynamics-flight` (worktree `D:\WorkSpace\SkiesStudio\KiteEngine-m65-m67`, branched from M66 `d6d5c907`, local commits, not pushed)
- **Scorecard:** [`M67_AERODYNAMICS_SCORECARD.md`](M67_AERODYNAMICS_SCORECARD.md)
- **Plan / Architecture:** [`PLAN.md`](../milestones/MILESTONE_67_AERODYNAMICS_AND_FLIGHT_SYSTEMS/PLAN.md) · [`ARCHITECTURE.md`](../milestones/MILESTONE_67_AERODYNAMICS_AND_FLIGHT_SYSTEMS/ARCHITECTURE.md)

## Delivered Capabilities (Waves 1–5)

1. **Wave 1 — `AirfoilProfile` (`KTDC AFOL`), ISA Atmosphere & Fixed-Wing Strip Solver (`Phase 96.0`, `4/4`)**
   - Added `AssetType::AirfoilProfile` / `AssetKind::AirfoilProfile` (`AssetTypes.hpp`, `AssetDSL.hpp/.cpp`), `AirfoilProfile.hpp/.cpp` (`KTDC AFOL` / `POLR` 360° lookup codec + Prandtl–Glauert compressibility & Mach drag divergence), and 5 canonical presets (`NACA_0012`, `NACA_2412`, `Clark_Y`, `Delta_Supersonic`, `Rotor_NACA_23012`) under `Plugins/Vehicle/Content/Airfoils/`.
   - Implemented ISA atmospheric density/speed-of-sound evaluation, batched `SDK::EnvironmentService::BatchSampleWind` relative airflow sampling, and schema-reflected `AeroWingModule`, `ControlSurfaceModule`, and `LandingGearModule` (`VehicleAeroTypes.hpp`, `VehicleAeroWing.hpp/.cpp`) with 2–8 spanwise strips, Wieselsberger Ground Effect, Propwash slipstream, quarter-chord CoP force application, and `BreakImpulseThreshold` $G$-load wing rip.
   - Verified by `KiteM67FixedWingAerodynamicsTests` (Release `0.09s`).

2. **Wave 2 — Rotary-Wing BEMT, Swashplate, Freewheeling Clutch & Autorotation (`Phase 96.1`, `4/4`)**
   - Added `PowertrainNodeKind::FreewheelingClutch` one-way sprag overrun coupling (`VehiclePowertrainSolver.hpp/.cpp`, `kite.vehicle/FreewheelingClutch`) and Newtonian hub anti-torque reaction (`ComputeRotorAntiTorqueReactionNm`).
   - Implemented `RotorDiskModule` (`VehicleRotorTypes.hpp`, `VehicleRotorBEMT.hpp/.cpp`) with azimuthal×radial BEMT, swashplate collective/cyclic mixing, Glauert induced inflow (stabilized with `vhRef`), ETL, VRS, retreating blade stall, ground cushion, coning/flapping, engine-cut autorotation, and `< 250 RPM` 3D blade <-> blurred disk proxy crossfade via `ProceduralGeometryService::UpsertInstancedBatch`.
   - Verified by `KiteM67RotaryWingBEMTTests` (Release `0.06s`).

3. **Wave 3 — Variable-Pitch Propellers, Jet Turbines & Flight Control Computer (`Phase 96.2`, `4/4`)**
   - Implemented `AeroPropellerModule` (fixed-pitch, constant-speed governor, feather, reverse beta), `JetTurbineModule` (spool lag, afterburner, ISA/Mach lapse, fuel draw, thrust-vectoring gimbal), and `FlightControlComputer` (`RawMechanical`, `RateDampingSAS`, `AttitudeAndHoverHold`, CoM-aware $N$-rotor mixer, and M22 `AeroFidelityTier` LOD) in `VehiclePropulsionTypes.hpp`, `VehicleJetAndFCS.hpp/.cpp`.
   - Verified by `KiteM67PropulsionAndFCSTests` — Release `50`-aircraft benchmark: **`0.0173075 ms/step`, `allocs=0`** (`<= 1.0 ms/step` target).

4. **Wave 4 — Wind-Tunnel Studio UI, Cooker, CLI & `AssetLinter` (`D006`–`D009`) (`Phase 96.3`, `4/4`)**
   - Extended `kVehicleAssemblyInterfaceV1` (`WorldPluginContracts.hpp`) additively with POD `VehicleAeroTelemetryV1` and `GetVehicleAeroTelemetry` (zero edits to `ScriptableEntity.hpp`, preserving `SDK::Version == 1` and `KITE_SCRIPT_ABI_VERSION == 5`).
   - Added the **Aerodynamics & CoM/CoL Balance** section, wind-tunnel airspeed slider, and default-off `ShowAerodynamicsVectors` toggle (`std::uint8_t = 0u`) in `Plugins/Vehicle/Editor/src/VehiclePluginEditor.cpp` (`audit_editor_ui_colors.py`: `0` unexplained literals).
   - Extended `VehicleCooker` (`KTDC AFOL` inside `KTPK` v2), `CookGraphBuilder.cpp`, `ProjectCooker.cpp`, `AssetLinter_Vehicle.cpp` (`D006`–`D009`), and `Tools/KiteCooker/src/VehicleCli.cpp` (`InspectAirfoil` + aero fields on `vehicle-inspect`).
   - Verified by `KiteM67AeroToolingAndCookerTests` (Release `0.35s`) and `KiteM66CraftingCookerAndToolingTests` (Release `0.32s`).

5. **Wave 5 — Downwash Couplings, Seaplane Floats, M63 `16 B` Flight Sync & Airfield Showcase (`Phase 96.4`, `4/4`)**
   - Extended `VehicleEcosystemCoupling.hpp/.cpp` with rotor downwash radial M45 `FoliageBendStampPOD` flattening / M48 water-wake couplings, flight audio/VFX parameter synthesis, and `LandingGearModule` seaplane float buoyancy + step-planing drag.
   - Extended `VehicleNetReplication.hpp/.cpp` with exact `16 B` `VehicleFlightStatePacket16B` pack/unpack (control surfaces, swashplate collective/cyclic, rotor RPM, jet spool, and sheared flags), verified by `KiteM67FlightEcosystemAndNetTests` (Debug `0.07s`, Release `0.08s`).
   - Authored showcase assets (`TaildraggerPlane.kiteasset`, `SeaplaneFloat.kiteasset`, `UtilityHelicopter.kiteasset`, `QuadcopterVTOL.kiteasset`, `AirfieldFlightShowcase.kitescene` with safe UUID base `13000000000000000xxx`), passed `10/10` Release `KiteCooker vehicle-inspect`, `12/12` Release CPU CTests (`0.50s` real), `verify_runtime_export.py --cases vehicle empty --configuration Release` (`676.84s`, DX12 + Vulkan PASS, zero `VehicleRuntime`/`VehicleAeroWing`/`VehicleRotorBEMT`/`VehicleJetAndFCS` leakage in `empty-link.map`), `check_architecture.py` (`1711` files, `41` CMake files), and `35/35` M67-owned/focused TUs `<= 827L`.

## Checkpoint Commit Ledger (`12` Commits, `20/20` Checkpoints)

| Commit | Checkpoints | Summary |
| :---: | :--- | :--- |
| `3c1aea3b` | `M67-A0.1` | Add `AirfoilProfile` asset kind, `KTDC AFOL` 360° polar codec, and 5 canonical presets |
| `426f74cc` | `M67-A0.2`, `M67-A1.1` | Add ISA atmosphere, batched wind sampling, and fixed-wing strip solver |
| `1cdeb759` | `M67-A1.2` | Add `KiteM67FixedWingAerodynamicsTests` and fix right-handed incidence sign |
| `d726799d` | `M67-B0.1` | Add `FreewheelingClutch` sprag overrun node and hub anti-torque reaction |
| `924fc5ab` | `M67-B0.2`, `M67-B1.1` | Add `RotorDiskModule` azimuthal BEMT, swashplate, VRS/ETL/autorotation, and blurred disk proxy |
| `9ca6c26a` | `M67-B1.2` | Add `KiteM67RotaryWingBEMTTests` and stabilize Glauert hover inflow |
| `4a459a97` | `M67-C0.1`, `M67-C0.2`, `M67-C1.1` | Add `AeroPropellerModule`, `JetTurbineModule`, and CoM-aware `FlightControlComputer` |
| `0be6bb6c` | `M67-C1.2` | Add `KiteM67PropulsionAndFCSTests` and `50`-aircraft benchmark |
| `c831e8ac` | `M67-D0.1`, `M67-D0.2` | Expose aero CoM/CoL telemetry on `kVehicleAssemblyInterfaceV1` and add `GarageStudioPanel` aero tab |
| `041f5d52` | `M67-D1.1`, `M67-D1.2` | Add `KTDC AFOL` cooker, `AssetLinter` `D006`–`D009`, aero `vehicle-inspect`, and tooling tests |
| `83987b53` | `M67-E0.1`, `M67-E0.2`, `M67-E1.1` | Add downwash/audio/VFX couplings, seaplane float planing, 16-byte flight replication, and tests |
| *(this commit)* | `M67-E1.2` | Add Airfield flight showcase, verify Release exports, and publish M67 scorecard and closure report |

## Notable Fixes Surfaced During Development

1. **Right-handed incidence sign (`1cdeb759`):** Fixed `incHalf = -0.5f * wing.IncidenceDeg * kDegToRad` in `VehicleAeroWing.cpp` so positive incidence pitches the `+Z` leading edge nose UP in KiteEngine's right-handed coordinate frame.
2. **Glauert hover inflow oscillation (`9ca6c26a`):** Replaced `prevVi` with `vhRef` in the Glauert hover inflow denominator inside `VehicleRotorBEMT.cpp` to eliminate numerical oscillation during hover and autorotation.
3. **Transient `sccache` socket reset during Release build:** Initial Release build hit `os error 10054` around target `130/462`; immediate retry completed cleanly (`340/340` remaining targets, `exit=0`, `519.52s`).
4. **Shared cooker files noted in TU line-count audit:** All `35/35` M67-authored/focused files stay `<= 827L` (max new M67 TU `AirfoilProfile.cpp` at `451L`); pre-existing shared `CookGraphBuilder.cpp` (`3384L`) and `ProjectCooker.cpp` (`3131L`) only received minimal `AssetKind::AirfoilProfile` wiring.

## Honest `NOT RUN` Ledger

- **Interactive Airfield & Wind-Tunnel GUI Walkthrough:** Live manual inspection of the `"kite.vehicle/GarageStudioPanel"` Aerodynamics & CoM/CoL Balance tab, `ShowAerodynamicsVectors` overlay, and interactive autorotation flight test in `KiteEditor` was **`NOT RUN`** (requires an interactive desktop session).
- All local commits remain on `feat/m67-aerodynamics-flight` and have **not** been pushed.
