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
#include <Kite/SectionedBinaryContainer.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <limits>
#include <numeric>

namespace Kite {
namespace {

    constexpr uint32_t kInteractionKDLeafSize = 12u;

    struct PsinW {
        std::vector<uint8_t> Bytes;
        void U32(uint32_t v) { const size_t o = Bytes.size(); Bytes.resize(o + 4u); std::memcpy(Bytes.data() + o, &v, 4u); }
        void I32(int32_t v) { const size_t o = Bytes.size(); Bytes.resize(o + 4u); std::memcpy(Bytes.data() + o, &v, 4u); }
        void F32(float v) { const size_t o = Bytes.size(); Bytes.resize(o + 4u); std::memcpy(Bytes.data() + o, &v, 4u); }
        void Str(const std::string& s) {
            U32(static_cast<uint32_t>(s.size()));
            if (!s.empty()) {
                const size_t o = Bytes.size();
                Bytes.resize(o + s.size());
                std::memcpy(Bytes.data() + o, s.data(), s.size());
            }
        }
    };

    struct PsinR {
        std::span<const uint8_t> Data;
        size_t Pos = 0u;
        bool Good = true;
        uint32_t U32() {
            if (!Good || Pos + 4u > Data.size()) { Good = false; return 0u; }
            uint32_t v = 0u; std::memcpy(&v, Data.data() + Pos, 4u); Pos += 4u; return v;
        }
        int32_t I32() {
            if (!Good || Pos + 4u > Data.size()) { Good = false; return 0; }
            int32_t v = 0; std::memcpy(&v, Data.data() + Pos, 4u); Pos += 4u; return v;
        }
        float F32() {
            if (!Good || Pos + 4u > Data.size()) { Good = false; return 0.0f; }
            float v = 0.0f; std::memcpy(&v, Data.data() + Pos, 4u); Pos += 4u; return v;
        }
        std::string Str() {
            const uint32_t len = U32();
            if (!Good || len > 1024u * 1024u || Pos + len > Data.size()) { Good = false; return {}; }
            std::string s(reinterpret_cast<const char*>(Data.data() + Pos), len);
            Pos += len;
            return s;
        }
    };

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

    bool PoseSearchInteractionDatabaseDefinition::Validate(std::vector<std::string>* outErrors) const {
        bool valid = true;
        auto err = [&](const std::string& msg) {
            valid = false;
            if (outErrors) outErrors->push_back("PoseSearchInteractionDatabase '" + Name + "': " + msg);
        };
        if (SchemaVersion != 1u) err("Unsupported SchemaVersion");
        if (Id.empty()) err("Id cannot be empty");
        if (Name.empty()) err("Name cannot be empty");
        if (SkeletonARef.empty()) err("SkeletonARef cannot be empty");
        if (SkeletonBRef.empty()) err("SkeletonBRef cannot be empty");
        if (Pairs.empty()) err("Pairs must contain at least one interaction pair");
        for (size_t i = 0; i < Pairs.size(); ++i) {
            if (Pairs[i].ActorAClipRef.empty() || Pairs[i].ActorBClipRef.empty()) {
                err("Pairs[" + std::to_string(i) + "] requires non-empty ActorAClipRef and ActorBClipRef");
            }
        }
        return valid;
    }

    float PoseSearchInteractionDatabase::GetSampleCoord5D(const InteractionSample& s, uint32_t dim) noexcept {
        switch (dim) {
            case 0u: return s.ActorBRelPos.x;
            case 1u: return s.ActorBRelPos.y;
            case 2u: return s.ActorBRelPos.z;
            case 3u: return s.ActorBRelHeadingXZ.x;
            case 4u:
            default: return s.ActorBRelHeadingXZ.y;
        }
    }

