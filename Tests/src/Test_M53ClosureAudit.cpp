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
#include <Kite/BuiltinMasterMaterials.hpp>
#include <Kite/Entity.hpp>
#include <Kite/FileSystem.hpp>
#include <Kite/MaterialGraph.hpp>
#include <Kite/Project.hpp>
#include <Kite/ProjectSerializer.hpp>
#include <Kite/Scene.hpp>
#include <Kite/SceneSerializer.hpp>
#include <Kite/ShaderPrewarmer.hpp>

#include <array>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <set>
#include <string>
#include <vector>

using namespace Kite;

namespace {

    int g_Failures = 0;

    void Check(bool cond, const std::string& msg) {
        if (!cond) {
            std::cerr << "[FAIL] " << msg << "\n";
            ++g_Failures;
        }
    }

    void WriteText(const std::filesystem::path& p, const std::string& text) {
        std::filesystem::create_directories(p.parent_path());
        std::ofstream f(p, std::ios::binary | std::ios::trunc);
        f << text;
    }

    bool HasCode(const std::vector<CookGraphDiagnostic>& diags, const std::string& code) {
        for (const auto& d : diags) {
            if (d.Code == code) return true;
        }
        return false;
    }

} // namespace

int main() {
    const std::filesystem::path root = KITE_SOURCE_DIR;

    // 1. ShaderPrewarmer::AuditM53MaterialShaders (0 issues across DXIL + SPIR-V + <= 64 DWORDs + 6 masters)
    std::vector<M37ShaderAuditIssue> auditIssues;
    const bool auditOk = ShaderPrewarmer::AuditM53MaterialShaders(root / "Engine/Resources/Shaders", auditIssues);
    if (!auditOk) {
        for (const auto& iss : auditIssues) {
            std::cerr << "[AUDIT] " << iss.Filename << ":" << iss.EntryPoint << " [" << iss.ReasonCode << "] " << iss.Message << "\n";
        }
    }
    Check(auditOk && auditIssues.empty(), "AuditM53MaterialShaders must pass with 0 issues");

    // 2. Lint M015 (domain/output mismatch) on negative fixture, plus verify M013 stays reserved for MaterialLayer
    const auto tmpDir = std::filesystem::temp_directory_path() / "kite_s30_closure_lint";
    std::error_code ec;
    std::filesystem::remove_all(tmpDir, ec);
    std::filesystem::create_directories(tmpDir / "assets/materials");
    std::filesystem::create_directories(tmpDir / "assets/scenes");

    auto proj = std::make_shared<Project>();
    proj->GetConfig().Name = "S30Lint";
    proj->GetConfig().AssetDirectory = "assets";
    proj->GetConfig().StartScene = "scenes/Start.kitescene";
    Check(ProjectSerializer(proj).Serialize(tmpDir / "Project.kiteproj"), "Save temp project");

    MaterialGraphDocument badDomain = MaterialGraph::Create("M_BadDomain");
    badDomain.SchemaVersion = 2;
    badDomain.Domain = "InvalidDomainXYZ";
    std::string badSrc;
    MaterialGraphDiagnostic serDiag{};
    // Serialize as valid Surface first, then rewrite domain to invalid token to test M015 lint path
    MaterialGraphDocument validSurf = MaterialGraph::Create("M_BadDomain");
    Check(MaterialGraph::Serialize(validSurf, badSrc, &serDiag), "Serialize base M_BadDomain: " + serDiag.Message);
    const size_t namePos = badSrc.find("name: \"M_BadDomain\"");
    if (namePos != std::string::npos) {
        badSrc.replace(badSrc.find("schemaVersion: 1"), 16, "schemaVersion: 2");
        badSrc.insert(badSrc.find("\n", badSrc.find("name: \"M_BadDomain\"")) + 1, "  domain: \"InvalidDomainXYZ\"\n");
    }
    WriteText(tmpDir / "assets/materials/M_BadDomain.kiteasset", badSrc);

    Scene scene;
    Entity e = scene.CreateEntity("BadDomainCube");
    e.AddComponent<MeshInstance3D>();
    auto& mat = e.AddComponent<MaterialComponent>();
    mat.UseMaterialGraph = true;
    mat.AssetPath = "materials/M_BadDomain.kiteasset";
    Check(SceneSerializer(&scene).Serialize((tmpDir / "assets/scenes/Start.kitescene").string()), "Save temp scene");

    AssetLintOptions lintOpts{};
    lintOpts.ValidateM37ShaderPrewarm = false;
    lintOpts.ValidateTextures = false;
    lintOpts.ValidateNaniteGeometry = false;
    lintOpts.ValidateLightingAndColorAssets = false;
    const AssetLintReport report = AssetLinter::LintProject(tmpDir / "Project.kiteproj", lintOpts);
    if (!HasCode(report.Diagnostics, "M015")) {
        for (const auto& d : report.Diagnostics) {
            std::cerr << "[DIAG] " << d.Code << " " << d.SourcePath << " " << d.Message << "\n";
        }
    }
    Check(HasCode(report.Diagnostics, "M015"), "Expected M015 diagnostic on invalid domain fixture");
    std::filesystem::remove_all(tmpDir, ec);

    // Verify M014-M021 code definitions remain documented & distinct from M013 in AssetLinter sources
    const std::string lintMatSrc = FileSystem::ReadTextFile(root / "Engine/Cooker/src/AssetLinter_Material.cpp");
    const std::string lintGraphSrc = FileSystem::ReadTextFile(root / "Engine/Cooker/src/AssetLinter_MaterialGraph.cpp");
    Check(lintMatSrc.find("\"M013\"") != std::string::npos, "M013 remains reserved for M52 R23 MaterialLayer/LayerBlend");
    for (const char* code : {"\"M014\"", "\"M015\"", "\"M016\"", "\"M017\"", "\"M018\"", "\"M019\"", "\"M020\"", "\"M021\""}) {
        Check(lintGraphSrc.find(code) != std::string::npos || lintMatSrc.find(code) != std::string::npos,
              std::string("Lint code missing from AssetLinter sources: ") + code);
    }

    // 3. Legacy 6-scene compatibility matrix
    const std::array<const char*, 6> kLegacyScenes = {
        "Samples/AnimationDemo/Content/scenes/HumanoidLocomotion.kitescene",
        "Samples/Sandbox/Content/scenes/Island_Map.kitescene",
        "Samples/Sandbox/Content/scenes/M15_Showcase.kitescene",
        "Samples/Sandbox/Content/scenes/Test.kitescene",
        "Samples/VFXDemo/assets/scenes/VFXGallery.kitescene",
        "Plugins/Vehicle/Content/Scenes/SampleVehicle.kitescene"
    };
    uint32_t validScenes = 0u;
    for (const char* rel : kLegacyScenes) {
        const auto p = root / rel;
        if (!std::filesystem::is_regular_file(p)) {
            std::cout << "[INFO] Optional scene not present: " << rel << "\n";
            continue;
        }
        const std::string txt = FileSystem::ReadTextFile(p);
        Check(!txt.empty() && txt.find("Scene:") != std::string::npos && txt.find("Entities:") != std::string::npos,
              std::string("Legacy scene malformed: ") + rel);
        ++validScenes;
    }
    Check(validScenes >= 5u, "Expected at least 5 legacy scenes validated (found " + std::to_string(validScenes) + ")");
    std::cout << "[INFO] Legacy scenes validated: " << validScenes << "/6\n";

    // 4. Plugin materials audit (M_TerrainSplat + 5 plugins)
    Check(BuiltinMasterMaterials::FindBuiltin(BuiltinMasterMaterials::kTerrainSplat) != nullptr,
          "M_TerrainSplat builtin master must exist");
    const std::array<const char*, 5> kPlugins = {"Foliage", "Spline", "Terrain", "Vehicle", "Water"};
    uint32_t pluginCount = 0u;
    uint32_t pluginMatsChecked = 0u;
    for (const char* name : kPlugins) {
        const auto pdir = root / "Plugins" / name;
        if (!std::filesystem::is_directory(pdir)) continue;
        ++pluginCount;
        for (const auto& entry : std::filesystem::recursive_directory_iterator(pdir)) {
            if (!entry.is_regular_file() || entry.path().extension() != ".kiteasset") continue;
            const std::string raw = FileSystem::ReadTextFile(entry.path());
            if (raw.find("Material {") != std::string::npos && raw.find("type: \"Graph\"") != std::string::npos) {
                MaterialGraphDocument doc{};
                MaterialGraphDiagnostic d{};
                Check(MaterialGraph::Parse(raw, doc, &d),
                      "Plugin material parse failed: " + entry.path().string() + " (" + d.Message + ")");
                ++pluginMatsChecked;
            }
        }
    }
    Check(pluginCount == 5u, "Expected 5 plugins under Plugins/");
    std::cout << "[INFO] Plugins scanned: " << pluginCount << ", graph materials checked: " << pluginMatsChecked << "\n";

    if (g_Failures == 0) {
        std::cout << "[PASS] KiteM53ClosureAuditTests\n";
        return 0;
    }
    return 1;
}
