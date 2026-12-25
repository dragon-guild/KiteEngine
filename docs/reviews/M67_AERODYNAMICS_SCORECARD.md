# Milestone 67 — Aerodynamics, Fixed-Wing & Rotary-Wing Flight Systems Scorecard

- **Status:** Completed & Verified (`20/20` checkpoints — Waves 1–5; interactive `KiteEditor` Airfield & Wind-Tunnel GUI walkthrough `NOT RUN`)
- **Date:** 2026-12-25
- **Branch:** `feat/m67-aerodynamics-flight` (worktree `D:\WorkSpace\SkiesStudio\KiteEngine-m65-m67`, branched from M66 `d6d5c907`, local commits, not pushed)
- **Plan / Architecture:** [`PLAN.md`](../milestones/MILESTONE_67_AERODYNAMICS_AND_FLIGHT_SYSTEMS/PLAN.md) · [`ARCHITECTURE.md`](../milestones/MILESTONE_67_AERODYNAMICS_AND_FLIGHT_SYSTEMS/ARCHITECTURE.md)
- **Closure Report:** [`M67_CLOSURE_REPORT.md`](M67_CLOSURE_REPORT.md)

## Verification Summary (Directly Observed)

| Gate | Configuration / Command | Result | Observed Evidence |
| :--- | :--- | :---: | :--- |
| Full Release Build (`M67` + `M66` + `M65` contract test + tools + Editor + Runtime) | `cmake --build build --config Release --target KiteEngine KitePluginServices KiteCooker KiteEditor KiteRuntime KiteM67FixedWingAerodynamicsTests KiteM67RotaryWingBEMTTests KiteM67PropulsionAndFCSTests KiteM67AeroToolingAndCookerTests KiteM67FlightEcosystemAndNetTests KiteM66VehicleAssemblyCoreTests KiteM66PowertrainGraphTests KiteM66SuspensionTireAndBusTests KiteM66TrackedVehicleTests KiteM66CraftingCookerAndToolingTests KiteM66EcosystemAndNetTests KiteM65ScriptContractAndTemplateTests -j 8` | **PASS** | `340/340` remaining targets linked cleanly on retry after transient `sccache` `os error 10054` (`exit=0`, `519.52s`) |
| Release CPU CTest Suite (`M67` + `M66` + `M65` contract regression) | `ctest --test-dir build -C Release -R "^(KiteM67.*\|KiteM66.*\|KiteM65ScriptContractAndTemplateTests)$" --output-on-failure -j 8` | **PASS** | `12/12` passed (`0.50s` real / `2.09 sec*proc`): `KiteM67FixedWingAerodynamicsTests` `0.09s`, `KiteM67RotaryWingBEMTTests` `0.06s`, `KiteM67PropulsionAndFCSTests` `0.08s`, `KiteM67AeroToolingAndCookerTests` `0.35s`, `KiteM67FlightEcosystemAndNetTests` `0.08s`, `KiteM66VehicleAssemblyCoreTests` `0.20s`, `KiteM66PowertrainGraphTests` `0.12s`, `KiteM66SuspensionTireAndBusTests` `0.05s`, `KiteM66TrackedVehicleTests` `0.15s`, `KiteM66CraftingCookerAndToolingTests` `0.32s`, `KiteM66EcosystemAndNetTests` `0.18s`, `KiteM65ScriptContractAndTemplateTests` `0.41s` |
| `50`-Aircraft Aero Benchmark (Release) | `ctest --test-dir build -C Release -R "^KiteM67PropulsionAndFCSTests$" --output-on-failure -V` | **PASS** | `[BENCH] 50-aircraft aero step (120 frames): 0.0173075 ms/step, allocs=0` (`0.02s` test / `0.04s` real; target `<= 1.0 ms/step`, `0` steady-state heap allocs) |
| Debug Ecosystem & Flight Netcode Tests | `ctest --test-dir build -C Debug -R "^(KiteM67FlightEcosystemAndNetTests\|KiteM66EcosystemAndNetTests)$" --output-on-failure -j 8 -V` | **PASS** | `2/2` passed (`0.16s` real): `KiteM66EcosystemAndNetTests` `0.09s`, `KiteM67FlightEcosystemAndNetTests` `0.07s` |
| `KiteCooker vehicle-inspect` (Release) | `build\Tools\KiteCooker\Release\KiteCooker.exe vehicle-inspect <asset>` on 5 airfoils + 4 aircraft blueprints + 1 airfield scene | **PASS** | All `10/10` exited `0` (`FAIL=0`): `Clark_Y` (`27` polars, stall `17.00 deg`, `MachCrit 0.65`), `Delta_Supersonic` (`27`, `22.00 deg`, `0.92`), `NACA_0012` (`27`, `15.00 deg`, `0.72`), `NACA_2412` (`27`, `16.00 deg`, `0.70`), `Rotor_NACA_23012` (`27`, `15.50 deg`, `0.78`), `TaildraggerPlane` (`12` parts, `1284.00 kg`, CoM `[0.00, 1.37, 0.28]`, `WingArea=17.00 m2`, `StaticMargin=0.29`, `Vs=28.40 m/s`), `SeaplaneFloat` (`11` parts, `1547.00 kg`, CoM `[0.00, 1.51, 0.32]`, `WingArea=19.80 m2`, `StaticMargin=0.32`, `Vs=28.88 m/s`), `UtilityHelicopter` (`9` parts, `2690.00 kg`, CoM `[0.01, 1.67, -0.06]`, `DiskLoad=28.48 kg/m2`), `QuadcopterVTOL` (`13` parts, `30.90 kg`, CoM `[0.00, 0.58, 0.00]`, `DiskLoad=8.13 kg/m2`), `AirfieldFlightShowcase.kitescene` (`4` `VehicleAssembly`, `38` `ModularPart`, `7` `PowerSource`, `5` `LandingGearModule`, `4` `AeroWingModule`, `2` `AeroPropellerModule`, `3` `ControlSurfaceModule`, `4` `ResourceTank`, `1` `ControlSeat`, `1` `FreewheelingClutch`, `6` `RotorDiskModule`, `1` `FlightControlComputer`) |
| Static Shipping Exports (`vehicle`, `empty`) | `python scripts/verify_runtime_export.py build/Editor/Release/KiteEditor.exe --output build/Verification/m67_runtime_export --cases vehicle empty --configuration Release` | **PASS** | `676.84s` (`exit=0`): `Selected static Runtime exports and detached native startup: PASS` — both `vehicle` and `empty` passed `*-export 0`, `*-packaged-preflight 0`, `*-imports 0`, `*-dx12 0`, `*-vulkan 0`, `*-missing-package 1`. Linker map check confirmed `VehicleRuntime`, `VehicleAeroWing`, `VehicleRotorBEMT`, and `VehicleJetAndFCS` are `True` in `vehicle-link.map` and `False` in `empty-link.map` (zero leakage). |
| Architecture Boundary Check | `python scripts/check_architecture.py` | **PASS** | `Files scanned: 1711; CMake files: 41; KITE_ARCH_CHECK PASS` (`26.31s` post-showcase content generation) |
| Editor UI Color Audit | `python scripts/audit_editor_ui_colors.py` | **PASS** | `[PASS] Editor UI color audit: 0 unexplained literals (13 allowlisted domain/gizmo files, 170 documented hits)` (`1.22s`) |
| Interactive Airfield & Wind-Tunnel GUI Walkthrough | Live `"kite.vehicle/GarageStudioPanel"` Aero tab, `ShowAerodynamicsVectors`, & autorotation flight test in `KiteEditor` | **`NOT RUN`** | Requires an interactive desktop session |

