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

#include "WeatherRuntimeInternal.hpp"

#include <algorithm>
#include <cstring>
#include <sstream>

namespace KiteWeather::Runtime {

const Kite::SDK::RuntimeServices* Services = nullptr;
const Kite::SDK::EnvironmentService* EnvService = nullptr;
const Kite::SDK::PluginBusService* BusService = nullptr;
const Kite::SDK::AssetIOService* AssetIOService = nullptr;
std::uint64_t Owner = 0u;
bool DebugOverlayEnabled = false;

std::unordered_map<SceneEntityKey, WeatherControllerData*, SceneEntityKeyHash> Controllers;
std::unordered_map<SceneEntityKey, WeatherVolumeData*, SceneEntityKeyHash> Volumes;
std::unordered_map<SceneEntityKey, LightningEmitterData*, SceneEntityKeyHash> LightningEmitters;
std::uint32_t TotalLightningStrikes = 0u;

namespace {

bool BusQueryGlobalState(void*, std::uint64_t sceneId, Kite::SDK::Contracts::WeatherStateSampleV1* outSample) {
    if (!outSample || outSample->StructSize < sizeof(*outSample)) return false;
    const WeatherControllerData* ctrl = FindPrimaryController(sceneId);
    if (!ctrl) { outSample->Valid = 0u; return false; }
    const auto& s = ctrl->Snapshot;
    outSample->Version = Kite::SDK::Version;
    outSample->TimeOfDayHours = s.TimeOfDayHours;
    outSample->RainIntensity = s.RainIntensity;
    outSample->SnowIntensity = s.SnowIntensity;
    outSample->WindSpeed = s.WindBaseSpeed;
    outSample->WindDirection[0] = s.WindDirection[0];
    outSample->WindDirection[1] = s.WindDirection[1];
    outSample->WindDirection[2] = s.WindDirection[2];
    outSample->Wetness = s.Wetness;
    outSample->PuddleAmount = s.PuddleAmount;
    outSample->SnowCoverage = s.SnowCoverage;
    outSample->LightningFlash = s.LightningFlash;
    outSample->ShelterFactor = s.ShelterFactor;
    outSample->ActivePreset = static_cast<std::uint32_t>(s.ActivePreset);
    outSample->IsSheltered = (s.ShelterFactor > 0.5f) ? 1u : 0u;
    outSample->Valid = 1u;
    return true;
}

bool BusQueryStateAtPosition(void*, std::uint64_t sceneId, const float* worldPos3,
                             Kite::SDK::Contracts::WeatherStateSampleV1* outSample) {
    if (!worldPos3 || !outSample || outSample->StructSize < sizeof(*outSample)) return false;
    WeatherSnapshot s{};
    if (!EvaluateStateAt(sceneId, worldPos3, s)) { outSample->Valid = 0u; return false; }
    outSample->Version = Kite::SDK::Version;
    outSample->TimeOfDayHours = s.TimeOfDayHours;
    outSample->RainIntensity = s.RainIntensity;
    outSample->SnowIntensity = s.SnowIntensity;
    outSample->WindSpeed = s.WindBaseSpeed;
    outSample->WindDirection[0] = s.WindDirection[0];
    outSample->WindDirection[1] = s.WindDirection[1];
    outSample->WindDirection[2] = s.WindDirection[2];
    outSample->Wetness = s.Wetness * (1.0f - s.ShelterFactor);
    outSample->PuddleAmount = s.PuddleAmount * (1.0f - s.ShelterFactor);
    outSample->SnowCoverage = s.SnowCoverage * (1.0f - s.ShelterFactor);
    outSample->LightningFlash = s.LightningFlash;
    outSample->ShelterFactor = s.ShelterFactor;
    outSample->ActivePreset = static_cast<std::uint32_t>(s.ActivePreset);
    outSample->IsSheltered = (s.ShelterFactor > 0.5f) ? 1u : 0u;
    outSample->Valid = 1u;
    return true;
}

bool BusIsPositionSheltered(void*, std::uint64_t sceneId, const float* worldPos3, float* outShelterFactor) {
    if (!worldPos3 || !outShelterFactor) return false;
    return EvaluateShelterAt(sceneId, worldPos3, *outShelterFactor);
}

Kite::SDK::Contracts::WeatherStateInterfaceV1 g_WeatherBusVtable{
    sizeof(Kite::SDK::Contracts::WeatherStateInterfaceV1),
    Kite::SDK::Version,
    nullptr,
    &BusQueryGlobalState,
    &BusQueryStateAtPosition,
    &BusIsPositionSheltered
};

// Component callbacks: WeatherController
void* CreateCtrl(void*, Kite::SDK::EntityRef ref, const char* data, std::uint32_t len) {
    auto* c = new WeatherControllerData();
    c->SceneId = ref.Scene;
    c->EntityId = ref.Entity;
    if (data && len > 0u) {
        const std::string text(data, len);
        c->TimeOfDayHours = ReadFloatField(text, "TimeOfDay", 12.0f);
        c->TimeScale = ReadFloatField(text, "TimeScale", 60.0f);
        c->LatitudeDeg = ReadFloatField(text, "Latitude", 35.0f);
        c->DayOfYear = ReadUIntField(text, "DayOfYear", 172u);
        PresetKind p = PresetKind::Clear;
        if (ParsePresetName(ReadStringField(text, "ActivePreset", "Clear"), p)) c->ActivePreset = p;
        if (ParsePresetName(ReadStringField(text, "TargetPreset", PresetName(c->ActivePreset)), p)) c->TargetPreset = p;
        c->Mode = static_cast<ForecastMode>(std::min<std::uint32_t>(2u, ReadUIntField(text, "ForecastMode", 0u)));
        c->ForecastSeed = ReadUIntField(text, "ForecastSeed", 1337u);
        c->RngState = c->ForecastSeed;
        c->ForecastHoldSec = ReadFloatField(text, "ForecastHoldSec", 90.0f);
        c->TransitionSeconds = ReadFloatField(text, "TransitionSeconds", 8.0f);
        c->Priority = ReadIntField(text, "Priority", 0);
        c->Enabled = static_cast<std::uint8_t>(ReadUIntField(text, "Enabled", 1u) != 0u ? 1u : 0u);
        c->ProfilePath = ReadStringField(text, "ProfilePath");
        c->RainSoundCuePath = ReadStringField(text, "RainSoundCue");
        c->WindSoundCuePath = ReadStringField(text, "WindSoundCue");
        c->ThunderSoundCuePath = ReadStringField(text, "ThunderSoundCue");
        c->PrecipitationVfxPath = ReadStringField(text, "PrecipitationVfx");
    }
    Controllers[{ ref.Scene, ref.Entity }] = c;
    StepController(*c, 0.0f);
    return c;
}
void DestroyCtrl(void*, void* ptr) {
    auto* c = static_cast<WeatherControllerData*>(ptr);
    if (!c) return;
    Controllers.erase({ c->SceneId, c->EntityId });
    delete c;
}
bool SerializeCtrl(void*, const void* ptr, Kite::SDK::TextSink sink, void* sinkUser) {
    const auto* c = static_cast<const WeatherControllerData*>(ptr);
    if (!c) return false;
    std::ostringstream ss;
    ss << "TimeOfDay=" << c->TimeOfDayHours << "\n"
       << "TimeScale=" << c->TimeScale << "\n"
       << "Latitude=" << c->LatitudeDeg << "\n"
       << "DayOfYear=" << c->DayOfYear << "\n"
       << "ActivePreset=" << PresetName(c->ActivePreset) << "\n"
       << "TargetPreset=" << PresetName(c->TargetPreset) << "\n"
       << "ForecastMode=" << static_cast<std::uint32_t>(c->Mode) << "\n"
       << "ForecastSeed=" << c->ForecastSeed << "\n"
       << "ForecastHoldSec=" << c->ForecastHoldSec << "\n"
       << "TransitionSeconds=" << c->TransitionSeconds << "\n"
       << "Priority=" << c->Priority << "\n"
       << "Enabled=" << (c->Enabled ? 1 : 0) << "\n";
    if (!c->ProfilePath.empty()) ss << "ProfilePath=" << c->ProfilePath << "\n";
    if (!c->RainSoundCuePath.empty()) ss << "RainSoundCue=" << c->RainSoundCuePath << "\n";
    if (!c->WindSoundCuePath.empty()) ss << "WindSoundCue=" << c->WindSoundCuePath << "\n";
    if (!c->ThunderSoundCuePath.empty()) ss << "ThunderSoundCue=" << c->ThunderSoundCuePath << "\n";
    if (!c->PrecipitationVfxPath.empty()) ss << "PrecipitationVfx=" << c->PrecipitationVfxPath << "\n";
    AppendText(sink, sinkUser, ss.str());
    return true;
}
void* CloneCtrl(void*, const void* srcPtr, Kite::SDK::EntityRef dest, const Kite::SDK::EntityRemap*, std::uint32_t) {
    auto* c = new WeatherControllerData(*static_cast<const WeatherControllerData*>(srcPtr));
    c->SceneId = dest.Scene;
    c->EntityId = dest.Entity;
    Controllers[{ dest.Scene, dest.Entity }] = c;
    return c;
}
void StartCtrl(void*, void* ptr, Kite::SDK::EntityRef) {
    auto* c = static_cast<WeatherControllerData*>(ptr);
    if (!c) return;
    c->RngState = c->ForecastSeed;
    PushControllerToEngine(*c, true, false);
}
void StopCtrl(void*, void* ptr, Kite::SDK::EntityRef) {
    auto* c = static_cast<WeatherControllerData*>(ptr);
    if (!c || !EnvService || Owner == 0u) return;
    if (EnvService->StructSize >= sizeof(Kite::SDK::EnvironmentService) && EnvService->ClearAllWeatherOverrides) {
        (void)EnvService->ClearAllWeatherOverrides(EnvService->User, Owner, c->SceneId);
    }
}
void UpdateCtrlBatch(void*, void* const* instances, const Kite::SDK::EntityRef*, std::uint32_t count,
                     Kite::SDK::Phase phase, float dt) {
    if (phase != Kite::SDK::Phase::FixedControls || !instances) return;
    for (std::uint32_t i = 0u; i < count; ++i) {
        auto* c = static_cast<WeatherControllerData*>(instances[i]);
        if (!c || !c->Enabled) continue;
        const PresetKind prevPreset = c->ActivePreset;
        StepController(*c, dt);
        const bool presetChanged = (prevPreset != c->ActivePreset);
        PushControllerToEngine(*c, presetChanged, false);
    }
}

// Component callbacks: WeatherVolume
void* CreateVol(void*, Kite::SDK::EntityRef ref, const char* data, std::uint32_t len) {
    auto* v = new WeatherVolumeData();
    v->SceneId = ref.Scene;
    v->EntityId = ref.Entity;
    if (data && len > 0u) {
        const std::string text(data, len);
        v->Shape = static_cast<VolumeShape>(std::min<std::uint32_t>(1u, ReadUIntField(text, "Shape", 0u)));
        ReadFloat3Field(text, "HalfExtents", v->HalfExtents);
        v->Radius = ReadFloatField(text, "Radius", 10.0f);
        v->FadeDistance = ReadFloatField(text, "FadeDistance", 2.0f);
        v->Priority = ReadIntField(text, "Priority", 0);
        v->ShelterMode = static_cast<std::uint8_t>(ReadUIntField(text, "ShelterMode", 0u) != 0u ? 1u : 0u);
        v->OcclusionFactor = ReadFloatField(text, "OcclusionFactor", 1.0f);
        v->HasPresetOverride = static_cast<std::uint8_t>(ReadUIntField(text, "HasPresetOverride", 0u) != 0u ? 1u : 0u);
        PresetKind p = PresetKind::Clear;
        if (ParsePresetName(ReadStringField(text, "OverridePreset", "Clear"), p)) v->OverridePreset = p;
        v->Enabled = static_cast<std::uint8_t>(ReadUIntField(text, "Enabled", 1u) != 0u ? 1u : 0u);
        v->OverrideProfilePath = ReadStringField(text, "OverrideProfilePath");
    }
    if (Services && Services->GetTransform) {
        Kite::SDK::Transform t{};
        if (Services->GetTransform(Services->User, Owner, ref, &t)) {
            v->CachedCenter[0] = t.Position[0];
            v->CachedCenter[1] = t.Position[1];
            v->CachedCenter[2] = t.Position[2];
        }
    }
    Volumes[{ ref.Scene, ref.Entity }] = v;
    return v;
}
void DestroyVol(void*, void* ptr) {
    auto* v = static_cast<WeatherVolumeData*>(ptr);
    if (!v) return;
    Volumes.erase({ v->SceneId, v->EntityId });
    delete v;
}
bool SerializeVol(void*, const void* ptr, Kite::SDK::TextSink sink, void* sinkUser) {
    const auto* v = static_cast<const WeatherVolumeData*>(ptr);
    if (!v) return false;
    std::ostringstream ss;
    ss << "Shape=" << static_cast<std::uint32_t>(v->Shape) << "\n"
       << "HalfExtents=" << v->HalfExtents[0] << "," << v->HalfExtents[1] << "," << v->HalfExtents[2] << "\n"
       << "Radius=" << v->Radius << "\n"
       << "FadeDistance=" << v->FadeDistance << "\n"
       << "Priority=" << v->Priority << "\n"
       << "ShelterMode=" << (v->ShelterMode ? 1 : 0) << "\n"
       << "OcclusionFactor=" << v->OcclusionFactor << "\n"
       << "HasPresetOverride=" << (v->HasPresetOverride ? 1 : 0) << "\n"
       << "OverridePreset=" << PresetName(v->OverridePreset) << "\n"
       << "Enabled=" << (v->Enabled ? 1 : 0) << "\n";
    if (!v->OverrideProfilePath.empty()) ss << "OverrideProfilePath=" << v->OverrideProfilePath << "\n";
    AppendText(sink, sinkUser, ss.str());
    return true;
}
void* CloneVol(void*, const void* srcPtr, Kite::SDK::EntityRef dest, const Kite::SDK::EntityRemap*, std::uint32_t) {
    auto* v = new WeatherVolumeData(*static_cast<const WeatherVolumeData*>(srcPtr));
    v->SceneId = dest.Scene;
    v->EntityId = dest.Entity;
    Volumes[{ dest.Scene, dest.Entity }] = v;
    return v;
}
void UpdateVolBatch(void*, void* const* instances, const Kite::SDK::EntityRef* refs, std::uint32_t count,
                    Kite::SDK::Phase phase, float) {
    if (phase != Kite::SDK::Phase::FixedControls || !instances || !refs || !Services || !Services->GetTransform) return;
    for (std::uint32_t i = 0u; i < count; ++i) {
        auto* v = static_cast<WeatherVolumeData*>(instances[i]);
        if (!v) continue;
        Kite::SDK::Transform t{};
        if (Services->GetTransform(Services->User, Owner, refs[i], &t)) {
            v->CachedCenter[0] = t.Position[0];
            v->CachedCenter[1] = t.Position[1];
            v->CachedCenter[2] = t.Position[2];
        }
    }
}

// Component callbacks: LightningEmitter
void* CreateLight(void*, Kite::SDK::EntityRef ref, const char* data, std::uint32_t len) {
    auto* l = new LightningEmitterData();
    l->SceneId = ref.Scene;
    l->EntityId = ref.Entity;
    if (data && len > 0u) {
        const std::string text(data, len);
        l->MinIntervalSec = ReadFloatField(text, "MinIntervalSec", 4.0f);
        l->MaxIntervalSec = ReadFloatField(text, "MaxIntervalSec", 12.0f);
        l->MinDistanceMeters = ReadFloatField(text, "MinDistanceMeters", 120.0f);
        l->MaxDistanceMeters = ReadFloatField(text, "MaxDistanceMeters", 900.0f);
        l->FlashIntensity = ReadFloatField(text, "FlashIntensity", 3.5f);
        l->FlashDecaySec = ReadFloatField(text, "FlashDecaySec", 0.35f);
        l->RngState = ReadUIntField(text, "RngSeed", 4242u);
        l->Enabled = static_cast<std::uint8_t>(ReadUIntField(text, "Enabled", 1u) != 0u ? 1u : 0u);
        l->ThunderSoundCuePath = ReadStringField(text, "ThunderSoundCue");
    }
    l->TimerSec = l->MinIntervalSec;
    LightningEmitters[{ ref.Scene, ref.Entity }] = l;
    return l;
}
void DestroyLight(void*, void* ptr) {
    auto* l = static_cast<LightningEmitterData*>(ptr);
    if (!l) return;
    LightningEmitters.erase({ l->SceneId, l->EntityId });
    delete l;
}
bool SerializeLight(void*, const void* ptr, Kite::SDK::TextSink sink, void* sinkUser) {
    const auto* l = static_cast<const LightningEmitterData*>(ptr);
    if (!l) return false;
    std::ostringstream ss;
    ss << "MinIntervalSec=" << l->MinIntervalSec << "\n"
       << "MaxIntervalSec=" << l->MaxIntervalSec << "\n"
       << "MinDistanceMeters=" << l->MinDistanceMeters << "\n"
       << "MaxDistanceMeters=" << l->MaxDistanceMeters << "\n"
       << "FlashIntensity=" << l->FlashIntensity << "\n"
       << "FlashDecaySec=" << l->FlashDecaySec << "\n"
       << "RngSeed=" << l->RngState << "\n"
       << "Enabled=" << (l->Enabled ? 1 : 0) << "\n";
    if (!l->ThunderSoundCuePath.empty()) ss << "ThunderSoundCue=" << l->ThunderSoundCuePath << "\n";
    AppendText(sink, sinkUser, ss.str());
    return true;
}
void* CloneLight(void*, const void* srcPtr, Kite::SDK::EntityRef dest, const Kite::SDK::EntityRemap*, std::uint32_t) {
    auto* l = new LightningEmitterData(*static_cast<const LightningEmitterData*>(srcPtr));
    l->SceneId = dest.Scene;
    l->EntityId = dest.Entity;
    LightningEmitters[{ dest.Scene, dest.Entity }] = l;
    return l;
}
void UpdateLightBatch(void*, void* const* instances, const Kite::SDK::EntityRef*, std::uint32_t count,
                      Kite::SDK::Phase phase, float dt) {
    if (phase != Kite::SDK::Phase::FixedControls || !instances) return;
    for (std::uint32_t i = 0u; i < count; ++i) {
        auto* l = static_cast<LightningEmitterData*>(instances[i]);
        if (l) StepLightningEmitter(*l, dt);
    }
}

void NoopStartStop(void*, void*, Kite::SDK::EntityRef) {}

} // namespace

WeatherControllerData* FindPrimaryController(std::uint64_t sceneId) {
    WeatherControllerData* best = nullptr;
    for (auto& [key, c] : Controllers) {
        if (!c || c->SceneId != sceneId || !c->Enabled) continue;
        if (!best || c->Priority > best->Priority || (c->Priority == best->Priority && c->EntityId < best->EntityId)) {
            best = c;
        }
    }
    return best;
}

void RegisterControllerComponent(Kite::SDK::ComponentType& outType) {
    outType = {};
    outType.StructSize = sizeof(outType);
    outType.TypeId = "kite.weather/WeatherController";
    outType.Schema = 1u;
    outType.Create = &CreateCtrl;
    outType.Destroy = &DestroyCtrl;
    outType.Serialize = &SerializeCtrl;
    outType.Clone = &CloneCtrl;
    outType.Start = &StartCtrl;
    outType.Stop = &StopCtrl;
    outType.UpdateBatch = &UpdateCtrlBatch;
}

void RegisterVolumeComponent(Kite::SDK::ComponentType& outType) {
    outType = {};
    outType.StructSize = sizeof(outType);
    outType.TypeId = "kite.weather/WeatherVolume";
    outType.Schema = 1u;
    outType.Create = &CreateVol;
    outType.Destroy = &DestroyVol;
    outType.Serialize = &SerializeVol;
    outType.Clone = &CloneVol;
    outType.Start = &NoopStartStop;
    outType.Stop = &NoopStartStop;
    outType.UpdateBatch = &UpdateVolBatch;
}

void RegisterLightningComponent(Kite::SDK::ComponentType& outType) {
    outType = {};
    outType.StructSize = sizeof(outType);
    outType.TypeId = "kite.weather/LightningEmitter";
    outType.Schema = 1u;
    outType.Create = &CreateLight;
    outType.Destroy = &DestroyLight;
    outType.Serialize = &SerializeLight;
    outType.Clone = &CloneLight;
    outType.Start = &NoopStartStop;
    outType.Stop = &NoopStartStop;
    outType.UpdateBatch = &UpdateLightBatch;
}

void RegisterWeatherBusInterface() {
    if (BusService && BusService->RegisterPluginInterface) {
        (void)BusService->RegisterPluginInterface(
            BusService->User, Owner,
            Kite::SDK::Contracts::kWeatherStateInterfaceV1,
            &g_WeatherBusVtable, sizeof(g_WeatherBusVtable));
    }
}

void UnregisterWeatherBusInterface() {
    if (BusService && BusService->UnregisterPluginInterface) {
        (void)BusService->UnregisterPluginInterface(
            BusService->User, Owner, Kite::SDK::Contracts::kWeatherStateInterfaceV1);
    }
}

} // namespace KiteWeather::Runtime

