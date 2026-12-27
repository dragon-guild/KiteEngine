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

#include "CompiledControllerProgramInternal.hpp"
#include <Kite/DistanceMatching.hpp>
#include <Kite/MemoryTelemetry.hpp>
#include <algorithm>
#include <cmath>
#include <limits>

namespace Kite {
    using namespace Kite::Detail;

namespace {

    constexpr uint16_t kInvalidPoseReg = 0xFFFFu;

    void CopyPoseAndCurvesHelper(const AnimationPose& srcPose,
                                 const std::vector<float>& srcCurves,
                                 const Skeleton& rig,
                                 const BoneLODPlan* lodPlan,
                                 bool maskedLOD,
                                 bool curvesOnly,
                                 AnimationPose& dstPose,
                                 std::vector<float>& dstCurves,
                                 const std::vector<BoneTransform>& bindPose) {
        if (!curvesOnly) {
            const size_t boneCount = rig.GetBoneCount();
            if (maskedLOD && lodPlan) {
                if (dstPose.Transforms.size() != boneCount) {
                    dstPose.Transforms = bindPose;
                }
                for (uint32_t b : lodPlan->RetainedOrder) {
                    dstPose.Transforms[b] = srcPose.Transforms[b];
                }
            } else {
                if (dstPose.Transforms.size() != boneCount) {
                    dstPose.Transforms.resize(boneCount);
                }
                for (size_t b = 0; b < boneCount; ++b) {
                    dstPose.Transforms[b] = srcPose.Transforms[b];
                }
            }
            dstPose.BindSkeleton(rig);
        }
        const size_t curveCount = std::min(srcCurves.size(), dstCurves.size());
        for (size_t c = 0; c < curveCount; ++c) {
            dstCurves[c] = srcCurves[c];
        }
    }

    void ComposePoseIntoRegister(const PoseRegister& regA,
                                 const AnimationPose& poseB,
                                 const std::vector<float>& curvesB,
                                 bool dstIsRegA,
                                 float layerWeight,
                                 AnimationLayerMode layerMode,
                                 const AnimationPose* additiveRefPose,
                                 const std::vector<float>* maskWeights,
                                 const Skeleton& rig,
                                 const BoneLODPlan* lodPlan,
                                 bool maskedLOD,
                                 bool curvesOnly,
                                 const std::vector<BoneTransform>& bindPose,
                                 PoseRegister& dst,
                                 bool& outAdditiveScaleClampWarning) {
        if (!dstIsRegA) {
            CopyPoseAndCurvesHelper(regA.Pose, regA.Curves, rig, lodPlan, maskedLOD, curvesOnly,
                                    dst.Pose, dst.Curves, bindPose);
        }
        if (layerWeight <= 1e-6f) {
            return;
        }
        const size_t boneCount = rig.GetBoneCount();
        if (!curvesOnly) {
            auto composeLayerBone = [&](size_t b) {
                const float maskW = maskWeights ? (*maskWeights)[b] : 1.0f;
                const float effW = std::clamp(layerWeight * maskW, 0.0f, 1.0f);
                if (effW <= 1e-6f) return;

                const BoneTransform& layerXf = poseB.Transforms[b];
                BoneTransform& dstXf = dst.Pose.Transforms[b];
                if (layerMode == AnimationLayerMode::Override || !additiveRefPose ||
                    b >= additiveRefPose->Transforms.size()) {
                    dstXf = BoneTransform::Blend(dstXf, layerXf, effW);
                } else {
                    const BoneTransform& refXf = additiveRefPose->Transforms[b];
                    dstXf.Translation += (layerXf.Translation - refXf.Translation) * effW;
                    const glm::quat refQ = glm::normalize(refXf.Rotation);
                    const glm::quat layerQ = glm::normalize(layerXf.Rotation);
                    glm::quat deltaQ = layerQ * glm::inverse(refQ);
                    if (deltaQ.w < 0.0f) deltaQ = -deltaQ;
                    const glm::quat scaledDelta = glm::normalize(
                        glm::slerp(glm::quat(1.0f, 0.0f, 0.0f, 0.0f), deltaQ, effW));
                    dstXf.Rotation = glm::normalize(scaledDelta * glm::normalize(dstXf.Rotation));

                    for (int axis = 0; axis < 3; ++axis) {
                        const float refS = refXf.Scale[axis];
                        const float layerS = layerXf.Scale[axis];
                        if (std::abs(refS) < 1e-5f || (layerS * refS) <= 0.0f) {
                            outAdditiveScaleClampWarning = true;
                            continue;
                        }
                        const float ratio = layerS / refS;
                        dstXf.Scale[axis] *= std::lerp(1.0f, ratio, effW);
                    }
                }
            };
            if (maskedLOD && lodPlan) {
                for (uint32_t b : lodPlan->RetainedOrder) composeLayerBone(static_cast<size_t>(b));
            } else {
                for (size_t b = 0; b < boneCount; ++b) composeLayerBone(b);
            }
        }
        const size_t curveCount = std::min(dst.Curves.size(), curvesB.size());
        for (size_t c = 0; c < curveCount; ++c) {
            if (layerMode == AnimationLayerMode::Override || !additiveRefPose) {
                dst.Curves[c] = std::lerp(dst.Curves[c], curvesB[c], layerWeight);
            } else {
                dst.Curves[c] += curvesB[c] * layerWeight;
            }
        }
    }

    void ComposeLayerIntoDestination(const PoseRegister& regA,
                                     const PoseRegister& regB,
                                     bool dstIsRegA,
                                     float layerWeight,
                                     AnimationLayerMode layerMode,
                                     const AnimationPose* additiveRefPose,
                                     const std::vector<float>* maskWeights,
                                     const Skeleton& rig,
                                     const BoneLODPlan* lodPlan,
                                     bool maskedLOD,
                                     bool curvesOnly,
                                     const std::vector<BoneTransform>& bindPose,
                                     PoseRegister& dst,
                                     bool& outAdditiveScaleClampWarning) {
        ComposePoseIntoRegister(regA, regB.Pose, regB.Curves, dstIsRegA, layerWeight, layerMode,
                                additiveRefPose, maskWeights, rig, lodPlan, maskedLOD, curvesOnly,
                                bindPose, dst, outAdditiveScaleClampWarning);
    }

} // namespace

    void AnimatorInstanceState::SampleClipAndCurves(int32_t clipIndex, float timeSeconds, bool loop,
                                                    ChannelKeyCursor* channelCursors, CurveKeyCursor* curveCursors,
                                                    AnimationPose* outPose, float* outCurves,
                                                    const BoneLODPlan* lodPlan) const {
        if (!m_Program || !m_Program->Rig) return;
        const auto& rig = *m_Program->Rig;
        const size_t curveCount = m_Program->CurveNames.size();
        if (outCurves && curveCount > 0) {
            std::fill_n(outCurves, curveCount, 0.0f);
        }
        if (clipIndex < 0 || static_cast<size_t>(clipIndex) >= m_Program->Clips.size()) {
            if (outPose) outPose->InitFromSkeletonBindPose(rig);
            return;
        }
        const auto& entry = m_Program->Clips[static_cast<size_t>(clipIndex)];
        if (outPose) {
            if (lodPlan && lodPlan->IsValidFor(rig.GetBoneCount()) && !lodPlan->IsFullSkeleton()) {
                entry.Clip->SamplePosePreboundMasked(timeSeconds, rig, entry.BoneToChannel,
                                                     m_Program->BindPoseTransforms, *lodPlan,
                                                     *outPose, loop, channelCursors);
            } else {
                entry.Clip->SamplePosePrebound(timeSeconds, rig, entry.BoneToChannel,
                                               m_Program->BindPoseTransforms, *outPose, loop, channelCursors);
            }
        }
        if (outCurves && curveCount > 0 && !entry.CurveToProgramCurve.empty()) {
            entry.Clip->SampleCurves(timeSeconds, loop, entry.CurveToProgramCurve,
                                     curveCursors, outCurves, curveCount);
        }
    }

