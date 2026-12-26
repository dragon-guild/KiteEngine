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

#include <Kite/PoseSearchDatabase.hpp>
#include <Kite/PoseSearchPCAPQ.hpp>
#include <Kite/PoseSearchSIMD.hpp>
#include <Kite/AnimationPose.hpp>
#include <Kite/MemoryTelemetry.hpp>
#include <Kite/SectionedBinaryContainer.hpp>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <numeric>

namespace Kite {
namespace {

    constexpr uint32_t kKDLeafSize = 16u;
    constexpr float kContinuingTimeTolerance = 0.10f;

    bool IsContinuingPose(const PoseSearchEntry& entry,
                          uint32_t currentClipIndex,
                          float currentTime,
                          bool currentMirrored) noexcept {
        if (entry.ClipIndex != currentClipIndex) {
            return false;
        }
        const bool entryMirrored = (entry.Flags & kPoseEntryFlagMirrored) != 0u;
        if (entryMirrored != currentMirrored) {
            return false;
        }
        if (entry.ClipDuration > 1e-4f && (entry.Flags & kPoseEntryFlagLooping) != 0u) {
            float curT = std::fmod(currentTime, entry.ClipDuration);
            if (curT < 0.0f) curT += entry.ClipDuration;
            float dt = std::abs(entry.SampleTime - curT);
            dt = std::min(dt, entry.ClipDuration - dt);
            return dt <= kContinuingTimeTolerance;
        }
        return std::abs(entry.SampleTime - currentTime) <= kContinuingTimeTolerance;
    }

    bool EvaluateEntryFilterAndBias(const PoseSearchEntry& entry,
                                    const PoseSearchQuery* q,
                                    bool isCont,
                                    float& outExtraBias) noexcept {
        outExtraBias = 0.0f;
        if ((entry.Flags & kPoseEntryFlagBlockTransition) != 0u && !isCont) {
            return false;
        }
        if (!q) return true;
        if (q->BranchInOnly && !isCont && (entry.Flags & kPoseEntryFlagBranchIn) == 0u) {
            return false;
        }
        if (q->RequireEventTag && q->DesiredEventTagHash != 0u && entry.EventTagHash != q->DesiredEventTagHash) {
            return false;
        }
        if ((entry.Flags & kPoseEntryFlagBranchIn) != 0u) {
            outExtraBias += q->BranchInCostBias;
        }
        if (q->DesiredEventTagHash != 0u && entry.EventTagHash == q->DesiredEventTagHash) {
            outExtraBias += q->EventCostBias;
        }
        return true;
    }

    float SignedYawDeltaXZ(const glm::vec2& fromFwd, const glm::vec2& toFwd) noexcept {
        return std::atan2(toFwd.x * fromFwd.y - toFwd.y * fromFwd.x, glm::dot(fromFwd, toFwd));
    }

    glm::vec2 RotateFwdXZByYaw(const glm::vec2& fwd, float yawRad) noexcept {
        const float c = std::cos(yawRad);
        const float s = std::sin(yawRad);
        const glm::vec2 r(c * fwd.x + s * fwd.y, -s * fwd.x + c * fwd.y);
        const float lenSq = glm::dot(r, r);
        return (lenSq > 1e-8f) ? (r / std::sqrt(lenSq)) : glm::vec2(0.0f, 1.0f);
    }

    bool IsFiniteF(float v) noexcept { return std::isfinite(v); }
    bool IsFiniteV2(const glm::vec2& v) noexcept { return std::isfinite(v.x) && std::isfinite(v.y); }
    bool IsFiniteV3(const glm::vec3& v) noexcept { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); }

    bool ValidateQueryFinite(const PoseSearchQuery& q) noexcept {
        for (size_t i = 0; i < 3; ++i) {
            if (!IsFiniteV2(q.TrajectoryPosXZ[i]) || !IsFiniteV2(q.TrajectoryFacingXZ[i])) {
                return false;
            }
        }
        if (q.HasPastTrajectory) {
            const uint32_t pn = std::min(q.PastTrajectoryCount, kMaxPoseSearchTrajectorySamples);
            for (uint32_t i = 0; i < pn; ++i) {
                if (!IsFiniteF(q.PastTrajectoryOffsets[i]) ||
                    !IsFiniteV2(q.PastTrajectoryPosXZ[i]) ||
                    !IsFiniteV2(q.PastTrajectoryFacingXZ[i]) ||
                    (q.HasTrajectoryVelocity && !IsFiniteV2(q.PastTrajectoryVelXZ[i]))) {
                    return false;
                }
            }
        }
        if (q.FutureTrajectoryCount > 0u) {
            const uint32_t fn = std::min(q.FutureTrajectoryCount, kMaxPoseSearchTrajectorySamples);
            for (uint32_t i = 0; i < fn; ++i) {
                if (!IsFiniteF(q.FutureTrajectoryOffsets[i]) ||
                    !IsFiniteV2(q.FutureTrajectoryPosXZ[i]) ||
                    !IsFiniteV2(q.FutureTrajectoryFacingXZ[i]) ||
                    (q.HasTrajectoryVelocity && !IsFiniteV2(q.FutureTrajectoryVelXZ[i]))) {
                    return false;
                }
            }
        }
        if (q.HasCustomSchemaSamples) {
            const uint32_t bn = std::min(q.BoneSampleCount, kMaxPoseSearchBones);
            for (uint32_t i = 0; i < bn; ++i) {
                if (!IsFiniteV3(q.BonePositions[i]) ||
                    !IsFiniteV3(q.BoneVelocities[i]) ||
                    !IsFiniteV2(q.BoneHeadingsXZ[i])) {
                    return false;
                }
            }
        }
        return IsFiniteV3(q.LeftFootPos) && IsFiniteV3(q.RightFootPos) &&
               IsFiniteV3(q.LeftFootVel) && IsFiniteV3(q.RightFootVel) &&
               IsFiniteV3(q.PelvisVel) && IsFiniteF(q.GaitPhase);
    }

    int ResolveBoneByPreferredName(const Skeleton& rig, const std::string& preferred, std::initializer_list<const char*> fallbacks) {
        if (!preferred.empty()) {
            const int idx = rig.FindBoneIndex(preferred);
            if (idx >= 0) return idx;
        }
        for (const char* name : fallbacks) {
            const int idx = rig.FindBoneIndex(name);
            if (idx >= 0) return idx;
        }
        return -1;
    }

    int ResolveSchemaBone(const Skeleton& rig, const std::string& name) {
        if (name.empty()) return -1;
        const int direct = rig.FindBoneIndex(name);
        if (direct >= 0) return direct;
        if (name == "Hips" || name == "Pelvis" || name == "pelvis" || name == "hips") {
            return ResolveBoneByPreferredName(rig, name, { "pelvis", "Hips", "Pelvis", "hips", "Root" });
        }
        if (name == "LeftFoot" || name == "foot_l" || name == "Foot_L" || name == "L_Foot") {
            return ResolveBoneByPreferredName(rig, name, { "foot_l", "LeftFoot", "Foot_L", "L_Foot" });
        }
        if (name == "RightFoot" || name == "foot_r" || name == "Foot_R" || name == "R_Foot") {
            return ResolveBoneByPreferredName(rig, name, { "foot_r", "RightFoot", "Foot_R", "R_Foot" });
        }
        return -1;
    }

    glm::mat3 OrthonormalizeUpper3x3(const glm::mat4& m) {
        glm::vec3 c0(m[0]), c1(m[1]), c2(m[2]);
        const float l0 = glm::length(c0), l1 = glm::length(c1), l2 = glm::length(c2);
        c0 = (l0 > 1e-6f) ? (c0 / l0) : glm::vec3(1.0f, 0.0f, 0.0f);
        c1 = (l1 > 1e-6f) ? (c1 / l1) : glm::vec3(0.0f, 1.0f, 0.0f);
        c2 = (l2 > 1e-6f) ? (c2 / l2) : glm::vec3(0.0f, 0.0f, 1.0f);
        return glm::mat3(c0, c1, c2);
    }

    glm::vec2 ForwardXZRelativeToBind(const glm::mat4& curMat, const glm::mat4& bindMat) {
        const glm::mat3 rCur = OrthonormalizeUpper3x3(curMat);
        const glm::mat3 rBind = OrthonormalizeUpper3x3(bindMat);
        const glm::mat3 rDelta = rCur * glm::transpose(rBind);
        const glm::vec3 fwd = rDelta * glm::vec3(0.0f, 0.0f, 1.0f);
        glm::vec2 h(fwd.x, fwd.z);
        const float lenSq = glm::dot(h, h);
        if (lenSq < 1e-8f) return glm::vec2(0.0f, 1.0f);
        return h / std::sqrt(lenSq);
    }

    glm::vec2 RotateXZIntoFrame(const glm::vec2& worldVec, const glm::vec2& frameFwd) {
        const glm::vec2 right(frameFwd.y, -frameFwd.x);
        return glm::vec2(glm::dot(worldVec, right), glm::dot(worldVec, frameFwd));
    }

    glm::vec3 RotateVec3ByFrameYaw(const glm::vec3& worldVec, const glm::vec2& frameFwd) {
        const glm::vec2 rotatedXZ = RotateXZIntoFrame(glm::vec2(worldVec.x, worldVec.z), frameFwd);
        return glm::vec3(rotatedXZ.x, worldVec.y, rotatedXZ.y);
    }

    // Interpolate a trajectory sample at targetOffset from an ordered or unordered set of (offset, pos, fwd).
    void SampleQueryTrajectory(float targetOffset,
                               const PoseSearchQuery& query,
                               glm::vec2& outPosXZ,
                               glm::vec2& outFacingXZ) noexcept {
        auto evalFromSeries = [&](uint32_t count,
                                  const std::array<float, kMaxPoseSearchTrajectorySamples>& offsets,
                                  const std::array<glm::vec2, kMaxPoseSearchTrajectorySamples>& posArr,
                                  const std::array<glm::vec2, kMaxPoseSearchTrajectorySamples>& facArr,
                                  bool includeOriginAtZero) -> bool {
            if (count == 0u) return false;
            const uint32_t n = std::min(count, kMaxPoseSearchTrajectorySamples);
            // Exact hit first.
            for (uint32_t i = 0; i < n; ++i) {
                if (std::abs(offsets[i] - targetOffset) < 1e-3f) {
                    outPosXZ = posArr[i];
                    outFacingXZ = facArr[i];
                    return true;
                }
            }
            // Bracket targetOffset with nearest <= and >= samples (optionally anchored at t=0).
            bool hasLo = false, hasHi = false;
            float loT = 0.0f, hiT = 0.0f;
            glm::vec2 loP(0.0f), hiP(0.0f);
            glm::vec2 loF(0.0f, 1.0f), hiF(0.0f, 1.0f);

            auto consider = [&](float t, const glm::vec2& p, const glm::vec2& f) {
                if (t <= targetOffset && (!hasLo || t > loT)) {
                    hasLo = true; loT = t; loP = p; loF = f;
                }
                if (t >= targetOffset && (!hasHi || t < hiT)) {
                    hasHi = true; hiT = t; hiP = p; hiF = f;
                }
            };
            if (includeOriginAtZero) {
                consider(0.0f, glm::vec2(0.0f), glm::vec2(0.0f, 1.0f));
            }
            for (uint32_t i = 0; i < n; ++i) {
                consider(offsets[i], posArr[i], facArr[i]);
            }
            if (hasLo && hasHi && (hiT - loT) > 1e-5f) {
                const float a = std::clamp((targetOffset - loT) / (hiT - loT), 0.0f, 1.0f);
                outPosXZ = glm::mix(loP, hiP, a);
                const glm::vec2 f = glm::mix(loF, hiF, a);
                const float lenSq = glm::dot(f, f);
                outFacingXZ = (lenSq > 1e-8f) ? (f / std::sqrt(lenSq)) : loF;
                return true;
            }
            if (hasLo) { outPosXZ = loP; outFacingXZ = loF; return true; }
            if (hasHi) { outPosXZ = hiP; outFacingXZ = hiF; return true; }
            return false;
        };

        if (targetOffset < 0.0f) {
            if (query.HasPastTrajectory &&
                evalFromSeries(query.PastTrajectoryCount, query.PastTrajectoryOffsets,
                               query.PastTrajectoryPosXZ, query.PastTrajectoryFacingXZ, true)) {
                return;
            }
            outPosXZ = glm::vec2(0.0f);
            outFacingXZ = glm::vec2(0.0f, 1.0f);
            return;
        }

        if (query.FutureTrajectoryCount > 0u &&
            evalFromSeries(query.FutureTrajectoryCount, query.FutureTrajectoryOffsets,
                           query.FutureTrajectoryPosXZ, query.FutureTrajectoryFacingXZ, true)) {
            return;
        }

        // Fallback to legacy 3-sample future trajectory {0.3, 0.6, 1.0}.
        std::array<float, kMaxPoseSearchTrajectorySamples> legOff{};
        std::array<glm::vec2, kMaxPoseSearchTrajectorySamples> legPos{};
        std::array<glm::vec2, kMaxPoseSearchTrajectorySamples> legFac{};
        for (size_t i = 0; i < 3; ++i) {
            legOff[i] = kPoseTrajectoryHorizons[i];
            legPos[i] = query.TrajectoryPosXZ[i];
            legFac[i] = query.TrajectoryFacingXZ[i];
        }
        if (!evalFromSeries(3u, legOff, legPos, legFac, true)) {
            outPosXZ = glm::vec2(0.0f);
            outFacingXZ = glm::vec2(0.0f, 1.0f);
        }
    }

