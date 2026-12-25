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

#include <Kite/VehicleBlueprint.hpp>
#include <Kite/AssetDSL.hpp>
#include <Kite/FileSystem.hpp>
#include <Kite/Path.hpp>
#include <Kite/SectionedBinaryContainer.hpp>

#include <cmath>
#include <cstring>
#include <iomanip>
#include <locale>
#include <sstream>
#include <unordered_set>

namespace Kite {
namespace {

    bool SetErr(std::string* outError, std::string msg) {
        if (outError) *outError = std::move(msg);
        return false;
    }

    bool IsFiniteVec3(const glm::vec3& v) noexcept {
        return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
    }

    bool IsFiniteQuat(const glm::quat& q) noexcept {
        return std::isfinite(q.w) && std::isfinite(q.x) && std::isfinite(q.y) && std::isfinite(q.z);
    }

    std::string FormatFloat(float v) {
        std::ostringstream ss;
        ss.imbue(std::locale::classic());
        ss << std::setprecision(7) << v;
        std::string s = ss.str();
        return (s == "-0") ? "0" : s;
    }

    std::string FormatVec3(const glm::vec3& v) {
        return "[" + FormatFloat(v.x) + ", " + FormatFloat(v.y) + ", " + FormatFloat(v.z) + "]";
    }

    std::string FormatVec4(const glm::quat& q) {
        return "[" + FormatFloat(q.w) + ", " + FormatFloat(q.x) + ", " + FormatFloat(q.y) + ", " + FormatFloat(q.z) + "]";
    }

    std::string StripFileIdentity(std::string_view source) {
        if (source.rfind("# KiteFileIdentity:", 0) == 0) {
            const size_t nl = source.find('\n');
            if (nl == std::string_view::npos) return {};
            return std::string(source.substr(nl + 1));
        }
        return std::string(source);
    }

    void WriteU8(std::vector<u8>& buf, uint8_t v) { buf.push_back(v); }

    void WriteU32(std::vector<u8>& buf, uint32_t v) {
        const size_t pos = buf.size();
        buf.resize(pos + sizeof(v));
        std::memcpy(buf.data() + pos, &v, sizeof(v));
    }

    void WriteU64(std::vector<u8>& buf, uint64_t v) {
        const size_t pos = buf.size();
        buf.resize(pos + sizeof(v));
        std::memcpy(buf.data() + pos, &v, sizeof(v));
    }

    void WriteF32(std::vector<u8>& buf, float v) {
        const size_t pos = buf.size();
        buf.resize(pos + sizeof(v));
        std::memcpy(buf.data() + pos, &v, sizeof(v));
    }

    void WriteVec3(std::vector<u8>& buf, const glm::vec3& v) {
        WriteF32(buf, v.x); WriteF32(buf, v.y); WriteF32(buf, v.z);
    }

    void WriteQuat(std::vector<u8>& buf, const glm::quat& q) {
        WriteF32(buf, q.w); WriteF32(buf, q.x); WriteF32(buf, q.y); WriteF32(buf, q.z);
    }

    void WriteStr(std::vector<u8>& buf, std::string_view s) {
        WriteU32(buf, static_cast<uint32_t>(s.size()));
        if (!s.empty()) {
            const size_t pos = buf.size();
            buf.resize(pos + s.size());
            std::memcpy(buf.data() + pos, s.data(), s.size());
        }
    }

    struct ByteCursor {
        const u8* Data = nullptr;
        size_t Size = 0u;
        size_t Pos = 0u;

        bool ReadBytes(void* dst, size_t n) noexcept {
            if (Pos + n > Size) return false;
            std::memcpy(dst, Data + Pos, n);
            Pos += n;
            return true;
        }
        bool ReadU8(uint8_t& out) noexcept { return ReadBytes(&out, 1u); }
        bool ReadU32(uint32_t& out) noexcept { return ReadBytes(&out, sizeof(out)); }
        bool ReadU64(uint64_t& out) noexcept { return ReadBytes(&out, sizeof(out)); }
        bool ReadF32(float& out) noexcept { return ReadBytes(&out, sizeof(out)); }
        bool ReadVec3(glm::vec3& out) noexcept {
            return ReadF32(out.x) && ReadF32(out.y) && ReadF32(out.z);
        }
        bool ReadQuat(glm::quat& out) noexcept {
            return ReadF32(out.w) && ReadF32(out.x) && ReadF32(out.y) && ReadF32(out.z);
        }
        bool ReadStr(std::string& out) {
            uint32_t len = 0u;
            if (!ReadU32(len) || len > (1u << 20) || Pos + len > Size) return false;
            out.assign(reinterpret_cast<const char*>(Data + Pos), len);
            Pos += len;
            return true;
        }
    };

    glm::quat Vec4ToQuat(const glm::vec4& v) noexcept {
        return glm::quat(v.x, v.y, v.z, v.w); // w, x, y, z
    }

} // namespace

