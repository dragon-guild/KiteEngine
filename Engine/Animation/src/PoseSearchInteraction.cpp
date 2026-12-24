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

#include <Kite/PoseSearchInteraction.hpp>
#include <Kite/AnimationPose.hpp>
#include <algorithm>
#include <cmath>
#include <limits>

namespace Kite {
namespace {

    glm::vec2 RotateXZ(const glm::vec2& v, float yawRad) noexcept {
        const float c = std::cos(yawRad);
        const float s = std::sin(yawRad);
        return glm::vec2(c * v.x + s * v.y, -s * v.x + c * v.y);
    }

    glm::vec3 RotateY(const glm::vec3& v, float yawRad) noexcept {
        const glm::vec2 xz = RotateXZ(glm::vec2(v.x, v.z), yawRad);
        return glm::vec3(xz.x, v.y, xz.y);
    }

    glm::vec2 ForwardXZFromMat(const glm::mat4& m) noexcept {
        glm::vec2 f(m[2].x, m[2].z);
        const float l2 = glm::dot(f, f);
        return (l2 > 1e-8f) ? (f / std::sqrt(l2)) : glm::vec2(0.0f, 1.0f);
    }

    float YawFromForwardXZ(const glm::vec2& f) noexcept {
        return std::atan2(f.x, f.y);
    }

    glm::vec3 SampleRootPos(const AnimationClip& clip,
                            const Skeleton& rig,
                            const std::vector<int>& boneMap,
                            const std::vector<BoneTransform>& bindPose,
                            const std::vector<size_t>& evalOrder,
                            AnimationPose& tmpPose,
                            std::vector<glm::mat4>& tmpGlobals,
                            int rootIdx,
                            float t,
                            glm::vec2& outFwdXZ) {
        clip.SamplePosePrebound(t, rig, boneMap, bindPose, tmpPose, false, nullptr);
        tmpPose.ComputeGlobalMatricesWithOrder(rig, evalOrder, tmpGlobals);
        const glm::mat4& m = tmpGlobals[static_cast<size_t>(std::max(0, rootIdx))];
        outFwdXZ = ForwardXZFromMat(m);
        return glm::vec3(m[3]);
    }

} // namespace

    bool PoseSearchInteractionDatabase::BuildFromPairs(
        const Skeleton& rigA,
        const Skeleton& rigB,
        const std::vector<PoseSearchInteractionPairDef>& pairs,
        std::string* outError,
        const PoseSearchSchemaDefinition* optionalSchema) {
        if (outError) outError->clear();
        auto fail = [&](const std::string& msg) {
            if (outError) *outError = msg;
            return false;
        };

        if (!rigA.IsValid() || !rigB.IsValid() || rigA.GetBoneCount() == 0u || rigB.GetBoneCount() == 0u) {
            return fail("PoseSearchInteractionDatabase requires valid rigs for both actors");
        }
        if (pairs.empty()) {
            return fail("PoseSearchInteractionDatabase requires at least one pair definition");
        }

        m_SchemaPosWeightScale = 1.0f;
        m_SchemaHeadingWeightScale = 1.0f;
        if (optionalSchema) {
            for (const auto& ch : optionalSchema->Channels) {
                if (ch.Kind == PoseSearchChannelKind::RelativeActorPosition && ch.Weight >= 0.0f) {
                    m_SchemaPosWeightScale = ch.Weight;
                } else if (ch.Kind == PoseSearchChannelKind::RelativeActorHeading && ch.Weight >= 0.0f) {
                    m_SchemaHeadingWeightScale = ch.Weight;
                }
            }
        }

        std::vector<size_t> orderA, orderB;
        if (!rigA.BuildEvaluationOrder(orderA) || !rigB.BuildEvaluationOrder(orderB)) {
            return fail("Failed building skeleton evaluation order");
        }
        const size_t nA = rigA.GetBoneCount();
        const size_t nB = rigB.GetBoneCount();
        std::vector<BoneTransform> bindA(nA), bindB(nB);
        for (size_t i = 0; i < nA; ++i) {
            if (!rigA.GetBones()[i].GetBindTransform(bindA[i])) bindA[i] = BoneTransform::FromMatrix(rigA.GetBones()[i].LocalTransform);
        }
        for (size_t i = 0; i < nB; ++i) {
            if (!rigB.GetBones()[i].GetBindTransform(bindB[i])) bindB[i] = BoneTransform::FromMatrix(rigB.GetBones()[i].LocalTransform);
        }
        const int rootA = std::max(0, rigA.GetRootBoneIndex());
        const int rootB = std::max(0, rigB.GetRootBoneIndex());

        AnimationPose poseA(nA), poseB(nB);
        std::vector<glm::mat4> globA(nA), globB(nB);

        m_Pairs = pairs;
        m_Samples.clear();

        for (uint32_t pi = 0u; pi < static_cast<uint32_t>(pairs.size()); ++pi) {
            const auto& pair = pairs[pi];
            if (!pair.ActorAClip || !pair.ActorBClip) {
                return fail("Interaction pair '" + pair.PairId + "' has null clip");
            }
            const float dur = std::min(pair.ActorAClip->GetDuration(), pair.ActorBClip->GetDuration());
            if (!std::isfinite(dur) || dur <= 1e-4f) {
                return fail("Interaction pair '" + pair.PairId + "' has invalid shared duration");
            }

            std::vector<int> mapA, mapB;
            pair.ActorAClip->BuildBoneChannelMap(rigA, mapA);
            pair.ActorBClip->BuildBoneChannelMap(rigB, mapB);

            const float sr = std::clamp(pair.SampleRate, 1.0f, 120.0f);
            const float step = 1.0f / sr;
            const uint32_t count = std::max(1u, static_cast<uint32_t>(std::floor(dur / step + 0.5f)));
            const float dtVel = std::min(0.05f, dur * 0.25f);

            for (uint32_t s = 0u; s < count; ++s) {
                const float t = std::min(dur, static_cast<float>(s) * step);
                const float tPrev = std::max(0.0f, t - dtVel);
                const float tNext = std::min(dur, t + dtVel);
                const float denom = std::max(1e-4f, tNext - tPrev);

                glm::vec2 fwdA(0.0f, 1.0f), fwdB(0.0f, 1.0f);
                const glm::vec3 posA = SampleRootPos(*pair.ActorAClip, rigA, mapA, bindA, orderA, poseA, globA, rootA, t, fwdA);
                const glm::vec3 posBLocal = SampleRootPos(*pair.ActorBClip, rigB, mapB, bindB, orderB, poseB, globB, rootB, t, fwdB);

                // Transform ActorB's clip-space position/heading using InitialActorBOffsetLocal & InitialActorBYawOffsetRad.
                const glm::vec3 posBInA = pair.InitialActorBOffsetLocal + RotateY(posBLocal, pair.InitialActorBYawOffsetRad);
                const float yawA = YawFromForwardXZ(fwdA);
                const float yawB = YawFromForwardXZ(fwdB) + pair.InitialActorBYawOffsetRad;
                const glm::vec3 relPos = RotateY(posBInA - posA, -yawA);
                const float relYaw = yawB - yawA;
                const glm::vec2 relHeading(std::sin(relYaw), std::cos(relYaw));

                glm::vec2 dummyFwd(0.0f, 1.0f);
                const glm::vec3 pAPrev = SampleRootPos(*pair.ActorAClip, rigA, mapA, bindA, orderA, poseA, globA, rootA, tPrev, dummyFwd);
                const glm::vec3 pANext = SampleRootPos(*pair.ActorAClip, rigA, mapA, bindA, orderA, poseA, globA, rootA, tNext, dummyFwd);
                const glm::vec3 pBPrev = SampleRootPos(*pair.ActorBClip, rigB, mapB, bindB, orderB, poseB, globB, rootB, tPrev, dummyFwd);
                const glm::vec3 pBNext = SampleRootPos(*pair.ActorBClip, rigB, mapB, bindB, orderB, poseB, globB, rootB, tNext, dummyFwd);

                InteractionSample sample;
                sample.PairIndex = pi;
                sample.SampleTime = t;
                sample.Duration = dur;
                sample.Phase = std::clamp(t / dur, 0.0f, 1.0f);
                sample.CostBias = pair.CostBias;
                sample.ActorBRelPos = relPos;
                sample.ActorBRelHeadingXZ = relHeading;
                sample.ActorBRelYawRad = relYaw;
                sample.ActorAVelLocal = RotateY((pANext - pAPrev) / denom, -yawA);
                sample.ActorBVelLocal = RotateY(RotateY((pBNext - pBPrev) / denom, pair.InitialActorBYawOffsetRad), -yawA);
                m_Samples.push_back(sample);
            }
        }
        return !m_Samples.empty();
    }

