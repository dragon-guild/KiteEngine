# KiteEngine Animation Architecture & Usage Guide

> **Status:** Active Baseline (Post-M57 Animation 2.0 / Control Rig / Motion Matching / Motion Warping / Linked Layers / `.animbin` sidecars)
> **Scope:** Asset DSL (`.kiteasset` + `.animbin`/`.skelgeom`), FSM & Pose Graph, Linked Anim Layers, Montages & Slots, Motion Matching (`PoseSearchDatabase`), Motion Warping, Procedural IK/Warping/Sockets, ECS components, tick ordering, and C++/`ScriptableEntity` APIs.
> **Audience:** Human developers/designers and AI agents working in KiteEngine (read Section 1 and Section 2 first to minimize codebase scanning).
> **Import & Sidecar CLI:** See [`ANIMATION_IMPORT_GUIDE.md`](ANIMATION_IMPORT_GUIDE.md) for `KiteCooker import-animation`, `.animbin` (`anim-inspect` / `anim-unpack` / `anim-pack`), and `.skelgeom` (`skel-inspect`).

---

## 1. AI Fast Path (Non-Negotiable Invariants)

If you are an AI agent authoring animation assets, configuring ECS rigs, or writing gameplay animation scripts, follow these rules before scanning `Engine/Animation/` or `Engine/Scene/`:

1. **Read this guide first** before grepping `Engine/Animation/` headers; use Section 2's lookup table to jump directly to exact files when you need implementation details.
2. **Never import rigged characters with `import-model`.** Static mesh import strips bones and skin weights. Always use `KiteCooker import-animation` (see [`ANIMATION_IMPORT_GUIDE.md`](ANIMATION_IMPORT_GUIDE.md)).
3. **`AnimationClip` splits metadata from keyframes:**
   - `<Clip>.kiteasset` (lean text): `id`, `name`, `skeletonRef`, `signature`, `channelDataRef`, `duration`, `frameRate`, `Event`, `SyncMarker`, `MotionWarpWindow`, `RootMotion`, `FloatCurve` — **edit directly as text**.
   - `<Clip>.animbin` (`KABN` v1 lossless float32 + optional LZ4): raw bone keyframes — inspect/patch with `KiteCooker anim-inspect` / `anim-unpack --bones` / `anim-pack --patch`.
4. **`CompatibilitySignature` (`signature`) must match across a rig family.** `SkeletalMesh`, `AnimationClip`, `AnimatorController`, `AnimationMontage`, `PoseSearchDatabase`, and linked layer sub-controllers must share the same `Skeleton` signature (computed via `SkeletonDefinition::ComputeSignature(skel->GetBones())`).
5. **Keep FSM, Pose Graph, Layers, and Actions distinct:**
   - **FSM (`SubStateMachine` / `State` / `Transition`)** picks clips, blendspaces, or `MotionMatching` and outputs the base pose.
   - **Pose Graph (`PoseGraphNode` + `PoseGraphLink`)** is a left-to-right dataflow pipeline executed by `PoseVMExecutor` (e.g., `StateMachine -> SaveCachedPose -> InvokeLinkedLayer -> EvaluateSlot -> ApplyFootIK -> OutputPose`). Every wire carries a full-body pose in the same frame.
   - **`Layer` blocks** (`mode: "Override"` or `"Additive"`, e.g., `AimOffset`, `JumpRecoveryAdditive`) and **`Action` one-shots** run inside the controller's layer stack.
6. **Linked Anim Layers (`InvokeLinkedLayer`) are hot-swapped in C++.** The base controller's Pose Graph declares a slot (`targetRef: "<SlotName>"`, `cacheName: "<InterfaceName>"`). At runtime, scripts call `ScriptableEntity::LinkAnimLayer(slotName, subProgram, blendSeconds)` / `UnlinkAnimLayer(...)`. Sub-controllers must declare `implementsInterface: "<InterfaceName>"` and match `RigSignature`. Parameters (`Float`/`Int`/`Bool`/`Trigger`) are forwarded automatically from parent to linked sub-state, and swaps apply Quintic Inertialization (`SwapInertializer`).
7. **Montages (`EvaluateSlot`) vs. `Action` (`PlayAction`):**
   - Use **`AnimationMontage` + `EvaluateSlot` + `ScriptableEntity::MontagePlay(...)`** for combat/upper-body/sectioned actions with `NotifyState` windows and `MotionWarpWindow`s.
   - Use **`Action` + `AnimatorComponent::PlayAction(name)`** for lightweight controller-scoped one-shots (e.g., `JumpRecovery`).
8. **Respect the fixed-tick phase order:** `OnFixedUpdate` -> `ExecutePhysicsPhase` -> `ExecuteAnimationVFXPhase` -> `OnLateUpdate` -> Render (see Section 5). Snap Turn-in-Place root rotations and read post-IK bone positions inside `OnLateUpdate`, calling `NotifyTransformDiscontinuity()` on atomic yaw snaps to prevent 1-frame flicker and TAA ghosting.
9. **Coordinate & bone-scale convention (UE5 FBX):** For characters whose root node (`FBX_Node_0`) applies `scale: [0.01, 0.01, 0.01]` and Z-up → Y-up rotation, `AnimatorInstance->GetGlobalMatrices()[boneIdx][3]` is already in **character-local Y-up meters**. Convert to world space with `tc.GetTransform() * glm::vec4(boneLocal, 1.0f)`.
10. **Physics & mutation guards:** `CharacterControllerComponent` and `RigidBody3D` are mutually exclusive on the same entity (the physics bridge skips rigid-body creation when `CharacterControllerComponent` exists). Never call `CreateEntity` / `AddComponent` inside `OnFixedUpdate` (iteration scope forbids mutations — pre-allocate pools in `OnCreate()` or use `SceneCommandBuffer`).
11. **Always validate edited animation assets** with `KiteCooker lint --project <path.kiteproj>` (`A001`–`A004`).

---

## 2. Module Topology & Authoritative Source Index

