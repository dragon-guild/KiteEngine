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

#include <Kite/AirfoilProfile.hpp>
#include <Kite/AssetDSL.hpp>
#include <Kite/FileSystem.hpp>
#include <Kite/Path.hpp>
#include <Kite/SectionedBinaryContainer.hpp>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <iomanip>
#include <locale>
#include <span>
#include <sstream>

namespace Kite {
namespace {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kDegToRad = kPi / 180.0f;

bool SetErr(std::string* outError, std::string msg) {
    if (outError) *outError = std::move(msg);
    return false;
}

std::string StripFileIdentity(std::string_view source) {
    if (source.rfind("# KiteFileIdentity:", 0) == 0) {
        const size_t nl = source.find('\n');
        return (nl == std::string_view::npos) ? std::string{} : std::string(source.substr(nl + 1u));
    }
    return std::string(source);
}

std::string FormatFloat(float v) {
    std::ostringstream ss;
    ss.imbue(std::locale::classic());
    ss << std::setprecision(6) << v;
    std::string s = ss.str();
    return (s == "-0") ? "0" : s;
}

void WriteU8(std::vector<u8>& buf, uint8_t v) { buf.push_back(v); }
void WriteU32(std::vector<u8>& buf, uint32_t v) {
    const size_t pos = buf.size();
    buf.resize(pos + sizeof(v));
    std::memcpy(buf.data() + pos, &v, sizeof(v));
}
void WriteF32(std::vector<u8>& buf, float v) {
    const size_t pos = buf.size();
    buf.resize(pos + sizeof(v));
    std::memcpy(buf.data() + pos, &v, sizeof(v));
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
    bool ReadF32(float& out) noexcept { return ReadBytes(&out, sizeof(out)); }
    bool ReadStr(std::string& out) {
        uint32_t len = 0u;
        if (!ReadU32(len) || Pos + len > Size || len > (1u << 20)) return false;
        out.assign(reinterpret_cast<const char*>(Data + Pos), len);
        Pos += len;
        return true;
    }
};

float WrapAngleDeg180(float deg) noexcept {
    if (!std::isfinite(deg)) return 0.0f;
    float w = std::fmod(deg + 180.0f, 360.0f);
    if (w < 0.0f) w += 360.0f;
    return w - 180.0f;
}

std::vector<AirfoilPolarPoint> GenerateAnalytical360Polars(float clSlopePerRad,
                                                           float zeroLiftDeg,
                                                           float clMax,
                                                           float stallDeg,
                                                           float cdMin,
                                                           float cdMaxFlatPlate,
                                                           float cm0) {
    static constexpr float kSampleAngles[] = {
        -180.0f, -165.0f, -145.0f, -120.0f, -90.0f, -60.0f, -35.0f, -24.0f, -18.0f,
        -15.0f, -12.0f, -8.0f, -4.0f, 0.0f, 4.0f, 8.0f, 12.0f, 15.0f, 18.0f, 24.0f,
        35.0f, 60.0f, 90.0f, 120.0f, 145.0f, 165.0f, 180.0f
    };
    std::vector<AirfoilPolarPoint> pts;
    pts.reserve(sizeof(kSampleAngles) / sizeof(kSampleAngles[0]));
    for (float alphaDeg : kSampleAngles) {
        const float effRad = (alphaDeg - zeroLiftDeg) * kDegToRad;
        const float absEffDeg = std::fabs(alphaDeg - zeroLiftDeg);
        // Smooth blend between thin-airfoil linear regime and Viterna post-stall flat plate.
        const float linCl = std::clamp(clSlopePerRad * std::sin(effRad), -clMax, clMax);
        const float flatCl = 1.05f * std::sin(2.0f * effRad);
        const float stallSpan = std::max(4.0f, stallDeg * 0.45f);
        const float blend = std::clamp((absEffDeg - stallDeg) / stallSpan, 0.0f, 1.0f);
        const float cl = linCl * (1.0f - blend) + flatCl * blend;

        const float sinA = std::sin(effRad);
        const float cd = std::max(0.002f, cdMin + (cdMaxFlatPlate - cdMin) * sinA * sinA +
                                          (blend * 0.14f * std::fabs(sinA)));
        const float cm = cm0 - 0.12f * std::sin(effRad) * blend - 0.03f * sinA;
        pts.push_back({ alphaDeg, cl, cd, cm });
    }
    return pts;
}

} // namespace

const char* AirfoilPresetIdToString(AirfoilPresetId preset) noexcept {
    switch (preset) {
        case AirfoilPresetId::NACA_0012:        return "NACA_0012";
        case AirfoilPresetId::NACA_2412:        return "NACA_2412";
        case AirfoilPresetId::Clark_Y:          return "Clark_Y";
        case AirfoilPresetId::Delta_Supersonic: return "Delta_Supersonic";
        case AirfoilPresetId::Rotor_NACA_23012: return "Rotor_NACA_23012";
        case AirfoilPresetId::Custom:
        default:                                return "Custom";
    }
}

bool AirfoilPresetIdFromString(std::string_view text, AirfoilPresetId& outPreset) noexcept {
    if (text == "NACA_0012")        { outPreset = AirfoilPresetId::NACA_0012; return true; }
    if (text == "NACA_2412")        { outPreset = AirfoilPresetId::NACA_2412; return true; }
    if (text == "Clark_Y")          { outPreset = AirfoilPresetId::Clark_Y; return true; }
    if (text == "Delta_Supersonic") { outPreset = AirfoilPresetId::Delta_Supersonic; return true; }
    if (text == "Rotor_NACA_23012") { outPreset = AirfoilPresetId::Rotor_NACA_23012; return true; }
    if (text == "Custom")           { outPreset = AirfoilPresetId::Custom; return true; }
    return false;
}

bool AirfoilProfileCodec::Validate(const AirfoilProfileData& data, std::string* outError) {
    if (data.Name.empty()) return SetErr(outError, "AirfoilProfile name must not be empty");
    if (!std::isfinite(data.StallAngleDeg) || data.StallAngleDeg <= 0.0f || data.StallAngleDeg > 60.0f) {
        return SetErr(outError, "AirfoilProfile StallAngleDeg must be in (0, 60]");
    }
    if (!std::isfinite(data.FlapClSlope) || data.FlapClSlope < 0.0f || data.FlapClSlope > 10.0f) {
        return SetErr(outError, "AirfoilProfile FlapClSlope must be finite and in [0, 10]");
    }
    if (!std::isfinite(data.MachCrit) || data.MachCrit <= 0.1f || data.MachCrit > 3.0f) {
        return SetErr(outError, "AirfoilProfile MachCrit must be finite and in (0.1, 3.0]");
    }
    if (!std::isfinite(data.ZeroLiftAlphaDeg) || std::fabs(data.ZeroLiftAlphaDeg) > 25.0f) {
        return SetErr(outError, "AirfoilProfile ZeroLiftAlphaDeg must be finite and in [-25, 25]");
    }
    if (data.Polars.size() < 3u) {
        return SetErr(outError, "AirfoilProfile requires at least 3 polar points");
    }
    if (data.Polars.front().AlphaDeg > -179.9f || data.Polars.back().AlphaDeg < 179.9f) {
        return SetErr(outError, "AirfoilProfile polar table must span [-180, +180] degrees");
    }
    for (size_t i = 0u; i < data.Polars.size(); ++i) {
        const auto& p = data.Polars[i];
        if (!std::isfinite(p.AlphaDeg) || !std::isfinite(p.Cl) || !std::isfinite(p.Cd) || !std::isfinite(p.Cm)) {
            return SetErr(outError, "AirfoilProfile polar point contains NaN or Inf");
        }
        if (p.Cd < 0.0f) {
            return SetErr(outError, "AirfoilProfile polar Cd must be >= 0");
        }
        if (i > 0u && p.AlphaDeg <= data.Polars[i - 1u].AlphaDeg) {
            return SetErr(outError, "AirfoilProfile polar AlphaDeg values must be strictly increasing");
        }
    }
    return true;
}

std::string AirfoilProfileCodec::SerializeText(const AirfoilProfileData& d) {
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out << "AirfoilProfile {\n"
        << "    name: " << AssetDSL::QuoteString(d.Name) << "\n"
        << "    schemaVersion: " << d.SchemaVersion << "\n"
        << "    preset: " << AssetDSL::QuoteString(AirfoilPresetIdToString(d.PresetKind)) << "\n"
        << "    stallAngleDeg: " << FormatFloat(d.StallAngleDeg) << "\n"
        << "    flapClSlope: " << FormatFloat(d.FlapClSlope) << "\n"
        << "    machCrit: " << FormatFloat(d.MachCrit) << "\n"
        << "    zeroLiftAlphaDeg: " << FormatFloat(d.ZeroLiftAlphaDeg) << "\n";
    for (const auto& p : d.Polars) {
        out << "    Polar { alphaDeg: " << FormatFloat(p.AlphaDeg)
            << " cl: " << FormatFloat(p.Cl)
            << " cd: " << FormatFloat(p.Cd)
            << " cm: " << FormatFloat(p.Cm) << " }\n";
    }
    out << "}\n";
    return out.str();
}

bool AirfoilProfileCodec::ParseText(std::string_view source,
                                    AirfoilProfileData& outData,
                                    std::string* outError) {
    AssetDocument doc{};
    std::string err;
    if (!AssetDSL::ParseSource(StripFileIdentity(source), doc, &err) || !doc.Root) {
        return SetErr(outError, err.empty() ? "Invalid AirfoilProfile DSL document" : err);
    }
    if (doc.Kind != AssetKind::AirfoilProfile) {
        return SetErr(outError, "Expected AirfoilProfile root block");
    }
    AirfoilProfileData d{};
    d.Name = doc.Root->GetString("name", "");
    d.SchemaVersion = doc.Root->GetUInt("schemaVersion", 1u);
    AirfoilPresetIdFromString(doc.Root->GetString("preset", "Custom"), d.PresetKind);
    d.StallAngleDeg = doc.Root->GetFloat("stallAngleDeg", 15.0f);
    d.FlapClSlope = doc.Root->GetFloat("flapClSlope", 1.15f);
    d.MachCrit = doc.Root->GetFloat("machCrit", 0.72f);
    d.ZeroLiftAlphaDeg = doc.Root->GetFloat("zeroLiftAlphaDeg", 0.0f);

    for (const auto& child : doc.Root->Children) {
        if (!child || child->Type != "Polar") continue;
        AirfoilPolarPoint p{};
        p.AlphaDeg = child->GetFloat("alphaDeg", 0.0f);
        p.Cl = child->GetFloat("cl", 0.0f);
        p.Cd = child->GetFloat("cd", 0.0f);
        p.Cm = child->GetFloat("cm", 0.0f);
        d.Polars.push_back(p);
    }
    if (!Validate(d, outError)) return false;
    outData = std::move(d);
    return true;
}

bool AirfoilProfileCodec::SaveTextFile(const std::filesystem::path& path,
                                       const AirfoilProfileData& data,
                                       std::string* outError) {
    if (!Validate(data, outError)) return false;
    return FileSystem::WriteTextFile(path, SerializeText(data));
}

bool AirfoilProfileCodec::LoadTextFile(const std::filesystem::path& path,
                                       AirfoilProfileData& outData,
                                       std::string* outError) {
    if (!std::filesystem::is_regular_file(path)) {
        return SetErr(outError, "AirfoilProfile file not found: " + path.generic_string());
    }
    return ParseText(FileSystem::ReadTextFile(path), outData, outError);
}

bool AirfoilProfileCodec::EncodeBinary(const AirfoilProfileData& data,
                                       std::vector<u8>& outBytes,
                                       std::string* outError) {
    outBytes.clear();
    if (!Validate(data, outError)) return false;

    std::vector<u8> polr;
    WriteStr(polr, data.Name);
    WriteU32(polr, data.SchemaVersion);
    WriteU8(polr, static_cast<uint8_t>(data.PresetKind));
    WriteF32(polr, data.StallAngleDeg);
    WriteF32(polr, data.FlapClSlope);
    WriteF32(polr, data.MachCrit);
    WriteF32(polr, data.ZeroLiftAlphaDeg);
    WriteU32(polr, static_cast<uint32_t>(data.Polars.size()));
    for (const auto& p : data.Polars) {
        WriteF32(polr, p.AlphaDeg);
        WriteF32(polr, p.Cl);
        WriteF32(polr, p.Cd);
        WriteF32(polr, p.Cm);
    }

    SectionedBinaryWriter::SectionInput sec{};
    std::memcpy(sec.FourCC, "POLR", 4u);
    sec.SchemaVersion = kBinaryVersion;
    sec.Flags = KTDC_SECTION_MANDATORY;
    sec.Data = std::move(polr);

    const std::vector<SectionedBinaryWriter::SectionInput> secs{ sec };
    return SectionedBinaryWriter::Serialize(kContainerFourCC, {}, secs, outBytes, 0u, outError);
}

bool AirfoilProfileCodec::DecodeBinary(const u8* bytes,
                                       size_t size,
                                       AirfoilProfileData& outData,
                                       std::string* outError) {
    if (!bytes || size == 0u) return SetErr(outError, "Empty AirfoilProfile binary payload");
    SectionedBinaryReader reader;
    if (!reader.Parse(std::span<const u8>(bytes, size), kContainerFourCC, outError)) {
        return false;
    }
    std::span<const u8> secSpan;
    if (reader.ReadSection("POLR", kBinaryVersion, secSpan, outError) !=
        SectionedBinaryReader::SectionReadStatus::Ok) {
        return SetErr(outError, "AirfoilProfile KTDC AFOL missing POLR section");
    }
    ByteCursor cur{ secSpan.data(), secSpan.size(), 0u };
    AirfoilProfileData d{};
    uint8_t presetByte = 0u;
    uint32_t count = 0u;
    if (!cur.ReadStr(d.Name) || !cur.ReadU32(d.SchemaVersion) || !cur.ReadU8(presetByte) ||
        !cur.ReadF32(d.StallAngleDeg) || !cur.ReadF32(d.FlapClSlope) ||
        !cur.ReadF32(d.MachCrit) || !cur.ReadF32(d.ZeroLiftAlphaDeg) || !cur.ReadU32(count) ||
        count > 4096u) {
        return SetErr(outError, "Corrupt AirfoilProfile POLR header");
    }
    d.PresetKind = (presetByte <= static_cast<uint8_t>(AirfoilPresetId::Rotor_NACA_23012))
        ? static_cast<AirfoilPresetId>(presetByte) : AirfoilPresetId::Custom;
    d.Polars.resize(count);
    for (uint32_t i = 0u; i < count; ++i) {
        if (!cur.ReadF32(d.Polars[i].AlphaDeg) || !cur.ReadF32(d.Polars[i].Cl) ||
            !cur.ReadF32(d.Polars[i].Cd) || !cur.ReadF32(d.Polars[i].Cm)) {
            return SetErr(outError, "Truncated AirfoilProfile POLR entry");
        }
    }
    if (!Validate(d, outError)) return false;
    outData = std::move(d);
    return true;
}

bool AirfoilProfileCodec::LoadFromVFS(std::string_view vfsOrPath,
                                      AirfoilProfileData& outData,
                                      std::string* outError) {
    if (vfsOrPath.empty()) return SetErr(outError, "Empty AirfoilProfile path");
    const std::filesystem::path rel = PathFromUtf8(vfsOrPath);
    const std::filesystem::path resolved = FileSystem::ResolveAssetPath(rel);
    const std::filesystem::path loadPath = (!resolved.empty() && FileSystem::Exists(resolved)) ? resolved : rel;
    const std::vector<u8> bytes = FileSystem::ReadBinaryFile(loadPath);
    if (bytes.empty()) return SetErr(outError, "AirfoilProfile not found: " + std::string(vfsOrPath));
    if (bytes.size() >= 12u &&
        std::memcmp(bytes.data(), "KTDC", 4u) == 0 &&
        std::memcmp(bytes.data() + 8u, "AFOL", 4u) == 0) {
        return DecodeBinary(bytes.data(), bytes.size(), outData, outError);
    }
    const std::string_view text(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    return ParseText(text, outData, outError);
}

void AirfoilProfileCodec::EvaluatePolar(const AirfoilProfileData& data,
                                        float alphaDeg,
                                        float mach,
                                        float flapRad,
                                        float& outCl,
                                        float& outCd,
                                        float& outCm) noexcept {
    outCl = 0.0f;
    outCd = 0.02f;
    outCm = 0.0f;
    if (data.Polars.size() < 2u) return;

    const float a = WrapAngleDeg180(alphaDeg);
    float cl = data.Polars.front().Cl;
    float cd = data.Polars.front().Cd;
    float cm = data.Polars.front().Cm;

    if (a >= data.Polars.back().AlphaDeg) {
        cl = data.Polars.back().Cl;
        cd = data.Polars.back().Cd;
        cm = data.Polars.back().Cm;
    } else if (a > data.Polars.front().AlphaDeg) {
        const auto hi = std::lower_bound(
            data.Polars.begin(), data.Polars.end(), a,
            [](const AirfoilPolarPoint& pt, float val) { return pt.AlphaDeg < val; });
        const auto lo = (hi == data.Polars.begin()) ? hi : (hi - 1);
        const float span = std::max(1e-5f, hi->AlphaDeg - lo->AlphaDeg);
        const float t = std::clamp((a - lo->AlphaDeg) / span, 0.0f, 1.0f);
        cl = lo->Cl + (hi->Cl - lo->Cl) * t;
        cd = lo->Cd + (hi->Cd - lo->Cd) * t;
        cm = lo->Cm + (hi->Cm - lo->Cm) * t;
    }

    // Flap increment attenuated post-stall.
    const float absA = std::fabs(a);
    const float flapEff = std::clamp(1.0f - (absA - data.StallAngleDeg) / 25.0f, 0.15f, 1.0f);
    cl += data.FlapClSlope * flapRad * flapEff;
    cd += 0.045f * flapRad * flapRad + 0.02f * std::fabs(flapRad);
    cm -= 0.14f * flapRad * flapEff;

    // Prandtl-Glauert subsonic compressibility + transonic drag divergence.
    const float m = std::clamp(std::isfinite(mach) ? mach : 0.0f, 0.0f, 2.5f);
    const float pgDenom = (m < 0.85f) ? std::sqrt(std::max(0.25f, 1.0f - m * m))
                                      : std::sqrt(std::max(0.25f, m * m - 1.0f));
    const float compScale = std::clamp(1.0f / pgDenom, 1.0f, 1.65f);
    cl *= compScale;
    if (m > data.MachCrit) {
        const float dm = std::min(m - data.MachCrit, 0.6f);
        cd += 0.85f * dm * dm;
    }

    outCl = std::isfinite(cl) ? cl : 0.0f;
    outCd = (std::isfinite(cd) && cd >= 0.0f) ? cd : 0.02f;
    outCm = std::isfinite(cm) ? cm : 0.0f;
}

bool AirfoilProfileCodec::CreateCanonicalPreset(std::string_view presetName,
                                                AirfoilProfileData& outData) noexcept {
    AirfoilPresetId id = AirfoilPresetId::Custom;
    if (!AirfoilPresetIdFromString(presetName, id) || id == AirfoilPresetId::Custom) {
        return false;
    }
    AirfoilProfileData d{};
    d.Name = std::string(presetName);
    d.SchemaVersion = 1u;
    d.PresetKind = id;
    switch (id) {
        case AirfoilPresetId::NACA_0012:
            d.StallAngleDeg = 15.0f; d.FlapClSlope = 1.10f; d.MachCrit = 0.72f; d.ZeroLiftAlphaDeg = 0.0f;
            d.Polars = GenerateAnalytical360Polars(5.7f, 0.0f, 1.45f, 15.0f, 0.008f, 1.28f, 0.0f);
            break;
        case AirfoilPresetId::NACA_2412:
            d.StallAngleDeg = 16.0f; d.FlapClSlope = 1.25f; d.MachCrit = 0.70f; d.ZeroLiftAlphaDeg = -2.1f;
            d.Polars = GenerateAnalytical360Polars(5.8f, -2.1f, 1.62f, 16.0f, 0.009f, 1.32f, -0.045f);
            break;
        case AirfoilPresetId::Clark_Y:
            d.StallAngleDeg = 17.0f; d.FlapClSlope = 1.35f; d.MachCrit = 0.65f; d.ZeroLiftAlphaDeg = -3.5f;
            d.Polars = GenerateAnalytical360Polars(5.9f, -3.5f, 1.78f, 17.0f, 0.011f, 1.36f, -0.065f);
            break;
        case AirfoilPresetId::Delta_Supersonic:
            d.StallAngleDeg = 22.0f; d.FlapClSlope = 0.90f; d.MachCrit = 0.92f; d.ZeroLiftAlphaDeg = 0.0f;
            d.Polars = GenerateAnalytical360Polars(3.2f, 0.0f, 1.18f, 22.0f, 0.014f, 1.18f, 0.0f);
            break;
        case AirfoilPresetId::Rotor_NACA_23012:
            d.StallAngleDeg = 15.5f; d.FlapClSlope = 1.05f; d.MachCrit = 0.78f; d.ZeroLiftAlphaDeg = -1.2f;
            d.Polars = GenerateAnalytical360Polars(6.0f, -1.2f, 1.56f, 15.5f, 0.0075f, 1.26f, -0.012f);
            break;
        default:
            return false;
    }
    outData = std::move(d);
    return true;
}

} // namespace Kite
