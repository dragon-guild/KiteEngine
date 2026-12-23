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

#include <Kite/SubsurfaceProfile.hpp>
#include <Kite/AssetDSL.hpp>
#include <Kite/FileSystem.hpp>
#include <Kite/UUID.hpp>

#include <algorithm>
#include <cmath>
#include <unordered_map>

namespace Kite {
namespace {

    bool SetSSPDiag(SubsurfaceProfileDiagnostic* outError,
                    std::string code,
                    std::string field,
                    std::string message) {
        if (outError) {
            *outError = SubsurfaceProfileDiagnostic{
                std::move(code), std::move(field), std::move(message)
            };
        }
        return false;
    }

    bool IsFiniteVec3(const glm::vec3& v) {
        return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
    }

    bool CheckColor01(const glm::vec3& c,
                      std::string_view fieldName,
                      SubsurfaceProfileDiagnostic* outError) {
        if (!IsFiniteVec3(c) ||
            c.x < 0.0f || c.x > 1.0f ||
            c.y < 0.0f || c.y > 1.0f ||
            c.z < 0.0f || c.z > 1.0f) {
            return SetSSPDiag(outError, "SSP_RANGE", std::string(fieldName),
                              std::string(fieldName) + " components must be finite and within [0, 1]");
        }
        return true;
    }

    SubsurfaceProfileDocument BuildDefaultSkinProfile() {
        SubsurfaceProfileDocument doc{};
        doc.Identity = 360401ull;
        doc.Version = 1u;
        doc.Name = "SSP_DefaultSkin";
        doc.MeanFreePathColor = glm::vec3(1.0f, 0.35f, 0.22f);
        doc.MeanFreePathDistance = 0.012f;
        doc.SubsurfaceColor = glm::vec3(0.96f, 0.78f, 0.68f);
        doc.FalloffColor = glm::vec3(1.0f, 0.38f, 0.20f);
        doc.BoundaryColorBleed = glm::vec3(1.0f, 1.0f, 1.0f);
        doc.TransmissionTintColor = glm::vec3(1.0f, 0.26f, 0.14f);
        doc.DualSpecRoughness0 = 0.35f;
        doc.DualSpecRoughness1 = 0.72f;
        doc.DualSpecLobeMix = 0.15f;
        doc.NormalScale = 0.08f;
        doc.ScatteringDistribution = 0.55f;
        doc.WorldUnitScale = 1.0f;
        doc.EnableBurley = true;
        return doc;
    }

    SubsurfaceProfileDocument BuildWaxProfile() {
        SubsurfaceProfileDocument doc{};
        doc.Identity = 360402ull;
        doc.Version = 1u;
        doc.Name = "SSP_Wax";
        doc.MeanFreePathColor = glm::vec3(1.0f, 0.72f, 0.32f);
        doc.MeanFreePathDistance = 0.025f;
        doc.SubsurfaceColor = glm::vec3(0.98f, 0.88f, 0.72f);
        doc.FalloffColor = glm::vec3(1.0f, 0.68f, 0.25f);
        doc.BoundaryColorBleed = glm::vec3(1.0f, 1.0f, 1.0f);
        doc.TransmissionTintColor = glm::vec3(1.0f, 0.58f, 0.18f);
        doc.DualSpecRoughness0 = 0.24f;
        doc.DualSpecRoughness1 = 0.58f;
        doc.DualSpecLobeMix = 0.22f;
        doc.NormalScale = 0.12f;
        doc.ScatteringDistribution = 0.65f;
        doc.WorldUnitScale = 1.0f;
        doc.EnableBurley = true;
        return doc;
    }

    const std::unordered_map<std::string, SubsurfaceProfileDocument>& BuiltinProfileMap() {
        static const std::unordered_map<std::string, SubsurfaceProfileDocument> map = [] {
            std::unordered_map<std::string, SubsurfaceProfileDocument> m;
            m.emplace(BuiltinSubsurfaceProfiles::kDefaultSkin, BuildDefaultSkinProfile());
            m.emplace(BuiltinSubsurfaceProfiles::kWax, BuildWaxProfile());
            return m;
        }();
        return map;
    }

    std::string CanonicalizeBuiltinProfileAlias(std::string_view path) {
        constexpr std::string_view kShortPrefix = "builtin://SSP_";
        if (path.rfind(kShortPrefix, 0) == 0) {
            return std::string(BuiltinSubsurfaceProfiles::kBuiltinPrefix) +
                   std::string(path.substr(std::string_view("builtin://").size()));
        }
        return std::string(path);
    }

} // namespace

