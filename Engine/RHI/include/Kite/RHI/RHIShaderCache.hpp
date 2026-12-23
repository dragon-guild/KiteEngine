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

#include <Kite/CryptoHash.hpp>
#include <Kite/RHI/RHIShader.hpp>

#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace Kite::RHI {

    struct CookedShaderMetadata {
        RHIShaderFormat Format = RHIShaderFormat::DXIL;
        RHIShaderStage Stage = RHIShaderStage::Vertex;
        bool Optimization = true;
        bool GenerateDebugInfo = false;
        bool EnableVulkanDXLayout = true;
        uint32_t BytecodeSize = 0;
        SHA256Digest ContentKey{};
        std::string EntryPoint = "main";
        std::string ShaderModel = "6_0";
        std::string HLSLVersion = "2021";
        std::string VulkanTargetEnv = "vulkan1.3";
        std::string SourcePath;
    };

    class CookedShaderCodec {
    public:
        static constexpr char kDomainFourCC[4] = { 'S', 'H', 'D', 'R' };
        static constexpr char kMetaFourCC[4] = { 'M', 'E', 'T', 'A' };
        static constexpr char kBytecodeFourCC[4] = { 'B', 'C', 'O', 'D' };
        static constexpr char kReflectionFourCC[4] = { 'R', 'E', 'F', 'L' };
        static constexpr uint32_t kSectionSchemaVersion = 1;

        KITE_API static bool SerializeReflection(const RHIShaderReflection& reflection,
                                        std::vector<uint8_t>& outBytes);
        KITE_API static bool DeserializeReflection(std::span<const uint8_t> bytes,
                                          RHIShaderReflection& outReflection,
                                          std::string* outError = nullptr);

        KITE_API static bool Serialize(const CookedShaderMetadata& meta,
                              std::span<const uint8_t> bytecode,
                              const RHIShaderReflection& reflection,
                              std::vector<uint8_t>& outBytes,
                              std::string* outError = nullptr);

        KITE_API static bool Deserialize(std::span<const uint8_t> bytes,
                                CookedShaderMetadata& outMeta,
                                RHIShaderBytecode& outBytecode,
                                RHIShaderReflection& outReflection,
                                std::string* outError = nullptr);
    };

    std::string NormalizeShaderTextLineEndings(std::string_view text);

} // namespace Kite::RHI
