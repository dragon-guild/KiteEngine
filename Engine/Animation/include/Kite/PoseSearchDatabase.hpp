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
#include <Kite/AnimationClip.hpp>
#include <Kite/AnimationDefinition.hpp>
#include <Kite/BlendSpace1D.hpp>
#include <Kite/BlendSpace2D.hpp>
#include <Kite/CryptoHash.hpp>
#include <Kite/MirrorDataTable.hpp>
#include <Kite/PoseSearchSchema.hpp>
#include <Kite/PoseSearchNormalizationSet.hpp>
#include <Kite/Skeleton.hpp>
#include <glm/glm.hpp>
#include <array>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace Kite {

    inline constexpr char kPoseSearchKTDCDomain[4] = { 'P', 'O', 'S', 'E' };
    inline constexpr char kPoseSearchSectionFourCC[4] = { 'P', 'S', 'D', 'B' };
    inline constexpr uint32_t kPoseSearchSchemaVersion = 1u;
    inline constexpr uint32_t kPoseSearchSchemaVersionV2 = 2u;
    inline constexpr uint32_t kPoseFeatureDim = 27u;
    inline constexpr std::array<float, 3> kPoseTrajectoryHorizons = { 0.3f, 0.6f, 1.0f };

    class MirrorDataTable;
    class PoseSearchPCAPQIndex;

    inline constexpr uint32_t kPoseEntryFlagLooping = 1u;
    inline constexpr uint32_t kPoseEntryFlagMirrored = 2u;
    inline constexpr uint32_t kPoseEntryFlagBlockTransition = 4u;
    inline constexpr uint32_t kPoseEntryFlagBranchIn = 8u;
    inline constexpr uint32_t kPoseEntryFlagBlendSpace = 16u;
    inline constexpr uint32_t kPoseEntryFlagBlendSpace2D = 32u;
    inline constexpr uint32_t kPoseEntryFlagEvent = 64u;

    inline constexpr char kPoseSearchBlendSpaceSectionFourCC[4] = { 'B', 'S', 'P', 'R' };
    inline constexpr char kPoseSearchPCAPQSectionFourCC[4] = { 'P', 'Q', 'P', 'Q' };
    inline constexpr char kPoseSearchNormRefSectionFourCC[4] = { 'N', 'R', 'E', 'F' };
    inline constexpr char kPoseSearchEventSectionFourCC[4] = { 'E', 'V', 'N', 'T' };

    enum class PoseSearchIndexMode : uint32_t {
        KDTree = 0,
        PCA_PQ = 1
    };

    struct PoseSearchBlendSpacePointDef {
        float X = 0.0f;
        float Y = 0.0f;
        std::string ClipRef;
    };

    struct PoseSearchBlendSpaceDef {
        std::string Name;
        bool Is2D = false;
        uint32_t GridSamplesX = 5u;
        uint32_t GridSamplesY = 1u;
        float MinX = -1.0f;
        float MaxX = 1.0f;
        float MinY = -1.0f;
        float MaxY = 1.0f;
        float CostBias = 0.0f;
        std::vector<PoseSearchBlendSpacePointDef> Points;
    };

    struct PoseSearchBlendSpaceRuntime {
        std::string Name;
        bool Is2D = false;
        float NominalDuration = 1.0f;
        std::shared_ptr<const BlendSpace1D> Space1D;
        std::shared_ptr<const BlendSpace2D> Space2D;
        std::vector<std::vector<int>> PointBoneChannelMaps;
        std::vector<BoneTransform> BindPose;
        mutable std::vector<AnimationPose> ScratchPoses;
    };

    enum class PoseSearchMirrorPolicy : uint32_t {
        OriginalOnly = 0,
        MirroredOnly = 1,
        Both = 2
    };

    enum class PoseSearchLoopOverride : uint32_t {
        Auto = 0,
        ForceLoop = 1,
        ForceNonLoop = 2
    };

    struct PoseSearchClipMetadata {
        float CostBias = 0.0f;
        PoseSearchMirrorPolicy MirrorPolicy = PoseSearchMirrorPolicy::OriginalOnly;
        PoseSearchLoopOverride LoopOverride = PoseSearchLoopOverride::Auto;
        std::vector<std::string> Tags;
    };

    struct PoseSearchDatabaseDefinition {
        uint32_t SchemaVersion = 1;
        AnimationId Id;
        std::string Name = "PoseSearchDatabase";
        std::string SkeletonRef;
        std::string SchemaRef;
        std::string NormalizationSetRef;
        std::string MirrorDataTableRef;
        std::string CompatibilitySignature;
        float SampleRate = 30.0f;
        std::string PelvisBoneName = "Hips";
        std::string LeftFootBoneName = "LeftFoot";
        std::string RightFootBoneName = "RightFoot";
        std::vector<std::string> ClipRefs;
        std::vector<PoseSearchClipMetadata> ClipMetadata; // Optional parallel array to ClipRefs
        std::vector<PoseSearchBlendSpaceDef> BlendSpaces; // M64-E0.1 BlendSpace1D/2D entries
        PoseSearchIndexMode IndexMode = PoseSearchIndexMode::KDTree; // M64-E0.2
        float TrajectoryWeight = 1.5f;
        float PoseWeight = 1.0f;
        float VelocityWeight = 0.75f;
        float ContinuingPoseBias = -0.15f;
        float InertializeDuration = 0.2f;
        float ExcludeEndSeconds = 0.0f; // UE5 Exclude from Database Max (0 = default 0.15s tail trim for non-loop clips)

        KITE_API bool Validate(std::vector<std::string>* outErrors = nullptr) const;
    };

    struct PoseSearchQuery {
        // Legacy M38 27-dim query fields (kept intact for full backward compatibility).
        std::array<glm::vec2, 3> TrajectoryPosXZ{ {
            glm::vec2(0.0f), glm::vec2(0.0f), glm::vec2(0.0f)
        } };
        std::array<glm::vec2, 3> TrajectoryFacingXZ{ {
            glm::vec2(0.0f, 1.0f), glm::vec2(0.0f, 1.0f), glm::vec2(0.0f, 1.0f)
        } };
        glm::vec3 LeftFootPos{ 0.0f };
        glm::vec3 RightFootPos{ 0.0f };
        glm::vec3 LeftFootVel{ 0.0f };
        glm::vec3 RightFootVel{ 0.0f };
        glm::vec3 PelvisVel{ 0.0f };
        bool UsePoseFeatures = true;

        // M64 configurable Past + Future trajectory & schema bone feature arrays (zero-alloc).
        uint32_t PastTrajectoryCount = 0u;
        std::array<float, kMaxPoseSearchTrajectorySamples> PastTrajectoryOffsets{};
        std::array<glm::vec2, kMaxPoseSearchTrajectorySamples> PastTrajectoryPosXZ{};
        std::array<glm::vec2, kMaxPoseSearchTrajectorySamples> PastTrajectoryFacingXZ{};

        uint32_t FutureTrajectoryCount = 0u;
        std::array<float, kMaxPoseSearchTrajectorySamples> FutureTrajectoryOffsets{};
        std::array<glm::vec2, kMaxPoseSearchTrajectorySamples> FutureTrajectoryPosXZ{};
        std::array<glm::vec2, kMaxPoseSearchTrajectorySamples> FutureTrajectoryFacingXZ{};

        uint32_t BoneSampleCount = 0u;
        std::array<glm::vec3, kMaxPoseSearchBones> BonePositions{};
        std::array<glm::vec3, kMaxPoseSearchBones> BoneVelocities{};
        std::array<glm::vec2, kMaxPoseSearchBones> BoneHeadingsXZ{};
        float GaitPhase = 0.0f;
        bool HasPastTrajectory = false;
        bool HasCustomSchemaSamples = false;

        // M64B-B1.1: BranchIn & EventTag filtering/bias (appended to preserve aggregate initializers).
        bool BranchInOnly = false;
        float BranchInCostBias = 0.0f;
        uint32_t DesiredEventTagHash = 0u;
        float EventCostBias = 0.0f;
        bool RequireEventTag = false;

        // M64B-D0.1: Live relative actor feature fields for Interaction Motion Matching.
        glm::vec3 RelativeActorPos{ 0.0f };
        glm::vec2 RelativeActorHeadingXZ{ 0.0f, 1.0f };
        bool HasRelativeActor = false;

        // Trajectory velocity channels (character-local XZ m/s, aligned to Past/Future offsets).
        std::array<glm::vec2, kMaxPoseSearchTrajectorySamples> PastTrajectoryVelXZ{};
        std::array<glm::vec2, kMaxPoseSearchTrajectorySamples> FutureTrajectoryVelXZ{};
        bool HasTrajectoryVelocity = false;
    };

    struct PoseSearchEntry {
        uint32_t ClipIndex = 0;
        uint32_t Flags = 0;
        float SampleTime = 0.0f;
        float ClipDuration = 0.0f;
        float CostBias = 0.0f;
        float ParamX = 0.0f; // M64-E0.1 BlendSpace parameter X
        float ParamY = 0.0f; // M64-E0.1 BlendSpace parameter Y
        uint32_t EventTagHash = 0u; // M64B-B1.1 hashed PoseSearchWindowKind::Event tag
    };

    struct PoseSearchKDNode {
        uint32_t SplitDim = 0;
        float SplitValue = 0.0f;
        int32_t LeftChild = -1;
        int32_t RightChild = -1;
        uint32_t FirstEntry = 0;
        uint32_t EntryCount = 0;

        bool IsLeaf() const noexcept { return LeftChild < 0 && RightChild < 0; }
    };

    enum class MotionMatchInterruptMode : uint32_t {
        ForceInterrupt = 0,
        InterruptOnDatabaseChange = 1,
        InterruptOnCostThreshold = 2,
        NeverInterruptDuringBlockWindow = 3
    };

    /// Zero-allocation per-channel cost breakdown telemetry for the last Motion Matching query.
    struct PoseSearchCostBreakdown {
        float TotalCost = 0.0f;
        float PastTrajectoryCost = 0.0f;
        float FutureTrajectoryCost = 0.0f;
        float PoseCost = 0.0f;
        float VelocityCost = 0.0f;
        float ContinuingBias = 0.0f;
        float ContinuingPoseCost = -1.0f;
        float WindowBias = 0.0f;
        uint32_t ActiveLayerCount = 0u;
        uint32_t CandidateEntryIndex = 0u;
        uint32_t CandidateClipIndex = 0u;
        bool BlockedByWindow = false;
        bool DatabaseChanged = false;
        bool Mirrored = false;
        bool Valid = false;
        float EventCost = 0.0f; // M64B-B1.1: BranchIn + EventTag cost adjustment
    };

    struct PoseSearchResult {
        bool Valid = false;
        bool Mirrored = false;
        bool IsBlendSpace = false;
        uint32_t EntryIndex = 0;
        uint32_t ClipIndex = 0;
        float SampleTime = 0.0f;
        float ParamX = 0.0f;
        float ParamY = 0.0f;
        float Cost = 0.0f;
        uint32_t NodesVisited = 0;
        uint32_t CandidatesEvaluated = 0;
    };

    /// M64B-C0.1: Zero-allocation candidate snapshot with reconstructed trajectory points for Rewind Debugger.
    struct PoseSearchTopKCandidate {
        bool Valid = false;
        bool Mirrored = false;
        bool IsBlendSpace = false;
        uint8_t PastCount = 0u;
        uint8_t FutureCount = 0u;
        uint32_t EntryIndex = 0u;
        uint32_t ClipIndex = 0u;
        float SampleTime = 0.0f;
        float TotalCost = 0.0f;
        PoseSearchCostBreakdown Breakdown{};
        std::array<glm::vec2, 3> PastPosXZ{};
        std::array<glm::vec2, 3> FuturePosXZ{};
        std::array<glm::vec2, 3> FutureFacingXZ{};
    };

    /// Compact, KD-tree indexed pose search database (KTDC domain 'POSE', section 'PSDB').
    /// Reports resident heap memory under MemoryDomain::PoseSearchDatabase and performs
    /// zero heap allocations during Query().
    class PoseSearchDatabase {
    public:
        PoseSearchDatabase() = default;
        KITE_API ~PoseSearchDatabase();

        KITE_API PoseSearchDatabase(const PoseSearchDatabase& other);
        KITE_API PoseSearchDatabase& operator=(const PoseSearchDatabase& other);
        KITE_API PoseSearchDatabase(PoseSearchDatabase&& other) noexcept;
        KITE_API PoseSearchDatabase& operator=(PoseSearchDatabase&& other) noexcept;

        KITE_API static bool BuildFromClips(
            const PoseSearchDatabaseDefinition& def,
            const Skeleton& rig,
            const std::vector<std::shared_ptr<const AnimationClip>>& clips,
            std::shared_ptr<PoseSearchDatabase>& outDb,
            std::string* outError = nullptr);

        KITE_API static bool BuildFromClipsWithSchema(
            const PoseSearchDatabaseDefinition& def,
            const PoseSearchSchemaDefinition& schema,
            const Skeleton& rig,
            const std::vector<std::shared_ptr<const AnimationClip>>& clips,
            std::shared_ptr<PoseSearchDatabase>& outDb,
            std::string* outError = nullptr,
            const MirrorDataTable* mirrorTable = nullptr);

        /// M64-E0.1: Builds a PoseSearchDatabase indexing both AnimationClips and BlendSpace1D/2D grids.
        KITE_API static bool BuildFromClipsAndBlendSpacesWithSchema(
            const PoseSearchDatabaseDefinition& def,
            const PoseSearchSchemaDefinition& schema,
            const Skeleton& rig,
            const std::vector<std::shared_ptr<const AnimationClip>>& clips,
            const std::vector<std::vector<std::shared_ptr<const AnimationClip>>>& blendSpacePointClips,
            std::shared_ptr<PoseSearchDatabase>& outDb,
            std::string* outError = nullptr,
            const MirrorDataTable* mirrorTable = nullptr);

        /// M64-E0.1: Zero-allocation evaluation of an indexed BlendSpace1D/2D entry inside BlendStack.
        KITE_API bool EvaluateBlendSpacePose(uint32_t bsIndex,
                                             float paramX,
                                             float paramY,
                                             float timeSeconds,
                                             bool loop,
                                             const Skeleton& rig,
                                             AnimationPose& outPose) const noexcept;

        /// M64-E0.2: Builds optional PCA+IVF-PQ index over current normalized feature matrix.
        KITE_API bool BuildPCAPQIndex(std::string* outError = nullptr);
        PoseSearchIndexMode GetIndexMode() const noexcept { return m_IndexMode; }
        const std::shared_ptr<const PoseSearchPCAPQIndex>& GetPCAPQIndex() const noexcept { return m_PCAPQIndex; }
        size_t GetBlendSpaceCount() const noexcept { return m_BlendSpaces.size(); }
        const std::vector<PoseSearchBlendSpaceRuntime>& GetBlendSpaces() const noexcept { return m_BlendSpaces; }

        KITE_API PoseSearchResult Query(const PoseSearchQuery& query,
                                        uint32_t currentClipIndex = UINT32_MAX,
                                        float currentTime = 0.0f,
                                        PoseSearchCostBreakdown* outBreakdown = nullptr,
                                        bool currentMirrored = false) const noexcept;

        KITE_API PoseSearchResult QueryLinear(const PoseSearchQuery& query,
                                              uint32_t currentClipIndex = UINT32_MAX,
                                              float currentTime = 0.0f,
                                              PoseSearchCostBreakdown* outBreakdown = nullptr,
                                              bool currentMirrored = false) const noexcept;

        /// M64B-C0.1: Zero-allocation Top-K candidate search with reconstructed trajectories for Rewind Debugger.
        KITE_API uint32_t QueryTopK(const PoseSearchQuery& query,
                                    uint32_t currentClipIndex,
                                    float currentTime,
                                    bool currentMirrored,
                                    PoseSearchTopKCandidate* outCandidates,
                                    uint32_t maxK) const noexcept;

        KITE_API bool EvaluateContinuingPoseCost(const PoseSearchQuery& query,
                                                 uint32_t currentClipIndex,
                                                 float currentTime,
                                                 bool currentMirrored,
                                                 float& outRawCost,
                                                 float& outBiasedCost) const noexcept;

        void SetRuntimeMirrorTable(std::shared_ptr<const MirrorDataTable> mirrorTable) noexcept {
            m_RuntimeMirrorTable = std::move(mirrorTable);
        }
        const std::shared_ptr<const MirrorDataTable>& GetRuntimeMirrorTable() const noexcept {
            return m_RuntimeMirrorTable;
        }

        KITE_API bool SerializeToKTDC(const SHA256Digest& productKey,
                                      std::vector<uint8_t>& outBytes,
                                      std::string* outError = nullptr) const;

        KITE_API static bool DeserializeFromKTDC(std::span<const uint8_t> bytes,
                                                 std::shared_ptr<PoseSearchDatabase>& outDb,
                                                 std::string* outError = nullptr);

        KITE_API bool ExtractRawMeanAndVariance(
            std::array<double, kMaxPoseSearchFeatureDim>& outMean,
            std::array<double, kMaxPoseSearchFeatureDim>& outVariance,
            uint64_t& outSampleCount) const noexcept;

        KITE_API bool ReNormalizeWithSharedStats(
            const PoseSearchNormalizationStats& stats,
            std::string* outError = nullptr);

        void SetNormalizationSetRef(std::string ref) { m_NormalizationSetRef = std::move(ref); }
        const std::string& GetNormalizationSetRef() const noexcept { return m_NormalizationSetRef; }
        const std::array<float, kMaxPoseSearchFeatureDim>& GetFeatureMeans() const noexcept { return m_FeatureMeans; }
        const std::array<float, kMaxPoseSearchFeatureDim>& GetFeatureInvStdWeight() const noexcept { return m_FeatureInvStdWeight; }

        const std::string& GetName() const noexcept { return m_Name; }
        const std::string& GetCompatibilitySignature() const noexcept { return m_CompatibilitySignature; }
        const std::string& GetMirrorDataTableRef() const noexcept { return m_MirrorDataTableRef; }
        const std::vector<std::string>& GetClipRefs() const noexcept { return m_ClipRefs; }
        const std::vector<PoseSearchEntry>& GetEntries() const noexcept { return m_Entries; }
        const std::vector<PoseSearchKDNode>& GetKDNodes() const noexcept { return m_KDNodes; }
        const PoseSearchSchemaDefinition& GetSchema() const noexcept { return m_Schema; }
        uint32_t GetFeatureDim() const noexcept { return m_FeatureDim; }
        float GetMinEntryCostBias() const noexcept { return m_MinEntryCostBias; }
        size_t GetEntryCount() const noexcept { return m_Entries.size(); }
        size_t GetClipCount() const noexcept { return m_ClipRefs.size(); }
        size_t GetKDNodeCount() const noexcept { return m_KDNodes.size(); }
        float GetSampleRate() const noexcept { return m_SampleRate; }
        float GetContinuingPoseBias() const noexcept { return m_ContinuingPoseBias; }
        float GetInertializeDuration() const noexcept { return m_InertializeDuration; }
        uint64_t GetMemoryUsageBytes() const noexcept { return m_TrackedTelemetryBytes; }
        bool IsEmpty() const noexcept { return m_Entries.empty() || m_KDNodes.empty(); }

    private:
        struct RawSample {
            PoseSearchEntry Entry;
            std::array<float, kMaxPoseSearchFeatureDim> Features{};
        };

        void BuildKDTreeRecursive(int32_t nodeIdx, uint32_t first, uint32_t count);
        void NormalizeQuery(const PoseSearchQuery& query,
                            std::array<float, kMaxPoseSearchFeatureDim>& outVec,
                            std::array<uint8_t, kMaxPoseSearchFeatureDim>& outMask,
                            bool usePoseFeatures) const noexcept;
        void RebuildDimCostBuckets() noexcept;
        void FillCostBreakdown(const std::array<float, kMaxPoseSearchFeatureDim>& qNorm,
                               const std::array<uint8_t, kMaxPoseSearchFeatureDim>& qMask,
                               uint32_t currentClipIndex,
                               float currentTime,
                               bool currentMirrored,
                               const PoseSearchResult& res,
                               PoseSearchCostBreakdown& outBreakdown) const noexcept;
        void UpdateTelemetryAccounting() noexcept;
        void ReleaseTelemetryAccounting() noexcept;
        uint64_t ComputeResidentByteSize() const noexcept;

        std::string m_Name;
        std::string m_CompatibilitySignature;
        std::string m_NormalizationSetRef;
        std::string m_MirrorDataTableRef;
        std::vector<std::string> m_ClipRefs;
        PoseSearchSchemaDefinition m_Schema{};
        uint32_t m_FeatureDim = kPoseFeatureDim;
        float m_SampleRate = 30.0f;
        float m_TrajectoryWeight = 1.5f;
        float m_PoseWeight = 1.0f;
        float m_VelocityWeight = 0.75f;
        float m_ContinuingPoseBias = -0.15f;
        float m_MinEntryCostBias = 0.0f;
        float m_InertializeDuration = 0.2f;

        std::array<float, kMaxPoseSearchFeatureDim> m_FeatureMeans{};
        std::array<float, kMaxPoseSearchFeatureDim> m_FeatureInvStdWeight{};
        std::array<uint8_t, kMaxPoseSearchFeatureDim> m_DimIsTrajectory{};
        std::array<uint8_t, kMaxPoseSearchFeatureDim> m_DimCostBucket{}; // 0=PastTraj,1=FutureTraj,2=Pose,3=Vel
        std::vector<PoseSearchEntry> m_Entries;
        std::vector<float> m_NormalizedFeatures; // m_Entries.size() * m_FeatureDim
        std::vector<PoseSearchKDNode> m_KDNodes;
        std::vector<PoseSearchBlendSpaceRuntime> m_BlendSpaces;
        PoseSearchIndexMode m_IndexMode = PoseSearchIndexMode::KDTree;
        std::shared_ptr<const PoseSearchPCAPQIndex> m_PCAPQIndex;
        std::shared_ptr<const MirrorDataTable> m_RuntimeMirrorTable;
        uint64_t m_TrackedTelemetryBytes = 0;
    };

} // namespace Kite