    void PackSubsurfaceProfileAtlasRows(const SubsurfaceProfileDocument& doc, glm::vec4 outRows[4]) {
        const float distMeters = std::clamp(doc.MeanFreePathDistance * doc.WorldUnitScale, 1e-4f, 200.0f);
        outRows[0] = glm::vec4(
            std::clamp(doc.MeanFreePathColor.r, 1e-4f, 1.0f),
            std::clamp(doc.MeanFreePathColor.g, 1e-4f, 1.0f),
            std::clamp(doc.MeanFreePathColor.b, 1e-4f, 1.0f),
            distMeters);
        outRows[1] = glm::vec4(
            std::clamp(doc.SubsurfaceColor.r, 0.0f, 1.0f),
            std::clamp(doc.SubsurfaceColor.g, 0.0f, 1.0f),
            std::clamp(doc.SubsurfaceColor.b, 0.0f, 1.0f),
            std::clamp(doc.DualSpecLobeMix, 0.0f, 1.0f));
        outRows[2] = glm::vec4(
            std::clamp(doc.TransmissionTintColor.r, 0.0f, 1.0f),
            std::clamp(doc.TransmissionTintColor.g, 0.0f, 1.0f),
            std::clamp(doc.TransmissionTintColor.b, 0.0f, 1.0f),
            std::clamp(doc.NormalScale, 0.0f, 1.0f));
        outRows[3] = glm::vec4(
            std::clamp(doc.DualSpecRoughness0, 0.04f, 1.0f),
            std::clamp(doc.DualSpecRoughness1, 0.04f, 1.0f),
            std::clamp(doc.ScatteringDistribution, -0.95f, 0.95f),
            doc.EnableBurley ? 1.0f : 0.0f);
    }

    SubsurfaceProfileDocument SubsurfaceProfileCodec::Create(std::string name) {
        SubsurfaceProfileDocument doc{};
        doc.Identity = static_cast<uint64_t>(UUID());
        doc.Name = name.empty() ? "DefaultSkin" : std::move(name);
        return doc;
    }

    bool SubsurfaceProfileCodec::Validate(const SubsurfaceProfileDocument& doc,
                                          SubsurfaceProfileDiagnostic* outError) {
        if (outError) *outError = {};
        if (doc.Name.empty()) {
            return SetSSPDiag(outError, "SSP_NAME", "name", "SubsurfaceProfile name cannot be empty");
        }
        if (doc.Version != 1u) {
            return SetSSPDiag(outError, "SSP_VERSION", "version", "Unsupported SubsurfaceProfile version");
        }
        if (!IsFiniteVec3(doc.MeanFreePathColor) ||
            doc.MeanFreePathColor.x <= 0.0f || doc.MeanFreePathColor.x > 1.0f ||
            doc.MeanFreePathColor.y <= 0.0f || doc.MeanFreePathColor.y > 1.0f ||
            doc.MeanFreePathColor.z <= 0.0f || doc.MeanFreePathColor.z > 1.0f) {
            return SetSSPDiag(outError, "SSP_RANGE", "meanFreePathColor",
                              "meanFreePathColor components must be finite and within (0, 1]");
        }
        if (!std::isfinite(doc.MeanFreePathDistance) ||
            doc.MeanFreePathDistance <= 0.0f || doc.MeanFreePathDistance > 2.0f) {
            return SetSSPDiag(outError, "SSP_RANGE", "meanFreePathDistance",
                              "meanFreePathDistance must be finite and within (0, 2.0] meters");
        }
        if (!std::isfinite(doc.WorldUnitScale) ||
            doc.WorldUnitScale <= 0.0f || doc.WorldUnitScale > 100.0f) {
            return SetSSPDiag(outError, "SSP_RANGE", "worldUnitScale",
                              "worldUnitScale must be finite and within (0, 100]");
        }
        if (!CheckColor01(doc.SubsurfaceColor, "subsurfaceColor", outError) ||
            !CheckColor01(doc.FalloffColor, "falloffColor", outError) ||
            !CheckColor01(doc.BoundaryColorBleed, "boundaryColorBleed", outError) ||
            !CheckColor01(doc.TransmissionTintColor, "transmissionTintColor", outError)) {
            return false;
        }
        if (!std::isfinite(doc.DualSpecRoughness0) ||
            doc.DualSpecRoughness0 < 0.04f || doc.DualSpecRoughness0 > 1.0f) {
            return SetSSPDiag(outError, "SSP_RANGE", "dualSpecRoughness0",
                              "dualSpecRoughness0 must be finite and within [0.04, 1.0]");
        }
        if (!std::isfinite(doc.DualSpecRoughness1) ||
            doc.DualSpecRoughness1 < 0.04f || doc.DualSpecRoughness1 > 1.0f) {
            return SetSSPDiag(outError, "SSP_RANGE", "dualSpecRoughness1",
                              "dualSpecRoughness1 must be finite and within [0.04, 1.0]");
        }
        if (!std::isfinite(doc.DualSpecLobeMix) ||
            doc.DualSpecLobeMix < 0.0f || doc.DualSpecLobeMix > 1.0f) {
            return SetSSPDiag(outError, "SSP_RANGE", "dualSpecLobeMix",
                              "dualSpecLobeMix must be finite and within [0, 1]");
        }
        if (!std::isfinite(doc.NormalScale) ||
            doc.NormalScale < 0.0f || doc.NormalScale > 1.0f) {
            return SetSSPDiag(outError, "SSP_RANGE", "normalScale",
                              "normalScale must be finite and within [0, 1]");
        }
        if (!std::isfinite(doc.ScatteringDistribution) ||
            doc.ScatteringDistribution < -0.95f || doc.ScatteringDistribution > 0.95f) {
            return SetSSPDiag(outError, "SSP_RANGE", "scatteringDistribution",
                              "scatteringDistribution must be finite and within [-0.95, 0.95]");
        }
        return true;
    }