| Layer / Role | File Path | Key Symbols / Responsibility |
| :--- | :--- | :--- |
| **Skeleton & Mesh** | [`Engine/Animation/include/Kite/Skeleton.hpp`](../../Engine/Animation/include/Kite/Skeleton.hpp), [`SkeletalMesh.hpp`](../../Engine/Animation/include/Kite/SkeletalMesh.hpp) | `Skeleton`, `SkeletonDefinition::ComputeSignature`, `FindBoneIndex`, `SkeletalMesh` |
| **Clip & Root Motion** | [`Engine/Animation/include/Kite/AnimationClip.hpp`](../../Engine/Animation/include/Kite/AnimationClip.hpp) | `AnimationClip`, `RootMotionConfig`, `MotionWarpWindowDefinition`, `AnimationFloatCurve` |
| **Controller DSL Types** | [`Engine/Animation/include/Kite/AnimationDefinition.hpp`](../../Engine/Animation/include/Kite/AnimationDefinition.hpp) | `AnimationNodeType`, `ConditionOperator`, `TransitionBlendMode`, `ParameterDefinition`, `StateDefinition`, `PoseGraphNodeDefinition` |
| **Montages** | [`Engine/Animation/include/Kite/AnimationMontage.hpp`](../../Engine/Animation/include/Kite/AnimationMontage.hpp) | `AnimationMontageDefinition`, `MontageSectionDefinition`, `AnimationNotifyStateDefinition`, `CompiledMontage` |
| **Motion Matching** | [`Engine/Animation/include/Kite/PoseSearchDatabase.hpp`](../../Engine/Animation/include/Kite/PoseSearchDatabase.hpp) | `PoseSearchDatabase`, `PoseSearchDatabaseDefinition`, `PoseSearchQuery` (27-D), `PoseSearchResult` |
| **Motion / Loco Warping** | [`Engine/Animation/include/Kite/MotionWarping.hpp`](../../Engine/Animation/include/Kite/MotionWarping.hpp), [`LocomotionWarping.hpp`](../../Engine/Animation/include/Kite/LocomotionWarping.hpp) | `MotionWarpSolver`, `MotionWarpTarget`, `LocomotionWarpingConfig` |
| **Distance Matching** | [`Engine/Animation/include/Kite/DistanceMatching.hpp`](../../Engine/Animation/include/Kite/DistanceMatching.hpp) | `DistanceMatching::ComputeStoppingDistance` |
| **IK & Spring Bones** | [`Engine/Animation/include/Kite/AnimationIK.hpp`](../../Engine/Animation/include/Kite/AnimationIK.hpp), [`SpringBoneSolver.hpp`](../../Engine/Animation/include/Kite/SpringBoneSolver.hpp) | `TwoBoneIKChainConfig`, `FootIKConfig`, `LookAtIKConfig`, `HandIKChainConfig`, `ChainIKConfig`, `SpringBoneConfig` |
| **Control Rig** | [`Engine/Animation/include/Kite/RigGraph.hpp`](../../Engine/Animation/include/Kite/RigGraph.hpp) | `RigGraphDefinition`, `RigGraphProgram`, `RigControlStateBuffer` |
| **Compiled VM & Runtime** | [`Engine/Animation/include/Kite/CompiledControllerProgram.hpp`](../../Engine/Animation/include/Kite/CompiledControllerProgram.hpp), [`Animator.hpp`](../../Engine/Animation/include/Kite/Animator.hpp) | `CompiledPoseOpKind`, `CompiledControllerProgram`, `AnimatorInstanceState`, `Animator` |
| **Resource Loaders** | [`Engine/Animation/include/Kite/AnimationResources.hpp`](../../Engine/Animation/include/Kite/AnimationResources.hpp) | `LoadAnimationClipResource`, `LoadCompiledControllerProgram`, `LoadAnimationMontageResource`, `LoadPoseSearchDatabaseResource` |
| **DSL Codecs** | [`Engine/Animation/src/AnimationAssetCodec.cpp`](../../Engine/Animation/src/AnimationAssetCodec.cpp), [`PoseSearchAssetCodec.cpp`](../../Engine/Animation/src/PoseSearchAssetCodec.cpp), [`AnimationMontage.cpp`](../../Engine/Animation/src/AnimationMontage.cpp) | Text `.kiteasset` serialization/deserialization for Clip, Controller, PoseSearchDatabase, Montage |
| **Compiler & PoseVM** | [`Engine/Animation/src/ControllerCompiler.cpp`](../../Engine/Animation/src/ControllerCompiler.cpp), [`PoseVMExecutor.cpp`](../../Engine/Animation/src/PoseVMExecutor.cpp), [`ActionLayerRuntime.cpp`](../../Engine/Animation/src/ActionLayerRuntime.cpp) | Pose Graph compilation, PoseVM execution, Linked Layers, Montages, NotifyStates, Inertialization |
| **ECS Components** | [`Engine/Scene/include/Kite/AnimationComponents.hpp`](../../Engine/Scene/include/Kite/AnimationComponents.hpp), [`RagdollComponent.hpp`](../../Engine/Scene/include/Kite/RagdollComponent.hpp) | `SkeletalMeshComponent`, `AnimatorComponent`, `CharacterControllerComponent`, `BoneSocketComponent`, IK/Warping/Event components |
| **ECS Codecs** | [`Engine/Scene/src/SceneComponentCodecs.cpp`](../../Engine/Scene/src/SceneComponentCodecs.cpp), [`SceneAnimationComponentCodecs.cpp`](../../Engine/Scene/src/SceneAnimationComponentCodecs.cpp) | YAML serialization for all animation ECS components |
| **Scripting Bridge** | [`Engine/Scene/include/Kite/ScriptableEntity.hpp`](../../Engine/Scene/include/Kite/ScriptableEntity.hpp), [`Engine/Scene/src/ScriptableEntity.cpp`](../../Engine/Scene/src/ScriptableEntity.cpp) | `MontagePlay`/`Stop`/`JumpToSection`/`SetNextSection`, `LinkAnimLayer`/`UnlinkAnimLayer`/`IsAnimLayerLinked`, `NotifyTransformDiscontinuity` |
| **Scene Tick Phases** | [`Engine/Scene/src/Scene.cpp`](../../Engine/Scene/src/Scene.cpp) | `ExecuteFixedControlsPhase`, `ExecutePhysicsPhase`, `ExecuteAnimationVFXPhase`, `OnLateUpdate` |
| **Reference Sample** | [`Samples/LyraAniGym/Content/characters/Lyra_Manny/Lyra_Manny_Controller.kiteasset`](../../Samples/LyraAniGym/Content/characters/Lyra_Manny/Lyra_Manny_Controller.kiteasset), [`LyraControlScript.cpp`](../../Samples/LyraAniGym/Source/LyraControlScript.cpp) | Full TPS controller with Linked Layers, Montages, AimOffset, FootIK, Turn-in-Place, bone-driven footsteps |

---

## 3. Text Asset DSL Formats (`.kiteasset` Quick Reference)

