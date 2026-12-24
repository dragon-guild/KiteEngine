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

#include <Kite/Components.hpp>
#include <Kite/Contracts/WorldPluginContracts.hpp>
#include <Kite/EngineSubsystem.hpp>
#include <Kite/EngineSubsystems.hpp>
#include <Kite/Entity.hpp>
#include <Kite/JobSystem.hpp>
#include <Kite/PluginRuntime.hpp>
#include <Kite/PluginSDK.hpp>
#include <Kite/PluginServices.hpp>
#include <Kite/Scene.hpp>
#include <Kite/SceneWeatherState.hpp>
#include <Kite/WindField.hpp>
#include <KiteWeather/WeatherRuntimeExports.hpp>

#include <cmath>
#include <cstdint>
#include <iostream>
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

std::string MakePluginSectionName(const char* typeId) {
    return std::string("KitePlugin_") + HexEncode(typeId ? typeId : "");
}

std::vector<std::string> MakePluginSectionLines(std::uint32_t schema, bool req, bool refs, const std::string& payload) {
    return {
        "      Schema: " + std::to_string(schema),
        std::string("      Required: ") + (req ? "true" : "false"),
        std::string("      EntityReferences: ") + (refs ? "true" : "false"),
        "      Payload: " + HexEncode(payload)
    };
}

struct LoadedWeatherDll {
    HMODULE Handle = nullptr;
    Kite::PluginRuntime::NativePlugin Plugin;
    using FnDesc = const Kite::PluginRuntime::PluginDescriptor* (*)() noexcept;
    using FnStart = bool (*)(const Kite::PluginRuntime::PluginHostApi*) noexcept;
    using FnStop = void (*)() noexcept;
    static inline FnDesc s_Desc = nullptr;
    static inline FnStart s_Start = nullptr;
    static inline FnStop s_Stop = nullptr;

    bool Load(const char* path, Kite::PluginServiceSession& session, Kite::PluginRuntime::RegistrationRegistry& reg) {
        const int wlen = MultiByteToWideChar(CP_UTF8, 0, path, -1, nullptr, 0);
        std::wstring wpath(static_cast<std::size_t>(wlen), L'\0');
        MultiByteToWideChar(CP_UTF8, 0, path, -1, wpath.data(), wlen);
        Handle = LoadLibraryExW(wpath.c_str(), nullptr,
                                LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
        if (!Handle) return false;
        s_Desc = reinterpret_cast<FnDesc>(GetProcAddress(Handle, "kite_plugin_get_descriptor"));
        s_Start = reinterpret_cast<FnStart>(GetProcAddress(Handle, "kite_plugin_start"));
        s_Stop = reinterpret_cast<FnStop>(GetProcAddress(Handle, "kite_plugin_stop"));
        if (!s_Desc || !s_Start || !s_Stop) return false;
        Kite::PluginRuntime::StaticModule mod{};
        mod.Descriptor = []() noexcept { return s_Desc(); };
        mod.Start = [](const Kite::PluginRuntime::PluginHostApi* h) noexcept { return s_Start(h); };
        mod.Stop = []() noexcept { s_Stop(); };
        Kite::PluginRuntime::LoadRequest req{};
        req.Expected.PluginId = "kite.weather";
        req.Expected.ModuleName = "WeatherRuntime";
        req.Expected.Kind = Kite::Plugin::ModuleKind::Runtime;
        req.Expected.Product = Kite::Plugin::ProductKind::Runtime;
        req.Expected.Configuration = CurrentBuildConfig();
        req.Expected.SdkFingerprint = KiteRuntimeHost_SdkFingerprint();
        req.Expected.ToolchainFingerprint = KiteRuntimeHost_ToolchainFingerprint();
        session.Attach(req);
        std::string diag;
        if (!Plugin.LoadStatic(req, mod, reg, diag)) {
            std::cerr << "[FAIL] LoadStatic diagnostic: " << diag << "\n";
            return false;
        }
        return true;
    }

    template <typename T>
    T Resolve(const char* name) const noexcept {
        return Handle ? reinterpret_cast<T>(GetProcAddress(Handle, name)) : nullptr;
    }

    void Unload() {
        Plugin.Stop();
        if (Handle) { FreeLibrary(Handle); Handle = nullptr; }
    }
    ~LoadedWeatherDll() { Unload(); }
};

} // namespace