    const char* MountSocketCategoryToString(MountSocketCategory cat) noexcept {
        switch (cat) {
            case MountSocketCategory::StructuralBolt: return "StructuralBolt";
            case MountSocketCategory::ShaftPort:      return "ShaftPort";
            case MountSocketCategory::WheelHub:       return "WheelHub";
            case MountSocketCategory::FluidPipe:      return "FluidPipe";
            case MountSocketCategory::ElectricWire:   return "ElectricWire";
            case MountSocketCategory::ControlWire:    return "ControlWire";
            default:                                  return "StructuralBolt";
        }
    }

    bool MountSocketCategoryFromString(std::string_view text, MountSocketCategory& outCat) noexcept {
        if (text == "StructuralBolt") { outCat = MountSocketCategory::StructuralBolt; return true; }
        if (text == "ShaftPort")      { outCat = MountSocketCategory::ShaftPort; return true; }
        if (text == "WheelHub")       { outCat = MountSocketCategory::WheelHub; return true; }
        if (text == "FluidPipe")      { outCat = MountSocketCategory::FluidPipe; return true; }
        if (text == "ElectricWire")   { outCat = MountSocketCategory::ElectricWire; return true; }
        if (text == "ControlWire")    { outCat = MountSocketCategory::ControlWire; return true; }
        return false;
    }

    const char* MountSocketGenderToString(MountSocketGender g) noexcept {
        switch (g) {
            case MountSocketGender::Male:          return "Male";
            case MountSocketGender::Female:        return "Female";
            case MountSocketGender::Bidirectional: return "Bidirectional";
            default:                               return "Bidirectional";
        }
    }

    bool MountSocketGenderFromString(std::string_view text, MountSocketGender& outGender) noexcept {
        if (text == "Male")          { outGender = MountSocketGender::Male; return true; }
        if (text == "Female")        { outGender = MountSocketGender::Female; return true; }
        if (text == "Bidirectional") { outGender = MountSocketGender::Bidirectional; return true; }
        return false;
    }

    const char* MountSocketSizeTierToString(MountSocketSizeTier t) noexcept {
        switch (t) {
            case MountSocketSizeTier::Small:    return "Small";
            case MountSocketSizeTier::Standard: return "Standard";
            case MountSocketSizeTier::Heavy:    return "Heavy";
            default:                            return "Standard";
        }
    }

    bool MountSocketSizeTierFromString(std::string_view text, MountSocketSizeTier& outTier) noexcept {
        if (text == "Small")    { outTier = MountSocketSizeTier::Small; return true; }
        if (text == "Standard") { outTier = MountSocketSizeTier::Standard; return true; }
        if (text == "Heavy")    { outTier = MountSocketSizeTier::Heavy; return true; }
        return false;
    }

    uint64_t ComputeMountSocketId(std::string_view name) noexcept {
        uint64_t h = 14695981039346656037ull;
        for (unsigned char c : name) {
            h ^= static_cast<uint64_t>(c);
            h *= 1099511628211ull;
        }
        return h;
    }

    bool AreMountSocketsCompatible(MountSocketCategory catA, MountSocketGender genA, MountSocketSizeTier tierA,
                                   MountSocketCategory catB, MountSocketGender genB, MountSocketSizeTier tierB) noexcept {
        if (catA != catB || tierA != tierB) return false;
        if (genA == MountSocketGender::Bidirectional || genB == MountSocketGender::Bidirectional) return true;
        return genA != genB;
    }

