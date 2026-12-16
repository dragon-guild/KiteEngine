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
