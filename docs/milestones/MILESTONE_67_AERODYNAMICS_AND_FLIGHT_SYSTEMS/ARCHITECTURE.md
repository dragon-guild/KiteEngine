# Milestone 67 — Aerodynamics, Fixed-Wing & Rotary-Wing Flight Systems Architecture

- **Milestone:** `M67` (`Phase 96.0`–`96.4`)
- **Status:** Planned (`0/20` checkpoints — `5` Release Waves / `10` Batches `M67-A0`..`M67-E1` / `20` Atomic Checkpoints `M67-A0.1`..`M67-E1.2`, covering `20` Canonical Requirements `C67-01`..`C67-20`; **Waves 1–4 Core 360-Degree Airfoil Polars, Fixed-Wing Strip Solver, Rotary-Wing BEMT/Swashplate/Autorotation, Propulsion & FCS/Editor Tooling**, **Wave 5 Downwash/VFX/Audio/Net Couplings & Airfield Showcase**).
- **Plan:** [`PLAN.md`](PLAN.md)
- **Prerequisites:**
  - `M32` / `M62` (`WindField`, `SDK::EnvironmentServiceId = 6` `BatchSampleWind` in [`Environment.hpp`](../../../Engine/PluginSDK/include/Kite/SDK/Environment.hpp), weather storms and turbulence)
  - `M35` / `M45` (`SDK::ProceduralGeometryServiceId = 7` procedural rotor-disk proxies and `FoliageBendStampPOD` in [`ProceduralGeometry.hpp`](../../../Engine/PluginSDK/include/Kite/SDK/ProceduralGeometry.hpp))
  - `M39` (GPU VFX wingtip vortices, high-G vapor, afterburner plumes, and rotor downwash dust rings)
  - `M46` (`PhysicalAtmosphere` altitude reference)
  - `M48` (`Plugins/Water` seaplane float buoyancy/planing and rotor downwash `WaterWakeMap` stamps)
  - `M61` (`SoundCue` Doppler flyby, blade-vortex slap, stall horn, and turbine whine)
  - `M63` (`Engine/Network` compact flight state replication)
  - `M65` ([`Plugin Architecture 2.0`](../MILESTONE_65_PLUGIN_ARCHITECTURE_2_0/ARCHITECTURE.md) — `ComponentSchemaDescPOD`, `O(1)` `ComponentTypeHandle`, topological `FixedControls` DAG, `ScriptableEntity::QueryPluginContract<T>`)
  - `M66` ([`Modular Vehicle, Mechanical Powertrain & In-Game Contraption System`](../MILESTONE_66_MODULAR_VEHICLE_AND_CONTRAPTION_SYSTEM/ARCHITECTURE.md) — `Plugins/Vehicle` v2.0 `VehicleAssembly` dynamic compound CoM/inertia, 1D sub-stepped `PowertrainSolver`, `ContraptionBuilder`, `AssetKind::VehicleBlueprint` `KTDC VBLP`)

---

## 1. Motivation, Physical Design Principles & System Data Flow

Point-force arcade flight models apply a single synthesized Lift/Drag vector at an aircraft's origin. That breaks immediately in a modular contraption builder: shifting cargo or engines does not move pitch stability, losing one wing tip or tail stabilizer produces no natural roll/yaw imbalance, flat spins must be faked, and engine-out helicopter autorotation cannot emerge from inertia and airflow.

**Milestone 67** extends **`Plugins/Vehicle` to v2.5** (isolated in `VehicleAeroWing.cpp`, `VehicleRotorBEMT.cpp`, and `VehicleJetAndFCS.cpp`, each `<= 1,000`L/TU) with **Discrete Strip Theory (Fixed-Wing)** and **Blade Element Momentum Theory — BEMT (Rotary-Wing)**. Keeping flight modules inside `Plugins/Vehicle` lets players reuse M66's exact `VehicleAssembly` CoM/inertia, 1D `PowertrainSolver`, `ResourceTank`, `ContraptionBuilder`, and `VehicleBlueprint` (`KTDC VBLP`) with zero cross-DLL overhead — enabling seaplanes, flying cars, hovercraft, autogyros, and transplanting a car engine directly onto a bush-plane propeller or rotor hub.

