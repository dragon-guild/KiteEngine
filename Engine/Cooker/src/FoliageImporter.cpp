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

#include <Kite/FoliageImporter.hpp>

#include <Kite/CryptoHash.hpp>
#include <Kite/DataComponents.hpp>
#include <Kite/Entity.hpp>
#include <Kite/FileSystem.hpp>
#include <Kite/FoliageCooker.hpp>
#include <Kite/Path.hpp>
#include <Kite/SceneData.hpp>
#include <Kite/SceneDataDocument.hpp>
#include <Kite/SectionedBinaryContainer.hpp>
#include <Kite/TerrainCooker.hpp>

#include <algorithm>
#include <cstring>
#include <filesystem>
#include <iomanip>
#include <locale>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

namespace Kite {
namespace {

    using namespace AssetImportCommon;

    constexpr std::string_view kFoliageVolumePassiveSection =
        "KitePlugin_6b6974652e666f6c696167652f466f6c69616765566f6c756d65";

    struct FoliMetaHeaderPOD {
        uint32_t Magic = 0x464F4C31u; // '1LOF'
        uint32_t CellCount = 0u;
        float CellSizeMeters = 64.0f;
        uint32_t Reserved = 0u;
    };
    static_assert(sizeof(FoliMetaHeaderPOD) == 16u);

    std::string EscapeFoliageToken(std::string_view src) {
        std::string out;
        out.reserve(src.size());
        for (char c : src) {
            if (c == '\\') out += "\\\\";
            else if (c == '\n') out += "\\n";
            else if (c == '\r') out += "\\r";
            else if (c == '|') out += "\\p";
            else out += c;
        }
        return out;
    }

    bool SceneHasSection(const SceneData& sceneData, std::string_view sectionName) {
        const auto& reg = sceneData.GetRegistry();
        for (const auto id : reg.view<IDComponent>()) {
            Entity e{ id, const_cast<SceneData*>(&sceneData) };
            const auto* passive = sceneData.GetPassiveSections(e);
            if (!passive) continue;
            for (const auto& sec : *passive) {
                if (sec.SectionName == sectionName) return true;
            }
        }
        return false;
    }

