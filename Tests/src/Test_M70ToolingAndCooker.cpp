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
#include <Kite/Components.hpp>
#include <Kite/DestructibleComponent.hpp>
#include <Kite/DestructibleMeshAsset.hpp>
#include <Kite/DestructionCooker.hpp>
#include <Kite/FileSystem.hpp>
#include <Kite/FractureGenerator.hpp>
#include <Kite/JobSystem.hpp>
#include <Kite/PhysicsComponents.hpp>
#include <Kite/PhysicsEngine.hpp>
#include <Kite/PhysicsScene.hpp>
#include <Kite/Scene.hpp>
#include <Kite/SceneDestructionSystem.hpp>
#include <Kite/ScriptableEntity.hpp>
#include <Kite/SDK/CoreTypes.hpp>
#include <Kite/SDK/Physics.hpp>

#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <string>
#include <vector>

namespace {

    static_assert(Kite::SDK::Version == 1u, "SDK::Version must stay 1");
    static_assert(std::is_standard_layout_v<Kite::SDK::PhysicsService> &&
                  std::is_trivially_copyable_v<Kite::SDK::PhysicsService>,
                  "SDK::PhysicsService must remain standard-layout trivially copyable POD");

    bool Check(bool cond, const std::string& msg) {
        if (!cond) std::cerr << "[FAIL] " << msg << "\n";
        return cond;
    }

    bool WriteText(const std::filesystem::path& p, const std::string& txt) {
        std::filesystem::create_directories(p.parent_path());
        std::ofstream f(p, std::ios::binary | std::ios::trunc);
        if (!f) return false;
        f.write(txt.data(), static_cast<std::streamsize>(txt.size()));
        return true;
    }

    bool HasLintCode(const Kite::AssetLintReport& report, const char* code) {
        for (const auto& d : report.Diagnostics) {
            if (d.Code == code) return true;
        }
        return false;
    }

    class TestDestructionScript : public Kite::ScriptableEntity {
    public:
        bool TestPoint(Kite::Entity target, const glm::vec3& p, const glm::vec3& dir, float dmg, float imp) const {
            return ApplyDestructiblePointDamage(target, p, dir, dmg, imp);
        }
        uint32_t TestRadial(const glm::vec3& c, float r, float dmg, float imp) const {
            return ApplyDestructibleRadialDamage(c, r, dmg, imp, 1.0f);
        }
        float TestRatio(Kite::Entity target) const { return GetDestructibleIntactRatio(target); }
        bool TestReset(Kite::Entity target) const { return ResetDestructible(target); }
    };

    bool TestScriptableHelpers() {
        using namespace Kite;
        std::cout << "[Suite] Testing M70 ABI v5 ScriptableEntity helpers...\n";
        bool ok = true;

        FractureRequest req{};
        req.Name = "ScriptWall";
        req.Mode = FractureMode::BrickMasonry;
        req.BrickGrid = { 4, 4, 1 };
        req.BoundsMin = { -2.0f, 0.0f, -0.25f };
        req.BoundsMax = {  2.0f, 2.5f,  0.25f };
        req.AnchorHeightThreshold = 0.7f;
        req.Seed = 77u;
        req.CookPhysicsHulls = true;
        auto asset = std::make_shared<DestructibleMeshData>();
        std::string err;
        ok &= Check(FractureGenerator::Generate(req, *asset, &err), "FractureGenerator failed: " + err);
        if (!ok) return false;

        Scene scene;
        PhysicsScene phys;
        scene.GetDestructionSystem().RegisterAsset("script/wall.kiteasset", asset);

        Entity wall = scene.CreateEntity("Wall");
        wall.GetComponent<TransformComponent>().Translation = { 0.0f, 0.0f, 0.0f };
        wall.AddComponent<DestructibleComponent>().DestructibleAssetPath = "script/wall.kiteasset";
        scene.UpdateWorldTransforms();

        TestDestructionScript script;
        script.SetEntity(wall);

        ok &= Check(std::abs(script.TestRatio(wall) - 1.0f) < 1e-4f, "Initial intact ratio == 1.0");
        ok &= Check(script.TestPoint(wall, { 0.0f, 1.8f, 0.0f }, { 0.0f, 0.0f, -1.0f }, 120.0f, 15.0f),
                    "ApplyDestructiblePointDamage failed");
        ok &= Check(script.TestRatio(wall) < 1.0f, "Intact ratio must drop after point damage");
        ok &= Check(script.TestReset(wall), "ResetDestructible failed");
        ok &= Check(std::abs(script.TestRatio(wall) - 1.0f) < 1e-4f, "Intact ratio must restore to 1.0");
        ok &= Check(script.TestRadial({ 0.0f, 1.5f, 0.0f }, 2.2f, 160.0f, 20.0f) > 0u,
                    "ApplyDestructibleRadialDamage detached 0 chunks");
        ok &= Check(script.TestRatio(wall) < 1.0f, "Intact ratio must drop after radial damage");

        scene.GetDestructionSystem().Clear(&phys);
        return ok;
    }