    void AnimatorInstanceState::SampleStatePoseAndCurves(int32_t stateIndex, double normalizedPhase, double elapsedTime,
                                                         StateCursorBank* cursors, PoseEvalScratch& scratch,
                                                         AnimationPose* outPose, float* outCurves,
                                                         const BoneLODPlan* lodPlan) const {
        if (!m_Program || !m_Program->Rig) return;
        const auto& rig = *m_Program->Rig;
        const size_t boneCount = rig.GetBoneCount();
        const bool maskedLOD = lodPlan && lodPlan->IsValidFor(boneCount) && !lodPlan->IsFullSkeleton();
        const size_t curveCount = m_Program->CurveNames.size();
        if (outCurves && curveCount > 0) {
            std::fill_n(outCurves, curveCount, 0.0f);
        }
        if (stateIndex < 0 || static_cast<size_t>(stateIndex) >= m_Program->States.size()) {
            if (outPose) outPose->InitFromSkeletonBindPose(rig);
            return;
        }

        const auto& s = m_Program->States[static_cast<size_t>(stateIndex)];
        const bool useRawBlend = (s.DistanceMatchingMode != DistanceMatchMode::None && !s.Loop);
        auto getBlendParam = [&](int32_t idx) -> float {
            if (idx < 0) return 0.0f;
            const uint32_t slot = m_Program->Parameters[static_cast<size_t>(idx)].TypedSlotIndex;
            return useRawBlend ? m_FloatValues[slot] : m_SmoothedFloatValues[slot];
        };

        if (s.NodeType == AnimationNodeType::Clip && s.ClipIndex >= 0) {
            const auto& entry = m_Program->Clips[static_cast<size_t>(s.ClipIndex)];
            const float dur = std::max(0.0f, entry.Clip->GetDuration());
            const double tSample = s.Loop
                ? (WrapPhase01(normalizedPhase) * static_cast<double>(dur))
                : elapsedTime;
            ChannelKeyCursor* chCur = (cursors && !cursors->ChannelCursors[0].empty()) ? cursors->ChannelCursors[0].data() : nullptr;
            CurveKeyCursor* cuCur = (cursors && !cursors->CurveCursors[0].empty()) ? cursors->CurveCursors[0].data() : nullptr;
            SampleClipAndCurves(s.ClipIndex, static_cast<float>(tSample), s.Loop, chCur, cuCur, outPose, outCurves, lodPlan);
            return;
        }
        if (s.NodeType == AnimationNodeType::MotionMatching) {
            const uint32_t layerCount = m_MotionMatchBlendStack.GetActiveLayerCount();
            const MirrorDataTable* activeMirror = m_ActivePoseDatabaseOverride
                ? m_ActivePoseDatabaseOverride->GetRuntimeMirrorTable().get()
                : s.PoseDbMirrorTable.get();
            if (layerCount >= 2u) {
                const uint32_t evalCount = std::min<uint32_t>(layerCount, static_cast<uint32_t>(BlendSpace2D::MaxActiveSamples));
                std::array<const AnimationPose*, BlendSpace2D::MaxActiveSamples> posePtrs{};
                std::array<float, BlendSpace2D::MaxActiveSamples> wArr{};
                for (uint32_t i = 0; i < evalCount; ++i) {
                    const auto& layer = m_MotionMatchBlendStack.GetLayer(i);
                    const bool isTop = (i + 1u == evalCount);
                    ChannelKeyCursor* chCur = (isTop && cursors && !cursors->ChannelCursors[0].empty())
                        ? cursors->ChannelCursors[0].data() : nullptr;
                    CurveKeyCursor* cuCur = (isTop && cursors && !cursors->CurveCursors[0].empty())
                        ? cursors->CurveCursors[0].data() : nullptr;
                    float* curveBuf = (outCurves && curveCount > 0) ? scratch.BlendCurves[i].data() : nullptr;
                    AnimationPose* layerPosePtr = outPose ? &scratch.BlendPoses[i] : nullptr;
                    const PoseSearchDatabase* activeDb = m_ActivePoseDatabaseOverride
                        ? m_ActivePoseDatabaseOverride.get()
                        : s.PoseDatabase.get();
                    if (outPose && layer.IsBlendSpace && activeDb && layer.DbBlendSpaceIndex >= 0) {
                        if (scratch.BlendPoses[i].Transforms.size() != boneCount) {
                            scratch.BlendPoses[i].Transforms.resize(boneCount);
                        }
                        if (!activeDb->EvaluateBlendSpacePose(static_cast<uint32_t>(layer.DbBlendSpaceIndex),
                                                              layer.ParamX, layer.ParamY,
                                                              static_cast<float>(layer.Time), layer.Loop,
                                                              rig, scratch.BlendPoses[i])) {
                            scratch.BlendPoses[i].InitFromSkeletonBindPose(rig);
                        }
                        if (curveBuf) std::fill_n(curveBuf, curveCount, 0.0f);
                    } else {
                        SampleClipAndCurves(layer.ProgramClipIndex, static_cast<float>(layer.Time), layer.Loop,
                                            chCur, cuCur, layerPosePtr, curveBuf, lodPlan);
                        if (outPose) {
                            StripClipRootMotionFromPose(layer.ProgramClipIndex, scratch.BlendPoses[i]);
                        }
                    }
                    if (layer.Mirrored && curveBuf) {
                        Detail::SwapMirroredCurves(curveBuf, curveCount, m_Program->MirroredCurvePartner);
                    }
                    if (outPose && layer.Mirrored && activeMirror &&
                        scratch.BlendStackMirrorPose.GetBoneCount() == boneCount) {
                        scratch.BlendPoses[i].BindSkeleton(rig);
                        activeMirror->MirrorPose(scratch.BlendPoses[i], scratch.BlendStackMirrorPose);
                        scratch.BlendPoses[i].Transforms = scratch.BlendStackMirrorPose.Transforms;
                        scratch.BlendPoses[i].BindSkeleton(rig);
                    }
                    posePtrs[i] = &scratch.BlendPoses[i];
                    wArr[i] = layer.Weight;
                }
                if (outPose) {
                    const bool useBlendProfile = m_MMHasBlendProfile && (m_MMBlendProfileBoneScales.size() == boneCount);
                    if (maskedLOD || useBlendProfile) {
                        if (outPose->Transforms.size() != boneCount) {
                            outPose->Transforms = m_Program->BindPoseTransforms;
                        }
                        if (useBlendProfile) {
                            std::array<float, BlendSpace2D::MaxActiveSamples> boneW{};
                            const auto blendBone = [&](size_t b) {
                                m_MotionMatchBlendStack.ComputeWeightsForTimeScale(
                                    m_MMBlendProfileBoneScales[b], boneW.data(), evalCount);
                                glm::vec3 tAcc(0.0f);
                                glm::vec3 sAcc(0.0f);
                                glm::vec4 qAcc(0.0f);
                                glm::quat qRef(1.0f, 0.0f, 0.0f, 0.0f);
                                bool hasRef = false;
                                for (uint32_t i = 0; i < evalCount; ++i) {
                                    const float w = boneW[i];
                                    if (w <= 1e-6f) continue;
                                    const BoneTransform& bt = scratch.BlendPoses[i].Transforms[b];
                                    tAcc += bt.Translation * w;
                                    sAcc += bt.Scale * w;
                                    glm::quat q = glm::normalize(bt.Rotation);
                                    if (!hasRef) { qRef = q; hasRef = true; }
                                    else if (glm::dot(q, qRef) < 0.0f) { q = -q; }
                                    qAcc += glm::vec4(q.x, q.y, q.z, q.w) * w;
                                }
                                glm::quat qFinal(qAcc.w, qAcc.x, qAcc.y, qAcc.z);
                                const float len2 = glm::dot(qFinal, qFinal);
                                outPose->Transforms[b] = BoneTransform(tAcc, len2 > 1e-8f ? glm::normalize(qFinal) : qRef, sAcc);
                            };
                            if (maskedLOD) {
                                for (uint32_t idx : lodPlan->RetainedOrder) {
                                    blendBone(static_cast<size_t>(idx));
                                }
                            } else {
                                for (size_t b = 0; b < boneCount; ++b) {
                                    blendBone(b);
                                }
                            }
                        } else {
                            double wSum = 0.0;
                            for (uint32_t i = 0; i < evalCount; ++i) {
                                if (wArr[i] > 1e-6f) wSum += static_cast<double>(wArr[i]);
                            }
                            const float invSum = (wSum > 1e-8) ? static_cast<float>(1.0 / wSum) : 1.0f;
                            for (uint32_t idx : lodPlan->RetainedOrder) {
                                const size_t b = static_cast<size_t>(idx);
                                glm::vec3 tAcc(0.0f);
                                glm::vec3 sAcc(0.0f);
                                glm::vec4 qAcc(0.0f);
                                glm::quat qRef(1.0f, 0.0f, 0.0f, 0.0f);
                                bool hasRef = false;
                                for (uint32_t i = 0; i < evalCount; ++i) {
                                    const float w = wArr[i] * invSum;
                                    if (w <= 1e-6f) continue;
                                    const BoneTransform& bt = scratch.BlendPoses[i].Transforms[b];
                                    tAcc += bt.Translation * w;
                                    sAcc += bt.Scale * w;
                                    glm::quat q = glm::normalize(bt.Rotation);
                                    if (!hasRef) { qRef = q; hasRef = true; }
                                    else if (glm::dot(q, qRef) < 0.0f) { q = -q; }
                                    qAcc += glm::vec4(q.x, q.y, q.z, q.w) * w;
                                }
                                glm::quat qFinal(qAcc.w, qAcc.x, qAcc.y, qAcc.z);
                                const float len2 = glm::dot(qFinal, qFinal);
                                outPose->Transforms[b] = BoneTransform(tAcc, len2 > 1e-8f ? glm::normalize(qFinal) : qRef, sAcc);
                            }
                        }
                        outPose->BindSkeleton(rig);
                    } else if (!BlendSpace2D::BlendPosesWeighted(posePtrs.data(), wArr.data(), evalCount, *outPose)) {
                        outPose->InitFromSkeletonBindPose(rig);
                    }
                }
                if (outCurves && curveCount > 0) {
                    double wSum = 0.0;
                    for (uint32_t i = 0; i < evalCount; ++i) {
                        if (wArr[i] > 1e-6f) wSum += static_cast<double>(wArr[i]);
                    }
                    const float invSum = (wSum > 1e-8) ? static_cast<float>(1.0 / wSum) : 1.0f;
                    for (uint32_t i = 0; i < evalCount; ++i) {
                        const float w = wArr[i] * invSum;
                        if (w <= 1e-6f) continue;
                        const float* srcC = scratch.BlendCurves[i].data();
                        for (size_t c = 0; c < curveCount; ++c) {
                            outCurves[c] += srcC[c] * w;
                        }
                    }
                }
                return;
            }
            int32_t clipIdx = s.FallbackClipIndex;
            double sampleT = elapsedTime;
            bool sampleLoop = s.Loop;
            bool sampleMirrored = false;
            if (const auto* top = m_MotionMatchBlendStack.GetTopLayer()) {
                const PoseSearchDatabase* activeDb = m_ActivePoseDatabaseOverride
                    ? m_ActivePoseDatabaseOverride.get()
                    : s.PoseDatabase.get();
                if (top->IsBlendSpace && activeDb && top->DbBlendSpaceIndex >= 0 && outPose) {
                    if (outPose->Transforms.size() != boneCount) {
                        outPose->Transforms.resize(boneCount);
                    }
                    if (!activeDb->EvaluateBlendSpacePose(static_cast<uint32_t>(top->DbBlendSpaceIndex),
                                                          top->ParamX, top->ParamY,
                                                          static_cast<float>(top->Time), top->Loop,
                                                          rig, *outPose)) {
                        outPose->InitFromSkeletonBindPose(rig);
                    }
                    if (outCurves && curveCount > 0) {
                        std::fill_n(outCurves, curveCount, 0.0f);
                    }
                    if (top->Mirrored && activeMirror &&
                        scratch.BlendStackMirrorPose.GetBoneCount() == boneCount) {
                        outPose->BindSkeleton(rig);
                        activeMirror->MirrorPose(*outPose, scratch.BlendStackMirrorPose);
                        outPose->Transforms = scratch.BlendStackMirrorPose.Transforms;
                        outPose->BindSkeleton(rig);
                    }
                    return;
                }
                if (top->ProgramClipIndex >= 0) {
                    clipIdx = top->ProgramClipIndex;
                    sampleT = top->Time;
                    sampleLoop = top->Loop;
                    sampleMirrored = top->Mirrored;
                }
            } else if (m_MotionMatchActiveDbClip >= 0 &&
                       static_cast<size_t>(m_MotionMatchActiveDbClip) < s.PoseDbClipToProgramClip.size()) {
                const int32_t mapped = s.PoseDbClipToProgramClip[static_cast<size_t>(m_MotionMatchActiveDbClip)];
                if (mapped >= 0) {
                    clipIdx = mapped;
                    sampleT = m_MotionMatchActiveTime;
                    sampleLoop = s.Loop && m_MotionMatchActiveClipLoop;
                }
            }
            if (clipIdx >= 0) {
                ChannelKeyCursor* chCur = (cursors && !cursors->ChannelCursors[0].empty()) ? cursors->ChannelCursors[0].data() : nullptr;
                CurveKeyCursor* cuCur = (cursors && !cursors->CurveCursors[0].empty()) ? cursors->CurveCursors[0].data() : nullptr;
                SampleClipAndCurves(clipIdx, static_cast<float>(sampleT), sampleLoop, chCur, cuCur, outPose, outCurves, lodPlan);
                if (outPose) {
                    StripClipRootMotionFromPose(clipIdx, *outPose);
                }
                if (sampleMirrored && outCurves) {
                    Detail::SwapMirroredCurves(outCurves, curveCount, m_Program->MirroredCurvePartner);
                }
                if (outPose && sampleMirrored && activeMirror &&
                    scratch.BlendStackMirrorPose.GetBoneCount() == boneCount) {
                    outPose->BindSkeleton(rig);
                    activeMirror->MirrorPose(*outPose, scratch.BlendStackMirrorPose);
                    outPose->Transforms = scratch.BlendStackMirrorPose.Transforms;
                    outPose->BindSkeleton(rig);
                }
                return;
            }
        }

        if ((s.NodeType == AnimationNodeType::BlendSpace1D && s.Blend1D) ||
            (s.NodeType == AnimationNodeType::BlendSpace2D && s.Blend2D)) {
            std::array<BlendSampleWeight, BlendSpace2D::MaxActiveSamples> weights{};
            size_t count = 0;
            if (s.NodeType == AnimationNodeType::BlendSpace1D) {
                count = s.Blend1D->EvaluateWeights(getBlendParam(s.BlendParamXIndex), weights.data(), 2);
            } else {
                count = s.Blend2D->EvaluateWeights(glm::vec2(getBlendParam(s.BlendParamXIndex), getBlendParam(s.BlendParamYIndex)),
                                                   weights.data(), BlendSpace2D::MaxActiveSamples);
            }
            if (count == 0) {
                if (outPose) outPose->InitFromSkeletonBindPose(rig);
                return;
            }

            std::array<SyncGroupSampleInput, BlendSpace2D::MaxActiveSamples> syncInputs{};
            std::array<float, BlendSpace2D::MaxActiveSamples> wArr{};
            std::array<float, BlendSpace2D::MaxActiveSamples> times{};
            std::array<int32_t, BlendSpace2D::MaxActiveSamples> clipIndices{};
            for (size_t i = 0; i < count; ++i) {
                const uint32_t pIdx = weights[i].PointIndex;
                const int32_t cIdx = (pIdx < s.PointClipIndices.size()) ? s.PointClipIndices[pIdx] : -1;
                clipIndices[i] = cIdx;
                syncInputs[i].Clip = (cIdx >= 0) ? m_Program->Clips[static_cast<size_t>(cIdx)].Clip.get() : nullptr;
                syncInputs[i].Weight = weights[i].Weight;
                wArr[i] = weights[i].Weight;
                syncInputs[i].Role = (pIdx < s.PointSyncRoles.size())
                    ? s.PointSyncRoles[pIdx]
                    : SyncGroupRole::AutoHighestWeight;
            }

            float blendedDur = 1.0f;
            size_t leaderIdx = 0u;
            const double sampleArg = s.Loop ? normalizedPhase : elapsedTime;
            SyncGroupRuntime::ComputeAlignedSampleTimes(
                std::span<const SyncGroupSampleInput>(syncInputs.data(), count),
                sampleArg, s.Loop, s.Loop, std::span<float>(times.data(), count), blendedDur, &leaderIdx);

            if (s.DistanceMatchingMode != DistanceMatchMode::None && !s.Loop && leaderIdx < count) {
                const uint32_t leaderPtIdx = weights[leaderIdx].PointIndex;
                const AnimationFloatCurve* leaderCurve = (leaderPtIdx < s.PointDistanceCurves.size())
                    ? s.PointDistanceCurves[leaderPtIdx] : nullptr;
                const float leaderZero = (leaderPtIdx < s.PointDistanceZeroTimes.size())
                    ? s.PointDistanceZeroTimes[leaderPtIdx] : 0.0f;
                const AnimationClip* leaderClip = syncInputs[leaderIdx].Clip;
                if (leaderCurve && leaderClip) {
                    const float leaderDur = std::max(0.0f, leaderClip->GetDuration());
                    const double leaderT = std::clamp(elapsedTime, 0.0, static_cast<double>(leaderDur));
                    times[leaderIdx] = static_cast<float>(leaderT);
                    const float leaderDist = leaderCurve->Evaluate(static_cast<float>(leaderT));
                    for (size_t i = 0; i < count; ++i) {
                        if (i == leaderIdx) continue;
                        const uint32_t ptIdx = weights[i].PointIndex;
                        const AnimationFloatCurve* ptCurve = (ptIdx < s.PointDistanceCurves.size())
                            ? s.PointDistanceCurves[ptIdx] : nullptr;
                        if (!ptCurve) continue;
                        const float ptZero = (ptIdx < s.PointDistanceZeroTimes.size())
                            ? s.PointDistanceZeroTimes[ptIdx] : 0.0f;
                        const float ptDur = syncInputs[i].Clip ? std::max(0.0f, syncInputs[i].Clip->GetDuration()) : 0.0f;
                        if (s.DistanceMatchingMode == DistanceMatchMode::ToTarget) {
                            if (leaderT < static_cast<double>(leaderZero)) {
                                times[i] = DistanceMatching::FindTimeForDistance(*ptCurve, leaderDist);
                            } else {
                                const double settle = leaderT - static_cast<double>(leaderZero);
                                times[i] = std::clamp(static_cast<float>(static_cast<double>(ptZero) + settle), 0.0f, ptDur);
                            }
                        } else {
                            times[i] = DistanceMatching::FindTimeForDistance(*ptCurve, leaderDist);
                        }
                    }
                }
            }

            if (count == 1) {
                ChannelKeyCursor* chCur = (cursors && !cursors->ChannelCursors[0].empty()) ? cursors->ChannelCursors[0].data() : nullptr;
                CurveKeyCursor* cuCur = (cursors && !cursors->CurveCursors[0].empty()) ? cursors->CurveCursors[0].data() : nullptr;
                SampleClipAndCurves(clipIndices[0], times[0], s.Loop, chCur, cuCur, outPose, outCurves, lodPlan);
                return;
            }

            std::array<const AnimationPose*, BlendSpace2D::MaxActiveSamples> posePtrs{};
            for (size_t i = 0; i < count; ++i) {
                ChannelKeyCursor* chCur = (cursors && !cursors->ChannelCursors[i].empty()) ? cursors->ChannelCursors[i].data() : nullptr;
                CurveKeyCursor* cuCur = (cursors && !cursors->CurveCursors[i].empty()) ? cursors->CurveCursors[i].data() : nullptr;
                float* curveBuf = (outCurves && curveCount > 0) ? scratch.BlendCurves[i].data() : nullptr;
                SampleClipAndCurves(clipIndices[i], times[i], s.Loop, chCur, cuCur, outPose ? &scratch.BlendPoses[i] : nullptr, curveBuf, lodPlan);
                posePtrs[i] = &scratch.BlendPoses[i];
            }

            if (outPose) {
                if (s.NodeType == AnimationNodeType::BlendSpace1D) {
                    const bool ok = maskedLOD
                        ? AnimationPose::BlendInPlaceMasked(scratch.BlendPoses[0], scratch.BlendPoses[1], wArr[1], *lodPlan, *outPose)
                        : AnimationPose::BlendInPlace(scratch.BlendPoses[0], scratch.BlendPoses[1], wArr[1], *outPose);
                    if (!ok) {
                        outPose->InitFromSkeletonBindPose(rig);
                    }
                } else if (maskedLOD) {
                    if (outPose->Transforms.size() != boneCount) {
                        outPose->Transforms = m_Program->BindPoseTransforms;
                    }
                    double wSum = 0.0;
                    for (size_t i = 0; i < count; ++i) {
                        if (wArr[i] > 1e-6f) wSum += static_cast<double>(wArr[i]);
                    }
                    const float invSum = (wSum > 1e-8) ? static_cast<float>(1.0 / wSum) : 1.0f;
                    for (uint32_t idx : lodPlan->RetainedOrder) {
                        const size_t b = static_cast<size_t>(idx);
                        glm::vec3 tAcc(0.0f);
                        glm::vec3 sAcc(0.0f);
                        glm::vec4 qAcc(0.0f);
                        glm::quat qRef(1.0f, 0.0f, 0.0f, 0.0f);
                        bool hasRef = false;
                        for (size_t i = 0; i < count; ++i) {
                            const float w = wArr[i] * invSum;
                            if (w <= 1e-6f) continue;
                            const BoneTransform& bt = scratch.BlendPoses[i].Transforms[b];
                            tAcc += bt.Translation * w;
                            sAcc += bt.Scale * w;
                            glm::quat q = glm::normalize(bt.Rotation);
                            if (!hasRef) {
                                qRef = q;
                                hasRef = true;
                            } else if (glm::dot(q, qRef) < 0.0f) {
                                q = -q;
                            }
                            qAcc += glm::vec4(q.x, q.y, q.z, q.w) * w;
                        }
                        glm::quat qFinal(qAcc.w, qAcc.x, qAcc.y, qAcc.z);
                        const float len2 = glm::dot(qFinal, qFinal);
                        outPose->Transforms[b] = BoneTransform(tAcc, len2 > 1e-8f ? glm::normalize(qFinal) : qRef, sAcc);
                    }
                    outPose->BindSkeleton(rig);
                } else {
                    if (!BlendSpace2D::BlendPosesWeighted(posePtrs.data(), wArr.data(), count, *outPose)) {
                        outPose->InitFromSkeletonBindPose(rig);
                    }
                }
            }

            if (outCurves && curveCount > 0) {
                double wSum = 0.0;
                for (size_t i = 0; i < count; ++i) {
                    if (wArr[i] > 1e-6f) wSum += static_cast<double>(wArr[i]);
                }
                const float invSum = (wSum > 1e-8) ? static_cast<float>(1.0 / wSum) : 1.0f;
                for (size_t i = 0; i < count; ++i) {
                    const float w = wArr[i] * invSum;
                    if (w <= 1e-6f) continue;
                    const float* srcC = scratch.BlendCurves[i].data();
                    for (size_t c = 0; c < curveCount; ++c) {
                        outCurves[c] += srcC[c] * w;
                    }
                }
            }
            return;
        }

        if (outPose) outPose->InitFromSkeletonBindPose(rig);
    }

