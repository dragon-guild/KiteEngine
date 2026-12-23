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

#include <Kite/MotionWarping.hpp>
#include "CompiledControllerProgramInternal.hpp"

#include <algorithm>
#include <cmath>

namespace Kite {

    namespace {

        bool IsFiniteVec3(const glm::vec3& v) noexcept {
            return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
        }

        const MotionWarpTarget* FindActiveTarget(std::span<const MotionWarpTarget> targets,
                                                 const std::string& name) noexcept {
            for (const auto& t : targets) {
                if (t.Active && !name.empty() && t.Name == name) {
                    return &t;
                }
            }
            return nullptr;
        }

    } // namespace

    RootMotionDelta MotionWarpSolver::SampleRootMotionRange(const AnimationClip& clip,
                                                            int32_t channelIndex,
                                                            const BoneTransform& bindTransform,
                                                            const RootMotionConfig& config,
                                                            double startTime,
                                                            double endTime,
                                                            bool loop) {
        RootMotionDelta out{};
        if (config.Mode == RootMotionMode::None || channelIndex < 0 ||
            static_cast<size_t>(channelIndex) >= clip.GetChannelCount()) {
            return out;
        }

        const double dur = std::max(0.0, static_cast<double>(clip.GetDuration()));
        if (dur <= 1e-6 || endTime <= startTime + 1e-6) {
            return out;
        }

        auto sampleSegment = [&](double t0, double t1) {
            if (t1 <= t0 + 1e-6) return;
            const BoneTransform b0 = clip.EvaluateChannelTransform(static_cast<size_t>(channelIndex),
                                                                   static_cast<float>(t0), bindTransform);
            const BoneTransform b1 = clip.EvaluateChannelTransform(static_cast<size_t>(channelIndex),
                                                                   static_cast<float>(t1), bindTransform);
            if (config.ExtractTranslationX) {
                out.LocalTranslation.x += (b1.Translation.x - b0.Translation.x);
            }
            if (config.ExtractTranslationZ) {
                out.LocalTranslation.z += (b1.Translation.z - b0.Translation.z);
            }
            if (config.ExtractYaw) {
                out.YawRadians += Detail::WrapAnglePi(Detail::ExtractYawY(b1.Rotation) - Detail::ExtractYawY(b0.Rotation));
            }
            out.HasMotion = true;
        };

        if (!loop) {
            sampleSegment(std::clamp(startTime, 0.0, dur), std::clamp(endTime, 0.0, dur));
            return out;
        }

        double rem = endTime - startTime;
        double localStart = std::fmod(std::max(0.0, startTime), dur);
        uint32_t guardLoops = 0;
        while (rem > 1e-6 && guardLoops < 16u) {
            ++guardLoops;
            const double toEnd = dur - localStart;
            if (rem >= toEnd) {
                sampleSegment(localStart, dur);
                rem -= toEnd;
                localStart = 0.0;
            } else {
                sampleSegment(localStart, localStart + rem);
                rem = 0.0;
            }
        }
        return out;
    }