    std::string BuildFoliageVolumePayload(const FoliageImportRequest& req,
                                          const std::string& dataVfsPath,
                                          const std::vector<std::string>& speciesVfsPaths) {
        std::ostringstream ss;
        ss.imbue(std::locale::classic());
        ss << "Format=foliage-native-v2\n"
           << "Visible=1\n"
           << "EnableStreaming=" << (req.EnableStreaming ? 1u : 0u) << "\n"
           << "StreamInRadius=250\n"
           << "StreamOutRadius=280\n"
           << "CellSizeMeters=" << std::clamp(req.CellSizeMeters, 16.0f, 512.0f) << "\n"
           << "MaxActiveTrunkColliders=256\n"
           << "TrunkCollisionRadiusMeters=45\n"
           << "DataPath=" << dataVfsPath << "\n"
           << "SpeciesCount=" << req.Species.size() << "\n";

        for (size_t i = 0; i < req.Species.size(); ++i) {
            const auto& sp = req.Species[i];
            const uint32_t lodCount = std::clamp<uint32_t>(sp.LODCount, 1u, 4u);
            const std::string spAssetPath = (i < speciesVfsPaths.size()) ? speciesVfsPaths[i] : std::string{};
            ss << "Species." << i << ".Core=" << EscapeFoliageToken(sp.SpeciesId) << "|" << EscapeFoliageToken(spAssetPath)
               << "|" << EscapeFoliageToken(sp.MaterialPath) << "|" << lodCount << "|"
               << static_cast<uint32_t>(sp.ShadowPolicy) << "|" << EscapeFoliageToken(sp.ParentSpeciesId) << "\n"
               << "Species." << i << ".Meshes=" << EscapeFoliageToken(sp.MeshPaths[0]) << "|" << EscapeFoliageToken(sp.MeshPaths[1])
               << "|" << EscapeFoliageToken(sp.MeshPaths[2]) << "|" << EscapeFoliageToken(sp.MeshPaths[3]) << "|"
               << sp.LODDistances[0] << "|" << sp.LODDistances[1] << "|" << sp.LODDistances[2] << "|" << sp.LODDistances[3] << "\n"
               << "Species." << i << ".Impostors=" << EscapeFoliageToken(sp.ImpostorAlbedoPath) << "|"
               << EscapeFoliageToken(sp.ImpostorNormalPath) << "|" << EscapeFoliageToken(sp.ImpostorDepthPath) << "\n"
               << "Species." << i << ".Placement=" << sp.MinSpacingMeters << "|" << sp.DensityPerSqM << "|"
               << sp.MinHeight << "|" << sp.MaxHeight << "|" << sp.MinSlopeDeg << "|" << sp.MaxSlopeDeg << "|"
               << sp.FlowmapWeight << "|" << sp.AlignToNormalBlend << "|" << sp.MinScale << "|" << sp.MaxScale << "|"
               << sp.CullDistance << "|" << sp.ScaleToZeroStart << "|" << sp.DitherTransitionWidth << "\n"
               << "Species." << i << ".Splats=" << sp.SplatLayerWeights[0] << "|" << sp.SplatLayerWeights[1] << "|"
               << sp.SplatLayerWeights[2] << "|" << sp.SplatLayerWeights[3] << "|"
               << sp.SplatLayerWeights[4] << "|" << sp.SplatLayerWeights[5] << "|"
               << sp.SplatLayerWeights[6] << "|" << sp.SplatLayerWeights[7] << "\n"
               << "Species." << i << ".Ecology=" << sp.ClusterRadiusMin << "|" << sp.ClusterRadiusMax << "|"
               << sp.ClusterCountMin << "|" << sp.ClusterCountMax << "|"
               << sp.NoiseClumpingScale << "|" << sp.NoiseClumpingStrength << "|"
               << sp.CanopyRadiusMeters << "|" << sp.ShadeTolerance << "|"
               << (sp.IsProceduralOnly ? 1u : 0u) << "|" << sp.ProceduralRingRadius << "\n"
               << "Species." << i << ".Physics=" << (sp.EnableTrunkCollider ? 1u : 0u) << "|"
               << sp.TrunkColliderRadius << "|" << sp.TrunkColliderHeight << "|"
               << (sp.EnableNavObstacle ? 1u : 0u) << "|" << (sp.Destructible ? 1u : 0u) << "|"
               << EscapeFoliageToken(sp.DynamicFellingPrefabPath) << "|" << sp.ComputeSpecHash() << "\n"
               << "Species." << i << ".Nanite=" << (sp.EnableNanite ? 1u : 0u) << "|"
               << (sp.NanitePreserveArea ? 1u : 0u) << "|"
               << std::clamp(sp.NanitePreserveAreaScale, 0.5f, 2.0f) << "\n";
        }
        ss << "OverrideCount=0\n";
        return ss.str();
    }

} // namespace

