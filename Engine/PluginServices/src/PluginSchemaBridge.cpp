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

#include "PluginServicesInternal.hpp"
#include <Kite/ComponentCodec.hpp>
#include <Kite/PropertyReflection.hpp>
#include <Kite/ReflectedComponentCodec.hpp>
#include <Kite/SceneComponentCodec.hpp>

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cmath>
#include <cstring>
#include <iomanip>
#include <limits>
#include <sstream>

namespace Kite::PluginServicesDetail {
namespace {

std::string FormatPluginCategory(std::string_view typeId) {
    const std::size_t slash = typeId.find('/');
    if (slash == std::string_view::npos || slash == 0u) return "Plugins";
    std::string_view ns = typeId.substr(0u, slash);
    if (ns.size() >= 5u &&
        std::tolower(static_cast<unsigned char>(ns[0])) == 'k' &&
        std::tolower(static_cast<unsigned char>(ns[1])) == 'i' &&
        std::tolower(static_cast<unsigned char>(ns[2])) == 't' &&
        std::tolower(static_cast<unsigned char>(ns[3])) == 'e' &&
        ns[4] == '.') {
        ns.remove_prefix(5u);
    }
    std::string out;
    out.reserve(ns.size());
    bool startOfWord = true;
    for (char ch : ns) {
        const unsigned char uch = static_cast<unsigned char>(ch);
        if (ch == '.' || ch == '_' || ch == '-' || std::isspace(uch)) {
            if (!out.empty() && out.back() != ' ') out.push_back(' ');
            startOfWord = true;
            continue;
        }
        out.push_back(startOfWord ? static_cast<char>(std::toupper(uch)) : static_cast<char>(std::tolower(uch)));
        startOfWord = false;
    }
    while (!out.empty() && out.back() == ' ') out.pop_back();
    return out.empty() ? "Plugins" : out;
}

std::string FormatComponentDisplayName(std::string_view typeId) {
    const std::size_t slash = typeId.find('/');
    const std::string_view raw = (slash != std::string_view::npos && slash + 1u < typeId.size())
        ? typeId.substr(slash + 1u)
        : typeId;
    if (raw.empty()) return std::string(typeId);
    std::string out;
    out.reserve(raw.size() + 8u);
    bool startOfWord = true;
    for (std::size_t i = 0u; i < raw.size(); ++i) {
        const char ch = raw[i];
        const unsigned char uch = static_cast<unsigned char>(ch);
        if (ch == '_' || ch == '-' || ch == '.' || std::isspace(uch)) {
            if (!out.empty() && out.back() != ' ') out.push_back(' ');
            startOfWord = true;
            continue;
        }
        if (!startOfWord && !out.empty() && out.back() != ' ' && std::isupper(uch)) {
            const unsigned char prev = static_cast<unsigned char>(raw[i - 1u]);
            const bool nextIsLower = (i + 1u < raw.size()) &&
                                     std::islower(static_cast<unsigned char>(raw[i + 1u]));
            if (std::islower(prev) || std::isdigit(prev) || (std::isupper(prev) && nextIsLower)) {
                out.push_back(' ');
                startOfWord = true;
            }
        }
        out.push_back((startOfWord && std::isalpha(uch)) ? static_cast<char>(std::toupper(uch)) : ch);
        startOfWord = false;
    }
    while (!out.empty() && out.back() == ' ') out.pop_back();
    return out.empty() ? std::string(typeId) : out;
}

std::uint64_t ReadUnsignedBytes(const void* ptr, std::uint32_t size) noexcept {
    switch (size) {
        case 1u: return *static_cast<const std::uint8_t*>(ptr);
        case 2u: return *static_cast<const std::uint16_t*>(ptr);
        case 4u: return *static_cast<const std::uint32_t*>(ptr);
        case 8u: return *static_cast<const std::uint64_t*>(ptr);
        default: return 0u;
    }
}

void WriteUnsignedBytes(void* ptr, std::uint32_t size, std::uint64_t value) noexcept {
    switch (size) {
        case 1u: *static_cast<std::uint8_t*>(ptr) = static_cast<std::uint8_t>(value); break;
        case 2u: *static_cast<std::uint16_t*>(ptr) = static_cast<std::uint16_t>(value); break;
        case 4u: *static_cast<std::uint32_t*>(ptr) = static_cast<std::uint32_t>(value); break;
        case 8u: *static_cast<std::uint64_t*>(ptr) = value; break;
        default: break;
    }
}

void WriteFixedString(void* ptr, std::uint32_t byteSize, std::string_view value) noexcept {
    if (!ptr || byteSize == 0u) return;
    std::memset(ptr, 0, byteSize);
    const std::size_t copyLen = std::min<std::size_t>(value.size(), static_cast<std::size_t>(byteSize - 1u));
    if (copyLen > 0u) std::memcpy(ptr, value.data(), copyLen);
}

std::string ReadFixedString(const void* ptr, std::uint32_t byteSize) {
    if (!ptr || byteSize == 0u) return {};
    const char* s = static_cast<const char*>(ptr);
    return std::string(s, strnlen(s, byteSize));
}

std::string TrimLocal(std::string_view sv) {
    std::size_t a = 0u;
    while (a < sv.size() && std::isspace(static_cast<unsigned char>(sv[a]))) ++a;
    std::size_t b = sv.size();
    while (b > a && std::isspace(static_cast<unsigned char>(sv[b - 1u]))) --b;
    return std::string(sv.substr(a, b - a));
}

bool ParseBoolLocal(std::string_view raw, bool& out) noexcept {
    if (raw == "true" || raw == "True" || raw == "TRUE" || raw == "1") { out = true; return true; }
    if (raw == "false" || raw == "False" || raw == "FALSE" || raw == "0") { out = false; return true; }
    return false;
}

bool ParseFloatListLocal(std::string_view raw, float* out, std::size_t count) {
    std::string text = TrimLocal(raw);
    if (text.size() >= 2u && text.front() == '[' && text.back() == ']') {
        text = text.substr(1u, text.size() - 2u);
    }
    std::replace(text.begin(), text.end(), ',', ' ');
    std::istringstream iss(text);
    for (std::size_t i = 0u; i < count; ++i) {
        if (!(iss >> out[i]) || !std::isfinite(out[i])) return false;
    }
    iss >> std::ws;
    return iss.eof();
}

std::string EscapeQuotedLocal(std::string_view value) {
    std::string out;
    out.reserve(value.size() + 2u);
    out.push_back('"');
    for (char c : value) {
        switch (c) {
            case '\\': out += "\\\\"; break;
            case '"':  out += "\\\""; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default: out.push_back(c); break;
        }
    }
    out.push_back('"');
    return out;
}

PropertyFlags ConvertSchemaFlags(std::uint32_t sdkFlags, SDK::PropertyKind kind) noexcept {
    PropertyFlags out = PropertyFlags::None;
    if (sdkFlags & SDK::PropertyFlagBits::Serialized)        out |= PropertyFlags::Serialized;
    if (sdkFlags & SDK::PropertyFlagBits::Editable)          out |= PropertyFlags::Editable;
    if (sdkFlags & SDK::PropertyFlagBits::PrefabOverridable) out |= PropertyFlags::PrefabOverridable;
    if (sdkFlags & SDK::PropertyFlagBits::EntityRef)         out |= PropertyFlags::EntityRef;
    if (sdkFlags & SDK::PropertyFlagBits::AssetRef)          out |= PropertyFlags::AssetRef;
    if (sdkFlags & SDK::PropertyFlagBits::ReadOnly)          out |= PropertyFlags::ReadOnly;
    if (sdkFlags & SDK::PropertyFlagBits::AngleDegrees)      out |= PropertyFlags::AngleDegrees;
    if (sdkFlags & SDK::PropertyFlagBits::Normalized)        out |= PropertyFlags::Normalized;
    if (sdkFlags & SDK::PropertyFlagBits::HiddenInInspector) out |= PropertyFlags::HiddenInInspector;
    if (sdkFlags & SDK::PropertyFlagBits::Replicated)        out |= PropertyFlags::Replicated;
    if (kind == SDK::PropertyKind::EntityUUID)               out |= PropertyFlags::EntityRef;
    if (kind == SDK::PropertyKind::AssetPath)                out |= PropertyFlags::AssetRef;
    if (kind == SDK::PropertyKind::AssetPath || kind == SDK::PropertyKind::FixedUtf8) {
        out |= PropertyFlags::QuotedYaml;
    }
    return out;
}

bool MapPropertyKind(SDK::PropertyKind kind, PropertyType& outType, PropertyStorageKind& outStorage) noexcept {
    outStorage = PropertyStorageKind::Native;
    switch (kind) {
        case SDK::PropertyKind::Bool:       outType = PropertyType::Bool; return true;
        case SDK::PropertyKind::Int32:      outType = PropertyType::Int32; return true;
        case SDK::PropertyKind::Int64:      outType = PropertyType::Int64; return true;
        case SDK::PropertyKind::UInt32:     outType = PropertyType::UInt32; return true;
        case SDK::PropertyKind::UInt64:     outType = PropertyType::UInt64; return true;
        case SDK::PropertyKind::Float:      outType = PropertyType::Float; return true;
        case SDK::PropertyKind::Double:     outType = PropertyType::Double; return true;
        case SDK::PropertyKind::Vec2:       outType = PropertyType::Vec2; return true;
        case SDK::PropertyKind::Vec3:       outType = PropertyType::Vec3; return true;
        case SDK::PropertyKind::Vec4:       outType = PropertyType::Vec4; return true;
        case SDK::PropertyKind::QuatWxyz:
            outType = PropertyType::Quat;
            outStorage = PropertyStorageKind::QuatWxyzFloat4;
            return true;
        case SDK::PropertyKind::Color3:     outType = PropertyType::Color3; return true;
        case SDK::PropertyKind::Color4:     outType = PropertyType::Color4; return true;
        case SDK::PropertyKind::Enum:       outType = PropertyType::Enum; return true;
        case SDK::PropertyKind::Bitmask:    outType = PropertyType::Bitmask; return true;
        case SDK::PropertyKind::EntityUUID: outType = PropertyType::EntityUUID; return true;
        case SDK::PropertyKind::AssetPath:
        case SDK::PropertyKind::FixedUtf8:
            outType = PropertyType::String;
            outStorage = PropertyStorageKind::FixedCharBuffer;
            return true;
    }
    return false;
}

PluginScene* ResolvePluginSceneFromRegistry(const entt::registry& registry) noexcept {
    const auto* sdPtr = registry.ctx().find<SceneData*>();
    if (!sdPtr || !*sdPtr) return nullptr;
    return FastPluginScene(*sdPtr);
}

bool IsTypeLive(const std::weak_ptr<PluginServiceSession::State>& weakState,
                const std::weak_ptr<NativeType>& weakType,
                std::shared_ptr<PluginServiceSession::State>& outState,
                std::shared_ptr<NativeType>& outType) noexcept {
    outState = weakState.lock();
    outType = weakType.lock();
    return outState && outType && outType->Active && outState->Access(outType->Owner);
}

std::shared_ptr<TypeDescriptor> BuildDescriptor(const std::shared_ptr<PluginServiceSession::State>& state,
                                                const std::shared_ptr<NativeType>& type) {
    auto desc = std::make_shared<TypeDescriptor>();
    desc->TypeName = type->Id;
    desc->DisplayName = FormatComponentDisplayName(type->Id);
    desc->Category = FormatPluginCategory(type->Id);
    desc->Tier = type->Hooks.PostDeserializeValidate ? ReflectionTier::HookedReflected : ReflectionTier::PureReflected;
    desc->CanRemove = true;
    desc->CanReset = true;
    desc->CanAddInInspector = true;

    const auto& schema = *type->StoredSchema;
    desc->Properties.reserve(schema.Fields.size());
    for (const auto& f : schema.Fields) {
        PropertyType pType = PropertyType::Bool;
        PropertyStorageKind storage = PropertyStorageKind::Native;
        if (!MapPropertyKind(f.Kind, pType, storage)) continue;
        PropertyMeta meta;
        meta.Name = f.Name;
        meta.DisplayName = f.DisplayName.empty() ? f.Name : f.DisplayName;
        meta.Category = f.Category;
        meta.Tooltip = f.Tooltip;
        meta.AssetKindFilter = f.AssetKindFilter;
        meta.Type = pType;
        meta.Storage = storage;
        meta.Flags = ConvertSchemaFlags(f.Flags, f.Kind);
        meta.Replicated = (f.Flags & SDK::PropertyFlagBits::Replicated) != 0u;
        meta.SizeBytes = f.ByteSize;
        meta.ByteOffset = f.ByteOffset;
        meta.UseByteOffset = true;
        meta.IsSigned = (f.Kind == SDK::PropertyKind::Int32 || f.Kind == SDK::PropertyKind::Int64) ||
                        (f.Kind == SDK::PropertyKind::Enum &&
                         std::any_of(f.EnumEntries.begin(), f.EnumEntries.end(),
                                     [](const StoredEnumEntry& e) { return e.Value < 0; }));
        meta.MinValue = f.MinValue;
        meta.MaxValue = f.MaxValue;
        meta.Step = (f.Step > 0.0f) ? f.Step : 0.1f;
        meta.HasBounds = f.HasBounds;
        if (!f.EnumEntries.empty()) {
            meta.EnumNames.reserve(f.EnumEntries.size());
            meta.EnumValues.reserve(f.EnumEntries.size());
            for (const auto& e : f.EnumEntries) {
                meta.EnumNames.push_back(e.Name);
                meta.EnumValues.push_back(e.Value);
            }
        }
        desc->Properties.push_back(std::move(meta));
    }

    const std::weak_ptr<PluginServiceSession::State> weakState = state;
    const std::weak_ptr<NativeType> weakType = type;

    desc->HasComponentDyn = [weakState, weakType](const entt::registry& reg, entt::entity handle) -> bool {
        std::shared_ptr<PluginServiceSession::State> st;
        std::shared_ptr<NativeType> t;
        if (!IsTypeLive(weakState, weakType, st, t)) return false;
        PluginScene* ps = ResolvePluginSceneFromRegistry(reg);
        if (!ps || ps->State.get() != st.get()) return false;
        const auto [bucket, slot] = ps->FindDataByHandle(Entity{handle, &ps->Scene}, t->Handle);
        (void)slot;
        return bucket != nullptr;
    };
    desc->GetComponentMutableDyn = [weakState, weakType](entt::registry& reg, entt::entity handle) -> void* {
        std::shared_ptr<PluginServiceSession::State> st;
        std::shared_ptr<NativeType> t;
        if (!IsTypeLive(weakState, weakType, st, t)) return nullptr;
        PluginScene* ps = ResolvePluginSceneFromRegistry(reg);
        if (!ps || ps->State.get() != st.get()) return nullptr;
        const auto [bucket, slot] = ps->FindDataByHandle(Entity{handle, &ps->Scene}, t->Handle);
        return bucket ? bucket->Instances[slot] : nullptr;
    };
    desc->GetComponentConstDyn = [weakState, weakType](const entt::registry& reg, entt::entity handle) -> const void* {
        std::shared_ptr<PluginServiceSession::State> st;
        std::shared_ptr<NativeType> t;
        if (!IsTypeLive(weakState, weakType, st, t)) return nullptr;
        PluginScene* ps = ResolvePluginSceneFromRegistry(reg);
        if (!ps || ps->State.get() != st.get()) return nullptr;
        const auto [bucket, slot] = ps->FindDataByHandle(Entity{handle, &ps->Scene}, t->Handle);
        return bucket ? bucket->Instances[slot] : nullptr;
    };
    desc->EmplaceDefaultDyn = [weakState, weakType](entt::registry& reg, entt::entity handle) -> void* {
        std::shared_ptr<PluginServiceSession::State> st;
        std::shared_ptr<NativeType> t;
        if (!IsTypeLive(weakState, weakType, st, t)) return nullptr;
        PluginScene* ps = ResolvePluginSceneFromRegistry(reg);
        if (!ps || ps->State.get() != st.get()) return nullptr;
        Entity ent{handle, &ps->Scene};
        const auto [existingBucket, existingSlot] = ps->FindDataByHandle(ent, t->Handle);
        if (existingBucket) return existingBucket->Instances[existingSlot];
        if (!ps->Set(t->Owner, ent, t->Id, "")) return nullptr;
        const auto [bucket, slot] = ps->FindDataByHandle(ent, t->Handle);
        return bucket ? bucket->Instances[slot] : nullptr;
    };
    desc->RemoveComponentDyn = [weakState, weakType](entt::registry& reg, entt::entity handle) {
        std::shared_ptr<PluginServiceSession::State> st;
        std::shared_ptr<NativeType> t;
        if (!IsTypeLive(weakState, weakType, st, t)) return;
        PluginScene* ps = ResolvePluginSceneFromRegistry(reg);
        if (!ps || ps->State.get() != st.get()) return;
        ps->Remove(t->Owner, Entity{handle, &ps->Scene}, t->Id);
    };
    desc->ResetToDefaultDyn = [weakState, weakType](entt::registry& reg, entt::entity handle) {
        std::shared_ptr<PluginServiceSession::State> st;
        std::shared_ptr<NativeType> t;
        if (!IsTypeLive(weakState, weakType, st, t)) return;
        PluginScene* ps = ResolvePluginSceneFromRegistry(reg);
        if (!ps || ps->State.get() != st.get()) return;
        ps->Set(t->Owner, Entity{handle, &ps->Scene}, t->Id, "");
    };
    desc->PostDeserializeClampFn = [weakState, weakType](void* component) {
        std::shared_ptr<PluginServiceSession::State> st;
        std::shared_ptr<NativeType> t;
        if (!component || !IsTypeLive(weakState, weakType, st, t)) return;
        if (t->Hooks.PostDeserializeValidate) {
            Checked([&] {
                t->Hooks.PostDeserializeValidate(t->Hooks.User, component);
                return true;
            });
        }
    };
    return desc;
}

void ClearOwnerSchemas(PluginServiceSession::State& state, std::uint64_t owner) {
    for (auto& [id, type] : state.Types) {
        (void)id;
        if (type && type->Owner == owner) {
            UnregisterSchemaForNativeType(*type);
        }
    }
}

} // namespace

std::shared_ptr<StoredComponentSchema> CopyPodSchema(const SDK::ComponentSchemaDescPOD& src) {
    auto out = std::make_shared<StoredComponentSchema>();
    out->Version = src.Version;
    out->ComponentByteSize = src.ComponentByteSize;
    out->Fields.reserve(src.FieldCount);
    for (std::uint32_t i = 0u; i < src.FieldCount; ++i) {
        const SDK::PropertyFieldDescPOD& f = src.Fields[i];
        StoredPropertyField dst;
        dst.Name = f.Name ? f.Name : "";
        dst.DisplayName = f.DisplayName ? f.DisplayName : "";
        dst.Category = f.Category ? f.Category : "";
        dst.Tooltip = f.Tooltip ? f.Tooltip : "";
        dst.AssetKindFilter = f.AssetKindFilter ? f.AssetKindFilter : "";
        dst.Kind = f.Kind;
        dst.Flags = f.Flags;
        dst.ByteOffset = f.ByteOffset;
        dst.ByteSize = f.ByteSize;
        dst.MinValue = f.MinValue;
        dst.MaxValue = f.MaxValue;
        dst.Step = f.Step;
        dst.HasBounds = f.HasBounds != 0u;
        if (f.EnumEntryCount > 0u && f.EnumEntries) {
            dst.EnumEntries.reserve(f.EnumEntryCount);
            for (std::uint32_t e = 0u; e < f.EnumEntryCount; ++e) {
                dst.EnumEntries.push_back({
                    f.EnumEntries[e].Name ? f.EnumEntries[e].Name : "",
                    f.EnumEntries[e].Value
                });
            }
        }
        out->Fields.push_back(std::move(dst));
    }
    return out;
}

bool SerializePodSchemaPayload(const StoredComponentSchema& schema, const void* component, std::string& outPayload) {
    if (!component) return false;
    std::ostringstream out;
    out << std::setprecision(9);
    for (const auto& f : schema.Fields) {
        if ((f.Flags & SDK::PropertyFlagBits::Serialized) == 0u) continue;
        const void* ptr = static_cast<const std::uint8_t*>(component) + f.ByteOffset;
        out << f.Name << ": ";
        switch (f.Kind) {
            case SDK::PropertyKind::Bool:
                out << (*static_cast<const bool*>(ptr) ? "true" : "false");
                break;
            case SDK::PropertyKind::Int32:
                out << *static_cast<const std::int32_t*>(ptr);
                break;
            case SDK::PropertyKind::Int64:
                out << *static_cast<const std::int64_t*>(ptr);
                break;
            case SDK::PropertyKind::UInt32:
                out << *static_cast<const std::uint32_t*>(ptr);
                break;
            case SDK::PropertyKind::UInt64:
            case SDK::PropertyKind::EntityUUID:
                out << *static_cast<const std::uint64_t*>(ptr);
                break;
            case SDK::PropertyKind::Float: {
                const float v = *static_cast<const float*>(ptr);
                out << (std::isfinite(v) ? v : 0.0f);
                break;
            }
            case SDK::PropertyKind::Double: {
                const double v = *static_cast<const double*>(ptr);
                out << (std::isfinite(v) ? v : 0.0);
                break;
            }
            case SDK::PropertyKind::Vec2: {
                const auto* v = static_cast<const float*>(ptr);
                out << "[" << (std::isfinite(v[0]) ? v[0] : 0.0f) << ", "
                    << (std::isfinite(v[1]) ? v[1] : 0.0f) << "]";
                break;
            }
            case SDK::PropertyKind::Vec3:
            case SDK::PropertyKind::Color3: {
                const auto* v = static_cast<const float*>(ptr);
                out << "[" << (std::isfinite(v[0]) ? v[0] : 0.0f) << ", "
                    << (std::isfinite(v[1]) ? v[1] : 0.0f) << ", "
                    << (std::isfinite(v[2]) ? v[2] : 0.0f) << "]";
                break;
            }
            case SDK::PropertyKind::Vec4:
            case SDK::PropertyKind::QuatWxyz:
            case SDK::PropertyKind::Color4: {
                const auto* v = static_cast<const float*>(ptr);
                out << "[" << (std::isfinite(v[0]) ? v[0] : 0.0f) << ", "
                    << (std::isfinite(v[1]) ? v[1] : 0.0f) << ", "
                    << (std::isfinite(v[2]) ? v[2] : 0.0f) << ", "
                    << (std::isfinite(v[3]) ? v[3] : 0.0f) << "]";
                break;
            }
            case SDK::PropertyKind::Enum: {
                const bool isSigned = std::any_of(f.EnumEntries.begin(), f.EnumEntries.end(),
                                                  [](const StoredEnumEntry& e) { return e.Value < 0; });
                std::int64_t sraw = 0;
                std::uint64_t uraw = 0u;
                if (isSigned) {
                    switch (f.ByteSize) {
                        case 1u: sraw = *static_cast<const std::int8_t*>(ptr); break;
                        case 2u: sraw = *static_cast<const std::int16_t*>(ptr); break;
                        case 4u: sraw = *static_cast<const std::int32_t*>(ptr); break;
                        case 8u: sraw = *static_cast<const std::int64_t*>(ptr); break;
                        default: break;
                    }
                } else {
                    uraw = ReadUnsignedBytes(ptr, f.ByteSize);
                    sraw = static_cast<std::int64_t>(uraw);
                }
                bool matched = false;
                for (const auto& entry : f.EnumEntries) {
                    if (entry.Value == sraw) {
                        out << entry.Name;
                        matched = true;
                        break;
                    }
                }
                if (!matched) {
                    if (isSigned) out << sraw;
                    else out << uraw;
                }
                break;
            }
            case SDK::PropertyKind::Bitmask:
                out << ReadUnsignedBytes(ptr, f.ByteSize);
                break;
            case SDK::PropertyKind::AssetPath:
            case SDK::PropertyKind::FixedUtf8:
                out << EscapeQuotedLocal(ReadFixedString(ptr, f.ByteSize));
                break;
        }
        out << '\n';
    }
    outPayload = out.str();
    return true;
}

bool DeserializePodSchemaPayload(const StoredComponentSchema& schema, void* component, std::string_view payload) {
    if (!component) return false;
    std::istringstream input{std::string(payload)};
    std::string line;
    while (std::getline(input, line)) {
        const std::string trimmed = TrimLocal(line);
        if (trimmed.empty() || trimmed[0] == '#') continue;
        std::string key, val;
        std::string_view rawAfterColon;
        if (!CodecYaml::TrySplitKeyValue(trimmed, key, val, &rawAfterColon)) continue;

        const auto it = std::find_if(schema.Fields.begin(), schema.Fields.end(),
                                     [&](const StoredPropertyField& f) { return f.Name == key; });
        if (it == schema.Fields.end() || (it->Flags & SDK::PropertyFlagBits::Serialized) == 0u) {
            continue;
        }
        const StoredPropertyField& f = *it;
        void* ptr = static_cast<std::uint8_t*>(component) + f.ByteOffset;
        switch (f.Kind) {
            case SDK::PropertyKind::Bool: {
                bool b = false;
                if (ParseBoolLocal(val, b)) *static_cast<bool*>(ptr) = b;
                break;
            }
            case SDK::PropertyKind::Int32: {
                std::int32_t v = 0;
                const auto [end, ec] = std::from_chars(val.data(), val.data() + val.size(), v);
                if (ec == std::errc{} && end == val.data() + val.size()) *static_cast<std::int32_t*>(ptr) = v;
                break;
            }
            case SDK::PropertyKind::Int64: {
                std::int64_t v = 0;
                const auto [end, ec] = std::from_chars(val.data(), val.data() + val.size(), v);
                if (ec == std::errc{} && end == val.data() + val.size()) *static_cast<std::int64_t*>(ptr) = v;
                break;
            }
            case SDK::PropertyKind::UInt32: {
                std::uint32_t v = 0u;
                const auto [end, ec] = std::from_chars(val.data(), val.data() + val.size(), v);
                if (ec == std::errc{} && end == val.data() + val.size()) *static_cast<std::uint32_t*>(ptr) = v;
                break;
            }
            case SDK::PropertyKind::UInt64:
            case SDK::PropertyKind::EntityUUID: {
                std::uint64_t v = 0u;
                const auto [end, ec] = std::from_chars(val.data(), val.data() + val.size(), v);
                if (ec == std::errc{} && end == val.data() + val.size()) *static_cast<std::uint64_t*>(ptr) = v;
                break;
            }
            case SDK::PropertyKind::Float: {
                Checked([&] {
                    std::size_t idx = 0;
                    const float v = std::stof(val, &idx);
                    if (idx == val.size() && std::isfinite(v)) *static_cast<float*>(ptr) = v;
                    return true;
                });
                break;
            }
            case SDK::PropertyKind::Double: {
                Checked([&] {
                    std::size_t idx = 0;
                    const double v = std::stod(val, &idx);
                    if (idx == val.size() && std::isfinite(v)) *static_cast<double*>(ptr) = v;
                    return true;
                });
                break;
            }
            case SDK::PropertyKind::Vec2: {
                float v[2]{};
                if (ParseFloatListLocal(val, v, 2u)) {
                    float* dst = static_cast<float*>(ptr);
                    dst[0] = v[0]; dst[1] = v[1];
                }
                break;
            }
            case SDK::PropertyKind::Vec3:
            case SDK::PropertyKind::Color3: {
                float v[3]{};
                if (ParseFloatListLocal(val, v, 3u)) {
                    float* dst = static_cast<float*>(ptr);
                    dst[0] = v[0]; dst[1] = v[1]; dst[2] = v[2];
                }
                break;
            }
            case SDK::PropertyKind::Vec4:
            case SDK::PropertyKind::Color4:
            case SDK::PropertyKind::QuatWxyz: {
                float v[4]{};
                if (ParseFloatListLocal(val, v, 4u)) {
                    float* dst = static_cast<float*>(ptr);
                    dst[0] = v[0]; dst[1] = v[1]; dst[2] = v[2]; dst[3] = v[3];
                }
                break;
            }
            case SDK::PropertyKind::Enum: {
                bool matched = false;
                for (const auto& entry : f.EnumEntries) {
                    if (entry.Name == val) {
                        WriteUnsignedBytes(ptr, f.ByteSize, static_cast<std::uint64_t>(entry.Value));
                        matched = true;
                        break;
                    }
                }
                if (!matched) {
                    std::uint64_t raw = 0u;
                    const auto [end, ec] = std::from_chars(val.data(), val.data() + val.size(), raw);
                    if (ec == std::errc{} && end == val.data() + val.size()) {
                        WriteUnsignedBytes(ptr, f.ByteSize, raw);
                    }
                }
                break;
            }
            case SDK::PropertyKind::Bitmask: {
                std::uint64_t raw = 0u;
                const auto [end, ec] = std::from_chars(val.data(), val.data() + val.size(), raw);
                if (ec == std::errc{} && end == val.data() + val.size()) {
                    WriteUnsignedBytes(ptr, f.ByteSize, raw);
                }
                break;
            }
            case SDK::PropertyKind::AssetPath:
            case SDK::PropertyKind::FixedUtf8: {
                const std::string trimmedRaw = TrimLocal(rawAfterColon);
                const std::string decoded = (!trimmedRaw.empty() && trimmedRaw.front() == '"')
                    ? CodecYaml::UnescapeQuotedString(rawAfterColon)
                    : val;
                WriteFixedString(ptr, f.ByteSize, decoded);
                break;
            }
        }
    }
    return true;
}

void ClonePodSchemaFields(const StoredComponentSchema& schema,
                          const void* src,
                          void* dst,
                          const SDK::EntityRemap* remaps,
                          std::uint32_t remapCount) noexcept {
    if (!src || !dst || schema.ComponentByteSize == 0u) return;
    std::memcpy(dst, src, schema.ComponentByteSize);
    if (!remaps || remapCount == 0u) return;
    for (const auto& f : schema.Fields) {
        const bool isEntityRef = (f.Kind == SDK::PropertyKind::EntityUUID) ||
                                 ((f.Flags & SDK::PropertyFlagBits::EntityRef) != 0u);
        if (!isEntityRef || f.ByteSize != sizeof(std::uint64_t)) continue;
        std::uint64_t id = 0u;
        std::memcpy(&id, static_cast<const std::uint8_t*>(dst) + f.ByteOffset, sizeof(id));
        if (id == 0u) continue;
        for (std::uint32_t i = 0u; i < remapCount; ++i) {
            if (remaps[i].Source == id) {
                const std::uint64_t mapped = remaps[i].Destination;
                std::memcpy(static_cast<std::uint8_t*>(dst) + f.ByteOffset, &mapped, sizeof(mapped));
                break;
            }
        }
    }
}

void InitPluginSchemaBridge(PluginServiceSession::State& state) {
    state.RegisterOwnerTeardownHook(&ClearOwnerSchemas);
}

bool RegisterSchemaForNativeType(PluginServiceSession::State& state, const std::shared_ptr<NativeType>& type) {
    if (!type || !type->Hooks.PropertySchema) return true;
    type->StoredSchema = CopyPodSchema(*type->Hooks.PropertySchema);
    auto desc = BuildDescriptor(state.shared_from_this(), type);
    if (!ReflectionRegistry::Get().RegisterType(*desc)) {
        type->StoredSchema.reset();
        return false;
    }
    type->ReflectionRegistered = true;

    PropertyCodecCallbacks callbacks;
    callbacks.Name = type->Id;
    callbacks.HasFn = [desc](const entt::registry& reg, entt::entity ent) {
        return desc->HasComponent(reg, ent);
    };
    callbacks.CopyFn = [desc, schemaSize = type->StoredSchema->ComponentByteSize](const ComponentCopyContext& ctx) {
        const void* src = desc->GetComponentConst(ctx.SrcRegistry, ctx.SrcEntity);
        if (!src) return;
        void* dst = desc->EmplaceDefault(ctx.DstRegistry, ctx.DstEntity);
        if (!dst) return;
        std::memcpy(dst, src, schemaSize);
        ReflectedCodecDetail::RemapEntityRefsInComponent(*desc, ctx, dst);
        if (desc->PostDeserializeClampFn) desc->PostDeserializeClampFn(dst);
    };
    callbacks.RemoveFn = [desc](entt::registry& reg, entt::entity ent) {
        desc->RemoveComponent(reg, ent);
    };
    callbacks.WriteTreeFn = [desc](const ComponentWriteContext& ctx, ComponentPropertyTree& outTree) {
        const void* src = desc->GetComponentConst(ctx.Registry, ctx.Entity);
        if (!src) return false;
        return ReflectedCodecDetail::WritePropertyTreeFromDescriptor(*desc, src, outTree);
    };
    callbacks.ReadTreeFn = [desc](const ComponentReadContext& ctx, const ComponentPropertyTree& tree) {
        void* dst = desc->GetComponentMutable(ctx.Registry, ctx.Entity);
        if (!dst) dst = desc->EmplaceDefault(ctx.Registry, ctx.Entity);
        if (!dst) return false;
        return ReflectedCodecDetail::ReadPropertyTreeToDescriptor(*desc, ctx, dst, tree);
    };
    // Single-source persistence: PluginScene::Serialize remains the canonical .kitescene writer.
    callbacks.WriteYamlFn = [](const ComponentWriteContext&, const ComponentPropertyTree&, std::ostream&) {
        return true;
    };
    callbacks.ReadYamlFn = [](const std::vector<std::string>&, ComponentPropertyTree&) {
        return false;
    };

    auto& codecs = ComponentCodecRegistry::Get();
    const auto codecOwner = codecs.BeginOwner();
    if (!codecs.RegisterCodec(codecOwner, std::make_unique<PropertyComponentCodec>(std::move(callbacks)), type->Code)) {
        codecs.UnregisterOwner(codecOwner);
        ReflectionRegistry::Get().UnregisterType(type->Id);
        type->ReflectionRegistered = false;
        type->StoredSchema.reset();
        return false;
    }
    type->CodecOwnerId = codecOwner;
    return true;
}

void UnregisterSchemaForNativeType(NativeType& type) noexcept {
    if (type.CodecOwnerId != 0u) {
        ComponentCodecRegistry::Get().UnregisterOwner(type.CodecOwnerId);
        type.CodecOwnerId = 0u;
    }
    if (type.ReflectionRegistered) {
        ReflectionRegistry::Get().UnregisterType(type.Id);
        type.ReflectionRegistered = false;
    }
}

} // namespace Kite::PluginServicesDetail
