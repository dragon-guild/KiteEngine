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

#define WIN32_LEAN_AND_MEAN
#include <Windows.h>

#include <Kite/AssetLinter.hpp>
#include <Kite/EngineSubsystem.hpp>
#include <Kite/EngineSubsystems.hpp>
#include <Kite/PluginRuntime.hpp>
#include <Kite/PluginSDK.hpp>
#include <Kite/PluginServices.hpp>
#include <Kite/SectionedBinaryContainer.hpp>
#include <Kite/WeatherCooker.hpp>
#include <Kite/WeatherProfile.hpp>

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace {

int g_Failures = 0;

bool Check(bool cond, const std::string& msg) {
    if (!cond) {
        std::cerr << "[FAIL] " << msg << "\n";
        ++g_Failures;
        return false;
    }
    return true;
}

const char* CurrentBuildConfig() noexcept {
#ifdef NDEBUG
    return "Release";
#else
    return "Debug";
#endif
}

std::string HexEncode(std::string_view bytes) {
    static constexpr char kHex[] = "0123456789abcdef";
    std::string out;
    out.reserve(bytes.size() * 2u);
    for (unsigned char b : bytes) {
        out.push_back(kHex[b >> 4]);
        out.push_back(kHex[b & 0x0Fu]);
    }
    return out;
}

void WriteTextFile(const std::filesystem::path& path, std::string_view content) {
    std::filesystem::create_directories(path.parent_path());
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out.write(content.data(), static_cast<std::streamsize>(content.size()));
}

bool HasDiagnosticCode(const Kite::AssetLintReport& report, std::string_view code,
                       Kite::CookGraphDiagnosticSeverity sev) {
    for (const auto& d : report.Diagnostics) {
        if (d.Code == code && d.Severity == sev) return true;
    }
    return false;
}

void TestWeatherCookerRoundTrip() {
    auto storm = Kite::WeatherProfilePresets::CreatePreset(Kite::WeatherPresetKind::Storm);
    storm.Name = "CookerStorm";
    storm.ThunderSoundCuePath = "audio/SC_Thunder.kiteasset";
    const std::string text = Kite::WeatherProfileCodec::SerializeText(storm);

    Kite::SHA256Digest profileHash{};
    const auto k1 = Kite::WeatherCooker::ComputeWeatherProfileProductKey(text, profileHash);
    const auto k2 = Kite::WeatherCooker::ComputeWeatherProfileProductKey(text, profileHash);
    Check(k1 == k2, "WeatherCooker product key must be deterministic");

    std::vector<std::uint8_t> wthrBytes;
    std::string err;
    Check(Kite::WeatherCooker::CookWeatherProfileTextToBinary(text, k1, wthrBytes, err),
          "WeatherCooker::CookWeatherProfileTextToBinary failed: " + err);
    Check(wthrBytes.size() >= sizeof(Kite::KTDCHeader) &&
              std::memcmp(wthrBytes.data(), "KTDC", 4u) == 0 &&
              std::memcmp(wthrBytes.data() + 8u, "WTHR", 4u) == 0,
          "Cooked weather payload must carry KTDC WTHR header");
    Check(std::memcmp(wthrBytes.data() + offsetof(Kite::KTDCHeader, ProductKey), k1.Bytes.data(), 32u) == 0,
          "Cooked KTDC WTHR header ProductKey must match requested productKey");

    Kite::WeatherProfileData decoded{};
    Check(Kite::WeatherProfileCodec::DecodeBinary(wthrBytes.data(), wthrBytes.size(), decoded, &err),
          "WeatherProfileCodec::DecodeBinary failed: " + err);
    Check(decoded.Name == "CookerStorm" && decoded.Preset == Kite::WeatherPresetKind::Storm,
          "Decoded WeatherProfile metadata mismatch");
    Check(decoded.ThunderSoundCuePath == "audio/SC_Thunder.kiteasset",
          "Decoded WeatherProfile ThunderSoundCuePath mismatch");

    const auto refs = Kite::WeatherCooker::CollectReferencedAssetPaths(storm);
    Check(refs.size() == 1u && refs[0] == "audio/SC_Thunder.kiteasset",
          "CollectReferencedAssetPaths must return deduplicated non-empty refs");
}

void TestAssetLinterWeatherRules() {
    const auto baseDir = std::filesystem::temp_directory_path() / "kite_m62_weather_lint_test";
    std::error_code ec;
    std::filesystem::remove_all(baseDir, ec);

    auto makeProject = [&](const std::string& name, const std::string& sceneBody,
                           const std::string& profileBody) -> std::filesystem::path {
        const auto projDir = baseDir / name;
        const auto projFile = projDir / "Test.kiteproj";
        WriteTextFile(projFile,
            "Project:\n"
            "  SchemaVersion: 2\n"
            "  Name: " + name + "\n"
            "  StartScene: Start.kitescene\n"
            "  AssetDirectory: Content\n");
        WriteTextFile(projDir / "Content/Start.kitescene", sceneBody);
        if (!profileBody.empty()) {
            WriteTextFile(projDir / "Content/weather/WP_Test.kiteasset", profileBody);
        }
        return projFile;
    };

    // 1. Clean valid scene + profile -> 0 errors, 0 warnings.
    {
        auto clear = Kite::WeatherProfilePresets::CreatePreset(Kite::WeatherPresetKind::Clear);
        clear.Name = "CleanClear";
        const std::string ctrlPayload = "TimeOfDay=12\nActivePreset=Clear\nPriority=0\nEnabled=1\nProfilePath=weather/WP_Test.kiteasset\n";
        const std::string volPayload = "Shape=0\nHalfExtents=5,4,5\nPriority=1\nShelterMode=1\nEnabled=1\n";
        const std::string scene =
            "Scene: Clean\nEntities:\n"
            "  - Entity: 1\n    TagComponent:\n      Tag: Ctrl\n"
            "    TransformComponent:\n      Translation: [0, 0, 0]\n      Rotation: [1, 0, 0, 0]\n      Scale: [1, 1, 1]\n"
            "    " + std::string(Kite::kWeatherControllerPassiveSection) + ":\n"
            "      Schema: 1\n      Required: false\n      EntityReferences: false\n      Payload: " + HexEncode(ctrlPayload) + "\n"
            "  - Entity: 2\n    TagComponent:\n      Tag: Shelter\n"
            "    TransformComponent:\n      Translation: [0, 0, 0]\n      Rotation: [1, 0, 0, 0]\n      Scale: [1, 1, 1]\n"
            "    " + std::string(Kite::kWeatherVolumePassiveSection) + ":\n"
            "      Schema: 1\n      Required: false\n      EntityReferences: false\n      Payload: " + HexEncode(volPayload) + "\n";
        const auto proj = makeProject("clean", scene, Kite::WeatherProfileCodec::SerializeText(clear));
        const auto report = Kite::AssetLinter::LintProject(proj);
        Check(report.ErrorCount == 0u && report.WarningCount == 0u,
              "Clean weather fixture expected 0 errors/warnings, got E=" +
              std::to_string(report.ErrorCount) + " W=" + std::to_string(report.WarningCount));
    }

    // 2. E001: Missing profile & thunder cue refs.
    {
        const std::string ctrlPayload = "ActivePreset=Storm\nPriority=0\nEnabled=1\nProfilePath=weather/Missing.kiteasset\n";
        const std::string lightPayload = "MinIntervalSec=4\nMaxIntervalSec=10\nEnabled=1\nThunderSoundCue=audio/MissingThunder.kiteasset\n";
        const std::string scene =
            "Scene: MissingRefs\nEntities:\n"
            "  - Entity: 1\n    TagComponent:\n      Tag: Ctrl\n"
            "    " + std::string(Kite::kWeatherControllerPassiveSection) + ":\n"
            "      Schema: 1\n      Required: false\n      EntityReferences: false\n      Payload: " + HexEncode(ctrlPayload) + "\n"
            "  - Entity: 2\n    TagComponent:\n      Tag: Bolt\n"
            "    " + std::string(Kite::kLightningEmitterPassiveSection) + ":\n"
            "      Schema: 1\n      Required: false\n      EntityReferences: false\n      Payload: " + HexEncode(lightPayload) + "\n";
        const auto proj = makeProject("e001", scene, "");
        const auto report = Kite::AssetLinter::LintProject(proj);
        Check(HasDiagnosticCode(report, "E001", Kite::CookGraphDiagnosticSeverity::Error),
              "Missing WeatherProfile/SoundCue reference must emit E001 Error");
    }

    // 3. E002: Invalid negative FogDensity / RainIntensity in WeatherProfile.
    {
        const std::string badProfile =
            "WeatherProfile {\n"
            "  name: \"BadStorm\"\n"
            "  preset: \"Storm\"\n"
            "  Atmosphere {\n"
            "    fogDensity: -2.0\n"
            "  }\n"
            "  Precipitation {\n"
            "    rainIntensity: -1.0\n"
            "  }\n"
            "}\n";
        const std::string scene = "Scene: BadProf\nEntities: []\n";
        const auto proj = makeProject("e002", scene, badProfile);
        const auto report = Kite::AssetLinter::LintProject(proj);
        Check(HasDiagnosticCode(report, "E002", Kite::CookGraphDiagnosticSeverity::Error),
              "Invalid WeatherProfile parameters must emit E002 Error");
    }

    // 4. E003: Multiple active WeatherControllers sharing identical priority.
    {
        const std::string ctrlPayload = "ActivePreset=Clear\nPriority=5\nEnabled=1\n";
        const std::string scene =
            "Scene: DupCtrl\nEntities:\n"
            "  - Entity: 1\n    TagComponent:\n      Tag: CtrlA\n"
            "    " + std::string(Kite::kWeatherControllerPassiveSection) + ":\n"
            "      Schema: 1\n      Required: false\n      EntityReferences: false\n      Payload: " + HexEncode(ctrlPayload) + "\n"
            "  - Entity: 2\n    TagComponent:\n      Tag: CtrlB\n"
            "    " + std::string(Kite::kWeatherControllerPassiveSection) + ":\n"
            "      Schema: 1\n      Required: false\n      EntityReferences: false\n      Payload: " + HexEncode(ctrlPayload) + "\n";
        const auto proj = makeProject("e003", scene, "");
        const auto report = Kite::AssetLinter::LintProject(proj);
        Check(HasDiagnosticCode(report, "E003", Kite::CookGraphDiagnosticSeverity::Warning),
              "Duplicate same-priority WeatherControllers must emit E003 Warning");
    }

    // 5. E004: Zero-extent shelter volume + overlapping same-priority volumes.
    {
        const std::string zeroVol = "Shape=0\nHalfExtents=0,5,5\nPriority=2\nShelterMode=1\nEnabled=1\n";
        const std::string volA = "Shape=0\nHalfExtents=8,8,8\nPriority=1\nShelterMode=1\nEnabled=1\n";
        const std::string scene =
            "Scene: BadVols\nEntities:\n"
            "  - Entity: 1\n    TagComponent:\n      Tag: ZeroShelter\n"
            "    TransformComponent:\n      Translation: [0, 0, 0]\n      Rotation: [1, 0, 0, 0]\n      Scale: [1, 1, 1]\n"
            "    " + std::string(Kite::kWeatherVolumePassiveSection) + ":\n"
            "      Schema: 1\n      Required: false\n      EntityReferences: false\n      Payload: " + HexEncode(zeroVol) + "\n"
            "  - Entity: 2\n    TagComponent:\n      Tag: VolA\n"
            "    TransformComponent:\n      Translation: [0, 0, 0]\n      Rotation: [1, 0, 0, 0]\n      Scale: [1, 1, 1]\n"
            "    " + std::string(Kite::kWeatherVolumePassiveSection) + ":\n"
            "      Schema: 1\n      Required: false\n      EntityReferences: false\n      Payload: " + HexEncode(volA) + "\n"
            "  - Entity: 3\n    TagComponent:\n      Tag: VolB\n"
            "    TransformComponent:\n      Translation: [4, 0, 0]\n      Rotation: [1, 0, 0, 0]\n      Scale: [1, 1, 1]\n"
            "    " + std::string(Kite::kWeatherVolumePassiveSection) + ":\n"
            "      Schema: 1\n      Required: false\n      EntityReferences: false\n      Payload: " + HexEncode(volA) + "\n";
        const auto proj = makeProject("e004", scene, "");
        const auto report = Kite::AssetLinter::LintProject(proj);
        int e004Count = 0;
        for (const auto& d : report.Diagnostics) {
            if (d.Code == "E004" && d.Severity == Kite::CookGraphDiagnosticSeverity::Warning) ++e004Count;
        }
        Check(e004Count >= 2, "Expected E004 warnings for both zero-extent shelter and overlapping volumes");
    }

    std::filesystem::remove_all(baseDir, ec);
}

void TestWeatherEditorPluginLifecycle() {
    using FnDesc = const Kite::PluginRuntime::PluginDescriptor* (*)() noexcept;
    using FnStart = bool (*)(const Kite::PluginRuntime::PluginHostApi*) noexcept;
    using FnStop = void (*)() noexcept;

    auto loadLib = [](const char* utf8Path) -> HMODULE {
        const int wlen = MultiByteToWideChar(CP_UTF8, 0, utf8Path, -1, nullptr, 0);
        std::wstring wpath(static_cast<std::size_t>(wlen), L'\0');
        MultiByteToWideChar(CP_UTF8, 0, utf8Path, -1, wpath.data(), wlen);
        return LoadLibraryExW(wpath.c_str(), nullptr,
                              LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
    };

    HMODULE rtHandle = loadLib(KITE_TEST_WEATHER_RUNTIME_DLL_PATH);
    HMODULE edHandle = loadLib(KITE_TEST_WEATHER_EDITOR_DLL_PATH);
    if (!Check(rtHandle != nullptr && edHandle != nullptr, "Failed to load Weather runtime/editor test DLLs")) {
        if (edHandle) FreeLibrary(edHandle);
        if (rtHandle) FreeLibrary(rtHandle);
        return;
    }

    static FnDesc s_RDesc = reinterpret_cast<FnDesc>(GetProcAddress(rtHandle, "kite_plugin_get_descriptor"));
    static FnStart s_RStart = reinterpret_cast<FnStart>(GetProcAddress(rtHandle, "kite_plugin_start"));
    static FnStop s_RStop = reinterpret_cast<FnStop>(GetProcAddress(rtHandle, "kite_plugin_stop"));
    auto eStart = reinterpret_cast<FnStart>(GetProcAddress(edHandle, "kite_plugin_start"));
    auto eStop = reinterpret_cast<FnStop>(GetProcAddress(edHandle, "kite_plugin_stop"));

    if (!Check(s_RDesc && s_RStart && s_RStop && eStart && eStop, "Missing plugin entrypoints on Weather DLLs")) {
        FreeLibrary(edHandle);
        FreeLibrary(rtHandle);
        return;
    }

    Kite::RegisterCoreEngineSubsystems();
    auto& subsystems = Kite::EngineSubsystemRegistry::Get();
    std::string subErr;
    Check(subsystems.InitAll(&subErr), "InitAll subsystems: " + subErr);

    {
        Kite::PluginRuntime::RegistrationRegistry reg;
        Kite::PluginServiceSession session(reg);
        std::string bindErr;
        if (!Check(session.Bind(bindErr), "Bind PluginServiceSession: " + bindErr)) {
            subsystems.ShutdownAll();
            FreeLibrary(edHandle);
            FreeLibrary(rtHandle);
            return;
        }
        Kite::PluginRuntime::StaticModule rtMod{};
        rtMod.Descriptor = []() noexcept { return s_RDesc(); };
        rtMod.Start = [](const Kite::PluginRuntime::PluginHostApi* h) noexcept { return s_RStart(h); };
        rtMod.Stop = []() noexcept { s_RStop(); };

        Kite::PluginRuntime::LoadRequest rreq{};
        rreq.Expected.PluginId = "kite.weather";
        rreq.Expected.ModuleName = "WeatherRuntime";
        rreq.Expected.Kind = Kite::Plugin::ModuleKind::Runtime;
        rreq.Expected.Product = Kite::Plugin::ProductKind::Runtime;
        rreq.Expected.Configuration = CurrentBuildConfig();
        rreq.Expected.SdkFingerprint = KiteRuntimeHost_SdkFingerprint();
        rreq.Expected.ToolchainFingerprint = KiteRuntimeHost_ToolchainFingerprint();
        session.Attach(rreq);

        Kite::PluginRuntime::NativePlugin rtPlugin;
        std::string diag;
        if (!Check(rtPlugin.LoadStatic(rreq, rtMod, reg, diag), "WeatherRuntime LoadStatic failed: " + diag)) {
            subsystems.ShutdownAll();
            FreeLibrary(edHandle);
            FreeLibrary(rtHandle);
            return;
        }

        auto panelHost = std::make_shared<Kite::EditorPanelHostCallbacks>();
        panelHost->SectionHeader = [](void*, const char*, bool) { return true; };
        panelHost->Text = [](void*, const char*) {};
        panelHost->TextColored = [](void*, Kite::SDK::EditorPanelTone, const char*) {};
        panelHost->Checkbox = [](void*, const char*, std::uint8_t*) { return false; };
        panelHost->Button = [](void*, const char*) { return false; };
        panelHost->SliderFloat = [](void*, const char*, float*, float, float) { return false; };
        panelHost->Combo = [](void*, const char*, std::int32_t*, const char* const*, std::uint32_t) { return false; };
        panelHost->Separator = [](void*) {};
        session.SetEditorPanelHost(panelHost.get(), panelHost);

        static std::uint64_t s_EdOwner = 0u;
        s_EdOwner = rtPlugin.GetHostApi()->owner_id;
        Kite::PluginRuntime::LoadRequest ereq{};
        session.Attach(ereq);

        Kite::PluginRuntime::PluginHostApi edHost{};
        edHost.struct_size = sizeof(edHost);
        edHost.abi_version = Kite::PluginRuntime::kPluginAbiVersion;
        edHost.owner_id = s_EdOwner;
        edHost.user_data = &ereq;
        edHost.get_service = [](void* user, std::uint32_t svcId, std::uint32_t minBytes) -> const void* {
            auto* req = static_cast<Kite::PluginRuntime::LoadRequest*>(user);
            if (svcId == Kite::SDK::EditorService) return KiteEditorHost_GetV1();
            return req->GetService ? req->GetService(req->ServiceUser, s_EdOwner, svcId, minBytes) : nullptr;
        };

        Check(eStart(&edHost), "WeatherEditor kite_plugin_start failed");

        std::vector<Kite::RegisteredEditorPanelInfo> panels;
        session.GetRegisteredEditorPanels(panels);
        bool foundStudioPanel = false;
        for (const auto& p : panels) {
            if (p.PanelId == "kite.weather/StudioPanel") foundStudioPanel = true;
        }
        Check(foundStudioPanel, "WeatherEditor must register kite.weather/StudioPanel");
        Check(session.DrawRegisteredEditorPanel("kite.weather/StudioPanel", 0u, 0u, false),
              "DrawRegisteredEditorPanel(kite.weather/StudioPanel) failed");

        using FnIsOverlay = bool (*)() noexcept;
        using FnSetOverlay = void (*)(bool) noexcept;
        auto fnIsOverlay = reinterpret_cast<FnIsOverlay>(GetProcAddress(rtHandle, "KiteWeather_IsDebugOverlayEnabled"));
        auto fnSetOverlay = reinterpret_cast<FnSetOverlay>(GetProcAddress(rtHandle, "KiteWeather_SetDebugOverlayEnabled"));
        Check(fnIsOverlay != nullptr && fnSetOverlay != nullptr,
              "WeatherRuntime must export debug overlay toggle helpers");
        if (fnIsOverlay && fnSetOverlay) {
            Check(!fnIsOverlay(), "Weather volume debug overlay must default to OFF");
            fnSetOverlay(true);
            Check(fnIsOverlay(), "Weather volume debug overlay must toggle ON");
            fnSetOverlay(false);
            Check(!fnIsOverlay(), "Weather volume debug overlay must toggle OFF cleanly");
        }

        const auto* vpTools = static_cast<const Kite::SDK::EditorViewportToolService*>(
            ereq.GetService(ereq.ServiceUser, s_EdOwner, Kite::SDK::EditorViewportToolServiceId,
                            sizeof(Kite::SDK::EditorViewportToolService)));
        Check(vpTools != nullptr, "EditorViewportToolService must be available");
        std::vector<Kite::PluginViewportOverlayLine> overlayLines;
        session.ExtractViewportToolOverlayLines(0u, overlayLines);
        Check(overlayLines.empty(), "Default-off weather overlay must emit zero lines");

        eStop();
        rtPlugin.Stop();
    }
    subsystems.ShutdownAll();
    FreeLibrary(edHandle);
    FreeLibrary(rtHandle);
}

} // namespace

int main() {
    TestWeatherCookerRoundTrip();
    TestAssetLinterWeatherRules();
    TestWeatherEditorPluginLifecycle();
    if (g_Failures != 0) {
        std::cerr << "[SUMMARY] KiteM62WeatherCookerAndEditorTests FAILED (" << g_Failures << " failures)\n";
        return 1;
    }
    std::cout << "[SUMMARY] KiteM62WeatherCookerAndEditorTests PASS\n";
    return 0;
}
