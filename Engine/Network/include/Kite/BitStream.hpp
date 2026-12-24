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
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace Kite {

    class KITE_API BitWriter {
    public:
        explicit BitWriter(size_t reserveBytes = 128u);

        void Reset();
        void WriteBits(uint64_t value, uint32_t bitCount);
        void WriteBool(bool value);
        void WriteUInt8(uint8_t value);
        void WriteUInt16(uint16_t value);
        void WriteUInt32(uint32_t value);
        void WriteUInt64(uint64_t value);
        void WriteInt32(int32_t value);
        void WriteVarUInt(uint64_t value);
        void WriteVarInt(int64_t value);
        void WriteFloat(float value);
        void WriteDouble(double value);
        void WriteQuantizedFloat(float value, float minVal, float maxVal, uint32_t bitCount);
        void WriteQuantizedVec3(const glm::vec3& value, float minVal, float maxVal, uint32_t bitsPerAxis);
        void WriteLwcPosition(const glm::dvec3& worldPos, const glm::dvec3& origin,
                              float rangeMeters, uint32_t bitsPerAxis = 24u);
        void WriteSmallest3Quat(const glm::quat& q);
        void WriteBytes(const uint8_t* data, size_t byteCount);
        void WriteString(std::string_view text, uint32_t maxBytes = 4096u);
        void AlignToByte();

        size_t GetBitCount() const noexcept { return m_BitPos; }
        size_t GetByteCount() const noexcept { return (m_BitPos + 7u) / 8u; }
        bool HasError() const noexcept { return m_Error; }
        const std::vector<uint8_t>& GetBuffer() const noexcept { return m_Buffer; }
        std::vector<uint8_t> TakeBuffer() noexcept { return std::move(m_Buffer); }

    private:
        std::vector<uint8_t> m_Buffer;
        size_t m_BitPos = 0u;
        bool m_Error = false;
    };

    class KITE_API BitReader {
    public:
        BitReader(const uint8_t* data, size_t byteCount) noexcept;

        uint64_t ReadBits(uint32_t bitCount) noexcept;
        bool ReadBool() noexcept;
        uint8_t ReadUInt8() noexcept;
        uint16_t ReadUInt16() noexcept;
        uint32_t ReadUInt32() noexcept;
        uint64_t ReadUInt64() noexcept;
        int32_t ReadInt32() noexcept;
        uint64_t ReadVarUInt() noexcept;
        int64_t ReadVarInt() noexcept;
        float ReadFloat() noexcept;
        double ReadDouble() noexcept;
        float ReadQuantizedFloat(float minVal, float maxVal, uint32_t bitCount) noexcept;
        glm::vec3 ReadQuantizedVec3(float minVal, float maxVal, uint32_t bitsPerAxis) noexcept;
        glm::dvec3 ReadLwcPosition(const glm::dvec3& origin, float rangeMeters, uint32_t bitsPerAxis = 24u) noexcept;
        glm::quat ReadSmallest3Quat() noexcept;
        bool ReadBytes(uint8_t* outData, size_t byteCount) noexcept;
        bool ReadString(std::string& outText, uint32_t maxBytes = 4096u);
        void AlignToByte() noexcept;

        size_t GetBitPosition() const noexcept { return m_BitPos; }
        size_t GetBitsRemaining() const noexcept { return (m_TotalBits > m_BitPos) ? (m_TotalBits - m_BitPos) : 0u; }
        bool HasError() const noexcept { return m_Error; }

    private:
        const uint8_t* m_Data = nullptr;
        size_t m_TotalBits = 0u;
        size_t m_BitPos = 0u;
        bool m_Error = false;
    };

} // namespace Kite
