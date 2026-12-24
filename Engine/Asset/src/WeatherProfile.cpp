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

#include <Kite/WeatherProfile.hpp>
#include <Kite/AssetDSL.hpp>
#include <Kite/FileSystem.hpp>
#include <Kite/Path.hpp>
#include <Kite/SectionedBinaryContainer.hpp>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <iomanip>
#include <locale>
#include <sstream>

namespace Kite {
namespace {

    constexpr float kPi = 3.14159265358979323846f;
    constexpr float kRadToDeg = 180.0f / kPi;
    constexpr float kDegToRad = kPi / 180.0f;

    bool SetErr(std::string* outError, std::string msg) {
        if (outError) *outError = std::move(msg);
        return false;
    }

    bool IsFiniteVec3(const glm::vec3& v) noexcept {
        return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
    }

    bool IsFiniteVec4(const glm::vec4& v) noexcept {
        return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z) && std::isfinite(v.w);
    }

    float Smoothstep01(float t) noexcept {
        const float x = std::clamp(t, 0.0f, 1.0f);
        return x * x * (3.0f - 2.0f * x);
    }

    std::string FormatFloat(float v) {
        std::ostringstream ss;
        ss.imbue(std::locale::classic());
        ss << std::setprecision(6) << v;
        std::string s = ss.str();
        return (s == "-0") ? "0" : s;
    }

    std::string StripFileIdentity(std::string_view source) {
        if (source.rfind("# KiteFileIdentity:", 0) == 0) {
            const size_t nl = source.find('\n');
            if (nl == std::string_view::npos) return {};
            return std::string(source.substr(nl + 1));
        }
        return std::string(source);
    }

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

    void WriteVec3(std::vector<u8>& buf, const glm::vec3& v) {
        WriteF32(buf, v.x);
        WriteF32(buf, v.y);
        WriteF32(buf, v.z);
    }

    void WriteVec4(std::vector<u8>& buf, const glm::vec4& v) {
        WriteF32(buf, v.x);
        WriteF32(buf, v.y);
        WriteF32(buf, v.z);
        WriteF32(buf, v.w);
    }

    void WriteStr(std::vector<u8>& buf, const std::string& s) {
        const uint32_t len = static_cast<uint32_t>(s.size());
        WriteU32(buf, len);
        if (len > 0u) {
            const size_t pos = buf.size();
            buf.resize(pos + len);
            std::memcpy(buf.data() + pos, s.data(), len);
        }
    }

    struct ByteCursor {
        const u8* Data = nullptr;
        size_t Size = 0;
        size_t Offset = 0;