    glm::vec2 SampleQueryTrajectoryVelocity(float targetOffset, const PoseSearchQuery& query) noexcept {
        auto evalVelSeries = [&](uint32_t count,
                                 const std::array<float, kMaxPoseSearchTrajectorySamples>& offsets,
                                 const std::array<glm::vec2, kMaxPoseSearchTrajectorySamples>& vels,
                                 glm::vec2& outVel) -> bool {
            if (count == 0u) return false;
            const uint32_t n = std::min(count, kMaxPoseSearchTrajectorySamples);
            for (uint32_t i = 0u; i < n; ++i) {
                if (std::abs(offsets[i] - targetOffset) < 1e-3f) {
                    outVel = vels[i];
                    return true;
                }
            }
            bool hasLo = false, hasHi = false;
            float loT = 0.0f, hiT = 0.0f;
            glm::vec2 loV(0.0f), hiV(0.0f);
            for (uint32_t i = 0u; i < n; ++i) {
                if (offsets[i] <= targetOffset && (!hasLo || offsets[i] > loT)) {
                    hasLo = true; loT = offsets[i]; loV = vels[i];
                }
                if (offsets[i] >= targetOffset && (!hasHi || offsets[i] < hiT)) {
                    hasHi = true; hiT = offsets[i]; hiV = vels[i];
                }
            }
            if (hasLo && hasHi && (hiT - loT) > 1e-5f) {
                outVel = glm::mix(loV, hiV, std::clamp((targetOffset - loT) / (hiT - loT), 0.0f, 1.0f));
                return true;
            }
            if (hasLo) { outVel = loV; return true; }
            if (hasHi) { outVel = hiV; return true; }
            return false;
        };

        if (query.HasTrajectoryVelocity) {
            glm::vec2 v(0.0f);
            if (targetOffset < 0.0f && query.HasPastTrajectory &&
                evalVelSeries(query.PastTrajectoryCount, query.PastTrajectoryOffsets, query.PastTrajectoryVelXZ, v)) {
                return v;
            }
            if (targetOffset >= 0.0f && query.FutureTrajectoryCount > 0u &&
                evalVelSeries(query.FutureTrajectoryCount, query.FutureTrajectoryOffsets, query.FutureTrajectoryVelXZ, v)) {
                return v;
            }
        }

        // Centered finite-difference fallback from position trajectory.
        constexpr float kDt = 0.05f;
        glm::vec2 p0(0.0f), p1(0.0f), fTmp(0.0f, 1.0f);
        SampleQueryTrajectory(targetOffset - kDt, query, p0, fTmp);
        SampleQueryTrajectory(targetOffset + kDt, query, p1, fTmp);
        return (p1 - p0) / (2.0f * kDt);
    }

    struct BinaryWriteHelper {
        std::vector<uint8_t> Bytes;
        void U32(uint32_t v) {
            const size_t off = Bytes.size();
            Bytes.resize(off + 4u);
            std::memcpy(Bytes.data() + off, &v, 4u);
        }
        void I32(int32_t v) {
            const size_t off = Bytes.size();
            Bytes.resize(off + 4u);
            std::memcpy(Bytes.data() + off, &v, 4u);
        }
        void F32(float v) {
            const size_t off = Bytes.size();
            Bytes.resize(off + 4u);
            std::memcpy(Bytes.data() + off, &v, 4u);
        }
        void Str(const std::string& s) {
            U32(static_cast<uint32_t>(s.size()));
            if (!s.empty()) {
                const size_t off = Bytes.size();
                Bytes.resize(off + s.size());
                std::memcpy(Bytes.data() + off, s.data(), s.size());
            }
        }
    };

    struct BinaryReadHelper {
        std::span<const uint8_t> Data;
        size_t Pos = 0;
        bool Good = true;