    FoliageImportResult FoliageImporter::Import(const FoliageImportRequest& request) {
        FoliageImportResult result{};
        result.DryRun = request.DryRun;

        ResolvedProjectContext projCtx{};
        if (!ResolveProjectContext(request.ProjectPath, projCtx, result.ErrorMessage)) {
            return result;
        }
        result.ProjectPath = projCtx.ProjectPath;
        result.AssetDirectory = projCtx.AssetDirectory;

        if (request.Species.empty()) {
            result.ErrorMessage = "import-foliage requires at least one --species definition";
            return result;
        }

        result.ResolvedName = SanitizeIdentifier(request.Name.empty() ? std::string("Island_Foliage") : request.Name);
        const std::filesystem::path outRel = request.OutputRelativePath.empty()
            ? (std::filesystem::path("foliage") / (result.ResolvedName + ".kitefoliagecells"))
            : NormalizeExtension(request.OutputRelativePath, ".kitefoliagecells");
        result.DestinationPath = ResolveRelativeInsideRoot(projCtx.AssetDirectory, outRel, result.ErrorMessage);
        if (!result.ErrorMessage.empty()) return result;

        std::optional<ScopedAssetDirectoryGuard> assetDirGuard;
        assetDirGuard.emplace(projCtx.AssetDirectory, projCtx.ProjectRoot);

        FileSystem::MakeAssetReference(result.DestinationPath, result.DestinationVfs);
        result.SpeciesCount = static_cast<uint32_t>(request.Species.size());
        result.SpawnedEntityTag = request.EntityTag.empty() ? std::string("Foliage Volume") : request.EntityTag;

        if (!request.ScenePath.empty()) {
            result.ScenePath = ResolveSceneTargetPath(
                request.ScenePath, projCtx.AssetDirectory, request.CreateSceneIfMissing, result.ErrorMessage);
            if (!result.ErrorMessage.empty()) return result;
        }

        std::vector<std::pair<std::filesystem::path, FoliageSpeciesAsset>> speciesToSave;
        speciesToSave.reserve(request.Species.size());
        for (size_t i = 0; i < request.Species.size(); ++i) {
            FoliageSpeciesAsset sp = request.Species[i];
            if (sp.SpeciesId.empty()) {
                sp.SpeciesId = result.ResolvedName + "_Species" + std::to_string(i);
            }
            sp.SpeciesId = SanitizeIdentifier(sp.SpeciesId);
            if (sp.Name.empty()) {
                sp.Name = sp.SpeciesId;
            }
            sp.LODCount = std::clamp<uint32_t>(sp.LODCount, 1u, 4u);
            if (sp.CullDistance <= 0.0f) {
                sp.CullDistance = 100.0f;
            }
            const std::filesystem::path spRel = std::filesystem::path("foliage") / "species" / (sp.SpeciesId + ".kiteasset");
            const std::filesystem::path spAbs = ResolveRelativeInsideRoot(projCtx.AssetDirectory, spRel, result.ErrorMessage);
            if (!result.ErrorMessage.empty()) return result;
            std::string spVfs;
            FileSystem::MakeAssetReference(spAbs, spVfs);
            result.SpeciesVfsPaths.push_back(spVfs);
            speciesToSave.emplace_back(spAbs, std::move(sp));
        }

        if (request.DryRun) {
            result.Success = true;
            return result;
        }

        std::error_code ec;
        std::filesystem::create_directories(result.DestinationPath.parent_path(), ec);
        for (const auto& [spAbs, sp] : speciesToSave) {
            std::filesystem::create_directories(spAbs.parent_path(), ec);
            if (!FoliageSpeciesAsset::Save(spAbs, sp)) {
                result.ErrorMessage = "Failed saving FoliageSpecies asset: " + PathToUtf8(spAbs);
                return result;
            }
        }

        FoliMetaHeaderPOD metaHdr{};
        metaHdr.Magic = 0x464F4C31u;
        metaHdr.CellCount = 0u;
        metaHdr.CellSizeMeters = std::clamp(request.CellSizeMeters, 16.0f, 512.0f);
        metaHdr.Reserved = 0u;

        std::vector<uint8_t> metaBytes(sizeof(metaHdr));
        std::memcpy(metaBytes.data(), &metaHdr, sizeof(metaHdr));

        SectionedBinaryWriter::SectionInput secMeta{};
        std::memcpy(secMeta.FourCC, "META", 4);
        secMeta.SchemaVersion = 1u;
        secMeta.Flags = KTDC_SECTION_MANDATORY;
        secMeta.Data = std::move(metaBytes);

        SectionedBinaryWriter::SectionInput secCell{};
        std::memcpy(secCell.FourCC, "CELL", 4);
        secCell.SchemaVersion = 1u;
        secCell.Flags = KTDC_SECTION_MANDATORY;

        std::vector<SectionedBinaryWriter::SectionInput> sections;
        sections.push_back(std::move(secMeta));
        sections.push_back(std::move(secCell));

        std::vector<uint8_t> ktdcBytes;
        const SHA256Digest productKey = SHA256Hasher::Compute(
            std::span<const uint8_t>(
                reinterpret_cast<const uint8_t*>(result.DestinationVfs.data()),
                result.DestinationVfs.size()));
        if (!SectionedBinaryWriter::Serialize("FOLI", productKey, sections, ktdcBytes, 0u, &result.ErrorMessage)) {
            if (result.ErrorMessage.empty()) result.ErrorMessage = "Failed serializing KTDC FOLI container";
            return result;
        }

        ParsedFoliageKtdc verified{};
        if (!FoliageCooker::ParseFoliageKtdc(ktdcBytes, verified, &result.ErrorMessage)) {
            if (result.ErrorMessage.empty()) result.ErrorMessage = "Self-check failed parsing KTDC FOLI container";
            return result;
        }

        if (!FileSystem::WriteBinaryFileAtomically(
                result.DestinationPath, ktdcBytes.data(), ktdcBytes.size(), &result.ErrorMessage)) {
            if (result.ErrorMessage.empty()) {
                result.ErrorMessage = "Failed writing KTDC FOLI file: " + PathToUtf8(result.DestinationPath);
            }
            return result;
        }

        if (!result.ScenePath.empty()) {
            SceneData sceneData;
            sceneData.SetPassiveOnlyDocument(true);

            std::string sceneName = PathToUtf8(result.ScenePath.stem());
            if (std::filesystem::exists(result.ScenePath, ec)) {
                const std::string rawSceneText = StripCarriageReturns(FileSystem::ReadTextFile(result.ScenePath));
                if (rawSceneText.empty() || !SceneDataDocument::Deserialize(rawSceneText, sceneData)) {
                    result.ErrorMessage = "SceneDataDocument::Deserialize failed on: " + PathToUtf8(result.ScenePath);
                    return result;
                }
                sceneName = ExtractSceneHeaderName(rawSceneText, sceneName);
            } else if (!request.CreateSceneIfMissing) {
                result.ErrorMessage = "Target scene does not exist: " + PathToUtf8(result.ScenePath);
                return result;
            }

            if (request.ReplaceExistingEntity) {
                std::vector<Entity> toDestroy;
                for (const auto id : sceneData.GetRegistry().view<TagComponent>()) {
                    Entity candidate{ id, &sceneData };
                    if (candidate.GetComponent<TagComponent>().Tag != result.SpawnedEntityTag) continue;
                    const bool isRoot = !candidate.HasComponent<HierarchyComponent>() ||
                                        candidate.GetComponent<HierarchyComponent>().Parent == entt::null;
                    if (isRoot) toDestroy.push_back(candidate);
                }
                for (Entity ent : toDestroy) {
                    sceneData.DestroyEntity(ent);
                }
            }

            if (request.AddWind && !SceneHasSection(sceneData, "GlobalWindComponent")) {
                Entity windEnt = sceneData.CreateEntity("Global Wind");
                windEnt.GetComponent<TransformComponent>() = TransformComponent(
                    glm::vec3(0.0f), glm::quat(1.0f, 0.0f, 0.0f, 0.0f), glm::vec3(1.0f));
                sceneData.StorePassiveSection(windEnt, "GlobalWindComponent", {
                    "      Direction: [ 0.707107 , 0.000000 , 0.707107 ]",
                    "      BaseSpeed: 2.800000",
                    "      TurbulenceStrength: 0.350000",
                    "      TurbulenceFrequency: 0.600000",
                    "      GustStrength: 1.200000",
                    "      GustFrequency: 0.250000",
                    "      Enabled: true"
                });
            }

            const std::string payloadText = BuildFoliageVolumePayload(request, result.DestinationVfs, result.SpeciesVfsPaths);
            const std::string payloadHex = TerrainCooker::HexEncode(payloadText);
            Entity foliageEnt = sceneData.CreateEntity(result.SpawnedEntityTag);
            foliageEnt.GetComponent<TransformComponent>() = TransformComponent(
                glm::vec3(0.0f), glm::quat(1.0f, 0.0f, 0.0f, 0.0f), glm::vec3(1.0f));
            sceneData.StorePassiveSection(foliageEnt, std::string(kFoliageVolumePassiveSection), {
                "      Schema: 1",
                "      Required: false",
                "      EntityReferences: false",
                "      Payload: " + payloadHex
            });
            sceneData.UpdateWorldTransforms();
            result.SpawnedEntityUUID = static_cast<uint64_t>(foliageEnt.GetUUID());

            const std::string outSceneText = ReplaceSceneHeaderName(SceneDataDocument::Serialize(sceneData), sceneName);
            std::filesystem::create_directories(result.ScenePath.parent_path(), ec);
            if (!FileSystem::WriteIdentifiedTextFile(result.ScenePath, outSceneText, &result.ErrorMessage)) {
                if (result.ErrorMessage.empty()) {
                    result.ErrorMessage = "Failed writing updated scene: " + PathToUtf8(result.ScenePath);
                }
                return result;
            }
        }

        assetDirGuard.reset();

        if (request.RunLint) {
            result.LintReport = RunProjectLint(result.ProjectPath, request.EnginePluginRoot);
            result.LintExecuted = true;
            result.LintPassed = result.LintReport.Passed();
            result.LintErrorCount = result.LintReport.ErrorCount;
            result.LintWarningCount = result.LintReport.WarningCount;
        }

        result.Success = true;
        return result;
    }

