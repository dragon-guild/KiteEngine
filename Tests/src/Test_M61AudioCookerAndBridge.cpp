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

#include <Kite/AnimationComponents.hpp>
#include <Kite/AssetLinter.hpp>
#include <Kite/AssetTypes.hpp>
#include <Kite/AudioCooker.hpp>
#include <Kite/AudioEngine.hpp>
#include <Kite/Components.hpp>
#include <Kite/Entity.hpp>
#include <Kite/FileSystem.hpp>
#include <Kite/Package.hpp>
#include <Kite/Project.hpp>
#include <Kite/ProjectSerializer.hpp>
#include <Kite/Scene.hpp>
#include <Kite/SceneAudioBridge.hpp>
#include <Kite/SoundCue.hpp>
#include <Kite/SurfaceAudioTable.hpp>
#include <Kite/WorldQueryRegistry.hpp>

#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

namespace {

    int g_Failures = 0;

    void Check(bool cond, const char* msg) {
        if (!cond) {
            std::cerr << "[FAIL] " << msg << "\n";
            ++g_Failures;
        }
    }

    void WriteText(const std::filesystem::path& path, const std::string& content) {
        std::filesystem::create_directories(path.parent_path());
        std::ofstream out(path, std::ios::binary | std::ios::trunc);
        out << content;
    }

    bool HasDiagnosticCode(const Kite::AssetLintReport& report, const char* code) {
        for (const auto& d : report.Diagnostics) {
            if (d.Code == code) return true;
        }
        return false;
    }

    void TestSurfaceAudioTableAndAnimationEvents() {
        const std::string text =
            "SurfaceAudioTable {\n"
            "  name: \"TestSurfaceTable\"\n"
            "  Entry {\n"
            "    event: \"Footstep\"\n"
            "    surface: \"Default\"\n"
            "    cue: \"audio/SC_Step.kiteasset\"\n"
            "    volume: 0.7\n"
            "    noiseRadius: 10.0\n"
            "    noiseLoudness: 0.6\n"
            "  }\n"
            "  Entry {\n"
            "    event: \"Footstep\"\n"
            "    surface: \"Metal\"\n"
            "    cue: \"audio/SC_StepMetal.kiteasset\"\n"
            "    volume: 1.0\n"
            "    noiseRadius: 18.0\n"
            "    noiseLoudness: 0.9\n"
            "  }\n"
            "}\n";

        Kite::SurfaceAudioTable parsed{};
        std::string err;
        Check(Kite::SurfaceAudioTable::ParseText(text, parsed, &err), "SurfaceAudioTable parse succeeds");
        const auto* metal = parsed.Resolve("Footstep", "Metal");
        Check(metal && metal->SoundCuePath == "audio/SC_StepMetal.kiteasset", "SurfaceAudioTable exact match Metal");
        const auto* unknown = parsed.Resolve("Footstep", "Sand");
        Check(unknown && unknown->SoundCuePath == "audio/SC_Step.kiteasset", "SurfaceAudioTable fallback Default");

        const std::string ser = Kite::SurfaceAudioTable::SerializeText(parsed);
        Kite::SurfaceAudioTable reparsed{};
        Check(Kite::SurfaceAudioTable::ParseText(ser, reparsed, &err) && reparsed.GetEntries().size() == 2u,
              "SurfaceAudioTable round-trip");

        // Test AnimationEvent -> SFX + M60 AI noise stimulus bridge
        Kite::AudioEngineSpecification spec{};
        spec.NoDevice = true;
        spec.HeadlessSafe = true;
        Kite::AudioEngine::Init(spec);

        int noiseCalls = 0;
        float lastNoiseRadius = 0.0f;
        Kite::WorldQueryRegistry::AIPluginBridgeCallbacks aiCb{};
        aiCb.ReportNoiseStimulus = [&](uint64_t, uint64_t, const glm::vec3&, float r, float) {
            ++noiseCalls;
            lastNoiseRadius = r;
            return true;
        };
        Kite::WorldQueryRegistry::RegisterAIPluginBridge(9991ull, aiCb);

        Kite::Scene scene;
        auto tablePtr = std::make_shared<Kite::SurfaceAudioTable>(parsed);
        Kite::SceneAudioBridge::SetSurfaceAudioTable(scene, tablePtr);

        auto actor = scene.CreateEntity("Runner");
        actor.GetComponent<Kite::TransformComponent>().Translation = { 2.0f, 0.0f, -4.0f };
        actor.RecomputeWorldTransform();
        auto& evtBuf = actor.AddComponent<Kite::AnimationEventBufferComponent>();
        decltype(evtBuf.Events)::value_type evt{};
        evt.EventName = "Footstep";
        evt.StringParam = "Metal";
        evtBuf.Events.push_back(evt);

        const Kite::u32 count = Kite::SceneAudioBridge::ProcessAnimationAudioEvents(scene, nullptr);
        Check(count == 1u, "ProcessAnimationAudioEvents processed Footstep");
        Check(noiseCalls == 1 && std::fabs(lastNoiseRadius - 18.0f) < 1e-3f,
              "M60 AI noise stimulus emitted with Metal noise radius");

        Kite::WorldQueryRegistry::UnregisterAIPluginBridge(9991ull);
        Kite::AudioEngine::Shutdown();
    }