All animation assets use KiteEngine's brace-block AssetDSL text format. Paths inside `skeletonRef`, `clipRef`, `motionRef`, `clip`, and `ref` are relative to the project's `Content/` (`AssetDirectory`).

### 3.1 `AnimationClip` Metadata (`.kiteasset` + sibling `.animbin`)

Edit metadata blocks directly; bone keyframes live in `channelDataRef`:

```text
AnimationClip {
    id: "clip-vault-low"
    name: "Vault_Low"
    skeletonRef: "characters/Hero/Hero_Skeleton.kiteasset"
    signature: "<hex-signature>"
    channelDataRef: "characters/Hero/clips/Vault_Low.animbin"
    duration: 1.10
    frameRate: 30

    Event {
        id: "ev-hand-plant"
        name: "HandPlant"
        time: 0.32
        stringParam: "Right"
        floatParam: 1.0
        intParam: 0
        jointRef: "hand_r"
    }

    SyncMarker {
        id: "sm-left-plant"
        name: "LeftFootDown"
        time: 0.45
    }

    MotionWarpWindow {
        id: "mw-ledge"
        windowName: "LedgeAlign"
        warpTargetName: "LedgeFront"
        startTime: 0.10
        endTime: 0.42
        warpTranslation: true
        warpRotation: true
        warpVertical: true
        maxTranslationSpeed: 8.0
        maxYawRateRadians: 6.283185
        warpWeight: 1.0
    }

    RootMotion {
        mode: "Full"
        locomotionBone: "root"
        extractTranslationX: true
        extractTranslationY: false   # Optional: set true for 3D root-motion Jump/Fall/Land clips driven by CharacterController
        extractTranslationZ: true
        extractYaw: true
    }

    FloatCurve {
        id: "curve-dist"
        name: "Distance"
        interpolation: 1
        FloatKey { time: 0.0 val: 0.0 inTangent: [0,0,0,0] outTangent: [0,0,0,0] }
        FloatKey { time: 1.1 val: 2.4 inTangent: [0,0,0,0] outTangent: [0,0,0,0] }
    }
}
```

*(Optional `FloatKey` tangents default to zero. If inline `Channel { ... }` blocks exist alongside `channelDataRef`, inline blocks override matching bone names on load.)*

### 3.2 `AnimatorController`

```text
AnimatorController {
    id: "anim-hero-ctrl"
    name: "Hero_Controller"
    version: 1
    skeletonRef: "characters/Hero/Hero_Skeleton.kiteasset"
    signature: "<hex-signature>"
    entryStateId: "sub-locomotion"
    implementsInterface: "IWeaponLayer"   # Optional: required on linked sub-controllers

    Parameter {
        id: "param-speed"
        name: "Speed"
        type: "Float"                     # Float | Int | Bool | Trigger
        default: 0
        dampingSeconds: 0.06              # Optional smoothing for Float
    }

    SubStateMachine {
        id: "sub-locomotion"
        name: "Locomotion"
        parentSubMachineId: ""
        entryStateId: "st-idle"
        graphPosition: [80, 140]
    }

    State {
        id: "st-idle"
        name: "Idle"
        nodeType: "Clip"                  # Clip | BlendSpace1D | BlendSpace2D | MotionMatching
        motionRef: "characters/Hero/clips/Idle.kiteasset"  # Clip or PoseSearchDatabase path
        parentSubMachineId: "sub-locomotion"
        speedMultiplier: 1.0
        loop: true
        syncGroupName: ""                 # Optional sync group name
        syncRole: 0                       # 0=Leader/Follower enum index (0..2)
        blendParameterX: "StrafeSpeed"    # BlendSpace1D / 2D
        blendParameterY: "ForwardSpeed"   # BlendSpace2D
        distanceMatchMode: "None"         # None | ToTarget | AdvanceByDistance
        distanceMatchParameter: ""
        distanceMatchCurveName: "Distance"
        distanceMatchMinPlayRate: 0.25
        distanceMatchMaxPlayRate: 3.0
        graphPosition: [120, 120]

        BlendPoint { id: "bp-0" position: [0, 3.0] value: 3.0 clip: "characters/Hero/clips/Walk_F.kiteasset" }
    }

    Transition {
        id: "tr-idle-to-move"
        fromState: "st-idle"
        toState: "st-move"
        crossfadeSeconds: 0.18
        blendMode: "Inertialize"          # Crossfade | Inertialize
        hasExitTime: false
        exitPhase: 1.0
        priority: 0
        isAnyState: false
        canTransitionToSelf: false
        allowInterruption: false
        scopeSubMachineId: ""
        isFromExit: false

        Condition {
            parameter: "IsMoving"
            operator: "IsTrue"            # AlwaysTrue | Greater | Less | GreaterOrEqual | LessOrEqual | Equal | NotEqual | IsTrue | IsFalse | Triggered
            operandType: "Bool"           # Float | Int | Bool
            operand: true
        }
        # Optional OR groups: ConditionGroup { Condition { ... } }
    }

    AvatarMask {
        id: "mask-upper-body"
        name: "UpperBody"
        defaultIncluded: false
        MaskBone { bone: "spine_01" weight: 0.6 }
        MaskBone { bone: "spine_02" weight: 1.0 }
    }

    Layer {
        id: "layer-aim-offset"
        name: "AimOffset"
        mode: "Additive"                  # Override | Additive
        defaultWeight: 1.0
        weightParameter: "AimOffsetAlpha"
        maskId: "mask-upper-body"
        referencePoseClipRef: "characters/Hero/clips/Idle_AO_CC.kiteasset"
        blendParameterX: "AimYaw"
        blendParameterY: "AimPitch"
        speedMultiplier: 1.0
        loop: false
        emitGameplayEvents: false
        maxLOD: 255
        # BlendPoint children supported for 1D/2D additive/override layers
    }

    Action {
        id: "act-jump-recovery"
        name: "JumpRecovery"
        clipRef: "characters/Hero/clips/Jump_Recovery_Additive.kiteasset"
        layerId: "layer-jump-recovery"
        maskId: "mask-no-root"
        priority: 10
        fadeInSeconds: 0.08
        fadeOutSeconds: 0.18
        fadeMode: "Inertialize"           # Crossfade | Inertialize
        speedMultiplier: 1.0
        emitGameplayEvents: true
    }

    # Optional formal interface declaration for linked layer slots
    LayerInterface {
        id: "iface-weapon"
        interfaceName: "IWeaponLayer"
        Slot {
            id: "slot-weapon-loco"
            slotName: "WeaponLocomotion"
            interfaceName: "IWeaponLayer"
            maxLOD: 255
            expectedParamCount: 1
            expectedParam_0: "Speed"
        }
    }

    PoseGraphNode { id: "pg-sm" name: "StateMachine" nodeType: "StateMachine" graphPosition: [80, 180] }
    PoseGraphNode { id: "pg-out" name: "OutputPose" nodeType: "OutputPose" graphPosition: [360, 180] }
    PoseGraphLink { id: "lk-1" fromNodeId: "pg-sm" toNodeId: "pg-out" inputPin: "Input" }
}
```

