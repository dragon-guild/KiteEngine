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
#include <Kite/PoseSearchDatabase.hpp>
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace Kite {

    class PoseSearchCooker {
    public:
        static constexpr uint32_t ProducerSchemaVersion = kPoseSearchSchemaVersion;

        static SHA256Digest ComputePoseSearchProductKey(uint64_t canonicalUUID,
                                                          std::string_view normalizedPath,
                                                          const SHA256Digest& sourceContentHash,
                                                          const SHA256Digest& cookProfileHash);

        static bool CookPoseSearchDatabaseBinary(const std::filesystem::path& dbAssetPath,
                                                 const SHA256Digest& productKey,
                                                 std::vector<uint8_t>& outKtdcBytes,
                                                 std::string& outError);

        static SHA256Digest ComputeNormalizationSetProductKey(uint64_t canonicalUUID,
                                                              std::string_view normalizedPath,
                                                              const SHA256Digest& sourceContentHash,
                                                              const SHA256Digest& cookProfileHash);

        static bool CookPoseSearchNormalizationSetBinary(const std::filesystem::path& normSetAssetPath,
                                                         const SHA256Digest& productKey,
                                                         std::vector<uint8_t>& outKtdcBytes,
                                                         std::string& outError);

        static SHA256Digest ComputeInteractionDatabaseProductKey(uint64_t canonicalUUID,
                                                                 std::string_view normalizedPath,
                                                                 const SHA256Digest& sourceContentHash,
                                                                 const SHA256Digest& cookProfileHash);

        static bool CookPoseSearchInteractionDatabaseBinary(const std::filesystem::path& interactionDbAssetPath,
                                                            const SHA256Digest& productKey,
                                                            std::vector<uint8_t>& outKtdcBytes,
                                                            std::string& outError);
    };

} // namespace Kite
