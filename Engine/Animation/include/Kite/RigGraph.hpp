// Copyright 2026 Nguyen Phong (phong-nn) <nguyenphong0210pt@gmail.com>
//
// Licensed under the Apache License, Version 2.0 (the "License");
// you may not use this file except in compliance with the License.
// You may obtain a copy of the License at
//
//     http://www.apache.org/licenses/LICENSE-2.0
//
// Unless required by applicable law or agreed to in writing, software
// distributed under the License is distributed on an "AS IS" BASIS,
// WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
// See the License for the specific language governing permissions and
// limitations under the License.

#pragma once
#include <Kite/Export.hpp>
#include <Kite/AnimationPose.hpp>
#include <Kite/CryptoHash.hpp>
#include <Kite/Skeleton.hpp>
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>
#include <cstdint>
#include <functional>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace Kite {

    inline constexpr const char* kRigGraphKTDCDomain = "RIGG";
    inline constexpr const char* kRigGraphSectionFourCC = "RIGG";
    inline constexpr uint32_t kRigGraphSchemaVersionV1 = 1u;
    inline constexpr uint32_t kRigGraphSchemaVersion = 2u;
    inline constexpr uint32_t kRigGraphHardOpLimit = 4096u;

    enum class RigControlValueType : uint8_t {
        Transform = 0,
        Position = 1,
        Rotation = 2,
        Float = 3,
        Bool = 4
    };

    enum class RigControlShape : uint8_t {
        Circle = 0,
        Box = 1,
        Sphere = 2,
        Diamond = 3,
        Arrow = 4
    };

    enum class RigSpaceType : uint8_t {
        RigModel = 0,
        ParentBone = 1,
        ParentControl = 2,
        NullAnchor = 3
    };

    struct RigControlLimits {
        bool ClampTranslation = false;
        glm::vec3 MinTranslation{ -10.0f };
        glm::vec3 MaxTranslation{ 10.0f };
        bool ClampRotationEulerDeg = false;
        glm::vec3 MinRotationDeg{ -180.0f };
        glm::vec3 MaxRotationDeg{ 180.0f };
        bool ClampScale = false;
        glm::vec3 MinScale{ 0.01f };
        glm::vec3 MaxScale{ 10.0f };
        bool ClampScalar = false;
        float MinScalar = 0.0f;
        float MaxScalar = 1.0f;
    };

    struct RigControlDefinition {
        std::string Name;
        std::string ParentName;
        RigSpaceType ParentSpace = RigSpaceType::RigModel;
        RigControlValueType ValueType = RigControlValueType::Transform;
        BoneTransform OffsetTransform{};
        BoneTransform DefaultTransform{};
        float DefaultScalar = 0.0f;
        bool DefaultBool = false;
        RigControlLimits Limits{};
        RigControlShape Shape = RigControlShape::Circle;
        float ShapeScale = 0.12f;
        glm::vec4 ShapeColor{ 0.95f, 0.72f, 0.22f, 1.0f };
        bool Visible = true;
    };

    struct RigNullDefinition {
        std::string Name;
        std::string ParentBone;
        BoneTransform OffsetTransform{};
    };

    struct RigPosePresetEntry {
        std::string ControlName;
        BoneTransform Transform{};
        float Scalar = 0.0f;
        bool BoolValue = false;
    };

    struct RigPosePresetDefinition {
        std::string Name;
        std::vector<RigPosePresetEntry> Entries;
    };

    enum class RigGraphOpCode : uint8_t {
        GetBoneLocal = 0,
        GetBoneModel = 1,
        SetBoneLocal = 2,
        SetBoneModel = 3,
        PropagateChildrenFK = 4,
        AimConstraint = 5,
        ParentConstraint = 6,
        TwistDistribute = 7,
        CorrectivePoseDriver = 8,
        TwoBoneIK = 9,
        FABRIK = 10,
        FBIKPelvisConstraint = 11,
        SpringStep = 12,
        MathScalar = 13,
        MathVec3 = 14,
        MathQuat = 15,
        Clamp = 16,
        Remap = 17,
        CurveEval = 18,
        WriteCurve = 19,
        GetControl = 20,
        SetControl = 21,
        SpaceSwitch = 22,
        TransformMul = 23,
        TransformInverse = 24,
        FullBodyIK = 25,
        ComposeTransform = 26,
        DecomposeTransform = 27,
        MakeVec3 = 28,
        BreakVec3 = 29,
        HingeConstraint = 30,
        CCDIK = 31,
        WorldTrace = 32,
        ReadSceneEntity = 33
    };

    enum class RigMathSubOp : uint8_t {
        Add = 0,
        Sub = 1,
        Mul = 2,
        Div = 3,
        Min = 4,
        Max = 5,
        Abs = 6,
        Sin = 7,
        Cos = 8,
        Sqrt = 9,
        Lerp = 10,
        Normalize = 11,
        Dot = 12,
        Cross = 13,
        Slerp = 14,
        Inverse = 15,
        FromAxisAngle = 16,
        Atan2 = 17,
        Length = 18,
        ProjectOnPlane = 19,
        ToEulerDeg = 20,
        FromEulerDeg = 21,
        ExtractAxisAngle = 22
    };

    struct RigGraphNodeDefinition {
        std::string Id;
        RigGraphOpCode OpCode = RigGraphOpCode::MathScalar;
        RigMathSubOp MathOp = RigMathSubOp::Add;
        std::string PrimaryBone;
        std::string SecondaryBone;
        std::string EndBone;
        std::vector<std::string> ChainBones;
        std::string TargetName;
        std::string ControlName;
        std::string SpaceName;
        glm::vec2 EditorPos{ 0.0f, 0.0f };
        bool AllowMissingOptional = false;
        std::vector<std::string> InputNodeIds;
        std::vector<std::string> InputPinNames;

        float Weight = 1.0f;
        float ScalarA = 0.0f;
        float ScalarB = 1.0f;
        float ScalarC = 0.0f;
        float ScalarD = 1.0f;
        float ClampMin = 0.0f;
        float ClampMax = 1.0f;
        float ConeAngleDegrees = 45.0f;
        float SpringStiffness = 120.0f;
        float SpringDamping = 14.0f;
        uint32_t Iterations = 8u;
        glm::vec3 VecA{ 0.0f };
        glm::vec3 VecB{ 0.0f, 1.0f, 0.0f };
        glm::vec3 VecC{ 0.0f };
        glm::quat QuatA{ 1.0f, 0.0f, 0.0f, 0.0f };
        glm::quat QuatB{ 1.0f, 0.0f, 0.0f, 0.0f };
    };

    struct RigGraphDefinition {
        uint32_t SchemaVersion = kRigGraphSchemaVersion;
        std::string Id;
        std::string Name;
        std::string SkeletonRef;
        std::string CompatibilitySignature;
        std::vector<RigControlDefinition> Controls;
        std::vector<RigNullDefinition> Nulls;
        std::vector<RigGraphNodeDefinition> Nodes;          // ForwardSolve nodes (v1 compatible)
        std::vector<RigGraphNodeDefinition> BackwardNodes;  // BackwardSolve nodes (Bone -> Control)
        std::vector<RigPosePresetDefinition> PosePresets;

        const std::vector<RigGraphNodeDefinition>& ForwardNodes() const noexcept { return Nodes; }
        std::vector<RigGraphNodeDefinition>& ForwardNodes() noexcept { return Nodes; }

        KITE_API bool Validate(std::vector<std::string>* outErrors = nullptr) const;
    };

    struct CompiledRigControl {
        std::string Name;
        RigSpaceType ParentSpace = RigSpaceType::RigModel;
        int32_t ParentIndex = -1; // bone index, control index, or null index depending on ParentSpace
        RigControlValueType ValueType = RigControlValueType::Transform;
        BoneTransform OffsetTransform{};
        BoneTransform DefaultTransform{};
        float DefaultScalar = 0.0f;
        bool DefaultBool = false;
        RigControlLimits Limits{};
        RigControlShape Shape = RigControlShape::Circle;
        float ShapeScale = 0.12f;
        glm::vec4 ShapeColor{ 0.95f, 0.72f, 0.22f, 1.0f };
        bool Visible = true;
    };

    struct CompiledRigNull {
        std::string Name;
        int32_t ParentBoneIndex = -1;
        BoneTransform OffsetTransform{};
    };

    struct CompiledRigOp {
        RigGraphOpCode OpCode = RigGraphOpCode::MathScalar;
        RigMathSubOp MathOp = RigMathSubOp::Add;
        uint16_t DstReg = 0;
        uint16_t SrcRegA = 0xFFFFu;
        uint16_t SrcRegB = 0xFFFFu;
        uint16_t SrcRegC = 0xFFFFu;
        int32_t BoneIndex = -1;
        int32_t SecondaryBoneIndex = -1;
        int32_t EndBoneIndex = -1;
        int32_t ControlIndex = -1;
        int32_t SpaceIndex = -1;
        std::vector<int32_t> ChainBoneIndices;
        std::string TargetName;
        bool AllowMissingOptional = false;

        float Weight = 1.0f;
        float ScalarA = 0.0f;
        float ScalarB = 1.0f;
        float ScalarC = 0.0f;
        float ScalarD = 1.0f;
        float ClampMin = 0.0f;
        float ClampMax = 1.0f;
        float ConeAngleDegrees = 45.0f;
        float SpringStiffness = 120.0f;
        float SpringDamping = 14.0f;
        uint32_t Iterations = 8u;
        glm::vec3 VecA{ 0.0f };
        glm::vec3 VecB{ 0.0f, 1.0f, 0.0f };
        glm::vec3 VecC{ 0.0f };
        glm::quat QuatA{ 1.0f, 0.0f, 0.0f, 0.0f };
        glm::quat QuatB{ 1.0f, 0.0f, 0.0f, 0.0f };
    };

    class RigGraphProgram {
    public:
        uint32_t SchemaVersion = kRigGraphSchemaVersion;
        std::string Id;
        std::string Name;
        std::string CompatibilitySignature;
        uint32_t RegisterCount = 1u;
        uint32_t SpringSlotCount = 0u;
        uint32_t BackwardRegisterCount = 1u;
        uint32_t BackwardSpringSlotCount = 0u;
        std::vector<CompiledRigControl> Controls;
        std::vector<CompiledRigNull> Nulls;
        std::vector<uint32_t> ControlEvalOrder; // Topological order for ParentControl chains
        std::unordered_map<std::string, int32_t> ControlNameToIndex;
        std::vector<CompiledRigOp> Ops;         // ForwardSolve ops
        std::vector<CompiledRigOp> BackwardOps; // BackwardSolve ops

        KITE_API int32_t FindControlIndex(std::string_view name) const noexcept;
        KITE_API int32_t FindNullIndex(std::string_view name) const noexcept;

        KITE_API static bool Compile(const RigGraphDefinition& def,
                                     const Skeleton& rig,
                                     std::shared_ptr<RigGraphProgram>& outProgram,
                                     std::string* outDiagnostic = nullptr);

        KITE_API bool SerializeToKTDC(const SHA256Digest& productKey,
                                      std::vector<uint8_t>& outBytes,
                                      std::string* outError = nullptr) const;

        KITE_API static bool DeserializeFromKTDC(std::span<const uint8_t> bytes,
                                                 std::shared_ptr<RigGraphProgram>& outProgram,
                                                 std::string* outError = nullptr);
    };

    struct RigControlValue {
        BoneTransform Transform{};
        float Scalar = 0.0f;
        bool BoolValue = false;
        bool HasOverride = false;
    };

    struct RigControlStateBuffer {
        std::vector<RigControlValue> Values;

        KITE_API void InitializeFromProgram(const RigGraphProgram& program);
        KITE_API void ResetToDefaults(const RigGraphProgram& program);
        KITE_API bool SetTransform(const RigGraphProgram& program,
                                   std::string_view name,
                                   const BoneTransform& xf,
                                   bool clampToLimits = true);
        KITE_API bool SetScalar(const RigGraphProgram& program,
                                std::string_view name,
                                float value,
                                bool clampToLimits = true);
        KITE_API bool SetBool(const RigGraphProgram& program,
                              std::string_view name,
                              bool value);
        KITE_API bool ResetControl(const RigGraphProgram& program, std::string_view name);
        KITE_API const RigControlValue* GetValue(const RigGraphProgram& program,
                                                 std::string_view name) const noexcept;
        KITE_API static BoneTransform ClampTransformToLimits(const BoneTransform& xf,
                                                             const RigControlLimits& limits) noexcept;
    };

    struct RigGraphScratch {
        struct SpringBoneState {
            glm::vec3 Position{ 0.0f };
            glm::vec3 Velocity{ 0.0f };
            bool Initialized = false;
        };

        std::vector<float> ScalarRegs;
        std::vector<glm::vec3> VecRegs;
        std::vector<glm::quat> QuatRegs;
        std::vector<BoneTransform> TransformRegs;
        std::vector<glm::mat4> ModelGlobals;
        std::vector<BoneTransform> SnapshotPose;
        std::vector<glm::mat4> ControlModelGlobals;
        std::vector<glm::mat4> NullModelGlobals;
        std::vector<SpringBoneState> SpringStates;
        bool GlobalsDirty = true;
        bool ControlsDirty = true;

        KITE_API void EnsureCapacity(uint32_t regCount,
                                     size_t boneCount,
                                     size_t springCount = 0u,
                                     size_t controlCount = 0u,
                                     size_t nullCount = 0u);
        KITE_API uint64_t GetMemoryUsageBytes() const noexcept;
    };

    struct RigWorldTraceHit {
        bool Hit = false;
        glm::vec3 PositionWorld{ 0.0f };
        glm::vec3 NormalWorld{ 0.0f, 1.0f, 0.0f };
        float Distance = 0.0f;
    };

    using RigWorldTraceFn = std::function<bool(const glm::vec3& startWorld,
                                               const glm::vec3& dirWorld,
                                               float maxDistance,
                                               float sphereRadius,
                                               RigWorldTraceHit& outHit)>;

    using RigSceneEntityLookupFn = std::function<bool(std::string_view entityTagOrName,
                                                      BoneTransform& outTransformModel)>;

    struct RigGraphExecutionContext {
        float FixedDt = 0.0f;
        glm::mat4 ActorWorldMatrix{ 1.0f };
        const std::vector<BoneTransform>* BindPoseTransforms = nullptr;
        const std::vector<size_t>* EvalOrder = nullptr;
        const std::vector<std::string>* CurveNames = nullptr;
        std::vector<float>* Curves = nullptr;
        RigControlStateBuffer* ControlState = nullptr;
        const RigControlStateBuffer* ReadOnlyControlState = nullptr;
        std::vector<RigGraphScratch::SpringBoneState>* PersistentSpringStates = nullptr;
        RigWorldTraceFn WorldTraceFn{};
        RigSceneEntityLookupFn SceneEntityLookupFn{};
    };

    class RigGraphVM {
    public:
        KITE_API static bool Execute(const RigGraphProgram& program,
                                     const Skeleton& rig,
                                     AnimationPose& ioPose,
                                     RigGraphScratch& scratch,
                                     const RigGraphExecutionContext& ctx,
                                     std::string* outDiagnostic = nullptr);

        KITE_API static bool ExecuteBackward(const RigGraphProgram& program,
                                             const Skeleton& rig,
                                             const AnimationPose& inPose,
                                             RigControlStateBuffer& outControls,
                                             RigGraphScratch& scratch,
                                             const RigGraphExecutionContext& ctx,
                                             std::string* outDiagnostic = nullptr);

        KITE_API static bool ComputeControlWorldTransforms(const RigGraphProgram& program,
                                                           const Skeleton& rig,
                                                           const AnimationPose& pose,
                                                           const RigControlStateBuffer* controls,
                                                           const glm::mat4& actorWorldMatrix,
                                                           std::vector<glm::mat4>& outControlWorlds);
    };

} // namespace Kite