### 3.3 `AnimationMontage`

```text
AnimationMontage {
    version: 1
    id: "mtg-pistol-fire"
    name: "PistolFire"
    skeletonRef: "characters/Lyra_Manny/Lyra_Manny_Skeleton.kiteasset"
    compatibilitySignature: "3c6607a14a3a6e44"
    clipRef: "characters/Lyra_Manny/clips/actions/MM_Pistol_Fire.kiteasset"
    slotName: "UpperBodySlot"
    blendInSeconds: 0.04
    blendOutSeconds: 0.12
    blendMode: "Inertialize"              # Crossfade | Inertialize
    playRate: 1.0
    priority: 5
    rootMotionDominance: false

    Section {
        id: "mtg-pistol-fire-sec-0"
        name: "Default"
        startTime: 0.0
        endTime: 0.666667
        nextSectionName: ""               # Optional chain target
        loop: false
        blendMode: "Inertialize"
        blendInSeconds: 0.04
    }

    NotifyState {
        id: "ns-combo"
        notifyName: "ComboWindow"
        startTime: 0.18
        endTime: 0.45
        stringParam: ""
        floatParam: 0.0
        intParam: 0
        branchingPoint: false
    }

    # MotionWarpWindow { ... } uses the same keys as AnimationClip
}
```

### 3.4 `PoseSearchDatabase` (M38 Motion Matching)

27-D KD-tree indexed database (`kPoseTrajectoryHorizons = { 0.3f, 0.6f, 1.0f }`), cooked to `KTDC POSE` / `PSDB`. Zero heap allocations in `Query()`.

```text
PoseSearchDatabase {
    version: 1
    id: "psdb-gasp-loco"
    name: "GASP_Locomotion"
    skeletonRef: "characters/UEFN_Mannequin/UEFN_Skeleton.kiteasset"
    compatibilitySignature: "<hex-signature>"
    sampleRate: 30.0
    pelvisBone: "pelvis"
    leftFootBone: "foot_l"
    rightFootBone: "foot_r"
    trajectoryWeight: 1.5
    poseWeight: 1.0
    velocityWeight: 0.75
    continuingPoseBias: -0.15
    inertializeDuration: 0.2

    Clip { ref: "characters/UEFN_Mannequin/clips/Dense_Walk_Loop.kiteasset" }
    Clip { ref: "characters/UEFN_Mannequin/clips/Dense_Run_Loop.kiteasset" }
}
```

---

## 4. Pose Graph (`PoseGraphNode`) Complete Reference

Compiled in [`Engine/Animation/src/ControllerCompiler.cpp`](../../Engine/Animation/src/ControllerCompiler.cpp). Optional `PoseGraphNode` keys: `targetRef`, `parameterName`, `cacheName`, `blendTimeSeconds`, `maxLOD`, `graphPosition`, `caseRefCount` + `caseRef_0..N`.

| `nodeType` (aliases) | Behavior | Key Fields |
| :--- | :--- | :--- |
| `StateMachine` (`BasePose`) | Outputs the active FSM pose | — |
| `OutputPose` | Final PoseVM output sink | Input pin: `Input` / `Pose` / `Base` / `Source` |
| `SampleClip` | Samples a single clip directly | `targetRef`: clip path |
| `SaveCachedPose` | Stores input pose into named register | `cacheName` (fallback `targetRef`, `name`) |
| `UseCachedPose` | Reads a previously saved cached pose | `cacheName` (fallback `targetRef`, `name`) |
| `BlendByBool` | Picks pose branch from a `Bool` parameter | `parameterName`: bool param; pins `0`/`1` or `caseRef_0..1` |
| `BlendByInt` / `SelectPoseByEnum` | Picks pose branch from an `Int` parameter | `parameterName`: int param; pins `0..N` or `caseRef_0..N` (clip or cache name) |
| `BlendLayerOverride` (`BlendOverride`) | Masks/blends `Overlay` onto `Input` | `targetRef`: mask ID/name; `parameterName`: weight param; `blendTimeSeconds`: default weight `[0..1]`; pin `Overlay` or `caseRef_0` |
| `BlendLayerAdditive` (`BlendAdditive`) | Adds `Overlay - BindPose` onto `Input` | Same fields as `BlendLayerOverride` |
| `ApplyLocalBoneOverride` (`LocalBoneOverride`) | Applies local bone override op | Node index bound at compile time |
| `RuntimeRetarget` | Retargets pose across rigs via `RuntimeRetargetTable` | `targetRef`: retarget table key |
| `EvaluateSlot` / `EvaluateSlotAdditive` | Evaluates active `AnimationMontage`s targeting a slot | `targetRef`: slot name (default `"DefaultSlot"`); `parameterName` (or `caseRef_1`): mask ID/name; `caseRef_0: "Additive"` |
| `InvokeLinkedLayer` / `InvokeLinkedLayerAdditive` | Evaluates hot-swapped sub-controller linked to slot | `targetRef`: slot name; `cacheName`: required interface name; `parameterName` (or `caseRef_1`): mask ID/name |
| `ExecuteRigGraph` (`RigGraph`) | Runs compiled M57 Control Rig program | `targetRef`: RigGraph key in compile extras |
| `ApplyOffsetRootBone` (`OffsetRootBone`) | Decouples visual skeleton root from physics capsule (UE5.4 pattern), absorbing bounded translation/yaw delta and spring-releasing | Driven by `LocomotionWarpingComponent::OffsetRootConfig` |
| `ApplyLocomotionWarping` (`LocomotionWarping`) | Stride / orientation warping, foot locking, pelvis spring damper, and heel-to-toe ankle roll | Driven by `LocomotionWarpingComponent` |
| `ApplyFootIK` (`FootIK`) | Two-bone ground/stair foot placement + pelvis drop | Driven by `FootIKComponent` |
| `ApplyLookAtIK` (`LookAtIK`) | Head/spine look-at tracking | Driven by `LookAtIKComponent` |
| `ApplyHandIK` (`HandIK`) | Two-bone hand placement (e.g., rifle foregrip) | Driven by `HandIKComponent` |
| `ApplyChainIK` (`ChainIK`) | Multi-bone chain IK (FABRIK/CCD) | Driven by `ChainIKComponent` |
| `ApplySpringBones` (`SpringBones`) | Secondary jiggle/cloth/antenna physics | Driven by `SpringBoneComponent` |

