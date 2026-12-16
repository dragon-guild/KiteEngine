# Milestone 55 — Animation Architecture 3.0 Scorecard

- **Date:** `2026-12-16`
- **Milestone:** Phase `84` (`M55`, Waves 0–4, `20/20` checkpoints `M55-A0.1`..`M55-E1.2`)
- **Commit Window:** `193aefa0` .. `747320d8` + closure (`M55-E1.2`)

---

## 1. 500-Actor Crowd Benchmark (`Release`, 30 Frames)

Measured via:
```powershell
python scripts/run_with_watchdog.py --inactivity-timeout 120 -- .\build\Tests\Release\KiteM55ClosureAndShowcaseTests.exe --actors 500 --frames 30
```

| Workload (`500` Actors × `30` Frames, `Release`) | Budget Target | Measured Result | Margin vs. Budget | Status |
|---|---|---|---|---|
| **M38 Legacy Baseline** (`StateMachine` + `LBS` Skinning) | `<= 1.25 ms/frame` | **`0.61415 ms/frame`** | `2.03x` under budget | **PASS** |
| **Active M55 Full Stack** (`BlendSpace1D SyncGroup` + `EvaluateSlot` w/ 167 active Montages + `InvokeLinkedLayer` + `ExecuteRigGraph` + `MotionWarpTargetComponent`) | `< 2.00 ms/frame` | **`0.631223 ms/frame`** | `3.17x` under budget (`+0.0171 ms` overhead vs legacy) | **PASS** |

*(Historical Wave 3 reference for `KiteM38RuntimeRetargetAndMotionMatchTests` in Release: `1.19549 ms/frame` across 500 actors w/ IK + Springs + Warping.)*

---

## 2. Automated Verification Matrix (`Debug` & `Release`)

All multi-second builds and test suites executed under `python scripts/run_with_watchdog.py --inactivity-timeout 120 -- ...`:

### 2.1 CPU Animation Suites (`9/9` Debug, `9/9` Release)

Command:
`ctest --test-dir build -C <Config> -L cpu -j 8 -R "^(KiteM38|KiteM55).*Tests$" --output-on-failure`

| CTest Suite | Labels | Debug Time | Release Time | Result |
|---|---|---|---|---|
| `KiteM38MorphTargetsTests` | `m38;animation;morph;cpu` | `0.10 s` | `0.08 s` | **PASS** |
| `KiteM38ProceduralIKAndSpringsTests` | `m38;animation;ik;spring;cpu` | `0.24 s` | `0.09 s` | **PASS** |
| `KiteM38DQSAndLocomotionWarpingTests` | `m38;animation;dqs;warping;cpu` | `0.18 s` | `0.08 s` | **PASS** |
| `KiteM38RuntimeRetargetAndMotionMatchTests` (`--actors 500 --frames 30`) | `m38;animation;retarget;motionmatch;cpu` | `5.78 s` | `0.71 s` | **PASS** |
| `KiteM55ComposablePoseVMTests` | `m55;animation;posevm;cpu` | `0.44 s` | `0.05 s` | **PASS** |
| `KiteM55SyncAndMotionWarpTests` | `m55;animation;sync;motionwarp;cpu` | `0.19 s` | `0.05 s` | **PASS** |
| `KiteM55MontageAndNotifyStateTests` | `m55;animation;montage;notifystate;cpu` | `0.22 s` | `0.07 s` | **PASS** |
| `KiteM55LinkedLayersAndRigVMTests` | `m55;animation;linkedlayer;rigvm;cpu` | `0.18 s` | `0.11 s` | **PASS** |
| `KiteM55ClosureAndShowcaseTests` (`A005`–`A008`, `KTDC MNTG/RIGG`, `EditorUI`, `Island_Map` Showcase, 60-actor sanity) | `m55;animation;cooker;linter;showcase;cpu` | `2.92 s` | `0.61 s` | **PASS** |
| **Total (`9/9` Suites)** | — | **`5.80 s` wall** (`10.25 s` proc) | **`0.76 s` wall** (`1.85 s` proc) | **100% PASS (`0` failed)** |

### 2.2 GPU Animation Regression (`2/2` Release, Sequential `-j 1`)

Command:
`ctest --test-dir build -C Release -L gpu -j 1 -R "^(KiteM38MorphTargetsTests_GPU|KiteM38DQSAndLocomotionWarpingTests_GPU)$" --output-on-failure`

| GPU CTest Suite | Release Time | Result |
|---|---|---|
| `KiteM38MorphTargetsTests_GPU` | `10.99 s` | **PASS** |
| `KiteM38DQSAndLocomotionWarpingTests_GPU` | `8.11 s` | **PASS** |
| **Total (`2/2` Suites)** | **`19.13 s` wall** | **100% PASS (`0` failed)** |

### 2.3 Showcase, Architecture & Tooling Gates

- **Humanoid Showcase (`TestIslandMapHumanoidShowcase`):** Verified loading [`Samples/Sandbox/Content/scenes/Island_Map.kitescene`](../../Samples/Sandbox/Content/scenes/Island_Map.kitescene), ticking a humanoid M55 actor through `60` fixed physics ticks (`60 Hz`), `NotifyState` (`HitboxActive`: strictly **`Begin=1 Tick=19 End=1`**), `MotionWarpTarget` convergence (`atWarpEndZ = 2.43056 m` toward target `2.5 m`), zero-alloc `LinkLayerProgram`/`UnlinkLayerProgram`, `RigGraphVM` (`TwistDistribute` + `CorrectivePoseDriver`), and finite 12-bone skinning matrices.
- **Strict VFS & `AssetLinter` `A005`–`A008`:** Verified `ProjectCooker` Strict VFS packaging of `KTDC MNTG` and `KTDC RIGG` binaries plus `A005`–`A008` negative and clean project diagnostics.
- **Architecture Check:** `python scripts/check_architecture.py --root .` -> **`Files scanned: 1418; CMake files: 37; KITE_ARCH_CHECK PASS`** (`0` violations; `Engine/Animation` remains decoupled from `RHI`, `Scene`, and `Jolt/`).
- **Script Toolchain Check:** `python -m py_compile scripts/verify_runtime_export.py` -> **PASS**.

---

## 3. Explicitly `NOT RUN` Items

- **Interactive Desktop `KiteEditor` GUI Walkthrough:** Visual mouse/keyboard inspection of `AnimationStudioPanel` Montage/RigGraph views in a live desktop window is **`NOT RUN`**.
- **Full `scripts/verify_runtime_export.py --cases animation` Shipping Export Execution:** Syntax check (`py_compile`) passed and `ProjectCooker`/`KTPK` Strict VFS animation packaging passed in `TestProjectCookerMntgAndRiggStrictVFS`, whereas invoking full standalone Shipping `KiteEditor --export` via `verify_runtime_export.py --cases animation` is **`NOT RUN`**.
- **Second-Vendor / Non-Primary GPUs (AMD / Intel):** Hardware testing on non-primary GPUs is **`NOT RUN`**.
