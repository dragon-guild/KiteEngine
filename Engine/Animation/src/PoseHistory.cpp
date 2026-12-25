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

#include <Kite/PoseHistory.hpp>
#include <algorithm>
#include <cmath>

namespace Kite {
namespace {

    glm::vec2 NormalizeXZSafe(const glm::vec2& v, const glm::vec2& fallback = glm::vec2(0.0f, 1.0f)) noexcept {
        const float lenSq = glm::dot(v, v);
        if (!std::isfinite(lenSq) || lenSq < 1e-8f) {
            return fallback;
        }
        return v / std::sqrt(lenSq);
    }

    glm::vec2 RotateXZIntoCharFrame(const glm::vec2& worldVecXZ, const glm::vec2& frameFwdXZ) noexcept {
        const glm::vec2 right(frameFwdXZ.y, -frameFwdXZ.x);
        return glm::vec2(glm::dot(worldVecXZ, right), glm::dot(worldVecXZ, frameFwdXZ));
    }

    glm::mat3 Orthonormalize3x3(const glm::mat4& m) noexcept {
        glm::vec3 c0(m[0]), c1(m[1]), c2(m[2]);
        const float l0 = glm::length(c0), l1 = glm::length(c1), l2 = glm::length(c2);
        c0 = (l0 > 1e-6f) ? (c0 / l0) : glm::vec3(1.0f, 0.0f, 0.0f);
        c1 = (l1 > 1e-6f) ? (c1 / l1) : glm::vec3(0.0f, 1.0f, 0.0f);
        c2 = (l2 > 1e-6f) ? (c2 / l2) : glm::vec3(0.0f, 0.0f, 1.0f);
        return glm::mat3(c0, c1, c2);
    }

    int ResolveBoneFallback(const Skeleton& rig, const std::string& name) noexcept {
        if (name.empty()) return -1;
        const int direct = rig.FindBoneIndex(name);
        if (direct >= 0) return direct;
        if (name == "Hips" || name == "Pelvis" || name == "pelvis" || name == "hips") {
            for (const char* n : { "pelvis", "Hips", "Pelvis", "hips", "Root" }) {
                const int idx = rig.FindBoneIndex(n);
                if (idx >= 0) return idx;
            }
        }
        if (name == "LeftFoot" || name == "foot_l" || name == "Foot_L" || name == "L_Foot") {
            for (const char* n : { "foot_l", "LeftFoot", "Foot_L", "L_Foot" }) {
                const int idx = rig.FindBoneIndex(n);
                if (idx >= 0) return idx;
            }
        }
        if (name == "RightFoot" || name == "foot_r" || name == "Foot_R" || name == "R_Foot") {
            for (const char* n : { "foot_r", "RightFoot", "Foot_R", "R_Foot" }) {
                const int idx = rig.FindBoneIndex(n);
                if (idx >= 0) return idx;
            }
        }
        return -1;
    }

} // namespace