    void AnimatorInstanceState::BuildActiveOpMask(PoseEvalScratch& scratch, uint8_t currentLOD) const {
        if (!m_Program) return;
        const size_t opCount = m_Program->Ops.size();
        if (scratch.ActiveOps.size() < opCount) {
            scratch.ActiveOps.resize(opCount, 0);
        }
        std::fill_n(scratch.ActiveOps.data(), opCount, uint8_t(0));

        uint32_t activeCount = 0;
        uint32_t prunedCount = 0;
        for (size_t i = 0; i < opCount; ++i) {
            const auto& op = m_Program->Ops[i];
            bool active = false;

            if (currentLOD > op.MaxLOD) {
                active = false;
            } else {
                switch (op.Kind) {
                    case CompiledPoseOpKind::SampleClip: {
                        if (op.Flags & PoseOpFlag_DirectClip) {
                            active = true;
                            break;
                        }
                        [[fallthrough]];
                    }
                    case CompiledPoseOpKind::SampleBlendSpace1D:
                    case CompiledPoseOpKind::SampleBlendSpace2D: {
                        if (op.Flags & PoseOpFlag_BaseSource) {
                            active = (m_CurrentStateIndex >= 0 && op.DataIndex == m_CurrentStateIndex &&
                                      !(m_IsTransitioning && m_InterruptedFadeActive));
                        } else if (op.Flags & PoseOpFlag_BaseTarget) {
                            active = (m_IsTransitioning && m_TargetStateIndex >= 0 && op.DataIndex == m_TargetStateIndex);
                        } else if (op.Flags & PoseOpFlag_LayerContinuous) {
                            float cw = 0.0f, aw = 0.0f;
                            int32_t mask = -1;
                            ComputeLayerSlotWeights(static_cast<size_t>(op.DataIndex), currentLOD, cw, aw, mask);
                            active = (cw > 1e-6f);
                        } else if (op.Flags & PoseOpFlag_LayerAction) {
                            float cw = 0.0f, aw = 0.0f;
                            int32_t mask = -1;
                            ComputeLayerSlotWeights(static_cast<size_t>(op.DataIndex), currentLOD, cw, aw, mask);
                            active = (aw > 1e-6f);
                        }
                        break;
                    }
                    case CompiledPoseOpKind::BlendTwoPoses: {
                        if (op.Flags & PoseOpFlag_ComposeSlotAction) {
                            float cw = 0.0f, aw = 0.0f;
                            int32_t mask = -1;
                            ComputeLayerSlotWeights(static_cast<size_t>(op.DataIndex), currentLOD, cw, aw, mask);
                            active = (aw > 1e-6f);
                        } else {
                            active = (m_IsTransitioning && m_TargetStateIndex >= 0);
                        }
                        break;
                    }
                    case CompiledPoseOpKind::ApplyInertialization:
                        active = (m_Inertializer.Active && m_Inertializer.Elapsed < m_Inertializer.Duration);
                        break;
                    case CompiledPoseOpKind::BlendLayerOverride:
                    case CompiledPoseOpKind::BlendLayerAdditive: {
                        if (op.Flags & PoseOpFlag_GraphOverlay) {
                            active = true;
                        } else {
                            float cw = 0.0f, aw = 0.0f;
                            int32_t mask = -1;
                            ComputeLayerSlotWeights(static_cast<size_t>(op.DataIndex), currentLOD, cw, aw, mask);
                            active = (cw > 1e-6f || aw > 1e-6f);
                        }
                        break;
                    }
                    case CompiledPoseOpKind::ApplyLocalBoneOverride:
                    case CompiledPoseOpKind::OutputPose:
                        active = true;
                        break;
                    case CompiledPoseOpKind::RuntimeRetarget:
                        active = (op.DataIndex >= 0 &&
                                  static_cast<size_t>(op.DataIndex) < m_Program->RuntimeRetargetNodes.size() &&
                                  m_Program->RuntimeRetargetNodes[static_cast<size_t>(op.DataIndex)].Table != nullptr);
                        break;
                    case CompiledPoseOpKind::MotionMatch:
                        active = (m_CurrentStateIndex >= 0 && op.DataIndex == m_CurrentStateIndex &&
                                  !(m_IsTransitioning && m_InterruptedFadeActive));
                        break;
                    case CompiledPoseOpKind::BlendByBool:
                    case CompiledPoseOpKind::BlendByInt:
                    case CompiledPoseOpKind::SelectPoseByEnum:
                    case CompiledPoseOpKind::SaveCachedPose:
                    case CompiledPoseOpKind::UseCachedPose:
                    case CompiledPoseOpKind::ApplyOffsetRootBone:
                    case CompiledPoseOpKind::ApplyLocomotionWarping:
                    case CompiledPoseOpKind::ApplyFootIK:
                    case CompiledPoseOpKind::ApplyLookAtIK:
                    case CompiledPoseOpKind::ApplyHandIK:
                    case CompiledPoseOpKind::ApplyChainIK:
                    case CompiledPoseOpKind::ApplySpringBones:
                    case CompiledPoseOpKind::EvaluateSlot:
                    case CompiledPoseOpKind::InvokeLinkedLayer:
                    case CompiledPoseOpKind::ExecuteRigGraph:
                    case CompiledPoseOpKind::ResetToBindPose:
                    case CompiledPoseOpKind::RecordPoseHistory:
                    case CompiledPoseOpKind::SelectByChooser:
                        active = true;
                        break;
                }
            }

            scratch.ActiveOps[i] = active ? 1u : 0u;
            if (active) ++activeCount;
            else ++prunedCount;
        }

        scratch.LastActiveOpCount = activeCount;
        scratch.LastPrunedOpCount = prunedCount;
        PruneInactiveBranchProducers(scratch, currentLOD);
    }

    void AnimatorInstanceState::ExecuteActiveOps(PoseEvalScratch& scratch, uint32_t activeBoneCount,
                                                 const BoneLODPlan* lodPlan,
                                                 const PoseEvalContext* evalContext) {
        ExecuteActiveOpsInternal(scratch, activeBoneCount, false, lodPlan, evalContext);
    }

    void AnimatorInstanceState::SampleActiveCurvesOnly(PoseEvalScratch& scratch) {
        if (!m_Program || m_Program->CurveNames.empty()) return;
        ExecuteActiveOpsInternal(scratch, 0, true, nullptr, nullptr);
    }

