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

#include <array>
#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>

namespace Kite {

    struct SHA256Digest {
        std::array<uint8_t, 32> Bytes{};

        bool operator==(const SHA256Digest&) const = default;
        KITE_API bool IsZero() const;
        KITE_API std::string ToHex() const;
        KITE_API static bool FromHex(std::string_view hex, SHA256Digest& out);
    };

    class SHA256Hasher {
    public:
        SHA256Hasher() { Reset(); }

        KITE_API void Reset();
        KITE_API void Update(const void* data, size_t size);
        KITE_API void Update(std::string_view text);
        KITE_API void UpdateLengthFramed(std::string_view text);
        KITE_API void UpdateU32(uint32_t value);
        KITE_API void UpdateU64(uint64_t value);
        KITE_API SHA256Digest Finalize();

        KITE_API static SHA256Digest Compute(const void* data, size_t size);
        KITE_API static SHA256Digest Compute(std::span<const uint8_t> bytes);
        KITE_API static SHA256Digest ComputeString(std::string_view text);
        KITE_API static SHA256Digest ComputeFile(const std::filesystem::path& path, bool* outOk = nullptr);

    private:
        KITE_API void Transform(const uint8_t block[64]);

        uint32_t m_State[8]{};
        uint64_t m_BitCount = 0;
        std::array<uint8_t, 64> m_Buffer{};
        size_t m_BufferLen = 0;
    };

    KITE_API uint32_t ComputeCRC32(const void* data, size_t size, uint32_t seed = 0);

} // namespace Kite