    bool VehicleBlueprintCodec::Validate(const VehicleBlueprintData& data, std::string* outError) {
        if (data.Name.empty()) return SetErr(outError, "VehicleBlueprint name must not be empty");
        std::unordered_set<std::string> partIds;
        for (const auto& part : data.Parts) {
            if (part.PartId.empty()) return SetErr(outError, "VehicleBlueprint part has empty PartId");
            if (!partIds.insert(part.PartId).second) {
                return SetErr(outError, "Duplicate VehicleBlueprint PartId '" + part.PartId + "'");
            }
            if (!std::isfinite(part.MassKg) || part.MassKg <= 0.0f) {
                return SetErr(outError, "Part '" + part.PartId + "' MassKg must be finite and > 0");
            }
            if (!IsFiniteVec3(part.LocalPosition) || !IsFiniteQuat(part.LocalRotation) ||
                !IsFiniteVec3(part.HalfExtents) ||
                part.HalfExtents.x <= 0.0f || part.HalfExtents.y <= 0.0f || part.HalfExtents.z <= 0.0f) {
                return SetErr(outError, "Part '" + part.PartId + "' has invalid transform or HalfExtents");
            }
            for (const auto& sock : part.Sockets) {
                if (sock.Name.empty()) return SetErr(outError, "Part '" + part.PartId + "' has socket with empty name");
                if (!IsFiniteVec3(sock.Offset) || !IsFiniteQuat(sock.Rotation) ||
                    !std::isfinite(sock.BreakImpulseThreshold) || sock.BreakImpulseThreshold < 0.0f ||
                    !std::isfinite(sock.MaxShaftAngleDeg) || sock.MaxShaftAngleDeg < 0.0f || sock.MaxShaftAngleDeg > 90.0f) {
                    return SetErr(outError, "Socket '" + sock.Name + "' on part '" + part.PartId + "' has invalid bounds");
                }
            }
        }
        for (const auto& link : data.SocketLinks) {
            if (!partIds.contains(link.ParentPartId) || !partIds.contains(link.ChildPartId)) {
                return SetErr(outError, "SocketLink references unknown PartId");
            }
        }
        for (const auto& shaft : data.ShaftLinks) {
            if (!partIds.contains(shaft.SourcePartId) || !partIds.contains(shaft.TargetPartId)) {
                return SetErr(outError, "ShaftLink references unknown PartId");
            }
            if (!std::isfinite(shaft.MaxTorqueNm) || shaft.MaxTorqueNm <= 0.0f ||
                !std::isfinite(shaft.MaxAngleDeg) || shaft.MaxAngleDeg < 0.0f || shaft.MaxAngleDeg > 90.0f ||
                !std::isfinite(shaft.MaxStretchMeters) || shaft.MaxStretchMeters < 0.0f) {
                return SetErr(outError, "ShaftLink has invalid limits");
            }
        }
        for (const auto& wire : data.WireLinks) {
            if (!partIds.contains(wire.SourcePartId) || !partIds.contains(wire.TargetPartId)) {
                return SetErr(outError, "WireLink references unknown PartId");
            }
        }
        for (const auto& pipe : data.PipeLinks) {
            if (!partIds.contains(pipe.TankPartId) || !partIds.contains(pipe.ConsumerPartId) ||
                !std::isfinite(pipe.MaxFlowRate) || pipe.MaxFlowRate <= 0.0f) {
                return SetErr(outError, "PipeLink has invalid PartId or MaxFlowRate");
            }
        }
        return true;
    }

    std::string VehicleBlueprintCodec::SerializeText(const VehicleBlueprintData& d) {
        std::ostringstream out;
        out.imbue(std::locale::classic());
        out << "VehicleBlueprint {\n"
            << "    name: " << AssetDSL::QuoteString(d.Name) << "\n"
            << "    schemaVersion: " << d.SchemaVersion << "\n";
        if (!d.SoundCuePath.empty()) out << "    soundCue: " << AssetDSL::QuoteString(d.SoundCuePath) << "\n";
        if (!d.VfxPresetPath.empty()) out << "    vfxPreset: " << AssetDSL::QuoteString(d.VfxPresetPath) << "\n";

        for (const auto& part : d.Parts) {
            out << "    Part {\n"
                << "        id: " << AssetDSL::QuoteString(part.PartId) << "\n"
                << "        prefab: " << AssetDSL::QuoteString(part.PrefabPath) << "\n"
                << "        role: " << AssetDSL::QuoteString(part.PartRole) << "\n"
                << "        position: " << FormatVec3(part.LocalPosition) << "\n"
                << "        rotation: " << FormatVec4(part.LocalRotation) << "\n"
                << "        massKg: " << FormatFloat(part.MassKg) << "\n"
                << "        halfExtents: " << FormatVec3(part.HalfExtents) << "\n";
            for (const auto& s : part.Sockets) {
                const uint64_t sid = s.SocketId ? s.SocketId : ComputeMountSocketId(s.Name);
                out << "        Socket {\n"
                    << "            id: " << sid << "\n"
                    << "            name: " << AssetDSL::QuoteString(s.Name) << "\n"
                    << "            category: " << AssetDSL::QuoteString(MountSocketCategoryToString(s.Category)) << "\n"
                    << "            gender: " << AssetDSL::QuoteString(MountSocketGenderToString(s.Gender)) << "\n"
                    << "            tier: " << AssetDSL::QuoteString(MountSocketSizeTierToString(s.SizeTier)) << "\n"
                    << "            offset: " << FormatVec3(s.Offset) << "\n"
                    << "            rotation: " << FormatVec4(s.Rotation) << "\n"
                    << "            breakImpulse: " << FormatFloat(s.BreakImpulseThreshold) << "\n"
                    << "            maxShaftAngleDeg: " << FormatFloat(s.MaxShaftAngleDeg) << "\n"
                    << "        }\n";
            }
            out << "    }\n";
        }
        for (const auto& l : d.SocketLinks) {
            out << "    SocketLink {\n"
                << "        parent: " << AssetDSL::QuoteString(l.ParentPartId) << "\n"
                << "        parentSocket: " << AssetDSL::QuoteString(l.ParentSocketName) << "\n"
                << "        child: " << AssetDSL::QuoteString(l.ChildPartId) << "\n"
                << "        childSocket: " << AssetDSL::QuoteString(l.ChildSocketName) << "\n"
                << "        articulated: " << (l.Articulated ? "true" : "false") << "\n"
                << "        jointKind: " << static_cast<uint32_t>(l.JointKind) << "\n"
                << "    }\n";
        }
        for (const auto& s : d.ShaftLinks) {
            out << "    ShaftLink {\n"
                << "        source: " << AssetDSL::QuoteString(s.SourcePartId) << "\n"
                << "        sourceSocket: " << AssetDSL::QuoteString(s.SourceSocketName) << "\n"
                << "        target: " << AssetDSL::QuoteString(s.TargetPartId) << "\n"
                << "        targetSocket: " << AssetDSL::QuoteString(s.TargetSocketName) << "\n"
                << "        maxTorqueNm: " << FormatFloat(s.MaxTorqueNm) << "\n"
                << "        maxAngleDeg: " << FormatFloat(s.MaxAngleDeg) << "\n"
                << "        maxStretch: " << FormatFloat(s.MaxStretchMeters) << "\n"
                << "    }\n";
        }
        for (const auto& w : d.WireLinks) {
            out << "    WireLink {\n"
                << "        source: " << AssetDSL::QuoteString(w.SourcePartId) << "\n"
                << "        target: " << AssetDSL::QuoteString(w.TargetPartId) << "\n"
                << "        channelKind: " << static_cast<uint32_t>(w.ChannelKind) << "\n"
                << "        auxChannel: " << static_cast<uint32_t>(w.AuxChannel) << "\n"
                << "    }\n";
        }
        for (const auto& p : d.PipeLinks) {
            out << "    PipeLink {\n"
                << "        tank: " << AssetDSL::QuoteString(p.TankPartId) << "\n"
                << "        consumer: " << AssetDSL::QuoteString(p.ConsumerPartId) << "\n"
                << "        resourceKind: " << static_cast<uint32_t>(p.ResourceKind) << "\n"
                << "        maxFlowRate: " << FormatFloat(p.MaxFlowRate) << "\n"
                << "    }\n";
        }
        out << "}\n";
        return out.str();
    }