    void PoseSearchInteractionDatabase::BuildKDNodeRecursive(int32_t nodeIdx, uint32_t first, uint32_t count) {
        if (count <= kInteractionKDLeafSize) {
            m_KDNodes[static_cast<size_t>(nodeIdx)] = KDNode{ 0u, 0.0f, -1, -1, first, count };
            return;
        }
        uint32_t bestDim = 0u;
        float bestSpan = -1.0f;
        for (uint32_t d = 0u; d < 5u; ++d) {
            float lo = std::numeric_limits<float>::max();
            float hi = -std::numeric_limits<float>::max();
            for (uint32_t i = 0u; i < count; ++i) {
                const float v = GetSampleCoord5D(m_Samples[first + i], d);
                lo = std::min(lo, v);
                hi = std::max(hi, v);
            }
            if (hi - lo > bestSpan) {
                bestSpan = hi - lo;
                bestDim = d;
            }
        }
        if (bestSpan <= 1e-6f) {
            m_KDNodes[static_cast<size_t>(nodeIdx)] = KDNode{ 0u, 0.0f, -1, -1, first, count };
            return;
        }
        const uint32_t mid = count / 2u;
        std::nth_element(m_Samples.begin() + first, m_Samples.begin() + first + mid, m_Samples.begin() + first + count,
                         [bestDim](const InteractionSample& a, const InteractionSample& b) {
                             return GetSampleCoord5D(a, bestDim) < GetSampleCoord5D(b, bestDim);
                         });
        const float splitVal = GetSampleCoord5D(m_Samples[first + mid], bestDim);
        const int32_t leftIdx = static_cast<int32_t>(m_KDNodes.size());
        m_KDNodes.emplace_back();
        const int32_t rightIdx = static_cast<int32_t>(m_KDNodes.size());
        m_KDNodes.emplace_back();
        m_KDNodes[static_cast<size_t>(nodeIdx)] = KDNode{ bestDim, splitVal, leftIdx, rightIdx, first, count };
        BuildKDNodeRecursive(leftIdx, first, mid);
        BuildKDNodeRecursive(rightIdx, first + mid, count - mid);
    }

    void PoseSearchInteractionDatabase::BuildKDTree() noexcept {
        m_KDNodes.clear();
        m_MinSampleCostBias = 0.0f;
        if (m_Samples.empty()) return;
        for (const auto& s : m_Samples) {
            m_MinSampleCostBias = std::min(m_MinSampleCostBias, s.CostBias);
        }
        m_KDNodes.reserve(std::max<size_t>(1u, (m_Samples.size() * 2u) / kInteractionKDLeafSize + 4u));
        m_KDNodes.emplace_back();
        BuildKDNodeRecursive(0, 0u, static_cast<uint32_t>(m_Samples.size()));
    }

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
        m_CompatibilitySignatureA = SkeletonDefinition::ComputeSignature(rigA.GetBones());
        m_CompatibilitySignatureB = SkeletonDefinition::ComputeSignature(rigB.GetBones());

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
        BuildKDTree();
        return !m_Samples.empty();
    }