    void TestAudioCookerAndStrictVFS() {
        const std::filesystem::path tmpDir = std::filesystem::temp_directory_path() / "kite_m61_cooker_vfs_test";
        std::error_code ec;
        std::filesystem::remove_all(tmpDir, ec);
        std::filesystem::create_directories(tmpDir);

        const std::string cueText =
            "SoundCue {\n"
            "  name: \"SC_Cooked\"\n"
            "  bus: \"SFX\"\n"
            "  volume: 0.9\n"
            "  rootNodeId: 1\n"
            "  Node {\n"
            "    id: 1\n"
            "    kind: \"WavePlayer\"\n"
            "    clip: \"audio/shot.wav\"\n"
            "  }\n"
            "}\n";

        const auto profileHash = Kite::SHA256Hasher::ComputeString("dev-profile");
        const auto productKey = Kite::AudioCooker::ComputeSoundCueProductKey(cueText, profileHash);
        std::vector<uint8_t> scueBytes;
        std::string err;
        Check(Kite::AudioCooker::CookSoundCueTextToBinary(cueText, productKey, scueBytes, err),
              "AudioCooker produces KTDC SCUE bytes");
        Check(Kite::SoundCueCodec::IsSoundCueBinary(scueBytes), "Cooked bytes carry KTDC SCUE magic");

        // Package into KTPK v2 and load under Strict VFS mode
        const std::filesystem::path pakPath = tmpDir / "AudioTest.kitepak";
        Kite::PackageWriter writer;
        Check(writer.Begin(pakPath), "PackageWriter Begin");
        Check(writer.AddData("audio/SC_Cooked.kiteasset", scueBytes.data(), scueBytes.size(),
                             Kite::UUID(12345ull), static_cast<uint16_t>(Kite::AssetType::SoundCue)),
              "PackageWriter AddData SCUE");
        Check(writer.Finish(), "PackageWriter Finish");

        Check(Kite::FileSystem::MountPackage(pakPath), "Mount KTPK v2 package");
        Kite::FileSystem::SetStrictPackageMode(true);

        Kite::SoundCueAsset loaded{};
        Check(Kite::SoundCueCodec::LoadFromVFS("audio/SC_Cooked.kiteasset", loaded, &err),
              "SoundCueCodec::LoadFromVFS loads KTDC SCUE under Strict VFS");
        Check(loaded.Name == "SC_Cooked" && loaded.Nodes.size() == 1u &&
              loaded.Nodes[0].ClipPath == "audio/shot.wav",
              "Strict VFS loaded SoundCue matches source");

        Kite::FileSystem::SetStrictPackageMode(false);
        Kite::FileSystem::UnmountPackage();
        std::filesystem::remove_all(tmpDir, ec);
    }