```mermaid
flowchart TD
    AFOL["AssetKind::AirfoilProfile (.kiteasset / KTDC AFOL)"] --> FLT["Plugins/Vehicle v2.5 Flight Modules"]
    M66["M66 VehicleAssembly + 1D PowertrainSolver"] --> FLT
    FLT --> WNG["AeroWingModule & ControlSurfaceModule (Spanwise Strip Solver)"]
    FLT --> ROT["RotorDiskModule & FreewheelingClutch (Swashplate + Azimuthal BEMT)"]
    FLT --> PRP["AeroPropellerModule / JetTurbineModule / FlightControlComputer (SAS & Multirotor Mixer)"]
    ENV["SDK::EnvironmentService (6) BatchSampleWind + ISA Density"] --> WNG
    ENV --> ROT
    WNG -->|"AddForceAtPosition (CoP)"| PHY["SDK::PhysicsService (4) v2"]
    ROT -->|"AddForceAtPosition + Anti-Torque"| PHY
    PRP -->|"Thrust / Torque"| PHY
    ROT <-->|"Motion-Blurred Rotor Disk Proxy"| PGS["SDK::ProceduralGeometryService (7)"]
    FLT -. "Wave 5" .-> ECO["M45 Grass Downwash / M48 Water Wake / M39 Wingtip & Dust VFX / M61 Blade-Slap Audio / M63 16B Flight Sync"]
```

### Hard Architecture Constraints
1. **`100%` SDK-Native Plugin (`Level4_Plugins`):** Zero `<Jolt/...>`, `<entt/...>`, `<imgui.h>`, or private `Engine/*` header includes in `Plugins/Vehicle` (`python scripts/check_architecture.py` `0` violations).
2. **ABI & SDK Stability + M65 Reuse:** Preserves `SDK::Version == 1` and `KITE_SCRIPT_ABI_VERSION == 5`. All fixed-layout flight components declare M65 `ComponentSchemaDescPOD` tables, resolve sibling modules via cached `O(1)` `ComponentTypeHandle`s, tick after `Plugins/Weather` and `Plugins/Water` via topological `FixedControls` ordering, and expose aero/flight telemetry to `KiteScripts.dll` strictly through `QueryPluginContract<VehicleAssemblyInterfaceV1>()` (zero `ScriptableEntity.hpp` bloat).
3. **Zero Steady-State Heap Allocations:** Batched wind sampling, strip evaluation, azimuthal BEMT loops, jet thrust calculation, and PID FCS mixing allocate `0` bytes during `Phase::FixedControls`.
4. **Newtonian Force & Reaction Coupling:** Every aerodynamic element applies `AddForceAtPosition` at its local quarter-chord Center of Pressure (CoP) against M66's dynamic CoM; rotor hubs apply equal-and-opposite shaft reaction torque onto the fuselage.
5. **TU Modularity & Default-Off Overlays:** All `.cpp` translation units stay `<= 1,000` lines, and all aerodynamic vector/flow overlays default to `false`.

---

## 2. Core Subsystems & Data Contracts

### 2.1 `AssetKind::AirfoilProfile` (`.kiteasset` -> `KTDC AFOL`), ISA Atmosphere & Local Wind Sampling
Add `AssetType::AirfoilProfile` ([`AssetTypes.hpp`](../../../Engine/Asset/include/Kite/AssetTypes.hpp)) and `AssetKind::AirfoilProfile` ([`AssetDSL.hpp`](../../../Engine/Asset/include/Kite/AssetDSL.hpp)):

- **Text-First Schema & Binary Cook:** Human- and AI-editable `Kite::BlockText` DSL compiled to `KTDC AFOL` binary chunks containing a `POLR` 360-degree $(C_L, C_D, C_M)$ lookup table over $\alpha \in [-180^\circ, +180^\circ]$, critical stall angle $\alpha_{\text{crit}}$, flap derivatives $\partial C_L / \partial \delta$, and Prandtl–Glauert / transonic Mach drag-divergence parameters.
- **5 Canonical Airfoil Presets:** `NACA_0012` (symmetric aerobatic/tail), `NACA_2412` (general aviation wing), `Clark_Y` (high-lift trainer/bush plane), `Delta_Supersonic` (low-aspect fast jet), and `Rotor_NACA_23012` (helicopter rotor blade).
- **ISA Atmosphere & Batched Relative Airflow:** Evaluates International Standard Atmosphere density $\rho(h) = \rho_0 (1 - 2.2558 \times 10^{-5} h)^{4.2559}$ and speed of sound $a(h)$ aligned with M46 altitude, and batches strip/blade world positions through `SDK::EnvironmentService::BatchSampleWind`:

$$\mathbf{v}_{\text{air},k} = \left(\mathbf{v}_{\text{CoM}} + \boldsymbol{\omega} \times \mathbf{r}_k\right) - \mathbf{v}_{\text{wind}}(\mathbf{x}_k)$$

  The rotational lever term $\boldsymbol{\omega} \times \mathbf{r}_k$ naturally produces pitch, roll, and yaw aerodynamic damping with zero synthetic damping hacks.

### 2.2 Fixed-Wing Spanwise Strip Solver, Control Surfaces, Ground Effect & $G$-Load Rip (`VehicleAeroWing.cpp`)
- **`kite.vehicle/AeroWingModule` & `kite.vehicle/ControlSurfaceModule`:** Subdivides each wing, horizontal stabilizer, vertical fin, or canard into `2`–`8` spanwise strips. Each strip computes local angle of attack $\alpha_k$, finite-span induced drag $C_{Di} = C_L^2 / (\pi e \cdot \text{AR})$, lift $L_k$, drag $D_k$, and pitching moment $M_k$ applied at its quarter-chord CoP. Supports `Aileron`, `Elevator`, `Rudder`, `Flap`, `Spoiler/Airbrake`, and `Elevon`/`V-Tail` mixing from the M66 `ControlSeat` bus.
- **Ground Effect, Propwash & Structural $G$-Rip:** Attenuates induced drag when $h_{\text{agl}} < b$ above terrain or M48 water; adds axial slipstream velocity (`propwash`) from upstream propellers onto downstream tail surfaces for low-speed taxi/takeoff authority; shears off overloaded wing panels cleanly via M66's connected-component split when bending impulse/force exceeds `BreakImpulseThreshold` (producing authentic asymmetric spin departure).
- **`kite.vehicle/LandingGearModule`:** Supports retractable wheeled gear (reusing M66 suspension/brakes), helicopter landing skids, and seaplane pontoons/floats (coupling with M48 hydrodynamic buoyancy and step-planing drag).

### 2.3 Rotary-Wing BEMT Solver, Swashplate, Freewheeling Clutch & Autorotation (`VehicleRotorBEMT.cpp`)
- **`kite.vehicle/FreewheelingClutch`:** One-way sprag clutch node inside M66's 1D `PowertrainSolver` that transmits engine torque when $\omega_{\text{drive}} \ge \omega_{\text{rotor}}$ and overruns freely during engine failure so rotor rotational inertia $I_{\text{rotor}}$ sustains unpowered **Autorotation**.
- **`kite.vehicle/RotorDiskModule` (Main Rotor, Tail Rotor, Coaxial, Tiltrotor & Multirotor):**
  - Samples `Swashplate` blade pitch across `8`–`12` azimuth sectors $\psi_m \times 4$ radial stations $r_j$:

$$\theta(\psi_m, r_j) = \theta_{\text{coll}} + \theta_{\text{twist}}(r_j) + \theta_{\text{pitch}}\sin\psi_m + \theta_{\text{roll}}\cos\psi_m$$

  - Solves Glauert induced inflow $v_i$ and first-order tip-path-plane flapping and coning angles — naturally producing **Effective Translational Lift (ETL)**, **Retreating Blade Stall**, **Vortex Ring State (VRS)** during rapid vertical descent into own downwash, **Ground Effect Cushion** ($h_{\text{agl}} < 1.5 D$), Newtonian **hull anti-torque reaction** (triggering realistic yaw spin if the tail rotor or tail driveshaft shears off), and full engine-off **Autorotation** flare landings.
  - **3D Coning Blades <-> Motion-Blurred Rotor Disk Transition:** Crossfades articulated 3D blade meshes (with live coning and flapping) below `250 RPM` into a tilted procedural motion-blurred rotor disk proxy (`SDK::ProceduralGeometryService`) at operating RPM.

### 2.4 Variable-Pitch Propellers, Jet Turbines & Flight Control Computer (`VehicleJetAndFCS.cpp`)
- **`kite.vehicle/AeroPropellerModule`:** Shaft-driven fixed-pitch and constant-speed governor variable-pitch propellers (with feathering and reverse beta pitch) connected directly to M66 `PowertrainSolver`.
- **`kite.vehicle/JetTurbineModule`:** Spool-lag turbojet, turbofan, and afterburner propulsion with ISA altitude/Mach thrust lapse, `ResourceTank` fuel burn, and optional thrust-vectoring gimbal control.
- **`kite.vehicle/FlightControlComputer`:** Optional modular Fly-By-Wire / PID Stability Augmentation System supporting `RawMechanical`, `RateDampingSAS`, `AttitudeAndHoverHold`, and an automatic CoM-aware **$N$-Rotor Multirotor / Quadcopter / VTOL Mixer** that balances arbitrary DIY rotor layouts.
- **Toggleable Aero Fidelity & M22 `SDK::SimulationTier` Auto-LOD:** Aircraft scale from full multi-strip wings and `8–12`-azimuth BEMT (`SimulationTier::Full`) down to lumped single-chord / `4`-sector rotor disk approximations (`Near`) or simplified force/sleep (`Far`/`Dormant` or `PhysicsSimulationProfile::ArcadeFast`), preventing background CPU bottlenecks.