### Standard Pose Graph Topologies

**Lyra Linked-Layer TPS (shipped in `Lyra_Manny_Controller.kiteasset`):**
```text
[StateMachine] -> [SaveCachedPose "BaseLocomotionPose"] -> [InvokeLinkedLayer "WeaponLocomotion"]
               -> [EvaluateSlot "UpperBodySlot"] -> [ApplyFootIK] -> [OutputPose]
```

**GASP Motion Matching + ALS Upper-Body Weapon Overlay (recommended pattern):**
```text
[StateMachine (MotionMatching + Inertialize)] -> [ApplyLocomotionWarping]
    -> [BlendLayerOverride (Weapon Overlay, UpperBody mask)]
    -> [EvaluateSlot "UpperBodySlot"] -> [ApplyHandIK] -> [ApplyFootIK] -> [OutputPose]
```

---

## 5. ECS Components & Frame Execution Order

All components are defined in [`Engine/Scene/include/Kite/AnimationComponents.hpp`](../../Engine/Scene/include/Kite/AnimationComponents.hpp) (serialized in `SceneComponentCodecs.cpp` / `SceneAnimationComponentCodecs.cpp`).

| Component | Purpose | Key Fields |
| :--- | :--- | :--- |
| `SkeletalMeshComponent` | Skinned mesh rendering, LOD, morphs, skinning | `AssetPath`, `SkeletonPath`, `MaterialOverrides`, `Visible`, `CastShadows`, `Skinning` (`LBS`/DQS), `MorphWeightOverrides` |
| `AnimatorComponent` | Live `Animator` instance, parameters, LOD policy | `ControllerPath`, `Playing`, `PlaybackSpeed`, `ApplyRootMotion`, `CurrentLOD`, `FloatOverrides`/`IntOverrides`/`BoolOverrides` |
| `CharacterControllerComponent` | Jolt `CharacterVirtual` movement (no `RigidBody3D`) | `Settings`, `MoveDirection`, `WalkSpeed`, `RunSpeed`, `IsRunning`, `JumpRequested`, `JumpSpeed`, `OrientRotationToMovement`, `ConsumeRootMotion`, `EnableRootMotionSteering`, `UsePredictiveRootMotionSteering`, `RootMotionYawLookAheadSeconds`, telemetry (`IsGrounded`, `Velocity`, `GroundNormal`) |
| `BoneSocketComponent` | Attaches child entities (weapons, props) to a bone | `BoneName`, `TargetEntityUUID`, `LocalPosition`/`Rotation`/`Scale`, `AttachmentOffsetPosition`/`Rotation`/`Scale`, `InheritScale` |
| `FootIKComponent` | Ground/stair foot IK config & runtime state | `Enabled`, `Config`, `AdditionalIgnoredBodies` |
| `LookAtIKComponent` | Spine/head look-at target | `Enabled`, `Config`, `TargetWorldPositionD`, `TargetEntityUUID`, `TargetActive` |
| `HandIKComponent` | Per-hand IK targets (e.g., left hand on rifle) | `Enabled`, `Chains`, `TargetWorldPositionsD`/`Rotations`, `TargetEntityUUIDs`, `TargetActives`, `PoleWorldPositionsD` |
| `ChainIKComponent` | Multi-bone IK chains | `Enabled`, `Chains`, `TargetWorldPositionsD`, `TargetEntityUUIDs`, `TargetActives` |
| `SpringBoneComponent` | Secondary bone dynamics | `Enabled`, `Config` |
| `LocomotionWarpingComponent` | Stride & orientation warping, foot locking, `OffsetRootBone`, pelvis spring damper, ankle roll | `Enabled`, `Config` (`EnablePelvisSpring`, `PelvisSpringStiffness`, `PelvisSpringDampingRatio`, `MaxPelvisSpringOffset`, `EnableFootRoll`, `MaxFootRollRadians`), `OffsetRootConfig` (`Enabled`, `RootBoneName`, `MaxTranslationOffset`, `MaxYawOffsetRadians`, `TranslationReleaseRate`, `YawReleaseRate`, `SpeedReleaseScale`, `TeleportResetDistance`), `UseExplicitVelocityOverride`, `ExplicitGroundVelocityWorld` |
| `MotionWarpTargetComponent` | Named LWC targets for `MotionWarpWindow` alignment | `Enabled`, `Targets[]` (`SetTarget` / `ClearTarget`) |
| `AnimationEventBufferComponent` | Per-tick dispatched animation events & notify states | `Events`, `NotifyStateEvents`, `NotifyStateListeners` |

### Fixed-Tick Phase Order (`Engine/Scene/src/Scene.cpp`)

```text
1. ExecuteFixedControlsPhase  -> ScriptableEntity::OnFixedUpdate (input, physics intent, Animator params, MontagePlay, LinkAnimLayer)
2. ExecutePhysicsPhase        -> Jolt step + CharacterController update
3. ExecuteAnimationVFXPhase   -> PoseVM execution + IK + SpringBones + BoneSocketComponent world transforms + VFX
4. OnLateUpdate               -> ScriptableEntity::OnLateUpdate (read post-IK GetGlobalMatrices(), snap Turn-in-Place + NotifyTransformDiscontinuity(), bone-driven footsteps)
5. Render                     -> Interpolated presentation pose -> GPU skinning
```

---

## 6. Runtime C++ & `ScriptableEntity` API Cheat Sheet

### Parameters, Actions & Curves (`AnimatorComponent`)
```cpp
auto& anim = GetComponent<Kite::AnimatorComponent>();
anim.SetFloat("Speed", horizSpeed);
anim.SetInt("TurnInPlaceDir", 1);
anim.SetBool("IsMoving", true);
anim.SetTrigger("Fire");
anim.PlayAction("JumpRecovery");
const float distCurve = anim.GetCurveValue("Distance", 0.0f);
```

### Loading & Caching Linked Layer Programs and Montages
```cpp
auto skel = anim.AnimatorInstance->GetSkeleton();
std::string err;
auto layerProg = Kite::LoadCompiledControllerProgram(ctrlAbsPath, skel, {}, &err);
auto montage   = Kite::LoadAnimationMontageResource(mtgAbsPath, skel, {}, &err);
```
*(Cache `std::shared_ptr<const CompiledControllerProgram>` / `CompiledMontage` across respawns, keyed by `RigSignature` + file mtime — see `LyraControlScript.cpp`.)*