    std::string SubsurfaceProfileCodec::Serialize(const SubsurfaceProfileDocument& doc) {
        AssetDocument asset{ AssetKind::SubsurfaceProfile, std::make_shared<AssetBlock>() };
        auto& root = *asset.Root;
        root.Type = "SubsurfaceProfile";
        if (doc.Identity != 0ull) {
            root.SetUInt64("identity", doc.Identity);
        }
        root.SetUInt("version", doc.Version);
        root.SetString("name", doc.Name.empty() ? "DefaultSkin" : doc.Name);
        root.SetVec3("meanFreePathColor", doc.MeanFreePathColor);
        root.SetFloat("meanFreePathDistance", doc.MeanFreePathDistance);
        root.SetVec3("subsurfaceColor", doc.SubsurfaceColor);
        root.SetVec3("falloffColor", doc.FalloffColor);
        root.SetVec3("boundaryColorBleed", doc.BoundaryColorBleed);
        root.SetVec3("transmissionTintColor", doc.TransmissionTintColor);
        root.SetFloat("dualSpecRoughness0", doc.DualSpecRoughness0);
        root.SetFloat("dualSpecRoughness1", doc.DualSpecRoughness1);
        root.SetFloat("dualSpecLobeMix", doc.DualSpecLobeMix);
        root.SetFloat("normalScale", doc.NormalScale);
        root.SetFloat("scatteringDistribution", doc.ScatteringDistribution);
        root.SetFloat("worldUnitScale", doc.WorldUnitScale);
        root.SetBool("enableBurley", doc.EnableBurley);
        return AssetDSL::SerializeDocument(asset);
    }