    void AnimatorInstanceState::ExecuteActiveOpsInternal(PoseEvalScratch& scratch, uint32_t activeBoneCount,
                                                         bool curvesOnly, const BoneLODPlan* lodPlan,
                                                         const PoseEvalContext* evalContext) {
        (void)evalContext;
        if (!m_Program || !m_Program->Rig) return;
        const auto& rig = *m_Program->Rig;
        const size_t boneCount = rig.GetBoneCount();
        const bool hasLODPlan = !curvesOnly && lodPlan && lodPlan->IsValidFor(boneCount);
        const bool maskedLOD = hasLODPlan && !lodPlan->IsFullSkeleton();
        const size_t curveCount = m_Program->CurveNames.size();
        const size_t opCount = m_Program->Ops.size();

        auto copyPoseBones = [&](const AnimationPose& src, AnimationPose& dst) {
            if (maskedLOD) {
                if (dst.Transforms.size() != boneCount) dst.Transforms = m_Program->BindPoseTransforms;
                for (uint32_t b : lodPlan->RetainedOrder) {
                    dst.Transforms[b] = src.Transforms[b];
                }
            } else {
                for (size_t b = 0; b < boneCount; ++b) {
                    dst.Transforms[b] = src.Transforms[b];
                }
            }
            dst.BindSkeleton(rig);
        };
        auto blendPosesLOD = [&](const AnimationPose& a, const AnimationPose& b, float w, AnimationPose& dst) {
            if (maskedLOD) {
                AnimationPose::BlendInPlaceMasked(a, b, w, *lodPlan, dst);
            } else {
                AnimationPose::BlendInPlace(a, b, w, dst);
            }
        };

        scratch.EnsureCapacity(std::max<uint32_t>(4u, m_Program->RequiredPoseRegisters),
                               static_cast<uint32_t>(boneCount),
                               static_cast<uint32_t>(curveCount),
                               opCount);
        if (!m_Program->RigGraphs.empty()) {
            uint32_t maxRigRegs = 1u;
            uint32_t maxRigSprings = 0u;
            size_t maxRigControls = 0u;
            size_t maxRigNulls = 0u;
            for (const auto& rg : m_Program->RigGraphs) {
                if (rg) {
                    maxRigRegs = std::max(maxRigRegs, rg->RegisterCount);
                    maxRigSprings = std::max(maxRigSprings, rg->SpringSlotCount);
                    maxRigControls = std::max(maxRigControls, rg->Controls.size());
                    maxRigNulls = std::max(maxRigNulls, rg->Nulls.size());
                }
            }
            scratch.RigScratch.EnsureCapacity(maxRigRegs, boneCount, maxRigSprings, maxRigControls, maxRigNulls);
        }
        if (scratch.ActiveOps.size() < opCount) {
            BuildActiveOpMask(scratch, 0);
        }

        const uint16_t accReg = !m_Program->Ops.empty() ? m_Program->Ops.back().SrcRegA : 0u;
        if (m_CurrentStateIndex < 0) {
            if (!curvesOnly) scratch.Registers[0].Pose.InitFromSkeletonBindPose(rig);
            std::fill(scratch.Registers[0].Curves.begin(), scratch.Registers[0].Curves.end(), 0.0f);
            if (accReg != 0u && accReg < scratch.Registers.size()) {
                if (!curvesOnly) scratch.Registers[accReg].Pose.InitFromSkeletonBindPose(rig);
                std::fill(scratch.Registers[accReg].Curves.begin(), scratch.Registers[accReg].Curves.end(), 0.0f);
            }
        }

        bool rootMotionCompensated = curvesOnly;
        auto compensateBaseRootMotion = [&](PoseRegister& baseReg) {
            if (rootMotionCompensated) return;
            rootMotionCompensated = true;
            const int32_t dominantState = (m_IsTransitioning && GetTransitionProgress() >= 0.5f && m_TargetStateIndex >= 0)
                ? m_TargetStateIndex : m_CurrentStateIndex;
            const int32_t domClipIdx = GetStateDominantClipIndex(dominantState, true);
            if (domClipIdx >= 0) {
                const auto& entry = m_Program->Clips[static_cast<size_t>(domClipIdx)];
                const auto& rm = entry.Clip->GetRootMotion();
                if (rm.Mode != RootMotionMode::None && entry.LocomotionBoneIndex >= 0 &&
                    static_cast<size_t>(entry.LocomotionBoneIndex) < boneCount) {
                    auto& xf = baseReg.Pose.Transforms[static_cast<size_t>(entry.LocomotionBoneIndex)];
                    if (rm.ExtractTranslationX || rm.ExtractTranslationY || rm.ExtractTranslationZ) {
                        glm::vec3 charPos = glm::vec3(entry.LocomotionParentBindGlobal * glm::vec4(xf.Translation, 1.0f));
                        const glm::vec3 bindCharPos = glm::vec3(entry.LocomotionParentBindGlobal * glm::vec4(entry.LocomotionBindTransform.Translation, 1.0f));
                        if (rm.ExtractTranslationX) charPos.x = bindCharPos.x;
                        if (rm.ExtractTranslationY) charPos.y = bindCharPos.y;
                        if (rm.ExtractTranslationZ) charPos.z = bindCharPos.z;
                        xf.Translation = glm::vec3(entry.LocomotionParentBindGlobalInv * glm::vec4(charPos, 1.0f));
                    }
                    if (rm.ExtractYaw) {
                        const glm::quat charRot = entry.LocomotionParentBindRot * xf.Rotation;
                        const glm::quat bindCharRot = entry.LocomotionParentBindRot * entry.LocomotionBindTransform.Rotation;
                        xf.Rotation = glm::normalize(glm::conjugate(entry.LocomotionParentBindRot) * RemoveYawFromQuat(charRot, bindCharRot));
                    }
                }
            }
        };

        for (size_t opIdx = 0; opIdx < opCount; ++opIdx) {
            const auto& op = m_Program->Ops[opIdx];
            if (!scratch.ActiveOps[opIdx]) {
                const bool isChainSkip =
                    (op.Flags & (PoseOpFlag_BaseSource | PoseOpFlag_BaseTarget |
                                 PoseOpFlag_LayerContinuous | PoseOpFlag_LayerAction)) == 0u &&
                    op.Kind != CompiledPoseOpKind::OutputPose &&
                    op.SrcRegA != 0xFFFFu && op.DstReg != op.SrcRegA &&
                    op.DstReg < scratch.DemandedRegs.size() && scratch.DemandedRegs[op.DstReg] != 0u;
                if (isChainSkip) {
                    const auto& regA = scratch.Registers[op.SrcRegA];
                    auto& dst = scratch.Registers[op.DstReg];
                    if (!curvesOnly) copyPoseBones(regA.Pose, dst.Pose);
                    for (size_t c = 0; c < curveCount; ++c) dst.Curves[c] = regA.Curves[c];
                }
                continue;
            }

            if (!rootMotionCompensated &&
                (op.Kind == CompiledPoseOpKind::BlendLayerOverride ||
                 op.Kind == CompiledPoseOpKind::BlendLayerAdditive ||
                 op.Kind == CompiledPoseOpKind::ApplyLocalBoneOverride ||
                 op.Kind == CompiledPoseOpKind::ApplyOffsetRootBone ||
                 op.Kind == CompiledPoseOpKind::ApplyLocomotionWarping ||
                 op.Kind == CompiledPoseOpKind::ApplyFootIK ||
                 op.Kind == CompiledPoseOpKind::ApplyLookAtIK ||
                 op.Kind == CompiledPoseOpKind::ApplyHandIK ||
                 op.Kind == CompiledPoseOpKind::ApplyChainIK ||
                 op.Kind == CompiledPoseOpKind::ApplySpringBones ||
                 op.Kind == CompiledPoseOpKind::OutputPose ||
                 op.Kind == CompiledPoseOpKind::RecordPoseHistory ||
                 op.Kind == CompiledPoseOpKind::SelectByChooser)) {
                compensateBaseRootMotion(scratch.Registers[op.SrcRegA]);
            }

            if (ExecuteGraphPoseOp(op, scratch, curvesOnly, lodPlan, evalContext)) {
                continue;
            }

            switch (op.Kind) {
                case CompiledPoseOpKind::SampleClip:
                case CompiledPoseOpKind::SampleBlendSpace1D:
                case CompiledPoseOpKind::SampleBlendSpace2D: {
                    auto& dst = scratch.Registers[op.DstReg];
                    AnimationPose* dstPose = curvesOnly ? nullptr : &dst.Pose;
                    float* dstC = curveCount ? dst.Curves.data() : nullptr;
                    const BoneLODPlan* samplePlan = maskedLOD ? lodPlan : nullptr;
                    if (op.Flags & PoseOpFlag_BaseSource) {
                        SampleStatePoseAndCurves(op.DataIndex, m_CurrentPhase, m_CurrentTime, &m_BaseSourceCursors,
                                                 scratch, dstPose, dstC, samplePlan);
                    } else if (op.Flags & PoseOpFlag_BaseTarget) {
                        SampleStatePoseAndCurves(op.DataIndex, m_TargetPhase, m_TargetTime, &m_BaseTargetCursors,
                                                 scratch, dstPose, dstC, samplePlan);
                    } else if (op.Flags & PoseOpFlag_LayerContinuous) {
                        const auto& layerDef = m_Program->Layers[static_cast<size_t>(op.DataIndex)];
                        auto& rt = m_LayerStates[static_cast<size_t>(op.DataIndex)];
                        if (layerDef.Blend2D != nullptr) {
                            const float px = GetSmoothedFloat(layerDef.BlendParamXIndex, 0.0f);
                            const float py = GetSmoothedFloat(layerDef.BlendParamYIndex, 0.0f);
                            std::array<BlendSampleWeight, BlendSpace2D::MaxActiveSamples> weights{};
                            const size_t count = layerDef.Blend2D->EvaluateWeights(
                                glm::vec2(px, py), weights.data(), BlendSpace2D::MaxActiveSamples);
                            if (count == 0) {
                                if (dstPose) dstPose->InitFromSkeletonBindPose(rig);
                                if (dstC && curveCount > 0) std::fill_n(dstC, curveCount, 0.0f);
                            } else if (count == 1) {
                                const uint32_t pIdx = weights[0].PointIndex;
                                const int32_t cIdx = (pIdx < layerDef.PointClipIndices.size())
                                    ? layerDef.PointClipIndices[pIdx] : -1;
                                SampleClipAndCurves(cIdx, static_cast<float>(rt.ContinuousTime), layerDef.Loop,
                                                    nullptr, nullptr, dstPose, dstC, samplePlan);
                            } else {
                                std::array<const AnimationPose*, BlendSpace2D::MaxActiveSamples> posePtrs{};
                                std::array<float, BlendSpace2D::MaxActiveSamples> wArr{};
                                for (size_t i = 0; i < count; ++i) {
                                    const uint32_t pIdx = weights[i].PointIndex;
                                    const int32_t cIdx = (pIdx < layerDef.PointClipIndices.size())
                                        ? layerDef.PointClipIndices[pIdx] : -1;
                                    wArr[i] = weights[i].Weight;
                                    float* curveBuf = (dstC && curveCount > 0) ? scratch.BlendCurves[i].data() : nullptr;
                                    SampleClipAndCurves(cIdx, static_cast<float>(rt.ContinuousTime), layerDef.Loop,
                                                        nullptr, nullptr, dstPose ? &scratch.BlendPoses[i] : nullptr,
                                                        curveBuf, samplePlan);
                                    posePtrs[i] = &scratch.BlendPoses[i];
                                }
                                if (dstPose) {
                                    if (maskedLOD) {
                                        if (dstPose->Transforms.size() != boneCount) {
                                            dstPose->Transforms = m_Program->BindPoseTransforms;
                                        }
                                        double wSum = 0.0;
                                        for (size_t i = 0; i < count; ++i) {
                                            if (wArr[i] > 1e-6f) wSum += static_cast<double>(wArr[i]);
                                        }
                                        const float invSum = (wSum > 1e-8) ? static_cast<float>(1.0 / wSum) : 1.0f;
                                        for (uint32_t idx : lodPlan->RetainedOrder) {
                                            const size_t b = static_cast<size_t>(idx);
                                            glm::vec3 tAcc(0.0f);
                                            glm::vec3 sAcc(0.0f);
                                            glm::vec4 qAcc(0.0f);
                                            glm::quat qRef(1.0f, 0.0f, 0.0f, 0.0f);
                                            bool hasRef = false;
                                            for (size_t i = 0; i < count; ++i) {
                                                const float w = wArr[i] * invSum;
                                                if (w <= 1e-6f) continue;
                                                const BoneTransform& bt = scratch.BlendPoses[i].Transforms[b];
                                                tAcc += bt.Translation * w;
                                                sAcc += bt.Scale * w;
                                                glm::quat q = glm::normalize(bt.Rotation);
                                                if (!hasRef) {
                                                    qRef = q;
                                                    hasRef = true;
                                                } else if (glm::dot(q, qRef) < 0.0f) {
                                                    q = -q;
                                                }
                                                qAcc += glm::vec4(q.x, q.y, q.z, q.w) * w;
                                            }
                                            glm::quat qFinal(qAcc.w, qAcc.x, qAcc.y, qAcc.z);
                                            const float len2 = glm::dot(qFinal, qFinal);
                                            dstPose->Transforms[b] = BoneTransform(tAcc, len2 > 1e-8f ? glm::normalize(qFinal) : qRef, sAcc);
                                        }
                                        dstPose->BindSkeleton(rig);
                                    } else {
                                        if (!BlendSpace2D::BlendPosesWeighted(posePtrs.data(), wArr.data(), count, *dstPose)) {
                                            dstPose->InitFromSkeletonBindPose(rig);
                                        }
                                    }
                                }
                                if (dstC && curveCount > 0) {
                                    std::fill_n(dstC, curveCount, 0.0f);
                                    double wSum = 0.0;
                                    for (size_t i = 0; i < count; ++i) {
                                        if (wArr[i] > 1e-6f) wSum += static_cast<double>(wArr[i]);
                                    }
                                    const float invSum = (wSum > 1e-8) ? static_cast<float>(1.0 / wSum) : 1.0f;
                                    for (size_t i = 0; i < count; ++i) {
                                        const float w = wArr[i] * invSum;
                                        if (w <= 1e-6f) continue;
                                        const float* srcC = scratch.BlendCurves[i].data();
                                        for (size_t c = 0; c < curveCount; ++c) {
                                            dstC[c] += srcC[c] * w;
                                        }
                                    }
                                }
                            }
                        } else {
                            SampleClipAndCurves(layerDef.ClipIndex, static_cast<float>(rt.ContinuousTime), layerDef.Loop,
                                                rt.ContinuousChannelCursors.empty() ? nullptr : rt.ContinuousChannelCursors.data(),
                                                rt.ContinuousCurveCursors.empty() ? nullptr : rt.ContinuousCurveCursors.data(),
                                                dstPose, dstC, samplePlan);
                        }
                    } else if (op.Flags & PoseOpFlag_LayerAction) {
                        auto& rt = m_LayerStates[static_cast<size_t>(op.DataIndex)];
                        const auto& actionDef = m_Program->Actions[static_cast<size_t>(rt.Action.ActionIndex)];
                        SampleClipAndCurves(actionDef.ClipIndex, static_cast<float>(rt.Action.ClipTime), false,
                                            rt.ActionChannelCursors.empty() ? nullptr : rt.ActionChannelCursors.data(),
                                            rt.ActionCurveCursors.empty() ? nullptr : rt.ActionCurveCursors.data(),
                                            dstPose, dstC, samplePlan);
                        if (rt.Action.ActionInertializer.Active &&
                            rt.Action.ActionInertializer.Elapsed < rt.Action.ActionInertializer.Duration) {
                            float h0 = 0.0f, h1 = 0.0f;
                            EvaluateQuinticKernel(rt.Action.ActionInertializer.Elapsed,
                                                  rt.Action.ActionInertializer.Duration, h0, h1);
                            if (!curvesOnly) {
                                auto applyActionBone = [&](size_t b) {
                                    auto& xf = dst.Pose.Transforms[b];
                                    xf.Translation += rt.Action.ActionInertializer.TransX0[b] * h0 + rt.Action.ActionInertializer.TransV0[b] * h1;
                                    const glm::vec3 pRot = rt.Action.ActionInertializer.RotX0[b] * h0 + rt.Action.ActionInertializer.RotV0[b] * h1;
                                    xf.Rotation = glm::normalize(QuatExpOffset(pRot) * glm::normalize(xf.Rotation));
                                    xf.Scale = glm::max(xf.Scale + rt.Action.ActionInertializer.ScaleX0[b] * h0 + rt.Action.ActionInertializer.ScaleV0[b] * h1, glm::vec3(1e-4f));
                                };
                                if (maskedLOD) {
                                    for (uint32_t b : lodPlan->RetainedOrder) applyActionBone(static_cast<size_t>(b));
                                } else {
                                    for (size_t b = 0; b < boneCount; ++b) applyActionBone(b);
                                }
                            }
                            for (size_t c = 0; c < curveCount; ++c) {
                                dst.Curves[c] += rt.Action.ActionInertializer.CurveX0[c] * h0 + rt.Action.ActionInertializer.CurveV0[c] * h1;
                            }
                        } else if (!curvesOnly && rt.Action.HasInterruptedPose && rt.Action.InterruptedFadeDuration > 1e-5f) {
                            const float blendT = std::clamp(rt.Action.InterruptedFadeElapsed /
                                rt.Action.InterruptedFadeDuration, 0.0f, 1.0f);
                            if (blendT < 1.0f - 1e-5f) {
                                blendPosesLOD(rt.Action.InterruptedPose, dst.Pose, blendT, dst.Pose);
                            }
                        }
                    }
                    break;
                }
                case CompiledPoseOpKind::BlendTwoPoses: {
                    auto& dst = scratch.Registers[op.DstReg];
                    auto& regB = scratch.Registers[op.SrcRegB];
                    if (op.Flags & PoseOpFlag_ComposeSlotAction) {
                        float cw = 0.0f, aw = 0.0f;
                        int32_t mask = -1;
                        ComputeLayerSlotWeights(static_cast<size_t>(op.DataIndex), 0, cw, aw, mask);
                        if (cw > 1e-6f) {
                            auto& regA = scratch.Registers[op.SrcRegA];
                            if (!curvesOnly) blendPosesLOD(regA.Pose, regB.Pose, aw, dst.Pose);
                            for (size_t c = 0; c < curveCount; ++c) {
                                dst.Curves[c] = std::lerp(regA.Curves[c], regB.Curves[c], aw);
                            }
                        } else {
                            if (!curvesOnly) {
                                copyPoseBones(regB.Pose, dst.Pose);
                            }
                            for (size_t c = 0; c < curveCount; ++c) {
                                dst.Curves[c] = regB.Curves[c];
                            }
                        }
                    } else {
                        const float alpha = GetTransitionProgress();
                        if (m_InterruptedFadeActive) {
                            if (!curvesOnly) blendPosesLOD(m_InterruptedBasePose, regB.Pose, alpha, dst.Pose);
                            for (size_t c = 0; c < curveCount; ++c) {
                                dst.Curves[c] = std::lerp(m_InterruptedBaseCurves[c], regB.Curves[c], alpha);
                            }
                        } else {
                            auto& regA = scratch.Registers[op.SrcRegA];
                            if (!curvesOnly) blendPosesLOD(regA.Pose, regB.Pose, alpha, dst.Pose);
                            for (size_t c = 0; c < curveCount; ++c) {
                                dst.Curves[c] = std::lerp(regA.Curves[c], regB.Curves[c], alpha);
                            }
                        }
                    }
                    break;
                }
                case CompiledPoseOpKind::ApplyInertialization: {
                    ApplyInertializerToRegister(scratch.Registers[op.DstReg], curvesOnly, maskedLOD ? lodPlan : nullptr);
                    break;
                }
                case CompiledPoseOpKind::BlendLayerOverride:
                case CompiledPoseOpKind::BlendLayerAdditive: {
                    const size_t slotIdx = static_cast<size_t>(op.DataIndex);
                    float cw = 0.0f, aw = 0.0f;
                    int32_t maskIndex = -1;
                    ComputeLayerSlotWeights(slotIdx, 0, cw, aw, maskIndex);

                    float layerWeight = 0.0f;
                    AnimationLayerMode layerMode = AnimationLayerMode::Override;
                    const AnimationPose* additiveRefPose = nullptr;
                    const bool isCompiledLayer = (slotIdx < m_Program->Layers.size());
                    if (isCompiledLayer && (cw > 1e-6f || aw > 1e-6f)) {
                        const auto& layerDef = m_Program->Layers[slotIdx];
                        layerMode = layerDef.Mode;
                        layerWeight = (cw > 1e-6f && aw > 1e-6f) ? std::max(cw, aw) : ((cw > 1e-6f) ? cw : aw);
                        if (layerDef.Mode == AnimationLayerMode::Additive) {
                            additiveRefPose = &layerDef.ReferencePose;
                        }
                    } else if (aw > 1e-6f) {
                        layerWeight = aw;
                        layerMode = AnimationLayerMode::Override;
                    }

                    if (layerWeight <= 1e-6f) break;

                    const std::vector<float>* maskWeights =
                        (maskIndex >= 0 && static_cast<size_t>(maskIndex) < m_Program->Masks.size())
                            ? &m_Program->Masks[static_cast<size_t>(maskIndex)].JointWeights
                            : nullptr;
                    ComposeLayerIntoDestination(
                        scratch.Registers[op.SrcRegA], scratch.Registers[op.SrcRegB],
                        op.DstReg == op.SrcRegA, layerWeight, layerMode, additiveRefPose, maskWeights,
                        rig, lodPlan, maskedLOD, curvesOnly, m_Program->BindPoseTransforms,
                        scratch.Registers[op.DstReg], m_AdditiveScaleClampWarning);
                    break;
                }
                case CompiledPoseOpKind::ApplyLocalBoneOverride: {
                    if (op.DstReg != op.SrcRegA) {
                        auto& dst = scratch.Registers[op.DstReg];
                        const auto& regA = scratch.Registers[op.SrcRegA];
                        if (!curvesOnly) {
                            copyPoseBones(regA.Pose, dst.Pose);
                        }
                        for (size_t c = 0; c < curveCount; ++c) {
                            dst.Curves[c] = regA.Curves[c];
                        }
                    }
                    break;
                }
                case CompiledPoseOpKind::RuntimeRetarget: {
                    if (!curvesOnly) {
                        ExecuteRuntimeRetargetOp(op, scratch);
                    }
                    break;
                }
                case CompiledPoseOpKind::MotionMatch: {
                    auto& dst = scratch.Registers[op.DstReg];
                    AnimationPose* dstPose = curvesOnly ? nullptr : &dst.Pose;
                    float* dstC = curveCount ? dst.Curves.data() : nullptr;
                    const BoneLODPlan* samplePlan = maskedLOD ? lodPlan : nullptr;
                    if (op.Flags & PoseOpFlag_BaseTarget) {
                        SampleStatePoseAndCurves(op.DataIndex, m_TargetPhase, m_TargetTime, &m_BaseTargetCursors,
                                                 scratch, dstPose, dstC, samplePlan);
                    } else {
                        SampleStatePoseAndCurves(op.DataIndex, m_CurrentPhase, m_CurrentTime, &m_BaseSourceCursors,
                                                 scratch, dstPose, dstC, samplePlan);
                    }
                    if (m_DeadBlend.Active && m_DeadBlend.Elapsed < m_DeadBlend.Duration) {
                        ApplyDeadBlendToRegister(dst, curvesOnly, samplePlan);
                    }
                    break;
                }
                case CompiledPoseOpKind::OutputPose: {
                    const auto& srcReg = scratch.Registers[op.SrcRegA];
                    for (size_t c = 0; c < curveCount; ++c) {
                        m_FinalCurves[c] = srcReg.Curves[c];
                    }
                    if (!curvesOnly) {
                        if (hasLODPlan) {
                            if (m_FinalLocalPose.Transforms.size() != boneCount) {
                                m_FinalLocalPose.Transforms = m_Program->BindPoseTransforms;
                            }
                            if (maskedLOD) {
                                for (uint32_t b : lodPlan->RetainedOrder) {
                                    m_FinalLocalPose.Transforms[b] = srcReg.Pose.Transforms[b];
                                }
                                for (uint32_t j : lodPlan->PrunedOrder) {
                                    m_FinalLocalPose.Transforms[j] = m_Program->BindPoseTransforms[j];
                                }
                            } else {
                                for (size_t b = 0; b < boneCount; ++b) {
                                    m_FinalLocalPose.Transforms[b] = srcReg.Pose.Transforms[b];
                                }
                            }
                            m_FinalLocalPose.BindSkeleton(rig);
                            m_FinalLocalPose.ComputeSkinningMatricesWithLOD(rig, *lodPlan, scratch.ScratchGlobals, m_SkinningMatrices);
                            for (size_t b = 0; b < boneCount; ++b) {
                                m_GlobalMatrices[b] = b < scratch.ScratchGlobals.size() ? scratch.ScratchGlobals[b] : glm::mat4(1.0f);
                            }
                        } else {
                            for (size_t b = 0; b < boneCount; ++b) {
                                m_FinalLocalPose.Transforms[b] = srcReg.Pose.Transforms[b];
                            }
                            m_FinalLocalPose.BindSkeleton(rig);

                            if (rig.IsTopologicallyOrdered()) {
                                m_FinalLocalPose.ComputeLinearGlobalMatrices(rig, activeBoneCount, scratch.ScratchGlobals);
                            } else {
                                m_FinalLocalPose.ComputeGlobalMatricesWithOrder(rig, m_Program->EvalOrder, scratch.ScratchGlobals);
                            }
                            const auto& bones = rig.GetBones();
                            for (size_t b = 0; b < boneCount; ++b) {
                                m_GlobalMatrices[b] = scratch.ScratchGlobals[b];
                                m_SkinningMatrices[b] = scratch.ScratchGlobals[b] * bones[b].InverseBindMatrix;
                            }
                        }
                    }
                    break;
                }
            }
        }
    }

