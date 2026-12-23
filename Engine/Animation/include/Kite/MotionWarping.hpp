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

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>
#include <span>
#include <string>

namespace Kite {

    struct MotionWarpTarget {
        std::string Name;
        glm::dvec3 WorldPositionD{ 0.0, 0.0, 0.0 };
        glm::quat WorldRotation{ 1.0f, 0.0f, 0.0f, 0.0f };
        bool Active = true;
        bool WarpTranslation = true;
        bool WarpRotation = true;
    };

    struct MotionWarpStepInput {
        const AnimationClip* Clip = nullptr;
        int32_t LocomotionChannelIndex = -1;
        BoneTransform LocomotionBindTransform{};
        RootMotionConfig RootMotion{};
        double StartTime = 0.0;
        double AdvanceTime = 0.0;
        float FixedDt = 0.0f;
        bool Loop = false;
        glm::dvec3 ActorWorldPosD{ 0.0, 0.0, 0.0 };
        glm::quat ActorWorldRotation{ 1.0f, 0.0f, 0.0f, 0.0f };
        std::span<const MotionWarpTarget> Targets{};
    };

    struct MotionWarpStepResult {
        RootMotionDelta WarpedDelta{};
        bool Applied = false;
        std::string ActiveWindowName;
    };

    /// Pure-CPU stateless solver for dynamic root-motion alignment to LWC warp targets.
    class KITE_API MotionWarpSolver {
    public:
        static RootMotionDelta SampleRootMotionRange(const AnimationClip& clip,
                                                     int32_t channelIndex,
                                                     const BoneTransform& bindTransform,
                                                     const RootMotionConfig& config,
                                                     double startTime,
                                                     double endTime,
                                                     bool loop = false);

        static MotionWarpStepResult SolveStep(const RootMotionDelta& rawStepDelta,
                                              const MotionWarpStepInput& input);
    };

} // namespace Kite
