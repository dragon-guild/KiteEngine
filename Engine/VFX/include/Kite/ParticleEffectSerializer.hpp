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

#include <Kite/ParticleEffectDefinition.hpp>
#include <string>
#include <string_view>
#include <vector>

namespace Kite {

    struct AssetBlock;

    enum class VFXDiagnosticSeverity {
        Info,
        Warning,
        Error
    };

    struct VFXDiagnostic {
        VFXDiagnosticSeverity Severity = VFXDiagnosticSeverity::Error;
        std::string Code;
        std::string PropertyPath;
        std::string Message;
    };

    class ParticleEffectSerializer {
    public:
        // Serializes a multi-emitter ParticleEffectDefinition (schemaVersion: 2) to AssetDSL text
        KITE_API static std::string Serialize(const ParticleEffectDefinition& effect);

        // Deserializes AssetDSL text into outEffect.
        // Transactional: returns false on error and leaves outEffect untouched.
        // Automatically detects and migrates legacy v1 single-emitter assets to SchemaVersion 2.
        KITE_API static bool Deserialize(std::string_view dslText,
                                ParticleEffectDefinition& outEffect,
                                std::vector<VFXDiagnostic>* outDiagnostics = nullptr);

        // Transactional file save:
        // Writes to sibling temporary file (e.g. filePath + ".tmp.<timestamp>"), flushes,
        // closes, then atomically replaces the destination. Preserves existing file on failure.
        KITE_API static bool SerializeToFile(const std::string& filePath,
                                    const ParticleEffectDefinition& effect,
                                    std::vector<VFXDiagnostic>* outDiagnostics = nullptr);

        // Reads file into ParticleEffectDefinition (transactional).
        KITE_API static bool DeserializeFromFile(const std::string& filePath,
                                        ParticleEffectDefinition& outEffect,
                                        std::vector<VFXDiagnostic>* outDiagnostics = nullptr);

        // Reusable AssetDSL block helpers
        KITE_API static void WriteEmitterBlock(AssetBlock& parentBlock, const EmitterDefinition& emitter);
        KITE_API static bool ReadEmitterBlock(const AssetBlock& emitterBlock,
                                     EmitterDefinition& outEmitter,
                                     std::vector<VFXDiagnostic>* outDiagnostics = nullptr);

        KITE_API static void WriteEmitterConfig(AssetBlock& configBlock, const ParticleEmitterConfig& config);
        KITE_API static bool ReadEmitterConfig(const AssetBlock& configBlock,
                                      ParticleEmitterConfig& outConfig,
                                      std::vector<VFXDiagnostic>* outDiagnostics = nullptr);
    };

} // namespace Kite