    PoseSearchInteractionResult PoseSearchInteractionDatabase::QuerySynchronized(
        const PoseSearchInteractionQuery& query,
        uint32_t currentPairIndex,
        float currentTime,
        float continuingBias) const noexcept {
        if (m_KDNodes.empty()) {
            return QuerySynchronizedLinear(query, currentPairIndex, currentTime, continuingBias);
        }
        PoseSearchInteractionResult best{};
        if (m_Samples.empty()) return best;

        glm::vec2 qHead = query.ActorBRelativeHeadingXZ;
        const float hLenSq = glm::dot(qHead, qHead);
        qHead = (hLenSq > 1e-8f) ? (qHead / std::sqrt(hLenSq)) : glm::vec2(0.0f, -1.0f);

        const float wPos = query.PositionWeight * m_SchemaPosWeightScale;
        const float wHead = query.HeadingWeight * m_SchemaHeadingWeightScale;
        const float wVel = query.VelocityWeight;
        const float wPhase = query.PhaseWeight;
        const float qCoords[5] = {
            query.ActorBRelativePos.x, query.ActorBRelativePos.y, query.ActorBRelativePos.z,
            qHead.x, qHead.y
        };
        const float qWeights[5] = { wPos, wPos, wPos, wHead, wHead };
        const float biasSlack = ((continuingBias < 0.0f) ? -continuingBias : 0.0f) +
                                ((m_MinSampleCostBias < 0.0f) ? -m_MinSampleCostBias : 0.0f);

        best.Cost = std::numeric_limits<float>::infinity();
        struct StackItem { int32_t NodeIdx; float LowerBound; };
        std::array<StackItem, 64> stack{};
        int top = 0;
        stack[top++] = { 0, 0.0f };

        while (top > 0) {
            const StackItem item = stack[--top];
            if (item.LowerBound > best.Cost + biasSlack) continue;
            const KDNode& node = m_KDNodes[static_cast<size_t>(item.NodeIdx)];
            if (node.IsLeaf()) {
                const uint32_t endIdx = std::min(node.FirstSample + node.SampleCount, static_cast<uint32_t>(m_Samples.size()));
                for (uint32_t idx = node.FirstSample; idx < endIdx; ++idx) {
                    const auto& s = m_Samples[idx];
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
                continue;
            }
            const float diff = qCoords[node.SplitDim] - node.SplitValue;
            const bool goLeft = (diff <= 0.0f);
            const int32_t nearChild = goLeft ? node.LeftChild : node.RightChild;
            const int32_t farChild = goLeft ? node.RightChild : node.LeftChild;
            const float farBound = std::max(item.LowerBound, qWeights[node.SplitDim] * diff * diff);
            if (farChild >= 0 && farBound <= best.Cost + biasSlack && top < static_cast<int>(stack.size())) {
                stack[top++] = { farChild, farBound };
            }
            if (nearChild >= 0 && top < static_cast<int>(stack.size())) {
                stack[top++] = { nearChild, item.LowerBound };
            }
        }
        return best;
    }

    PoseSearchInteractionResult PoseSearchInteractionDatabase::QuerySynchronizedLinear(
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

    bool PoseSearchInteractionDatabase::SerializeToKTDC(const SHA256Digest& productKey,
                                                        std::vector<uint8_t>& outBytes,
                                                        std::string* outError) const {
        if (outError) outError->clear();
        if (m_Pairs.empty() || m_Samples.empty()) {
            if (outError) *outError = "Cannot serialize empty PoseSearchInteractionDatabase";
            return false;
        }
        PsinW w;
        w.Str(m_Name);
        w.Str(m_CompatibilitySignatureA);
        w.Str(m_CompatibilitySignatureB);
        w.F32(m_SchemaPosWeightScale);
        w.F32(m_SchemaHeadingWeightScale);
        w.U32(static_cast<uint32_t>(m_Pairs.size()));
        for (const auto& p : m_Pairs) {
            w.Str(p.PairId);
            w.Str(p.ActorAClipRef);
            w.Str(p.ActorBClipRef);
            w.F32(p.CostBias);
            w.F32(p.SampleRate);
            w.F32(p.InitialActorBOffsetLocal.x);
            w.F32(p.InitialActorBOffsetLocal.y);
            w.F32(p.InitialActorBOffsetLocal.z);
            w.F32(p.InitialActorBYawOffsetRad);
        }
        w.U32(static_cast<uint32_t>(m_Samples.size()));
        for (const auto& s : m_Samples) {
            w.U32(s.PairIndex);
            w.F32(s.SampleTime);
            w.F32(s.Duration);
            w.F32(s.Phase);
            w.F32(s.CostBias);
            w.F32(s.ActorBRelPos.x); w.F32(s.ActorBRelPos.y); w.F32(s.ActorBRelPos.z);
            w.F32(s.ActorBRelHeadingXZ.x); w.F32(s.ActorBRelHeadingXZ.y);
            w.F32(s.ActorBRelYawRad);
            w.F32(s.ActorAVelLocal.x); w.F32(s.ActorAVelLocal.y); w.F32(s.ActorAVelLocal.z);
            w.F32(s.ActorBVelLocal.x); w.F32(s.ActorBVelLocal.y); w.F32(s.ActorBVelLocal.z);
        }
        w.U32(static_cast<uint32_t>(m_KDNodes.size()));
        for (const auto& n : m_KDNodes) {
            w.U32(n.SplitDim);
            w.F32(n.SplitValue);
            w.I32(n.LeftChild);
            w.I32(n.RightChild);
            w.U32(n.FirstSample);
            w.U32(n.SampleCount);
        }

        SectionedBinaryWriter::SectionInput sec;
        std::memcpy(sec.FourCC, kPoseSearchInteractionSectionFourCC, 4u);
        sec.SchemaVersion = kPoseSearchInteractionSchemaVersion;
        sec.Flags = KTDC_SECTION_MANDATORY;
        sec.Data = std::move(w.Bytes);
        return SectionedBinaryWriter::Serialize(kPoseSearchInteractionKTDCDomain, productKey, { sec }, outBytes, 0u, outError);
    }

    bool PoseSearchInteractionDatabase::DeserializeFromKTDC(std::span<const uint8_t> bytes,
                                                            std::shared_ptr<PoseSearchInteractionDatabase>& outDb,
                                                            std::string* outError) {
        if (outError) outError->clear();
        SectionedBinaryReader reader;
        if (!reader.Parse(bytes, kPoseSearchInteractionKTDCDomain, outError)) return false;
        std::span<const uint8_t> payload;
        if (reader.ReadSection(kPoseSearchInteractionSectionFourCC, kPoseSearchInteractionSchemaVersion, payload, outError) !=
            SectionedBinaryReader::SectionReadStatus::Ok || payload.empty()) {
            return false;
        }
        PsinR r{ payload };
        auto db = std::make_shared<PoseSearchInteractionDatabase>();
        db->m_Name = r.Str();
        db->m_CompatibilitySignatureA = r.Str();
        db->m_CompatibilitySignatureB = r.Str();
        db->m_SchemaPosWeightScale = r.F32();
        db->m_SchemaHeadingWeightScale = r.F32();
        const uint32_t pairCount = r.U32();
        if (!r.Good || pairCount == 0u || pairCount > 10000u) return false;
        db->m_Pairs.resize(pairCount);
        for (uint32_t i = 0u; i < pairCount; ++i) {
            auto& p = db->m_Pairs[i];
            p.PairId = r.Str();
            p.ActorAClipRef = r.Str();
            p.ActorBClipRef = r.Str();
            p.CostBias = r.F32();
            p.SampleRate = r.F32();
            p.InitialActorBOffsetLocal.x = r.F32();
            p.InitialActorBOffsetLocal.y = r.F32();
            p.InitialActorBOffsetLocal.z = r.F32();
            p.InitialActorBYawOffsetRad = r.F32();
        }
        const uint32_t sampleCount = r.U32();
        if (!r.Good || sampleCount == 0u || sampleCount > 500000u) return false;
        db->m_Samples.resize(sampleCount);
        db->m_MinSampleCostBias = 0.0f;
        for (uint32_t i = 0u; i < sampleCount; ++i) {
            auto& s = db->m_Samples[i];
            s.PairIndex = r.U32();
            s.SampleTime = r.F32();
            s.Duration = r.F32();
            s.Phase = r.F32();
            s.CostBias = r.F32();
            s.ActorBRelPos.x = r.F32(); s.ActorBRelPos.y = r.F32(); s.ActorBRelPos.z = r.F32();
            s.ActorBRelHeadingXZ.x = r.F32(); s.ActorBRelHeadingXZ.y = r.F32();
            s.ActorBRelYawRad = r.F32();
            s.ActorAVelLocal.x = r.F32(); s.ActorAVelLocal.y = r.F32(); s.ActorAVelLocal.z = r.F32();
            s.ActorBVelLocal.x = r.F32(); s.ActorBVelLocal.y = r.F32(); s.ActorBVelLocal.z = r.F32();
            if (s.PairIndex >= pairCount) return false;
            db->m_MinSampleCostBias = std::min(db->m_MinSampleCostBias, s.CostBias);
        }
        const uint32_t nodeCount = r.U32();
        if (!r.Good || nodeCount > 1000000u) return false;
        db->m_KDNodes.resize(nodeCount);
        for (uint32_t i = 0u; i < nodeCount; ++i) {
            auto& n = db->m_KDNodes[i];
            n.SplitDim = r.U32();
            n.SplitValue = r.F32();
            n.LeftChild = r.I32();
            n.RightChild = r.I32();
            n.FirstSample = r.U32();
            n.SampleCount = r.U32();
            if (n.SplitDim >= 5u) return false;
        }
        if (!r.Good) return false;
        outDb = std::move(db);
        return true;
    }

} // namespace Kite
