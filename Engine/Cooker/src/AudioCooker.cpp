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

#include <Kite/AudioCooker.hpp>

#include <cctype>
#include <unordered_set>

namespace Kite {
    namespace {

        bool EqNoCase(std::string_view a, std::string_view b) noexcept {
            if (a.size() != b.size()) return false;
            for (size_t i = 0; i < a.size(); ++i) {
                if (std::tolower(static_cast<unsigned char>(a[i])) !=
                    std::tolower(static_cast<unsigned char>(b[i]))) {
                    return false;
                }
            }
            return true;
        }

    } // namespace

    SHA256Digest AudioCooker::ComputeSoundCueProductKey(std::string_view normalizedText,
                                                        const SHA256Digest& profileHash) {
        SHA256Hasher hasher;
        hasher.Update("KiteAudioCooker-SCUE-v1", 23u);
        hasher.Update(profileHash.Bytes.data(), profileHash.Bytes.size());
        hasher.Update(normalizedText.data(), normalizedText.size());
        return hasher.Finalize();
    }

    bool AudioCooker::CookSoundCueTextToBinary(std::string_view text,
                                               const SHA256Digest& productKey,
                                               std::vector<uint8_t>& outBytes,
                                               std::string& outError) {
        outBytes.clear();
        SoundCueAsset cue{};
        if (!SoundCueCodec::ParseText(text, cue, &outError)) {
            return false;
        }
        return SoundCueCodec::SerializeBinary(cue, productKey, outBytes, &outError);
    }

    std::vector<std::string> AudioCooker::CollectReferencedClipPaths(const SoundCueAsset& cue) {
        std::vector<std::string> result;
        std::unordered_set<std::string> seen;
        for (const auto& node : cue.Nodes) {
            if (node.Kind == SoundCueNodeKind::WavePlayer && !node.ClipPath.empty()) {
                if (seen.insert(node.ClipPath).second) {
                    result.push_back(node.ClipPath);
                }
            }
        }
        return result;
    }

    bool AudioCooker::IsKnownBuiltinBusName(std::string_view busName) noexcept {
        return EqNoCase(busName, "Master") ||
               EqNoCase(busName, "SFX") ||
               EqNoCase(busName, "Music") ||
               EqNoCase(busName, "Voice") ||
               EqNoCase(busName, "Ambience");
    }

} // namespace Kite