#if defined(KITE_PLUGIN_DESCRIPTOR) && defined(KITE_PLUGIN_ID) && defined(KITE_PLUGIN_MODULE_NAME)
KITE_PLUGIN_DESCRIPTOR(KITE_PLUGIN_ID, KITE_PLUGIN_MODULE_NAME)
#endif

KITE_PLUGIN_EXPORT bool kite_plugin_start(const Kite::PluginRuntime::PluginHostApi* host) noexcept {
    try {
        using namespace KiteWeather::Runtime;
        if (!host || host->struct_size != sizeof(*host) ||
            host->abi_version != Kite::PluginRuntime::kPluginAbiVersion || !host->get_service) {
            return false;
        }
        Owner = host->owner_id;
        Services = static_cast<const Kite::SDK::RuntimeServices*>(
            host->get_service(host->user_data, Kite::SDK::RuntimeService, sizeof(Kite::SDK::RuntimeServices)));
        if (!Services || !Services->RegisterComponent) return false;

        EnvService = static_cast<const Kite::SDK::EnvironmentService*>(
            host->get_service(host->user_data, Kite::SDK::EnvironmentServiceId, sizeof(Kite::SDK::EnvironmentService)));
        if (!EnvService) {
            EnvService = static_cast<const Kite::SDK::EnvironmentService*>(
                host->get_service(host->user_data, Kite::SDK::EnvironmentServiceId, Kite::SDK::kEnvironmentServiceV1Size));
        }
        BusService = static_cast<const Kite::SDK::PluginBusService*>(
            host->get_service(host->user_data, Kite::SDK::PluginBusServiceId, sizeof(Kite::SDK::PluginBusService)));
        AssetIOService = static_cast<const Kite::SDK::AssetIOService*>(
            host->get_service(host->user_data, Kite::SDK::AssetIOServiceId, sizeof(Kite::SDK::AssetIOService)));

        Kite::SDK::ComponentType ctrlType{}, volType{}, lightType{};
        RegisterControllerComponent(ctrlType);
        RegisterVolumeComponent(volType);
        RegisterLightningComponent(lightType);
        if (!Services->RegisterComponent(Services->User, Owner, &ctrlType)) return false;
        if (!Services->RegisterComponent(Services->User, Owner, &volType)) return false;
        if (!Services->RegisterComponent(Services->User, Owner, &lightType)) return false;

        RegisterWeatherBusInterface();
        return true;
    } catch (...) {
        return false;
    }
}

KITE_PLUGIN_EXPORT void kite_plugin_stop() noexcept {
    using namespace KiteWeather::Runtime;
    UnregisterWeatherBusInterface();
    Controllers.clear();
    Volumes.clear();
    LightningEmitters.clear();
    TotalLightningStrikes = 0u;
    AssetIOService = nullptr;
    BusService = nullptr;
    EnvService = nullptr;
    Services = nullptr;
    Owner = 0u;
}
