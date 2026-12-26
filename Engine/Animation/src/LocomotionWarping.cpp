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

#include <Kite/LocomotionWarping.hpp>
#include <Kite/AnimationIK.hpp>
#include "AnimationIKInternal.hpp"

#include <algorithm>
#include <cmath>
#include <vector>

namespace Kite {

    using namespace AnimationIKDetail;

    namespace {

        void ApplyGlobalRotationDelta(AnimationPose& ioPose,
                                      const Skeleton& skeleton,
                                      const std::vector<size_t>& evalOrder,
                                      std::vector<glm::mat4>& globals,
                                      int boneIdx,
                                      const glm::quat& deltaActorRot) {
            const auto& bones = skeleton.GetBones();
            const size_t boneCount = bones.size();
            const size_t idx = static_cast<size_t>(boneIdx);
            const int parent = bones[idx].ParentID;
            const glm::quat parentRot = (parent >= 0 && static_cast<size_t>(parent) < boneCount)
                ? ExtractMatrixRotationOrFallback(globals[static_cast<size_t>(parent)], glm::quat(1.0f, 0.0f, 0.0f, 0.0f))
                : glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
            const glm::quat baseLocal = SafeNormalizeQuat(ioPose.Transforms[idx].Rotation);
            const glm::quat curGlobal = ExtractMatrixRotationOrFallback(globals[idx], parentRot * baseLocal);
            ioPose.Transforms[idx].Rotation = SafeNormalizeQuat(glm::inverse(parentRot) * deltaActorRot * curGlobal);
            ioPose.ComputeGlobalMatricesWithOrder(skeleton, evalOrder, globals);
        }

        void SolveTwoBoneLegTarget(AnimationPose& ioPose,
                                   const Skeleton& skeleton,
                                   const std::vector<size_t>& evalOrder,
                                   std::vector<glm::mat4>& globals,
                                   int hipIdx,
                                   int kneeIdx,
                                   int ankleIdx,
                                   const glm::vec3& desiredAnkleLocalPos,
                                   const glm::vec3& poleOffsetLocal,
                                   float maxReachRatio,
                                   float weight) {
            const float w = std::clamp(weight, 0.0f, 1.0f);
            if (w <= 1e-5f || !IsFiniteVec3(desiredAnkleLocalPos)) {
                return;
            }

            const glm::vec3 hipPos(globals[static_cast<size_t>(hipIdx)][3]);
            const glm::vec3 kneePos(globals[static_cast<size_t>(kneeIdx)][3]);
            const glm::vec3 anklePos(globals[static_cast<size_t>(ankleIdx)][3]);

            const glm::vec3 v1 = kneePos - hipPos;
            const glm::vec3 v2 = anklePos - kneePos;
            const float l1 = glm::length(v1);
            const float l2 = glm::length(v2);
            if (l1 < 1e-4f || l2 < 1e-4f) {
                return;
            }

            const glm::vec3 toTarget = desiredAnkleLocalPos - hipPos;
            const float rawDist = glm::length(toTarget);
            const float minReach = std::abs(l1 - l2) + 1e-4f;
            const float maxReach = (l1 + l2) * std::clamp(maxReachRatio, 0.5f, 0.9999f);
            const float clampedDist = std::clamp(rawDist, minReach, std::max(minReach + 1e-4f, maxReach));
            const glm::vec3 targetDir = (rawDist > 1e-6f) ? (toTarget / rawDist) : glm::normalize(v1 + v2);
            const glm::vec3 clampedTarget = hipPos + targetDir * clampedDist;

            glm::vec3 kneeSideDir(0.0f);
            const glm::vec3 bendNormal = glm::cross(v1, v2);
            const float bendArea = glm::length(bendNormal);
            if (bendArea > 1e-4f * l1 * l2) {
                kneeSideDir = glm::normalize(glm::cross(targetDir, bendNormal / bendArea));
            } else {
                const glm::vec3 poleObj = glm::mat3(globals[static_cast<size_t>(hipIdx)]) * poleOffsetLocal;
                kneeSideDir = ProjectOrthogonal(poleObj, targetDir, glm::vec3(0.0f, 0.0f, 1.0f));
            }

            const float cosAlpha = std::clamp(
                (l1 * l1 + clampedDist * clampedDist - l2 * l2) / (2.0f * l1 * clampedDist), -1.0f, 1.0f);
            const float sinAlpha = std::sqrt(std::max(0.0f, 1.0f - cosAlpha * cosAlpha));
            const glm::vec3 desiredKneePos = hipPos + targetDir * (l1 * cosAlpha) + kneeSideDir * (l1 * sinAlpha);

            const auto& bones = skeleton.GetBones();
            const size_t boneCount = bones.size();
            auto blendBoneDelta = [&](int boneIdx, const glm::quat& deltaGlobal) {
                const size_t b = static_cast<size_t>(boneIdx);
                const int parent = bones[b].ParentID;
                const glm::quat parentRot = (parent >= 0 && static_cast<size_t>(parent) < boneCount)
                    ? ExtractMatrixRotationOrFallback(globals[static_cast<size_t>(parent)], glm::quat(1.0f, 0.0f, 0.0f, 0.0f))
                    : glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
                const glm::quat baseLocal = SafeNormalizeQuat(ioPose.Transforms[b].Rotation);
                const glm::quat curGlobal = ExtractMatrixRotationOrFallback(globals[b], parentRot * baseLocal);
                glm::quat tgtLocal = SafeNormalizeQuat(glm::inverse(parentRot) * deltaGlobal * curGlobal);
                if (glm::dot(baseLocal, tgtLocal) < 0.0f) {
                    tgtLocal = -tgtLocal;
                }
                ioPose.Transforms[b].Rotation = SafeNormalizeQuat(glm::slerp(baseLocal, tgtLocal, w));
                ioPose.ComputeGlobalMatricesWithOrder(skeleton, evalOrder, globals);
            };

            const glm::quat hipDelta = SafeFromToRotation(v1, desiredKneePos - hipPos);
            blendBoneDelta(hipIdx, hipDelta);

            const glm::vec3 curKneePos(globals[static_cast<size_t>(kneeIdx)][3]);
            const glm::vec3 curAnklePos(globals[static_cast<size_t>(ankleIdx)][3]);
            const glm::quat kneeDelta = SafeFromToRotation(curAnklePos - curKneePos, clampedTarget - curKneePos);
            blendBoneDelta(kneeIdx, kneeDelta);
        }

    } // namespace