    bool VehicleBlueprintCodec::ParseText(std::string_view source,
                                          VehicleBlueprintData& outData,
                                          std::string* outError) {
        AssetDocument doc{};
        std::string err;
        if (!AssetDSL::ParseSource(StripFileIdentity(source), doc, &err) || !doc.Root) {
            return SetErr(outError, err.empty() ? "Invalid VehicleBlueprint DSL document" : err);
        }
        if (doc.Kind != AssetKind::VehicleBlueprint) {
            return SetErr(outError, "Expected VehicleBlueprint root block");
        }
        VehicleBlueprintData d{};
        d.Name = doc.Root->GetString("name", "VehicleBlueprint");
        d.SchemaVersion = doc.Root->GetUInt("schemaVersion", 1u);
        d.SoundCuePath = doc.Root->GetString("soundCue", "");
        d.VfxPresetPath = doc.Root->GetString("vfxPreset", "");

        for (const auto& child : doc.Root->Children) {
            if (!child) continue;
            if (child->Type == "Part") {
                VehicleBlueprintPart part{};
                part.PartId = child->GetString("id", "");
                part.PrefabPath = child->GetString("prefab", "");
                part.PartRole = child->GetString("role", "Structural");
                part.LocalPosition = child->GetVec3("position", glm::vec3(0.0f));
                part.LocalRotation = Vec4ToQuat(child->GetVec4("rotation", glm::vec4(1.0f, 0.0f, 0.0f, 0.0f)));
                part.MassKg = child->GetFloat("massKg", 50.0f);
                part.HalfExtents = child->GetVec3("halfExtents", glm::vec3(0.5f, 0.25f, 0.5f));
                for (const auto& sNode : child->Children) {
                    if (!sNode || sNode->Type != "Socket") continue;
                    MountSocketDef s{};
                    s.Name = sNode->GetString("name", "");
                    s.SocketId = sNode->GetUInt64("id", ComputeMountSocketId(s.Name));
                    MountSocketCategoryFromString(sNode->GetString("category", "StructuralBolt"), s.Category);
                    MountSocketGenderFromString(sNode->GetString("gender", "Bidirectional"), s.Gender);
                    MountSocketSizeTierFromString(sNode->GetString("tier", "Standard"), s.SizeTier);
                    s.Offset = sNode->GetVec3("offset", glm::vec3(0.0f));
                    s.Rotation = Vec4ToQuat(sNode->GetVec4("rotation", glm::vec4(1.0f, 0.0f, 0.0f, 0.0f)));
                    s.BreakImpulseThreshold = sNode->GetFloat("breakImpulse", 15000.0f);
                    s.MaxShaftAngleDeg = sNode->GetFloat("maxShaftAngleDeg", 35.0f);
                    part.Sockets.push_back(std::move(s));
                }
                d.Parts.push_back(std::move(part));
            } else if (child->Type == "SocketLink") {
                VehicleBlueprintSocketLink l{};
                l.ParentPartId = child->GetString("parent", "");
                l.ParentSocketName = child->GetString("parentSocket", "");
                l.ChildPartId = child->GetString("child", "");
                l.ChildSocketName = child->GetString("childSocket", "");
                l.Articulated = child->GetBool("articulated", false);
                l.JointKind = static_cast<uint8_t>(child->GetUInt("jointKind", 0u));
                d.SocketLinks.push_back(std::move(l));
            } else if (child->Type == "ShaftLink") {
                VehicleBlueprintShaftLink s{};
                s.SourcePartId = child->GetString("source", "");
                s.SourceSocketName = child->GetString("sourceSocket", "");
                s.TargetPartId = child->GetString("target", "");
                s.TargetSocketName = child->GetString("targetSocket", "");
                s.MaxTorqueNm = child->GetFloat("maxTorqueNm", 2500.0f);
                s.MaxAngleDeg = child->GetFloat("maxAngleDeg", 35.0f);
                s.MaxStretchMeters = child->GetFloat("maxStretch", 0.5f);
                d.ShaftLinks.push_back(std::move(s));
            } else if (child->Type == "WireLink") {
                VehicleBlueprintWireLink w{};
                w.SourcePartId = child->GetString("source", "");
                w.TargetPartId = child->GetString("target", "");
                w.ChannelKind = static_cast<uint8_t>(child->GetUInt("channelKind", 0u));
                w.AuxChannel = static_cast<uint8_t>(child->GetUInt("auxChannel", 0u));
                d.WireLinks.push_back(std::move(w));
            } else if (child->Type == "PipeLink") {
                VehicleBlueprintPipeLink p{};
                p.TankPartId = child->GetString("tank", "");
                p.ConsumerPartId = child->GetString("consumer", "");
                p.ResourceKind = static_cast<uint8_t>(child->GetUInt("resourceKind", 0u));
                p.MaxFlowRate = child->GetFloat("maxFlowRate", 10.0f);
                d.PipeLinks.push_back(std::move(p));
            }
        }
        if (!Validate(d, outError)) return false;
        outData = std::move(d);
        return true;
    }