    MotionWarpStepResult MotionWarpSolver::SolveStep(const RootMotionDelta& rawStepDelta,
                                                     const MotionWarpStepInput& input) {
        MotionWarpStepResult result{};
        result.WarpedDelta = rawStepDelta;

        if (!input.Clip || input.AdvanceTime <= 1e-6 || input.Targets.empty()) {
            return result;
        }
        const auto& windows = input.Clip->GetMotionWarpWindows();
        if (windows.empty()) {
            return result;
        }

        const double dur = std::max(0.0, static_cast<double>(input.Clip->GetDuration()));
        if (dur <= 1e-6) {
            return result;
        }

        double stepStart = 0.0;
        double stepEnd = 0.0;
        if (!input.Loop) {
            stepStart = std::clamp(input.StartTime, 0.0, dur);
            stepEnd = std::clamp(input.StartTime + input.AdvanceTime, 0.0, dur);
        } else {
            stepStart = std::fmod(std::max(0.0, input.StartTime), dur);
            stepEnd = std::min(dur, stepStart + input.AdvanceTime);
        }
        if (stepEnd <= stepStart + 1e-6) {
            return result;
        }

        const MotionWarpWindowDefinition* matchedWindow = nullptr;
        const MotionWarpTarget* matchedTarget = nullptr;
        double overlapStart = 0.0;
        double overlapEnd = 0.0;

        for (const auto& win : windows) {
            if (win.EndTime <= win.StartTime + 1e-6f || win.WarpWeight <= 1e-5f) {
                continue;
            }
            const double os = std::max(stepStart, static_cast<double>(win.StartTime));
            const double oe = std::min(stepEnd, static_cast<double>(win.EndTime));
            if (oe <= os + 1e-7) {
                continue;
            }
            if (const MotionWarpTarget* t = FindActiveTarget(input.Targets, win.WarpTargetName)) {
                matchedWindow = &win;
                matchedTarget = t;
                overlapStart = os;
                overlapEnd = oe;
                break;
            }
        }

        if (!matchedWindow || !matchedTarget) {
            return result;
        }

        const double winEnd = static_cast<double>(matchedWindow->EndTime);
        const double remainingWindowDur = std::max(1e-5, winEnd - overlapStart);
        const double stepSpan = std::max(0.0, overlapEnd - overlapStart);
        const float alpha = static_cast<float>(std::clamp(stepSpan / remainingWindowDur, 0.0, 1.0));
        const float blendWeight = std::clamp(matchedWindow->WarpWeight, 0.0f, 1.0f);

        RootMotionDelta authoredRemaining{};
        if (input.LocomotionChannelIndex >= 0) {
            authoredRemaining = SampleRootMotionRange(
                *input.Clip,
                input.LocomotionChannelIndex,
                input.LocomotionBindTransform,
                input.RootMotion,
                overlapStart,
                winEnd,
                false);
        }

        const glm::quat actorRot = (glm::dot(input.ActorWorldRotation, input.ActorWorldRotation) > 1e-12f)
            ? glm::normalize(input.ActorWorldRotation)
            : glm::quat(1.0f, 0.0f, 0.0f, 0.0f);

        if (matchedWindow->WarpTranslation && matchedTarget->WarpTranslation) {
            const glm::dvec3 worldDeltaD = matchedTarget->WorldPositionD - input.ActorWorldPosD;
            if (std::isfinite(worldDeltaD.x) && std::isfinite(worldDeltaD.y) && std::isfinite(worldDeltaD.z)) {
                glm::vec3 totalRemainingLocal = glm::inverse(actorRot) * glm::vec3(worldDeltaD);
                if (!matchedWindow->WarpVertical) {
                    totalRemainingLocal.y = 0.0f;
                }
                const glm::vec3 correction = (totalRemainingLocal - authoredRemaining.LocalTranslation) * alpha;
                const glm::vec3 desiredTrans = rawStepDelta.LocalTranslation + correction;
                glm::vec3 outTrans = glm::mix(rawStepDelta.LocalTranslation, desiredTrans, blendWeight);
                if (!matchedWindow->WarpVertical) {
                    outTrans.y = rawStepDelta.LocalTranslation.y;
                }
                if (matchedWindow->MaxTranslationSpeed > 0.0f && input.FixedDt > 0.0f) {
                    const float maxStepDist = matchedWindow->MaxTranslationSpeed * input.FixedDt;
                    const float dist = glm::length(outTrans);
                    if (dist > maxStepDist && dist > 1e-6f) {
                        outTrans *= (maxStepDist / dist);
                    }
                }
                if (IsFiniteVec3(outTrans)) {
                    result.WarpedDelta.LocalTranslation = outTrans;
                }
            }
        }

        if (matchedWindow->WarpRotation && matchedTarget->WarpRotation) {
            const float actorYaw = Detail::ExtractYawY(actorRot);
            const float targetYaw = Detail::ExtractYawY(matchedTarget->WorldRotation);
            const float totalRemainingYaw = Detail::WrapAnglePi(targetYaw - actorYaw);
            const float yawCorrection = (totalRemainingYaw - authoredRemaining.YawRadians) * alpha;
            const float desiredYaw = rawStepDelta.YawRadians + yawCorrection;
            float outYaw = glm::mix(rawStepDelta.YawRadians, desiredYaw, blendWeight);
            if (matchedWindow->MaxYawRateRadians > 0.0f && input.FixedDt > 0.0f) {
                const float maxStepYaw = matchedWindow->MaxYawRateRadians * input.FixedDt;
                outYaw = std::clamp(outYaw, -maxStepYaw, maxStepYaw);
            }
            if (std::isfinite(outYaw)) {
                result.WarpedDelta.YawRadians = Detail::WrapAnglePi(outYaw);
            }
        }

        result.WarpedDelta.HasMotion = rawStepDelta.HasMotion ||
            (glm::length(result.WarpedDelta.LocalTranslation) > 1e-6f) ||
            (std::abs(result.WarpedDelta.YawRadians) > 1e-6f);
        result.Applied = true;
        result.ActiveWindowName = matchedWindow->WindowName;
        return result;
    }

} // namespace Kite