    bool LocomotionWarpingSolver::Solve(AnimationPose& ioPose,
                                        const Skeleton& skeleton,
                                        const std::vector<size_t>& evalOrder,
                                        const LocomotionWarpingConfig& config,
                                        const LocomotionWarpingInput& input,
                                        float fixedDt,
                                        LocomotionWarpingRuntimeState& ioState,
                                        std::string* outDiagnostic) {
        if (outDiagnostic) outDiagnostic->clear();

        const size_t boneCount = skeleton.GetBoneCount();
        if (boneCount == 0 || ioPose.Transforms.size() != boneCount || evalOrder.size() != boneCount) {
            return false;
        }
        if (!config.Enabled || fixedDt <= 1e-6f) {
            return true;
        }

        const glm::mat3 linearF(input.ActorWorldMatrix);
        const glm::dmat3 worldFromActorLinearD{ linearF };
        const double det = glm::determinant(worldFromActorLinearD);
        const glm::dmat3 invWorldLinearD = (std::isfinite(det) && std::abs(det) >= 1e-12)
            ? glm::inverse(worldFromActorLinearD)
            : glm::dmat3(1.0);

        bool teleported = !ioState.Initialized;
        if (ioState.Initialized && config.TeleportResetDistance > 0.0f) {
            const glm::dvec3 moveD = input.ActorWorldPosD - ioState.PrevActorWorldPosD;
            const double resetDist = static_cast<double>(config.TeleportResetDistance);
            if (!std::isfinite(glm::dot(moveD, moveD)) || glm::dot(moveD, moveD) > resetDist * resetDist) {
                teleported = true;
            }
        }
        ioState.PrevActorWorldPosD = input.ActorWorldPosD;
        ioState.Initialized = true;

        if (ioState.FootStates.size() != config.Feet.size() || teleported) {
            ioState.FootStates.assign(config.Feet.size(), LocomotionFootLockState{});
            if (teleported) {
                ioState.SmoothedStrideScale = 1.0f;
                ioState.SmoothedOrientationYaw = 0.0f;
                ioState.PelvisSpringPosY = 0.0f;
                ioState.PelvisSpringVelY = 0.0f;
                ioState.PelvisSpringInitialized = false;
            }
        }

        auto& globals = ioState.ScratchGlobals;
        if (!ioPose.ComputeGlobalMatricesWithOrder(skeleton, evalOrder, globals)) {
            if (outDiagnostic) *outDiagnostic = "LocomotionWarping failed computing skeletal global matrices";
            return false;
        }

        const glm::vec3 upAxis = (glm::dot(config.LocalUpAxis, config.LocalUpAxis) > 1e-6f)
            ? glm::normalize(config.LocalUpAxis)
            : glm::vec3(0.0f, 1.0f, 0.0f);
        const glm::vec3 fwdSeed = (glm::dot(config.LocalForwardAxis, config.LocalForwardAxis) > 1e-6f)
            ? glm::normalize(config.LocalForwardAxis)
            : glm::vec3(0.0f, 0.0f, 1.0f);
        const glm::vec3 fwdAxis = ProjectOrthogonal(fwdSeed, upAxis, glm::vec3(0.0f, 0.0f, 1.0f));
        const glm::vec3 rightAxis = glm::normalize(glm::cross(upAxis, fwdAxis));

        const glm::vec3 velLocal = IsFiniteVec3(input.GroundVelocityWorld)
            ? glm::vec3(invWorldLinearD * glm::dvec3(input.GroundVelocityWorld))
            : glm::vec3(0.0f);
        const glm::vec3 velHoriz = velLocal - upAxis * glm::dot(velLocal, upAxis);
        const float horizSpeed = glm::length(velHoriz);

        // 1. Orientation Warping (Pelvis toward velocity azimuth + counter-rotate spine)
        const float orientW = std::clamp(config.OrientationWeight, 0.0f, 1.0f);
        float targetYaw = 0.0f;
        if (input.IsGrounded && horizSpeed > 0.1f && orientW > 1e-5f) {
            const float vFwd = glm::dot(velHoriz, fwdAxis);
            const float vRight = glm::dot(velHoriz, rightAxis);
            const float rawYaw = std::atan2(vRight, vFwd);
            const float maxYaw = std::max(0.0f, config.MaxOrientationWarpRadians);
            targetYaw = std::clamp(rawYaw * orientW, -maxYaw, maxYaw);
        }
        const float yawAlpha = (config.OrientationSmoothRate > 0.0f)
            ? (1.0f - std::exp(-config.OrientationSmoothRate * fixedDt))
            : 1.0f;
        ioState.SmoothedOrientationYaw = glm::mix(ioState.SmoothedOrientationYaw, targetYaw, yawAlpha);

        const int pelvisIdx = !config.PelvisBoneName.empty() ? skeleton.FindBoneIndex(config.PelvisBoneName) : -1;
        const int spineIdx = !config.SpineRootBoneName.empty() ? skeleton.FindBoneIndex(config.SpineRootBoneName) : -1;
        if (pelvisIdx >= 0 && std::abs(ioState.SmoothedOrientationYaw) > 1e-4f) {
            const glm::quat pelvisYawQ = glm::angleAxis(ioState.SmoothedOrientationYaw, upAxis);
            ApplyGlobalRotationDelta(ioPose, skeleton, evalOrder, globals, pelvisIdx, pelvisYawQ);
            const float counterRatio = std::clamp(config.SpineCounterRotationRatio, 0.0f, 1.0f);
            if (spineIdx >= 0 && counterRatio > 1e-4f && AnimationIKSolver::IsBoneAncestorOf(skeleton, pelvisIdx, spineIdx)) {
                const glm::quat spineCounterQ = glm::angleAxis(-ioState.SmoothedOrientationYaw * counterRatio, upAxis);
                ApplyGlobalRotationDelta(ioPose, skeleton, evalOrder, globals, spineIdx, spineCounterQ);
            }
        }

        // 2. Stride Warping (speed ratio scaling + subtle pelvis height crouch)
        const float strideW = std::clamp(config.StrideWeight, 0.0f, 1.0f);
        float targetStride = 1.0f;
        if (input.IsGrounded && strideW > 1e-5f) {
            if (input.ActiveClipSpeed > 0.0f && input.ActiveClipSpeed <= 0.15f) {
                // Active Motion Matching clip is stationary (stop tail / turn-in-place / idle): avoid stride compression.
                targetStride = 1.0f;
            } else {
                const float refSpeed = (input.ActiveClipSpeed > 0.15f)
                    ? input.ActiveClipSpeed
                    : std::max(0.05f, config.ReferenceClipSpeed);
                const float minS = std::max(0.05f, config.MinStrideScale);
                const float maxS = std::max(minS, config.MaxStrideScale);
                const float ratio = std::clamp(horizSpeed / refSpeed, minS, maxS);
                targetStride = glm::mix(1.0f, ratio, strideW);
            }
        }
        const float speedAlpha = (config.SpeedSmoothRate > 0.0f)
            ? (1.0f - std::exp(-config.SpeedSmoothRate * fixedDt))
            : 1.0f;
        ioState.SmoothedStrideScale = glm::mix(ioState.SmoothedStrideScale, targetStride, speedAlpha);

        if (pelvisIdx >= 0 && config.HipHeightCompensationScale > 0.0f && ioState.SmoothedStrideScale > 1.01f) {
            const float extraStride = ioState.SmoothedStrideScale - 1.0f;
            const float drop = extraStride * config.HipHeightCompensationScale;
            glm::vec3 localDrop = -upAxis * drop;
            const int pelvisParent = skeleton.GetBones()[static_cast<size_t>(pelvisIdx)].ParentID;
            if (pelvisParent >= 0 && static_cast<size_t>(pelvisParent) < boneCount) {
                const glm::mat3 parentLin(globals[static_cast<size_t>(pelvisParent)]);
                if (std::abs(glm::determinant(parentLin)) > 1e-10f) {
                    localDrop = glm::inverse(parentLin) * (-upAxis * drop);
                }
            }
            ioPose.Transforms[static_cast<size_t>(pelvisIdx)].Translation += localDrop;
            ioPose.ComputeGlobalMatricesWithOrder(skeleton, evalOrder, globals);
        }

        // 2B. Pelvis Spring Damper (cushions abrupt vertical drops such as Run Loop -> Turn_180)
        if (config.EnablePelvisSpring && pelvisIdx >= 0 && static_cast<size_t>(pelvisIdx) < boneCount && input.IsGrounded) {
            const float targetPelvisY = glm::dot(glm::vec3(globals[static_cast<size_t>(pelvisIdx)][3]), upAxis);
            if (!ioState.PelvisSpringInitialized || teleported || !std::isfinite(ioState.PelvisSpringPosY) ||
                !std::isfinite(ioState.PelvisSpringVelY)) {
                ioState.PelvisSpringPosY = targetPelvisY;
                ioState.PelvisSpringVelY = 0.0f;
                ioState.PelvisSpringInitialized = true;
            } else {
                const float k = std::max(1.0f, config.PelvisSpringStiffness);
                const float zeta = std::clamp(config.PelvisSpringDampingRatio, 0.2f, 2.0f);
                const float c = 2.0f * std::sqrt(k) * zeta;
                const float clampedDt = std::min(fixedDt, 0.05f);
                const int substeps = (clampedDt > 0.016f) ? 2 : 1;
                const float h = clampedDt / static_cast<float>(substeps);
                for (int s = 0; s < substeps; ++s) {
                    const float disp = ioState.PelvisSpringPosY - targetPelvisY;
                    const float accel = -k * disp - c * ioState.PelvisSpringVelY;
                    ioState.PelvisSpringVelY += accel * h;
                    ioState.PelvisSpringPosY += ioState.PelvisSpringVelY * h;
                }
                const float maxOff = std::max(0.0f, config.MaxPelvisSpringOffset);
                const float deltaY = std::clamp(ioState.PelvisSpringPosY - targetPelvisY, -maxOff, maxOff);
                ioState.PelvisSpringPosY = targetPelvisY + deltaY;
                if (std::abs(deltaY) > 1e-5f) {
                    glm::vec3 localDelta = upAxis * deltaY;
                    const int pelvisParent = skeleton.GetBones()[static_cast<size_t>(pelvisIdx)].ParentID;
                    if (pelvisParent >= 0 && static_cast<size_t>(pelvisParent) < boneCount) {
                        const glm::mat3 parentLin(globals[static_cast<size_t>(pelvisParent)]);
                        if (std::abs(glm::determinant(parentLin)) > 1e-10f) {
                            localDelta = glm::inverse(parentLin) * (upAxis * deltaY);
                        }
                    }
                    if (IsFiniteVec3(localDelta)) {
                        ioPose.Transforms[static_cast<size_t>(pelvisIdx)].Translation += localDelta;
                        ioPose.ComputeGlobalMatricesWithOrder(skeleton, evalOrder, globals);
                    }
                }
            }
        } else if (!input.IsGrounded || !config.EnablePelvisSpring) {
            ioState.PelvisSpringInitialized = false;
            ioState.PelvisSpringVelY = 0.0f;
        }

        // Record pelvis anchor + base foot ankle positions AFTER orientation & pelvis compensation
        const glm::vec3 pelvisLocalPos = (pelvisIdx >= 0 && static_cast<size_t>(pelvisIdx) < boneCount)
            ? glm::vec3(globals[static_cast<size_t>(pelvisIdx)][3])
            : glm::vec3(0.0f);

        // 3. Per-Foot Stride Scale + LWC Plantar Foot Locking
        for (size_t i = 0u; i < config.Feet.size(); ++i) {
            const auto& foot = config.Feet[i];
            auto& fState = ioState.FootStates[i];
            if (foot.Weight <= 1e-5f) {
                fState = {};
                continue;
            }

            const int hipIdx = skeleton.FindBoneIndex(foot.HipBoneName);
            const int kneeIdx = skeleton.FindBoneIndex(foot.KneeBoneName);
            const int ankleIdx = skeleton.FindBoneIndex(foot.AnkleBoneName);
            if (hipIdx < 0 || kneeIdx < 0 || ankleIdx < 0 ||
                !AnimationIKSolver::IsBoneAncestorOf(skeleton, hipIdx, kneeIdx) ||
                !AnimationIKSolver::IsBoneAncestorOf(skeleton, kneeIdx, ankleIdx)) {
                if (outDiagnostic && outDiagnostic->empty()) {
                    *outDiagnostic = "LocomotionWarping invalid leg hierarchy for '" + foot.Label + "'";
                }
                continue;
            }

            const glm::vec3 baseAnkleLocal(globals[static_cast<size_t>(ankleIdx)][3]);
            const glm::vec3 fromPelvis = baseAnkleLocal - pelvisLocalPos;
            const glm::vec3 horizRel = fromPelvis - upAxis * glm::dot(fromPelvis, upAxis);
            const glm::vec3 warpedAnkleLocal = baseAnkleLocal + horizRel * (ioState.SmoothedStrideScale - 1.0f);

            const glm::dvec3 warpedAnkleWorldD = input.ActorWorldPosD + worldFromActorLinearD * glm::dvec3(warpedAnkleLocal);

            float lockCurveVal = 0.0f;
            if (!foot.LockCurveName.empty() && input.SampleCurveFn) {
                lockCurveVal = input.SampleCurveFn(foot.LockCurveName);
            }
            const bool wantLock = config.EnableFootLocking && input.IsGrounded &&
                                  !foot.LockCurveName.empty() &&
                                  std::isfinite(lockCurveVal) &&
                                  (lockCurveVal >= config.LockCurveThreshold);

            if (wantLock) {
                if (!fState.Anchored) {
                    fState.AnchorWorldPosD = warpedAnkleWorldD;
                    fState.Anchored = true;
                    fState.LockWeight = 1.0f;
                } else {
                    const glm::vec3 anchorDeltaLocal = glm::vec3(invWorldLinearD * (fState.AnchorWorldPosD - warpedAnkleWorldD));
                    const float anchorDist = glm::length(anchorDeltaLocal);
                    const bool overStretched = (config.MaxFootLockDistance > 0.0f && anchorDist > config.MaxFootLockDistance);
                    if (overStretched && anchorDist > 1e-5f) {
                        const glm::vec3 clampedDelta = (anchorDeltaLocal / anchorDist) * config.MaxFootLockDistance;
                        fState.AnchorWorldPosD = warpedAnkleWorldD + worldFromActorLinearD * glm::dvec3(clampedDelta);
                    }
                    if (overStretched || fState.LockWeight < 0.99f) {
                        const float releaseDecay = std::exp(-std::max(0.1f, config.LockReleaseBlendRate) * fixedDt);
                        fState.LockWeight *= releaseDecay;
                        if (fState.LockWeight < 0.02f) {
                            fState.LockWeight = 0.0f;
                            fState.Anchored = false;
                        }
                    }
                }
            } else if (fState.Anchored) {
                const float releaseDecay = std::exp(-std::max(0.1f, config.LockReleaseBlendRate) * fixedDt);
                fState.LockWeight *= releaseDecay;
                if (fState.LockWeight < 1e-3f) {
                    fState.LockWeight = 0.0f;
                    fState.Anchored = false;
                }
            }

            glm::vec3 targetAnkleLocal = warpedAnkleLocal;
            if (fState.Anchored && fState.LockWeight > 1e-4f) {
                const glm::vec3 lockedLocal = glm::vec3(invWorldLinearD * (fState.AnchorWorldPosD - input.ActorWorldPosD));
                targetAnkleLocal = glm::mix(warpedAnkleLocal, lockedLocal, std::clamp(fState.LockWeight, 0.0f, 1.0f));
            }

            if (glm::length(targetAnkleLocal - baseAnkleLocal) > 1e-4f) {
                SolveTwoBoneLegTarget(ioPose, skeleton, evalOrder, globals,
                                      hipIdx, kneeIdx, ankleIdx,
                                      targetAnkleLocal, foot.PoleOffsetLocal,
                                      foot.MaxReachRatio, foot.Weight);
            }

            // 4. Heel-strike / toe-off ankle roll (bounded pitch around actor rightAxis)
            if (config.EnableFootRoll && input.IsGrounded) {
                const glm::vec3 solvedAnkleLocal(globals[static_cast<size_t>(ankleIdx)][3]);
                const glm::vec3 solvedAnkleRelPelvis = solvedAnkleLocal - pelvisLocalPos;
                float targetPitch = 0.0f;
                const float maxPitch = std::max(0.0f, config.MaxFootRollRadians);
                if (horizSpeed >= 0.25f && fState.HasPrevAnklePos && fixedDt > 1e-6f && maxPitch > 1e-4f) {
                    const glm::vec3 vAnkle = (solvedAnkleRelPelvis - fState.PrevAnkleActorPos) / fixedDt;
                    const float vFwd = glm::dot(vAnkle, fwdAxis);
                    const float vUp = glm::dot(vAnkle, upAxis);
                    if (fState.LockWeight >= 0.85f) {
                        targetPitch = 0.0f; // Planted foot stays flat
                    } else if (vFwd > 0.2f && vUp < -0.05f) {
                        // Heel-strike dorsiflexion
                        const float mag = std::clamp((vFwd - 0.2f) * 0.25f + (-vUp - 0.05f) * 0.35f, 0.0f, 1.0f);
                        targetPitch = mag * maxPitch;
                    } else if (vFwd < -0.2f && vUp > 0.05f) {
                        // Toe-off plantarflexion
                        const float mag = std::clamp((-vFwd - 0.2f) * 0.25f + (vUp - 0.05f) * 0.35f, 0.0f, 1.0f);
                        targetPitch = -mag * maxPitch;
                    }
                }
                fState.PrevAnkleActorPos = solvedAnkleRelPelvis;
                fState.HasPrevAnklePos = true;
                const float pitchAlpha = 1.0f - std::exp(-16.0f * fixedDt);
                fState.SmoothedFootPitch = std::clamp(
                    glm::mix(fState.SmoothedFootPitch, targetPitch, pitchAlpha), -maxPitch, maxPitch);
                if (std::abs(fState.SmoothedFootPitch) > 1e-4f) {
                    const glm::quat rollDelta = glm::angleAxis(fState.SmoothedFootPitch, rightAxis);
                    ApplyGlobalRotationDelta(ioPose, skeleton, evalOrder, globals, ankleIdx, rollDelta);
                }
            } else {
                fState.HasPrevAnklePos = false;
                fState.SmoothedFootPitch = 0.0f;
            }
        }

        return true;
    }

} // namespace Kite
