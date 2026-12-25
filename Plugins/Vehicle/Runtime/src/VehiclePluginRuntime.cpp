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
#include "KiteVehicle/VehicleComponents.hpp"
#include "KiteVehicle/VehicleCodecs.hpp"

#include <cmath>
#include <algorithm>
#include <memory>
#include <string>
#include <vector>

using namespace KiteVehicle;

namespace {

const Kite::SDK::RuntimeServices* s_Services = nullptr;
std::uint64_t s_Owner = 0;
Kite::SDK::ComponentTypeHandle s_ChassisHandle = Kite::SDK::kInvalidComponentTypeHandle;
Kite::SDK::ComponentTypeHandle s_WheelHandle = Kite::SDK::kInvalidComponentTypeHandle;
std::vector<float> s_ScratchVelocities;
std::vector<Kite::SDK::Transform> s_ScratchTransforms;
std::vector<Kite::SDK::DebugLineDesc> s_ScratchLines;

const Kite::SDK::PropertyFieldDescPOD kChassisFields[] = {
    KITE_SDK_FIELD_EX(VehicleChassisComponent, Config.HalfExtents, "HalfExtents", "Half Extents", "Chassis",
                      Kite::SDK::PropertyKind::Vec3, Kite::SDK::PropertyFlagBits::Default, 0.05f, 50.0f, 0.05f, true),
    KITE_SDK_FIELD_EX(VehicleChassisComponent, Config.Mass, "Mass", "Mass (kg)", "Chassis",
                      Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default, 1.0f, 200000.0f, 10.0f, true),
    KITE_SDK_FIELD(VehicleChassisComponent, Config.CenterOfMassOffset, "CenterOfMassOffset",
                   Kite::SDK::PropertyKind::Vec3, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD_EX(VehicleChassisComponent, Config.MaxEngineTorque, "MaxEngineTorque", "Max Engine Torque", "Powertrain",
                      Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default, 1.0f, 50000.0f, 10.0f, true),
    KITE_SDK_FIELD(VehicleChassisComponent, Config.MinRPM, "MinRPM",
                   Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(VehicleChassisComponent, Config.MaxRPM, "MaxRPM",
                   Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD_EX(VehicleChassisComponent, Config.MaxSteerAngle, "MaxSteerAngle", "Max Steer Angle", "Steering",
                      Kite::SDK::PropertyKind::Float,
                      Kite::SDK::PropertyFlagBits::Default | Kite::SDK::PropertyFlagBits::AngleDegrees,
                      0.0f, 90.0f, 1.0f, true),
    KITE_SDK_FIELD(VehicleChassisComponent, Config.MaxBrakeTorque, "MaxBrakeTorque",
                   Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(VehicleChassisComponent, Config.MaxHandbrakeTorque, "MaxHandbrakeTorque",
                   Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(VehicleChassisComponent, Config.FourWheelDrive, "FourWheelDrive",
                   Kite::SDK::PropertyKind::Bool, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(VehicleChassisComponent, Config.WheelEntities[0], "WheelFL",
                   Kite::SDK::PropertyKind::EntityUUID,
                   Kite::SDK::PropertyFlagBits::Default | Kite::SDK::PropertyFlagBits::EntityRef),
    KITE_SDK_FIELD(VehicleChassisComponent, Config.WheelEntities[1], "WheelFR",
                   Kite::SDK::PropertyKind::EntityUUID,
                   Kite::SDK::PropertyFlagBits::Default | Kite::SDK::PropertyFlagBits::EntityRef),
    KITE_SDK_FIELD(VehicleChassisComponent, Config.WheelEntities[2], "WheelRL",
                   Kite::SDK::PropertyKind::EntityUUID,
                   Kite::SDK::PropertyFlagBits::Default | Kite::SDK::PropertyFlagBits::EntityRef),
    KITE_SDK_FIELD(VehicleChassisComponent, Config.WheelEntities[3], "WheelRR",
                   Kite::SDK::PropertyKind::EntityUUID,
                   Kite::SDK::PropertyFlagBits::Default | Kite::SDK::PropertyFlagBits::EntityRef),
    KITE_SDK_FIELD(VehicleChassisComponent, Runtime.CurrentSpeedKmh, "CurrentSpeedKmh",
                   Kite::SDK::PropertyKind::Float,
                   Kite::SDK::PropertyFlagBits::ReadOnly | Kite::SDK::PropertyFlagBits::Replicated),
};

const Kite::SDK::ComponentSchemaDescPOD kChassisSchema{
    sizeof(Kite::SDK::ComponentSchemaDescPOD),
    kChassisSchemaVersion,
    static_cast<std::uint32_t>(sizeof(VehicleChassisComponent)),
    static_cast<std::uint32_t>(sizeof(kChassisFields) / sizeof(kChassisFields[0])),
    kChassisFields
};

const Kite::SDK::PropertyFieldDescPOD kWheelFields[] = {
    KITE_SDK_FIELD(VehicleWheelComponent, Config.ChassisEntity, "ChassisEntity",
                   Kite::SDK::PropertyKind::EntityUUID,
                   Kite::SDK::PropertyFlagBits::Default | Kite::SDK::PropertyFlagBits::EntityRef),
    KITE_SDK_FIELD_EX(VehicleWheelComponent, Config.WheelIndex, "WheelIndex", "Wheel Index", "Wheel",
                      Kite::SDK::PropertyKind::UInt32, Kite::SDK::PropertyFlagBits::Default, 0.0f, 3.0f, 1.0f, true),
    KITE_SDK_FIELD(VehicleWheelComponent, Config.Offset, "Offset",
                   Kite::SDK::PropertyKind::Vec3, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD_EX(VehicleWheelComponent, Config.Radius, "Radius", "Tire Radius (m)", "Wheel",
                      Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default, 0.05f, 5.0f, 0.01f, true),
    KITE_SDK_FIELD_EX(VehicleWheelComponent, Config.Width, "Width", "Tire Width (m)", "Wheel",
                      Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default, 0.05f, 3.0f, 0.01f, true),
    KITE_SDK_FIELD(VehicleWheelComponent, Config.SuspensionMinLength, "SuspensionMinLength",
                   Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(VehicleWheelComponent, Config.SuspensionMaxLength, "SuspensionMaxLength",
                   Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(VehicleWheelComponent, Config.SpringFrequency, "SpringFrequency",
                   Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(VehicleWheelComponent, Config.SpringDamping, "SpringDamping",
                   Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(VehicleWheelComponent, Config.CanSteer, "CanSteer",
                   Kite::SDK::PropertyKind::Bool, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(VehicleWheelComponent, Config.IsDriven, "IsDriven",
                   Kite::SDK::PropertyKind::Bool, Kite::SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD_EX(VehicleWheelComponent, Config.BrakeRatio, "BrakeRatio", "Brake Ratio", "Brakes",
                      Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default, 0.0f, 1.0f, 0.05f, true),
    KITE_SDK_FIELD_EX(VehicleWheelComponent, Config.HandbrakeRatio, "HandbrakeRatio", "Handbrake Ratio", "Brakes",
                      Kite::SDK::PropertyKind::Float, Kite::SDK::PropertyFlagBits::Default, 0.0f, 1.0f, 0.05f, true),
};

const Kite::SDK::ComponentSchemaDescPOD kWheelSchema{
    sizeof(Kite::SDK::ComponentSchemaDescPOD),
    kWheelSchemaVersion,
    static_cast<std::uint32_t>(sizeof(VehicleWheelComponent)),
    static_cast<std::uint32_t>(sizeof(kWheelFields) / sizeof(kWheelFields[0])),
    kWheelFields
};

void ValidateChassisPod(void*, void* data) {
    auto* comp = static_cast<VehicleChassisComponent*>(data);
    if (!comp) return;
    for (float& v : comp->Config.HalfExtents) v = (!std::isfinite(v) || v <= 0.0f) ? 0.25f : v;
    comp->Config.Mass = (!std::isfinite(comp->Config.Mass) || comp->Config.Mass <= 0.0f) ? 1500.0f : comp->Config.Mass;
    comp->Config.MinRPM = (!std::isfinite(comp->Config.MinRPM) || comp->Config.MinRPM <= 0.0f) ? 1000.0f : comp->Config.MinRPM;
    comp->Config.MaxRPM = (!std::isfinite(comp->Config.MaxRPM) || comp->Config.MaxRPM <= comp->Config.MinRPM)
        ? (comp->Config.MinRPM + 1000.0f) : comp->Config.MaxRPM;
    comp->Config.MaxSteerAngle = std::isfinite(comp->Config.MaxSteerAngle)
        ? std::clamp(comp->Config.MaxSteerAngle, 0.0f, 90.0f) : 35.0f;
}

void ValidateWheelPod(void*, void* data) {
    auto* comp = static_cast<VehicleWheelComponent*>(data);
    if (!comp) return;
    comp->Config.WheelIndex = std::min<std::uint32_t>(comp->Config.WheelIndex, 3u);
    comp->Config.Radius = (!std::isfinite(comp->Config.Radius) || comp->Config.Radius <= 0.0f) ? 0.35f : comp->Config.Radius;
    comp->Config.Width = (!std::isfinite(comp->Config.Width) || comp->Config.Width <= 0.0f) ? 0.25f : comp->Config.Width;
    if (!std::isfinite(comp->Config.SuspensionMinLength) || comp->Config.SuspensionMinLength < 0.0f) {
        comp->Config.SuspensionMinLength = 0.15f;
    }
    if (!std::isfinite(comp->Config.SuspensionMaxLength) || comp->Config.SuspensionMaxLength <= comp->Config.SuspensionMinLength) {
        comp->Config.SuspensionMaxLength = comp->Config.SuspensionMinLength + 0.30f;
    }
    comp->Config.BrakeRatio = std::isfinite(comp->Config.BrakeRatio) ? std::clamp(comp->Config.BrakeRatio, 0.0f, 1.0f) : 1.0f;
    comp->Config.HandbrakeRatio = std::isfinite(comp->Config.HandbrakeRatio) ? std::clamp(comp->Config.HandbrakeRatio, 0.0f, 1.0f) : 0.0f;
}

struct ComponentContext {
    std::string Name;
};

void DestroyContext(void* ptr) {
    delete static_cast<ComponentContext*>(ptr);
}

// ---------------- Chassis Lifecycle ----------------

void* CreateChassis(void*, Kite::SDK::EntityRef, const char* text, std::uint32_t size) {
    auto comp = std::make_unique<VehicleChassisComponent>();
    if (size > 0) {
        if (!DeserializeChassis(std::string_view(text, size), *comp)) {
            return nullptr;
        }
    }
    return comp.release();
}

void DestroyChassis(void*, void* data) {
    delete static_cast<VehicleChassisComponent*>(data);
}

bool SerializeChassisHook(void*, const void* data, Kite::SDK::TextSink sink, void* user) {
    if (!data) return false;
    std::string text;
    if (!SerializeChassis(*static_cast<const VehicleChassisComponent*>(data), text)) {
        return false;
    }
    return sink(user, text.data(), static_cast<std::uint32_t>(text.size()));
}

void* CloneChassis(void*, const void* pointer, Kite::SDK::EntityRef, const Kite::SDK::EntityRemap* remap, std::uint32_t count) {
    if (!pointer) return nullptr;
    auto copy = std::make_unique<VehicleChassisComponent>(*static_cast<const VehicleChassisComponent*>(pointer));
    copy->Runtime.Reset();
    if (remap && count) {
        for (std::uint32_t w = 0; w < 4; ++w) {
            for (std::uint32_t i = 0; i < count; ++i) {
                if (copy->Config.WheelEntities[w] == remap[i].Source) {
                    copy->Config.WheelEntities[w] = remap[i].Destination;
                    break;
                }
            }
        }
    }
    return copy.release();
}

void StartChassis(void*, void* data, Kite::SDK::EntityRef) {
    if (!data) return;
    auto& comp = *static_cast<VehicleChassisComponent*>(data);
    comp.Runtime.Reset();
    ++comp.Runtime.StartCount;
}

void StopChassis(void*, void* data, Kite::SDK::EntityRef) {
    if (!data) return;
    auto& comp = *static_cast<VehicleChassisComponent*>(data);
    ++comp.Runtime.StopCount;
}

void UpdateChassis(void*, void* data, Kite::SDK::EntityRef entity, Kite::SDK::Phase phase, float dt) {
    if (!data || !s_Services) return;
    auto& comp = *static_cast<VehicleChassisComponent*>(data);
    ++comp.Runtime.UpdateCount;

    if (phase == Kite::SDK::Phase::FixedControls) {
        // Telemetry update placeholder for PLG-14; Jolt system integration follows in PLG-15
        float velocity[3]{};
        if (s_Services->GetLinearVelocity(s_Services->User, s_Owner, entity, velocity)) {
            const float speedMs = std::sqrt(velocity[0] * velocity[0] + velocity[1] * velocity[1] + velocity[2] * velocity[2]);
            comp.Runtime.CurrentSpeedKmh = speedMs * 3.6f;
        }
    }
    if (phase == Kite::SDK::Phase::Late) {
        Kite::SDK::Transform transform{};
        if (s_Services->GetTransform(s_Services->User, s_Owner, entity, &transform)) {
            const float from[] = { transform.Position[0], transform.Position[1], transform.Position[2] };
            const float to[] = { transform.Position[0], transform.Position[1] + comp.Config.HalfExtents[1] * 2.0f, transform.Position[2] };
            const float color[] = { 0.1f, 0.8f, 1.0f, 1.0f };
            s_Services->DebugLine(s_Services->User, s_Owner, entity.Scene, from, to, color);
        }
    }
}

void UpdateChassisBatch(void*, void* const* instances, const Kite::SDK::EntityRef* entities, std::uint32_t count, Kite::SDK::Phase phase, float) {
    if (!s_Services || !instances || !entities || count == 0u) return;
    for (std::uint32_t i = 0; i < count; ++i) {
        if (auto* comp = static_cast<VehicleChassisComponent*>(instances[i])) {
            ++comp->Runtime.UpdateCount;
        }
    }
    if (phase == Kite::SDK::Phase::FixedControls) {
        s_ScratchVelocities.resize(static_cast<std::size_t>(count) * 3u);
        s_Services->BatchGetLinearVelocities(s_Services->User, s_Owner, entities, s_ScratchVelocities.data(), count);
        for (std::uint32_t i = 0; i < count; ++i) {
            auto* comp = static_cast<VehicleChassisComponent*>(instances[i]);
            if (!comp) continue;
            const float* v = s_ScratchVelocities.data() + static_cast<std::size_t>(i) * 3u;
            const float speedMs = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
            comp->Runtime.CurrentSpeedKmh = speedMs * 3.6f;
        }
    } else if (phase == Kite::SDK::Phase::Late) {
        s_ScratchTransforms.resize(count);
        s_Services->BatchGetTransforms(s_Services->User, s_Owner, entities, s_ScratchTransforms.data(), count);
        s_ScratchLines.clear();
        std::uint64_t currentScene = 0u;
        auto flushScene = [&]() {
            if (currentScene != 0u && !s_ScratchLines.empty()) {
                s_Services->SubmitDebugLines(s_Services->User, s_Owner, currentScene, "Vehicle",
                                             s_ScratchLines.data(), static_cast<std::uint32_t>(s_ScratchLines.size()));
                s_ScratchLines.clear();
            }
        };
        for (std::uint32_t i = 0; i < count; ++i) {
            const auto* comp = static_cast<const VehicleChassisComponent*>(instances[i]);
            if (!comp || entities[i].Scene == 0u) continue;
            if (entities[i].Scene != currentScene) {
                flushScene();
                currentScene = entities[i].Scene;
            }
            const auto& t = s_ScratchTransforms[i];
            Kite::SDK::DebugLineDesc desc{};
            desc.From[0] = t.Position[0];
            desc.From[1] = t.Position[1];
            desc.From[2] = t.Position[2];
            desc.To[0] = t.Position[0];
            desc.To[1] = t.Position[1] + comp->Config.HalfExtents[1] * 2.0f;
            desc.To[2] = t.Position[2];
            desc.Color[0] = 0.1f; desc.Color[1] = 0.8f; desc.Color[2] = 1.0f; desc.Color[3] = 1.0f;
            desc.DepthTest = 1u;
            s_ScratchLines.push_back(desc);
        }
        flushScene();
    }
}

// ---------------- Wheel Lifecycle ----------------

void* CreateWheel(void*, Kite::SDK::EntityRef, const char* text, std::uint32_t size) {
    auto comp = std::make_unique<VehicleWheelComponent>();
    if (size > 0) {
        if (!DeserializeWheel(std::string_view(text, size), *comp)) {
            return nullptr;
        }
    }
    return comp.release();
}

void DestroyWheel(void*, void* data) {
    delete static_cast<VehicleWheelComponent*>(data);
}

bool SerializeWheelHook(void*, const void* data, Kite::SDK::TextSink sink, void* user) {
    if (!data) return false;
    std::string text;
    if (!SerializeWheel(*static_cast<const VehicleWheelComponent*>(data), text)) {
        return false;
    }
    return sink(user, text.data(), static_cast<std::uint32_t>(text.size()));
}

void* CloneWheel(void*, const void* pointer, Kite::SDK::EntityRef, const Kite::SDK::EntityRemap* remap, std::uint32_t count) {
    if (!pointer) return nullptr;
    auto copy = std::make_unique<VehicleWheelComponent>(*static_cast<const VehicleWheelComponent*>(pointer));
    copy->Runtime.Reset();
    if (remap && count) {
        for (std::uint32_t i = 0; i < count; ++i) {
            if (copy->Config.ChassisEntity == remap[i].Source) {
                copy->Config.ChassisEntity = remap[i].Destination;
                break;
            }
        }
    }
    return copy.release();
}

void StartWheel(void*, void* data, Kite::SDK::EntityRef) {
    if (!data) return;
    auto& comp = *static_cast<VehicleWheelComponent*>(data);
    comp.Runtime.Reset();
    ++comp.Runtime.StartCount;
}

void StopWheel(void*, void* data, Kite::SDK::EntityRef) {
    if (!data) return;
    auto& comp = *static_cast<VehicleWheelComponent*>(data);
    ++comp.Runtime.StopCount;
}

void UpdateWheel(void*, void* data, Kite::SDK::EntityRef entity, Kite::SDK::Phase phase, float dt) {
    if (!data || !s_Services) return;
    auto& comp = *static_cast<VehicleWheelComponent*>(data);
    ++comp.Runtime.UpdateCount;

    if (phase == Kite::SDK::Phase::FixedControls) {
        if (comp.Runtime.IsOnGround && comp.Config.Radius > 0.0f) {
            const float angVel = comp.Runtime.AngularVelocity;
            comp.Runtime.RotationAngle += angVel * dt;
            if (comp.Runtime.RotationAngle > 6.2831853f) comp.Runtime.RotationAngle -= 6.2831853f;
            else if (comp.Runtime.RotationAngle < -6.2831853f) comp.Runtime.RotationAngle += 6.2831853f;
        }
    }
}

void UpdateWheelBatch(void*, void* const* instances, const Kite::SDK::EntityRef*, std::uint32_t count, Kite::SDK::Phase phase, float dt) {
    if (!s_Services || !instances || count == 0u) return;
    for (std::uint32_t i = 0; i < count; ++i) {
        auto* comp = static_cast<VehicleWheelComponent*>(instances[i]);
        if (!comp) continue;
        ++comp->Runtime.UpdateCount;
        if (phase == Kite::SDK::Phase::FixedControls && comp->Runtime.IsOnGround && comp->Config.Radius > 0.0f) {
            const float angVel = comp->Runtime.AngularVelocity;
            comp->Runtime.RotationAngle += angVel * dt;
            if (comp->Runtime.RotationAngle > 6.2831853f) comp->Runtime.RotationAngle -= 6.2831853f;
            else if (comp->Runtime.RotationAngle < -6.2831853f) comp->Runtime.RotationAngle += 6.2831853f;
        }
    }
}

} // namespace

// ---------------- Narrow Accessors for Editor/Diagnostics ----------------

KITE_PLUGIN_EXPORT KiteVehicle::ChassisConfig* kite_vehicle_chassis_config(void* value) noexcept {
    return value ? &static_cast<VehicleChassisComponent*>(value)->Config : nullptr;
}

KITE_PLUGIN_EXPORT KiteVehicle::ChassisRuntimeState* kite_vehicle_chassis_runtime(void* value) noexcept {
    return value ? &static_cast<VehicleChassisComponent*>(value)->Runtime : nullptr;
}

KITE_PLUGIN_EXPORT KiteVehicle::WheelConfig* kite_vehicle_wheel_config(void* value) noexcept {
    return value ? &static_cast<VehicleWheelComponent*>(value)->Config : nullptr;
}

KITE_PLUGIN_EXPORT KiteVehicle::WheelRuntimeState* kite_vehicle_wheel_runtime(void* value) noexcept {
    return value ? &static_cast<VehicleWheelComponent*>(value)->Runtime : nullptr;
}

// ---------------- Plugin Handshake ----------------

#if defined(KITE_PLUGIN_DESCRIPTOR) && defined(KITE_PLUGIN_ID) && defined(KITE_PLUGIN_MODULE_NAME)
KITE_PLUGIN_DESCRIPTOR(KITE_PLUGIN_ID, KITE_PLUGIN_MODULE_NAME)
#endif

KITE_PLUGIN_EXPORT bool kite_plugin_start(const Kite::PluginRuntime::PluginHostApi* host) noexcept {
    try {
    if (!host || host->struct_size != sizeof(*host) || host->abi_version != Kite::PluginRuntime::kPluginAbiVersion) {
        return false;
    }
    s_Services = static_cast<const Kite::SDK::RuntimeServices*>(
        host->get_service(host->user_data, Kite::SDK::RuntimeService, sizeof(Kite::SDK::RuntimeServices)));
    if (!s_Services || s_Services != KiteRuntimeHost_GetV1()) {
        return false;
    }
    s_Owner = host->owner_id;

    // Register Chassis (preserves legacy chassis-v1 text codec while exposing Plugin 2.0 POD schema + handle)
    {
        auto ctx = std::make_unique<ComponentContext>(ComponentContext{"ChassisContext"});
        Kite::SDK::ComponentType chassis{};
        chassis.StructSize = Kite::SDK::kComponentTypeV2Size;
        chassis.TypeId = kChassisTypeId;
        chassis.Schema = kChassisSchemaVersion;
        chassis.Required = true;
        chassis.ContainsEntityReferences = true;
        chassis.User = ctx.get();
        chassis.DestroyUser = DestroyContext;
        chassis.Create = CreateChassis;
        chassis.Destroy = DestroyChassis;
        chassis.Serialize = SerializeChassisHook;
        chassis.Clone = CloneChassis;
        chassis.Start = StartChassis;
        chassis.Stop = StopChassis;
        chassis.Update = UpdateChassis;
        chassis.UpdateBatch = UpdateChassisBatch;
        chassis.PropertySchema = &kChassisSchema;
        chassis.PostDeserializeValidate = &ValidateChassisPod;

        if (!s_Services->RegisterComponentEx(s_Services->User, s_Owner, &chassis, &s_ChassisHandle)) {
            return false;
        }
        ctx.release(); // Transferred to host
    }

    // Register Wheel (preserves legacy wheel-v1 text codec while exposing Plugin 2.0 POD schema + handle)
    {
        auto ctx = std::make_unique<ComponentContext>(ComponentContext{"WheelContext"});
        Kite::SDK::ComponentType wheel{};
        wheel.StructSize = Kite::SDK::kComponentTypeV2Size;
        wheel.TypeId = kWheelTypeId;
        wheel.Schema = kWheelSchemaVersion;
        wheel.Required = true;
        wheel.ContainsEntityReferences = true;
        wheel.User = ctx.get();
        wheel.DestroyUser = DestroyContext;
        wheel.Create = CreateWheel;
        wheel.Destroy = DestroyWheel;
        wheel.Serialize = SerializeWheelHook;
        wheel.Clone = CloneWheel;
        wheel.Start = StartWheel;
        wheel.Stop = StopWheel;
        wheel.Update = UpdateWheel;
        wheel.UpdateBatch = UpdateWheelBatch;
        wheel.PropertySchema = &kWheelSchema;
        wheel.PostDeserializeValidate = &ValidateWheelPod;

        if (!s_Services->RegisterComponentEx(s_Services->User, s_Owner, &wheel, &s_WheelHandle)) {
            return false;
        }
        ctx.release(); // Transferred to host
    }

    return true;
    } catch (...) { return false; }
}

KITE_PLUGIN_EXPORT void kite_plugin_stop() noexcept {
    s_ChassisHandle = Kite::SDK::kInvalidComponentTypeHandle;
    s_WheelHandle = Kite::SDK::kInvalidComponentTypeHandle;
    s_ScratchVelocities.clear();
    s_ScratchTransforms.clear();
    s_ScratchLines.clear();
    s_Services = nullptr;
    s_Owner = 0;
}
