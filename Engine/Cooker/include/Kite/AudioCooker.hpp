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
#include <Kite/SoundCue.hpp>

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace Kite {

    class AudioCooker {
    public:
        static SHA256Digest ComputeSoundCueProductKey(std::string_view normalizedText,
                                                      const SHA256Digest& profileHash);

        static bool CookSoundCueTextToBinary(std::string_view text,
                                             const SHA256Digest& productKey,
                                             std::vector<uint8_t>& outBytes,
                                             std::string& outError);

        static std::vector<std::string> CollectReferencedClipPaths(const SoundCueAsset& cue);
        static bool IsKnownBuiltinBusName(std::string_view busName) noexcept;
    };

} // namespace Kite