    bool SubsurfaceProfileCodec::Parse(std::string_view source,
                                       SubsurfaceProfileDocument& outDoc,
                                       SubsurfaceProfileDiagnostic* outError) {
        if (outError) *outError = {};
        AssetDocument doc;
        std::string parseErr;
        if (!AssetDSL::ParseSource(source, doc, &parseErr)) {
            return SetSSPDiag(outError, "SSP_SYNTAX", "SubsurfaceProfile",
                              parseErr.empty() ? "Failed to parse SubsurfaceProfile source" : parseErr);
        }
        if (doc.Kind != AssetKind::SubsurfaceProfile || !doc.Root || doc.Root->Type != "SubsurfaceProfile") {
            return SetSSPDiag(outError, "SSP_ROOT", "SubsurfaceProfile",
                              "Expected root AssetKind::SubsurfaceProfile");
        }
        const auto& root = *doc.Root;
        SubsurfaceProfileDocument parsed{};
        parsed.Identity = root.GetUInt64("identity", 0ull);
        parsed.Version = root.GetUInt("version", 1u);
        parsed.Name = root.GetString("name", "DefaultSkin");
        parsed.MeanFreePathColor = root.GetVec3("meanFreePathColor", parsed.MeanFreePathColor);
        parsed.MeanFreePathDistance = root.GetFloat("meanFreePathDistance", parsed.MeanFreePathDistance);
        parsed.SubsurfaceColor = root.GetVec3("subsurfaceColor", parsed.SubsurfaceColor);
        parsed.FalloffColor = root.GetVec3("falloffColor", parsed.FalloffColor);
        parsed.BoundaryColorBleed = root.GetVec3("boundaryColorBleed", parsed.BoundaryColorBleed);
        parsed.TransmissionTintColor = root.GetVec3("transmissionTintColor", parsed.TransmissionTintColor);
        parsed.DualSpecRoughness0 = root.GetFloat("dualSpecRoughness0", parsed.DualSpecRoughness0);
        parsed.DualSpecRoughness1 = root.GetFloat("dualSpecRoughness1", parsed.DualSpecRoughness1);
        parsed.DualSpecLobeMix = root.GetFloat("dualSpecLobeMix", parsed.DualSpecLobeMix);
        parsed.NormalScale = root.GetFloat("normalScale", parsed.NormalScale);
        parsed.ScatteringDistribution = root.GetFloat("scatteringDistribution", parsed.ScatteringDistribution);
        parsed.WorldUnitScale = root.GetFloat("worldUnitScale", parsed.WorldUnitScale);
        if (const auto* burleyProp = root.GetProperty("enableBurley")) {
            if (burleyProp->RawValue != "true" && burleyProp->RawValue != "false") {
                return SetSSPDiag(outError, "SSP_BOOL", "enableBurley", "enableBurley must be true or false");
            }
            parsed.EnableBurley = (burleyProp->RawValue == "true");
        }

        if (!Validate(parsed, outError)) {
            return false;
        }
        outDoc = std::move(parsed);
        return true;
    }

    bool SubsurfaceProfileCodec::Load(const std::filesystem::path& filepath,
                                      SubsurfaceProfileDocument& outDoc,
                                      SubsurfaceProfileDiagnostic* outError) {
        const std::filesystem::path resolved = FileSystem::ResolveAssetPath(filepath);
        const std::filesystem::path target = resolved.empty() ? filepath : resolved;
        if (!FileSystem::Exists(target)) {
            return SetSSPDiag(outError, "SSP_MISSING_FILE", "SubsurfaceProfile",
                              "SubsurfaceProfile file not found: " + target.string());
        }
        const std::string text = FileSystem::ReadTextFile(target);
        if (text.empty()) {
            return SetSSPDiag(outError, "SSP_EMPTY_FILE", "SubsurfaceProfile",
                              "SubsurfaceProfile file is empty: " + target.string());
        }
        return Parse(text, outDoc, outError);
    }

    bool SubsurfaceProfileCodec::Save(const std::filesystem::path& filepath,
                                      const SubsurfaceProfileDocument& doc,
                                      std::string* outError) {
        SubsurfaceProfileDiagnostic diag{};
        if (!Validate(doc, &diag)) {
            if (outError) *outError = diag.Message;
            return false;
        }
        const std::string text = Serialize(doc);
        if (!FileSystem::WriteTextFile(filepath, text)) {
            if (outError) *outError = "Failed to write SubsurfaceProfile file: " + filepath.string();
            return false;
        }
        return true;
    }

    bool BuiltinSubsurfaceProfiles::IsBuiltinPath(std::string_view path) {
        return path.rfind(kBuiltinPrefix, 0) == 0 ||
               path.rfind("builtin://SSP_", 0) == 0;
    }

    const SubsurfaceProfileDocument* BuiltinSubsurfaceProfiles::FindBuiltin(std::string_view path) {
        const std::string canonical = CanonicalizeBuiltinProfileAlias(path);
        const auto& m = BuiltinProfileMap();
        const auto it = m.find(canonical);
        return (it != m.end()) ? &it->second : nullptr;
    }

    std::vector<std::string> BuiltinSubsurfaceProfiles::ListBuiltinPaths() {
        std::vector<std::string> out;
        for (const auto& [k, _] : BuiltinProfileMap()) {
            out.push_back(k);
        }
        std::sort(out.begin(), out.end());
        return out;
    }

} // namespace Kite
