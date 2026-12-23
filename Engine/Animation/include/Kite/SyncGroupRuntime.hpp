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
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>

namespace Kite {

    enum class SyncGroupRole : uint8_t {
        AutoHighestWeight = 0,
        Leader = 1,
        Follower = 2
    };

    struct SyncMarkerPosition {
        std::string PrevMarkerName;
        std::string NextMarkerName;
        float FractionBetween = 0.0f;
        float NormalizedPhase = 0.0f;
        bool HasMarkers = false;
    };

    struct SyncGroupSampleInput {
        const AnimationClip* Clip = nullptr;
        float Weight = 0.0f;
        SyncGroupRole Role = SyncGroupRole::AutoHighestWeight;
    };

    /// Pure-CPU named Sync Group & SyncMarker phase alignment utilities for BlendSpaces and Transitions.
    class SyncGroupRuntime {
    public:
        static constexpr size_t MaxStackMarkers = 32;

        KITE_API static SyncMarkerPosition ExtractMarkerPosition(const AnimationClip& clip,
                                                                 double timeSeconds,
                                                                 bool loop);

        KITE_API static float ResolveTimeForMarkerPosition(const AnimationClip& clip,
                                                            const SyncMarkerPosition& targetPos,
                                                            bool loop);

        KITE_API static size_t SelectLeaderIndex(std::span<const SyncGroupSampleInput> inputs);

        KITE_API static void ComputeAlignedSampleTimes(std::span<const SyncGroupSampleInput> inputs,
                                                       double phaseOrTime,
                                                       bool inputIsPhase,
                                                       bool loop,
                                                       std::span<float> outTimes,
                                                       float& outBlendedDuration,
                                                       size_t* outLeaderIndex = nullptr,
                                                       SyncMarkerPosition* outLeaderPos = nullptr);
    };

} // namespace Kite
