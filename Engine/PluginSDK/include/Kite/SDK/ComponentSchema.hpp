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
#include <cstddef>
#include <cstdint>
#include <type_traits>

// Pure C-ABI / POD reflection schema for opt-in plugin components.
// Zero STL, exceptions, RTTI, EnTT, Jolt, or ImGui headers allowed.
namespace Kite::SDK {

enum class PropertyKind : std::uint8_t {
    Bool = 0,
    Int32 = 1,
    Int64 = 2,
    UInt32 = 3,
    UInt64 = 4,
    Float = 5,
    Double = 6,
    Vec2 = 7,
    Vec3 = 8,
    Vec4 = 9,
    QuatWxyz = 10,
    Color3 = 11,
    Color4 = 12,
    Enum = 13,
    Bitmask = 14,
    EntityUUID = 15,
    AssetPath = 16,
    FixedUtf8 = 17
};

namespace PropertyFlagBits {
inline constexpr std::uint32_t None = 0u;
inline constexpr std::uint32_t Serialized = 1u << 0;
inline constexpr std::uint32_t Editable = 1u << 1;
inline constexpr std::uint32_t PrefabOverridable = 1u << 2;
inline constexpr std::uint32_t EntityRef = 1u << 3;
inline constexpr std::uint32_t AssetRef = 1u << 4;
inline constexpr std::uint32_t ReadOnly = 1u << 5;
inline constexpr std::uint32_t AngleDegrees = 1u << 6;
inline constexpr std::uint32_t Normalized = 1u << 7;
inline constexpr std::uint32_t HiddenInInspector = 1u << 8;
inline constexpr std::uint32_t Replicated = 1u << 12;
inline constexpr std::uint32_t Default = Serialized | Editable | PrefabOverridable;
} // namespace PropertyFlagBits

struct EnumEntryPOD {
    const char* Name;
    std::int64_t Value;
};
static_assert(std::is_standard_layout_v<EnumEntryPOD> && std::is_trivially_copyable_v<EnumEntryPOD>);

struct PropertyFieldDescPOD {
    const char* Name;
    const char* DisplayName;
    const char* Category;
    const char* Tooltip;
    const char* AssetKindFilter;
    PropertyKind Kind;
    std::uint8_t Reserved[3];
    std::uint32_t Flags;
    std::uint32_t ByteOffset;
    std::uint32_t ByteSize;
    float MinValue;
    float MaxValue;
    float Step;
    std::uint8_t HasBounds;
    std::uint8_t Reserved2[3];
    const EnumEntryPOD* EnumEntries;
    std::uint32_t EnumEntryCount;
};
static_assert(std::is_standard_layout_v<PropertyFieldDescPOD> && std::is_trivially_copyable_v<PropertyFieldDescPOD>);

struct ComponentSchemaDescPOD {
    std::uint32_t StructSize;
    std::uint32_t Version;
    std::uint32_t ComponentByteSize;
    std::uint32_t FieldCount;
    const PropertyFieldDescPOD* Fields;
};
static_assert(std::is_standard_layout_v<ComponentSchemaDescPOD> && std::is_trivially_copyable_v<ComponentSchemaDescPOD>);

inline constexpr std::uint32_t ExpectedPropertyAlignment(PropertyKind kind, std::uint32_t byteSize) noexcept {
    switch (kind) {
        case PropertyKind::Bool:
        case PropertyKind::AssetPath:
        case PropertyKind::FixedUtf8:
            return 1u;
        case PropertyKind::Int32:
        case PropertyKind::UInt32:
        case PropertyKind::Float:
        case PropertyKind::Vec2:
        case PropertyKind::Vec3:
        case PropertyKind::Vec4:
        case PropertyKind::QuatWxyz:
        case PropertyKind::Color3:
        case PropertyKind::Color4:
            return 4u;
        case PropertyKind::Int64:
        case PropertyKind::UInt64:
        case PropertyKind::Double:
        case PropertyKind::EntityUUID:
            return 8u;
        case PropertyKind::Enum:
        case PropertyKind::Bitmask:
            if (byteSize == 1u || byteSize == 2u || byteSize == 4u || byteSize == 8u) return byteSize;
            return 0u;
    }
    return 0u;
}

inline constexpr bool ValidatePropertyFieldLayout(PropertyKind kind, std::uint32_t byteOffset,
                                                  std::uint32_t byteSize, std::uint32_t componentByteSize) noexcept {
    if (byteSize == 0u || byteOffset > componentByteSize || byteSize > (componentByteSize - byteOffset)) {
        return false;
    }
    switch (kind) {
        case PropertyKind::Bool:       if (byteSize != 1u) return false; break;
        case PropertyKind::Int32:
        case PropertyKind::UInt32:
        case PropertyKind::Float:      if (byteSize != 4u) return false; break;
        case PropertyKind::Int64:
        case PropertyKind::UInt64:
        case PropertyKind::Double:
        case PropertyKind::EntityUUID: if (byteSize != 8u) return false; break;
        case PropertyKind::Vec2:       if (byteSize != 8u) return false; break;
        case PropertyKind::Vec3:
        case PropertyKind::Color3:     if (byteSize != 12u) return false; break;
        case PropertyKind::Vec4:
        case PropertyKind::QuatWxyz:
        case PropertyKind::Color4:     if (byteSize != 16u) return false; break;
        case PropertyKind::Enum:
        case PropertyKind::Bitmask:
            if (byteSize != 1u && byteSize != 2u && byteSize != 4u && byteSize != 8u) return false;
            break;
        case PropertyKind::AssetPath:
        case PropertyKind::FixedUtf8:
            if (byteSize < 2u || byteSize > 1024u) return false;
            break;
        default:
            return false;
    }
    const std::uint32_t align = ExpectedPropertyAlignment(kind, byteSize);
    return align != 0u && (byteOffset % align) == 0u;
}

inline constexpr bool ValidateComponentSchemaLayout(const ComponentSchemaDescPOD* schema) noexcept {
    if (!schema || schema->StructSize < sizeof(ComponentSchemaDescPOD) || schema->ComponentByteSize == 0u) {
        return false;
    }
    if (schema->FieldCount > 0u && !schema->Fields) {
        return false;
    }
    for (std::uint32_t i = 0u; i < schema->FieldCount; ++i) {
        const PropertyFieldDescPOD& a = schema->Fields[i];
        if (!a.Name || a.Name[0] == '\0') return false;
        if (!ValidatePropertyFieldLayout(a.Kind, a.ByteOffset, a.ByteSize, schema->ComponentByteSize)) {
            return false;
        }
        if (a.EnumEntryCount > 0u && !a.EnumEntries) return false;
        const std::uint32_t aEnd = a.ByteOffset + a.ByteSize;
        for (std::uint32_t j = i + 1u; j < schema->FieldCount; ++j) {
            const PropertyFieldDescPOD& b = schema->Fields[j];
            const std::uint32_t bEnd = b.ByteOffset + b.ByteSize;
            const bool overlap = (a.ByteOffset < bEnd) && (b.ByteOffset < aEnd);
            if (overlap) return false;
        }
    }
    return true;
}

} // namespace Kite::SDK