### Linked Anim Layers (`ScriptableEntity` ABI-v5 safe)
```cpp
std::string diag;
LinkAnimLayer("WeaponLocomotion", pistolLayerProg, 0.18f, &diag);
UnlinkAnimLayer("WeaponLocomotion", 0.20f);
const bool linked = IsAnimLayerLinked("WeaponLocomotion");
const std::string subState = anim.AnimatorInstance->GetLinkedLayerCurrentStateName("WeaponLocomotion");
```

### Montages (`ScriptableEntity` ABI-v5 safe)
```cpp
const uint64_t handle = MontagePlay(mtgFire, /*playRate=*/1.0f, /*blendInOverride=*/-1.0f);
MontageJumpToSection(handle, "Combo2", /*inertialize=*/true);
MontageSetNextSection(handle, "Default", "Recover");
MontageStop(handle, /*blendOutOverride=*/0.12f);
const bool active = IsMontageActive(handle);
```

### Distance Matching & Motion Warping
```cpp
// Stopping distance for DistanceMatchMode::ToTarget states
const float stopDist = Kite::DistanceMatching::ComputeStoppingDistance(horizSpeed, ccc.Settings.GroundDeceleration);

// Dynamic target for MotionWarpWindow ("LedgeTarget") during Vault / Mantle / Climb
auto& mw = GetComponent<Kite::MotionWarpTargetComponent>();
mw.SetTarget("LedgeFront", glm::dvec3(ledgePos), ledgeRot, /*warpTranslation=*/true, /*warpRotation=*/true);
mw.ClearTarget("LedgeFront");
```

### Motion Matching (`PoseSearchQuery`)
```cpp
Kite::PoseSearchQuery query{};
// 3 trajectory horizons: 0.3s, 0.6s, 1.0s (character-local XZ, right = (fwd.y, -fwd.x))
query.TrajectoryPosXZ[i]    = localPosXZ;
query.TrajectoryFacingXZ[i] = localFacingXZ;
query.LeftFootPos  = lfLocalPos;  query.RightFootPos = rfLocalPos;
query.LeftFootVel  = lfLocalVel;  query.RightFootVel = rfLocalVel;
query.PelvisVel    = pelvisLocalVel;
query.UsePoseFeatures = true;

SetMotionMatchQuery(query);
const Kite::PoseSearchResult res = GetLastMotionMatchResult();
const int32_t activeClipIdx = GetMotionMatchActiveClipIndex();
const float activeClipTime  = GetMotionMatchActiveTime();

// Opt-in zero-alloc Dead Blending (extrapolates outgoing pose with decaying velocity, keeps 1 active BlendStack layer)
inst.SetMotionMatchBlendMode(Kite::MotionMatchBlendMode::DeadBlend);
inst.SetDeadBlendDecayRate(10.0f);
```
*(Exposed as non-virtual ABI-v5 safe helpers on `ScriptableEntity`, forwarding through `Animator` and `AnimationStateMachine` to `AnimatorInstanceState::SetMotionMatchQuery`.)*

> **Note:** `UsePredictiveRootMotionSteering` (default `true`, `RootMotionYawLookAheadSeconds = 0.35s`) looks ahead along the active clip's root-motion yaw curve via `ComputePredictedRootMotionYaw(lookAheadSeconds)` so external steering compensates only the *residual* missing yaw and never fights or overshoots turning clips (`Turn_180`, `Reface_Start`, `Arc_Tight`).

### Post-IK Bone Reads & Atomic Turn-in-Place Snap (`OnLateUpdate`)
```cpp
const auto skel = anim.AnimatorInstance->GetSkeleton();
const int footIdx = skel->FindBoneIndex("ball_l");
const auto& globalMats = anim.AnimatorInstance->GetGlobalMatrices();
const glm::vec3 footLocal = glm::vec3(globalMats[footIdx][3]); // Character-local Y-up meters (UE5 FBX)
const glm::vec3 footWorld = glm::vec3(tc.GetTransform() * glm::vec4(footLocal, 1.0f));

// After snapping tc.Rotation on Turn* -> Idle cut (crossfadeSeconds = 0):
NotifyTransformDiscontinuity();
```

---

## 7. Headless CLI & Lint Verification

All commands should be wrapped with `python scripts/run_with_watchdog.py --inactivity-timeout 120 -- ...` (full flags in [`ANIMATION_IMPORT_GUIDE.md`](ANIMATION_IMPORT_GUIDE.md)):

| Task | Command |
| :--- | :--- |
| Import character or motion FBX/GLB | `KiteCooker.exe import-animation --project <proj> --source <file> ...` |
| Inspect clip metadata & bone keys | `KiteCooker.exe anim-inspect <Clip.kiteasset> --bones root,pelvis --keys --format json` |
| Selective bone edit | `KiteCooker.exe anim-unpack <Clip.kiteasset> --bones root --out .tmp.kiteasset` → edit → `anim-pack --patch .tmp.kiteasset <Clip.kiteasset>` |
| Inspect `.skelgeom` stats | `KiteCooker.exe skel-inspect <Mesh.kiteasset> --format json` |
| Validate all animation refs & signatures | `KiteCooker.exe lint --project <proj>` (`A001`–`A004`, `A015`–`A018`) |

---

## 9. Motion Matching 2.0, Chooser Tables, PoseHistory & BlendStack (M64)

### 9.1 `PoseSearchSchema` (`.kiteasset`, `KTDC PSSC`)

Defines configurable Past + Future trajectory horizons, bone pos/vel/heading channels, and normalization mode (`BoundedZScore` or `PhysicalUnits`, up to 64 feature dimensions):

```text
PoseSearchSchema {
    version: 1
    id: "pssc-gasp-locomotion"
    name: "PSS_GASP_Locomotion"
    skeletonRef: "characters/UEFN_Mannequin/UEFN_Mannequin_Skeleton.kiteasset"
    compatibilitySignature: "0a0fa353d677ffcc"
    normalizationMode: "BoundedZScore"
    Channel { kind: "TrajectoryPosition" timeOffset: -0.4 weight: 1.4 minStdDev: 0.25 }
    Channel { kind: "TrajectoryPosition" timeOffset:  0.2 weight: 2.0 minStdDev: 0.25 }
    Channel { kind: "TrajectoryFacing"   timeOffset:  0.8 weight: 1.5 minStdDev: 0.35 }
    Channel { kind: "BonePosition"       bone: "foot_l"   weight: 1.0 minStdDev: 0.08 }
    Channel { kind: "BoneVelocity"       bone: "pelvis"   weight: 0.8 minStdDev: 0.50 }
}
```