        bool ReadRaw(void* dst, size_t n) {
            if (Offset + n > Size) return false;
            std::memcpy(dst, Data + Offset, n);
            Offset += n;
            return true;
        }
        bool ReadU32(uint32_t& out) { return ReadRaw(&out, sizeof(out)); }
        bool ReadF32(float& out) { return ReadRaw(&out, sizeof(out)); }
        bool ReadVec3(glm::vec3& out) { return ReadF32(out.x) && ReadF32(out.y) && ReadF32(out.z); }
        bool ReadVec4(glm::vec4& out) { return ReadF32(out.x) && ReadF32(out.y) && ReadF32(out.z) && ReadF32(out.w); }
        bool ReadStr(std::string& out) {
            uint32_t len = 0u;
            if (!ReadU32(len) || Offset + len > Size || len > (1u << 20u)) return false;
            out.assign(reinterpret_cast<const char*>(Data + Offset), len);
            Offset += len;
            return true;
        }
    };

} // namespace

    const char* WeatherPresetToString(WeatherPresetKind preset) noexcept {
        switch (preset) {
            case WeatherPresetKind::Clear:        return "Clear";
            case WeatherPresetKind::PartlyCloudy: return "PartlyCloudy";
            case WeatherPresetKind::Overcast:     return "Overcast";
            case WeatherPresetKind::LightRain:    return "LightRain";
            case WeatherPresetKind::Storm:        return "Storm";
            case WeatherPresetKind::Snow:         return "Snow";
            case WeatherPresetKind::Blizzard:     return "Blizzard";
            case WeatherPresetKind::DenseFog:     return "DenseFog";
            default:                              return "Clear";
        }
    }

    bool WeatherPresetFromString(std::string_view text, WeatherPresetKind& outPreset) noexcept {
        if (text == "Clear")        { outPreset = WeatherPresetKind::Clear; return true; }
        if (text == "PartlyCloudy") { outPreset = WeatherPresetKind::PartlyCloudy; return true; }
        if (text == "Overcast")     { outPreset = WeatherPresetKind::Overcast; return true; }
        if (text == "LightRain")    { outPreset = WeatherPresetKind::LightRain; return true; }
        if (text == "Storm")        { outPreset = WeatherPresetKind::Storm; return true; }
        if (text == "Snow")         { outPreset = WeatherPresetKind::Snow; return true; }
        if (text == "Blizzard")     { outPreset = WeatherPresetKind::Blizzard; return true; }
        if (text == "DenseFog")     { outPreset = WeatherPresetKind::DenseFog; return true; }
        return false;
    }

    WeatherAstroSample WeatherAstronomicalSolver::EvaluateSunAndMoon(float timeOfDayHours,
                                                                       float latitudeDeg,
                                                                       uint32_t dayOfYear) noexcept {
        WeatherAstroSample out{};
        if (!std::isfinite(timeOfDayHours)) timeOfDayHours = 12.0f;
        if (!std::isfinite(latitudeDeg)) latitudeDeg = 35.0f;

        float hours = std::fmod(timeOfDayHours, 24.0f);
        if (hours < 0.0f) hours += 24.0f;

        const float latRad = std::clamp(latitudeDeg, -89.0f, 89.0f) * kDegToRad;
        const float day = static_cast<float>(std::clamp<uint32_t>(dayOfYear, 1u, 366u));

        // Solar declination approximation (Cooper 1969).
        const float declRad = 23.44f * kDegToRad * std::sin(2.0f * kPi * (284.0f + day) / 365.0f);
        const float hourAngleRad = (hours - 12.0f) * 15.0f * kDegToRad;

        const float sinEl = std::clamp(
            std::sin(latRad) * std::sin(declRad) +
            std::cos(latRad) * std::cos(declRad) * std::cos(hourAngleRad),
            -1.0f, 1.0f);
        const float elRad = std::asin(sinEl);
        const float cosEl = std::max(std::cos(elRad), 1e-4f);

        const float sinAz = -std::cos(declRad) * std::sin(hourAngleRad) / cosEl;
        const float cosAz = (std::sin(declRad) - std::sin(latRad) * sinEl) / (std::max(std::cos(latRad), 1e-4f) * cosEl);
        float azDeg = std::atan2(sinAz, cosAz) * kRadToDeg;
        if (azDeg < 0.0f) azDeg += 360.0f;

        out.SunAzimuthDeg = azDeg;
        out.SunElevationDeg = elRad * kRadToDeg;

        // Smooth twilight ramp for sun intensity & Kelvin color temperature.
        const float sunVis = Smoothstep01((out.SunElevationDeg + 6.0f) / 22.0f);
        out.SunIntensityScale = sunVis;
        const float warmFactor = Smoothstep01(out.SunElevationDeg / 28.0f);
        out.SunTemperatureK = 2400.0f + (6500.0f - 2400.0f) * warmFactor;

        // Lunar body sits roughly opposite the solar vector for continuous night illumination.
        out.MoonAzimuthDeg = std::fmod(azDeg + 180.0f, 360.0f);
        out.MoonElevationDeg = -out.SunElevationDeg;
        const float moonVis = Smoothstep01((out.MoonElevationDeg + 4.0f) / 18.0f);
        out.MoonIntensityScale = 0.08f * moonVis;
        out.IsNight = (out.SunElevationDeg < -2.0f);
        return out;
    }

    WeatherProfileData WeatherProfilePresets::CreatePreset(WeatherPresetKind preset) {
        WeatherProfileData d{};
        d.Preset = preset;
        d.Name = WeatherPresetToString(preset);
        switch (preset) {
            case WeatherPresetKind::Clear:
                d.CloudCoverage = 0.18f; d.CloudDensity = 0.025f; d.AtmosphericTurbidity = 0.95f;
                d.FogDensity = 0.004f; d.WindBaseSpeed = 1.8f; d.WindGustStrength = 0.8f;
                break;
            case WeatherPresetKind::PartlyCloudy:
                d.CloudCoverage = 0.45f; d.CloudDensity = 0.042f; d.AtmosphericTurbidity = 1.05f;
                d.FogDensity = 0.008f; d.WindBaseSpeed = 3.2f; d.WindGustStrength = 1.4f;
                break;
            case WeatherPresetKind::Overcast:
                d.CloudCoverage = 0.82f; d.CloudDensity = 0.068f; d.AtmosphericTurbidity = 1.45f;
                d.FogDensity = 0.015f; d.FogColor = { 0.65f, 0.70f, 0.76f };
                d.WindBaseSpeed = 4.5f; d.WindGustStrength = 2.0f;
                d.WeatherTint = { 0.88f, 0.90f, 0.94f, 1.0f };
                break;
            case WeatherPresetKind::LightRain:
                d.CloudCoverage = 0.85f; d.CloudDensity = 0.075f; d.AtmosphericTurbidity = 1.65f;
                d.FogDensity = 0.022f; d.FogColor = { 0.56f, 0.62f, 0.70f };
                d.WindBaseSpeed = 5.5f; d.WindGustStrength = 2.8f; d.WindTurbulenceStrength = 0.6f;
                d.RainIntensity = 0.42f; d.WetnessTarget = 0.75f; d.PuddleTarget = 0.45f;
                d.WeatherTint = { 0.80f, 0.84f, 0.90f, 1.0f };
                break;
            case WeatherPresetKind::Storm:
                d.CloudCoverage = 0.96f; d.CloudDensity = 0.115f; d.AtmosphericTurbidity = 2.25f;
                d.FogDensity = 0.036f; d.FogColor = { 0.36f, 0.40f, 0.48f };
                d.WindBaseSpeed = 12.5f; d.WindGustStrength = 8.0f; d.WindGustFrequency = 0.45f; d.WindTurbulenceStrength = 1.25f;
                d.RainIntensity = 1.0f; d.WetnessTarget = 1.0f; d.WetnessAccumulateRate = 0.35f; d.PuddleTarget = 0.95f;
                d.LightningProbability = 0.85f; d.LightningMinIntervalSec = 3.5f; d.LightningMaxIntervalSec = 10.0f;
                d.WeatherTint = { 0.62f, 0.67f, 0.76f, 1.0f };
                break;
            case WeatherPresetKind::Snow:
                d.CloudCoverage = 0.78f; d.CloudDensity = 0.062f; d.AtmosphericTurbidity = 1.35f;
                d.FogDensity = 0.025f; d.FogColor = { 0.84f, 0.88f, 0.94f };
                d.WindBaseSpeed = 3.5f; d.WindGustStrength = 1.6f;
                d.SnowIntensity = 0.55f; d.SnowTarget = 0.70f; d.SnowAccumulateRate = 0.10f;
                d.WeatherTint = { 0.90f, 0.94f, 1.0f, 1.0f };
                break;
            case WeatherPresetKind::Blizzard:
                d.CloudCoverage = 0.95f; d.CloudDensity = 0.105f; d.AtmosphericTurbidity = 2.40f;
                d.FogDensity = 0.065f; d.FogColor = { 0.78f, 0.83f, 0.90f };
                d.WindBaseSpeed = 15.0f; d.WindGustStrength = 9.5f; d.WindGustFrequency = 0.55f; d.WindTurbulenceStrength = 1.4f;
                d.SnowIntensity = 1.0f; d.SnowTarget = 1.0f; d.SnowAccumulateRate = 0.25f;
                d.WeatherTint = { 0.82f, 0.88f, 0.98f, 1.0f };
                break;
            case WeatherPresetKind::DenseFog:
                d.CloudCoverage = 0.70f; d.CloudDensity = 0.055f; d.AtmosphericTurbidity = 2.10f;
                d.FogDensity = 0.095f; d.FogHeightFalloff = 0.06f; d.FogColor = { 0.72f, 0.76f, 0.80f };
                d.WindBaseSpeed = 0.9f; d.WindGustStrength = 0.3f;
                d.WetnessTarget = 0.20f;
                d.WeatherTint = { 0.85f, 0.87f, 0.89f, 1.0f };
                break;
            default:
                break;
        }
        return d;
    }

    WeatherProfileData WeatherProfilePresets::BlendWeatherProfiles(const WeatherProfileData& a,
                                                                   const WeatherProfileData& b,
                                                                   float alpha) noexcept {
        const float s = Smoothstep01(alpha);
        auto lerpF = [s](float x, float y) noexcept { return x + (y - x) * s; };

        WeatherProfileData r = (s < 0.5f) ? a : b;
        r.TransitionSeconds = lerpF(a.TransitionSeconds, b.TransitionSeconds);
        r.CloudCoverage = lerpF(a.CloudCoverage, b.CloudCoverage);
        r.CloudDensity = lerpF(a.CloudDensity, b.CloudDensity);
        r.CloudDetailErosion = lerpF(a.CloudDetailErosion, b.CloudDetailErosion);
        r.CloudWindSpeedScale = lerpF(a.CloudWindSpeedScale, b.CloudWindSpeedScale);
        r.AtmosphericTurbidity = lerpF(a.AtmosphericTurbidity, b.AtmosphericTurbidity);
        r.FogDensity = lerpF(a.FogDensity, b.FogDensity);
        r.FogHeightFalloff = lerpF(a.FogHeightFalloff, b.FogHeightFalloff);
        r.FogColor = glm::mix(a.FogColor, b.FogColor, s);

        glm::vec3 dir = glm::mix(a.WindDirection, b.WindDirection, s);
        const float dirLen = glm::length(dir);
        r.WindDirection = (dirLen > 1e-5f) ? (dir / dirLen) : glm::vec3(1.0f, 0.0f, 0.0f);
        r.WindBaseSpeed = lerpF(a.WindBaseSpeed, b.WindBaseSpeed);
        r.WindGustStrength = lerpF(a.WindGustStrength, b.WindGustStrength);
        r.WindGustFrequency = lerpF(a.WindGustFrequency, b.WindGustFrequency);
        r.WindTurbulenceStrength = lerpF(a.WindTurbulenceStrength, b.WindTurbulenceStrength);

        r.RainIntensity = lerpF(a.RainIntensity, b.RainIntensity);
        r.SnowIntensity = lerpF(a.SnowIntensity, b.SnowIntensity);
        r.WetnessTarget = lerpF(a.WetnessTarget, b.WetnessTarget);
        r.WetnessAccumulateRate = lerpF(a.WetnessAccumulateRate, b.WetnessAccumulateRate);
        r.WetnessDryRate = lerpF(a.WetnessDryRate, b.WetnessDryRate);
        r.PuddleTarget = lerpF(a.PuddleTarget, b.PuddleTarget);
        r.SnowTarget = lerpF(a.SnowTarget, b.SnowTarget);
        r.SnowAccumulateRate = lerpF(a.SnowAccumulateRate, b.SnowAccumulateRate);
        r.SnowMeltRate = lerpF(a.SnowMeltRate, b.SnowMeltRate);

        r.LightningProbability = lerpF(a.LightningProbability, b.LightningProbability);
        r.LightningMinIntervalSec = lerpF(a.LightningMinIntervalSec, b.LightningMinIntervalSec);
        r.LightningMaxIntervalSec = lerpF(a.LightningMaxIntervalSec, b.LightningMaxIntervalSec);
        r.WeatherTint = glm::mix(a.WeatherTint, b.WeatherTint, s);
        return r;
    }

    bool WeatherProfileCodec::Validate(const WeatherProfileData& d, std::string* outError) {
        if (d.Name.empty()) return SetErr(outError, "WeatherProfile name must not be empty");
        auto checkNonNeg = [&](float v, const char* field) {
            if (!std::isfinite(v) || v < 0.0f) {
                return SetErr(outError, std::string("WeatherProfile field '") + field + "' must be finite and >= 0");
            }
            return true;
        };
        auto check01 = [&](float v, const char* field) {
            if (!std::isfinite(v) || v < 0.0f || v > 1.0f) {
                return SetErr(outError, std::string("WeatherProfile field '") + field + "' must be finite in [0, 1]");
            }
            return true;
        };
        if (!checkNonNeg(d.TransitionSeconds, "transitionSeconds")) return false;
        if (!check01(d.CloudCoverage, "cloudCoverage")) return false;
        if (!checkNonNeg(d.CloudDensity, "cloudDensity")) return false;
        if (!check01(d.CloudDetailErosion, "cloudDetailErosion")) return false;
        if (!checkNonNeg(d.CloudWindSpeedScale, "cloudWindSpeedScale")) return false;
        if (!checkNonNeg(d.AtmosphericTurbidity, "atmosphericTurbidity")) return false;
        if (!checkNonNeg(d.FogDensity, "fogDensity")) return false;
        if (!checkNonNeg(d.FogHeightFalloff, "fogHeightFalloff")) return false;
        if (!IsFiniteVec3(d.FogColor)) return SetErr(outError, "WeatherProfile fogColor must be finite");
        if (!IsFiniteVec3(d.WindDirection)) return SetErr(outError, "WeatherProfile windDirection must be finite");
        if (!checkNonNeg(d.WindBaseSpeed, "windBaseSpeed")) return false;
        if (!checkNonNeg(d.WindGustStrength, "windGustStrength")) return false;
        if (!checkNonNeg(d.WindGustFrequency, "windGustFrequency")) return false;
        if (!checkNonNeg(d.WindTurbulenceStrength, "windTurbulenceStrength")) return false;
        if (!check01(d.RainIntensity, "rainIntensity")) return false;
        if (!check01(d.SnowIntensity, "snowIntensity")) return false;
        if (!check01(d.WetnessTarget, "wetnessTarget")) return false;
        if (!checkNonNeg(d.WetnessAccumulateRate, "wetnessAccumulateRate")) return false;
        if (!checkNonNeg(d.WetnessDryRate, "wetnessDryRate")) return false;
        if (!check01(d.PuddleTarget, "puddleTarget")) return false;
        if (!check01(d.SnowTarget, "snowTarget")) return false;
        if (!checkNonNeg(d.SnowAccumulateRate, "snowAccumulateRate")) return false;
        if (!checkNonNeg(d.SnowMeltRate, "snowMeltRate")) return false;
        if (!check01(d.LightningProbability, "lightningProbability")) return false;
        if (!checkNonNeg(d.LightningMinIntervalSec, "lightningMinIntervalSec")) return false;
        if (!checkNonNeg(d.LightningMaxIntervalSec, "lightningMaxIntervalSec")) return false;
        if (d.LightningMaxIntervalSec < d.LightningMinIntervalSec) {
            return SetErr(outError, "WeatherProfile lightningMaxIntervalSec must be >= lightningMinIntervalSec");
        }
        if (!IsFiniteVec4(d.WeatherTint)) return SetErr(outError, "WeatherProfile weatherTint must be finite");
        return true;
    }

    std::string WeatherProfileCodec::SerializeText(const WeatherProfileData& d) {
        std::ostringstream ss;
        ss.imbue(std::locale::classic());
        ss << "WeatherProfile {\n"
           << "  name: " << AssetDSL::QuoteString(d.Name) << "\n"
           << "  preset: " << AssetDSL::QuoteString(WeatherPresetToString(d.Preset)) << "\n"
           << "  transitionSeconds: " << FormatFloat(d.TransitionSeconds) << "\n"
           << "  Atmosphere {\n"
           << "    cloudCoverage: " << FormatFloat(d.CloudCoverage) << "\n"
           << "    cloudDensity: " << FormatFloat(d.CloudDensity) << "\n"
           << "    cloudDetailErosion: " << FormatFloat(d.CloudDetailErosion) << "\n"
           << "    cloudWindSpeedScale: " << FormatFloat(d.CloudWindSpeedScale) << "\n"
           << "    atmosphericTurbidity: " << FormatFloat(d.AtmosphericTurbidity) << "\n"
           << "    fogDensity: " << FormatFloat(d.FogDensity) << "\n"
           << "    fogHeightFalloff: " << FormatFloat(d.FogHeightFalloff) << "\n"
           << "    fogColor: [" << FormatFloat(d.FogColor.x) << ", " << FormatFloat(d.FogColor.y) << ", " << FormatFloat(d.FogColor.z) << "]\n"
           << "    weatherTint: [" << FormatFloat(d.WeatherTint.x) << ", " << FormatFloat(d.WeatherTint.y) << ", " << FormatFloat(d.WeatherTint.z) << ", " << FormatFloat(d.WeatherTint.w) << "]\n"
           << "  }\n"
           << "  Wind {\n"
           << "    direction: [" << FormatFloat(d.WindDirection.x) << ", " << FormatFloat(d.WindDirection.y) << ", " << FormatFloat(d.WindDirection.z) << "]\n"
           << "    baseSpeed: " << FormatFloat(d.WindBaseSpeed) << "\n"
           << "    gustStrength: " << FormatFloat(d.WindGustStrength) << "\n"
           << "    gustFrequency: " << FormatFloat(d.WindGustFrequency) << "\n"
           << "    turbulenceStrength: " << FormatFloat(d.WindTurbulenceStrength) << "\n"
           << "  }\n"
           << "  Precipitation {\n"
           << "    rainIntensity: " << FormatFloat(d.RainIntensity) << "\n"
           << "    snowIntensity: " << FormatFloat(d.SnowIntensity) << "\n"
           << "    wetnessTarget: " << FormatFloat(d.WetnessTarget) << "\n"
           << "    wetnessAccumulateRate: " << FormatFloat(d.WetnessAccumulateRate) << "\n"
           << "    wetnessDryRate: " << FormatFloat(d.WetnessDryRate) << "\n"
           << "    puddleTarget: " << FormatFloat(d.PuddleTarget) << "\n"
           << "    snowTarget: " << FormatFloat(d.SnowTarget) << "\n"
           << "    snowAccumulateRate: " << FormatFloat(d.SnowAccumulateRate) << "\n"
           << "    snowMeltRate: " << FormatFloat(d.SnowMeltRate) << "\n"
           << "  }\n"
           << "  Lightning {\n"
           << "    probability: " << FormatFloat(d.LightningProbability) << "\n"
           << "    minIntervalSec: " << FormatFloat(d.LightningMinIntervalSec) << "\n"
           << "    maxIntervalSec: " << FormatFloat(d.LightningMaxIntervalSec) << "\n"
           << "  }\n"
           << "  Assets {\n"
           << "    rainSoundCue: " << AssetDSL::QuoteString(d.RainSoundCuePath) << "\n"
           << "    windSoundCue: " << AssetDSL::QuoteString(d.WindSoundCuePath) << "\n"
           << "    thunderSoundCue: " << AssetDSL::QuoteString(d.ThunderSoundCuePath) << "\n"
           << "    precipitationVfx: " << AssetDSL::QuoteString(d.PrecipitationVfxPath) << "\n"
           << "  }\n"
           << "}\n";
        return ss.str();
    }

    bool WeatherProfileCodec::ParseText(std::string_view source,
                                        WeatherProfileData& outData,
                                        std::string* outError) {
        AssetDocument doc{};
        std::string err;
        if (!AssetDSL::ParseSource(StripFileIdentity(source), doc, &err) || !doc.Root) {
            return SetErr(outError, err.empty() ? "Failed to parse WeatherProfile DSL" : err);
        }
        if (doc.Kind != AssetKind::WeatherProfile) {
            return SetErr(outError, "Expected WeatherProfile root block");
        }

        WeatherProfileData d{};
        d.Name = doc.Root->GetString("name", "WeatherProfile");
        const std::string presetStr = doc.Root->GetString("preset", "Clear");
        if (!WeatherPresetFromString(presetStr, d.Preset)) {
            return SetErr(outError, "Unknown WeatherProfile preset: " + presetStr);
        }
        d.TransitionSeconds = doc.Root->GetFloat("transitionSeconds", 8.0f);

        for (const auto& child : doc.Root->Children) {
            if (!child) continue;
            if (child->Type == "Atmosphere") {
                d.CloudCoverage = child->GetFloat("cloudCoverage", d.CloudCoverage);
                d.CloudDensity = child->GetFloat("cloudDensity", d.CloudDensity);
                d.CloudDetailErosion = child->GetFloat("cloudDetailErosion", d.CloudDetailErosion);
                d.CloudWindSpeedScale = child->GetFloat("cloudWindSpeedScale", d.CloudWindSpeedScale);
                d.AtmosphericTurbidity = child->GetFloat("atmosphericTurbidity", d.AtmosphericTurbidity);
                d.FogDensity = child->GetFloat("fogDensity", d.FogDensity);
                d.FogHeightFalloff = child->GetFloat("fogHeightFalloff", d.FogHeightFalloff);
                d.FogColor = child->GetVec3("fogColor", d.FogColor);
                d.WeatherTint = child->GetVec4("weatherTint", d.WeatherTint);
            } else if (child->Type == "Wind") {
                d.WindDirection = child->GetVec3("direction", d.WindDirection);
                d.WindBaseSpeed = child->GetFloat("baseSpeed", d.WindBaseSpeed);
                d.WindGustStrength = child->GetFloat("gustStrength", d.WindGustStrength);
                d.WindGustFrequency = child->GetFloat("gustFrequency", d.WindGustFrequency);
                d.WindTurbulenceStrength = child->GetFloat("turbulenceStrength", d.WindTurbulenceStrength);
            } else if (child->Type == "Precipitation") {
                d.RainIntensity = child->GetFloat("rainIntensity", d.RainIntensity);
                d.SnowIntensity = child->GetFloat("snowIntensity", d.SnowIntensity);
                d.WetnessTarget = child->GetFloat("wetnessTarget", d.WetnessTarget);
                d.WetnessAccumulateRate = child->GetFloat("wetnessAccumulateRate", d.WetnessAccumulateRate);
                d.WetnessDryRate = child->GetFloat("wetnessDryRate", d.WetnessDryRate);
                d.PuddleTarget = child->GetFloat("puddleTarget", d.PuddleTarget);
                d.SnowTarget = child->GetFloat("snowTarget", d.SnowTarget);
                d.SnowAccumulateRate = child->GetFloat("snowAccumulateRate", d.SnowAccumulateRate);
                d.SnowMeltRate = child->GetFloat("snowMeltRate", d.SnowMeltRate);
            } else if (child->Type == "Lightning") {
                d.LightningProbability = child->GetFloat("probability", d.LightningProbability);
                d.LightningMinIntervalSec = child->GetFloat("minIntervalSec", d.LightningMinIntervalSec);
                d.LightningMaxIntervalSec = child->GetFloat("maxIntervalSec", d.LightningMaxIntervalSec);
            } else if (child->Type == "Assets") {
                d.RainSoundCuePath = child->GetString("rainSoundCue");
                d.WindSoundCuePath = child->GetString("windSoundCue");
                d.ThunderSoundCuePath = child->GetString("thunderSoundCue");
                d.PrecipitationVfxPath = child->GetString("precipitationVfx");
            }
        }

        if (!Validate(d, outError)) return false;
        outData = std::move(d);
        return true;
    }

    bool WeatherProfileCodec::SaveText(const std::filesystem::path& filepath,
                                       const WeatherProfileData& data,
                                       std::string* outError) {
        if (!Validate(data, outError)) return false;
        return FileSystem::WriteIdentifiedTextFile(filepath, SerializeText(data), outError);
    }

    bool WeatherProfileCodec::LoadText(const std::filesystem::path& filepath,
                                       WeatherProfileData& outData,
                                       std::string* outError) {
        const std::string text = FileSystem::ReadTextFile(filepath);
        if (text.empty()) {
            return SetErr(outError, "Unable to read WeatherProfile: " + PathToUtf8(filepath));
        }
        return ParseText(text, outData, outError);
    }

    bool WeatherProfileCodec::EncodeBinary(const WeatherProfileData& d,
                                           std::vector<u8>& outBytes,
                                           std::string* outError) {
        if (!Validate(d, outError)) return false;
        std::vector<u8> payload;
        payload.reserve(256u);
        WriteU32(payload, kBinaryVersion);
        WriteStr(payload, d.Name);
        WriteU32(payload, static_cast<uint32_t>(d.Preset));
        WriteF32(payload, d.TransitionSeconds);
        WriteF32(payload, d.CloudCoverage);
        WriteF32(payload, d.CloudDensity);
        WriteF32(payload, d.CloudDetailErosion);
        WriteF32(payload, d.CloudWindSpeedScale);
        WriteF32(payload, d.AtmosphericTurbidity);
        WriteF32(payload, d.FogDensity);
        WriteF32(payload, d.FogHeightFalloff);
        WriteVec3(payload, d.FogColor);
        WriteVec3(payload, d.WindDirection);
        WriteF32(payload, d.WindBaseSpeed);
        WriteF32(payload, d.WindGustStrength);
        WriteF32(payload, d.WindGustFrequency);
        WriteF32(payload, d.WindTurbulenceStrength);
        WriteF32(payload, d.RainIntensity);
        WriteF32(payload, d.SnowIntensity);
        WriteF32(payload, d.WetnessTarget);
        WriteF32(payload, d.WetnessAccumulateRate);
        WriteF32(payload, d.WetnessDryRate);
        WriteF32(payload, d.PuddleTarget);
        WriteF32(payload, d.SnowTarget);
        WriteF32(payload, d.SnowAccumulateRate);
        WriteF32(payload, d.SnowMeltRate);
        WriteF32(payload, d.LightningProbability);
        WriteF32(payload, d.LightningMinIntervalSec);
        WriteF32(payload, d.LightningMaxIntervalSec);
        WriteVec4(payload, d.WeatherTint);
        WriteStr(payload, d.RainSoundCuePath);
        WriteStr(payload, d.WindSoundCuePath);
        WriteStr(payload, d.ThunderSoundCuePath);
        WriteStr(payload, d.PrecipitationVfxPath);

        SectionedBinaryWriter::SectionInput sec{};
        std::memcpy(sec.FourCC, "DATA", 4);
        sec.SchemaVersion = kBinaryVersion;
        sec.Flags = KTDC_SECTION_MANDATORY;
        sec.Data = std::move(payload);
        SHA256Digest productKey{};
        return SectionedBinaryWriter::Serialize("WTHR", productKey, { sec }, outBytes, 0u, outError);
    }

    bool WeatherProfileCodec::DecodeBinary(const u8* bytes,
                                           size_t byteCount,
                                           WeatherProfileData& outData,
                                           std::string* outError) {
        if (!bytes || byteCount == 0u) return SetErr(outError, "Empty KTDC WTHR buffer");
        SectionedBinaryReader reader;
        if (!reader.Parse(std::span<const uint8_t>(bytes, byteCount), "WTHR", outError)) return false;
        std::span<const uint8_t> secData;
        if (reader.ReadSection("DATA", kBinaryVersion, secData, outError) !=
            SectionedBinaryReader::SectionReadStatus::Ok) {
            return false;
        }

        ByteCursor c{ secData.data(), secData.size(), 0u };
        uint32_t ver = 0u, preset = 0u;
        WeatherProfileData d{};
        bool ok = c.ReadU32(ver) && ver == kBinaryVersion &&
                  c.ReadStr(d.Name) &&
                  c.ReadU32(preset) && preset < kWeatherPresetCount &&
                  c.ReadF32(d.TransitionSeconds) &&
                  c.ReadF32(d.CloudCoverage) &&
                  c.ReadF32(d.CloudDensity) &&
                  c.ReadF32(d.CloudDetailErosion) &&
                  c.ReadF32(d.CloudWindSpeedScale) &&
                  c.ReadF32(d.AtmosphericTurbidity) &&
                  c.ReadF32(d.FogDensity) &&
                  c.ReadF32(d.FogHeightFalloff) &&
                  c.ReadVec3(d.FogColor) &&
                  c.ReadVec3(d.WindDirection) &&
                  c.ReadF32(d.WindBaseSpeed) &&
                  c.ReadF32(d.WindGustStrength) &&
                  c.ReadF32(d.WindGustFrequency) &&
                  c.ReadF32(d.WindTurbulenceStrength) &&
                  c.ReadF32(d.RainIntensity) &&
                  c.ReadF32(d.SnowIntensity) &&
                  c.ReadF32(d.WetnessTarget) &&
                  c.ReadF32(d.WetnessAccumulateRate) &&
                  c.ReadF32(d.WetnessDryRate) &&
                  c.ReadF32(d.PuddleTarget) &&
                  c.ReadF32(d.SnowTarget) &&
                  c.ReadF32(d.SnowAccumulateRate) &&
                  c.ReadF32(d.SnowMeltRate) &&
                  c.ReadF32(d.LightningProbability) &&
                  c.ReadF32(d.LightningMinIntervalSec) &&
                  c.ReadF32(d.LightningMaxIntervalSec) &&
                  c.ReadVec4(d.WeatherTint) &&
                  c.ReadStr(d.RainSoundCuePath) &&
                  c.ReadStr(d.WindSoundCuePath) &&
                  c.ReadStr(d.ThunderSoundCuePath) &&
                  c.ReadStr(d.PrecipitationVfxPath);
        if (!ok) return SetErr(outError, "Truncated or invalid KTDC WTHR payload");
        d.Preset = static_cast<WeatherPresetKind>(preset);
        if (!Validate(d, outError)) return false;
        outData = std::move(d);
        return true;
    }

    bool WeatherProfileCodec::LoadFromVFS(std::string_view vfsOrPath,
                                          WeatherProfileData& outData,
                                          std::string* outError) {
        if (vfsOrPath.empty()) return SetErr(outError, "Empty WeatherProfile path");
        const std::filesystem::path rel = PathFromUtf8(vfsOrPath);
        const std::filesystem::path resolved = FileSystem::ResolveAssetPath(rel);
        const std::filesystem::path loadPath = (!resolved.empty() && FileSystem::Exists(resolved)) ? resolved : rel;
        const std::vector<u8> bytes = FileSystem::ReadBinaryFile(loadPath);
        if (bytes.empty()) {
            return SetErr(outError, "WeatherProfile not found: " + std::string(vfsOrPath));
        }
        if (bytes.size() >= 12u &&
            std::memcmp(bytes.data(), "KTDC", 4) == 0 &&
            std::memcmp(bytes.data() + 8, "WTHR", 4) == 0) {
            return DecodeBinary(bytes.data(), bytes.size(), outData, outError);
        }
        return ParseText(std::string_view(reinterpret_cast<const char*>(bytes.data()), bytes.size()),
                         outData, outError);
    }

} // namespace Kite