        uint32_t U32() {
            if (!Good || Pos + 4u > Data.size()) { Good = false; return 0u; }
            uint32_t v = 0u;
            std::memcpy(&v, Data.data() + Pos, 4u);
            Pos += 4u;
            return v;
        }
        int32_t I32() {
            if (!Good || Pos + 4u > Data.size()) { Good = false; return -1; }
            int32_t v = -1;
            std::memcpy(&v, Data.data() + Pos, 4u);
            Pos += 4u;
            return v;
        }
        float F32() {
            if (!Good || Pos + 4u > Data.size()) { Good = false; return 0.0f; }
            float v = 0.0f;
            std::memcpy(&v, Data.data() + Pos, 4u);
            Pos += 4u;
            return v;
        }
        std::string Str() {
            const uint32_t len = U32();
            if (!Good || len > 1024u * 1024u || Pos + len > Data.size()) { Good = false; return {}; }
            std::string s(reinterpret_cast<const char*>(Data.data() + Pos), len);
            Pos += len;
            return s;
        }
    };

} // namespace

    bool PoseSearchDatabaseDefinition::Validate(std::vector<std::string>* outErrors) const {
        bool valid = true;
        auto err = [&](const std::string& msg) {
            valid = false;
            if (outErrors) outErrors->push_back("PoseSearchDatabase '" + Name + "': " + msg);
        };
        if (SchemaVersion != 1u) err("Unsupported SchemaVersion");
        if (Id.empty()) err("Id cannot be empty");
        if (Name.empty()) err("Name cannot be empty");
        if (SkeletonRef.empty()) err("SkeletonRef cannot be empty");
        if (!IsFiniteF(SampleRate) || SampleRate <= 0.0f || SampleRate > 240.0f) err("SampleRate must be in (0, 240]");
        if (!IsFiniteF(TrajectoryWeight) || TrajectoryWeight < 0.0f) err("TrajectoryWeight must be finite >= 0");
        if (!IsFiniteF(PoseWeight) || PoseWeight < 0.0f) err("PoseWeight must be finite >= 0");
        if (!IsFiniteF(VelocityWeight) || VelocityWeight < 0.0f) err("VelocityWeight must be finite >= 0");
        if (!IsFiniteF(ContinuingPoseBias)) err("ContinuingPoseBias must be finite");
        if (!IsFiniteF(InertializeDuration) || InertializeDuration < 0.0f) err("InertializeDuration must be finite >= 0");
        if (ClipRefs.empty() && BlendSpaces.empty()) err("ClipRefs or BlendSpaces must contain at least one entry");
        for (size_t i = 0; i < ClipRefs.size(); ++i) {
            if (ClipRefs[i].empty()) err("ClipRefs[" + std::to_string(i) + "] cannot be empty");
        }
        return valid;
    }

    PoseSearchDatabase::~PoseSearchDatabase() { ReleaseTelemetryAccounting(); }

    PoseSearchDatabase::PoseSearchDatabase(const PoseSearchDatabase& other)
        : m_Name(other.m_Name),
          m_CompatibilitySignature(other.m_CompatibilitySignature),
          m_NormalizationSetRef(other.m_NormalizationSetRef),
          m_MirrorDataTableRef(other.m_MirrorDataTableRef),
          m_ClipRefs(other.m_ClipRefs),
          m_Schema(other.m_Schema),
          m_FeatureDim(other.m_FeatureDim),
          m_SampleRate(other.m_SampleRate),
          m_TrajectoryWeight(other.m_TrajectoryWeight),
          m_PoseWeight(other.m_PoseWeight),
          m_VelocityWeight(other.m_VelocityWeight),
          m_ContinuingPoseBias(other.m_ContinuingPoseBias),
          m_MinEntryCostBias(other.m_MinEntryCostBias),
          m_InertializeDuration(other.m_InertializeDuration),
          m_FeatureMeans(other.m_FeatureMeans),
          m_FeatureInvStdWeight(other.m_FeatureInvStdWeight),
          m_DimIsTrajectory(other.m_DimIsTrajectory),
          m_DimCostBucket(other.m_DimCostBucket),
          m_Entries(other.m_Entries),
          m_NormalizedFeatures(other.m_NormalizedFeatures),
          m_KDNodes(other.m_KDNodes),
          m_BlendSpaces(other.m_BlendSpaces),
          m_IndexMode(other.m_IndexMode),
          m_PCAPQIndex(other.m_PCAPQIndex),
          m_RuntimeMirrorTable(other.m_RuntimeMirrorTable),
          m_TrackedTelemetryBytes(0) {
        UpdateTelemetryAccounting();
    }

    PoseSearchDatabase& PoseSearchDatabase::operator=(const PoseSearchDatabase& other) {
        if (this == &other) return *this;
        ReleaseTelemetryAccounting();
        m_Name = other.m_Name;
        m_CompatibilitySignature = other.m_CompatibilitySignature;
        m_NormalizationSetRef = other.m_NormalizationSetRef;
        m_MirrorDataTableRef = other.m_MirrorDataTableRef;
        m_ClipRefs = other.m_ClipRefs;
        m_Schema = other.m_Schema;
        m_FeatureDim = other.m_FeatureDim;
        m_SampleRate = other.m_SampleRate;
        m_TrajectoryWeight = other.m_TrajectoryWeight;
        m_PoseWeight = other.m_PoseWeight;
        m_VelocityWeight = other.m_VelocityWeight;
        m_ContinuingPoseBias = other.m_ContinuingPoseBias;
        m_MinEntryCostBias = other.m_MinEntryCostBias;
        m_InertializeDuration = other.m_InertializeDuration;
        m_FeatureMeans = other.m_FeatureMeans;
        m_FeatureInvStdWeight = other.m_FeatureInvStdWeight;
        m_DimIsTrajectory = other.m_DimIsTrajectory;
        m_DimCostBucket = other.m_DimCostBucket;
        m_Entries = other.m_Entries;
        m_NormalizedFeatures = other.m_NormalizedFeatures;
        m_KDNodes = other.m_KDNodes;
        m_BlendSpaces = other.m_BlendSpaces;
        m_IndexMode = other.m_IndexMode;
        m_PCAPQIndex = other.m_PCAPQIndex;
        m_RuntimeMirrorTable = other.m_RuntimeMirrorTable;
        UpdateTelemetryAccounting();
        return *this;
    }

    PoseSearchDatabase::PoseSearchDatabase(PoseSearchDatabase&& other) noexcept
        : m_Name(std::move(other.m_Name)),
          m_CompatibilitySignature(std::move(other.m_CompatibilitySignature)),
          m_NormalizationSetRef(std::move(other.m_NormalizationSetRef)),
          m_MirrorDataTableRef(std::move(other.m_MirrorDataTableRef)),
          m_ClipRefs(std::move(other.m_ClipRefs)),
          m_Schema(std::move(other.m_Schema)),
          m_FeatureDim(other.m_FeatureDim),
          m_SampleRate(other.m_SampleRate),
          m_TrajectoryWeight(other.m_TrajectoryWeight),
          m_PoseWeight(other.m_PoseWeight),
          m_VelocityWeight(other.m_VelocityWeight),
          m_ContinuingPoseBias(other.m_ContinuingPoseBias),
          m_MinEntryCostBias(other.m_MinEntryCostBias),
          m_InertializeDuration(other.m_InertializeDuration),
          m_FeatureMeans(other.m_FeatureMeans),
          m_FeatureInvStdWeight(other.m_FeatureInvStdWeight),
          m_DimIsTrajectory(other.m_DimIsTrajectory),
          m_DimCostBucket(other.m_DimCostBucket),
          m_Entries(std::move(other.m_Entries)),
          m_NormalizedFeatures(std::move(other.m_NormalizedFeatures)),
          m_KDNodes(std::move(other.m_KDNodes)),
          m_BlendSpaces(std::move(other.m_BlendSpaces)),
          m_IndexMode(other.m_IndexMode),
          m_PCAPQIndex(std::move(other.m_PCAPQIndex)),
          m_RuntimeMirrorTable(std::move(other.m_RuntimeMirrorTable)),
          m_TrackedTelemetryBytes(other.m_TrackedTelemetryBytes) {
        other.m_TrackedTelemetryBytes = 0;
    }

    PoseSearchDatabase& PoseSearchDatabase::operator=(PoseSearchDatabase&& other) noexcept {
        if (this == &other) return *this;
        ReleaseTelemetryAccounting();
        m_Name = std::move(other.m_Name);
        m_CompatibilitySignature = std::move(other.m_CompatibilitySignature);
        m_NormalizationSetRef = std::move(other.m_NormalizationSetRef);
        m_MirrorDataTableRef = std::move(other.m_MirrorDataTableRef);
        m_ClipRefs = std::move(other.m_ClipRefs);
        m_Schema = std::move(other.m_Schema);
        m_FeatureDim = other.m_FeatureDim;
        m_SampleRate = other.m_SampleRate;
        m_TrajectoryWeight = other.m_TrajectoryWeight;
        m_PoseWeight = other.m_PoseWeight;
        m_VelocityWeight = other.m_VelocityWeight;
        m_ContinuingPoseBias = other.m_ContinuingPoseBias;
        m_MinEntryCostBias = other.m_MinEntryCostBias;
        m_InertializeDuration = other.m_InertializeDuration;
        m_FeatureMeans = other.m_FeatureMeans;
        m_FeatureInvStdWeight = other.m_FeatureInvStdWeight;
        m_DimIsTrajectory = other.m_DimIsTrajectory;
        m_DimCostBucket = other.m_DimCostBucket;
        m_Entries = std::move(other.m_Entries);
        m_NormalizedFeatures = std::move(other.m_NormalizedFeatures);
        m_KDNodes = std::move(other.m_KDNodes);
        m_BlendSpaces = std::move(other.m_BlendSpaces);
        m_IndexMode = other.m_IndexMode;
        m_PCAPQIndex = std::move(other.m_PCAPQIndex);
        m_RuntimeMirrorTable = std::move(other.m_RuntimeMirrorTable);
        m_TrackedTelemetryBytes = other.m_TrackedTelemetryBytes;
        other.m_TrackedTelemetryBytes = 0;
        return *this;
    }

    uint64_t PoseSearchDatabase::ComputeResidentByteSize() const noexcept {
        uint64_t bytes = sizeof(PoseSearchDatabase);
        bytes += static_cast<uint64_t>(m_Entries.capacity()) * sizeof(PoseSearchEntry);
        bytes += static_cast<uint64_t>(m_NormalizedFeatures.capacity()) * sizeof(float);
        bytes += static_cast<uint64_t>(m_KDNodes.capacity()) * sizeof(PoseSearchKDNode);
        for (const auto& s : m_ClipRefs) bytes += static_cast<uint64_t>(s.capacity());
        return bytes;
    }

    void PoseSearchDatabase::UpdateTelemetryAccounting() noexcept {
        const uint64_t newBytes = ComputeResidentByteSize();
        if (newBytes == m_TrackedTelemetryBytes) return;
        auto& reg = MemoryTelemetryRegistry::Get();
        if (m_TrackedTelemetryBytes > 0) reg.RecordFree(MemoryDomain::PoseSearchDatabase, m_TrackedTelemetryBytes);
        if (newBytes > 0) reg.RecordAlloc(MemoryDomain::PoseSearchDatabase, newBytes);
        m_TrackedTelemetryBytes = newBytes;
    }

    void PoseSearchDatabase::ReleaseTelemetryAccounting() noexcept {
        if (m_TrackedTelemetryBytes > 0) {
            MemoryTelemetryRegistry::Get().RecordFree(MemoryDomain::PoseSearchDatabase, m_TrackedTelemetryBytes);
            m_TrackedTelemetryBytes = 0;
        }
    }

    bool PoseSearchDatabase::BuildFromClips(
        const PoseSearchDatabaseDefinition& def,
        const Skeleton& rig,
        const std::vector<std::shared_ptr<const AnimationClip>>& clips,
        std::shared_ptr<PoseSearchDatabase>& outDb,
        std::string* outError) {
        const PoseSearchSchemaDefinition legacySchema = PoseSearchSchemaDefinition::CreateLegacyM38Schema(
            def.PelvisBoneName, def.LeftFootBoneName, def.RightFootBoneName,
            def.TrajectoryWeight, def.PoseWeight, def.VelocityWeight);
        return BuildFromClipsWithSchema(def, legacySchema, rig, clips, outDb, outError);
    }

    bool PoseSearchDatabase::BuildFromClipsWithSchema(
        const PoseSearchDatabaseDefinition& def,
        const PoseSearchSchemaDefinition& schema,
        const Skeleton& rig,
        const std::vector<std::shared_ptr<const AnimationClip>>& clips,
        std::shared_ptr<PoseSearchDatabase>& outDb,
        std::string* outError,
        const MirrorDataTable* mirrorTable) {
        if (outError) outError->clear();
        auto fail = [&](const std::string& msg) {
            if (outError) *outError = msg;
            return false;
        };

        std::vector<std::string> valErrs;
        if (!def.Validate(&valErrs)) {
            return fail(valErrs.empty() ? "Invalid PoseSearchDatabaseDefinition" : valErrs.front());
        }
        if (!schema.Validate(&valErrs)) {
            return fail(valErrs.empty() ? "Invalid PoseSearchSchemaDefinition" : valErrs.front());
        }
        if (!rig.IsValid() || rig.GetBoneCount() == 0) {
            return fail("PoseSearchDatabase requires a valid non-empty skeleton");
        }
        if (clips.size() != def.ClipRefs.size()) {
            return fail("Resolved clip vector count does not match ClipRefs count");
        }

        const std::string rigSig = SkeletonDefinition::ComputeSignature(rig.GetBones());
        if (!def.CompatibilitySignature.empty() && def.CompatibilitySignature != rigSig) {
            return fail("PoseSearchDatabase rig CompatibilitySignature mismatch");
        }

        const uint32_t featureDim = schema.ComputeTotalFeatureDim();
        if (featureDim == 0u || featureDim > kMaxPoseSearchFeatureDim) {
            return fail("PoseSearchSchema feature dimension out of bounds");
        }

        std::vector<size_t> evalOrder;
        if (!rig.BuildEvaluationOrder(evalOrder)) {
            return fail("Failed building evaluation order for skeleton");
        }

        const size_t boneCount = rig.GetBoneCount();
        std::vector<BoneTransform> bindPose(boneCount);
        for (size_t i = 0; i < boneCount; ++i) {
            if (!rig.GetBones()[i].GetBindTransform(bindPose[i])) {
                bindPose[i] = BoneTransform::FromMatrix(rig.GetBones()[i].LocalTransform);
            }
        }
        AnimationPose bindPoseObj(boneCount);
        bindPoseObj.Transforms = bindPose;
        std::vector<glm::mat4> bindGlobals(boneCount, glm::mat4(1.0f));
        bindPoseObj.ComputeGlobalMatricesWithOrder(rig, evalOrder, bindGlobals);

        const int rootIdx = (rig.GetRootBoneIndex() >= 0) ? rig.GetRootBoneIndex() : 0;

        std::vector<int> chBoneIndices(schema.Channels.size(), -1);
        std::array<float, kMaxPoseSearchFeatureDim> dimWeight{};
        std::array<float, kMaxPoseSearchFeatureDim> dimMinStd{};
        std::array<uint8_t, kMaxPoseSearchFeatureDim> dimIsTraj{};
        uint32_t writeOff = 0u;
        for (size_t ci = 0; ci < schema.Channels.size(); ++ci) {
            const auto& ch = schema.Channels[ci];
            if (!ch.BoneName.empty()) {
                chBoneIndices[ci] = ResolveSchemaBone(rig, ch.BoneName);
            }
            const uint32_t dCount = ch.GetDimCount();
            const float minS = ch.GetEffectiveMinStdDev();
            const uint8_t isT = ch.IsTrajectoryChannel() ? 1u : 0u;
            for (uint32_t k = 0; k < dCount; ++k) {
                dimWeight[writeOff + k] = ch.Weight;
                dimMinStd[writeOff + k] = minS;
                dimIsTraj[writeOff + k] = isT;
            }
            writeOff += dCount;
        }

        auto db = std::make_shared<PoseSearchDatabase>();
        db->m_Name = def.Name;
        db->m_CompatibilitySignature = rigSig;
        db->m_NormalizationSetRef = def.NormalizationSetRef;
        db->m_MirrorDataTableRef = def.MirrorDataTableRef;
        db->m_ClipRefs = def.ClipRefs;
        db->m_Schema = schema;
        db->m_FeatureDim = featureDim;
        db->m_SampleRate = def.SampleRate;
        db->m_TrajectoryWeight = def.TrajectoryWeight;
        db->m_PoseWeight = def.PoseWeight;
        db->m_VelocityWeight = def.VelocityWeight;
        db->m_ContinuingPoseBias = def.ContinuingPoseBias;
        db->m_MinEntryCostBias = 0.0f;
        db->m_InertializeDuration = def.InertializeDuration;
        db->m_DimIsTrajectory = dimIsTraj;
        db->RebuildDimCostBuckets();

        std::vector<RawSample> rawSamples;
        AnimationPose poseA(boneCount), posePrev(boneCount), poseNext(boneCount), poseZero(boneCount), poseEnd(boneCount), poseFut(boneCount);
        AnimationPose mirTmp(boneCount);
        std::vector<glm::mat4> globA(boneCount), globPrev(boneCount), globNext(boneCount), globZero(boneCount), globEnd(boneCount), globFut(boneCount);

        const float dtVel = 1.0f / std::max(10.0f, def.SampleRate);
        const float step = 1.0f / std::max(1.0f, def.SampleRate);
        float minEntryCostBias = 0.0f;

        for (size_t cIdx = 0; cIdx < clips.size(); ++cIdx) {
            const auto& clip = clips[cIdx];
            if (!clip) return fail("Null clip at index " + std::to_string(cIdx));
            if (!clip->Validate(&rig, &valErrs)) {
                return fail(valErrs.empty() ? ("Clip invalid against rig at index " + std::to_string(cIdx)) : valErrs.front());
            }

            const PoseSearchClipMetadata meta = (cIdx < def.ClipMetadata.size())
                ? def.ClipMetadata[cIdx]
                : PoseSearchClipMetadata{};
            std::vector<int> boneToChannel;
            clip->BuildBoneChannelMap(rig, boneToChannel);

            const auto& rm = clip->GetRootMotion();
            int locoIdx = rootIdx;
            if (rm.Mode == RootMotionMode::LocomotionBone && !rm.LocomotionBone.empty()) {
                const int found = rig.FindBoneIndex(rm.LocomotionBone);
                if (found >= 0) locoIdx = found;
            } else if (rm.Mode == RootMotionMode::None) {
                if (rootIdx >= 0 && static_cast<size_t>(rootIdx) < boneCount &&
                    rig.GetBones()[static_cast<size_t>(rootIdx)].Name == "FBX_Node_0") {
                    const int fbxRoot = rig.FindBoneIndex("root");
                    if (fbxRoot >= 0) locoIdx = fbxRoot;
                }
            }

            const float duration = std::max(0.0f, clip->GetDuration());
            const uint32_t sampleCount = (duration > 1e-4f)
                ? std::max(1u, static_cast<uint32_t>(std::floor(duration / step + 0.5f)))
                : 1u;

            const bool canMirror = (mirrorTable != nullptr && mirrorTable->GetBoneCount() == boneCount);
            const bool doOriginal = (meta.MirrorPolicy != PoseSearchMirrorPolicy::MirroredOnly) || !canMirror;
            const bool doMirrored = canMirror &&
                (meta.MirrorPolicy == PoseSearchMirrorPolicy::MirroredOnly || meta.MirrorPolicy == PoseSearchMirrorPolicy::Both);

            const auto& psWindows = clip->GetPoseSearchWindows();
            std::array<bool, 2> mirrorPasses = { false, true };
            for (bool mirrored : mirrorPasses) {
                if (!mirrored && !doOriginal) continue;
                if (mirrored && !doMirrored) continue;

                auto sampleGlobalsAt = [&](float t, AnimationPose& tmpPose, std::vector<glm::mat4>& outGlob, bool loopClip) {
                    clip->SamplePosePrebound(t, rig, boneToChannel, bindPose, tmpPose, loopClip, nullptr);
                    if (mirrored) {
                        tmpPose.BindSkeleton(rig);
                        mirrorTable->MirrorPose(tmpPose, mirTmp);
                        mirTmp.ComputeGlobalMatricesWithOrder(rig, evalOrder, outGlob);
                    } else {
                        tmpPose.ComputeGlobalMatricesWithOrder(rig, evalOrder, outGlob);
                    }
                };
                const glm::mat4& locoBindMat = bindGlobals[static_cast<size_t>(locoIdx)];
                sampleGlobalsAt(0.0f, poseZero, globZero, false);
                sampleGlobalsAt(duration, poseEnd, globEnd, false);
                const glm::vec3 startPos = glm::vec3(globZero[static_cast<size_t>(locoIdx)][3]);
                const glm::vec3 endPos = glm::vec3(globEnd[static_cast<size_t>(locoIdx)][3]);
                const glm::vec2 startFwd = ForwardXZRelativeToBind(globZero[static_cast<size_t>(locoIdx)], locoBindMat);
                const glm::vec2 endFwd = ForwardXZRelativeToBind(globEnd[static_cast<size_t>(locoIdx)], locoBindMat);
                const glm::vec3 clipRootDelta = endPos - startPos;

                bool isLoopingClip = true;
                glm::vec3 startWorldVel(0.0f);
                glm::vec3 endWorldVel(0.0f);
                float wStart = 0.0f;
                float wEnd = 0.0f;
                if (duration > 1e-4f) {
                    const float dtBound = std::min(0.10f, duration * 0.25f);
                    sampleGlobalsAt(std::min(duration, dtBound), posePrev, globPrev, false);
                    sampleGlobalsAt(std::max(0.0f, duration - dtBound), poseNext, globNext, false);

                    const glm::vec3 posStartNext = glm::vec3(globPrev[static_cast<size_t>(locoIdx)][3]);
                    const glm::vec3 posEndPrev = glm::vec3(globNext[static_cast<size_t>(locoIdx)][3]);
                    const glm::vec2 fwdStartNext = ForwardXZRelativeToBind(globPrev[static_cast<size_t>(locoIdx)], locoBindMat);
                    const glm::vec2 fwdEndPrev = ForwardXZRelativeToBind(globNext[static_cast<size_t>(locoIdx)], locoBindMat);

                    const float invDtBound = 1.0f / std::max(1e-4f, dtBound);
                    startWorldVel = (posStartNext - startPos) * invDtBound;
                    startWorldVel.y = 0.0f;
                    endWorldVel = (endPos - posEndPrev) * invDtBound;
                    endWorldVel.y = 0.0f;

                    const glm::vec2 vStartLocal = RotateXZIntoFrame(glm::vec2(startWorldVel.x, startWorldVel.z), startFwd);
                    const glm::vec2 vEndLocal = RotateXZIntoFrame(glm::vec2(endWorldVel.x, endWorldVel.z), endFwd);
                    wStart = SignedYawDeltaXZ(startFwd, fwdStartNext) * invDtBound;
                    wEnd = SignedYawDeltaXZ(fwdEndPrev, endFwd) * invDtBound;

                    isLoopingClip = (glm::length(vStartLocal - vEndLocal) < 0.6f && std::abs(wStart - wEnd) < 0.5f);
                    if (glm::length(glm::vec2(startWorldVel.x, startWorldVel.z)) < 0.15f) startWorldVel = glm::vec3(0.0f);
                    if (glm::length(glm::vec2(endWorldVel.x, endWorldVel.z)) < 0.15f) endWorldVel = glm::vec3(0.0f);
                    if (std::abs(wStart) < 0.15f) wStart = 0.0f;
                    if (std::abs(wEnd) < 0.15f) wEnd = 0.0f;
                }
                if (meta.LoopOverride == PoseSearchLoopOverride::ForceLoop) isLoopingClip = true;
                else if (meta.LoopOverride == PoseSearchLoopOverride::ForceNonLoop) isLoopingClip = false;

                auto evalWorldTrajectoryAt = [&](float targetT, glm::vec3& outPos, glm::vec2& outFwdXZ) {
                    if (duration <= 1e-4f) {
                        outPos = startPos;
                        outFwdXZ = startFwd;
                        return;
                    }
                    if (isLoopingClip) {
                        const float wraps = std::floor(targetT / duration);
                        const float modT = targetT - wraps * duration;
                        sampleGlobalsAt(modT, poseFut, globFut, true);
                        outPos = glm::vec3(globFut[static_cast<size_t>(locoIdx)][3]) + clipRootDelta * wraps;
                        outFwdXZ = ForwardXZRelativeToBind(globFut[static_cast<size_t>(locoIdx)], locoBindMat);
                    } else if (targetT < 0.0f) {
                        outPos = startPos + startWorldVel * targetT;
                        outFwdXZ = RotateFwdXZByYaw(startFwd, wStart * targetT);
                    } else if (targetT <= duration) {
                        sampleGlobalsAt(targetT, poseFut, globFut, false);
                        outPos = glm::vec3(globFut[static_cast<size_t>(locoIdx)][3]);
                        outFwdXZ = ForwardXZRelativeToBind(globFut[static_cast<size_t>(locoIdx)], locoBindMat);
                    } else {
                        const float extraT = targetT - duration;
                        outPos = endPos + endWorldVel * extraT;
                        outFwdXZ = RotateFwdXZByYaw(endFwd, wEnd * extraT);
                    }
                };

                const uint32_t baseFlags = (isLoopingClip ? kPoseEntryFlagLooping : 0u) |
                                           (mirrored ? kPoseEntryFlagMirrored : 0u);
                const float exclEnd = (def.ExcludeEndSeconds > 1e-4f) ? def.ExcludeEndSeconds : 0.15f;
                const float maxSampleTime = (!isLoopingClip && duration > exclEnd + 0.15f) ? (duration - exclEnd) : duration;

                for (uint32_t s = 0; s < sampleCount; ++s) {
                    const float t = (sampleCount > 1u)
                        ? std::min(duration, static_cast<float>(s) * step)
                        : 0.0f;
                    if (!isLoopingClip && t > maxSampleTime) continue;

                    uint32_t entryFlags = baseFlags;
                    float entryBias = meta.CostBias;
                    uint32_t entryEventTagHash = 0u;
                    for (const auto& win : psWindows) {
                        if (t + 1e-4f >= win.StartTime && t <= win.EndTime + 1e-4f) {
                            if (win.Kind == PoseSearchWindowKind::BlockTransition) entryFlags |= kPoseEntryFlagBlockTransition;
                            else if (win.Kind == PoseSearchWindowKind::BranchIn) entryFlags |= kPoseEntryFlagBranchIn;
                            else if (win.Kind == PoseSearchWindowKind::ModifyCost) entryBias += win.CostBias;
                            else if (win.Kind == PoseSearchWindowKind::Event) {
                                entryFlags |= kPoseEntryFlagEvent;
                                entryEventTagHash = HashPoseSearchTag(win.Tag);
                                entryBias += win.CostBias;
                            }
                        }
                    }
                    minEntryCostBias = std::min(minEntryCostBias, entryBias);

                    sampleGlobalsAt(t, poseA, globA, false);
                    const float tPrev = (duration > 1e-4f) ? std::max(0.0f, t - dtVel) : 0.0f;
                    const float tNext = (duration > 1e-4f) ? std::min(duration, t + dtVel) : 0.0f;
                    sampleGlobalsAt(tPrev, posePrev, globPrev, false);
                    sampleGlobalsAt(tNext, poseNext, globNext, false);

                    const glm::mat4& locoMat = globA[static_cast<size_t>(locoIdx)];
                    const glm::vec3 basePos = glm::vec3(locoMat[3]);
                    const glm::vec2 baseFwd = ForwardXZRelativeToBind(locoMat, locoBindMat);
                    const float denom = std::max(1e-4f, (duration > 1e-4f) ? (tNext - tPrev) : 1.0f);

                    auto getJointWorldPos = [&](const std::vector<glm::mat4>& g, int idx) -> glm::vec3 {
                        return (idx >= 0 && static_cast<size_t>(idx) < g.size())
                            ? glm::vec3(g[static_cast<size_t>(idx)][3])
                            : basePos;
                    };

                    RawSample sample;
                    sample.Entry.ClipIndex = static_cast<uint32_t>(cIdx);
                    sample.Entry.Flags = entryFlags;
                    sample.Entry.SampleTime = t;
                    sample.Entry.ClipDuration = duration;
                    sample.Entry.CostBias = entryBias;
                    sample.Entry.EventTagHash = entryEventTagHash;

                    uint32_t fOff = 0u;
                    for (size_t ci = 0; ci < schema.Channels.size(); ++ci) {
                        const auto& ch = schema.Channels[ci];
                        const int bIdx = chBoneIndices[ci];
                        switch (ch.Kind) {
                            case PoseSearchChannelKind::TrajectoryPosition: {
                                glm::vec3 futPos(0.0f);
                                glm::vec2 futFwd(0.0f, 1.0f);
                                evalWorldTrajectoryAt(t + ch.TimeOffset, futPos, futFwd);
                                const glm::vec2 localDelta = RotateXZIntoFrame(glm::vec2(futPos.x - basePos.x, futPos.z - basePos.z), baseFwd);
                                sample.Features[fOff++] = localDelta.x;
                                sample.Features[fOff++] = localDelta.y;
                                break;
                            }
                            case PoseSearchChannelKind::TrajectoryFacing: {
                                glm::vec3 futPos(0.0f);
                                glm::vec2 futFwd(0.0f, 1.0f);
                                evalWorldTrajectoryAt(t + ch.TimeOffset, futPos, futFwd);
                                const glm::vec2 localFwd = RotateXZIntoFrame(futFwd, baseFwd);
                                sample.Features[fOff++] = localFwd.x;
                                sample.Features[fOff++] = localFwd.y;
                                break;
                            }
                            case PoseSearchChannelKind::TrajectoryVelocity: {
                                constexpr float kTrajVelDt = 1.0f / 30.0f;
                                glm::vec3 p0(0.0f), p1(0.0f);
                                glm::vec2 fTmp(0.0f, 1.0f);
                                evalWorldTrajectoryAt(t + ch.TimeOffset - kTrajVelDt, p0, fTmp);
                                evalWorldTrajectoryAt(t + ch.TimeOffset + kTrajVelDt, p1, fTmp);
                                const glm::vec2 worldVelXZ(
                                    (p1.x - p0.x) / (2.0f * kTrajVelDt),
                                    (p1.z - p0.z) / (2.0f * kTrajVelDt));
                                const glm::vec2 localVel = RotateXZIntoFrame(worldVelXZ, baseFwd);
                                sample.Features[fOff++] = localVel.x;
                                sample.Features[fOff++] = localVel.y;
                                break;
                            }
                            case PoseSearchChannelKind::BonePosition: {
                                const glm::vec3 localPos = RotateVec3ByFrameYaw(getJointWorldPos(globA, bIdx) - basePos, baseFwd);
                                sample.Features[fOff++] = localPos.x;
                                sample.Features[fOff++] = localPos.y;
                                sample.Features[fOff++] = localPos.z;
                                break;
                            }
                            case PoseSearchChannelKind::BoneVelocity: {
                                const glm::vec3 velWorld = (getJointWorldPos(globNext, bIdx) - getJointWorldPos(globPrev, bIdx)) / denom;
                                const glm::vec3 localVel = RotateVec3ByFrameYaw(velWorld, baseFwd);
                                sample.Features[fOff++] = localVel.x;
                                sample.Features[fOff++] = localVel.y;
                                sample.Features[fOff++] = localVel.z;
                                break;
                            }
                            case PoseSearchChannelKind::BoneHeading: {
                                glm::vec2 h(0.0f, 1.0f);
                                if (bIdx >= 0 && static_cast<size_t>(bIdx) < globA.size()) {
                                    const glm::vec2 worldH = ForwardXZRelativeToBind(globA[static_cast<size_t>(bIdx)], bindGlobals[static_cast<size_t>(bIdx)]);
                                    h = RotateXZIntoFrame(worldH, baseFwd);
                                }
                                sample.Features[fOff++] = h.x;
                                sample.Features[fOff++] = h.y;
                                break;
                            }
                            case PoseSearchChannelKind::Phase: {
                                sample.Features[fOff++] = (duration > 1e-4f) ? std::clamp(t / duration, 0.0f, 1.0f) : 0.0f;
                                break;
                            }
                            case PoseSearchChannelKind::RelativeActorPosition: {
                                sample.Features[fOff++] = 0.0f;
                                sample.Features[fOff++] = 0.0f;
                                sample.Features[fOff++] = 0.0f;
                                break;
                            }
                            case PoseSearchChannelKind::RelativeActorHeading: {
                                sample.Features[fOff++] = 0.0f;
                                sample.Features[fOff++] = 1.0f;
                                break;
                            }
                        }
                    }
                    rawSamples.push_back(sample);
                }
            }
        }
        db->m_MinEntryCostBias = minEntryCostBias;

        if (rawSamples.empty()) return fail("PoseSearchDatabase produced 0 pose samples");

        const size_t n = rawSamples.size();
        for (uint32_t d = 0; d < featureDim; ++d) {
            if (schema.NormalizationMode == PoseSearchNormalizationMode::PhysicalUnits) {
                db->m_FeatureMeans[d] = 0.0f;
                db->m_FeatureInvStdWeight[d] = dimWeight[d];
            } else {
                double sum = 0.0;
                for (size_t i = 0; i < n; ++i) sum += static_cast<double>(rawSamples[i].Features[d]);
                const double mean = sum / static_cast<double>(n);
                double var = 0.0;
                for (size_t i = 0; i < n; ++i) {
                    const double diff = static_cast<double>(rawSamples[i].Features[d]) - mean;
                    var += diff * diff;
                }
                const float stdDev = std::max(dimMinStd[d], static_cast<float>(std::sqrt(var / static_cast<double>(n))));
                db->m_FeatureMeans[d] = static_cast<float>(mean);
                db->m_FeatureInvStdWeight[d] = dimWeight[d] / stdDev;
            }
        }

        db->m_Entries.resize(n);
        db->m_NormalizedFeatures.resize(n * featureDim);
        for (size_t i = 0; i < n; ++i) {
            db->m_Entries[i] = rawSamples[i].Entry;
            float* dst = db->m_NormalizedFeatures.data() + i * featureDim;
            for (uint32_t d = 0; d < featureDim; ++d) {
                dst[d] = (rawSamples[i].Features[d] - db->m_FeatureMeans[d]) * db->m_FeatureInvStdWeight[d];
            }
        }

        db->m_KDNodes.reserve(std::max<size_t>(1u, (n * 2u) / kKDLeafSize + 4u));
        db->m_KDNodes.emplace_back();
        db->BuildKDTreeRecursive(0, 0u, static_cast<uint32_t>(n));
        if (def.IndexMode == PoseSearchIndexMode::PCA_PQ) {
            if (!db->BuildPCAPQIndex(outError)) {
                return false;
            }
        }
        db->UpdateTelemetryAccounting();

        outDb = std::move(db);
        return true;
    }

    void PoseSearchDatabase::BuildKDTreeRecursive(int32_t nodeIdx, uint32_t first, uint32_t count) {
        if (count <= kKDLeafSize) {
            m_KDNodes[static_cast<size_t>(nodeIdx)] = PoseSearchKDNode{ 0u, 0.0f, -1, -1, first, count };
            return;
        }

        const uint32_t dim = m_FeatureDim;
        uint32_t bestDim = 0u;
        float bestSpan = -1.0f;
        for (uint32_t d = 0; d < dim; ++d) {
            float lo = std::numeric_limits<float>::max();
            float hi = -std::numeric_limits<float>::max();
            for (uint32_t i = 0; i < count; ++i) {
                const float v = m_NormalizedFeatures[static_cast<size_t>(first + i) * dim + d];
                lo = std::min(lo, v);
                hi = std::max(hi, v);
            }
            const float span = hi - lo;
            if (span > bestSpan) {
                bestSpan = span;
                bestDim = d;
            }
        }

        if (bestSpan <= 1e-6f) {
            m_KDNodes[static_cast<size_t>(nodeIdx)] = PoseSearchKDNode{ 0u, 0.0f, -1, -1, first, count };
            return;
        }

        std::vector<uint32_t> perm(count);
        std::iota(perm.begin(), perm.end(), 0u);
        const uint32_t mid = count / 2u;
        std::nth_element(perm.begin(), perm.begin() + mid, perm.end(), [&](uint32_t a, uint32_t b) {
            return m_NormalizedFeatures[static_cast<size_t>(first + a) * dim + bestDim] <
                   m_NormalizedFeatures[static_cast<size_t>(first + b) * dim + bestDim];
        });

        std::vector<PoseSearchEntry> tmpEntries(count);
        std::vector<float> tmpFeatures(static_cast<size_t>(count) * dim);
        for (uint32_t i = 0; i < count; ++i) {
            const uint32_t src = first + perm[i];
            tmpEntries[i] = m_Entries[src];
            std::memcpy(tmpFeatures.data() + static_cast<size_t>(i) * dim,
                        m_NormalizedFeatures.data() + static_cast<size_t>(src) * dim,
                        dim * sizeof(float));
        }
        std::memcpy(m_Entries.data() + first, tmpEntries.data(), count * sizeof(PoseSearchEntry));
        std::memcpy(m_NormalizedFeatures.data() + static_cast<size_t>(first) * dim,
                    tmpFeatures.data(), static_cast<size_t>(count) * dim * sizeof(float));

        const float splitVal = m_NormalizedFeatures[static_cast<size_t>(first + mid) * dim + bestDim];
        const int32_t leftIdx = static_cast<int32_t>(m_KDNodes.size());
        m_KDNodes.emplace_back();
        const int32_t rightIdx = static_cast<int32_t>(m_KDNodes.size());
        m_KDNodes.emplace_back();

        m_KDNodes[static_cast<size_t>(nodeIdx)] = PoseSearchKDNode{ bestDim, splitVal, leftIdx, rightIdx, first, count };
        BuildKDTreeRecursive(leftIdx, first, mid);
        BuildKDTreeRecursive(rightIdx, first + mid, count - mid);
    }

    void PoseSearchDatabase::NormalizeQuery(const PoseSearchQuery& query,
                                            std::array<float, kMaxPoseSearchFeatureDim>& outVec,
                                            std::array<uint8_t, kMaxPoseSearchFeatureDim>& outMask,
                                            bool usePoseFeatures) const noexcept {
        std::array<float, kMaxPoseSearchFeatureDim> raw{};
        outMask.fill(0u);
        uint32_t bonePosSlot = 0u;
        uint32_t boneVelSlot = 0u;
        uint32_t boneHeadSlot = 0u;
        uint32_t fOff = 0u;

        if (!m_Schema.Channels.empty()) {
            for (const auto& ch : m_Schema.Channels) {
                const bool active = usePoseFeatures || ch.IsTrajectoryChannel();
                switch (ch.Kind) {
                    case PoseSearchChannelKind::TrajectoryPosition: {
                        glm::vec2 p(0.0f), f(0.0f, 1.0f);
                        SampleQueryTrajectory(ch.TimeOffset, query, p, f);
                        raw[fOff + 0] = p.x; raw[fOff + 1] = p.y;
                        outMask[fOff + 0] = active ? 1u : 0u;
                        outMask[fOff + 1] = active ? 1u : 0u;
                        fOff += 2u;
                        break;
                    }
                    case PoseSearchChannelKind::TrajectoryFacing: {
                        glm::vec2 p(0.0f), f(0.0f, 1.0f);
                        SampleQueryTrajectory(ch.TimeOffset, query, p, f);
                        raw[fOff + 0] = f.x; raw[fOff + 1] = f.y;
                        outMask[fOff + 0] = active ? 1u : 0u;
                        outMask[fOff + 1] = active ? 1u : 0u;
                        fOff += 2u;
                        break;
                    }
                    case PoseSearchChannelKind::TrajectoryVelocity: {
                        const glm::vec2 v = SampleQueryTrajectoryVelocity(ch.TimeOffset, query);
                        raw[fOff + 0] = v.x; raw[fOff + 1] = v.y;
                        outMask[fOff + 0] = active ? 1u : 0u;
                        outMask[fOff + 1] = active ? 1u : 0u;
                        fOff += 2u;
                        break;
                    }
                    case PoseSearchChannelKind::BonePosition: {
                        glm::vec3 bp(0.0f);
                        if (query.HasCustomSchemaSamples && bonePosSlot < query.BoneSampleCount) {
                            bp = query.BonePositions[bonePosSlot];
                        } else if (bonePosSlot == 0u) {
                            bp = query.LeftFootPos;
                        } else if (bonePosSlot == 1u) {
                            bp = query.RightFootPos;
                        }
                        ++bonePosSlot;
                        raw[fOff + 0] = bp.x; raw[fOff + 1] = bp.y; raw[fOff + 2] = bp.z;
                        outMask[fOff + 0] = active ? 1u : 0u;
                        outMask[fOff + 1] = active ? 1u : 0u;
                        outMask[fOff + 2] = active ? 1u : 0u;
                        fOff += 3u;
                        break;
                    }
                    case PoseSearchChannelKind::BoneVelocity: {
                        glm::vec3 bv(0.0f);
                        if (query.HasCustomSchemaSamples && boneVelSlot < query.BoneSampleCount) {
                            bv = query.BoneVelocities[boneVelSlot];
                        } else if (boneVelSlot == 0u) {
                            bv = query.LeftFootVel;
                        } else if (boneVelSlot == 1u) {
                            bv = query.RightFootVel;
                        } else if (boneVelSlot == 2u) {
                            bv = query.PelvisVel;
                        }
                        ++boneVelSlot;
                        raw[fOff + 0] = bv.x; raw[fOff + 1] = bv.y; raw[fOff + 2] = bv.z;
                        outMask[fOff + 0] = active ? 1u : 0u;
                        outMask[fOff + 1] = active ? 1u : 0u;
                        outMask[fOff + 2] = active ? 1u : 0u;
                        fOff += 3u;
                        break;
                    }
                    case PoseSearchChannelKind::BoneHeading: {
                        glm::vec2 bh(0.0f, 1.0f);
                        if (query.HasCustomSchemaSamples && boneHeadSlot < query.BoneSampleCount) {
                            bh = query.BoneHeadingsXZ[boneHeadSlot];
                        }
                        ++boneHeadSlot;
                        raw[fOff + 0] = bh.x; raw[fOff + 1] = bh.y;
                        outMask[fOff + 0] = active ? 1u : 0u;
                        outMask[fOff + 1] = active ? 1u : 0u;
                        fOff += 2u;
                        break;
                    }
                    case PoseSearchChannelKind::Phase: {
                        raw[fOff] = query.GaitPhase;
                        outMask[fOff] = active ? 1u : 0u;
                        ++fOff;
                        break;
                    }
                    case PoseSearchChannelKind::RelativeActorPosition: {
                        raw[fOff + 0] = query.HasRelativeActor ? query.RelativeActorPos.x : 0.0f;
                        raw[fOff + 1] = query.HasRelativeActor ? query.RelativeActorPos.y : 0.0f;
                        raw[fOff + 2] = query.HasRelativeActor ? query.RelativeActorPos.z : 0.0f;
                        const uint8_t m = query.HasRelativeActor ? 1u : 0u;
                        outMask[fOff + 0] = m; outMask[fOff + 1] = m; outMask[fOff + 2] = m;
                        fOff += 3u;
                        break;
                    }
                    case PoseSearchChannelKind::RelativeActorHeading: {
                        raw[fOff + 0] = query.HasRelativeActor ? query.RelativeActorHeadingXZ.x : 0.0f;
                        raw[fOff + 1] = query.HasRelativeActor ? query.RelativeActorHeadingXZ.y : 1.0f;
                        const uint8_t m = query.HasRelativeActor ? 1u : 0u;
                        outMask[fOff + 0] = m; outMask[fOff + 1] = m;
                        fOff += 2u;
                        break;
                    }
                }
            }
        } else {
            // Legacy v1 deserialized DB fallback (27 dims).
            for (size_t h = 0; h < 3; ++h) {
                raw[h * 2 + 0] = query.TrajectoryPosXZ[h].x;
                raw[h * 2 + 1] = query.TrajectoryPosXZ[h].y;
                raw[6 + h * 2 + 0] = query.TrajectoryFacingXZ[h].x;
                raw[6 + h * 2 + 1] = query.TrajectoryFacingXZ[h].y;
            }
            raw[12] = query.LeftFootPos.x;  raw[13] = query.LeftFootPos.y;  raw[14] = query.LeftFootPos.z;
            raw[15] = query.RightFootPos.x; raw[16] = query.RightFootPos.y; raw[17] = query.RightFootPos.z;
            raw[18] = query.LeftFootVel.x;  raw[19] = query.LeftFootVel.y;  raw[20] = query.LeftFootVel.z;
            raw[21] = query.RightFootVel.x; raw[22] = query.RightFootVel.y; raw[23] = query.RightFootVel.z;
            raw[24] = query.PelvisVel.x;    raw[25] = query.PelvisVel.y;    raw[26] = query.PelvisVel.z;
            for (uint32_t d = 0; d < std::min(m_FeatureDim, kPoseFeatureDim); ++d) {
                outMask[d] = (usePoseFeatures || d < 12u) ? 1u : 0u;
            }
        }

        for (uint32_t d = 0; d < m_FeatureDim; ++d) {
            outVec[d] = (raw[d] - m_FeatureMeans[d]) * m_FeatureInvStdWeight[d];
        }
    }

    void PoseSearchDatabase::RebuildDimCostBuckets() noexcept {
        m_DimCostBucket.fill(2u);
        if (!m_Schema.Channels.empty()) {
            uint32_t off = 0u;
            for (const auto& ch : m_Schema.Channels) {
                const uint32_t dCount = ch.GetDimCount();
                uint8_t bucket = 2u; // Pose
                if (ch.IsTrajectoryChannel()) {
                    bucket = (ch.TimeOffset < 0.0f) ? 0u : 1u; // Past / Future trajectory
                } else if (ch.Kind == PoseSearchChannelKind::BoneVelocity) {
                    bucket = 3u; // Velocity
                }
                for (uint32_t k = 0; k < dCount && (off + k) < kMaxPoseSearchFeatureDim; ++k) {
                    m_DimCostBucket[off + k] = bucket;
                }
                off += dCount;
            }
        } else {
            for (uint32_t d = 0; d < std::min(m_FeatureDim, kMaxPoseSearchFeatureDim); ++d) {
                if (d < 12u) m_DimCostBucket[d] = 1u;       // Future trajectory
                else if (d < 18u) m_DimCostBucket[d] = 2u;  // Foot positions
                else m_DimCostBucket[d] = 3u;               // Velocities
            }
        }
    }

    void PoseSearchDatabase::FillCostBreakdown(const std::array<float, kMaxPoseSearchFeatureDim>& qNorm,
                                               const std::array<uint8_t, kMaxPoseSearchFeatureDim>& qMask,
                                               uint32_t currentClipIndex,
                                               float currentTime,
                                               bool currentMirrored,
                                               const PoseSearchResult& res,
                                               PoseSearchCostBreakdown& outBreakdown) const noexcept {
        outBreakdown = PoseSearchCostBreakdown{};
        if (!res.Valid || res.EntryIndex >= m_Entries.size()) return;
        const PoseSearchEntry& entry = m_Entries[res.EntryIndex];
        const float* f = m_NormalizedFeatures.data() + static_cast<size_t>(res.EntryIndex) * m_FeatureDim;
        for (uint32_t d = 0; d < m_FeatureDim; ++d) {
            if (qMask[d] == 0u) continue;
            const float diff = f[d] - qNorm[d];
            const float sq = diff * diff;
            switch (m_DimCostBucket[d]) {
                case 0u: outBreakdown.PastTrajectoryCost += sq; break;
                case 1u: outBreakdown.FutureTrajectoryCost += sq; break;
                case 3u: outBreakdown.VelocityCost += sq; break;
                case 2u:
                default: outBreakdown.PoseCost += sq; break;
            }
        }
        const bool isCont = IsContinuingPose(entry, currentClipIndex, currentTime, currentMirrored);
        outBreakdown.ContinuingBias = isCont ? m_ContinuingPoseBias : 0.0f;
        outBreakdown.WindowBias = entry.CostBias;
        outBreakdown.TotalCost = res.Cost;
        outBreakdown.CandidateEntryIndex = res.EntryIndex;
        outBreakdown.CandidateClipIndex = res.ClipIndex;
        outBreakdown.Mirrored = res.Mirrored;
        outBreakdown.Valid = true;
    }

    bool PoseSearchDatabase::EvaluateContinuingPoseCost(const PoseSearchQuery& query,
                                                        uint32_t currentClipIndex,
                                                        float currentTime,
                                                        bool currentMirrored,
                                                        float& outRawCost,
                                                        float& outBiasedCost) const noexcept {
        outRawCost = -1.0f;
        outBiasedCost = -1.0f;
        if (currentClipIndex == UINT32_MAX || IsEmpty() || m_FeatureDim == 0u ||
            !ValidateQueryFinite(query) || !IsFiniteF(currentTime)) {
            return false;
        }
        std::array<float, kMaxPoseSearchFeatureDim> qNorm{};
        std::array<uint8_t, kMaxPoseSearchFeatureDim> qMask{};
        NormalizeQuery(query, qNorm, qMask, query.UsePoseFeatures);

        alignas(32) std::array<float, kMaxPoseSearchFeatureDim> qMaskF{};
        for (uint32_t d = 0u; d < m_FeatureDim; ++d) qMaskF[d] = (qMask[d] != 0u) ? 1.0f : 0.0f;
        const uint32_t dim = m_FeatureDim;
        const float* featBase = m_NormalizedFeatures.data();
        const float* qPtr = qNorm.data();
        float bestTimeDiff = 0.12f;
        bool found = false;
        float bestRaw = std::numeric_limits<float>::infinity();

        for (uint32_t idx = 0; idx < static_cast<uint32_t>(m_Entries.size()); ++idx) {
            const PoseSearchEntry& entry = m_Entries[idx];
            if (entry.ClipIndex != currentClipIndex) continue;
            if (((entry.Flags & kPoseEntryFlagMirrored) != 0u) != currentMirrored) continue;

            float dt = 0.0f;
            if (entry.ClipDuration > 1e-4f && (entry.Flags & kPoseEntryFlagLooping) != 0u) {
                float curT = std::fmod(currentTime, entry.ClipDuration);
                if (curT < 0.0f) curT += entry.ClipDuration;
                dt = std::abs(entry.SampleTime - curT);
                dt = std::min(dt, entry.ClipDuration - dt);
            } else {
                dt = std::abs(entry.SampleTime - currentTime);
            }
            if (dt > 0.12f) continue;
            if (!found || dt < bestTimeDiff) {
                const float* f = featBase + static_cast<size_t>(idx) * dim;
                const float raw = entry.CostBias + ComputeMaskedL2SqSIMD(f, qPtr, qMaskF.data(), dim);
                if (!found || dt < bestTimeDiff - 1e-4f || raw < bestRaw) {
                    bestTimeDiff = dt;
                    bestRaw = raw;
                    found = true;
                }
            }
        }
        if (!found) return false;
        outRawCost = bestRaw;
        outBiasedCost = bestRaw + m_ContinuingPoseBias;
        return true;
    }

    PoseSearchResult PoseSearchDatabase::Query(const PoseSearchQuery& query,
                                               uint32_t currentClipIndex,
                                               float currentTime,
                                               PoseSearchCostBreakdown* outBreakdown,
                                               bool currentMirrored) const noexcept {
        PoseSearchResult best{};
        if (outBreakdown) *outBreakdown = PoseSearchCostBreakdown{};
        if (IsEmpty() || m_FeatureDim == 0u || !ValidateQueryFinite(query) || !IsFiniteF(currentTime)) {
            return best;
        }

        std::array<float, kMaxPoseSearchFeatureDim> qNorm{};
        std::array<uint8_t, kMaxPoseSearchFeatureDim> qMask{};
        NormalizeQuery(query, qNorm, qMask, query.UsePoseFeatures);
        const uint32_t dim = m_FeatureDim;

        if (m_IndexMode == PoseSearchIndexMode::PCA_PQ && m_PCAPQIndex && query.UsePoseFeatures) {
            best = m_PCAPQIndex->Query(
                qNorm.data(),
                qMask.data(),
                m_Entries.data(),
                m_NormalizedFeatures.data(),
                static_cast<uint32_t>(m_Entries.size()),
                currentClipIndex,
                currentTime,
                m_ContinuingPoseBias,
                0u,
                0u,
                currentMirrored,
                &query);
            if (!best.Valid && (query.BranchInOnly || query.RequireEventTag)) {
                return QueryLinear(query, currentClipIndex, currentTime, outBreakdown, currentMirrored);
            }
            if (outBreakdown && best.Valid) {
                FillCostBreakdown(qNorm, qMask, currentClipIndex, currentTime, currentMirrored, best, *outBreakdown);
                float extraBias = 0.0f;
                const bool isCont = IsContinuingPose(m_Entries[best.EntryIndex], currentClipIndex, currentTime, currentMirrored);
                EvaluateEntryFilterAndBias(m_Entries[best.EntryIndex], &query, isCont, extraBias);
                outBreakdown->EventCost = extraBias;
            }
            return best;
        }

        const float queryNegSlack =
            ((query.BranchInCostBias < 0.0f) ? -query.BranchInCostBias : 0.0f) +
            ((query.EventCostBias < 0.0f && query.DesiredEventTagHash != 0u) ? -query.EventCostBias : 0.0f);
        const float biasSlack = ((m_ContinuingPoseBias < 0.0f) ? -m_ContinuingPoseBias : 0.0f) +
                                ((m_MinEntryCostBias < 0.0f) ? -m_MinEntryCostBias : 0.0f) +
                                queryNegSlack;

        best.Cost = std::numeric_limits<float>::infinity();

        struct StackItem {
            int32_t NodeIdx = 0;
            float LowerBoundSq = 0.0f;
        };
        std::array<StackItem, 64> stack{};
        int stackTop = 0;
        stack[stackTop++] = { 0, 0.0f };

        const float* featBase = m_NormalizedFeatures.data();
        const float* qPtr = qNorm.data();
        alignas(32) std::array<float, kMaxPoseSearchFeatureDim> qMaskF{};
        bool allMaskedIn = true;
        for (uint32_t d = 0u; d < dim; ++d) {
            const bool active = (qMask[d] != 0u);
            qMaskF[d] = active ? 1.0f : 0.0f;
            if (!active) allMaskedIn = false;
        }

        while (stackTop > 0) {
            const StackItem item = stack[--stackTop];
            if (item.LowerBoundSq > best.Cost + biasSlack) continue;
            if (item.NodeIdx < 0 || static_cast<size_t>(item.NodeIdx) >= m_KDNodes.size()) continue;
            ++best.NodesVisited;
            const PoseSearchKDNode& node = m_KDNodes[static_cast<size_t>(item.NodeIdx)];

            if (node.IsLeaf()) {
                const uint32_t endIdx = std::min(node.FirstEntry + node.EntryCount, static_cast<uint32_t>(m_Entries.size()));
                for (uint32_t idx = node.FirstEntry; idx < endIdx; ++idx) {
                    const PoseSearchEntry& entry = m_Entries[idx];
                    const bool isCont = IsContinuingPose(entry, currentClipIndex, currentTime, currentMirrored);
                    float extraBias = 0.0f;
                    if (!EvaluateEntryFilterAndBias(entry, &query, isCont, extraBias)) {
                        continue;
                    }
                    const float* f = featBase + static_cast<size_t>(idx) * dim;
                    float distSq = entry.CostBias + extraBias +
                                   (allMaskedIn
                                        ? ComputeL2SqSIMD(f, qPtr, dim)
                                        : ComputeMaskedL2SqSIMD(f, qPtr, qMaskF.data(), dim));
                    if (isCont) {
                        distSq += m_ContinuingPoseBias;
                    }
                    ++best.CandidatesEvaluated;
                    if (distSq < best.Cost) {
                        best.Cost = distSq;
                        best.Valid = true;
                        best.Mirrored = (entry.Flags & kPoseEntryFlagMirrored) != 0u;
                        best.IsBlendSpace = (entry.Flags & kPoseEntryFlagBlendSpace) != 0u;
                        best.EntryIndex = idx;
                        best.ClipIndex = entry.ClipIndex;
                        best.SampleTime = entry.SampleTime;
                        best.ParamX = entry.ParamX;
                        best.ParamY = entry.ParamY;
                    }
                }
                continue;
            }

            const bool splitActive = (node.SplitDim < dim) && (qMask[node.SplitDim] != 0u);
            const float diff = splitActive ? (qPtr[node.SplitDim] - node.SplitValue) : 0.0f;
            const bool goLeft = !splitActive || (diff <= 0.0f);
            const int32_t nearChild = goLeft ? node.LeftChild : node.RightChild;
            const int32_t farChild = goLeft ? node.RightChild : node.LeftChild;
            const float farBoundSq = std::max(item.LowerBoundSq, diff * diff);

            if (farChild >= 0 && farBoundSq <= best.Cost + biasSlack && stackTop < static_cast<int>(stack.size())) {
                stack[stackTop++] = { farChild, farBoundSq };
            }
            if (nearChild >= 0 && stackTop < static_cast<int>(stack.size())) {
                stack[stackTop++] = { nearChild, item.LowerBoundSq };
            }
        }
        if (outBreakdown && best.Valid) {
            FillCostBreakdown(qNorm, qMask, currentClipIndex, currentTime, currentMirrored, best, *outBreakdown);
            float extraBias = 0.0f;
            const bool isCont = IsContinuingPose(m_Entries[best.EntryIndex], currentClipIndex, currentTime, currentMirrored);
            EvaluateEntryFilterAndBias(m_Entries[best.EntryIndex], &query, isCont, extraBias);
            outBreakdown->EventCost = extraBias;
        }
        return best;
    }

    PoseSearchResult PoseSearchDatabase::QueryLinear(const PoseSearchQuery& query,
                                                     uint32_t currentClipIndex,
                                                     float currentTime,
                                                     PoseSearchCostBreakdown* outBreakdown,
                                                     bool currentMirrored) const noexcept {
        PoseSearchResult best{};
        if (outBreakdown) *outBreakdown = PoseSearchCostBreakdown{};
        const uint32_t dim = m_FeatureDim;
        if (m_Entries.empty() || dim == 0u || m_NormalizedFeatures.size() != m_Entries.size() * dim ||
            !ValidateQueryFinite(query) || !IsFiniteF(currentTime)) {
            return best;
        }

        std::array<float, kMaxPoseSearchFeatureDim> qNorm{};
        std::array<uint8_t, kMaxPoseSearchFeatureDim> qMask{};
        NormalizeQuery(query, qNorm, qMask, query.UsePoseFeatures);
        alignas(32) std::array<float, kMaxPoseSearchFeatureDim> qMaskF{};
        bool allMaskedIn = true;
        for (uint32_t d = 0u; d < dim; ++d) {
            const bool active = (qMask[d] != 0u);
            qMaskF[d] = active ? 1.0f : 0.0f;
            if (!active) allMaskedIn = false;
        }
        best.Cost = std::numeric_limits<float>::infinity();

        for (uint32_t idx = 0; idx < static_cast<uint32_t>(m_Entries.size()); ++idx) {
            const PoseSearchEntry& entry = m_Entries[idx];
            const bool isCont = IsContinuingPose(entry, currentClipIndex, currentTime, currentMirrored);
            float extraBias = 0.0f;
            if (!EvaluateEntryFilterAndBias(entry, &query, isCont, extraBias)) {
                continue;
            }
            const float* f = m_NormalizedFeatures.data() + static_cast<size_t>(idx) * dim;
            float distSq = entry.CostBias + extraBias +
                           (allMaskedIn
                                ? ComputeL2SqSIMD(f, qNorm.data(), dim)
                                : ComputeMaskedL2SqSIMD(f, qNorm.data(), qMaskF.data(), dim));
            if (isCont) {
                distSq += m_ContinuingPoseBias;
            }
            ++best.CandidatesEvaluated;
            if (distSq < best.Cost) {
                best.Cost = distSq;
                best.Valid = true;
                best.Mirrored = (entry.Flags & kPoseEntryFlagMirrored) != 0u;
                best.IsBlendSpace = (entry.Flags & kPoseEntryFlagBlendSpace) != 0u;
                best.EntryIndex = idx;
                best.ClipIndex = entry.ClipIndex;
                best.SampleTime = entry.SampleTime;
                best.ParamX = entry.ParamX;
                best.ParamY = entry.ParamY;
            }
        }
        if (outBreakdown && best.Valid) {
            FillCostBreakdown(qNorm, qMask, currentClipIndex, currentTime, currentMirrored, best, *outBreakdown);
            float extraBias = 0.0f;
            const bool isCont = IsContinuingPose(m_Entries[best.EntryIndex], currentClipIndex, currentTime, currentMirrored);
            EvaluateEntryFilterAndBias(m_Entries[best.EntryIndex], &query, isCont, extraBias);
            outBreakdown->EventCost = extraBias;
        }
        return best;
    }

    uint32_t PoseSearchDatabase::QueryTopK(const PoseSearchQuery& query,
                                           uint32_t currentClipIndex,
                                           float currentTime,
                                           bool currentMirrored,
                                           PoseSearchTopKCandidate* outCandidates,
                                           uint32_t maxK) const noexcept {
        if (!outCandidates || maxK == 0u || m_Entries.empty() || m_FeatureDim == 0u ||
            m_NormalizedFeatures.size() != m_Entries.size() * m_FeatureDim ||
            !ValidateQueryFinite(query) || !IsFiniteF(currentTime)) {
            return 0u;
        }
        const uint32_t capK = std::min<uint32_t>(maxK, 16u);
        std::array<float, kMaxPoseSearchFeatureDim> qNorm{};
        std::array<uint8_t, kMaxPoseSearchFeatureDim> qMask{};
        NormalizeQuery(query, qNorm, qMask, query.UsePoseFeatures);
        alignas(32) std::array<float, kMaxPoseSearchFeatureDim> qMaskF{};
        bool allMaskedIn = true;
        const uint32_t dim = m_FeatureDim;
        for (uint32_t d = 0u; d < dim; ++d) {
            const bool active = (qMask[d] != 0u);
            qMaskF[d] = active ? 1.0f : 0.0f;
            if (!active) allMaskedIn = false;
        }

        struct RankItem { float Cost; uint32_t EntryIdx; };
        std::array<RankItem, 16> top{};
        uint32_t count = 0u;
        float worstCost = std::numeric_limits<float>::infinity();
        uint32_t worstSlot = 0u;

        for (uint32_t idx = 0u; idx < static_cast<uint32_t>(m_Entries.size()); ++idx) {
            const PoseSearchEntry& entry = m_Entries[idx];
            const bool isCont = IsContinuingPose(entry, currentClipIndex, currentTime, currentMirrored);
            float extraBias = 0.0f;
            if (!EvaluateEntryFilterAndBias(entry, &query, isCont, extraBias)) {
                continue;
            }
            const float* f = m_NormalizedFeatures.data() + static_cast<size_t>(idx) * dim;
            float distSq = entry.CostBias + extraBias +
                           (allMaskedIn
                                ? ComputeL2SqSIMD(f, qNorm.data(), dim)
                                : ComputeMaskedL2SqSIMD(f, qNorm.data(), qMaskF.data(), dim));
            if (isCont) distSq += m_ContinuingPoseBias;

            if (count < capK) {
                top[count] = { distSq, idx };
                if (count == 0u || distSq > worstCost) { worstCost = distSq; worstSlot = count; }
                ++count;
            } else if (distSq < worstCost) {
                top[worstSlot] = { distSq, idx };
                worstCost = top[0].Cost;
                worstSlot = 0u;
                for (uint32_t s = 1u; s < count; ++s) {
                    if (top[s].Cost > worstCost) { worstCost = top[s].Cost; worstSlot = s; }
                }
            }
        }

        // Insertion sort ascending by cost (zero allocations).
        for (uint32_t i = 1u; i < count; ++i) {
            const RankItem key = top[i];
            uint32_t j = i;
            while (j > 0u && top[j - 1u].Cost > key.Cost) {
                top[j] = top[j - 1u];
                --j;
            }
            top[j] = key;
        }

        for (uint32_t i = 0u; i < count; ++i) {
            const uint32_t idx = top[i].EntryIdx;
            const PoseSearchEntry& entry = m_Entries[idx];
            PoseSearchTopKCandidate& cand = outCandidates[i];
            cand = PoseSearchTopKCandidate{};
            cand.Valid = true;
            cand.Mirrored = (entry.Flags & kPoseEntryFlagMirrored) != 0u;
            cand.IsBlendSpace = (entry.Flags & kPoseEntryFlagBlendSpace) != 0u;
            cand.EntryIndex = idx;
            cand.ClipIndex = entry.ClipIndex;
            cand.SampleTime = entry.SampleTime;
            cand.TotalCost = top[i].Cost;

            PoseSearchResult tmpRes{};
            tmpRes.Valid = true;
            tmpRes.EntryIndex = idx;
            tmpRes.ClipIndex = entry.ClipIndex;
            tmpRes.Mirrored = cand.Mirrored;
            tmpRes.Cost = top[i].Cost;
            FillCostBreakdown(qNorm, qMask, currentClipIndex, currentTime, currentMirrored, tmpRes, cand.Breakdown);
            const bool isCont = IsContinuingPose(entry, currentClipIndex, currentTime, currentMirrored);
            float extraBias = 0.0f;
            EvaluateEntryFilterAndBias(entry, &query, isCont, extraBias);
            cand.Breakdown.EventCost = extraBias;

            // Unnormalize candidate trajectory points from feature vector.
            const float* f = m_NormalizedFeatures.data() + static_cast<size_t>(idx) * dim;
            auto unnorm = [&](uint32_t d) noexcept -> float {
                if (d >= dim) return 0.0f;
                const float invW = m_FeatureInvStdWeight[d];
                return (std::abs(invW) > 1e-8f) ? (m_FeatureMeans[d] + f[d] / invW) : m_FeatureMeans[d];
            };
            if (!m_Schema.Channels.empty()) {
                uint32_t off = 0u;
                uint8_t futPosCount = 0u;
                uint8_t futFacCount = 0u;
                uint8_t pastPosCount = 0u;
                for (const auto& ch : m_Schema.Channels) {
                    const uint32_t dc = ch.GetDimCount();
                    if (ch.Kind == PoseSearchChannelKind::TrajectoryPosition && dc >= 2u) {
                        const glm::vec2 p(unnorm(off), unnorm(off + 1u));
                        if (ch.TimeOffset < 0.0f && pastPosCount < 3u) {
                            cand.PastPosXZ[pastPosCount++] = p;
                        } else if (ch.TimeOffset >= 0.0f && futPosCount < 3u) {
                            cand.FuturePosXZ[futPosCount++] = p;
                        }
                    } else if (ch.Kind == PoseSearchChannelKind::TrajectoryFacing && dc >= 2u) {
                        if (ch.TimeOffset >= 0.0f && futFacCount < 3u) {
                            cand.FutureFacingXZ[futFacCount++] = glm::vec2(unnorm(off), unnorm(off + 1u));
                        }
                    }
                    off += dc;
                }
                cand.PastCount = pastPosCount;
                cand.FutureCount = futPosCount;
            } else if (dim >= 12u) {
                cand.FutureCount = 3u;
                for (uint32_t h = 0u; h < 3u; ++h) {
                    cand.FuturePosXZ[h] = glm::vec2(unnorm(h * 2u), unnorm(h * 2u + 1u));
                    cand.FutureFacingXZ[h] = glm::vec2(unnorm(6u + h * 2u), unnorm(6u + h * 2u + 1u));
                }
            }
        }
        return count;
    }

    bool PoseSearchDatabase::ExtractRawMeanAndVariance(
        std::array<double, kMaxPoseSearchFeatureDim>& outMean,
        std::array<double, kMaxPoseSearchFeatureDim>& outVariance,
        uint64_t& outSampleCount) const noexcept {
        outMean.fill(0.0);
        outVariance.fill(0.0);
        outSampleCount = 0u;
        const size_t n = m_Entries.size();
        const uint32_t dim = m_FeatureDim;
        if (n == 0u || dim == 0u || dim > kMaxPoseSearchFeatureDim ||
            m_NormalizedFeatures.size() != n * dim) {
            return false;
        }
        outSampleCount = static_cast<uint64_t>(n);
        for (uint32_t d = 0u; d < dim; ++d) {
            const double oldMean = static_cast<double>(m_FeatureMeans[d]);
            const double oldInv = static_cast<double>(m_FeatureInvStdWeight[d]);
            if (std::abs(oldInv) <= 1e-8) {
                outMean[d] = oldMean;
                outVariance[d] = 0.0;
                continue;
            }
            const double invOldInv = 1.0 / oldInv;
            double sum = 0.0;
            for (size_t i = 0u; i < n; ++i) {
                const double raw = oldMean + static_cast<double>(m_NormalizedFeatures[i * dim + d]) * invOldInv;
                sum += raw;
            }
            const double mean = sum / static_cast<double>(n);
            double m2 = 0.0;
            for (size_t i = 0u; i < n; ++i) {
                const double raw = oldMean + static_cast<double>(m_NormalizedFeatures[i * dim + d]) * invOldInv;
                const double diff = raw - mean;
                m2 += diff * diff;
            }
            outMean[d] = mean;
            outVariance[d] = m2 / static_cast<double>(n);
        }
        return true;
    }

    bool PoseSearchDatabase::ReNormalizeWithSharedStats(
        const PoseSearchNormalizationStats& stats,
        std::string* outError) {
        if (outError) outError->clear();
        if (!stats.Valid || stats.FeatureDim != m_FeatureDim || m_Entries.empty() ||
            m_NormalizedFeatures.size() != m_Entries.size() * m_FeatureDim) {
            if (outError) *outError = "PoseSearchDatabase::ReNormalizeWithSharedStats dimension or state mismatch";
            return false;
        }
        const size_t n = m_Entries.size();
        const uint32_t dim = m_FeatureDim;
        for (uint32_t d = 0u; d < dim; ++d) {
            const double oldMean = static_cast<double>(m_FeatureMeans[d]);
            const double oldInv = static_cast<double>(m_FeatureInvStdWeight[d]);
            const double newMean = static_cast<double>(stats.FeatureMeans[d]);
            const double newInv = static_cast<double>(stats.FeatureInvStdWeight[d]);
            const bool canInvert = (std::abs(oldInv) > 1e-8);
            const double invOldInv = canInvert ? (1.0 / oldInv) : 0.0;
            for (size_t i = 0u; i < n; ++i) {
                const double raw = canInvert
                    ? (oldMean + static_cast<double>(m_NormalizedFeatures[i * dim + d]) * invOldInv)
                    : oldMean;
                m_NormalizedFeatures[i * dim + d] = static_cast<float>((raw - newMean) * newInv);
            }
            m_FeatureMeans[d] = stats.FeatureMeans[d];
            m_FeatureInvStdWeight[d] = stats.FeatureInvStdWeight[d];
        }

        m_KDNodes.clear();
        m_KDNodes.reserve(std::max<size_t>(1u, (n * 2u) / kKDLeafSize + 4u));
        m_KDNodes.emplace_back();
        BuildKDTreeRecursive(0, 0u, static_cast<uint32_t>(n));
        if (m_IndexMode == PoseSearchIndexMode::PCA_PQ) {
            if (!BuildPCAPQIndex(outError)) {
                return false;
            }
        }
        UpdateTelemetryAccounting();
        return true;
    }

    bool PoseSearchDatabase::SerializeToKTDC(const SHA256Digest& productKey,
                                             std::vector<uint8_t>& outBytes,
                                             std::string* outError) const {
        if (outError) outError->clear();
        if (m_NormalizedFeatures.size() != m_Entries.size() * m_FeatureDim) {
            if (outError) *outError = "Corrupt internal PoseSearchDatabase feature buffer";
            return false;
        }

        BinaryWriteHelper w;
        w.Str(m_Name);
        w.Str(m_CompatibilitySignature);
        w.Str(m_MirrorDataTableRef);
        w.F32(m_SampleRate);
        w.F32(m_TrajectoryWeight);
        w.F32(m_PoseWeight);
        w.F32(m_VelocityWeight);
        w.F32(m_ContinuingPoseBias);
        w.F32(m_MinEntryCostBias);
        w.F32(m_InertializeDuration);

        // Embedded schema metadata (v2).
        w.U32(m_FeatureDim);
        w.U32(static_cast<uint32_t>(m_Schema.NormalizationMode));
        w.U32(static_cast<uint32_t>(m_Schema.Channels.size()));
        for (const auto& ch : m_Schema.Channels) {
            w.U32(static_cast<uint32_t>(ch.Kind));
            w.F32(ch.TimeOffset);
            w.Str(ch.BoneName);
            w.F32(ch.Weight);
            w.F32(ch.MinStdDev);
        }

        w.U32(static_cast<uint32_t>(m_ClipRefs.size()));
        for (const auto& ref : m_ClipRefs) w.Str(ref);

        for (uint32_t d = 0; d < m_FeatureDim; ++d) w.F32(m_FeatureMeans[d]);
        for (uint32_t d = 0; d < m_FeatureDim; ++d) w.F32(m_FeatureInvStdWeight[d]);

        w.U32(static_cast<uint32_t>(m_Entries.size()));
        for (const auto& e : m_Entries) {
            w.U32(e.ClipIndex);
            w.U32(e.Flags);
            w.F32(e.SampleTime);
            w.F32(e.ClipDuration);
            w.F32(e.CostBias);
        }

        for (const float v : m_NormalizedFeatures) w.F32(v);

        w.U32(static_cast<uint32_t>(m_KDNodes.size()));
        for (const auto& n : m_KDNodes) {
            w.U32(n.SplitDim);
            w.F32(n.SplitValue);
            w.I32(n.LeftChild);
            w.I32(n.RightChild);
            w.U32(n.FirstEntry);
            w.U32(n.EntryCount);
        }

        std::vector<SectionedBinaryWriter::SectionInput> sections;
        sections.emplace_back();
        std::memcpy(sections[0].FourCC, kPoseSearchSectionFourCC, 4u);
        sections[0].SchemaVersion = kPoseSearchSchemaVersionV2;
        sections[0].Flags = KTDC_SECTION_MANDATORY;
        sections[0].Data = std::move(w.Bytes);

        // Optional BSPR section storing BlendSpace (ParamX, ParamY) per entry.
        bool anyBlendSpace = false;
        for (const auto& e : m_Entries) {
            if ((e.Flags & kPoseEntryFlagBlendSpace) != 0u) { anyBlendSpace = true; break; }
        }
        if (anyBlendSpace) {
            BinaryWriteHelper bw;
            bw.U32(static_cast<uint32_t>(m_Entries.size()));
            for (const auto& e : m_Entries) {
                bw.F32(e.ParamX);
                bw.F32(e.ParamY);
            }
            sections.emplace_back();
            std::memcpy(sections.back().FourCC, kPoseSearchBlendSpaceSectionFourCC, 4u);
            sections.back().SchemaVersion = 1u;
            sections.back().Flags = 0u;
            sections.back().Data = std::move(bw.Bytes);
        }

        // Optional PQPQ section storing PCA + IVF-PQ index (M64-E0.2).
        if (m_PCAPQIndex && m_PCAPQIndex->IsValid()) {
            std::vector<uint8_t> pqBytes;
            if (!m_PCAPQIndex->Serialize(pqBytes, outError)) {
                return false;
            }
            sections.emplace_back();
            std::memcpy(sections.back().FourCC, kPoseSearchPCAPQSectionFourCC, 4u);
            sections.back().SchemaVersion = 1u;
            sections.back().Flags = 0u;
            sections.back().Data = std::move(pqBytes);
        }

        // Optional NREF section storing NormalizationSetRef (M64B-A1.1).
        if (!m_NormalizationSetRef.empty()) {
            BinaryWriteHelper nw;
            nw.Str(m_NormalizationSetRef);
            sections.emplace_back();
            std::memcpy(sections.back().FourCC, kPoseSearchNormRefSectionFourCC, 4u);
            sections.back().SchemaVersion = 1u;
            sections.back().Flags = 0u;
            sections.back().Data = std::move(nw.Bytes);
        }

        // Optional EVNT section storing per-entry EventTagHash (M64B-B1.1).
        bool anyEventTag = false;
        for (const auto& e : m_Entries) {
            if (e.EventTagHash != 0u) { anyEventTag = true; break; }
        }
        if (anyEventTag) {
            BinaryWriteHelper ew;
            ew.U32(static_cast<uint32_t>(m_Entries.size()));
            for (const auto& e : m_Entries) {
                ew.U32(e.EventTagHash);
            }
            sections.emplace_back();
            std::memcpy(sections.back().FourCC, kPoseSearchEventSectionFourCC, 4u);
            sections.back().SchemaVersion = 1u;
            sections.back().Flags = 0u;
            sections.back().Data = std::move(ew.Bytes);
        }

        return SectionedBinaryWriter::Serialize(kPoseSearchKTDCDomain, productKey, sections, outBytes, 0u, outError);
    }

    bool PoseSearchDatabase::DeserializeFromKTDC(std::span<const uint8_t> bytes,
                                                 std::shared_ptr<PoseSearchDatabase>& outDb,
                                                 std::string* outError) {
        if (outError) outError->clear();
        auto fail = [&](const std::string& msg) {
            if (outError) *outError = msg;
            return false;
        };

        SectionedBinaryReader reader;
        if (!reader.Parse(bytes, kPoseSearchKTDCDomain, outError)) return false;

        std::span<const uint8_t> payload;
        uint32_t readVersion = kPoseSearchSchemaVersionV2;
        if (reader.ReadSection(kPoseSearchSectionFourCC, kPoseSearchSchemaVersionV2, payload, nullptr) !=
            SectionedBinaryReader::SectionReadStatus::Ok || payload.empty()) {
            readVersion = kPoseSearchSchemaVersion;
            if (reader.ReadSection(kPoseSearchSectionFourCC, kPoseSearchSchemaVersion, payload, outError) !=
                SectionedBinaryReader::SectionReadStatus::Ok || payload.empty()) {
                if (outError && outError->empty()) {
                    *outError = "Missing or invalid PSDB section in POSE KTDC payload";
                }
                return false;
            }
        }

        BinaryReadHelper r{ payload };
        auto db = std::make_shared<PoseSearchDatabase>();
        db->m_FeatureDim = kPoseFeatureDim;
        db->m_Name = r.Str();
        db->m_CompatibilitySignature = r.Str();
        if (readVersion >= 2u) {
            db->m_MirrorDataTableRef = r.Str();
        }
        db->m_SampleRate = r.F32();
        db->m_TrajectoryWeight = r.F32();
        db->m_PoseWeight = r.F32();
        db->m_VelocityWeight = r.F32();
        db->m_ContinuingPoseBias = r.F32();
        if (readVersion >= 2u) {
            db->m_MinEntryCostBias = r.F32();
        }
        db->m_InertializeDuration = r.F32();

        if (readVersion >= 2u) {
            db->m_FeatureDim = r.U32();
            if (!r.Good || db->m_FeatureDim == 0u || db->m_FeatureDim > kMaxPoseSearchFeatureDim) {
                return fail("Invalid PSDB v2 feature dimension");
            }
            const uint32_t normMode = r.U32();
            if (normMode > 1u) return fail("Invalid PSDB v2 normalization mode");
            db->m_Schema.NormalizationMode = static_cast<PoseSearchNormalizationMode>(normMode);
            const uint32_t chCount = r.U32();
            if (!r.Good || chCount > 64u) return fail("Invalid PSDB v2 schema channel count");
            db->m_Schema.Channels.resize(chCount);
            for (uint32_t i = 0; i < chCount; ++i) {
                const uint32_t k = r.U32();
                if (k > static_cast<uint32_t>(PoseSearchChannelKind::RelativeActorHeading)) return fail("Invalid PSDB v2 channel kind");
                db->m_Schema.Channels[i].Kind = static_cast<PoseSearchChannelKind>(k);
                db->m_Schema.Channels[i].TimeOffset = r.F32();
                db->m_Schema.Channels[i].BoneName = r.Str();
                db->m_Schema.Channels[i].Weight = r.F32();
                db->m_Schema.Channels[i].MinStdDev = r.F32();
            }
        }

        const uint32_t clipCount = r.U32();
        if (!r.Good || clipCount > 100000u) return fail("Invalid PSDB clip count");
        db->m_ClipRefs.resize(clipCount);
        for (uint32_t i = 0; i < clipCount; ++i) db->m_ClipRefs[i] = r.Str();

        for (uint32_t d = 0; d < db->m_FeatureDim; ++d) db->m_FeatureMeans[d] = r.F32();
        for (uint32_t d = 0; d < db->m_FeatureDim; ++d) db->m_FeatureInvStdWeight[d] = r.F32();

        const uint32_t entryCount = r.U32();
        if (!r.Good || entryCount > 2000000u) return fail("Invalid PSDB entry count");
        db->m_Entries.resize(entryCount);
        for (uint32_t i = 0; i < entryCount; ++i) {
            auto& e = db->m_Entries[i];
            e.ClipIndex = r.U32();
            e.Flags = r.U32();
            e.SampleTime = r.F32();
            e.ClipDuration = r.F32();
            if (readVersion >= 2u) {
                e.CostBias = r.F32();
                if (!IsFiniteF(e.CostBias)) return fail("Non-finite PSDB entry CostBias");
            }
            if (((e.Flags & kPoseEntryFlagBlendSpace) == 0u && e.ClipIndex >= clipCount) ||
                !IsFiniteF(e.SampleTime) || !IsFiniteF(e.ClipDuration)) {
                return fail("Corrupt PSDB entry metadata");
            }
        }

        const size_t featCount = static_cast<size_t>(entryCount) * db->m_FeatureDim;
        db->m_NormalizedFeatures.resize(featCount);
        for (size_t i = 0; i < featCount; ++i) {
            db->m_NormalizedFeatures[i] = r.F32();
            if (!IsFiniteF(db->m_NormalizedFeatures[i])) return fail("Non-finite PSDB feature");
        }

        const uint32_t nodeCount = r.U32();
        if (!r.Good || nodeCount > 2000000u) return fail("Invalid PSDB KD node count");
        db->m_KDNodes.resize(nodeCount);
        for (uint32_t i = 0; i < nodeCount; ++i) {
            auto& n = db->m_KDNodes[i];
            n.SplitDim = r.U32();
            n.SplitValue = r.F32();
            n.LeftChild = r.I32();
            n.RightChild = r.I32();
            n.FirstEntry = r.U32();
            n.EntryCount = r.U32();
            if (n.SplitDim >= db->m_FeatureDim || !IsFiniteF(n.SplitValue) ||
                n.LeftChild >= static_cast<int32_t>(nodeCount) ||
                n.RightChild >= static_cast<int32_t>(nodeCount) ||
                static_cast<size_t>(n.FirstEntry) + n.EntryCount > entryCount) {
                return fail("Corrupt PSDB KD node bounds");
            }
        }

        if (!r.Good) return fail("Truncated PSDB section");

        std::span<const uint8_t> bsprPayload;
        if (reader.ReadSection(kPoseSearchBlendSpaceSectionFourCC, 1u, bsprPayload, nullptr) ==
                SectionedBinaryReader::SectionReadStatus::Ok && !bsprPayload.empty()) {
            BinaryReadHelper br{ bsprPayload };
            const uint32_t paramCount = br.U32();
            if (br.Good && paramCount == entryCount) {
                for (uint32_t i = 0; i < entryCount; ++i) {
                    db->m_Entries[i].ParamX = br.F32();
                    db->m_Entries[i].ParamY = br.F32();
                }
            }
        }

        std::span<const uint8_t> pqpqPayload;
        if (reader.ReadSection(kPoseSearchPCAPQSectionFourCC, 1u, pqpqPayload, nullptr) ==
                SectionedBinaryReader::SectionReadStatus::Ok && !pqpqPayload.empty()) {
            std::shared_ptr<PoseSearchPCAPQIndex> pqIdx;
            if (PoseSearchPCAPQIndex::Deserialize(pqpqPayload, pqIdx, nullptr) && pqIdx) {
                db->m_PCAPQIndex = std::move(pqIdx);
                db->m_IndexMode = PoseSearchIndexMode::PCA_PQ;
            }
        }

        std::span<const uint8_t> nrefPayload;
        if (reader.ReadSection(kPoseSearchNormRefSectionFourCC, 1u, nrefPayload, nullptr) ==
                SectionedBinaryReader::SectionReadStatus::Ok && !nrefPayload.empty()) {
            BinaryReadHelper nr{ nrefPayload };
            const std::string ref = nr.Str();
            if (nr.Good) {
                db->m_NormalizationSetRef = ref;
            }
        }

        std::span<const uint8_t> evntPayload;
        if (reader.ReadSection(kPoseSearchEventSectionFourCC, 1u, evntPayload, nullptr) ==
                SectionedBinaryReader::SectionReadStatus::Ok && !evntPayload.empty()) {
            BinaryReadHelper er{ evntPayload };
            const uint32_t evCount = er.U32();
            if (er.Good && evCount == entryCount) {
                for (uint32_t i = 0; i < entryCount; ++i) {
                    db->m_Entries[i].EventTagHash = er.U32();
                }
            }
        }

        db->RebuildDimCostBuckets();
        db->UpdateTelemetryAccounting();
        outDb = std::move(db);
        return true;
    }

} // namespace Kite