    void PoseHistoryBuffer::Configure(const Skeleton& rig,
                                      std::span<const std::string> trackedBoneNames,
                                      float maxHistorySeconds,
                                      float sampleRateHz) {
        m_MaxHistorySeconds = std::clamp(maxHistorySeconds, 0.2f, 5.0f);
        const float rate = std::clamp(sampleRateHz, 10.0f, 120.0f);
        m_MinSampleInterval = 1.0f / rate;
        m_TrackedBoneCount = 0u;
        m_TrackedBoneIndices.fill(-1);
        for (auto& n : m_TrackedBoneNames) n.clear();
        for (auto& m : m_TrackedBindRotInv) m = glm::mat3(1.0f);

        const size_t boneCount = rig.GetBoneCount();
        std::vector<BoneTransform> bindPose(boneCount);
        for (size_t i = 0; i < boneCount; ++i) {
            if (!rig.GetBones()[i].GetBindTransform(bindPose[i])) {
                bindPose[i] = BoneTransform::FromMatrix(rig.GetBones()[i].LocalTransform);
            }
        }
        std::vector<size_t> evalOrder;
        std::vector<glm::mat4> bindGlobals(boneCount, glm::mat4(1.0f));
        if (boneCount > 0u && rig.BuildEvaluationOrder(evalOrder)) {
            AnimationPose bindObj(boneCount);
            bindObj.Transforms = bindPose;
            bindObj.ComputeGlobalMatricesWithOrder(rig, evalOrder, bindGlobals);
        }

        for (const auto& name : trackedBoneNames) {
            if (name.empty() || m_TrackedBoneCount >= kMaxPoseHistoryTrackedBones) continue;
            bool duplicate = false;
            for (uint32_t j = 0; j < m_TrackedBoneCount; ++j) {
                if (m_TrackedBoneNames[j] == name) {
                    duplicate = true;
                    break;
                }
            }
            if (duplicate) continue;
            const int bIdx = ResolveBoneFallback(rig, name);
            m_TrackedBoneIndices[m_TrackedBoneCount] = bIdx;
            m_TrackedBoneNames[m_TrackedBoneCount] = name;
            if (bIdx >= 0 && static_cast<size_t>(bIdx) < bindGlobals.size()) {
                m_TrackedBindRotInv[m_TrackedBoneCount] = glm::transpose(Orthonormalize3x3(bindGlobals[static_cast<size_t>(bIdx)]));
            }
            ++m_TrackedBoneCount;
        }

        m_TrackedAncestorChain.clear();
        m_BoneParentIds.assign(boneCount, -1);
        for (size_t i = 0; i < boneCount; ++i) {
            m_BoneParentIds[i] = rig.GetBones()[i].ParentID;
        }
        if (boneCount > 0u && m_TrackedBoneCount > 0u) {
            std::vector<uint8_t> needed(boneCount, 0u);
            for (uint32_t i = 0; i < m_TrackedBoneCount; ++i) {
                int32_t cur = m_TrackedBoneIndices[i];
                size_t guard = 0u;
                while (cur >= 0 && static_cast<size_t>(cur) < boneCount && guard++ < boneCount) {
                    if (needed[static_cast<size_t>(cur)]) break;
                    needed[static_cast<size_t>(cur)] = 1u;
                    cur = m_BoneParentIds[static_cast<size_t>(cur)];
                }
            }
            if (!evalOrder.empty()) {
                for (size_t b : evalOrder) {
                    if (b < boneCount && needed[b]) {
                        m_TrackedAncestorChain.push_back(static_cast<uint32_t>(b));
                    }
                }
            } else {
                for (size_t b = 0; b < boneCount; ++b) {
                    if (needed[b]) m_TrackedAncestorChain.push_back(static_cast<uint32_t>(b));
                }
            }
        }

        m_Configured = true;
        Reset();
    }

    void PoseHistoryBuffer::ConfigureFromSchema(const Skeleton& rig,
                                                const PoseSearchSchemaDefinition& schema,
                                                float maxHistorySeconds,
                                                float sampleRateHz) {
        std::vector<std::string> names;
        names.reserve(schema.Channels.size());
        for (const auto& ch : schema.Channels) {
            if (!ch.BoneName.empty()) {
                names.push_back(ch.BoneName);
            }
        }
        Configure(rig, names, maxHistorySeconds, sampleRateHz);
    }

    void PoseHistoryBuffer::Reset() noexcept {
        m_WriteHead = 0u;
        m_SampleCount = 0u;
        m_LastRecordedTime = -1e9;
    }

    int32_t PoseHistoryBuffer::FindTrackedBoneSlot(const std::string& boneName) const noexcept {
        for (uint32_t i = 0; i < m_TrackedBoneCount; ++i) {
            if (m_TrackedBoneNames[i] == boneName) {
                return static_cast<int32_t>(i);
            }
        }
        // Fallback match for common aliases.
        auto isAlias = [](const std::string& a, const std::string& b) noexcept -> bool {
            auto group = [](const std::string& s) noexcept -> int {
                if (s == "pelvis" || s == "Pelvis" || s == "hips" || s == "Hips") return 1;
                if (s == "foot_l" || s == "LeftFoot" || s == "Foot_L" || s == "L_Foot") return 2;
                if (s == "foot_r" || s == "RightFoot" || s == "Foot_R" || s == "R_Foot") return 3;
                return 0;
            };
            const int ga = group(a);
            return ga != 0 && ga == group(b);
        };
        for (uint32_t i = 0; i < m_TrackedBoneCount; ++i) {
            if (isAlias(m_TrackedBoneNames[i], boneName)) {
                return static_cast<int32_t>(i);
            }
        }
        return -1;
    }