    bool TestCookerAndLintRules() {
        using namespace Kite;
        std::cout << "[Suite] Testing M70 DestructionCooker & K001-K004 Lint...\n";
        bool ok = true;

        const std::filesystem::path tmpRoot = std::filesystem::temp_directory_path() / "kite_m70_lint_test";
        std::error_code ec;
        std::filesystem::remove_all(tmpRoot, ec);
        std::filesystem::create_directories(tmpRoot / "Content" / "destruction");
        std::filesystem::create_directories(tmpRoot / "Content" / "materials");
        std::filesystem::create_directories(tmpRoot / "Content" / "scenes");

        // Dummy material & minimal project/scene
        const std::string projText =
            "Project:\n"
            "  SchemaVersion: 2\n"
            "  Name: M70LintTest\n"
            "  StartScene: scenes/Empty.kitescene\n"
            "  AssetDirectory: Content\n"
            "  DynamicAssetRoots:\n"
            "    - destruction\n"
            "    - materials\n";
        WriteText(tmpRoot / "M70LintTest.kiteproj", projText);
        WriteText(tmpRoot / "Content" / "materials" / "Interior.kiteasset",
                  "Asset Material \"Interior\" {\n  Version 1\n  UUID \"11111111-1111-1111-1111-111111111111\"\n}\n");
        WriteText(tmpRoot / "Content" / "scenes" / "Empty.kitescene",
                  "Scene: Empty\nEntities:\n");

        // Build valid destructible asset
        FractureRequest req{};
        req.Name = "ValidWall";
        req.Mode = FractureMode::BrickMasonry;
        req.BrickGrid = { 3, 3, 1 };
        req.BoundsMin = { -1.0f, 0.0f, -0.2f };
        req.BoundsMax = {  1.0f, 2.0f,  0.2f };
        req.AnchorHeightThreshold = 0.7f;
        req.InteriorMaterialPath = "materials/Interior.kiteasset";
        req.ExteriorMaterialPath = "materials/Interior.kiteasset";
        req.Seed = 42u;
        req.CookPhysicsHulls = true;

        DestructibleMeshData validData{};
        std::string err;
        ok &= Check(FractureGenerator::Generate(req, validData, &err), "Valid fracture generation failed: " + err);
        validData.FracBinPath = "ValidWall.fracbin";
        const auto validFracPath = tmpRoot / "Content" / "destruction" / "ValidWall.fracbin";
        const auto validDslPath = tmpRoot / "Content" / "destruction" / "ValidWall.kiteasset";
        ok &= Check(validData.SaveFracBin(validFracPath, &err), "SaveFracBin failed: " + err);
        WriteText(validDslPath, validData.SerializeAssetDSL());

        // Test DestructionCooker helpers
        const auto refs = DestructionCooker::CollectReferencedAssetPaths(validData);
        ok &= Check(refs.size() >= 2u, "CollectReferencedAssetPaths must return exterior + interior materials");
        std::vector<uint8_t> cookedBytes;
        std::string relBin;
        ok &= Check(DestructionCooker::ValidateAndCookDestructible(validDslPath, validData.SerializeAssetDSL(), cookedBytes, relBin, err),
                    "ValidateAndCookDestructible failed: " + err);
        ok &= Check(!cookedBytes.empty() && relBin == "ValidWall.fracbin", "Cooked bytes/relPath valid");

        // K001: missing .fracbin
        DestructibleMeshData k001 = validData;
        k001.Name = "MissingFrac";
        k001.FracBinPath = "DoesNotExist.fracbin";
        WriteText(tmpRoot / "Content" / "destruction" / "MissingFrac.kiteasset", k001.SerializeAssetDSL());

        // K002: > 24-vert hull (patch valid .fracbin header MaxHullVertexCount to 30)
        DestructibleMeshData k002 = validData;
        k002.Name = "OversizedHull";
        k002.FracBinPath = "OversizedHull.fracbin";
        WriteText(tmpRoot / "Content" / "destruction" / "OversizedHull.kiteasset", k002.SerializeAssetDSL());
        std::vector<uint8_t> k002Bytes;
        ok &= Check(validData.SerializeFracBinToBytes(k002Bytes, &err), "SerializeFracBinToBytes for K002 failed");
        if (k002Bytes.size() >= sizeof(DestructibleFracHeader)) {
            auto* hdr = reinterpret_cast<DestructibleFracHeader*>(k002Bytes.data());
            hdr->MaxHullVertexCount = 30u;
        }
        FileSystem::WriteBinaryFileAtomically(tmpRoot / "Content" / "destruction" / "OversizedHull.fracbin",
                                              k002Bytes.data(), k002Bytes.size(), &err);

        // K003: 0 Anchor chunks
        DestructibleMeshData k003 = validData;
        k003.Name = "NoAnchors";
        k003.FracBinPath = "NoAnchors.fracbin";
        for (auto& c : k003.Chunks) c.IsAnchor = 0u;
        k003.SaveFracBin(tmpRoot / "Content" / "destruction" / "NoAnchors.fracbin", &err);
        WriteText(tmpRoot / "Content" / "destruction" / "NoAnchors.kiteasset", k003.SerializeAssetDSL());

        // K004: Missing InteriorMaterialPath
        DestructibleMeshData k004 = validData;
        k004.Name = "NoInteriorMat";
        k004.FracBinPath = "NoInteriorMat.fracbin";
        k004.InteriorMaterialPath = "materials/MissingMat.kiteasset";
        validData.SaveFracBin(tmpRoot / "Content" / "destruction" / "NoInteriorMat.fracbin", &err);
        WriteText(tmpRoot / "Content" / "destruction" / "NoInteriorMat.kiteasset", k004.SerializeAssetDSL());

        AssetLintOptions opts{};
        opts.ProfileName = "Development";
        opts.ValidateM37ShaderPrewarm = false;
        const AssetLintReport report = AssetLinter::LintProject(tmpRoot / "M70LintTest.kiteproj", opts);

        ok &= Check(HasLintCode(report, "K001"), "AssetLinter must report K001 for missing/corrupt .fracbin");
        ok &= Check(HasLintCode(report, "K002"), "AssetLinter must report K002 for > 24-vert convex hull");
        ok &= Check(HasLintCode(report, "K003"), "AssetLinter must report K003 for 0 Anchor chunks");
        ok &= Check(HasLintCode(report, "K004"), "AssetLinter must report K004 for missing InteriorMaterialPath");

        std::cout << "[Metric] Lint diagnostics=" << report.Diagnostics.size()
                  << " K001=" << HasLintCode(report, "K001")
                  << " K002=" << HasLintCode(report, "K002")
                  << " K003=" << HasLintCode(report, "K003")
                  << " K004=" << HasLintCode(report, "K004") << "\n";

        std::filesystem::remove_all(tmpRoot, ec);
        return ok;
    }

} // namespace

int main() {
    Kite::PhysicsEngine::Init();
    struct PhysGuard {
        ~PhysGuard() {
            Kite::PhysicsEngine::Shutdown();
            if (Kite::JobSystem::IsInitialized() && Kite::JobSystem::IsMainThread()) {
                Kite::JobSystem::Shutdown();
            }
        }
    } pGuard;

    bool ok = true;
    ok &= TestScriptableHelpers();
    ok &= TestCookerAndLintRules();
    std::cout << (ok ? "[PASS] KiteM70ToolingAndCookerTests\n" : "[FAIL] KiteM70ToolingAndCookerTests\n");
    return ok ? 0 : 1;
}
