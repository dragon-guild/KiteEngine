#include <Kite/AssetLinter.hpp>
#include <Kite/AssetDSL.hpp>
#include <Kite/CookGraph.hpp>
#include <Kite/FileSystem.hpp>
#include <Kite/MaterialCustomHLSL.hpp>
#include <Kite/MaterialGraph.hpp>
#include <Kite/MaterialGraphHLSL.hpp>
#include <Kite/MaterialInstance.hpp>
#include <Kite/MaterialPostProcessDomain.hpp>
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

} // namespace

void LintMaterialGraphContracts(const CookSnapshot& snapshot,
                                const CookGraph& graph,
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
            }
            continue;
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
    }
}

} // namespace Kite::Detail