    const PoseHistorySample& PoseHistoryBuffer::GetChronologicalSample(uint32_t indexFromOldest) const noexcept {
        const uint32_t start = (m_SampleCount < kMaxPoseHistorySamples) ? 0u : m_WriteHead;
        const uint32_t idx = (start + indexFromOldest) % kMaxPoseHistorySamples;
        return m_Ring[idx];
    }

    const PoseHistorySample& PoseHistoryBuffer::GetLatestSample() const noexcept {
        const uint32_t idx = (m_WriteHead + kMaxPoseHistorySamples - 1u) % kMaxPoseHistorySamples;
        return m_Ring[idx];
    }

    void PoseHistoryBuffer::Record(double graphTime,
                                   const AnimationPose& localPose,
                                   const Skeleton& rig,
                                   const std::vector<size_t>& evalOrder,
                                   const glm::vec3& actorWorldPos,
                                   const glm::vec2& actorWorldFwdXZ,
                                   std::vector<glm::mat4>& scratchGlobals) noexcept {
        if (!m_Configured || !std::isfinite(graphTime)) return;
        if (m_SampleCount > 0u && (graphTime - m_LastRecordedTime) < static_cast<double>(m_MinSampleInterval) - 1e-5) {
            return;
        }
        if (graphTime < m_LastRecordedTime) {
            Reset();
        }

        const size_t boneCount = rig.GetBoneCount();
        if (m_TrackedBoneCount > 0u && boneCount > 0u && localPose.GetBoneCount() == boneCount) {
            if (scratchGlobals.size() < boneCount) {
                return; // Zero-alloc invariant: caller must pre-size scratchGlobals.
            }
            if (!m_TrackedAncestorChain.empty() && m_BoneParentIds.size() == boneCount) {
                for (uint32_t b : m_TrackedAncestorChain) {
                    const glm::mat4 localM = localPose.Transforms[b].ToMatrix();
                    const int32_t parent = m_BoneParentIds[b];
                    scratchGlobals[b] = (parent >= 0 && static_cast<size_t>(parent) < boneCount)
                        ? (scratchGlobals[static_cast<size_t>(parent)] * localM)
                        : localM;
                }
            } else if (rig.IsTopologicallyOrdered()) {
                localPose.ComputeLinearGlobalMatrices(rig, static_cast<uint32_t>(boneCount), scratchGlobals);
            } else {
                localPose.ComputeGlobalMatricesWithOrder(rig, evalOrder, scratchGlobals);
            }
        }

        PoseHistorySample& dst = m_Ring[m_WriteHead];
        dst.Timestamp = graphTime;
        dst.ActorWorldPos = actorWorldPos;
        dst.ActorWorldFwdXZ = NormalizeXZSafe(actorWorldFwdXZ);
        for (uint32_t i = 0; i < m_TrackedBoneCount; ++i) {
            const int32_t bIdx = m_TrackedBoneIndices[i];
            if (bIdx >= 0 && static_cast<size_t>(bIdx) < scratchGlobals.size()) {
                const glm::mat4& bm = scratchGlobals[static_cast<size_t>(bIdx)];
                dst.BoneLocalPos[i] = glm::vec3(bm[3]);
                const glm::mat3 rDelta = Orthonormalize3x3(bm) * m_TrackedBindRotInv[i];
                const glm::vec3 fwd = rDelta * glm::vec3(0.0f, 0.0f, 1.0f);
                dst.BoneLocalHeadingXZ[i] = NormalizeXZSafe(glm::vec2(fwd.x, fwd.z));
            } else {
                dst.BoneLocalPos[i] = glm::vec3(0.0f);
                dst.BoneLocalHeadingXZ[i] = glm::vec2(0.0f, 1.0f);
            }
        }

        m_WriteHead = (m_WriteHead + 1u) % kMaxPoseHistorySamples;
        if (m_SampleCount < kMaxPoseHistorySamples) {
            ++m_SampleCount;
        }
        m_LastRecordedTime = graphTime;
    }

