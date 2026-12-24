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

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace Kite {

    inline constexpr std::string_view kAIAgentPassiveSection = "KitePlugin_6b6974652e61692f41494167656e74";
    inline constexpr std::string_view kAIPerceptionPassiveSection = "KitePlugin_6b6974652e61692f414950657263657074696f6e";
    inline constexpr std::string_view kAIStimulusSourcePassiveSection = "KitePlugin_6b6974652e61692f41495374696d756c7573536f75726365";
    inline constexpr std::string_view kAIEqsPassiveSection = "KitePlugin_6b6974652e61692f4149456e7669726f6e6d656e745175657279";

    inline constexpr std::uint32_t kBhtrMagic = 0x52544842u; // "BHTR"
    inline constexpr std::uint32_t kBhtrVersion = 1u;

    enum class CookedBBKeyType : std::uint8_t {
        Bool = 0,
        Int = 1,
        Float = 2,
        Vec3 = 3,
        Entity = 4,
        String = 5
    };

    enum class CookedBTNodeKind : std::uint8_t {
        Selector = 0,
        Sequence = 1,
        Parallel = 2,
        BlackboardCondition = 3,
        Cooldown = 4,
        Inverter = 5,
        TimeLimit = 6,
        Loop = 7,
        UpdatePerception = 8,
        RunEQS = 9,
        MoveTo = 10,
        FollowSplinePatrol = 11,
        Wait = 12,
        FaceTarget = 13,
        Investigate = 14,
        EmitAction = 15,
        SetBlackboard = 16
    };

    // Byte-for-byte compatible with KiteAI::BTBlackboardKeyDef
    struct CookedBTBlackboardKeyDef {
        std::uint32_t NameOffset = 0u;
        CookedBBKeyType Type = CookedBBKeyType::Float;
        std::uint8_t Reserved[3]{};
        bool DefaultBool = false;
        std::int32_t DefaultInt = 0;
        float DefaultFloat = 0.0f;
        float DefaultVec3[3]{0.0f, 0.0f, 0.0f};
        std::uint64_t DefaultEntity = 0u;
        std::uint32_t DefaultStringOffset = 0u;
    };

    // Byte-for-byte compatible with KiteAI::BTNodePOD
    struct CookedBTNodePOD {
        CookedBTNodeKind Kind = CookedBTNodeKind::Wait;
        std::uint8_t OpOrPolicy = 0u;
        std::uint16_t Flags = 0u;
        std::uint32_t NameOffset = 0u;
        std::uint32_t FirstChild = 0u;
        std::uint32_t ChildCount = 0u;
        std::uint32_t FirstService = 0u;
        std::uint32_t ServiceCount = 0u;
        std::uint32_t KeyIndex = UINT32_MAX;
        std::uint32_t OutKeyIndex = UINT32_MAX;
        std::uint32_t ParamStringOffset = 0u;
        float FloatParam0 = 0.0f;
        float FloatParam1 = 0.0f;
        std::int32_t IntParam0 = 0;
    };

    struct CookedBehaviorTreeAsset {
        std::uint32_t Version = kBhtrVersion;
        std::uint32_t NameOffset = 0u;
        std::uint32_t RootNodeIndex = UINT32_MAX;
        std::vector<CookedBTBlackboardKeyDef> BlackboardKeys;
        std::vector<CookedBTNodePOD> Nodes;
        std::vector<std::uint32_t> ChildIndices;
        std::vector<std::uint32_t> ServiceIndices;
        std::string StringTable;
        std::vector<std::string> UndeclaredKeys; // populated during validation for AssetLinter I002

        bool IsValid() const noexcept {
            return RootNodeIndex != UINT32_MAX && RootNodeIndex < Nodes.size();
        }
        const char* Str(std::uint32_t off) const noexcept {
            return off < StringTable.size() ? StringTable.c_str() + off : "";
        }
    };

    struct ParsedPassiveAIAgent {
        std::string BehaviorTreeAssetPath;
        std::uint32_t NavAgentTypeId = 0u;
        std::uint64_t PatrolSplineUUID = 0u;
        std::uint32_t PatrolMode = 0u;
        float SpeedScale = 1.0f;
        bool Enabled = true;
    };

    struct ParsedPassiveAIPerception {
        float SightRange = 22.0f;
        float PeripheralRange = 8.0f;
        float HorizontalFovDeg = 100.0f;
        float EyeHeightOffset = 1.6f;
        float AwarenessBuildRate = 1.8f;
        float AwarenessDecayRate = 0.35f;
        float HearingSensitivity = 1.0f;
        float ThreatMemoryDurationSec = 6.0f;
        std::uint32_t TeamId = 1u;
    };

    struct ParsedPassiveAIEqs {
        std::uint32_t Generator = 2u;
        float SearchRadius = 12.0f;
        std::uint32_t SampleCount = 16u;
        float PreferredDistance = 8.0f;
    };

    class AICooker {
    public:
        static bool ParseBehaviorTreeText(std::string_view text,
                                          CookedBehaviorTreeAsset& outTree,
                                          std::string& outError);
        static bool CompileToBhtrBinary(const CookedBehaviorTreeAsset& tree,
                                        std::vector<std::uint8_t>& outBytes);
        static bool CookBehaviorTreeTextToBinary(std::string_view text,
                                                 std::vector<std::uint8_t>& outBytes,
                                                 std::string& outError);
        static SHA256Digest ComputeBehaviorTreeProductKey(std::string_view normalizedText,
                                                          const SHA256Digest& profileHash);
        static bool ParsePassiveAIAgentPayload(std::string_view payload,
                                               ParsedPassiveAIAgent& outAgent);
        static bool ParsePassiveAIPerceptionPayload(std::string_view payload,
                                                    ParsedPassiveAIPerception& outPerc);
        static bool ParsePassiveAIEqsPayload(std::string_view payload,
                                             ParsedPassiveAIEqs& outEqs);
        static bool TreeContainsNodeKind(const CookedBehaviorTreeAsset& tree,
                                         CookedBTNodeKind kind) noexcept;
        static const char* NodeKindName(CookedBTNodeKind kind) noexcept;
        static const char* KeyTypeName(CookedBBKeyType type) noexcept;
    };

} // namespace Kite
