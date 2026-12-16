#pragma once
#include <Kite/Export.hpp>
#include <Kite/AnimationPose.hpp>
#include <Kite/CryptoHash.hpp>
#include <Kite/Skeleton.hpp>
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace Kite {

    inline constexpr const char* kRigGraphKTDCDomain = "RIGG";
    inline constexpr const char* kRigGraphSectionFourCC = "RIGG";
    inline constexpr uint32_t kRigGraphSchemaVersion = 1u;
    inline constexpr uint32_t kRigGraphHardOpLimit = 4096u;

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
        WriteCurve = 19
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
        FromAxisAngle = 16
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
        bool AllowMissingOptional = false;
        std::vector<std::string> InputNodeIds;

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
        std::vector<RigGraphNodeDefinition> Nodes;

        KITE_API bool Validate(std::vector<std::string>* outErrors = nullptr) const;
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
        std::vector<CompiledRigOp> Ops;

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
        std::vector<SpringBoneState> SpringStates;
        bool GlobalsDirty = true;

        KITE_API void EnsureCapacity(uint32_t regCount, size_t boneCount, size_t springCount = 0u);
        KITE_API uint64_t GetMemoryUsageBytes() const noexcept;
    };

    struct RigGraphExecutionContext {
        float FixedDt = 0.0f;
        const std::vector<BoneTransform>* BindPoseTransforms = nullptr;
        const std::vector<size_t>* EvalOrder = nullptr;
        const std::vector<std::string>* CurveNames = nullptr;
        std::vector<float>* Curves = nullptr;
    };

    class RigGraphVM {
    public:
        KITE_API static bool Execute(const RigGraphProgram& program,
                                     const Skeleton& rig,
                                     AnimationPose& ioPose,
                                     RigGraphScratch& scratch,
                                     const RigGraphExecutionContext& ctx,
                                     std::string* outDiagnostic = nullptr);
    };

} // namespace Kite
