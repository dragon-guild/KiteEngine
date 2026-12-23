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

#include <Kite/AnimationDefinition.hpp>
#include <Kite/CryptoHash.hpp>
#include <Kite/QuantizedAnimationClip.hpp>
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace Kite {

    class AnimationClipCooker {
    public:
        static constexpr uint32_t ProducerSchemaVersion = kQuantizedClipSchemaVersion;

        static SHA256Digest ComputeAnimationClipProductKey(uint64_t canonicalUUID,
                                                             std::string_view normalizedPath,
                                                             const SHA256Digest& sourceContentHash,
                                                             const SHA256Digest& cookProfileHash);

        static bool CookAnimationClipBinary(const std::filesystem::path& clipAssetPath,
                                            const SHA256Digest& productKey,
                                            std::vector<uint8_t>& outKtdcBytes,
                                            std::string& outError,
                                            QuantizedClipCompressionStats* outStats = nullptr);

        static bool CookAnimationClipFromDefinition(const AnimationClipDefinition& def,
                                                    const SHA256Digest& productKey,
                                                    std::vector<uint8_t>& outKtdcBytes,
                                                    std::string& outError,
                                                    QuantizedClipCompressionStats* outStats = nullptr);
    };

} // namespace Kite