---

## 3. In-Game Aero Crafting, Wind-Tunnel Studio UI, Cooker, CLI & `AssetLinter` (`D006`–`D009`)

- **`kVehicleAssemblyInterfaceV1` Extension (`WorldPluginContracts.hpp`):** Adds live aerodynamic Center of Lift (`CoL`), static pitch margin ($\text{SM} = (z_{\text{CoL}} - z_{\text{CoM}}) / \bar{c}$), wing loading ($\text{kg/m}^2$), rotor disk loading, and active trim/SAS mode telemetry — consumed from `KiteScripts.dll` via M65 `QueryPluginContract<T>()`.
- **Editor Garage Studio Aerodynamics Tab & Overlay:** Extends `"kite.vehicle/GarageStudioPanel"` with an **Aerodynamics & CoM/CoL Balance** tab (live `CoM` vs `CoL` static-margin gauge, 360° Polar $L/D$ preview, and simulated airspeed wind-tunnel slider) plus default-off M24 debug overlay `ShowAerodynamicsVectors` (per-strip Lift/Drag arrows, `CoM`/`CoL` markers, stall tint, and rotor inflow/coning cone).
- **`VehicleCooker` & Headless CLI:** Cooks `AirfoilProfile` `.kiteasset` into `KTDC AFOL` chunks inside `KTPK` v2 packages; extends `KiteCooker vehicle-inspect` to print total wing area, static pitch margin, estimated stall speed $V_s$, and rotor disk loading.
- **`AssetLinter` Rules (`D006`–`D009`):** *(Continues M66's `D001`–`D005` Drivetrain/Vehicle namespace.)*
  - `D006` *(Error)*: `AeroWingModule` or `RotorDiskModule` referencing a missing/invalid `AirfoilProfile`, non-monotonic/non-finite polar table, or non-positive chord/span/radius.
  - `D007` *(Error)*: `RotorDiskModule` / `AeroPropellerModule` with zero blade count, non-positive rotational inertia, or unlinked `FreewheelingClutch` / shaft port on a powered rotor configuration.
  - `D008` *(Warning)*: Fixed-wing assembly with negative static pitch margin (`CoL` ahead of `CoM`) without an active `FlightControlComputer`, or single-rotor helicopter missing an anti-torque countermeasure (`TailRotor` / `Coaxial`).
  - `D009` *(Warning)*: Unbalanced control-surface layout missing pitch/roll/yaw authority or excessive wing/disk loading warning exceeding canonical stall/hover thresholds.

---

## 4. Wave 5 Ecosystem Couplings, M63 Flight Replication & Airfield/Lagoon Showcase

- **Downwash, Wake, VFX & Audio Couplings:** Rotor downwash emits radial M45 `FoliageBendStampPOD` grass flattening, M48 `WaterWakeMap` depressions & spray plumes, and M39 ring dust vortices; fixed-wing aircraft emit M39 wingtip contrails/vortices, high-G vapor cones, and afterburner plumes. M61 `SoundCue` adds blade-vortex slap scaled by tip Mach/inflow, stall-warning horn, turbine spool whine, and Doppler flyby shifts.
- **M63 Compact Flight Replication (`16 B`):** Extends M63 vehicle replication with quantized control-surface deflection, swashplate collective/cyclic angles, rotor RPM, jet spool fraction, and sheared wing/tail flags while keeping the single `AssemblyRoot` `NetworkTransformComponent`.
- **Airfield, Helipad & Coastal Lagoon Showcase:** Playable workshop showcase featuring a hangar crafting bench, a taildragger propeller plane, an amphibious seaplane (water takeoff/landing), a single-rotor + tail-rotor helicopter (with 1-key engine-cut **Autorotation** test), and a 4-motor quadcopter driven by `FlightControlComputer`.