## M67 Translation Unit Line-Count Audit (`<= 1,000` Physical Lines Target)

| File | Physical Lines | Status |
| :--- | ---: | :---: |
| `Engine/Asset/src/AssetDSL.cpp` | 827 | PASS |
| `Plugins/Vehicle/Runtime/src/VehiclePowertrainRuntime.cpp` | 637 | PASS |
| `Engine/PluginSDK/include/Kite/Contracts/WorldPluginContracts.hpp` | 557 | PASS |
| `Plugins/Vehicle/Runtime/src/VehicleContraptionBuilder.cpp` | 531 | PASS |
| `Plugins/Vehicle/Editor/src/VehiclePluginEditor.cpp` | 507 | PASS |
| `Plugins/Vehicle/Runtime/src/VehiclePowertrainSolver.cpp` | 478 | PASS |
| `Engine/Asset/src/AirfoilProfile.cpp` | 451 | PASS |
| `Plugins/Vehicle/Runtime/src/VehicleAeroWing.cpp` | 442 | PASS |
| `Plugins/Vehicle/Runtime/src/VehicleJetAndFCS.cpp` | 394 | PASS |
| `Plugins/Vehicle/Runtime/src/VehicleRotorBEMT.cpp` | 377 | PASS |
| `Engine/Cooker/src/AssetLinter_Vehicle.cpp` | 321 | PASS |
| `Tests/src/Test_M67AeroToolingAndCooker.cpp` | 283 | PASS |
| `Plugins/Vehicle/Runtime/src/VehicleEcosystemCoupling.cpp` | 232 | PASS |
| `Tests/src/Test_M67FixedWingAerodynamics.cpp` | 230 | PASS |
| `Tests/src/Test_M67RotaryWingBEMT.cpp` | 203 | PASS |
| `Tests/src/Test_M67PropulsionAndFCS.cpp` | 202 | PASS |
| `Engine/Asset/include/Kite/AssetTypes.hpp` | 196 | PASS |
| `Engine/Cooker/src/VehicleCooker.cpp` | 189 | PASS |
| `Tools/KiteCooker/src/VehicleCli.cpp` | 187 | PASS |
| `Plugins/Vehicle/Runtime/src/VehicleNetReplication.cpp` | 176 | PASS |
| `Tests/src/Test_M67FlightEcosystemAndNet.cpp` | 142 | PASS |
| *(14 additional headers/sources: `VehiclePowertrainSolver.hpp`, `VehiclePowertrainTypes.hpp`, `AssetDSL.hpp`, `VehicleEcosystemCoupling.hpp`, `VehicleNetReplication.hpp`, `VehiclePropulsionTypes.hpp`, `VehicleAeroTypes.hpp`, `VehiclePluginRuntime.cpp`, `AirfoilProfile.hpp`, `VehicleJetAndFCS.hpp`, `VehicleAeroWing.hpp`, `VehicleRotorBEMT.hpp`, `VehicleRotorTypes.hpp`, `VehicleCooker.hpp`)* | `68`–`181` | PASS |

All **35/35** M67-authored/focused `.hpp`/`.cpp` files are `<= 1,000` physical lines (max `AssetDSL.cpp` `827L`; max M67-owned TU `VehiclePowertrainRuntime.cpp` `637L`; max new M67 TU `AirfoilProfile.cpp` `451L`). Only two pre-existing shared cooker files that received small `AssetKind::AirfoilProfile` wiring exceed `1,000` lines: `Engine/Cooker/src/CookGraphBuilder.cpp` (`3384L`) and `Engine/Cooker/src/ProjectCooker.cpp` (`3131L`).