    void AnimatorInstanceState::AdvanceStateClock(int32_t stateIndex, float stepDt,
                                                  double& ioTime, double& ioPhase, double& outAdvance) const {
        outAdvance = 0.0;
        if (!m_Program || stateIndex < 0 || static_cast<size_t>(stateIndex) >= m_Program->States.size()) {
            return;
        }
        const auto& st = m_Program->States[static_cast<size_t>(stateIndex)];
        const double effDur = std::max(1e-5, static_cast<double>(GetStateEffectiveDuration(stateIndex, true)));
        const double baseAdvance = static_cast<double>(stepDt) * static_cast<double>(std::max(0.0f, st.SpeedMultiplier));

        if (st.DistanceMatchingMode == DistanceMatchMode::ToTarget) {
            const float distVal = GetRawFloat(st.DistanceMatchParamIndex, 0.0f);
            const AnimationFloatCurve* curve = GetStateDominantDistanceCurve(stateIndex, true);
            if (curve != nullptr && distVal > 1e-4f) {
                const double matchedT = std::clamp(
                    static_cast<double>(DistanceMatching::FindTimeForDistance(*curve, -distVal)), 0.0, effDur);
                const double nextT = std::max(ioTime, matchedT);
                outAdvance = nextT - ioTime;
                ioTime = nextT;
                ioPhase = std::clamp(ioTime / effDur, 0.0, 1.0);
                return;
            }
            outAdvance = baseAdvance;
            ioTime += outAdvance;
            ioPhase = st.Loop ? (ioPhase + outAdvance / effDur) : std::clamp(ioTime / effDur, 0.0, 1.0);
            return;
        }

        if (st.DistanceMatchingMode == DistanceMatchMode::AdvanceByDistance) {
            const float deltaDist = GetRawFloat(st.DistanceMatchParamIndex, 0.0f);
            const AnimationFloatCurve* curve = GetStateDominantDistanceCurve(stateIndex, true);
            if (curve != nullptr && !curve->Keys.empty() && deltaDist > 1e-5f) {
                const float curDist = curve->Evaluate(static_cast<float>(ioTime));
                const float curveMax = curve->Keys.back().Value;
                if (curDist < curveMax - 1e-4f) {
                    const double targetT = static_cast<double>(DistanceMatching::FindTimeForDistance(*curve, curDist + deltaDist));
                    const double minAdv = static_cast<double>(st.DistanceMatchMinPlayRate) * static_cast<double>(stepDt);
                    const double maxAdv = static_cast<double>(st.DistanceMatchMaxPlayRate) * static_cast<double>(stepDt);
                    outAdvance = std::clamp(std::max(0.0, targetT - ioTime), minAdv, maxAdv);
                } else {
                    outAdvance = baseAdvance;
                }
                ioTime += outAdvance;
                ioPhase = st.Loop ? (ioPhase + outAdvance / effDur) : std::clamp(ioTime / effDur, 0.0, 1.0);
                return;
            }
            outAdvance = baseAdvance;
            ioTime += outAdvance;
            ioPhase = st.Loop ? (ioPhase + outAdvance / effDur) : std::clamp(ioTime / effDur, 0.0, 1.0);
            return;
        }

        outAdvance = baseAdvance;
        ioTime += outAdvance;
        ioPhase += outAdvance / effDur;
    }

    void AnimatorInstanceState::UpdateAndPrune(float fixedDt, PoseEvalScratch& scratch, uint8_t currentLOD) {
        if (!m_Program || !m_Program->Rig) return;
        if (!std::isfinite(fixedDt) || fixedDt < 0.0f) return;

        const size_t boneCount = m_Program->Rig->GetBoneCount();
        const size_t curveCount = m_Program->CurveNames.size();
        scratch.EnsureCapacity(std::max<uint32_t>(4u, m_Program->RequiredPoseRegisters),
                               static_cast<uint32_t>(boneCount),
                               static_cast<uint32_t>(curveCount),
                               m_Program->Ops.size());

        m_CommittedEvents.clear();
        m_EventsOverflowed = false;
        m_CommittedNotifyStateEvents = std::move(m_PendingNotifyStateEvents);
        m_PendingNotifyStateEvents.clear();
        m_RootMotionDelta = {};
        m_LastRootMotionStep = {};
        m_LastRootMotionClip.reset();
        m_LastRootMotionLocChannel = -1;
        m_AdditiveScaleClampWarning = false;

        if (fixedDt == 0.0f) {
            for (auto& lSlot : m_LinkedSlotStates) {
                if (lSlot.Active && lSlot.SubState) {
                    ForwardParametersToLinkedLayer(lSlot, false);
                    lSlot.SubState->UpdateAndPrune(0.0f, lSlot.SubScratch, currentLOD);
                }
            }
            StepMotionMatchingAndRetarget(fixedDt, scratch);
        BuildActiveOpMask(scratch, currentLOD);
            m_LastActiveOpCount = scratch.LastActiveOpCount;
            m_LastPrunedOpCount = scratch.LastPrunedOpCount;
            return;
        }

        // Snapshot previous tick pose/curves before stepping.
        for (size_t b = 0; b < boneCount && b < m_FinalLocalPose.Transforms.size() && b < m_PrevEvaluatedPose.Transforms.size(); ++b) {
            m_PrevEvaluatedPose.Transforms[b] = m_FinalLocalPose.Transforms[b];
        }
        for (size_t c = 0; c < curveCount && c < m_FinalCurves.size() && c < m_PrevEvaluatedCurves.size(); ++c) {
            m_PrevEvaluatedCurves[c] = m_FinalCurves[c];
        }
        m_LastEvalDt = fixedDt;

        // Deterministic Float parameter smoothing on fixed tick.
        for (const auto& param : m_Program->Parameters) {
            if (param.Type == AnimatorParameterType::Float) {
                const uint32_t slot = param.TypedSlotIndex;
                if (param.DampingSeconds > 1e-5f) {
                    const float alpha = 1.0f - std::exp(-fixedDt / param.DampingSeconds);
                    m_SmoothedFloatValues[slot] += (m_FloatValues[slot] - m_SmoothedFloatValues[slot]) * alpha;
                } else {
                    m_SmoothedFloatValues[slot] = m_FloatValues[slot];
                }
            }
        }

        m_GraphTime += static_cast<double>(fixedDt);
        // Step linked AnimLayerInterface sub-programs before Base FSM clears trigger flags.
        for (auto& lSlot : m_LinkedSlotStates) {
            if (!lSlot.Active || !lSlot.SubState) continue;
            ForwardParametersToLinkedLayer(lSlot, true);
            lSlot.SubState->UpdateAndPrune(fixedDt, lSlot.SubScratch, currentLOD);
            if (lSlot.SwapInertializer.Active) {
                lSlot.SwapInertializer.Elapsed += fixedDt;
                if (lSlot.SwapInertializer.Elapsed >= lSlot.SwapInertializer.Duration) {
                    lSlot.SwapInertializer.Active = false;
                }
            }
            if (lSlot.FadingOut) {
                lSlot.FadeOutElapsed += fixedDt;
                if (lSlot.FadeOutElapsed >= lSlot.BlendOutDuration) {
                    lSlot.Active = false;
                    lSlot.FadingOut = false;
                    lSlot.FadeOutElapsed = 0.0f;
                    lSlot.SwapInertializer.Active = false;
                    lSlot.SubProgram.reset();
                }
            }
        }
        // Base FSM advancement + sub-stepped transition / marker evaluation.
        if (m_CurrentStateIndex >= 0) {
            float remainingDt = fixedDt;
            constexpr int MaxHops = 16;
            int hops = 0;

            while (hops < MaxHops) {
                ++hops;
                const bool triggered = CheckAndStartTransition(true, scratch);
                if (triggered && !m_IsTransitioning && m_CurrentTime == 0.0 && m_Inertializer.Active == false &&
                    remainingDt > 1e-6f && hops < MaxHops) {
                    // Instant zero-duration transition; allow chained instant transitions on remainingDt.
                    continue;
                }
                if (remainingDt <= 1e-6f) break;

                // Automatically inertialize mid-state dominant clip switches in non-looping
                // distance-matched BlendSpace states (Start/Pivot/Stop) and looping BlendSpace2D
                // states (Cycle/CrouchCycle) on abrupt cardinal jumps so rapid WASD direction
                // taps never hard-cut poses or foot/pelvis orientation in a single frame.
                if (hops == 1 && !triggered && !m_IsTransitioning && m_HasPrevFloatSnapshot &&
                    m_CurrentStateIndex >= 0 &&
                    static_cast<size_t>(m_CurrentStateIndex) < m_Program->States.size() &&
                    m_PrevFloatValues.size() == m_FloatValues.size() &&
                    m_PrevSmoothedFloatValues.size() == m_SmoothedFloatValues.size()) {
                    const auto& dmState = m_Program->States[static_cast<size_t>(m_CurrentStateIndex)];
                    const bool isNonLoopDM =
                        !dmState.Loop && dmState.DistanceMatchingMode != DistanceMatchMode::None &&
                        (dmState.NodeType == AnimationNodeType::BlendSpace1D ||
                         dmState.NodeType == AnimationNodeType::BlendSpace2D);
                    const bool isLoopBlend2D =
                        dmState.Loop && dmState.NodeType == AnimationNodeType::BlendSpace2D &&
                        dmState.Blend2D != nullptr;
                    if (isNonLoopDM || isLoopBlend2D) {
                        const int32_t newDomClip = GetStateDominantClipIndex(m_CurrentStateIndex, true);
                        m_FloatValues.swap(m_PrevFloatValues);
                        m_SmoothedFloatValues.swap(m_PrevSmoothedFloatValues);
                        const int32_t prevDomClip = GetStateDominantClipIndex(m_CurrentStateIndex, true);
                        bool shouldInertialize = (prevDomClip >= 0 && newDomClip >= 0 && prevDomClip != newDomClip);
                        if (shouldInertialize && isLoopBlend2D) {
                            auto getSwappedSmoothed = [&](int32_t idx) -> float {
                                if (idx < 0) return 0.0f;
                                const auto slot = m_Program->Parameters[static_cast<size_t>(idx)].TypedSlotIndex;
                                return m_SmoothedFloatValues[slot];
                            };
                            std::array<BlendSampleWeight, BlendSpace2D::MaxActiveSamples> prevWeights{};
                            const size_t pwCount = dmState.Blend2D->EvaluateWeights(
                                glm::vec2(getSwappedSmoothed(dmState.BlendParamXIndex),
                                          getSwappedSmoothed(dmState.BlendParamYIndex)),
                                prevWeights.data(), prevWeights.size());
                            float prevWeightOfNewDom = 0.0f;
                            for (size_t i = 0; i < pwCount; ++i) {
                                const uint32_t pIdx = prevWeights[i].PointIndex;
                                if (pIdx < dmState.PointClipIndices.size() &&
                                    dmState.PointClipIndices[pIdx] == newDomClip) {
                                    prevWeightOfNewDom += prevWeights[i].Weight;
                                }
                            }
                            if (prevWeightOfNewDom >= 0.35f) {
                                shouldInertialize = false;
                            }
                        }
                        if (shouldInertialize) {
                            constexpr float kEps = 1e-3f;
                            auto& regSrc0 = scratch.Registers[0];
                            auto& regSrcPrev = scratch.Registers[1];
                            float* curves0 = curveCount ? regSrc0.Curves.data() : nullptr;
                            float* curvesPrev = curveCount ? regSrcPrev.Curves.data() : nullptr;

                            const float stSpd = std::max(0.0f, dmState.SpeedMultiplier);
                            const double stDur = std::max(1e-5f, GetStateEffectiveDuration(m_CurrentStateIndex, true));
                            const double dtClip = static_cast<double>(kEps) * static_cast<double>(stSpd);
                            const double prevTime = dmState.Loop ? (m_CurrentTime - dtClip) : std::max(0.0, m_CurrentTime - dtClip);
                            const double prevPhase = dmState.Loop ? (m_CurrentPhase - dtClip / stDur) : std::max(0.0, prevTime / stDur);

                            SampleStatePoseAndCurves(m_CurrentStateIndex, m_CurrentPhase, m_CurrentTime,
                                                     nullptr, scratch, &regSrc0.Pose, curves0);
                            SampleStatePoseAndCurves(m_CurrentStateIndex, prevPhase, prevTime,
                                                     nullptr, scratch, &regSrcPrev.Pose, curvesPrev);

                            m_FloatValues.swap(m_PrevFloatValues);
                            m_SmoothedFloatValues.swap(m_PrevSmoothedFloatValues);

                            if (m_Inertializer.Active && m_Inertializer.Elapsed < m_Inertializer.Duration) {
                                const float t0 = m_Inertializer.Elapsed;
                                const float tPrev = t0 - kEps;
                                float h0 = 0.0f, h1 = 0.0f;
                                EvaluateQuinticKernel(t0, m_Inertializer.Duration, h0, h1);
                                float ph0 = 1.0f, ph1 = tPrev;
                                if (tPrev >= 0.0f) {
                                    EvaluateQuinticKernel(tPrev, m_Inertializer.Duration, ph0, ph1);
                                }
                                for (size_t b = 0; b < boneCount; ++b) {
                                    regSrc0.Pose.Transforms[b].Translation +=
                                        m_Inertializer.TransX0[b] * h0 + m_Inertializer.TransV0[b] * h1;
                                    regSrc0.Pose.Transforms[b].Rotation = glm::normalize(
                                        QuatExpOffset(m_Inertializer.RotX0[b] * h0 + m_Inertializer.RotV0[b] * h1) *
                                        glm::normalize(regSrc0.Pose.Transforms[b].Rotation));
                                    regSrc0.Pose.Transforms[b].Scale = glm::max(
                                        regSrc0.Pose.Transforms[b].Scale +
                                        m_Inertializer.ScaleX0[b] * h0 + m_Inertializer.ScaleV0[b] * h1,
                                        glm::vec3(1e-4f));
                                    regSrcPrev.Pose.Transforms[b].Translation +=
                                        m_Inertializer.TransX0[b] * ph0 + m_Inertializer.TransV0[b] * ph1;
                                    regSrcPrev.Pose.Transforms[b].Rotation = glm::normalize(
                                        QuatExpOffset(m_Inertializer.RotX0[b] * ph0 + m_Inertializer.RotV0[b] * ph1) *
                                        glm::normalize(regSrcPrev.Pose.Transforms[b].Rotation));
                                    regSrcPrev.Pose.Transforms[b].Scale = glm::max(
                                        regSrcPrev.Pose.Transforms[b].Scale +
                                        m_Inertializer.ScaleX0[b] * ph0 + m_Inertializer.ScaleV0[b] * ph1,
                                        glm::vec3(1e-4f));
                                }
                                for (size_t c = 0; c < curveCount; ++c) {
                                    regSrc0.Curves[c] += m_Inertializer.CurveX0[c] * h0 + m_Inertializer.CurveV0[c] * h1;
                                    regSrcPrev.Curves[c] += m_Inertializer.CurveX0[c] * ph0 + m_Inertializer.CurveV0[c] * ph1;
                                }
                            }

                            CaptureInertializationOnTransition(regSrc0.Pose, curves0, regSrcPrev.Pose, curvesPrev,
                                                               kEps, m_CurrentStateIndex, isLoopBlend2D ? 0.18f : 0.16f, scratch,
                                                               m_CurrentPhase, m_CurrentTime);
                        } else {
                            m_FloatValues.swap(m_PrevFloatValues);
                            m_SmoothedFloatValues.swap(m_PrevSmoothedFloatValues);
                        }
                    }
                }

                const auto& curState = m_Program->States[static_cast<size_t>(m_CurrentStateIndex)];

                if (m_IsTransitioning && m_TargetStateIndex >= 0) {
                    const auto& targetState = m_Program->States[static_cast<size_t>(m_TargetStateIndex)];
                    const float timeToFadeEnd = std::max(0.0f, m_TransitionDuration - m_TransitionElapsed);
                    const float stepDt = std::min(remainingDt, timeToFadeEnd);
                    const float offset = 1.0f - (remainingDt / fixedDt);
                    const float alphaMid = (m_TransitionDuration > 1e-6f)
                        ? std::clamp((m_TransitionElapsed + 0.5f * stepDt) / m_TransitionDuration, 0.0f, 1.0f)
                        : 1.0f;

                    const double prevSrcTime = m_CurrentTime;
                    const double prevDstTime = m_TargetTime;
                    double srcAdvance = 0.0;
                    double dstAdvance = 0.0;
                    AdvanceStateClock(m_CurrentStateIndex, stepDt, m_CurrentTime, m_CurrentPhase, srcAdvance);
                    AdvanceStateClock(m_TargetStateIndex, stepDt, m_TargetTime, m_TargetPhase, dstAdvance);
                    const double srcDur = std::max(1e-5f, GetStateEffectiveDuration(m_CurrentStateIndex, true));
                    const double dstDur = std::max(1e-5f, GetStateEffectiveDuration(m_TargetStateIndex, true));

                    // Dominant base clip player arbitration during crossfade.
                    const int32_t srcClipIdx = GetStateDominantClipIndex(m_CurrentStateIndex, true);
                    const int32_t dstClipIdx = GetStateDominantClipIndex(m_TargetStateIndex, true);
                    if (alphaMid < 0.5f) {
                        EmitClipEventsForSpan(srcClipIdx, prevSrcTime, srcAdvance, curState.Loop,
                                              m_BaseEmitZeroPending, m_BasePlaybackId, 0u, offset, false);
                    } else {
                        EmitClipEventsForSpan(dstClipIdx, prevDstTime, dstAdvance, targetState.Loop,
                                              m_TargetEmitZeroPending, m_TargetPlaybackId, 0u, offset, false);
                    }
                    m_BaseEmitZeroPending = false;
                    m_TargetEmitZeroPending = false;

                    AccumulateRootMotion(srcClipIdx, prevSrcTime, srcAdvance, curState.Loop, 1.0f - alphaMid);
                    AccumulateRootMotion(dstClipIdx, prevDstTime, dstAdvance, targetState.Loop, alphaMid);

                    // Keep states belonging to the same SyncGroup marker-aligned throughout crossfade.
                    if (!curState.SyncGroupName.empty() && curState.SyncGroupName == targetState.SyncGroupName &&
                        curState.Loop && targetState.Loop &&
                        srcClipIdx >= 0 && dstClipIdx >= 0) {
                        const AnimationClip* srcClip = m_Program->Clips[static_cast<size_t>(srcClipIdx)].Clip.get();
                        const AnimationClip* dstClip = m_Program->Clips[static_cast<size_t>(dstClipIdx)].Clip.get();
                        if (srcClip && dstClip) {
                            const SyncGroupSampleInput pair[2] = {
                                { srcClip, 1.0f - alphaMid, curState.SyncRole },
                                { dstClip, alphaMid, targetState.SyncRole }
                            };
                            const size_t leaderSlot = SyncGroupRuntime::SelectLeaderIndex(pair);
                            if (leaderSlot == 0u) {
                                const SyncMarkerPosition lp = SyncGroupRuntime::ExtractMarkerPosition(*srcClip, m_CurrentTime, curState.Loop);
                                const float syncedDstT = SyncGroupRuntime::ResolveTimeForMarkerPosition(*dstClip, lp, targetState.Loop);
                                m_TargetTime = static_cast<double>(syncedDstT);
                                m_TargetPhase = (dstDur > 1e-6) ? WrapPhase01(m_TargetTime / dstDur) : 0.0;
                            } else {
                                const SyncMarkerPosition lp = SyncGroupRuntime::ExtractMarkerPosition(*dstClip, m_TargetTime, targetState.Loop);
                                const float syncedSrcT = SyncGroupRuntime::ResolveTimeForMarkerPosition(*srcClip, lp, curState.Loop);
                                m_CurrentTime = static_cast<double>(syncedSrcT);
                                m_CurrentPhase = (srcDur > 1e-6) ? WrapPhase01(m_CurrentTime / srcDur) : 0.0;
                            }
                        }
                    }

                    m_TransitionElapsed += stepDt;
                    remainingDt -= stepDt;

                    if (m_TransitionElapsed >= m_TransitionDuration - 1e-6f) {
                        m_CurrentStateIndex = m_TargetStateIndex;
                        m_CurrentPhase = m_TargetPhase;
                        m_CurrentTime = m_TargetTime;
                        m_BasePlaybackId = m_TargetPlaybackId;
                        m_BaseEmitZeroPending = m_TargetEmitZeroPending;
                        m_BaseSourceCursors = m_BaseTargetCursors;
                        m_IsTransitioning = false;
                        m_TargetStateIndex = -1;
                        m_TargetPhase = 0.0;
                        m_TargetTime = 0.0;
                        m_TransitionDuration = 0.0f;
                        m_TransitionElapsed = 0.0f;
                        m_ActiveTransitionPriority = -2147483647;
                        m_InterruptedFadeActive = false;
                    }
                } else {
                    const float stepDt = FindNextExitGateDt(remainingDt);
                    const float offset = 1.0f - (remainingDt / fixedDt);
                    const double prevTime = m_CurrentTime;
                    double advance = 0.0;
                    AdvanceStateClock(m_CurrentStateIndex, stepDt, m_CurrentTime, m_CurrentPhase, advance);
                    const int32_t clipIdx = GetStateDominantClipIndex(m_CurrentStateIndex, true);

                    EmitClipEventsForSpan(clipIdx, prevTime, advance, curState.Loop,
                                          m_BaseEmitZeroPending, m_BasePlaybackId, 0u, offset, false);
                    m_BaseEmitZeroPending = false;
                    // MotionMatching accumulates weighted local-frame root motion per BlendStack layer
                    // inside StepMotionMatchingAndRetarget.
                    if (curState.NodeType != AnimationNodeType::MotionMatching) {
                        AccumulateRootMotion(clipIdx, prevTime, advance, curState.Loop, 1.0f);
                    }

                    if (m_Inertializer.Active) {
                        m_Inertializer.Elapsed += stepDt;
                        if (m_Inertializer.Elapsed >= m_Inertializer.Duration) {
                            m_Inertializer.Active = false;
                        }
                    }
                    remainingDt -= stepDt;
                }
            }
        }

        // Advance continuous layers and one-shot actions independently of Base FSM.
        const size_t compiledLayerCount = m_Program->Layers.size();
        for (size_t slotIdx = 0; slotIdx < m_LayerStates.size(); ++slotIdx) {
            auto& runtimeSlot = m_LayerStates[slotIdx];
            if (slotIdx < compiledLayerCount) {
                const auto& layerDef = m_Program->Layers[slotIdx];
                if (layerDef.ClipIndex >= 0) {
                    const double adv = static_cast<double>(fixedDt) * static_cast<double>(layerDef.SpeedMultiplier);
                    if (layerDef.EmitGameplayEvents) {
                        EmitClipEventsForSpan(layerDef.ClipIndex, runtimeSlot.ContinuousTime, adv, layerDef.Loop,
                                              runtimeSlot.ContinuousEmitZeroPending, runtimeSlot.ContinuousPlaybackId,
                                              static_cast<uint32_t>(slotIdx + 1), 0.0f, false);
                    }
                    runtimeSlot.ContinuousEmitZeroPending = false;
                    runtimeSlot.ContinuousTime += adv;
                } else if (layerDef.Blend2D != nullptr) {
                    const double adv = static_cast<double>(fixedDt) * static_cast<double>(layerDef.SpeedMultiplier);
                    runtimeSlot.ContinuousEmitZeroPending = false;
                    runtimeSlot.ContinuousTime += adv;
                }
            }

            if (runtimeSlot.Action.Active && runtimeSlot.Action.ActionIndex >= 0) {
                const auto& actionDef = m_Program->Actions[static_cast<size_t>(runtimeSlot.Action.ActionIndex)];
                const double adv = static_cast<double>(fixedDt) * static_cast<double>(actionDef.SpeedMultiplier);
                const float clipDur = std::max(0.0f, m_Program->Clips[static_cast<size_t>(actionDef.ClipIndex)].Clip->GetDuration());

                if (actionDef.EmitGameplayEvents && !runtimeSlot.Action.FadingOut) {
                    EmitClipEventsForSpan(actionDef.ClipIndex, runtimeSlot.Action.ClipTime, adv, false,
                                          runtimeSlot.Action.EmitZeroPending, runtimeSlot.Action.PlaybackId,
                                          static_cast<uint32_t>(slotIdx + 1), 0.0f, true);
                }
                runtimeSlot.Action.EmitZeroPending = false;
                runtimeSlot.Action.Elapsed += fixedDt;
                runtimeSlot.Action.InterruptedFadeElapsed += fixedDt;
                if (runtimeSlot.Action.ActionInertializer.Active) {
                    runtimeSlot.Action.ActionInertializer.Elapsed += fixedDt;
                    if (runtimeSlot.Action.ActionInertializer.Elapsed >= runtimeSlot.Action.ActionInertializer.Duration) {
                        runtimeSlot.Action.ActionInertializer.Active = false;
                    }
                }
                runtimeSlot.Action.ClipTime += adv;

                if (runtimeSlot.Action.FadingOut) {
                    runtimeSlot.Action.FadeOutElapsed += fixedDt;
                    if (runtimeSlot.Action.FadeOutElapsed >= actionDef.FadeOutSeconds) {
                        runtimeSlot.Action.Active = false;
                        runtimeSlot.Action.FadingOut = false;
                        runtimeSlot.Action.ActionInertializer.Active = false;
                    }
                } else if (runtimeSlot.Action.ClipTime >= static_cast<double>(clipDur) - 1e-5) {
                    runtimeSlot.Action.Active = false;
                    runtimeSlot.Action.ActionInertializer.Active = false;
                }
            }
        }

        StepMontages(fixedDt);

        // Deterministic event order across layers by traversalOffset -> layerIndex.
        if (m_CommittedEvents.size() > 1) {
            std::stable_sort(m_CommittedEvents.begin(), m_CommittedEvents.end(),
                [](const AnimationEventOccurrence& a, const AnimationEventOccurrence& b) {
                    if (std::abs(a.TraversalOffset - b.TraversalOffset) > 1e-5f) {
                        return a.TraversalOffset < b.TraversalOffset;
                    }
                    return a.LayerIndex < b.LayerIndex;
                });
        }

        StepMotionMatchingAndRetarget(fixedDt, scratch);
        BuildActiveOpMask(scratch, currentLOD);
        m_LastActiveOpCount = scratch.LastActiveOpCount;
        m_LastPrunedOpCount = scratch.LastPrunedOpCount;
        m_PrevFloatValues = m_FloatValues;
        m_PrevSmoothedFloatValues = m_SmoothedFloatValues;
        m_HasPrevFloatSnapshot = true;
    }