### 9.2 `MirrorDataTable` & `PoseSearchDatabase` v2 (`KTDC POSE` v2)

`MirrorDataTable` maps symmetric L↔R bone pairs so clips can be mirrored at query/runtime without duplicating FBX files:

```text
MirrorDataTable {
    version: 1
    id: "mdt-uefn-mannequin"
    name: "MDT_UEFN_Mannequin"
    skeletonRef: "characters/UEFN_Mannequin/UEFN_Mannequin_Skeleton.kiteasset"
    axis: "X"
    Pair { left: "thigh_l" right: "thigh_r" }
    Pair { left: "foot_l"  right: "foot_r" }
}
```

Reference both `schemaRef` and `mirrorDataTableRef` inside `PoseSearchDatabase` and annotate per-clip metadata (`costBias`, `mirrorPolicy: "OriginalOnly"|"MirroredOnly"|"Both"`, `loopOverride: "Auto"|"ForceLoop"|"ForceNonLoop"`, `tags`). On `AnimationClip`, add text-first `PoseSearchWindow` blocks (`kind: "BlockTransition"|"ModifyCost"|"BranchIn"`, `startTime`, `endTime`, `costBias`).

### 9.3 `ChooserTable` (`KTDC CHSR`) & `SelectByChooser`

Multi-column rule table supporting `Bool`, `Int`, `FloatRange`, `GameplayTag`, and `ObjectValid` predicates evaluated with zero steady-state heap allocations in descending `priority` order:

```text
ChooserTable {
    version: 1
    id: "cht-gasp-locomotion"
    name: "CHT_GASP_Locomotion"
    fallbackResultKind: "PoseSearchDatabase"
    fallbackAssetRef: "characters/UEFN_Mannequin/PSDB_GASP_Run.kiteasset"
    Column { name: "IsCrouching" kind: "Bool" }
    Column { name: "Speed"       kind: "FloatRange" }
    Column { name: "Gait"        kind: "Int" }
    Row {
        name: "Sprint"
        priority: 30
        resultKind: "PoseSearchDatabase"
        resultAssetRef: "characters/UEFN_Mannequin/PSDB_GASP_Sprint.kiteasset"
        Cell { op: "Equal" boolValue: false }
        Cell { op: "Any" }
        Cell { op: "Equal" intValue: 3 }
    }
}
```

- **In PoseGraph:** add `SelectByChooser` (`targetRef: "<chooserPath>"`) and `RecordPoseHistory` (`blendTimeSeconds: 1.5`). `AnimationControllerCompiler` automatically preloads all transitive `ChooserTable`, `PoseSearchDatabase`, and `AnimationClip` dependencies (cycle-safe up to depth 8).
- **From C++ scripts (`ScriptableEntity`, ABI v5):** call `EvaluateChooser(path, ctx, outResult, &resolvedRef)` (used in `Samples/GASPAniGym/Source/GASPControlScript.cpp` for Traversal parkour selection).

### 9.4 `BlendStack`, `PoseHistory`, `InterruptMode` & Root Motion Steering

- `inst.ConfigureMotionMatchBlendStack(maxLayers, BlendStackCurveMode::Quintic)` runs `4–8` concurrent crossfading clip layers with automatic `PoseInertializer` fallback on stack overflow.
- `inst.SetMotionMatchInterruptMode(...)` supports `ForceInterrupt`, `InterruptOnDatabaseChange`, `InterruptOnCostThreshold`, and `NeverInterruptDuringBlockWindow`.
- `inst.GetLastMotionMatchCostBreakdown()` returns per-term query costs (`PastTrajectoryCost`, `FutureTrajectoryCost`, `PoseCost`, `VelocityCost`, `ContinuingBias`, `WindowBias`, `ActiveLayerCount`, `DatabaseChanged`, `BlockedByWindow`).
- `inst.SetActorWorldTransform(pos, fwdXZ)` + `inst.BuildMotionMatchQueryFromHistory(schema, query)` fills Past trajectory and bone velocity features from the zero-alloc `1.5s` `PoseHistoryBuffer`.
- Opt-in **Root Motion Steering** on `CharacterControllerComponent`: `EnableRootMotionSteering`, `RootMotionMaxSteerDegPerSec`, `RootMotionSteerWeight`.

### 9.5 `GASPAniGym` Reference Showcase & Headless CLI Tooling

- **Locomotion 2.0:** `CHT_GASP_Locomotion` switching split DBs (`PSDB_GASP_Idle`, `Walk`, `Run`, `Sprint`, `Crouch`) with shared `PSS_GASP_Locomotion` & `MDT_UEFN_Mannequin`.
- **Traversal / Parkour:** 3D obstacle raycast scanner (`PhysicsScene::CastRay`) -> `CHT_GASP_Traversal` (`Hurdle`, `Vault`, `Mantle`, `Climb`) -> `MotionWarpTargetComponent` + `FullBodyTraversal` montage slot.
- **ALS Upper-Body Weapon Overlay:** `AvatarMask` `UpperBody` + `PistolOverlay`/`RifleOverlay` (`Override` layers) + `UpperBodySlot` + `ApplyHandIK`, smoothly fading overlay weight to `0.0` during traversal.
- **CLI inspection & lint rules (`A015`–`A018`):**
  - `KiteCooker.exe mm-inspect <PSDB|Schema|Mirror.kiteasset> --format json`
  - `KiteCooker.exe chooser-inspect <Chooser.kiteasset> --eval "IsCrouching=false,Speed=4.6,Gait=2" --format json`
  - `KiteCooker.exe lint --project Samples\GASPAniGym\GASPAniGym.kiteproj` (`A015` Schema, `A016` Database, `A017` ChooserTable cycle/type checks, `A018` MirrorDataTable).

### 9.6 Motion Matching 2.5 Additions (M64B)

