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

#include <Kite/CryptoHash.hpp>
#include <Kite/Export.hpp>

#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace Kite {

    inline constexpr char kSoundCueDomainFourCC[4] = { 'S', 'C', 'U', 'E' };
    inline constexpr char kSoundCueSectionFourCC[4] = { 'C', 'U', 'E', '1' };
    inline constexpr uint32_t kSoundCueBinarySchemaVersion = 1u;

    enum class SoundCueNodeKind : uint8_t {
        WavePlayer = 0,
        Random,
        Sequence,
        Mixer,
        Switch,
        Modulator
    };

    enum class AttenuationCurveKind : uint8_t {
        Linear = 0,
        Logarithmic,
        InverseSquare,
        Custom
    };

    enum class VoiceStealPolicy : uint8_t {
        Quietest = 0,
        Oldest,
        Furthest,
        RejectNew
    };

    struct SoundCueCurvePoint {
        float Distance01 = 0.0f;
        float Value = 1.0f;
    };

    struct SoundCueAttenuation {
        AttenuationCurveKind Curve = AttenuationCurveKind::InverseSquare;
        float InnerRadius = 1.0f;
        float MaxRadius = 50.0f;
        float Rolloff = 1.0f;
        std::vector<SoundCueCurvePoint> GainPoints;
        std::vector<SoundCueCurvePoint> LpfPoints;
        bool EnableDoppler = true;
        float DopplerFactor = 1.0f;
    };

    struct SoundCueConcurrency {
        std::string Group = "Default";
        uint32_t MaxVoices = 8u;
        VoiceStealPolicy StealPolicy = VoiceStealPolicy::Quietest;
        float Priority = 1.0f;
    };

    struct SoundCueSwitchBranch {
        std::string CaseValue;
        uint32_t ChildNodeId = 0u;
    };

    struct SoundCueNode {
        uint32_t Id = 0u;
        SoundCueNodeKind Kind = SoundCueNodeKind::WavePlayer;
        std::string Name;
        std::string ClipPath;
        bool Streaming = false;
        bool Looping = false;
        float Weight = 1.0f;
        float Gain = 1.0f;
        float PitchMin = 1.0f;
        float PitchMax = 1.0f;
        float VolumeMin = 1.0f;
        float VolumeMax = 1.0f;
        std::string SwitchParam;
        std::string SwitchCase;
        std::vector<SoundCueSwitchBranch> SwitchBranches;
        std::vector<uint32_t> Children;
    };

    struct SoundCueAsset {
        std::string Name = "SoundCue";
        std::string Bus = "SFX";
        float Volume = 1.0f;
        float Pitch = 1.0f;
        bool Spatialized = true;
        bool Virtualize = true;
        float NoiseRadius = 0.0f;
        float NoiseLoudness = 0.0f;
        uint32_t RootNodeId = 0u;
        SoundCueAttenuation Attenuation{};
        SoundCueConcurrency Concurrency{};
        std::vector<SoundCueNode> Nodes;

        KITE_API const SoundCueNode* FindNode(uint32_t id) const noexcept;
        KITE_API bool IsValidBusName() const noexcept;
    };

    class SoundCueCodec {
    public:
        KITE_API static const char* NodeKindToString(SoundCueNodeKind kind) noexcept;
        KITE_API static bool NodeKindFromString(std::string_view text, SoundCueNodeKind& outKind) noexcept;

        KITE_API static const char* AttenuationCurveToString(AttenuationCurveKind kind) noexcept;
        KITE_API static bool AttenuationCurveFromString(std::string_view text, AttenuationCurveKind& outKind) noexcept;

        KITE_API static const char* StealPolicyToString(VoiceStealPolicy policy) noexcept;
        KITE_API static bool StealPolicyFromString(std::string_view text, VoiceStealPolicy& outPolicy) noexcept;

        KITE_API static bool ParseText(std::string_view source, SoundCueAsset& outCue, std::string* outError = nullptr);
        KITE_API static std::string SerializeText(const SoundCueAsset& cue);

        KITE_API static bool Validate(const SoundCueAsset& cue, std::vector<std::string>& outErrors);

        KITE_API static bool SerializeBinary(const SoundCueAsset& cue,
                                             const SHA256Digest& productKey,
                                             std::vector<uint8_t>& outBytes,
                                             std::string* outError = nullptr);
        KITE_API static bool DeserializeBinary(std::span<const uint8_t> bytes,
                                               SoundCueAsset& outCue,
                                               std::string* outError = nullptr);

        // Loads either a cooked KTDC SCUE binary or loose .kiteasset text document via Kite::FileSystem (VFS-safe).
        KITE_API static bool LoadFromVFS(const std::string& path, SoundCueAsset& outCue, std::string* outError = nullptr);
        KITE_API static bool IsSoundCueBinary(std::span<const uint8_t> bytes) noexcept;
    };

} // namespace Kite
