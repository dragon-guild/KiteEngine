#include <Kite/AssetLinter.hpp>
#include <Kite/AssetDSL.hpp>
#include <Kite/CookGraph.hpp>
#include <Kite/FileSystem.hpp>
#include <Kite/MaterialCustomHLSL.hpp>
#include <Kite/MaterialGraph.hpp>
#include <Kite/MaterialGraphHLSL.hpp>
#include <Kite/Path.hpp>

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
        if (AssetDSL::PeekAssetKindFromFile(file.AbsolutePath) != AssetKind::Material) continue;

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
                    findProv(normKey, file.RelativePath)
                });
            }
            continue;
        }

        const auto prov = findProv(normKey, file.RelativePath);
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
    }
}

} // namespace Kite::Detail