    void TestAssetLinterS001S002S003() {
        const std::filesystem::path projRoot = std::filesystem::temp_directory_path() / "kite_m61_lint_test";
        std::error_code ec;
        std::filesystem::remove_all(projRoot, ec);
        const std::filesystem::path contentDir = projRoot / "Content";
        std::filesystem::create_directories(contentDir / "audio");
        std::filesystem::create_directories(contentDir / "scenes");

        // S001: missing clip + bad bus
        WriteText(contentDir / "audio" / "SC_BadRef.kiteasset",
                  "SoundCue {\n"
                  "  name: \"SC_BadRef\"\n"
                  "  bus: \"NoSuchBus\"\n"
                  "  rootNodeId: 1\n"
                  "  Node { id: 1 kind: \"WavePlayer\" clip: \"audio/missing.wav\" }\n"
                  "}\n");

        // S002: cyclic SoundCue
        WriteText(contentDir / "audio" / "SC_Cycle.kiteasset",
                  "SoundCue {\n"
                  "  name: \"SC_Cycle\"\n"
                  "  bus: \"SFX\"\n"
                  "  rootNodeId: 1\n"
                  "  Node { id: 1 kind: \"Sequence\" children: [2] }\n"
                  "  Node { id: 2 kind: \"Sequence\" children: [1] }\n"
                  "}\n");

        // S003: SurfaceAudioTable referencing missing cue + scene ReverbZone with bad bus
        WriteText(contentDir / "audio" / "BadSurfaceTable.kiteasset",
                  "SurfaceAudioTable {\n"
                  "  name: \"BadTable\"\n"
                  "  Entry { event: \"Footstep\" surface: \"Rock\" cue: \"audio/nonexistent.kiteasset\" volume: 1.0 }\n"
                  "}\n");
        WriteText(contentDir / "scenes" / "Main.kitescene",
                  "Scene: Main\nEntities:\n"
                  "  - Entity: 7\n"
                  "    TagComponent:\n      Tag: BadReverb\n"
                  "    TransformComponent:\n      Translation: [0, 0, 0]\n      Rotation: [1, 0, 0, 0]\n      Scale: [1, 1, 1]\n"
                  "    ReverbZoneComponent:\n"
                  "      Enabled: true\n"
                  "      Radius: -5.0\n"
                  "      TargetBus: GhostBus\n");

        auto proj = Kite::Project::CreateUntitled();
        proj->GetConfig().Name = "M61LintTest";
        proj->GetConfig().StartScene = "scenes/Main.kitescene";
        proj->GetConfig().AssetDirectory = "Content";
        const std::filesystem::path projPath = projRoot / "M61LintTest.kiteproj";
        Kite::ProjectSerializer ser(proj);
        Check(ser.Serialize(projPath), "Save M61 lint test project");

        Kite::AssetLintOptions opts{};
        const Kite::AssetLintReport report = Kite::AssetLinter::LintProject(projPath, opts);
        Check(HasDiagnosticCode(report, "S001"), "AssetLinter emits S001 for missing clip/bus");
        Check(HasDiagnosticCode(report, "S002"), "AssetLinter emits S002 for cyclic SoundCue");
        Check(HasDiagnosticCode(report, "S003"), "AssetLinter emits S003 for missing SurfaceAudioTable cue / invalid ReverbZone");

        std::filesystem::remove_all(projRoot, ec);
    }

} // namespace

int main() {
    TestSurfaceAudioTableAndAnimationEvents();
    TestAudioCookerAndStrictVFS();
    TestAssetLinterS001S002S003();

    if (g_Failures == 0) {
        std::cout << "[PASS] KiteM61AudioCookerAndBridgeTests (Wave 4)\n";
        return 0;
    }
    std::cerr << "[FAIL] KiteM61AudioCookerAndBridgeTests failures=" << g_Failures << "\n";
    return 1;
}