    bool VehicleBlueprintCodec::SaveText(const std::filesystem::path& filepath,
                                         const VehicleBlueprintData& data,
                                         std::string* outError) {
        if (!Validate(data, outError)) return false;
        return FileSystem::WriteIdentifiedTextFile(filepath, SerializeText(data), outError);
    }

    bool VehicleBlueprintCodec::LoadText(const std::filesystem::path& filepath,
                                         VehicleBlueprintData& outData,
                                         std::string* outError) {
        const std::string text = FileSystem::ReadTextFile(filepath);
        if (text.empty()) return SetErr(outError, "Unable to read VehicleBlueprint: " + PathToUtf8(filepath));
        return ParseText(text, outData, outError);
    }

    bool VehicleBlueprintCodec::EncodeBinary(const VehicleBlueprintData& d,
                                             std::vector<u8>& outBytes,
                                             std::string* outError) {
        if (!Validate(d, outError)) return false;

        std::vector<u8> partBuf, sockBuf, shftBuf, wireBuf, pipeBuf;
        WriteU32(partBuf, kBinaryVersion);
        WriteStr(partBuf, d.Name);
        WriteU32(partBuf, d.SchemaVersion);
        WriteStr(partBuf, d.SoundCuePath);
        WriteStr(partBuf, d.VfxPresetPath);
        WriteU32(partBuf, static_cast<uint32_t>(d.Parts.size()));
        for (const auto& p : d.Parts) {
            WriteStr(partBuf, p.PartId);
            WriteStr(partBuf, p.PrefabPath);
            WriteStr(partBuf, p.PartRole);
            WriteVec3(partBuf, p.LocalPosition);
            WriteQuat(partBuf, p.LocalRotation);
            WriteF32(partBuf, p.MassKg);
            WriteVec3(partBuf, p.HalfExtents);
            WriteU32(partBuf, static_cast<uint32_t>(p.Sockets.size()));
            for (const auto& s : p.Sockets) {
                WriteU64(partBuf, s.SocketId ? s.SocketId : ComputeMountSocketId(s.Name));
                WriteStr(partBuf, s.Name);
                WriteU8(partBuf, static_cast<uint8_t>(s.Category));
                WriteU8(partBuf, static_cast<uint8_t>(s.Gender));
                WriteU8(partBuf, static_cast<uint8_t>(s.SizeTier));
                WriteVec3(partBuf, s.Offset);
                WriteQuat(partBuf, s.Rotation);
                WriteF32(partBuf, s.BreakImpulseThreshold);
                WriteF32(partBuf, s.MaxShaftAngleDeg);
            }
        }

        WriteU32(sockBuf, static_cast<uint32_t>(d.SocketLinks.size()));
        for (const auto& l : d.SocketLinks) {
            WriteStr(sockBuf, l.ParentPartId);
            WriteStr(sockBuf, l.ParentSocketName);
            WriteStr(sockBuf, l.ChildPartId);
            WriteStr(sockBuf, l.ChildSocketName);
            WriteU8(sockBuf, l.Articulated ? 1u : 0u);
            WriteU8(sockBuf, l.JointKind);
        }

        WriteU32(shftBuf, static_cast<uint32_t>(d.ShaftLinks.size()));
        for (const auto& s : d.ShaftLinks) {
            WriteStr(shftBuf, s.SourcePartId);
            WriteStr(shftBuf, s.SourceSocketName);
            WriteStr(shftBuf, s.TargetPartId);
            WriteStr(shftBuf, s.TargetSocketName);
            WriteF32(shftBuf, s.MaxTorqueNm);
            WriteF32(shftBuf, s.MaxAngleDeg);
            WriteF32(shftBuf, s.MaxStretchMeters);
        }

        WriteU32(wireBuf, static_cast<uint32_t>(d.WireLinks.size()));
        for (const auto& w : d.WireLinks) {
            WriteStr(wireBuf, w.SourcePartId);
            WriteStr(wireBuf, w.TargetPartId);
            WriteU8(wireBuf, w.ChannelKind);
            WriteU8(wireBuf, w.AuxChannel);
        }

        WriteU32(pipeBuf, static_cast<uint32_t>(d.PipeLinks.size()));
        for (const auto& p : d.PipeLinks) {
            WriteStr(pipeBuf, p.TankPartId);
            WriteStr(pipeBuf, p.ConsumerPartId);
            WriteU8(pipeBuf, p.ResourceKind);
            WriteF32(pipeBuf, p.MaxFlowRate);
        }

        auto makeSec = [](const char cc[4], std::vector<u8>&& data) {
            SectionedBinaryWriter::SectionInput s{};
            std::memcpy(s.FourCC, cc, 4);
            s.SchemaVersion = kBinaryVersion;
            s.Flags = KTDC_SECTION_MANDATORY;
            s.Data = std::move(data);
            return s;
        };
        std::vector<SectionedBinaryWriter::SectionInput> sections;
        sections.push_back(makeSec("PART", std::move(partBuf)));
        sections.push_back(makeSec("SOCK", std::move(sockBuf)));
        sections.push_back(makeSec("SHFT", std::move(shftBuf)));
        sections.push_back(makeSec("WIRE", std::move(wireBuf)));
        sections.push_back(makeSec("PIPE", std::move(pipeBuf)));
        SHA256Digest productKey{};
        return SectionedBinaryWriter::Serialize("VBLP", productKey, sections, outBytes, 0u, outError);
    }