    void AnimatorInstanceState::EvaluateCurrentPose() {
        if (!m_Program || !m_Program->Rig) return;
        static thread_local PoseEvalScratch t_Scratch;
        t_Scratch.EnsureCapacity(std::max<uint32_t>(4u, m_Program->RequiredPoseRegisters),
                                 static_cast<uint32_t>(m_Program->Rig->GetBoneCount()),
                                 static_cast<uint32_t>(m_Program->CurveNames.size()),
                                 m_Program->Ops.size());
        BuildActiveOpMask(t_Scratch, 0);
        m_LastActiveOpCount = t_Scratch.LastActiveOpCount;
        m_LastPrunedOpCount = t_Scratch.LastPrunedOpCount;
        ExecuteActiveOps(t_Scratch, 0);
    }

    bool AnimatorInstanceState::ApplyPostEvaluationModifier(
        const std::function<bool(AnimationPose&, const Skeleton&, const std::vector<size_t>&)>& modifier) {
        if (!modifier || !m_Program || !m_Program->Rig) return false;
        const auto& rig = *m_Program->Rig;
        if (!modifier(m_FinalLocalPose, rig, m_Program->EvalOrder)) return false;
        static thread_local PoseEvalScratch t_ModScratch;
        const size_t boneCount = rig.GetBoneCount();
        if (t_ModScratch.ScratchGlobals.size() < boneCount) {
            t_ModScratch.ScratchGlobals.resize(boneCount, glm::mat4(1.0f));
        }
        if (!m_FinalLocalPose.ComputeSkinningMatricesScratch(rig, m_Program->EvalOrder, t_ModScratch.ScratchGlobals, m_SkinningMatrices)) {
            return false;
        }
        for (size_t i = 0; i < boneCount; ++i) {
            m_GlobalMatrices[i] = t_ModScratch.ScratchGlobals[i];
        }
        return true;
    }

    bool AnimatorInstanceState::SampleStateAtTime(const std::string& stateName, float timeSeconds, AnimationPose& outPose) const {
        if (!m_Program || !m_Program->Rig || !std::isfinite(timeSeconds)) return false;
        const int32_t idx = m_Program->FindStateIndex(stateName);
        if (idx < 0) return false;
        const float effDur = std::max(1e-5f, GetStateEffectiveDuration(idx, false));
        const double phase = static_cast<double>(timeSeconds) / static_cast<double>(effDur);
        static thread_local PoseEvalScratch t_SampleScratch;
        t_SampleScratch.EnsureCapacity(2u, static_cast<uint32_t>(m_Program->Rig->GetBoneCount()),
                                       static_cast<uint32_t>(m_Program->CurveNames.size()),
                                       std::max<size_t>(1u, m_Program->Ops.size()));
        SampleStatePoseAndCurves(idx, phase, static_cast<double>(timeSeconds), nullptr, t_SampleScratch, &outPose, nullptr);
        return true;
    }

    void AnimatorInstanceState::StepFixed(float fixedDt) {
        if (!m_Program || !m_Program->Rig) return;
        if (!std::isfinite(fixedDt) || fixedDt < 0.0f) return;
        static thread_local PoseEvalScratch t_Scratch;
        UpdateAndPrune(fixedDt, t_Scratch, 0);
        ExecuteActiveOps(t_Scratch, 0);
    }

    float AnimatorInstanceState::GetCurveValue(const std::string& name, float defaultVal) const {
        if (!m_Program) return defaultVal;
        const int32_t idx = m_Program->FindCurveIndex(name);
        if (idx < 0 || static_cast<size_t>(idx) >= m_FinalCurves.size()) return defaultVal;
        return m_FinalCurves[static_cast<size_t>(idx)];
    }

    void AnimatorInstanceState::PruneInactiveBranchProducers(PoseEvalScratch& scratch, uint8_t currentLOD) const {
        if (!m_Program || m_Program->Ops.empty()) return;
        (void)currentLOD;

        const bool hasComposableNodes =
            !m_Program->BranchNodes.empty() ||
            !m_Program->CachedPoseSlots.empty() ||
            !m_Program->GraphBlendNodes.empty() ||
            !m_Program->SlotNodes.empty() ||
            !m_Program->LinkedLayerSlots.empty() ||
            !m_Program->RigGraphs.empty() ||
            (m_Program->SourceDefinition && !m_Program->SourceDefinition->PoseGraphNodes.empty());
        if (!hasComposableNodes) {
            return;
        }

        const size_t regCount = std::max<size_t>(scratch.Registers.size(), m_Program->RequiredPoseRegisters);
        scratch.DemandedRegs.assign(regCount, 0u);
        auto markDemanded = [&](uint16_t r) {
            if (r != kInvalidPoseReg && static_cast<size_t>(r) < scratch.DemandedRegs.size()) {
                scratch.DemandedRegs[static_cast<size_t>(r)] = 1u;
            }
        };
        auto isDemanded = [&](uint16_t r) -> bool {
            return (r != kInvalidPoseReg && static_cast<size_t>(r) < scratch.DemandedRegs.size())
                ? (scratch.DemandedRegs[static_cast<size_t>(r)] != 0u)
                : false;
        };

        auto resolveBranchReg = [&](const CompiledPoseOp& op) -> uint16_t {
            if (op.DataIndex < 0 || static_cast<size_t>(op.DataIndex) >= m_Program->BranchNodes.size()) {
                return op.SrcRegA;
            }
            const auto& bn = m_Program->BranchNodes[static_cast<size_t>(op.DataIndex)];
            int32_t selectedIdx = 0;
            if (bn.ParameterIndex >= 0 && static_cast<size_t>(bn.ParameterIndex) < m_Program->Parameters.size()) {
                const auto& param = m_Program->Parameters[static_cast<size_t>(bn.ParameterIndex)];
                if (op.Kind == CompiledPoseOpKind::BlendByBool) {
                    const bool bVal = (param.TypedSlotIndex < m_BoolValues.size())
                        ? (m_BoolValues[param.TypedSlotIndex] != 0u)
                        : false;
                    selectedIdx = bVal ? 1 : 0;
                } else {
                    selectedIdx = (param.TypedSlotIndex < m_IntValues.size())
                        ? m_IntValues[param.TypedSlotIndex]
                        : 0;
                }
            }
            if (selectedIdx >= 0 && static_cast<size_t>(selectedIdx) < bn.CaseInputRegs.size()) {
                return bn.CaseInputRegs[static_cast<size_t>(selectedIdx)];
            }
            return bn.FallbackReg;
        };

        const size_t opCount = m_Program->Ops.size();
        for (size_t i = opCount; i-- > 0;) {
            const auto& op = m_Program->Ops[i];
            const bool isLegacyCoreOp =
                (op.Flags & (PoseOpFlag_BaseSource | PoseOpFlag_BaseTarget |
                             PoseOpFlag_LayerContinuous | PoseOpFlag_LayerAction)) != 0u ||
                op.Kind == CompiledPoseOpKind::ApplyInertialization ||
                op.Kind == CompiledPoseOpKind::BlendTwoPoses;

            if (!scratch.ActiveOps[i]) {
                if (!isLegacyCoreOp && op.Kind != CompiledPoseOpKind::OutputPose &&
                    op.SrcRegA != kInvalidPoseReg && op.DstReg != op.SrcRegA && isDemanded(op.DstReg)) {
                    markDemanded(op.SrcRegA);
                }
                continue;
            }

            if (op.Kind == CompiledPoseOpKind::OutputPose) {
                markDemanded(op.SrcRegA);
                continue;
            }

            const bool prunableGraphOp = !isLegacyCoreOp &&
                ((op.Flags & (PoseOpFlag_DirectClip | PoseOpFlag_GraphOverlay)) != 0u ||
                 op.Kind == CompiledPoseOpKind::BlendByBool ||
                 op.Kind == CompiledPoseOpKind::BlendByInt ||
                 op.Kind == CompiledPoseOpKind::SelectPoseByEnum ||
                 op.Kind == CompiledPoseOpKind::SaveCachedPose ||
                 op.Kind == CompiledPoseOpKind::UseCachedPose ||
                 op.Kind == CompiledPoseOpKind::ApplyOffsetRootBone ||
                 op.Kind == CompiledPoseOpKind::ApplyLocomotionWarping ||
                 op.Kind == CompiledPoseOpKind::ApplyFootIK ||
                 op.Kind == CompiledPoseOpKind::ApplyLookAtIK ||
                 op.Kind == CompiledPoseOpKind::ApplyHandIK ||
                 op.Kind == CompiledPoseOpKind::ApplyChainIK ||
                 op.Kind == CompiledPoseOpKind::ApplySpringBones ||
                 op.Kind == CompiledPoseOpKind::EvaluateSlot ||
                 op.Kind == CompiledPoseOpKind::InvokeLinkedLayer ||
                 op.Kind == CompiledPoseOpKind::ExecuteRigGraph ||
                 op.Kind == CompiledPoseOpKind::ResetToBindPose ||
                 op.Kind == CompiledPoseOpKind::RecordPoseHistory ||
                 op.Kind == CompiledPoseOpKind::SelectByChooser);

            if (prunableGraphOp && !isDemanded(op.DstReg)) {
                scratch.ActiveOps[i] = 0u;
                if (scratch.LastActiveOpCount > 0u) {
                    --scratch.LastActiveOpCount;
                    ++scratch.LastPrunedOpCount;
                }
                continue;
            }

            if (op.Kind == CompiledPoseOpKind::BlendByBool ||
                op.Kind == CompiledPoseOpKind::BlendByInt ||
                op.Kind == CompiledPoseOpKind::SelectPoseByEnum) {
                markDemanded(resolveBranchReg(op));
            } else if (op.Kind == CompiledPoseOpKind::UseCachedPose) {
                if (op.DataIndex >= 0 && static_cast<size_t>(op.DataIndex) < m_Program->CachedPoseSlots.size()) {
                    markDemanded(m_Program->CachedPoseSlots[static_cast<size_t>(op.DataIndex)].Reg);
                }
                markDemanded(op.SrcRegA);
            } else {
                markDemanded(op.SrcRegA);
                markDemanded(op.SrcRegB);
            }
        }
    }

