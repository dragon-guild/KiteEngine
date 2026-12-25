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

#include <Kite/PluginSDK.hpp>
#include "Contracts.hpp"

#include <algorithm>
#include <cmath>
#include <vector>

namespace {

using namespace @MODULE@Contracts;

const Kite::SDK::RuntimeServices* s_Services = nullptr;
const Kite::SDK::PluginBusService* s_Bus = nullptr;
std::uint64_t s_Owner = 0u;
Kite::SDK::ComponentTypeHandle s_MoverHandle = Kite::SDK::kInvalidComponentTypeHandle;
std::vector<Kite::SDK::Transform> s_ScratchTransforms;
std::vector<Kite::SDK::DebugLineDesc> s_ScratchLines;

const Kite::SDK::PropertyFieldDescPOD kMoverFields[] = {
    KITE_SDK_FIELD(MoverData, Label, "Label", Kite::SDK::PropertyKind::FixedUtf8,
                   Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD_EX(MoverData, Speed, "Speed", "Speed (m/s)", "Movement",
                      Kite::SDK::PropertyKind::Float,
                      Kite::SDK::PropertyFlagBits::Default | Kite::SDK::PropertyFlagBits::Replicated,
                      -100.0f, 100.0f, 0.1f, true),
    KITE_SDK_FIELD(MoverData, Enabled, "Enabled", Kite::SDK::PropertyKind::Bool,
                   Kite::SDK::PropertyFlagBits::Default | Kite::SDK::PropertyFlagBits::Replicated),
};

const Kite::SDK::ComponentSchemaDescPOD kMoverSchema{
    sizeof(Kite::SDK::ComponentSchemaDescPOD),
    1u,
    static_cast<std::uint32_t>(sizeof(MoverData)),
    static_cast<std::uint32_t>(sizeof(kMoverFields) / sizeof(kMoverFields[0])),
    kMoverFields
};

void* Create(void*, Kite::SDK::EntityRef, const char*, std::uint32_t) {
    return new MoverData{};
}

void Destroy(void*, void* value) {
    delete static_cast<MoverData*>(value);
}

void Validate(void*, void* value) {
    auto* data = static_cast<MoverData*>(value);
    if (!data) return;
    if (!std::isfinite(data->Speed)) data->Speed = 0.0f;
    data->Speed = std::clamp(data->Speed, -100.0f, 100.0f);
}

void UpdateBatch(void*, void* const* instances, const Kite::SDK::EntityRef* entities,
                 std::uint32_t count, Kite::SDK::Phase phase, float seconds) {
    if (phase != Kite::SDK::Phase::Frame || !s_Services || !instances || !entities || count == 0u) return;
    s_ScratchTransforms.resize(count);
    s_Services->BatchGetTransforms(s_Services->User, s_Owner, entities, s_ScratchTransforms.data(), count);
    s_ScratchLines.clear();
    s_ScratchLines.reserve(count);

    std::uint64_t currentScene = 0u;
    auto flushLines = [&]() {
        if (currentScene != 0u && !s_ScratchLines.empty() && s_Services->SubmitDebugLines) {
            s_Services->SubmitDebugLines(s_Services->User, s_Owner, currentScene, "@MODULE@",
                                         s_ScratchLines.data(), static_cast<std::uint32_t>(s_ScratchLines.size()));
            s_ScratchLines.clear();
        }
    };

    for (std::uint32_t i = 0u; i < count; ++i) {
        auto* data = static_cast<MoverData*>(instances[i]);
        if (!data || !data->Enabled) continue;
        s_ScratchTransforms[i].Position[0] += data->Speed * seconds;
        if (entities[i].Scene != currentScene) {
            flushLines();
            currentScene = entities[i].Scene;
        }
        Kite::SDK::DebugLineDesc line{};
        line.From[0] = s_ScratchTransforms[i].Position[0];
        line.From[1] = s_ScratchTransforms[i].Position[1];
        line.From[2] = s_ScratchTransforms[i].Position[2];
        line.To[0] = line.From[0];
        line.To[1] = line.From[1] + 1.0f;
        line.To[2] = line.From[2];
        line.Color[0] = 0.2f; line.Color[1] = 1.0f; line.Color[2] = 0.3f; line.Color[3] = 1.0f;
        line.DepthTest = 1u;
        s_ScratchLines.push_back(line);
        if (s_Bus && s_Bus->PublishPluginEvent) {
            @MODULE@MovedEventV1 evt{entities[i].Scene, entities[i].Entity, line.From[0], data->Speed};
            s_Bus->PublishPluginEvent(s_Bus->User, s_Owner, entities[i].Scene,
                                      kMovedEventTopic, &evt, static_cast<std::uint32_t>(sizeof(evt)));
        }
    }
    s_Services->BatchSetTransforms(s_Services->User, s_Owner, entities, s_ScratchTransforms.data(), count);
    flushLines();
}

bool ContractGetSpeed(void*, std::uint64_t sceneId, std::uint64_t entityUuid, float* outSpeed) {
    if (!s_Services || !outSpeed || s_MoverHandle == Kite::SDK::kInvalidComponentTypeHandle) return false;
    auto* data = static_cast<const MoverData*>(
        s_Services->GetComponentByHandle(s_Services->User, s_Owner, {sceneId, entityUuid}, s_MoverHandle));
    if (!data) return false;
    *outSpeed = data->Speed;
    return true;
}

bool ContractSetSpeed(void*, std::uint64_t sceneId, std::uint64_t entityUuid, float speed) {
    if (!s_Services || !std::isfinite(speed) || s_MoverHandle == Kite::SDK::kInvalidComponentTypeHandle) return false;
    auto* data = static_cast<MoverData*>(
        s_Services->GetComponentByHandle(s_Services->User, s_Owner, {sceneId, entityUuid}, s_MoverHandle));
    if (!data) return false;
    data->Speed = std::clamp(speed, -100.0f, 100.0f);
    return true;
}

@MODULE@ContractV1 s_Contract{
    static_cast<std::uint32_t>(sizeof(@MODULE@ContractV1)),
    1u,
    nullptr,
    &ContractGetSpeed,
    &ContractSetSpeed
};

} // namespace

KITE_PLUGIN_DESCRIPTOR(KITE_PLUGIN_ID, KITE_PLUGIN_MODULE_NAME)

KITE_PLUGIN_EXPORT bool kite_plugin_start(const Kite::PluginRuntime::PluginHostApi* host) noexcept {
    if (!host) return false;
    s_Services = static_cast<const Kite::SDK::RuntimeServices*>(
        host->get_service(host->user_data, Kite::SDK::RuntimeService, sizeof(Kite::SDK::RuntimeServices)));
    if (!s_Services || s_Services != KiteRuntimeHost_GetV1()) return false;
    s_Bus = static_cast<const Kite::SDK::PluginBusService*>(
        host->get_service(host->user_data, Kite::SDK::PluginBusServiceId, sizeof(Kite::SDK::PluginBusService)));
    s_Owner = host->owner_id;

    Kite::SDK::ComponentType type{};
    type.StructSize = Kite::SDK::kComponentTypeV2Size;
    type.TypeId = kMoverTypeId;
    type.Schema = 1u;
    type.Required = true;
    type.Create = &Create;
    type.Destroy = &Destroy;
    type.UpdateBatch = &UpdateBatch;
    type.PropertySchema = &kMoverSchema;
    type.PostDeserializeValidate = &Validate;
    if (!s_Services->RegisterComponentEx(s_Services->User, s_Owner, &type, &s_MoverHandle)) return false;

    if (s_Bus && s_Bus->RegisterPluginInterface) {
        s_Bus->RegisterPluginInterface(s_Bus->User, s_Owner, kContractId, &s_Contract, sizeof(s_Contract));
    }
    return true;
}

KITE_PLUGIN_EXPORT void kite_plugin_stop() noexcept {
    if (s_Bus && s_Bus->UnregisterPluginInterface && s_Owner != 0u) {
        s_Bus->UnregisterPluginInterface(s_Bus->User, s_Owner, kContractId);
    }
    s_ScratchTransforms.clear();
    s_ScratchLines.clear();
    s_MoverHandle = Kite::SDK::kInvalidComponentTypeHandle;
    s_Bus = nullptr;
    s_Services = nullptr;
    s_Owner = 0u;
}