#define KITE_SDK_FIELD(StructType, Member, NameLiteral, KindValue, FlagsValue) \
    ::Kite::SDK::PropertyFieldDescPOD{ \
        NameLiteral, NameLiteral, "", "", "", (KindValue), {0u, 0u, 0u}, (FlagsValue), \
        static_cast<std::uint32_t>(offsetof(StructType, Member)), \
        static_cast<std::uint32_t>(sizeof(static_cast<const StructType*>(nullptr)->Member)), \
        0.0f, 0.0f, 0.1f, 0u, {0u, 0u, 0u}, nullptr, 0u \
    }

#define KITE_SDK_FIELD_EX(StructType, Member, NameLiteral, DisplayLiteral, CategoryLiteral, KindValue, FlagsValue, MinV, MaxV, StepV, HasBoundsV) \
    ::Kite::SDK::PropertyFieldDescPOD{ \
        NameLiteral, DisplayLiteral, CategoryLiteral, "", "", (KindValue), {0u, 0u, 0u}, (FlagsValue), \
        static_cast<std::uint32_t>(offsetof(StructType, Member)), \
        static_cast<std::uint32_t>(sizeof(static_cast<const StructType*>(nullptr)->Member)), \
        (MinV), (MaxV), (StepV), (HasBoundsV ? 1u : 0u), {0u, 0u, 0u}, nullptr, 0u \
    }
