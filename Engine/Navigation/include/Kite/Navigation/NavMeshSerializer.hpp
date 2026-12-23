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
#include <Kite/Navigation/NavTypes.hpp>

#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace Kite::Navigation {

    class KITE_API NavMeshSerializer {
    public:
        static bool SerializeToKTDC(const NavMeshAssetData& asset,
                                    std::vector<uint8_t>& outBytes,
                                    std::string* outError = nullptr,
                                    const Kite::SHA256Digest* explicitProductKey = nullptr);

        static bool DeserializeFromKTDC(std::span<const uint8_t> bytes,
                                        NavMeshAssetData& outAsset,
                                        std::string* outError = nullptr);

        static bool PeekMetaFromKTDC(std::span<const uint8_t> bytes,
                                     NavMeshMetaV1& outMeta,
                                     std::vector<NavAgentProfile>* outProfiles = nullptr,
                                     std::string* outError = nullptr);
    };

} // namespace Kite::Navigation