int main() {
    std::cout << "[M62] Running KiteM62WeatherPluginTests...\n";
    Kite::RegisterCoreEngineSubsystems();
    auto& subsystems = Kite::EngineSubsystemRegistry::Get();
    std::string err;
    if (!Check(subsystems.InitAll(&err), "InitAll subsystems: " + err)) return 1;

    {
        Kite::PluginRuntime::RegistrationRegistry registry;
        Kite::PluginServiceSession session(registry);
        if (!Check(session.Bind(err), "Bind PluginServiceSession: " + err)) {
            subsystems.ShutdownAll();
            return 1;
        }

        LoadedWeatherDll weatherDll;
        if (!Check(weatherDll.Load(KITE_TEST_WEATHER_RUNTIME_DLL_PATH, session, registry),
                   "Load KiteTestWeatherRuntimeDll")) {
            subsystems.ShutdownAll();
            return 1;
        }

        auto fnGetTelemetry = weatherDll.Resolve<decltype(&KiteWeather_GetTelemetry)>("KiteWeather_GetTelemetry");
        auto fnSetPreset = weatherDll.Resolve<decltype(&KiteWeather_SetPreset)>("KiteWeather_SetPreset");
        auto fnSetTime = weatherDll.Resolve<decltype(&KiteWeather_SetTimeOfDay)>("KiteWeather_SetTimeOfDay");
        auto fnTriggerLightning = weatherDll.Resolve<decltype(&KiteWeather_TriggerLightning)>("KiteWeather_TriggerLightning");
        auto fnGetVolumes = weatherDll.Resolve<decltype(&KiteWeather_GetVolumes)>("KiteWeather_GetVolumes");
        Check(fnGetTelemetry && fnSetPreset && fnSetTime && fnTriggerLightning && fnGetVolumes,
              "Resolve WeatherRuntime C exports");

        {
            Kite::Scene scene;
            const std::uint64_t sceneId = scene.GetInstanceId();

            auto ctrl = scene.CreateEntity("WeatherCtrl");
            scene.DeserializeExtension(ctrl,
                MakePluginSectionName("kite.weather/WeatherController"),
                MakePluginSectionLines(1u, false, false,
                    "TimeOfDay=12.0\nTimeScale=60.0\nLatitude=35.0\nActivePreset=Clear\nTargetPreset=Clear\n"
                    "ForecastMode=0\nForecastSeed=1337\nTransitionSeconds=1.0\nEnabled=1\n"
                    "ThunderSoundCue=audio/SC_Thunder.kiteasset\n"));

            auto shelter = scene.CreateEntity("IndoorShelter");
            auto& shelterTf = shelter.GetComponent<Kite::TransformComponent>();
            shelterTf.Translation = { 0.0f, 0.0f, 0.0f };
            shelter.RecomputeWorldTransform();
            scene.DeserializeExtension(shelter,
                MakePluginSectionName("kite.weather/WeatherVolume"),
                MakePluginSectionLines(1u, false, false,
                    "Shape=0\nHalfExtents=10,5,10\nFadeDistance=2.0\nPriority=10\nShelterMode=1\nOcclusionFactor=1.0\nEnabled=1\n"));

            auto light = scene.CreateEntity("StormLightning");
            scene.DeserializeExtension(light,
                MakePluginSectionName("kite.weather/LightningEmitter"),
                MakePluginSectionLines(1u, false, false,
                    "MinIntervalSec=2.0\nMaxIntervalSec=5.0\nMinDistanceMeters=343.0\nMaxDistanceMeters=343.0\n"
                    "FlashIntensity=4.0\nFlashDecaySec=0.4\nEnabled=1\nThunderSoundCue=audio/SC_Thunder.kiteasset\n"));

            scene.UpdateWorldTransforms();
            scene.OnRuntimeStart();

            // Step 1: initial Clear state propagated
            scene.OnUpdateRuntime(1.0f / 60.0f);
            Check(scene.GetWeatherState().GetActiveSkyAndSun() != nullptr, "SkyAndSunOverride active after tick");
            Check(scene.GetWindField().HasWeatherOverride(), "WindField weather override active after tick");

            // Step 2: switch immediately to Storm preset
            Check(fnSetPreset(sceneId, static_cast<std::uint32_t>(KiteWeather::PresetKind::Storm), 0.0f),
                  "Switch preset to Storm");
            for (int i = 0; i < 60; ++i) {
                scene.OnUpdateRuntime(1.0f / 60.0f);
            }
            KiteWeather::WeatherRuntimeTelemetry tel{};
            Check(fnGetTelemetry(sceneId, &tel) && tel.Valid == 1u, "GetTelemetry valid");
            Check(tel.ControllerCount == 1u && tel.VolumeCount == 1u && tel.LightningEmitterCount == 1u,
                  "Telemetry counts match entities");
            Check(tel.GlobalSnapshot.RainIntensity > 0.99f && tel.GlobalSnapshot.Wetness > 0.2f,
                  "Storm rain and wetness accumulate");
            Check(scene.GetWeatherState().GetActiveFog() != nullptr &&
                      scene.GetWeatherState().GetActiveFog()->Density > 0.03f,
                  "Storm fog override propagated");
            Check(scene.GetWeatherState().GetActiveCloud() != nullptr &&
                      scene.GetWeatherState().GetActiveCloud()->Coverage > 0.9f,
                  "Storm cloud override propagated");

            // Step 3: Time-of-day jump to midnight updates sun elevation below horizon
            Check(fnSetTime(sceneId, 0.0f), "SetTimeOfDay(0.0)");
            Check(scene.GetWeatherState().GetActiveSkyAndSun()->SunElevationDeg < -10.0f,
                  "Midnight sun elevation below horizon");

            // Step 4: Shelter volume query & count
            KiteWeather::WeatherVolumeInfo volInfo{};
            Check(fnGetVolumes(sceneId, &volInfo, 1u) == 1u && volInfo.ShelterMode == 1u,
                  "GetVolumes reports ShelterMode volume");

            // Step 5: Trigger lightning -> flash + exact ~1.0s thunder delay (343m / 343 m/s)
            Check(fnTriggerLightning(sceneId), "TriggerLightning succeeds");
            Check(scene.GetWeatherState().GetLightningFlashIntensity() > 1.0f,
                  "Lightning flash active on SceneWeatherState");
            Check(scene.GetWeatherState().GetPendingSoundCueCount() >= 1u,
                  "Delayed thunder sound cue queued");

            scene.OnRuntimeStop(nullptr);
            Check(scene.GetWeatherState().GetActiveSkyAndSun() == nullptr, "OnRuntimeStop clears sky override");
            Check(!scene.GetWindField().HasWeatherOverride(), "OnRuntimeStop clears wind override");
        }

        // Step 6: Unloading plugin clears owner state cleanly
        weatherDll.Unload();
        session.Quiesce();
    }

    subsystems.ShutdownAll();
    if (Kite::JobSystem::IsInitialized()) {
        Kite::JobSystem::Shutdown();
    }
    if (g_Failures != 0) {
        std::cerr << "[M62] KiteM62WeatherPluginTests FAILED (" << g_Failures << " failures)\n";
        return 1;
    }
    std::cout << "[M62] KiteM62WeatherPluginTests PASS\n";
    return 0;
}