    bool PoseHistoryBuffer::SamplePastTrajectoryAt(float negativeOffsetSeconds,
                                                   glm::vec2& outLocalPosXZ,
                                                   glm::vec2& outLocalFwdXZ) const noexcept {
        if (m_SampleCount == 0u || !std::isfinite(negativeOffsetSeconds)) {
            outLocalPosXZ = glm::vec2(0.0f);
            outLocalFwdXZ = glm::vec2(0.0f, 1.0f);
            return false;
        }

        const PoseHistorySample& latest = GetLatestSample();
        const double targetTime = latest.Timestamp + static_cast<double>(std::min(0.0f, negativeOffsetSeconds));
        const PoseHistorySample& oldest = GetChronologicalSample(0u);

        glm::vec3 worldPos = oldest.ActorWorldPos;
        glm::vec2 worldFwd = oldest.ActorWorldFwdXZ;

        if (targetTime >= latest.Timestamp || m_SampleCount == 1u) {
            worldPos = latest.ActorWorldPos;
            worldFwd = latest.ActorWorldFwdXZ;
        } else if (targetTime > oldest.Timestamp) {
            for (uint32_t i = m_SampleCount - 1u; i > 0u; --i) {
                const PoseHistorySample& hi = GetChronologicalSample(i);
                const PoseHistorySample& lo = GetChronologicalSample(i - 1u);
                if (targetTime >= lo.Timestamp && targetTime <= hi.Timestamp) {
                    const double span = std::max(1e-6, hi.Timestamp - lo.Timestamp);
                    const float a = static_cast<float>(std::clamp((targetTime - lo.Timestamp) / span, 0.0, 1.0));
                    worldPos = glm::mix(lo.ActorWorldPos, hi.ActorWorldPos, a);
                    worldFwd = NormalizeXZSafe(glm::mix(lo.ActorWorldFwdXZ, hi.ActorWorldFwdXZ, a), lo.ActorWorldFwdXZ);
                    break;
                }
            }
        }

        const glm::vec2 deltaXZ(worldPos.x - latest.ActorWorldPos.x, worldPos.z - latest.ActorWorldPos.z);
        outLocalPosXZ = RotateXZIntoCharFrame(deltaXZ, latest.ActorWorldFwdXZ);
        outLocalFwdXZ = NormalizeXZSafe(RotateXZIntoCharFrame(worldFwd, latest.ActorWorldFwdXZ));
        return true;
    }

    bool PoseHistoryBuffer::SampleBonePosAndVel(uint32_t trackedIdx,
                                                glm::vec3& outPos,
                                                glm::vec3& outVel,
                                                glm::vec2& outHeadingXZ) const noexcept {
        if (m_SampleCount == 0u || trackedIdx >= m_TrackedBoneCount) {
            outPos = glm::vec3(0.0f);
            outVel = glm::vec3(0.0f);
            outHeadingXZ = glm::vec2(0.0f, 1.0f);
            return false;
        }

        const PoseHistorySample& cur = GetLatestSample();
        outPos = cur.BoneLocalPos[trackedIdx];
        outHeadingXZ = cur.BoneLocalHeadingXZ[trackedIdx];

        if (m_SampleCount < 2u) {
            outVel = glm::vec3(0.0f);
            return true;
        }

        // Smooth velocity over a ~60ms-100ms window to suppress single-frame BlendStack/turn spikes.
        uint32_t pastIdx = m_SampleCount - 2u;
        for (uint32_t back = 2u; back <= std::min<uint32_t>(m_SampleCount, 6u); ++back) {
            const uint32_t candIdx = m_SampleCount - back;
            const PoseHistorySample& cand = GetChronologicalSample(candIdx);
            const double span = cur.Timestamp - cand.Timestamp;
            if (span >= 0.06) {
                pastIdx = candIdx;
                break;
            }
            pastIdx = candIdx;
        }
        const PoseHistorySample& prev = GetChronologicalSample(pastIdx);
        const float dt = static_cast<float>(cur.Timestamp - prev.Timestamp);
        if (dt <= 1e-4f) {
            outVel = glm::vec3(0.0f);
            return true;
        }

        glm::vec3 localVel = (cur.BoneLocalPos[trackedIdx] - prev.BoneLocalPos[trackedIdx]) / dt;
        const float localSpeedSq = glm::dot(localVel, localVel);
        constexpr float kMaxLocalBoneSpeed = 12.0f;
        if (!std::isfinite(localSpeedSq)) {
            localVel = glm::vec3(0.0f);
        } else if (localSpeedSq > kMaxLocalBoneSpeed * kMaxLocalBoneSpeed) {
            localVel *= (kMaxLocalBoneSpeed / std::sqrt(localSpeedSq));
        }
        const glm::vec2 actorDeltaXZ(cur.ActorWorldPos.x - prev.ActorWorldPos.x,
                                     cur.ActorWorldPos.z - prev.ActorWorldPos.z);
        const glm::vec2 actorVelLocalXZ = RotateXZIntoCharFrame(actorDeltaXZ / dt, cur.ActorWorldFwdXZ);
        outVel = localVel + glm::vec3(actorVelLocalXZ.x, 0.0f, actorVelLocalXZ.y);
        return true;
    }