    PoseSearchInteractionResult PoseSearchInteractionDatabase::QuerySynchronized(
        const PoseSearchInteractionQuery& query,
        uint32_t currentPairIndex,
        float currentTime,
        float continuingBias) const noexcept {
        PoseSearchInteractionResult best{};
        if (m_Samples.empty()) return best;

        glm::vec2 qHead = query.ActorBRelativeHeadingXZ;
        const float hLenSq = glm::dot(qHead, qHead);
        qHead = (hLenSq > 1e-8f) ? (qHead / std::sqrt(hLenSq)) : glm::vec2(0.0f, -1.0f);

        const float wPos = query.PositionWeight * m_SchemaPosWeightScale;
        const float wHead = query.HeadingWeight * m_SchemaHeadingWeightScale;
        const float wVel = query.VelocityWeight;
        const float wPhase = query.PhaseWeight;

        best.Cost = std::numeric_limits<float>::infinity();
        for (const auto& s : m_Samples) {
            const glm::vec3 dp = s.ActorBRelPos - query.ActorBRelativePos;
            const glm::vec2 dh = s.ActorBRelHeadingXZ - qHead;
            const glm::vec3 dva = s.ActorAVelLocal - query.ActorAVelocityLocal;
            const glm::vec3 dvb = s.ActorBVelLocal - query.ActorBVelocityLocal;

            float cost = s.CostBias
                       + wPos * glm::dot(dp, dp)
                       + wHead * glm::dot(dh, dh)
                       + wVel * (glm::dot(dva, dva) + glm::dot(dvb, dvb));
            if (query.DesiredPhase >= 0.0f) {
                const float dph = s.Phase - query.DesiredPhase;
                cost += wPhase * dph * dph;
            }
            if (s.PairIndex == currentPairIndex && std::abs(s.SampleTime - currentTime) <= 0.08f) {
                cost += continuingBias;
            }
            ++best.CandidatesEvaluated;
            if (cost < best.Cost) {
                const auto& pair = m_Pairs[s.PairIndex];
                best.Valid = true;
                best.PairIndex = s.PairIndex;
                best.ActorAClipIndex = s.PairIndex;
                best.ActorBClipIndex = s.PairIndex;
                best.ActorAClipRef = pair.ActorAClipRef;
                best.ActorBClipRef = pair.ActorBClipRef;
                best.SharedTime = s.SampleTime;
                best.PairDuration = s.Duration;
                best.Cost = cost;
                best.SampledActorBRelPos = s.ActorBRelPos;
                best.SampledActorBRelHeadingXZ = s.ActorBRelHeadingXZ;
                best.SampledActorBYawOffsetRad = s.ActorBRelYawRad;
            }
        }
        return best;
    }

} // namespace Kite
