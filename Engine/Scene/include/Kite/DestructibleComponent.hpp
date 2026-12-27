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

#include <cstdint>
#include <string>
#include <vector>

namespace Kite {

    struct DestructibleComponent {
        std::string DestructibleAssetPath;
        float DamageScale = 1.0f;
        float ThresholdL0 = 25.0f; // Intact -> fractured swap threshold
        float ThresholdL1 = 45.0f; // Macro cluster -> L2 debris sub-fracture threshold
        float ThresholdL2 = 15.0f; // Chunk shatter / destroy threshold
        float ImpulseToDamageScale = 0.05f;
        bool SpawnDebrisFX = true;
        bool EnableSecondarySubFracture = true;
        float DebrisLifetimeSec = 12.0f;
        float FadeOutSec = 2.0f;

        // Runtime state (not authored directly; reset on Stop / ResetDestructible)
        bool IsFractured = false;
        float RuntimeIntactRatio = 1.0f;
        std::vector<uint64_t> DestroyedChunkBits; // 1 bit per chunk for compact M63 sync (16 B = 128 chunks)

        bool IsChunkDestroyed(uint32_t chunkIdx) const noexcept {
            const size_t word = chunkIdx >> 6u;
            if (word >= DestroyedChunkBits.size()) return false;
            return ((DestroyedChunkBits[word] >> (chunkIdx & 63u)) & 1ull) != 0ull;
        }

        void MarkChunkDestroyed(uint32_t chunkIdx, bool destroyed = true) {
            const size_t word = chunkIdx >> 6u;
            if (word >= DestroyedChunkBits.size()) {
                if (!destroyed) return;
                DestroyedChunkBits.resize(word + 1u, 0ull);
            }
            const uint64_t mask = 1ull << (chunkIdx & 63u);
            if (destroyed) DestroyedChunkBits[word] |= mask;
            else DestroyedChunkBits[word] &= ~mask;
        }

        void ClearDestroyedBits() noexcept {
            for (auto& w : DestroyedChunkBits) w = 0ull;
        }

        std::vector<uint8_t> SerializeDestroyedMask() const {
            std::vector<uint8_t> out(DestroyedChunkBits.size() * sizeof(uint64_t), 0u);
            for (size_t i = 0; i < DestroyedChunkBits.size(); ++i) {
                const uint64_t w = DestroyedChunkBits[i];
                for (size_t b = 0; b < 8u; ++b) {
                    out[i * 8u + b] = static_cast<uint8_t>((w >> (b * 8u)) & 0xFFu);
                }
            }
            return out;
        }

        void ApplyDestroyedMask(const uint8_t* bytes, size_t size) {
            const size_t words = (size + 7u) / 8u;
            DestroyedChunkBits.assign(words, 0ull);
            for (size_t i = 0; i < size; ++i) {
                DestroyedChunkBits[i >> 3u] |= (static_cast<uint64_t>(bytes[i]) << ((i & 7u) * 8u));
            }
        }
    };

} // namespace Kite