    bool AnimatorInstanceState::ExecuteGraphPoseOp(const CompiledPoseOp& op,
                                                   PoseEvalScratch& scratch,
                                                   bool curvesOnly,
                                                   const BoneLODPlan* lodPlan,
                                                   const PoseEvalContext* evalContext) {
        if (!m_Program || !m_Program->Rig) return false;
        const auto& rig = *m_Program->Rig;
        const size_t boneCount = rig.GetBoneCount();
        const bool maskedLOD = !curvesOnly && lodPlan && lodPlan->IsValidFor(boneCount) && !lodPlan->IsFullSkeleton();
        const size_t curveCount = m_Program->CurveNames.size();

        if (op.Kind == CompiledPoseOpKind::SampleClip && (op.Flags & PoseOpFlag_DirectClip) != 0u) {
            auto& dst = scratch.Registers[op.DstReg];
            AnimationPose* dstPose = curvesOnly ? nullptr : &dst.Pose;
            float* dstC = curveCount ? dst.Curves.data() : nullptr;
            const BoneLODPlan* samplePlan = maskedLOD ? lodPlan : nullptr;
            const double tSample = (m_CurrentStateIndex >= 0) ? m_CurrentTime : m_GraphTime;
            SampleClipAndCurves(op.DataIndex, static_cast<float>(tSample), true,
                                nullptr, nullptr, dstPose, dstC, samplePlan);
            return true;
        }

        if ((op.Kind == CompiledPoseOpKind::BlendLayerOverride || op.Kind == CompiledPoseOpKind::BlendLayerAdditive) &&
            (op.Flags & PoseOpFlag_GraphOverlay) != 0u) {
            if (op.DataIndex < 0 || static_cast<size_t>(op.DataIndex) >= m_Program->GraphBlendNodes.size()) {
                return true;
            }
            const auto& gb = m_Program->GraphBlendNodes[static_cast<size_t>(op.DataIndex)];
            float weight = gb.DefaultWeight;
            if (gb.WeightParamIndex >= 0 && static_cast<size_t>(gb.WeightParamIndex) < m_Program->Parameters.size()) {
                const auto& p = m_Program->Parameters[static_cast<size_t>(gb.WeightParamIndex)];
                if (p.Type == AnimatorParameterType::Float && p.TypedSlotIndex < m_SmoothedFloatValues.size()) {
                    weight = std::clamp(m_SmoothedFloatValues[p.TypedSlotIndex], 0.0f, 1.0f);
                }
            }
            const std::vector<float>* maskWeights =
                (gb.MaskIndex >= 0 && static_cast<size_t>(gb.MaskIndex) < m_Program->Masks.size())
                    ? &m_Program->Masks[static_cast<size_t>(gb.MaskIndex)].JointWeights
                    : nullptr;
            const AnimationPose* refPose = (gb.Mode == AnimationLayerMode::Additive) ? &gb.ReferencePose : nullptr;
            ComposeLayerIntoDestination(
                scratch.Registers[op.SrcRegA], scratch.Registers[op.SrcRegB],
                op.DstReg == op.SrcRegA, weight, gb.Mode, refPose, maskWeights,
                rig, lodPlan, maskedLOD, curvesOnly, m_Program->BindPoseTransforms,
                scratch.Registers[op.DstReg], m_AdditiveScaleClampWarning);
            return true;
        }

        switch (op.Kind) {
            case CompiledPoseOpKind::SaveCachedPose:
            case CompiledPoseOpKind::UseCachedPose: {
                uint16_t srcReg = op.SrcRegA;
                if (op.Kind == CompiledPoseOpKind::UseCachedPose &&
                    op.DataIndex >= 0 && static_cast<size_t>(op.DataIndex) < m_Program->CachedPoseSlots.size()) {
                    srcReg = m_Program->CachedPoseSlots[static_cast<size_t>(op.DataIndex)].Reg;
                }
                if (srcReg != kInvalidPoseReg && op.DstReg != srcReg) {
                    const auto& src = scratch.Registers[srcReg];
                    auto& dst = scratch.Registers[op.DstReg];
                    CopyPoseAndCurvesHelper(src.Pose, src.Curves, rig, lodPlan, maskedLOD, curvesOnly,
                                            dst.Pose, dst.Curves, m_Program->BindPoseTransforms);
                }
                return true;
            }
            case CompiledPoseOpKind::BlendByBool:
            case CompiledPoseOpKind::BlendByInt:
            case CompiledPoseOpKind::SelectPoseByEnum: {
                if (op.DataIndex < 0 || static_cast<size_t>(op.DataIndex) >= m_Program->BranchNodes.size()) {
                    return true;
                }
                const auto& bn = m_Program->BranchNodes[static_cast<size_t>(op.DataIndex)];
                int32_t idx = 0;
                if (bn.ParameterIndex >= 0 && static_cast<size_t>(bn.ParameterIndex) < m_Program->Parameters.size()) {
                    const auto& param = m_Program->Parameters[static_cast<size_t>(bn.ParameterIndex)];
                    if (op.Kind == CompiledPoseOpKind::BlendByBool) {
                        const bool v = (param.TypedSlotIndex < m_BoolValues.size())
                            ? (m_BoolValues[param.TypedSlotIndex] != 0u)
                            : false;
                        idx = v ? 1 : 0;
                    } else {
                        idx = (param.TypedSlotIndex < m_IntValues.size()) ? m_IntValues[param.TypedSlotIndex] : 0;
                    }
                }
                const uint16_t chosenReg = (idx >= 0 && static_cast<size_t>(idx) < bn.CaseInputRegs.size())
                    ? bn.CaseInputRegs[static_cast<size_t>(idx)]
                    : bn.FallbackReg;
                if (chosenReg != kInvalidPoseReg && op.DstReg != chosenReg) {
                    const auto& src = scratch.Registers[chosenReg];
                    auto& dst = scratch.Registers[op.DstReg];
                    CopyPoseAndCurvesHelper(src.Pose, src.Curves, rig, lodPlan, maskedLOD, curvesOnly,
                                            dst.Pose, dst.Curves, m_Program->BindPoseTransforms);
                }
                return true;
            }
            case CompiledPoseOpKind::EvaluateSlot: {
                if (op.DataIndex >= 0 && static_cast<size_t>(op.DataIndex) < m_Program->SlotNodes.size()) {
                    const auto& slotNode = m_Program->SlotNodes[static_cast<size_t>(op.DataIndex)];
                    const MontagePlaybackInstance* mInst = FindActiveMontageForSlot(slotNode.SlotName);
                    const float montageWeight = mInst ? ComputeMontageWeight(*mInst) : 0.0f;
                    if (mInst && montageWeight > 1e-6f) {
                        auto& tmpPose = scratch.BlendPoses[0];
                        auto& tmpCurves = scratch.BlendCurves[0];
                        const BoneLODPlan* samplePlan = maskedLOD ? lodPlan : nullptr;
                        SampleMontagePoseAndCurves(*mInst, static_cast<float>(mInst->ClipTime),
                                                   curvesOnly ? nullptr : &tmpPose,
                                                   curveCount ? tmpCurves.data() : nullptr,
                                                   samplePlan);

                        if (mInst->SectionInertializer.Active &&
                            mInst->SectionInertializer.Elapsed < mInst->SectionInertializer.Duration) {
                            float h0 = 0.0f, h1 = 0.0f;
                            EvaluateQuinticKernel(mInst->SectionInertializer.Elapsed,
                                                  mInst->SectionInertializer.Duration, h0, h1);
                            if (!curvesOnly) {
                                for (size_t b = 0; b < boneCount; ++b) {
                                    tmpPose.Transforms[b].Translation += mInst->SectionInertializer.TransX0[b] * h0 +
                                        mInst->SectionInertializer.TransV0[b] * h1;
                                    tmpPose.Transforms[b].Rotation = glm::normalize(
                                        QuatExpOffset(mInst->SectionInertializer.RotX0[b] * h0 +
                                                      mInst->SectionInertializer.RotV0[b] * h1) *
                                        glm::normalize(tmpPose.Transforms[b].Rotation));
                                    tmpPose.Transforms[b].Scale = glm::max(
                                        tmpPose.Transforms[b].Scale + mInst->SectionInertializer.ScaleX0[b] * h0 +
                                        mInst->SectionInertializer.ScaleV0[b] * h1,
                                        glm::vec3(1e-4f));
                                }
                            }
                            for (size_t c = 0; c < curveCount && c < tmpCurves.size(); ++c) {
                                tmpCurves[c] += mInst->SectionInertializer.CurveX0[c] * h0 +
                                    mInst->SectionInertializer.CurveV0[c] * h1;
                            }
                        }

                        const std::vector<float>* maskWeights =
                            (slotNode.MaskIndex >= 0 && static_cast<size_t>(slotNode.MaskIndex) < m_Program->Masks.size())
                                ? &m_Program->Masks[static_cast<size_t>(slotNode.MaskIndex)].JointWeights
                                : nullptr;
                        const AnimationPose* refPosePtr = nullptr;
                        if (slotNode.Mode == AnimationLayerMode::Additive) {
                            scratch.BlendPoses[1].Resize(boneCount);
                            scratch.BlendPoses[1].Transforms = m_Program->BindPoseTransforms;
                            refPosePtr = &scratch.BlendPoses[1];
                        }
                        ComposePoseIntoRegister(
                            scratch.Registers[op.SrcRegA], tmpPose, tmpCurves,
                            op.DstReg == op.SrcRegA, montageWeight, slotNode.Mode, refPosePtr, maskWeights,
                            rig, lodPlan, maskedLOD, curvesOnly, m_Program->BindPoseTransforms,
                            scratch.Registers[op.DstReg], m_AdditiveScaleClampWarning);
                    } else if (op.DstReg != op.SrcRegA && op.SrcRegA != kInvalidPoseReg) {
                        const auto& src = scratch.Registers[op.SrcRegA];
                        auto& dstReg = scratch.Registers[op.DstReg];
                        CopyPoseAndCurvesHelper(src.Pose, src.Curves, rig, lodPlan, maskedLOD, curvesOnly,
                                                dstReg.Pose, dstReg.Curves, m_Program->BindPoseTransforms);
                    }
                } else if (op.DstReg != op.SrcRegA && op.SrcRegA != kInvalidPoseReg) {
                    const auto& src = scratch.Registers[op.SrcRegA];
                    auto& dstReg = scratch.Registers[op.DstReg];
                    CopyPoseAndCurvesHelper(src.Pose, src.Curves, rig, lodPlan, maskedLOD, curvesOnly,
                                            dstReg.Pose, dstReg.Curves, m_Program->BindPoseTransforms);
                }
                return true;
            }
            case CompiledPoseOpKind::InvokeLinkedLayer: {
                if (op.DataIndex >= 0 &&
                    static_cast<size_t>(op.DataIndex) < m_Program->LinkedLayerSlots.size() &&
                    static_cast<size_t>(op.DataIndex) < m_LinkedSlotStates.size()) {
                    const auto& slotDef = m_Program->LinkedLayerSlots[static_cast<size_t>(op.DataIndex)];
                    auto& lSlot = m_LinkedSlotStates[static_cast<size_t>(op.DataIndex)];
                    if (lSlot.Active && lSlot.SubState && lSlot.SubProgram) {
                        if (curvesOnly) {
                            lSlot.SubState->SampleActiveCurvesOnly(lSlot.SubScratch);
                        } else {
                            lSlot.SubState->ExecuteActiveOps(lSlot.SubScratch, 0u, lodPlan, evalContext);
                        }
                        auto& tmpPose = scratch.BlendPoses[0];
                        auto& tmpCurves = scratch.BlendCurves[0];
                        tmpPose.Resize(boneCount);
                        tmpCurves.assign(curveCount, 0.0f);
                        const AnimationPose& subPose = lSlot.SubState->GetCurrentPose();
                        const auto& subCurves = lSlot.SubState->GetCurveValues();
                        if (!curvesOnly) {
                            for (size_t b = 0; b < boneCount; ++b) {
                                tmpPose.Transforms[b] = (b < subPose.Transforms.size())
                                    ? subPose.Transforms[b]
                                    : m_Program->BindPoseTransforms[b];
                            }
                            tmpPose.BindSkeleton(rig);
                        }
                        for (size_t c = 0; c < curveCount; ++c) {
                            const int32_t subIdx = lSlot.SubProgram->FindCurveIndex(m_Program->CurveNames[c]);
                            tmpCurves[c] = (subIdx >= 0 && static_cast<size_t>(subIdx) < subCurves.size())
                                ? subCurves[static_cast<size_t>(subIdx)]
                                : 0.0f;
                        }

                        if (lSlot.SwapInertializer.Active &&
                            lSlot.SwapInertializer.Elapsed < lSlot.SwapInertializer.Duration) {
                            float h0 = 0.0f, h1 = 0.0f;
                            EvaluateQuinticKernel(lSlot.SwapInertializer.Elapsed,
                                                  lSlot.SwapInertializer.Duration, h0, h1);
                            if (!curvesOnly) {
                                for (size_t b = 0; b < boneCount && b < lSlot.SwapInertializer.TransX0.size(); ++b) {
                                    tmpPose.Transforms[b].Translation += lSlot.SwapInertializer.TransX0[b] * h0 +
                                        lSlot.SwapInertializer.TransV0[b] * h1;
                                    tmpPose.Transforms[b].Rotation = glm::normalize(
                                        QuatExpOffset(lSlot.SwapInertializer.RotX0[b] * h0 +
                                                      lSlot.SwapInertializer.RotV0[b] * h1) *
                                        glm::normalize(tmpPose.Transforms[b].Rotation));
                                    tmpPose.Transforms[b].Scale = glm::max(
                                        tmpPose.Transforms[b].Scale + lSlot.SwapInertializer.ScaleX0[b] * h0 +
                                        lSlot.SwapInertializer.ScaleV0[b] * h1,
                                        glm::vec3(1e-4f));
                                }
                            }
                            for (size_t c = 0; c < curveCount && c < lSlot.SwapInertializer.CurveX0.size(); ++c) {
                                tmpCurves[c] += lSlot.SwapInertializer.CurveX0[c] * h0 +
                                    lSlot.SwapInertializer.CurveV0[c] * h1;
                            }
                        }

                        if (!curvesOnly && lSlot.LastCompositedPose.GetBoneCount() == boneCount) {
                            for (size_t b = 0; b < boneCount; ++b) {
                                lSlot.LastCompositedPose.Transforms[b] = tmpPose.Transforms[b];
                            }
                        }
                        if (lSlot.LastCompositedCurves.size() == curveCount) {
                            for (size_t c = 0; c < curveCount; ++c) {
                                lSlot.LastCompositedCurves[c] = tmpCurves[c];
                            }
                        }

                        float linkWeight = 1.0f;
                        if (lSlot.FadingOut && lSlot.BlendOutDuration > 1e-5f) {
                            linkWeight = 1.0f - std::clamp(lSlot.FadeOutElapsed / lSlot.BlendOutDuration, 0.0f, 1.0f);
                        }
                        const std::vector<float>* maskWeights =
                            (slotDef.MaskIndex >= 0 && static_cast<size_t>(slotDef.MaskIndex) < m_Program->Masks.size())
                                ? &m_Program->Masks[static_cast<size_t>(slotDef.MaskIndex)].JointWeights
                                : nullptr;
                        const AnimationPose* refPosePtr = nullptr;
                        if (slotDef.Mode == AnimationLayerMode::Additive) {
                            scratch.BlendPoses[1].Resize(boneCount);
                            scratch.BlendPoses[1].Transforms = m_Program->BindPoseTransforms;
                            refPosePtr = &scratch.BlendPoses[1];
                        }
                        ComposePoseIntoRegister(
                            scratch.Registers[op.SrcRegA], tmpPose, tmpCurves,
                            op.DstReg == op.SrcRegA, linkWeight, slotDef.Mode, refPosePtr, maskWeights,
                            rig, lodPlan, maskedLOD, curvesOnly, m_Program->BindPoseTransforms,
                            scratch.Registers[op.DstReg], m_AdditiveScaleClampWarning);
                        return true;
                    }
                }
                if (op.DstReg != op.SrcRegA && op.SrcRegA != kInvalidPoseReg) {
                    const auto& src = scratch.Registers[op.SrcRegA];
                    auto& dstReg = scratch.Registers[op.DstReg];
                    CopyPoseAndCurvesHelper(src.Pose, src.Curves, rig, lodPlan, maskedLOD, curvesOnly,
                                            dstReg.Pose, dstReg.Curves, m_Program->BindPoseTransforms);
                }
                return true;
            }
            case CompiledPoseOpKind::RecordPoseHistory: {
                auto& dstReg = scratch.Registers[op.DstReg];
                if (op.SrcRegA != kInvalidPoseReg && op.DstReg != op.SrcRegA) {
                    const auto& src = scratch.Registers[op.SrcRegA];
                    CopyPoseAndCurvesHelper(src.Pose, src.Curves, rig, lodPlan, maskedLOD, curvesOnly,
                                            dstReg.Pose, dstReg.Curves, m_Program->BindPoseTransforms);
                }
                if (!curvesOnly && m_PoseHistory.IsConfigured()) {
                    m_PoseHistory.Record(m_GraphTime, dstReg.Pose, rig, m_Program->EvalOrder,
                                         m_ActorWorldPos, m_ActorWorldFwdXZ, scratch.ScratchGlobals);
                }
                return true;
            }
            case CompiledPoseOpKind::SelectByChooser: {
                auto& dstReg = scratch.Registers[op.DstReg];
                if (op.SrcRegA != kInvalidPoseReg && op.DstReg != op.SrcRegA) {
                    const auto& src = scratch.Registers[op.SrcRegA];
                    CopyPoseAndCurvesHelper(src.Pose, src.Curves, rig, lodPlan, maskedLOD, curvesOnly,
                                            dstReg.Pose, dstReg.Curves, m_Program->BindPoseTransforms);
                }
                if (op.DataIndex >= 0 && static_cast<size_t>(op.DataIndex) < m_Program->ChooserNodes.size()) {
                    const auto& cNode = m_Program->ChooserNodes[static_cast<size_t>(op.DataIndex)];
                    if (cNode.Table) {
                        ChooserEvalContext ctx;
                        for (const auto& p : m_Program->Parameters) {
                            if (p.Type == AnimatorParameterType::Bool && p.TypedSlotIndex < m_BoolValues.size()) {
                                ctx.SetBoolHash(p.NameHash, m_BoolValues[p.TypedSlotIndex] != 0u);
                            } else if (p.Type == AnimatorParameterType::Int && p.TypedSlotIndex < m_IntValues.size()) {
                                ctx.SetIntHash(p.NameHash, m_IntValues[p.TypedSlotIndex]);
                            } else if (p.Type == AnimatorParameterType::Float && p.TypedSlotIndex < m_FloatValues.size()) {
                                ctx.SetFloatHash(p.NameHash, m_FloatValues[p.TypedSlotIndex]);
                            }
                        }
                        ChooserEvalResult cRes{};
                        if (cNode.Table->Evaluate(ctx, cRes)) {
                            if (cRes.ResultKind == ChooserResultKind::PoseSearchDatabase &&
                                !cNode.Table->GetDefinition().MultiSelect &&
                                cRes.ResultAssetIndex < cNode.BoundDatabases.size() &&
                                cNode.BoundDatabases[cRes.ResultAssetIndex]) {
                                SetActivePoseSearchDatabase(cNode.BoundDatabases[cRes.ResultAssetIndex]);
                            } else if (cRes.ResultKind == ChooserResultKind::AnimationClip && !curvesOnly &&
                                       cRes.ResultAssetIndex < cNode.BoundClipIndices.size() &&
                                       cNode.BoundClipIndices[cRes.ResultAssetIndex] >= 0) {
                                SampleClipAndCurves(cNode.BoundClipIndices[cRes.ResultAssetIndex],
                                                    static_cast<float>(m_GraphTime), true,
                                                    nullptr, nullptr, &dstReg.Pose,
                                                    curveCount ? dstReg.Curves.data() : nullptr, lodPlan);
                            }
                        }
                    }
                }
                return true;
            }
            case CompiledPoseOpKind::ResetToBindPose: {
                auto& dstReg = scratch.Registers[op.DstReg];
                if (!curvesOnly) {
                    const size_t boneCount = rig.GetBoneCount();
                    if (dstReg.Pose.Transforms.size() != boneCount) {
                        dstReg.Pose.Transforms.resize(boneCount);
                    }
                    if (m_Program->BindPoseTransforms.size() == boneCount) {
                        dstReg.Pose.Transforms = m_Program->BindPoseTransforms;
                    } else {
                        dstReg.Pose.InitFromSkeletonBindPose(rig);
                    }
                }
                std::fill(dstReg.Curves.begin(), dstReg.Curves.end(), 0.0f);
                return true;
            }
            case CompiledPoseOpKind::ExecuteRigGraph: {
                auto& dstReg = scratch.Registers[op.DstReg];
                if (op.SrcRegA != kInvalidPoseReg && op.DstReg != op.SrcRegA) {
                    const auto& src = scratch.Registers[op.SrcRegA];
                    CopyPoseAndCurvesHelper(src.Pose, src.Curves, rig, lodPlan, maskedLOD, curvesOnly,
                                            dstReg.Pose, dstReg.Curves, m_Program->BindPoseTransforms);
                }
                if (!curvesOnly && op.DataIndex >= 0 &&
                    static_cast<size_t>(op.DataIndex) < m_Program->RigGraphs.size()) {
                    const auto& rg = m_Program->RigGraphs[static_cast<size_t>(op.DataIndex)];
                    if (rg) {
                        RigGraphExecutionContext rgCtx;
                        rgCtx.FixedDt = evalContext ? evalContext->FixedDt : (m_LastEvalDt > 0.0f ? m_LastEvalDt : (1.0f / 60.0f));
                        rgCtx.ActorWorldMatrix = evalContext ? evalContext->ActorWorldMatrix : glm::mat4(1.0f);
                        rgCtx.BindPoseTransforms = &m_Program->BindPoseTransforms;
                        rgCtx.EvalOrder = &m_Program->EvalOrder;
                        rgCtx.CurveNames = &m_Program->CurveNames;
                        rgCtx.Curves = &dstReg.Curves;
                        rgCtx.ControlState = evalContext ? evalContext->RigControlState : nullptr;
                        rgCtx.ReadOnlyControlState = rgCtx.ControlState;
                        const size_t rgIdx = static_cast<size_t>(op.DataIndex);
                        rgCtx.PersistentSpringStates = (rgIdx < m_RigGraphSpringStates.size())
                            ? &m_RigGraphSpringStates[rgIdx]
                            : nullptr;
                        rgCtx.WorldTraceFn = evalContext ? evalContext->RigWorldTrace : RigWorldTraceFn{};
                        rgCtx.SceneEntityLookupFn = evalContext ? evalContext->RigSceneEntityLookup : RigSceneEntityLookupFn{};
                        RigGraphVM::Execute(*rg, rig, dstReg.Pose, scratch.RigScratch, rgCtx);
                    }
                }
                return true;
            }
            case CompiledPoseOpKind::ApplyOffsetRootBone:
            case CompiledPoseOpKind::ApplyLocomotionWarping:
            case CompiledPoseOpKind::ApplyFootIK:
            case CompiledPoseOpKind::ApplyLookAtIK:
            case CompiledPoseOpKind::ApplyHandIK:
            case CompiledPoseOpKind::ApplyChainIK:
            case CompiledPoseOpKind::ApplySpringBones: {
                auto& dst = scratch.Registers[op.DstReg];
                if (op.SrcRegA != kInvalidPoseReg && op.DstReg != op.SrcRegA) {
                    const auto& src = scratch.Registers[op.SrcRegA];
                    CopyPoseAndCurvesHelper(src.Pose, src.Curves, rig, lodPlan, maskedLOD, curvesOnly,
                                            dst.Pose, dst.Curves, m_Program->BindPoseTransforms);
                }
                if (curvesOnly || !evalContext) {
                    return true;
                }
                const float dt = evalContext->FixedDt;
                switch (op.Kind) {
                    case CompiledPoseOpKind::ApplyOffsetRootBone: {
                        if (evalContext->OffsetRootConfig && evalContext->OffsetRootConfig->Enabled &&
                            evalContext->OffsetRootState) {
                            OffsetRootBoneInput orbInput;
                            orbInput.ActorWorldPosD = evalContext->ActorWorldPosD;
                            orbInput.ActorWorldMatrix = evalContext->ActorWorldMatrix;
                            orbInput.GroundVelocityWorld = evalContext->GroundVelocityWorld;
                            orbInput.IsGrounded = evalContext->IsGrounded;
                            if (evalContext->HasRootMotionOverride) {
                                orbInput.RootMotionLocalTranslation = evalContext->RootMotionLocalTranslation;
                                orbInput.RootMotionYawRadians = evalContext->RootMotionYawRadians;
                            } else {
                                orbInput.RootMotionLocalTranslation = m_RootMotionDelta.LocalTranslation;
                                orbInput.RootMotionYawRadians = m_RootMotionDelta.YawRadians;
                            }
                            OffsetRootBoneSolver::Solve(
                                dst.Pose, rig, m_Program->EvalOrder,
                                *evalContext->OffsetRootConfig, orbInput, dt,
                                *evalContext->OffsetRootState, evalContext->OffsetRootDiagnostic);
                        }
                        break;
                    }
                    case CompiledPoseOpKind::ApplyLocomotionWarping: {
                        if (evalContext->LocomotionWarpConfig && evalContext->LocomotionWarpConfig->Enabled &&
                            evalContext->LocomotionWarpState) {
                            LocomotionWarpingInput lwInput;
                            lwInput.ActorWorldPosD = evalContext->ActorWorldPosD;
                            lwInput.ActorWorldMatrix = evalContext->ActorWorldMatrix;
                            lwInput.GroundVelocityWorld = evalContext->GroundVelocityWorld;
                            lwInput.ActiveClipSpeed = m_MMActiveClipSpeed;
                            lwInput.IsGrounded = evalContext->IsGrounded;
                            lwInput.SampleCurveFn = [&](const std::string& curveName) -> float {
                                const int32_t cIdx = m_Program->FindCurveIndex(curveName);
                                return (cIdx >= 0 && static_cast<size_t>(cIdx) < dst.Curves.size())
                                    ? dst.Curves[static_cast<size_t>(cIdx)]
                                    : 0.0f;
                            };
                            LocomotionWarpingSolver::Solve(
                                dst.Pose, rig, m_Program->EvalOrder,
                                *evalContext->LocomotionWarpConfig, lwInput, dt,
                                *evalContext->LocomotionWarpState, evalContext->LocomotionWarpDiagnostic);
                        }
                        break;
                    }
                    case CompiledPoseOpKind::ApplyFootIK: {
                        if (evalContext->FootIK && evalContext->FootIK->Enabled &&
                            evalContext->FootIKState && evalContext->FootContactTraceFn) {
                            AnimationIKSolver::SolveFootIK(
                                dst.Pose, rig, m_Program->EvalOrder,
                                evalContext->ActorWorldMatrix, evalContext->FootContactTraceFn,
                                *evalContext->FootIK, dt, *evalContext->FootIKState, evalContext->FootIKDiagnostic);
                        }
                        break;
                    }
                    case CompiledPoseOpKind::ApplyLookAtIK: {
                        if (evalContext->LookAtIK && evalContext->LookAtIK->Enabled && evalContext->LookAtIKState) {
                            AnimationIKSolver::SolveLookAtIK(
                                dst.Pose, rig, m_Program->EvalOrder,
                                evalContext->LookAtTargetLocal, evalContext->LookAtTargetActive,
                                *evalContext->LookAtIK, dt, *evalContext->LookAtIKState, evalContext->LookAtIKDiagnostic);
                        }
                        break;
                    }
                    case CompiledPoseOpKind::ApplyHandIK: {
                        if (!evalContext->HandIKChains.empty() && evalContext->HandIKState) {
                            AnimationIKSolver::SolveHandIK(
                                dst.Pose, rig, m_Program->EvalOrder,
                                evalContext->HandIKChains, evalContext->HandIKTargets,
                                dt, *evalContext->HandIKState, evalContext->HandIKDiagnostic);
                        }
                        break;
                    }
                    case CompiledPoseOpKind::ApplyChainIK: {
                        if (!evalContext->ChainIKChains.empty() && evalContext->ChainIKState) {
                            AnimationIKSolver::SolveChainIK(
                                dst.Pose, rig, m_Program->EvalOrder,
                                evalContext->ChainIKChains, evalContext->ChainIKTargets,
                                dt, *evalContext->ChainIKState, evalContext->ChainIKDiagnostic);
                        }
                        break;
                    }
                    case CompiledPoseOpKind::ApplySpringBones: {
                        if (evalContext->SpringBone && evalContext->SpringBone->Enabled &&
                            !evalContext->SpringBone->Joints.empty() && evalContext->SpringBoneState) {
                            SpringBoneSolver::Solve(
                                dst.Pose, rig, m_Program->EvalOrder,
                                evalContext->ActorWorldPosD, evalContext->ActorWorldMatrix,
                                *evalContext->SpringBone, dt, evalContext->WindSampleFn,
                                *evalContext->SpringBoneState, evalContext->SpringBoneDiagnostic);
                        }
                        break;
                    }
                    default:
                        break;
                }
                return true;
            }
            default:
                return false;
        }
    }

} // namespace Kite
