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

#include <Kite/BitStream.hpp>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace Kite {
    namespace {

        constexpr size_t kMaxPacketBufferBytes = 1024u * 1024u; // 1 MiB safety cap
        constexpr float kInvSqrt2 = 0.70710678118654752440f;

        uint64_t ZigZagEncode(int64_t v) noexcept {
            return (static_cast<uint64_t>(v) << 1u) ^ static_cast<uint64_t>(v >> 63);
        }

        int64_t ZigZagDecode(uint64_t u) noexcept {
            return static_cast<int64_t>((u >> 1u) ^ (~(u & 1u) + 1u));
        }

    } // namespace

    BitWriter::BitWriter(size_t reserveBytes) {
        m_Buffer.reserve(std::min(reserveBytes, kMaxPacketBufferBytes));
    }

    void BitWriter::Reset() {
        m_Buffer.clear();
        m_BitPos = 0u;
        m_Error = false;
    }

    void BitWriter::WriteBits(uint64_t value, uint32_t bitCount) {
        if (m_Error || bitCount == 0u) return;
        if (bitCount > 64u) {
            m_Error = true;
            return;
        }
        const size_t newByteCount = (m_BitPos + bitCount + 7u) / 8u;
        if (newByteCount > kMaxPacketBufferBytes) {
            m_Error = true;
            return;
        }
        if (newByteCount > m_Buffer.size()) {
            m_Buffer.resize(newByteCount, 0u);
        }
        uint32_t remaining = bitCount;
        uint32_t shift = 0u;
        while (remaining > 0u) {
            const size_t byteIdx = m_BitPos / 8u;
            const uint32_t bitOff = static_cast<uint32_t>(m_BitPos % 8u);
            const uint32_t take = std::min(remaining, 8u - bitOff);
            const uint8_t mask = static_cast<uint8_t>((1u << take) - 1u);
            const uint8_t bits = static_cast<uint8_t>((value >> shift) & mask);
            m_Buffer[byteIdx] |= static_cast<uint8_t>(bits << bitOff);
            m_BitPos += take;
            shift += take;
            remaining -= take;
        }
    }

    void BitWriter::WriteBool(bool value) { WriteBits(value ? 1u : 0u, 1u); }
    void BitWriter::WriteUInt8(uint8_t value) { WriteBits(value, 8u); }
    void BitWriter::WriteUInt16(uint16_t value) { WriteBits(value, 16u); }
    void BitWriter::WriteUInt32(uint32_t value) { WriteBits(value, 32u); }
    void BitWriter::WriteUInt64(uint64_t value) { WriteBits(value, 64u); }
    void BitWriter::WriteInt32(int32_t value) { WriteBits(static_cast<uint32_t>(value), 32u); }

    void BitWriter::WriteVarUInt(uint64_t value) {
        do {
            uint8_t chunk = static_cast<uint8_t>(value & 0x7Fu);
            value >>= 7u;
            if (value != 0u) chunk |= 0x80u;
            WriteUInt8(chunk);
        } while (value != 0u && !m_Error);
    }

    void BitWriter::WriteVarInt(int64_t value) {
        WriteVarUInt(ZigZagEncode(value));
    }

    void BitWriter::WriteFloat(float value) {
        uint32_t bits = 0u;
        std::memcpy(&bits, &value, sizeof(bits));
        WriteUInt32(bits);
    }

    void BitWriter::WriteDouble(double value) {
        uint64_t bits = 0u;
        std::memcpy(&bits, &value, sizeof(bits));
        WriteUInt64(bits);
    }

    void BitWriter::WriteQuantizedFloat(float value, float minVal, float maxVal, uint32_t bitCount) {
        if (bitCount == 0u || bitCount > 32u || !std::isfinite(minVal) || !std::isfinite(maxVal) || maxVal <= minVal) {
            m_Error = true;
            return;
        }
        const float safeVal = std::isfinite(value) ? std::clamp(value, minVal, maxVal) : minVal;
        const double maxQ = static_cast<double>((bitCount == 32u) ? 0xFFFFFFFFull : ((1ull << bitCount) - 1ull));
        const double t = (static_cast<double>(safeVal) - static_cast<double>(minVal)) /
                         (static_cast<double>(maxVal) - static_cast<double>(minVal));
        const uint64_t q = static_cast<uint64_t>(std::llround(std::clamp(t, 0.0, 1.0) * maxQ));
        WriteBits(q, bitCount);
    }

    void BitWriter::WriteQuantizedVec3(const glm::vec3& value, float minVal, float maxVal, uint32_t bitsPerAxis) {
        WriteQuantizedFloat(value.x, minVal, maxVal, bitsPerAxis);
        WriteQuantizedFloat(value.y, minVal, maxVal, bitsPerAxis);
        WriteQuantizedFloat(value.z, minVal, maxVal, bitsPerAxis);
    }

    void BitWriter::WriteLwcPosition(const glm::dvec3& worldPos, const glm::dvec3& origin,
                                     float rangeMeters, uint32_t bitsPerAxis) {
        const glm::dvec3 rel = worldPos - origin;
        const float r = std::max(rangeMeters, 1.0f);
        WriteQuantizedFloat(static_cast<float>(rel.x), -r, r, bitsPerAxis);
        WriteQuantizedFloat(static_cast<float>(rel.y), -r, r, bitsPerAxis);
        WriteQuantizedFloat(static_cast<float>(rel.z), -r, r, bitsPerAxis);
    }

    void BitWriter::WriteSmallest3Quat(const glm::quat& qIn) {
        const float lenSq = qIn.x * qIn.x + qIn.y * qIn.y + qIn.z * qIn.z + qIn.w * qIn.w;
        glm::quat q = (std::isfinite(lenSq) && lenSq > 1e-12f)
            ? (qIn * (1.0f / std::sqrt(lenSq)))
            : glm::quat(1.0f, 0.0f, 0.0f, 0.0f);

        const float comp[4]{ q.w, q.x, q.y, q.z };
        uint32_t largest = 0u;
        float absMax = std::fabs(comp[0]);
        for (uint32_t i = 1u; i < 4u; ++i) {
            const float a = std::fabs(comp[i]);
            if (a > absMax) {
                absMax = a;
                largest = i;
            }
        }
        const float sign = (comp[largest] < 0.0f) ? -1.0f : 1.0f;
        WriteBits(largest, 2u);
        for (uint32_t i = 0u; i < 4u; ++i) {
            if (i == largest) continue;
            WriteQuantizedFloat(comp[i] * sign, -kInvSqrt2, kInvSqrt2, 15u);
        }
        WriteBits(0u, 1u); // Pad to exact 48 bits (6 bytes).
    }

    void BitWriter::WriteBytes(const uint8_t* data, size_t byteCount) {
        if (byteCount == 0u) return;
        if (!data || m_Error) {
            m_Error = true;
            return;
        }
        AlignToByte();
        const size_t start = m_BitPos / 8u;
        if (start + byteCount > kMaxPacketBufferBytes) {
            m_Error = true;
            return;
        }
        m_Buffer.resize(start + byteCount, 0u);
        std::memcpy(m_Buffer.data() + start, data, byteCount);
        m_BitPos = (start + byteCount) * 8u;
    }

    void BitWriter::WriteString(std::string_view text, uint32_t maxBytes) {
        if (text.size() > maxBytes) {
            m_Error = true;
            return;
        }
        WriteVarUInt(text.size());
        if (!text.empty()) {
            WriteBytes(reinterpret_cast<const uint8_t*>(text.data()), text.size());
        }
    }

    void BitWriter::AlignToByte() {
        const size_t rem = m_BitPos % 8u;
        if (rem != 0u) m_BitPos += (8u - rem);
    }

    BitReader::BitReader(const uint8_t* data, size_t byteCount) noexcept
        : m_Data(data), m_TotalBits(byteCount * 8u) {
        if (byteCount > 0u && !data) {
            m_Error = true;
            m_TotalBits = 0u;
        }
    }

    uint64_t BitReader::ReadBits(uint32_t bitCount) noexcept {
        if (m_Error || bitCount == 0u) return 0u;
        if (bitCount > 64u || m_BitPos + bitCount > m_TotalBits) {
            m_Error = true;
            return 0u;
        }
        uint64_t result = 0u;
        uint32_t remaining = bitCount;
        uint32_t shift = 0u;
        while (remaining > 0u) {
            const size_t byteIdx = m_BitPos / 8u;
            const uint32_t bitOff = static_cast<uint32_t>(m_BitPos % 8u);
            const uint32_t take = std::min(remaining, 8u - bitOff);
            const uint8_t mask = static_cast<uint8_t>((1u << take) - 1u);
            const uint64_t bits = static_cast<uint64_t>((m_Data[byteIdx] >> bitOff) & mask);
            result |= (bits << shift);
            m_BitPos += take;
            shift += take;
            remaining -= take;
        }
        return result;
    }

    bool BitReader::ReadBool() noexcept { return ReadBits(1u) != 0u; }
    uint8_t BitReader::ReadUInt8() noexcept { return static_cast<uint8_t>(ReadBits(8u)); }
    uint16_t BitReader::ReadUInt16() noexcept { return static_cast<uint16_t>(ReadBits(16u)); }
    uint32_t BitReader::ReadUInt32() noexcept { return static_cast<uint32_t>(ReadBits(32u)); }
    uint64_t BitReader::ReadUInt64() noexcept { return ReadBits(64u); }
    int32_t BitReader::ReadInt32() noexcept { return static_cast<int32_t>(ReadUInt32()); }

    uint64_t BitReader::ReadVarUInt() noexcept {
        uint64_t value = 0u;
        uint32_t shift = 0u;
        for (int i = 0; i < 10; ++i) {
            const uint8_t b = ReadUInt8();
            if (m_Error) return 0u;
            value |= static_cast<uint64_t>(b & 0x7Fu) << shift;
            if ((b & 0x80u) == 0u) return value;
            shift += 7u;
        }
        m_Error = true;
        return 0u;
    }

    int64_t BitReader::ReadVarInt() noexcept {
        return ZigZagDecode(ReadVarUInt());
    }

    float BitReader::ReadFloat() noexcept {
        const uint32_t bits = ReadUInt32();
        float val = 0.0f;
        std::memcpy(&val, &bits, sizeof(val));
        return val;
    }

    double BitReader::ReadDouble() noexcept {
        const uint64_t bits = ReadUInt64();
        double val = 0.0;
        std::memcpy(&val, &bits, sizeof(val));
        return val;
    }

    float BitReader::ReadQuantizedFloat(float minVal, float maxVal, uint32_t bitCount) noexcept {
        if (bitCount == 0u || bitCount > 32u || !std::isfinite(minVal) || !std::isfinite(maxVal) || maxVal <= minVal) {
            m_Error = true;
            return minVal;
        }
        const uint64_t q = ReadBits(bitCount);
        if (m_Error) return minVal;
        const double maxQ = static_cast<double>((bitCount == 32u) ? 0xFFFFFFFFull : ((1ull << bitCount) - 1ull));
        const double t = static_cast<double>(q) / maxQ;
        return static_cast<float>(static_cast<double>(minVal) + t * (static_cast<double>(maxVal) - static_cast<double>(minVal)));
    }

    glm::vec3 BitReader::ReadQuantizedVec3(float minVal, float maxVal, uint32_t bitsPerAxis) noexcept {
        glm::vec3 out{};
        out.x = ReadQuantizedFloat(minVal, maxVal, bitsPerAxis);
        out.y = ReadQuantizedFloat(minVal, maxVal, bitsPerAxis);
        out.z = ReadQuantizedFloat(minVal, maxVal, bitsPerAxis);
        return out;
    }

    glm::dvec3 BitReader::ReadLwcPosition(const glm::dvec3& origin, float rangeMeters, uint32_t bitsPerAxis) noexcept {
        const float r = std::max(rangeMeters, 1.0f);
        const double x = static_cast<double>(ReadQuantizedFloat(-r, r, bitsPerAxis));
        const double y = static_cast<double>(ReadQuantizedFloat(-r, r, bitsPerAxis));
        const double z = static_cast<double>(ReadQuantizedFloat(-r, r, bitsPerAxis));
        return origin + glm::dvec3(x, y, z);
    }

    glm::quat BitReader::ReadSmallest3Quat() noexcept {
        const uint32_t largest = static_cast<uint32_t>(ReadBits(2u));
        float comp[4]{};
        float sumSq = 0.0f;
        for (uint32_t i = 0u; i < 4u; ++i) {
            if (i == largest) continue;
            const float v = ReadQuantizedFloat(-kInvSqrt2, kInvSqrt2, 15u);
            comp[i] = v;
            sumSq += v * v;
        }
        (void)ReadBits(1u); // Pad bit.
        if (m_Error) return glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
        comp[largest] = std::sqrt(std::max(0.0f, 1.0f - sumSq));
        return glm::quat(comp[0], comp[1], comp[2], comp[3]);
    }

    bool BitReader::ReadBytes(uint8_t* outData, size_t byteCount) noexcept {
        if (byteCount == 0u) return !m_Error;
        AlignToByte();
        const size_t start = m_BitPos / 8u;
        const size_t totalBytes = m_TotalBits / 8u;
        if (!outData || m_Error || start + byteCount > totalBytes) {
            m_Error = true;
            return false;
        }
        std::memcpy(outData, m_Data + start, byteCount);
        m_BitPos = (start + byteCount) * 8u;
        return true;
    }

    bool BitReader::ReadString(std::string& outText, uint32_t maxBytes) {
        outText.clear();
        const uint64_t len = ReadVarUInt();
        if (m_Error || len > maxBytes) {
            m_Error = true;
            return false;
        }
        if (len == 0u) return true;
        outText.resize(static_cast<size_t>(len));
        if (!ReadBytes(reinterpret_cast<uint8_t*>(outText.data()), static_cast<size_t>(len))) {
            outText.clear();
            return false;
        }
        return true;
    }

    void BitReader::AlignToByte() noexcept {
        const size_t rem = m_BitPos % 8u;
        if (rem != 0u) m_BitPos = std::min(m_TotalBits, m_BitPos + (8u - rem));
    }

} // namespace Kite