    std::string FoliageImportResult::FormatText() const {
        std::ostringstream oss;
        if (!Success) {
            oss << "KiteCooker import-foliage FAIL: " << ErrorMessage << "\n";
            return oss.str();
        }
        oss << "KiteCooker import-foliage " << (DryRun ? "DRY-RUN PASS" : "PASS") << "\n"
            << "  Name:        " << ResolvedName << "\n"
            << "  Container:   " << DestinationVfs << "\n"
            << "  Species:     " << SpeciesCount << "\n";
        if (!ScenePath.empty()) {
            oss << "  Scene:       " << PathToUtf8(ScenePath) << " (Entity: " << SpawnedEntityTag << ")\n";
        }
        if (LintExecuted) {
            oss << "  Lint:        " << (LintPassed ? "PASS" : "FAIL")
                << " (" << LintErrorCount << " errors, " << LintWarningCount << " warnings)\n";
        }
        return oss.str();
    }

    std::string FoliageImportResult::FormatJsonV1() const {
        std::ostringstream oss;
        oss << "{"
            << "\"schemaVersion\":1,"
            << "\"importer\":\"foliage\","
            << "\"status\":\"" << (Success ? "pass" : "fail") << "\","
            << "\"dryRun\":" << (DryRun ? "true" : "false") << ","
            << "\"error\":\"" << EscapeJsonString(ErrorMessage) << "\","
            << "\"projectPath\":\"" << EscapeJsonString(PathToUtf8(ProjectPath)) << "\","
            << "\"assetDirectory\":\"" << EscapeJsonString(PathToUtf8(AssetDirectory)) << "\","
            << "\"resolvedName\":\"" << EscapeJsonString(ResolvedName) << "\","
            << "\"destination\":\"" << EscapeJsonString(PathToUtf8(DestinationPath)) << "\","
            << "\"destinationVfs\":\"" << EscapeJsonString(DestinationVfs) << "\","
            << "\"scenePath\":\"" << EscapeJsonString(PathToUtf8(ScenePath)) << "\","
            << "\"speciesCount\":" << SpeciesCount << ","
            << "\"speciesVfs\":[";
        for (size_t i = 0; i < SpeciesVfsPaths.size(); ++i) {
            if (i > 0) oss << ",";
            oss << "\"" << EscapeJsonString(SpeciesVfsPaths[i]) << "\"";
        }
        oss << "],"
            << "\"spawnedEntityTag\":\"" << EscapeJsonString(SpawnedEntityTag) << "\","
            << "\"spawnedEntityUUID\":" << SpawnedEntityUUID << ","
            << "\"lintExecuted\":" << (LintExecuted ? "true" : "false") << ","
            << "\"lintPassed\":" << (LintPassed ? "true" : "false") << ","
            << "\"lintErrorCount\":" << LintErrorCount << ","
            << "\"lintWarningCount\":" << LintWarningCount
            << "}";
        return oss.str();
    }

} // namespace Kite