- **`PoseSearchNormalizationSet` (`KTDC PSNS` / `NSET`):** Shared `FeatureMeans` / `FeatureInvStdWeight` across member databases sharing one `PoseSearchSchema`. Reference `normalizationSetRef` in `PoseSearchDatabase`; `AnimationResourceCache` holds a strong `shared_ptr` cache cleared in `Clear()`. Verified by `AssetLinter` rule `A019` and `KiteCooker mm-inspect`.
- **BlendSpace-in-PSDB (`A020`):** `BuildFromClipsAndBlendSpacesWithSchema()` is wired through both `LoadPoseSearchDatabaseResource()` and `PoseSearchCooker`, computing root-frame `TrajectoryFacing` and `BoneHeading` features during BlendSpace grid sampling.
- **Multi-DB `ChooserTable::EvaluateMulti()`:** When `MultiSelect: true` on `ChooserTable`, `EvaluateMulti()` returns up to `kMaxChooserMultiResults = 8` matching databases with per-row `ResultCostBias` for zero-alloc joint search in `PoseVMExecutor_MotionMatchOps.cpp`.
- **`MotionTrajectoryComponent` (ECS):** M25-reflected component with a fixed `32`-sample history ring buffer (`0` steady-state allocations). `UpdateMotionTrajectories()` evaluates Past/Future horizons in character-local XZ space and feeds ground speed + query into `AnimatorInstanceState`; automatically resets on `OnRuntimeStart()`, `OnRuntimeStop()`, teleport, and `Scene::NotifyTransformDiscontinuity()`.
- **Bounded Dynamic PlayRate Warping:** Opt-in `inst.ConfigureMotionMatchPlayRateWarping(enabled, minRate=0.80f, maxRate=1.25f, smoothingHz=12.0f)` aligns clip root horizontal speed (rotated by `LocomotionParentBindRot`) to `inst.SetMotionMatchGroundSpeed(...)` with exponential smoothing.
- **`BranchIn` & PoseSearch Event Tags (`EVNT` KTDC section):** `PoseSearchWindowKind::Event = 3` and `HashPoseSearchTag()` support filtered/biased queries across both `KDTree` (with `biasSlack`) and `PCA_PQ` (with fallback on filtered miss). Additive ABI-v5 `ScriptableEntity` helpers: `SetMotionMatchEventTag`, `ClearMotionMatchEventTag`, `SetMotionMatchBranchInOnly`.
- **SIMD Query Kernels (`PoseSearchSIMD`):** Runtime CPUID dispatch (`Scalar` / `SSE2` / isolated `/arch:AVX2` `PoseSearchSIMD_AVX2.cpp`) accelerates `PoseSearchDatabase::Query()`, `QueryLinear()`, `QueryTopK()`, and `PoseSearchPCAPQIndex::Query()`.
- **Motion Matching Rewind Debugger & 3D Diff Gizmos:** Opt-in `MotionMatchDebugRecorder` (`300`-frame fixed POD ring buffer, `0 B` / `0` allocs when disabled) captures Top-8 candidates with per-channel cost breakdowns, Chooser badges, BlendStack weight tracks, PlayRate, and foot speeds. `MotionMatchRewindDebuggerPanel` (`Editor/UI/`) scrubs history, jumps between switches, and pairs with upgraded `ShowMotionMatching` 3D diff gizmos (Query vs. Winning vs. Runner-Up trajectories/facing/feet) in both PIE and `SkeletalPreviewViewport`. Animation Studio also supports direct open/edit/Undo/Redo/lint/save for all 5 MM asset types (`PoseSearchSchema`, `PoseSearchDatabase`, `PoseSearchNormalizationSet`, `ChooserTable`, `MirrorDataTable`).
- **`PoseSearchInteractionDatabase` (`KTDC PSIN`) & `InteractionMotionMatchComponent`:** First-class dual-actor interaction asset (`AssetKind::PoseSearchInteractionDatabase`, `AssetLinter` rule `A021`, `KiteCooker mm-inspect`) indexed by a balanced 5D KD-Tree over `(ActorBRelPos.xyz, ActorBRelHeadingXZ.xy)` with zero-alloc `QuerySynchronized()`. `InteractionMotionMatchComponent` (M25-reflected `PropertyType::EntityUUID`) runs in `SceneInteractionMotionMatch.cpp` right after `UpdateMotionTrajectories()`, pushing synchronized clips onto both actors' `BlendStack`s via `PushSynchronizedInteractionClip()` and updating paired M55 `MotionWarpTargetComponent` targets.
- **Networked Motion Matching Replication Parity:** `SceneReplicationManager` automatically syncs `AnimatorComponent -> MotionMatchReplicationComponent`, replicates `DatabaseHash16` for proxy DB switches, appends BlendSpace `ParamX`/`ParamY` parameters, and applies half-RTT catch-up with `0` proxy searches.

### 9.7 Automated Animation Visual Preview & QA Tool

To visually preview animations, 3D Motion Matching diff gizmos, the Rewind Debugger UI, and direct `.kiteasset` MM editing without manual desktop driving:

- **Layer 1 — `KiteEditor` VisualCapture Extension (`Editor/src/VisualCaptureAnimation.hpp`, `Editor/src/VisualCapture_Animation.cpp`):**
  - Animation Studio commands: `anim_open_asset`, `anim_studio_mode`, `anim_play`, `anim_seek`, `anim_camera`, `anim_gizmos <bones> <mm> <ik>`, `anim_mm_drive <yawDeg> <speed>`, `anim_capture_preview <out.png>`.
  - PIE & Motion Matching commands: `viewport_debug <showMM> [showPhysics]`, `pie_key_down`/`up`/`tap`/`clear` (RAII `InputContext` override), `pie_set_intent`, `pie_set_anim_param`, `pie_event_tag`, `pie_mm_record`, `anim_rewind_scrub <entity|studio> <latest|prev_switch|next_switch|int> [candidateIdx]`.
  - Per-frame telemetry commands: `anim_sample_begin <entity|studio>`, `anim_sample_mark <label>`, `anim_sample_end <out.json>` (captures `nanBoneCount`, `maxPelvisDeltaM`, `maxFootDeltaM`, `maxLockedFootSlideM`, `jumpCount`, `searchCount`, `blendStackOverflows`, `PlayRate`, `observedDatabases`).
- **Layer 2 — Runner & Contact Sheet Generator (`scripts/anim_preview_test.py`):**
  ```powershell
  python scripts/run_with_watchdog.py --inactivity-timeout 120 -- python scripts/anim_preview_test.py --mode full --output build/anim_preview_verify
  ```
  Generates `contact_sheet_studio.png`, `contact_sheet_pie.png`, `studio_rewind_editor.png`, `studio_mm_asset_editor.png`, `pie_editor.png`, `studio_metrics.json`, `pie_metrics.json`, and `qa_report.json` (plus optional `pie_preview.mp4` with `--video` when `ffmpeg` is on `PATH`).
