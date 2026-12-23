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
#include <Kite/RigGraph.hpp>
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>
#include <cstdint>
#include <string>
#include <vector>

namespace Kite {

    struct RigControlTrack {
        std::string ControlName;
        std::vector<Keyframe<glm::vec3>> Positions;
        std::vector<Keyframe<glm::quat>> Rotations;
        std::vector<Keyframe<glm::vec3>> Scales;
        std::vector<Keyframe<float>> Scalars;
        AnimationInterpolation Interp = AnimationInterpolation::Linear;
    };

    class RigGraphSequence {
    public:
        float Duration = 2.0f;
        float FrameRate = 30.0f;
        std::vector<RigControlTrack> Tracks;

        KITE_API RigControlTrack* FindTrack(const std::string& controlName) noexcept;
        KITE_API const RigControlTrack* FindTrack(const std::string& controlName) const noexcept;
        KITE_API void Clear() noexcept;

        KITE_API void InsertControlKey(const std::string& controlName,
                                       float timeSeconds,
                                       const RigControlValue& value,
                                       AnimationInterpolation interp = AnimationInterpolation::Linear);
        KITE_API bool RemoveControlKey(const std::string& controlName,
                                       float timeSeconds,
                                       float timeTolerance = 1e-3f);
        KITE_API void SampleAtTime(float timeSeconds,
                                   const RigGraphProgram& program,
                                   RigControlStateBuffer& outState) const;
    };

    class RigGraphBackwardSolver {
    public:
        KITE_API static bool SolveFromClip(const RigGraphProgram& program,
                                           const Skeleton& rig,
                                           const AnimationClip& sourceClip,
                                           float sampleRate,
                                           RigGraphSequence& outSequence,
                                           std::string* outError = nullptr);
    };

    struct RigBakeOptions {
        float SampleRate = 30.0f;
        bool EnableKeyReduction = true;
        float PositionTolerance = 1e-4f;
        float RotationToleranceRad = 1e-3f;
        float ScaleTolerance = 1e-4f;
        float CurveTolerance = 1e-4f;
        const AnimationClip* BaseClip = nullptr;
        std::string ClipName = "BakedRigClip";
        std::string SkeletonRef;
    };

    class RigGraphClipBaker {
    public:
        KITE_API static bool BakeToClip(const RigGraphProgram& program,
                                        const Skeleton& rig,
                                        const RigGraphSequence& sequence,
                                        const RigBakeOptions& opts,
                                        AnimationClipDefinition& outClipDef,
                                        std::string* outError = nullptr);
    };

} // namespace Kite