    bool PoseHistoryBuffer::PopulateQueryFromHistory(const PoseSearchSchemaDefinition& schema,
                                                     PoseSearchQuery& ioQuery) const noexcept {
        if (!m_Configured || m_SampleCount == 0u) {
            return false;
        }

        uint32_t pastCount = 0u;
        for (const auto& ch : schema.Channels) {
            if (ch.Kind == PoseSearchChannelKind::TrajectoryPosition && ch.TimeOffset < 0.0f &&
                pastCount < kMaxPoseSearchTrajectorySamples) {
                glm::vec2 p(0.0f), f(0.0f, 1.0f);
                SamplePastTrajectoryAt(ch.TimeOffset, p, f);
                glm::vec2 p0(0.0f), p1(0.0f), fTmp(0.0f, 1.0f);
                constexpr float kVelHalfDt = 0.05f;
                SamplePastTrajectoryAt(ch.TimeOffset - kVelHalfDt, p0, fTmp);
                SamplePastTrajectoryAt(ch.TimeOffset + kVelHalfDt, p1, fTmp);
                ioQuery.PastTrajectoryOffsets[pastCount] = ch.TimeOffset;
                ioQuery.PastTrajectoryPosXZ[pastCount] = p;
                ioQuery.PastTrajectoryFacingXZ[pastCount] = f;
                ioQuery.PastTrajectoryVelXZ[pastCount] = (p1 - p0) / (2.0f * kVelHalfDt);
                ++pastCount;
            }
        }
        ioQuery.PastTrajectoryCount = pastCount;
        ioQuery.HasPastTrajectory = (pastCount > 0u);
        ioQuery.HasTrajectoryVelocity = (pastCount > 0u);

        uint32_t posSlot = 0u;
        uint32_t velSlot = 0u;
        uint32_t headSlot = 0u;
        for (const auto& ch : schema.Channels) {
            if (ch.Kind != PoseSearchChannelKind::BonePosition &&
                ch.Kind != PoseSearchChannelKind::BoneVelocity &&
                ch.Kind != PoseSearchChannelKind::BoneHeading) {
                continue;
            }
            const int32_t slot = FindTrackedBoneSlot(ch.BoneName);
            glm::vec3 bp(0.0f), bv(0.0f);
            glm::vec2 bh(0.0f, 1.0f);
            if (slot >= 0) {
                SampleBonePosAndVel(static_cast<uint32_t>(slot), bp, bv, bh);
            }
            if (ch.Kind == PoseSearchChannelKind::BonePosition && posSlot < kMaxPoseSearchBones) {
                ioQuery.BonePositions[posSlot] = bp;
                if (posSlot == 0u) ioQuery.LeftFootPos = bp;
                else if (posSlot == 1u) ioQuery.RightFootPos = bp;
                ++posSlot;
            } else if (ch.Kind == PoseSearchChannelKind::BoneVelocity && velSlot < kMaxPoseSearchBones) {
                ioQuery.BoneVelocities[velSlot] = bv;
                if (velSlot == 0u) ioQuery.LeftFootVel = bv;
                else if (velSlot == 1u) ioQuery.RightFootVel = bv;
                else if (velSlot == 2u) ioQuery.PelvisVel = bv;
                ++velSlot;
            } else if (ch.Kind == PoseSearchChannelKind::BoneHeading && headSlot < kMaxPoseSearchBones) {
                ioQuery.BoneHeadingsXZ[headSlot] = bh;
                ++headSlot;
            }
        }
        ioQuery.BoneSampleCount = std::max({ posSlot, velSlot, headSlot });
        ioQuery.HasCustomSchemaSamples = (ioQuery.BoneSampleCount > 0u);
        return true;
    }

} // namespace Kite