    bool VehicleBlueprintCodec::DecodeBinary(const u8* bytes,
                                             size_t byteCount,
                                             VehicleBlueprintData& outData,
                                             std::string* outError) {
        if (!bytes || byteCount == 0u) return SetErr(outError, "Empty KTDC VBLP buffer");
        SectionedBinaryReader reader;
        if (!reader.Parse(std::span<const uint8_t>(bytes, byteCount), "VBLP", outError)) return false;

        std::span<const uint8_t> partSec, sockSec, shftSec, wireSec, pipeSec;
        if (reader.ReadSection("PART", kBinaryVersion, partSec, outError) != SectionedBinaryReader::SectionReadStatus::Ok ||
            reader.ReadSection("SOCK", kBinaryVersion, sockSec, outError) != SectionedBinaryReader::SectionReadStatus::Ok ||
            reader.ReadSection("SHFT", kBinaryVersion, shftSec, outError) != SectionedBinaryReader::SectionReadStatus::Ok ||
            reader.ReadSection("WIRE", kBinaryVersion, wireSec, outError) != SectionedBinaryReader::SectionReadStatus::Ok ||
            reader.ReadSection("PIPE", kBinaryVersion, pipeSec, outError) != SectionedBinaryReader::SectionReadStatus::Ok) {
            return false;
        }

        VehicleBlueprintData d{};
        {
            ByteCursor c{ partSec.data(), partSec.size(), 0u };
            uint32_t ver = 0u, partCount = 0u;
            if (!c.ReadU32(ver) || ver != kBinaryVersion || !c.ReadStr(d.Name) ||
                !c.ReadU32(d.SchemaVersion) || !c.ReadStr(d.SoundCuePath) ||
                !c.ReadStr(d.VfxPresetPath) || !c.ReadU32(partCount) || partCount > 1024u) {
                return SetErr(outError, "Invalid KTDC VBLP PART header");
            }
            d.Parts.reserve(partCount);
            for (uint32_t i = 0u; i < partCount; ++i) {
                VehicleBlueprintPart p{};
                uint32_t sockCount = 0u;
                if (!c.ReadStr(p.PartId) || !c.ReadStr(p.PrefabPath) || !c.ReadStr(p.PartRole) ||
                    !c.ReadVec3(p.LocalPosition) || !c.ReadQuat(p.LocalRotation) ||
                    !c.ReadF32(p.MassKg) || !c.ReadVec3(p.HalfExtents) ||
                    !c.ReadU32(sockCount) || sockCount > 256u) {
                    return SetErr(outError, "Truncated KTDC VBLP PART entry");
                }
                p.Sockets.reserve(sockCount);
                for (uint32_t j = 0u; j < sockCount; ++j) {
                    MountSocketDef s{};
                    uint8_t cat = 0u, gen = 0u, tier = 0u;
                    if (!c.ReadU64(s.SocketId) || !c.ReadStr(s.Name) ||
                        !c.ReadU8(cat) || !c.ReadU8(gen) || !c.ReadU8(tier) ||
                        !c.ReadVec3(s.Offset) || !c.ReadQuat(s.Rotation) ||
                        !c.ReadF32(s.BreakImpulseThreshold) || !c.ReadF32(s.MaxShaftAngleDeg)) {
                        return SetErr(outError, "Truncated KTDC VBLP socket entry");
                    }
                    s.Category = static_cast<MountSocketCategory>(cat);
                    s.Gender = static_cast<MountSocketGender>(gen);
                    s.SizeTier = static_cast<MountSocketSizeTier>(tier);
                    p.Sockets.push_back(std::move(s));
                }
                d.Parts.push_back(std::move(p));
            }
        }
        {
            ByteCursor c{ sockSec.data(), sockSec.size(), 0u };
            uint32_t n = 0u;
            if (!c.ReadU32(n) || n > 4096u) return SetErr(outError, "Invalid KTDC VBLP SOCK section");
            d.SocketLinks.reserve(n);
            for (uint32_t i = 0u; i < n; ++i) {
                VehicleBlueprintSocketLink l{};
                uint8_t art = 0u;
                if (!c.ReadStr(l.ParentPartId) || !c.ReadStr(l.ParentSocketName) ||
                    !c.ReadStr(l.ChildPartId) || !c.ReadStr(l.ChildSocketName) ||
                    !c.ReadU8(art) || !c.ReadU8(l.JointKind)) {
                    return SetErr(outError, "Truncated KTDC VBLP SOCK entry");
                }
                l.Articulated = (art != 0u);
                d.SocketLinks.push_back(std::move(l));
            }
        }
        {
            ByteCursor c{ shftSec.data(), shftSec.size(), 0u };
            uint32_t n = 0u;
            if (!c.ReadU32(n) || n > 4096u) return SetErr(outError, "Invalid KTDC VBLP SHFT section");
            d.ShaftLinks.reserve(n);
            for (uint32_t i = 0u; i < n; ++i) {
                VehicleBlueprintShaftLink s{};
                if (!c.ReadStr(s.SourcePartId) || !c.ReadStr(s.SourceSocketName) ||
                    !c.ReadStr(s.TargetPartId) || !c.ReadStr(s.TargetSocketName) ||
                    !c.ReadF32(s.MaxTorqueNm) || !c.ReadF32(s.MaxAngleDeg) || !c.ReadF32(s.MaxStretchMeters)) {
                    return SetErr(outError, "Truncated KTDC VBLP SHFT entry");
                }
                d.ShaftLinks.push_back(std::move(s));
            }
        }
        {
            ByteCursor c{ wireSec.data(), wireSec.size(), 0u };
            uint32_t n = 0u;
            if (!c.ReadU32(n) || n > 4096u) return SetErr(outError, "Invalid KTDC VBLP WIRE section");
            d.WireLinks.reserve(n);
            for (uint32_t i = 0u; i < n; ++i) {
                VehicleBlueprintWireLink w{};
                if (!c.ReadStr(w.SourcePartId) || !c.ReadStr(w.TargetPartId) ||
                    !c.ReadU8(w.ChannelKind) || !c.ReadU8(w.AuxChannel)) {
                    return SetErr(outError, "Truncated KTDC VBLP WIRE entry");
                }
                d.WireLinks.push_back(std::move(w));
            }
        }
        {
            ByteCursor c{ pipeSec.data(), pipeSec.size(), 0u };
            uint32_t n = 0u;
            if (!c.ReadU32(n) || n > 4096u) return SetErr(outError, "Invalid KTDC VBLP PIPE section");
            d.PipeLinks.reserve(n);
            for (uint32_t i = 0u; i < n; ++i) {
                VehicleBlueprintPipeLink p{};
                if (!c.ReadStr(p.TankPartId) || !c.ReadStr(p.ConsumerPartId) ||
                    !c.ReadU8(p.ResourceKind) || !c.ReadF32(p.MaxFlowRate)) {
                    return SetErr(outError, "Truncated KTDC VBLP PIPE entry");
                }
                d.PipeLinks.push_back(std::move(p));
            }
        }

        if (!Validate(d, outError)) return false;
        outData = std::move(d);
        return true;
    }

