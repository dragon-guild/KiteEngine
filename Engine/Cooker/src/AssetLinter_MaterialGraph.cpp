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

#include <Kite/AssetLinter.hpp>
#include <Kite/AssetDSL.hpp>
#include <Kite/CookGraph.hpp>
#include <Kite/FileSystem.hpp>
#include <Kite/MaterialCustomHLSL.hpp>
#include <Kite/MaterialGraph.hpp>
#include <Kite/MaterialGraphHLSL.hpp>
#include <Kite/MaterialInstance.hpp>
#include <Kite/MaterialLightFunctionDomain.hpp>
#include <Kite/MaterialPermutationLedger.hpp>
#include <Kite/MaterialPostProcessDomain.hpp>
#include <Kite/MaterialUIDomain.hpp>
#include <Kite/MaterialUsageFlags.hpp>
#include <Kite/MaterialVolumeDomain.hpp>
#include <Kite/Path.hpp>
#include <Kite/SubsurfaceProfile.hpp>

#include <algorithm>
#include <cctype>
#include <string>
#include <string_view>
#include <vector>

namespace Kite::Detail {
namespace {

std::string LowerAsciiMG(std::string_view sv) {
    std::string out(sv);
    std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return out;
}

std::string NormKeyMG(std::string_view raw) {
    std::string s(raw);
    for (char& c : s) {
        if (c == '\\') c = '/';
    }
    while (s.rfind("./", 0) == 0) s.erase(0, 2);
    while (!s.empty() && s.front() == '/') s.erase(0, 1);
    s = LowerAsciiMG(s);
    if (s.rfind("assets/", 0) == 0) s.erase(0, 7);
    return s;
}

MaterialUsageFlag ClassifyPrimitiveUsageFromEdgeField(std::string_view field) {
    if (field.find("SkeletalMeshComponent") != std::string_view::npos) return MaterialUsageFlag::SkeletalMesh;
    if (field.find("VFXComponent") != std::string_view::npos || field.find("VFXEmitter") != std::string_view::npos || field.find("ParticleEmitter") != std::string_view::npos) return MaterialUsageFlag::Particles;
    if (field.find("DecalComponent") != std::string_view::npos) return MaterialUsageFlag::Decal;
    if (field.find("Terrain") != std::string_view::npos) return MaterialUsageFlag::Terrain;
    if (field.find("Foliage") != std::string_view::npos) return MaterialUsageFlag::InstancedFoliage;
    if (field.find("Spline") != std::string_view::npos) return MaterialUsageFlag::SplineMesh;
    if (field.find("Nanite") != std::string_view::npos) return MaterialUsageFlag::Nanite;
    if (field.find("MeshInstance3D") != std::string_view::npos || field.find("MaterialComponent") != std::string_view::npos) {
        return MaterialUsageFlag::StaticMesh;
    }
    return MaterialUsageFlag::None;
}

const CookSnapshotFile* ResolveSnapshotFileForEdge(const CookSnapshot& snapshot,
                                                   std::string_view sourcePath,
                                                   std::string_view targetPath) {
    const std::string targetNorm = NormKeyMG(targetPath);
    auto tIt = snapshot.FileIndexByKey.find(targetNorm);
    if (tIt == snapshot.FileIndexByKey.end()) {
        const std::filesystem::path relDir = PathFromUtf8(sourcePath).parent_path();
        if (!relDir.empty()) {
            const std::string joined = NormKeyMG(PathToUtf8((relDir / PathFromUtf8(targetPath)).lexically_normal()));
            tIt = snapshot.FileIndexByKey.find(joined);
        }
    }
    if (tIt == snapshot.FileIndexByKey.end() || tIt->second >= snapshot.Files.size()) {
        return nullptr;
    }
    return &snapshot.Files[tIt->second];
}

} // namespace

std::unordered_map<std::string, uint32_t> InferMaterialUsageMasksFromCookGraph(
    const CookSnapshot& snapshot,
    const CookGraph& graph) {
    std::unordered_map<std::string, uint32_t> masks;
    auto resolveToMasterKey = [&](const CookSnapshotFile& file) -> std::string {
        const AssetKind kind = AssetDSL::PeekAssetKindFromFile(file.AbsolutePath);
        if (kind == AssetKind::Material) {
            return file.NormalizedPath;
        }
        if (kind == AssetKind::MaterialInstance) {
            ResolvedMaterialInstance resolved{};
            if (MaterialInstanceResolver::ResolveFromPath(file.AbsolutePath, resolved, nullptr) &&
                !resolved.RootMasterPath.empty()) {
                return NormKeyMG(resolved.RootMasterPath);
            }
        }
        return {};
    };
    for (const auto& edge : graph.Edges) {
        if (edge.TargetKind != CookTargetKind::Material &&
            edge.TargetKind != CookTargetKind::MaterialInstance &&
            edge.TargetKind != CookTargetKind::MaterialGraph) {
            continue;
        }
        const MaterialUsageFlag flag = ClassifyPrimitiveUsageFromEdgeField(edge.SourceFieldOrNode);
        if (flag == MaterialUsageFlag::None) continue;
        const CookSnapshotFile* target = ResolveSnapshotFileForEdge(snapshot, edge.SourcePath, edge.TargetPath);
        if (!target) continue;
        const std::string masterKey = resolveToMasterKey(*target);
        if (!masterKey.empty()) {
            masks[masterKey] |= static_cast<uint32_t>(flag);
        }
    }
    return masks;
}

void LintMaterialGraphContracts(const CookSnapshot& snapshot,
                                const CookGraph& graph,
                                const AssetLintOptions& options,
                                std::vector<CookGraphDiagnostic>& outDiagnostics) {
    auto findProv = [&](const std::string& normKey, const std::string& relPath) -> std::vector<std::string> {
        if (const auto it = graph.ProvenanceByAsset.find(normKey);
            it != graph.ProvenanceByAsset.end() && !it->second.empty()) {
            return it->second;
        }
        return { relPath };
    };

    for (const auto& relPath : graph.ReachableRuntimeAssets) {
        const std::string normKey = NormKeyMG(relPath);
        const auto idxIt = snapshot.FileIndexByKey.find(normKey);
        if (idxIt == snapshot.FileIndexByKey.end() || idxIt->second >= snapshot.Files.size()) continue;
        const CookSnapshotFile& file = snapshot.Files[idxIt->second];
        if (LowerAsciiMG(PathToUtf8(PathFromUtf8(file.RelativePath).extension())) != ".kiteasset") continue;
        const AssetKind kind = AssetDSL::PeekAssetKindFromFile(file.AbsolutePath);
        const auto prov = findProv(normKey, file.RelativePath);

        if (kind == AssetKind::SubsurfaceProfile) {
            SubsurfaceProfileDocument sspDoc{};
            SubsurfaceProfileDiagnostic sspDiag{};
            if (!SubsurfaceProfileCodec::Load(file.AbsolutePath, sspDoc, &sspDiag)) {
                outDiagnostics.push_back(CookGraphDiagnostic{
                    CookGraphDiagnosticSeverity::Error, "M017", file.RelativePath,
                    sspDiag.Field.empty() ? "SubsurfaceProfile" : sspDiag.Field,
                    file.RelativePath,
                    "Invalid SubsurfaceProfile asset: " + sspDiag.Message,
                    prov
                });
            }
            continue;
        }

        auto validateProfileRef = [&](const std::string& profilePath, const std::string& fieldName) {
            if (profilePath.empty() || BuiltinSubsurfaceProfiles::IsBuiltinPath(profilePath)) {
                return;
            }
            const std::string refKey = NormKeyMG(profilePath);
            auto refIt = snapshot.FileIndexByKey.find(refKey);
            if (refIt == snapshot.FileIndexByKey.end()) {
                const std::filesystem::path relDir = PathFromUtf8(file.RelativePath).parent_path();
                if (!relDir.empty()) {
                    const std::string joined = NormKeyMG(PathToUtf8((relDir / PathFromUtf8(profilePath)).lexically_normal()));
                    refIt = snapshot.FileIndexByKey.find(joined);
                }
            }
            if (refIt == snapshot.FileIndexByKey.end() || refIt->second >= snapshot.Files.size()) {
                outDiagnostics.push_back(CookGraphDiagnostic{
                    CookGraphDiagnosticSeverity::Error, "M017", file.RelativePath,
                    fieldName, profilePath,
                    "Referenced SubsurfaceProfile '" + profilePath + "' is missing",
                    prov
                });
                return;
            }
            const CookSnapshotFile& targetFile = snapshot.Files[refIt->second];
            if (AssetDSL::PeekAssetKindFromFile(targetFile.AbsolutePath) != AssetKind::SubsurfaceProfile) {
                outDiagnostics.push_back(CookGraphDiagnostic{
                    CookGraphDiagnosticSeverity::Error, "M017", file.RelativePath,
                    fieldName, profilePath,
                    "Asset '" + profilePath + "' is not a SubsurfaceProfile",
                    prov
                });
                return;
            }
            SubsurfaceProfileDocument sspDoc{};
            SubsurfaceProfileDiagnostic sspDiag{};
            if (!SubsurfaceProfileCodec::Load(targetFile.AbsolutePath, sspDoc, &sspDiag)) {
                outDiagnostics.push_back(CookGraphDiagnostic{
                    CookGraphDiagnosticSeverity::Error, "M017", file.RelativePath,
                    fieldName, profilePath,
                    "Referenced SubsurfaceProfile '" + profilePath + "' is invalid: " + sspDiag.Message,
                    prov
                });
            }
        };

        if (kind == AssetKind::MaterialInstance) {
            MaterialInstanceDocument instDoc{};
            if (MaterialInstanceCodec::Load(file.AbsolutePath, instDoc, nullptr) &&
                instDoc.SubsurfaceProfileOverride && !instDoc.SubsurfaceProfileOverride->empty()) {
                validateProfileRef(*instDoc.SubsurfaceProfileOverride, "subsurfaceProfile");
            }
            continue;
        }
        if (kind != AssetKind::Material) continue;

        const std::string text = FileSystem::ReadTextFile(file.AbsolutePath);
        MaterialGraphDocument doc{};
        MaterialGraphDiagnostic parseDiag{};
        if (!MaterialGraph::Parse(text, doc, &parseDiag)) {
            if (parseDiag.Code == "MG_CUSTOM_HLSL_FORBIDDEN" ||
                parseDiag.Code == "MG_CUSTOM_HLSL_INCLUDE" ||
                parseDiag.Code == "MG_CUSTOM_HLSL_CODE") {
                outDiagnostics.push_back(CookGraphDiagnostic{
                    CookGraphDiagnosticSeverity::Error, "M014", file.RelativePath,
                    "Node." + std::to_string(parseDiag.NodeID) + ".code", parseDiag.Code,
                    parseDiag.Message,
                    prov
                });
            } else if (parseDiag.Code == "MG_DOMAIN_UNKNOWN" ||
                       parseDiag.Code == "MG_DOMAIN_ILLEGAL_NODE" ||
                       parseDiag.Code == "MG_DOMAIN_ILLEGAL_OUTPUT" ||
                       parseDiag.Code == "MG_DECAL") {
                outDiagnostics.push_back(CookGraphDiagnostic{
                    CookGraphDiagnosticSeverity::Error, "M015", file.RelativePath,
                    parseDiag.Field.empty() ? "domain" : parseDiag.Field, parseDiag.Code,
                    parseDiag.Message,
                    prov
                });
            }
            continue;
        }

        MaterialGraphDiagnostic domainDiag{};
        if (!ValidateMaterialGraphDomainContract(doc, &domainDiag)) {
            outDiagnostics.push_back(CookGraphDiagnostic{
                CookGraphDiagnosticSeverity::Error, "M015", file.RelativePath,
                domainDiag.Field.empty() ? "domain" : domainDiag.Field, domainDiag.Code,
                domainDiag.Message,
                prov
            });
        }

        if (!doc.SubsurfaceProfilePath.empty()) {
            validateProfileRef(doc.SubsurfaceProfilePath, "subsurfaceProfile");
        }
        for (const auto& node : doc.Nodes) {
            if (node.Type != "CustomHLSL") continue;
            MaterialGraphDiagnostic customDiag{};
            if (!ValidateCustomHLSLNode(node, nullptr, &customDiag)) {
                outDiagnostics.push_back(CookGraphDiagnostic{
                    CookGraphDiagnosticSeverity::Error, "M014", file.RelativePath,
                    "Node." + std::to_string(node.ID) + ".code", customDiag.Code,
                    customDiag.Message,
                    prov
                });
            }
        }

        MaterialGraphBindlessEligibility elig{};
        (void)MaterialGraphHLSL::EvaluateBindlessEligibility(doc, elig, nullptr);
        if (elig.TextureCount > kMaxMaterialGraphBindlessTexturesTier2) {
            outDiagnostics.push_back(CookGraphDiagnostic{
                CookGraphDiagnosticSeverity::Warning, "M016", file.RelativePath,
                "Textures", std::to_string(elig.TextureCount),
                "MaterialGraph samples " + std::to_string(elig.TextureCount) +
                    " textures (max " + std::to_string(kMaxMaterialGraphBindlessTexturesTier2) +
                    " for space9 bindless); asset will route to fixed-slot space1 fallback",
                prov
            });
        }

        if (doc.Domain == "PostProcess") {
            MaterialGraphDiagnostic ppDiag{};
            if (!ValidatePostProcessSceneTextures(doc, true, true, true, &ppDiag)) {
                outDiagnostics.push_back(CookGraphDiagnostic{
                    CookGraphDiagnosticSeverity::Error, "M018", file.RelativePath,
                    ppDiag.Field.empty() ? "PostProcess" : ppDiag.Field,
                    ppDiag.Code,
                    ppDiag.Message,
                    prov
                });
            } else if (!ValidatePostProcessSceneTextures(doc, false, false, false, &ppDiag)) {
                outDiagnostics.push_back(CookGraphDiagnostic{
                    CookGraphDiagnosticSeverity::Warning, "M018", file.RelativePath,
                    ppDiag.Field.empty() ? "PostProcess" : ppDiag.Field,
                    ppDiag.Code,
                    ppDiag.Message + " (consider fallback='Constant' for Forward compatibility)",
                    prov
                });
            }
        }
        if (doc.Domain == "LightFunction") {
            MaterialGraphDiagnostic lfDiag{};
            if (!ValidateLightFunctionGraph(doc, &lfDiag)) {
                outDiagnostics.push_back(CookGraphDiagnostic{
                    CookGraphDiagnosticSeverity::Error, "M020", file.RelativePath,
                    lfDiag.Field.empty() ? "LightFunction" : lfDiag.Field,
                    lfDiag.Code,
                    lfDiag.Message,
                    prov
                });
            }
        }
        if (doc.Domain == "UI") {
            MaterialGraphDiagnostic uiDiag{};
            if (!ValidateUIMaterialGraph(doc, &uiDiag)) {
                outDiagnostics.push_back(CookGraphDiagnostic{
                    CookGraphDiagnosticSeverity::Error, "M020", file.RelativePath,
                    uiDiag.Field.empty() ? "UI" : uiDiag.Field,
                    uiDiag.Code,
                    uiDiag.Message,
                    prov
                });
            }
        }
        if (doc.Domain == "Volume") {
            MaterialGraphDiagnostic volDiag{};
            if (!ValidateVolumeMaterialGraph(doc, &volDiag)) {
                outDiagnostics.push_back(CookGraphDiagnostic{
                    CookGraphDiagnosticSeverity::Error, "M020", file.RelativePath,
                    volDiag.Field.empty() ? "Volume" : volDiag.Field,
                    volDiag.Code,
                    volDiag.Message,
                    prov
                });
            }
        }
    }

    // M020: Validate LightFunctionMaterialPath edges on lights reference existing Domain="LightFunction" materials.
    for (const auto& edge : graph.Edges) {
        if (!edge.SourceFieldOrNode.ends_with(".LightFunctionMaterialPath") || edge.TargetPath.empty()) {
            continue;
        }
        const auto edgeProv = findProv(NormKeyMG(edge.SourcePath), edge.SourcePath);
        const std::string targetNorm = NormKeyMG(edge.TargetPath);
        auto tIt = snapshot.FileIndexByKey.find(targetNorm);
        if (tIt == snapshot.FileIndexByKey.end()) {
            const std::filesystem::path relDir = PathFromUtf8(edge.SourcePath).parent_path();
            if (!relDir.empty()) {
                const std::string joined = NormKeyMG(PathToUtf8((relDir / PathFromUtf8(edge.TargetPath)).lexically_normal()));
                tIt = snapshot.FileIndexByKey.find(joined);
            }
        }
        if (tIt == snapshot.FileIndexByKey.end() || tIt->second >= snapshot.Files.size()) {
            outDiagnostics.push_back(CookGraphDiagnostic{
                CookGraphDiagnosticSeverity::Error, "M020", edge.SourcePath,
                edge.SourceFieldOrNode, edge.TargetPath,
                "Referenced LightFunction material '" + edge.TargetPath + "' is missing",
                edgeProv
            });
            continue;
        }
        const CookSnapshotFile& targetFile = snapshot.Files[tIt->second];
        if (AssetDSL::PeekAssetKindFromFile(targetFile.AbsolutePath) != AssetKind::Material) {
            outDiagnostics.push_back(CookGraphDiagnostic{
                CookGraphDiagnosticSeverity::Error, "M020", edge.SourcePath,
                edge.SourceFieldOrNode, edge.TargetPath,
                "Asset '" + edge.TargetPath + "' referenced by LightFunctionMaterialPath is not a Material asset",
                edgeProv
            });
            continue;
        }
        MaterialGraphDocument lfDoc{};
        MaterialGraphDiagnostic lfErr{};
        const std::string lfText = FileSystem::ReadTextFile(targetFile.AbsolutePath);
        if (!MaterialGraph::Parse(lfText, lfDoc, &lfErr) || lfDoc.Domain != "LightFunction" ||
            !ValidateLightFunctionGraph(lfDoc, &lfErr)) {
            outDiagnostics.push_back(CookGraphDiagnostic{
                CookGraphDiagnosticSeverity::Error, "M020", edge.SourcePath,
                edge.SourceFieldOrNode, edge.TargetPath,
                lfErr.Message.empty()
                    ? ("Material '" + edge.TargetPath + "' must use Domain = 'LightFunction'")
                    : lfErr.Message,
                edgeProv
            });
        }
    }

    // M020: Validate LocalFogVolumeComponent.MaterialPath edges reference existing Domain="Volume" materials/instances.
    for (const auto& edge : graph.Edges) {
        if (edge.SourceFieldOrNode.find(".LocalFogVolumeComponent.") == std::string::npos ||
            !edge.SourceFieldOrNode.ends_with(".MaterialPath") || edge.TargetPath.empty()) {
            continue;
        }
        const auto edgeProv = findProv(NormKeyMG(edge.SourcePath), edge.SourcePath);
        const std::string targetNorm = NormKeyMG(edge.TargetPath);
        auto tIt = snapshot.FileIndexByKey.find(targetNorm);
        if (tIt == snapshot.FileIndexByKey.end()) {
            const std::filesystem::path relDir = PathFromUtf8(edge.SourcePath).parent_path();
            if (!relDir.empty()) {
                const std::string joined = NormKeyMG(PathToUtf8((relDir / PathFromUtf8(edge.TargetPath)).lexically_normal()));
                tIt = snapshot.FileIndexByKey.find(joined);
            }
        }
        if (tIt == snapshot.FileIndexByKey.end() || tIt->second >= snapshot.Files.size()) {
            outDiagnostics.push_back(CookGraphDiagnostic{
                CookGraphDiagnosticSeverity::Error, "M020", edge.SourcePath,
                edge.SourceFieldOrNode, edge.TargetPath,
                "Referenced Volume material '" + edge.TargetPath + "' is missing",
                edgeProv
            });
            continue;
        }
        const CookSnapshotFile& targetFile = snapshot.Files[tIt->second];
        const AssetKind kind = AssetDSL::PeekAssetKindFromFile(targetFile.AbsolutePath);
        MaterialGraphDocument volDoc{};
        MaterialGraphDiagnostic volErr{};
        if (kind == AssetKind::MaterialInstance) {
            ResolvedMaterialInstance resolved{};
            if (!MaterialInstanceResolver::ResolveFromPath(targetFile.AbsolutePath, resolved, &volErr)) {
                outDiagnostics.push_back(CookGraphDiagnostic{
                    CookGraphDiagnosticSeverity::Error, "M020", edge.SourcePath,
                    edge.SourceFieldOrNode, edge.TargetPath,
                    volErr.Message.empty() ? ("Failed to resolve Volume MaterialInstance '" + edge.TargetPath + "'") : volErr.Message,
                    edgeProv
                });
                continue;
            }
            volDoc = std::move(resolved.EffectiveMasterGraph);
        } else if (kind == AssetKind::Material) {
            const std::string volText = FileSystem::ReadTextFile(targetFile.AbsolutePath);
            if (!MaterialGraph::Parse(volText, volDoc, &volErr)) {
                outDiagnostics.push_back(CookGraphDiagnostic{
                    CookGraphDiagnosticSeverity::Error, "M020", edge.SourcePath,
                    edge.SourceFieldOrNode, edge.TargetPath,
                    volErr.Message.empty() ? ("Failed to parse Volume material '" + edge.TargetPath + "'") : volErr.Message,
                    edgeProv
                });
                continue;
            }
        } else {
            outDiagnostics.push_back(CookGraphDiagnostic{
                CookGraphDiagnosticSeverity::Error, "M020", edge.SourcePath,
                edge.SourceFieldOrNode, edge.TargetPath,
                "Asset '" + edge.TargetPath + "' referenced by LocalFogVolumeComponent.MaterialPath is not a Material or MaterialInstance asset",
                edgeProv
            });
            continue;
        }
        if (volDoc.Domain != "Volume" || !ValidateVolumeMaterialGraph(volDoc, &volErr)) {
            outDiagnostics.push_back(CookGraphDiagnostic{
                CookGraphDiagnosticSeverity::Error, "M020", edge.SourcePath,
                edge.SourceFieldOrNode, edge.TargetPath,
                volErr.Message.empty() ? ("Material '" + edge.TargetPath + "' must use Domain = 'Volume'") : volErr.Message,
                edgeProv
            });
        }
    }

    // M020: Validate UI[...].material edges reference existing Domain="UI" materials/instances.
    for (const auto& edge : graph.Edges) {
        if (!edge.SourceFieldOrNode.starts_with("UI[") ||
            !edge.SourceFieldOrNode.ends_with(".material") ||
            edge.TargetPath.empty()) {
            continue;
        }
        const auto edgeProv = findProv(NormKeyMG(edge.SourcePath), edge.SourcePath);
        const CookGraphDiagnosticSeverity sev =
            (edge.Requirement == AssetEdgeRequirement::OptionalWithFallback)
                ? CookGraphDiagnosticSeverity::Warning
                : CookGraphDiagnosticSeverity::Error;
        const std::string targetNorm = NormKeyMG(edge.TargetPath);
        auto tIt = snapshot.FileIndexByKey.find(targetNorm);
        if (tIt == snapshot.FileIndexByKey.end()) {
            const std::filesystem::path relDir = PathFromUtf8(edge.SourcePath).parent_path();
            if (!relDir.empty()) {
                const std::string joined = NormKeyMG(PathToUtf8((relDir / PathFromUtf8(edge.TargetPath)).lexically_normal()));
                tIt = snapshot.FileIndexByKey.find(joined);
            }
        }
        if (tIt == snapshot.FileIndexByKey.end() || tIt->second >= snapshot.Files.size()) {
            outDiagnostics.push_back(CookGraphDiagnostic{
                sev, "M020", edge.SourcePath,
                edge.SourceFieldOrNode, edge.TargetPath,
                "Referenced UI material '" + edge.TargetPath + "' is missing",
                edgeProv
            });
            continue;
        }
        const CookSnapshotFile& targetFile = snapshot.Files[tIt->second];
        const AssetKind kind = AssetDSL::PeekAssetKindFromFile(targetFile.AbsolutePath);
        MaterialGraphDocument uiDoc{};
        MaterialGraphDiagnostic uiErr{};
        if (kind == AssetKind::MaterialInstance) {
            ResolvedMaterialInstance resolved{};
            if (!MaterialInstanceResolver::ResolveFromPath(targetFile.AbsolutePath, resolved, &uiErr)) {
                outDiagnostics.push_back(CookGraphDiagnostic{
                    sev, "M020", edge.SourcePath,
                    edge.SourceFieldOrNode, edge.TargetPath,
                    uiErr.Message.empty()
                        ? ("Failed to resolve UI MaterialInstance '" + edge.TargetPath + "'")
                        : uiErr.Message,
                    edgeProv
                });
                continue;
            }
            uiDoc = std::move(resolved.EffectiveMasterGraph);
        } else if (kind == AssetKind::Material) {
            const std::string uiText = FileSystem::ReadTextFile(targetFile.AbsolutePath);
            if (!MaterialGraph::Parse(uiText, uiDoc, &uiErr)) {
                outDiagnostics.push_back(CookGraphDiagnostic{
                    sev, "M020", edge.SourcePath,
                    edge.SourceFieldOrNode, edge.TargetPath,
                    uiErr.Message.empty()
                        ? ("Failed to parse UI material '" + edge.TargetPath + "'")
                        : uiErr.Message,
                    edgeProv
                });
                continue;
            }
        } else {
            outDiagnostics.push_back(CookGraphDiagnostic{
                sev, "M020", edge.SourcePath,
                edge.SourceFieldOrNode, edge.TargetPath,
                "Asset '" + edge.TargetPath + "' referenced by UI material is not a Material or MaterialInstance asset",
                edgeProv
            });
            continue;
        }
        if (uiDoc.Domain != "UI" || !ValidateUIMaterialGraph(uiDoc, &uiErr)) {
            outDiagnostics.push_back(CookGraphDiagnostic{
                sev, "M020", edge.SourcePath,
                edge.SourceFieldOrNode, edge.TargetPath,
                uiErr.Message.empty()
                    ? ("Material '" + edge.TargetPath + "' must use Domain = 'UI'")
                    : uiErr.Message,
                edgeProv
            });
        }
    }

    // M021: Missing explicit Usage flag for primitive assignments (preserving M52 R23's M013).
    const auto inferredMasks = InferMaterialUsageMasksFromCookGraph(snapshot, graph);
    for (const auto& edge : graph.Edges) {
        if (edge.TargetKind != CookTargetKind::Material &&
            edge.TargetKind != CookTargetKind::MaterialInstance &&
            edge.TargetKind != CookTargetKind::MaterialGraph) {
            continue;
        }
        const MaterialUsageFlag requiredFlag = ClassifyPrimitiveUsageFromEdgeField(edge.SourceFieldOrNode);
        if (requiredFlag == MaterialUsageFlag::None) continue;
        const CookSnapshotFile* target = ResolveSnapshotFileForEdge(snapshot, edge.SourcePath, edge.TargetPath);
        if (!target) continue;

        MaterialGraphDocument masterDoc{};
        const AssetKind kind = AssetDSL::PeekAssetKindFromFile(target->AbsolutePath);
        if (kind == AssetKind::Material) {
            if (!MaterialGraph::Parse(FileSystem::ReadTextFile(target->AbsolutePath), masterDoc, nullptr)) continue;
        } else if (kind == AssetKind::MaterialInstance) {
            ResolvedMaterialInstance resolved{};
            if (!MaterialInstanceResolver::ResolveFromPath(target->AbsolutePath, resolved, nullptr)) continue;
            masterDoc = std::move(resolved.EffectiveMasterGraph);
        } else {
            continue;
        }
        if (masterDoc.Domain != "Surface" || masterDoc.Usage.empty()) {
            continue;
        }
        const uint32_t mask = MaterialUsageMaskFromList(masterDoc.Usage);
        if (!HasMaterialUsage(mask, true, requiredFlag)) {
            const auto edgeProv = findProv(NormKeyMG(edge.SourcePath), edge.SourcePath);
            outDiagnostics.push_back(CookGraphDiagnostic{
                CookGraphDiagnosticSeverity::Error, "M021", edge.SourcePath,
                edge.SourceFieldOrNode, edge.TargetPath,
                std::string("MaterialGraph '") + masterDoc.Name + "' declares explicit Usage but is missing required flag '" +
                    MaterialUsageFlagName(requiredFlag) + "' for primitive assignment",
                edgeProv
            });
        }
    }

    // M019: Permutation ledger budget enforcement across reachable MaterialGraphs.
    size_t totalProjectDescs = 0u;
    for (const auto& relPath : graph.ReachableRuntimeAssets) {
        const std::string normKey = NormKeyMG(relPath);
        const auto idxIt = snapshot.FileIndexByKey.find(normKey);
        if (idxIt == snapshot.FileIndexByKey.end() || idxIt->second >= snapshot.Files.size()) continue;
        const CookSnapshotFile& file = snapshot.Files[idxIt->second];
        if (LowerAsciiMG(PathToUtf8(PathFromUtf8(file.RelativePath).extension())) != ".kiteasset") continue;
        if (AssetDSL::PeekAssetKindFromFile(file.AbsolutePath) != AssetKind::Material) continue;

        MaterialGraphDocument doc{};
        if (!MaterialGraph::Parse(FileSystem::ReadTextFile(file.AbsolutePath), doc, nullptr)) continue;
        uint32_t maskOverride = 0u;
        if (doc.Usage.empty()) {
            if (auto mIt = inferredMasks.find(normKey); mIt != inferredMasks.end()) {
                maskOverride = mIt->second;
            }
        }
        MaterialPermutationEntry entry{};
        if (!ComputeMaterialPermutationEntry(doc, file.RelativePath, entry, nullptr, maskOverride)) {
            continue;
        }
        totalProjectDescs += entry.TotalDescs;
        if (options.MaxMaterialPermutationsPerMaterial > 0u &&
            entry.TotalDescs > options.MaxMaterialPermutationsPerMaterial) {
            outDiagnostics.push_back(CookGraphDiagnostic{
                CookGraphDiagnosticSeverity::Error, "M019", file.RelativePath,
                "PermutationBudget", std::to_string(entry.TotalDescs),
                "MaterialGraph '" + doc.Name + "' exceeds per-material permutation budget (" +
                    std::to_string(entry.TotalDescs) + " > " +
                    std::to_string(options.MaxMaterialPermutationsPerMaterial) + " descs)",
                findProv(normKey, file.RelativePath)
            });
        }
    }
    if (options.MaxProjectMaterialPermutations > 0u &&
        totalProjectDescs > options.MaxProjectMaterialPermutations) {
        outDiagnostics.push_back(CookGraphDiagnostic{
            CookGraphDiagnosticSeverity::Error, "M019", "",
            "ProjectPermutationBudget", std::to_string(totalProjectDescs),
            "Project total MaterialGraph permutation count exceeds budget (" +
                std::to_string(totalProjectDescs) + " > " +
                std::to_string(options.MaxProjectMaterialPermutations) + " descs)",
            {}
        });
    }
}

} // namespace Kite::Detail