    bool VehicleBlueprintCodec::LoadFromVFS(std::string_view vfsOrPath,
                                            VehicleBlueprintData& outData,
                                            std::string* outError) {
        if (vfsOrPath.empty()) return SetErr(outError, "Empty VehicleBlueprint path");
        const std::filesystem::path rel = PathFromUtf8(vfsOrPath);
        const std::filesystem::path resolved = FileSystem::ResolveAssetPath(rel);
        const std::filesystem::path loadPath = (!resolved.empty() && FileSystem::Exists(resolved)) ? resolved : rel;
        const std::vector<u8> bytes = FileSystem::ReadBinaryFile(loadPath);
        if (bytes.empty()) return SetErr(outError, "VehicleBlueprint not found: " + std::string(vfsOrPath));
        if (bytes.size() >= 12u &&
            std::memcmp(bytes.data(), "KTDC", 4) == 0 &&
            std::memcmp(bytes.data() + 8, "VBLP", 4) == 0) {
            return DecodeBinary(bytes.data(), bytes.size(), outData, outError);
        }
        return ParseText(std::string_view(reinterpret_cast<const char*>(bytes.data()), bytes.size()),
                         outData, outError);
    }

    bool VehicleBlueprintCodec::MigrateLegacyVehicleV1(const std::string& chassisPayload,
                                                       const std::vector<std::string>& wheelPayloads,
                                                       VehicleBlueprintData& outBlueprint,
                                                       std::string* outError) {
        std::istringstream cin(chassisPayload);
        cin.imbue(std::locale::classic());
        std::string tag;
        glm::vec3 halfExt{ 0.9f, 0.25f, 2.0f }, comOff{ 0.0f };
        float mass = 1500.0f, maxTorque = 500.0f, minRpm = 1000.0f, maxRpm = 7000.0f;
        float maxSteer = 35.0f, maxBrake = 3000.0f, maxHandbrake = 6000.0f;
        int fwd = 1;
        uint64_t wheelIds[4]{};
        if (!(cin >> tag) || tag != "chassis-v1" ||
            !(cin >> halfExt.x >> halfExt.y >> halfExt.z >> mass
                  >> comOff.x >> comOff.y >> comOff.z
                  >> maxTorque >> minRpm >> maxRpm >> maxSteer
                  >> maxBrake >> maxHandbrake >> fwd
                  >> wheelIds[0] >> wheelIds[1] >> wheelIds[2] >> wheelIds[3])) {
            return SetErr(outError, "Invalid legacy chassis-v1 payload");
        }

        VehicleBlueprintData bp{};
        bp.Name = "MigratedVehicleV1";
        bp.SchemaVersion = 1u;

        VehicleBlueprintPart chassis{};
        chassis.PartId = "chassis";
        chassis.PartRole = "Chassis";
        chassis.LocalPosition = glm::vec3(0.0f);
        chassis.LocalRotation = glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
        chassis.MassKg = mass;
        chassis.HalfExtents = halfExt;
        bp.Parts.push_back(std::move(chassis));

        for (size_t i = 0u; i < wheelPayloads.size(); ++i) {
            std::istringstream win(wheelPayloads[i]);
            win.imbue(std::locale::classic());
            std::string wTag;
            uint64_t chassisId = 0u;
            uint32_t wIdx = 0u;
            glm::vec3 offset{ 0.0f };
            float radius = 0.35f, width = 0.25f, sMin = 0.15f, sMax = 0.45f;
            float sFreq = 2.5f, sDamp = 0.6f, bRatio = 1.0f, hbRatio = 0.0f;
            int canSteer = 0, isDriven = 1;
            if (!(win >> wTag) || wTag != "wheel-v1" ||
                !(win >> chassisId >> wIdx >> offset.x >> offset.y >> offset.z
                      >> radius >> width >> sMin >> sMax >> sFreq >> sDamp
                      >> canSteer >> isDriven >> bRatio >> hbRatio)) {
                return SetErr(outError, "Invalid legacy wheel-v1 payload at index " + std::to_string(i));
            }
            const std::string sockName = "hub_" + std::to_string(wIdx);
            const std::string partId = "wheel_" + std::to_string(wIdx);

            MountSocketDef cSock{};
            cSock.Name = sockName;
            cSock.SocketId = ComputeMountSocketId(sockName);
            cSock.Category = MountSocketCategory::WheelHub;
            cSock.Gender = MountSocketGender::Female;
            cSock.SizeTier = MountSocketSizeTier::Standard;
            cSock.Offset = offset;
            bp.Parts[0].Sockets.push_back(cSock);

            VehicleBlueprintPart wp{};
            wp.PartId = partId;
            wp.PartRole = "Wheel";
            wp.LocalPosition = offset;
            wp.LocalRotation = glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
            wp.MassKg = 25.0f;
            wp.HalfExtents = glm::vec3(width * 0.5f, radius, radius);
            MountSocketDef wSock{};
            wSock.Name = "mount";
            wSock.SocketId = ComputeMountSocketId("mount");
            wSock.Category = MountSocketCategory::WheelHub;
            wSock.Gender = MountSocketGender::Male;
            wSock.SizeTier = MountSocketSizeTier::Standard;
            wp.Sockets.push_back(wSock);
            bp.Parts.push_back(std::move(wp));

            bp.SocketLinks.push_back({ "chassis", sockName, partId, "mount", false, 0u });
            if (isDriven != 0 || fwd != 0) {
                bp.ShaftLinks.push_back({ "chassis", sockName, partId, "mount", maxTorque * 2.0f, 35.0f, 0.25f });
            }
        }

        if (!Validate(bp, outError)) return false;
        outBlueprint = std::move(bp);
        return true;
    }

} // namespace Kite
