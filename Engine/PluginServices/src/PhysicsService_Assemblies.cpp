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

#include "PluginServicesInternal.hpp"
#include <Kite/DestructibleComponent.hpp>
#include <Kite/SceneDestructionSystem.hpp>

#include <algorithm>
#include <cmath>
#include <vector>

namespace Kite::PluginServicesDetail {

namespace {

bool IsFiniteFloat3Local(const float* v) noexcept {
    return v && std::isfinite(v[0]) && std::isfinite(v[1]) && std::isfinite(v[2]);
}

bool IsFiniteQuat4Local(const float* q) noexcept {
    return q && std::isfinite(q[0]) && std::isfinite(q[1]) && std::isfinite(q[2]) && std::isfinite(q[3]);
}

glm::quat SafeQuatFromWxyz(const float* q) noexcept {
    if (!IsFiniteQuat4Local(q)) return glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
    const glm::quat gq(q[0], q[1], q[2], q[3]);
    const float lenSq = glm::dot(gq, gq);
    return lenSq > 1e-8f ? (gq / std::sqrt(lenSq)) : glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
}

glm::vec3 ToVec3(const float* v, const glm::vec3& fallback = glm::vec3(0.0f)) noexcept {
    return IsFiniteFloat3Local(v) ? glm::vec3(v[0], v[1], v[2]) : fallback;
}

void DestroyOwnerPluginPhysicsJoints(PluginServiceSession::State& state, std::uint64_t owner) {
    const auto oIt = state.PluginPhysicsJoints.find(owner);
    if (oIt == state.PluginPhysicsJoints.end()) return;
    for (const auto& [jointId, entry] : oIt->second) {
        (void)jointId;
        if (!entry.Handle.IsValid()) continue;
        if (SceneData* sd = SceneData::FindInstance(entry.SceneId)) {
            if (Scene* rt = sd->GetRuntimeScene()) {
                if (PhysicsScene* phys = rt->GetPhysicsScene()) {
                    phys->DestroyConstraint(entry.Handle);
                }
            }
        }
    }
    state.PluginPhysicsJoints.erase(oIt);
}

} // namespace

void InitPhysicsAssemblyService(PluginServiceSession::State& state) {
    state.RegisterOwnerTeardownHook(&DestroyOwnerPluginPhysicsJoints);

    state.PhysicsApi.RebuildDynamicCompoundBody = [](void* user, std::uint64_t owner, SDK::EntityRef entity,
                                                     const SDK::CompoundSubShapePOD* subShapes,
                                                     std::uint32_t subShapeCount,
                                                     const SDK::DynamicCompoundMassDescPOD* massDesc) -> SDK::PhysicsStatus {
        if (!subShapes || subShapeCount == 0u || subShapeCount > 256u || !massDesc) {
            return SDK::PhysicsStatus::InvalidArgument;
        }
        if (massDesc->StructSize != sizeof(SDK::DynamicCompoundMassDescPOD)) {
            return SDK::PhysicsStatus::InvalidArgument;
        }
        if (massDesc->Version != SDK::Version) {
            return SDK::PhysicsStatus::UnsupportedVersion;
        }
        if (!std::isfinite(massDesc->TotalMassKg) || massDesc->TotalMassKg <= 0.0f ||
            !IsFiniteFloat3Local(massDesc->CenterOfMassOffset) ||
            !IsFiniteFloat3Local(massDesc->PrincipalInertiaDiag)) {
            return SDK::PhysicsStatus::InvalidArgument;
        }

        PhysicsScene* physics = nullptr;
        PhysicsBodyHandle body{};
        if (const auto s = ValidatePhysicsBodyCall(user, owner, entity, physics, body, true); s != SDK::PhysicsStatus::Ok) {
            return s;
        }

        std::vector<CompoundSubShapeDesc> nativeShapes;
        nativeShapes.reserve(subShapeCount);
        for (std::uint32_t i = 0u; i < subShapeCount; ++i) {
            const auto& src = subShapes[i];
            if (src.StructSize != sizeof(SDK::CompoundSubShapePOD)) return SDK::PhysicsStatus::InvalidArgument;
            if (src.Version != SDK::Version) return SDK::PhysicsStatus::UnsupportedVersion;
            if (!IsFiniteFloat3Local(src.LocalPosition) || !IsFiniteQuat4Local(src.LocalRotationWxyz) ||
                !IsFiniteFloat3Local(src.HalfExtentsOrDims)) {
                return SDK::PhysicsStatus::InvalidArgument;
            }
            CompoundSubShapeDesc dst{};
            switch (src.Kind) {
                case SDK::CompoundSubShapeKind::Box:
                    dst.Shape.Kind = PhysicsShapeKind::Box;
                    dst.Shape.HalfExtent = {
                        std::max(0.01f, src.HalfExtentsOrDims[0]),
                        std::max(0.01f, src.HalfExtentsOrDims[1]),
                        std::max(0.01f, src.HalfExtentsOrDims[2])
                    };
                    break;
                case SDK::CompoundSubShapeKind::Sphere:
                    dst.Shape.Kind = PhysicsShapeKind::Sphere;
                    dst.Shape.Radius = std::max(0.01f, src.HalfExtentsOrDims[0]);
                    break;
                case SDK::CompoundSubShapeKind::Capsule:
                    dst.Shape.Kind = PhysicsShapeKind::Capsule;
                    dst.Shape.HalfHeight = std::max(0.01f, src.HalfExtentsOrDims[0]);
                    dst.Shape.Radius = std::max(0.01f, src.HalfExtentsOrDims[1]);
                    break;
                case SDK::CompoundSubShapeKind::Cylinder:
                    dst.Shape.Kind = PhysicsShapeKind::Cylinder;
                    dst.Shape.HalfHeight = std::max(0.01f, src.HalfExtentsOrDims[0]);
                    dst.Shape.Radius = std::max(0.01f, src.HalfExtentsOrDims[1]);
                    break;
                default:
                    return SDK::PhysicsStatus::InvalidArgument;
            }
            dst.Shape.Offset = ToVec3(src.LocalPosition);
            dst.Shape.Rotation = SafeQuatFromWxyz(src.LocalRotationWxyz);
            dst.Shape.Friction = std::isfinite(src.Friction) ? std::max(0.0f, src.Friction) : 0.5f;
            dst.Shape.Restitution = std::isfinite(src.Restitution) ? std::clamp(src.Restitution, 0.0f, 1.0f) : 0.0f;
            dst.Shape.SurfaceTagId = src.SurfaceTagId;
            dst.Shape.HasCustomMaterial = (src.SurfaceTagId != 0u);
            dst.Shape.IsTrigger = (src.IsTrigger != 0u);
            dst.SubShapeUserData = src.SubShapeUserData;
            dst.IsTrigger = (src.IsTrigger != 0u);
            nativeShapes.push_back(std::move(dst));
        }

        const bool ok = physics->RebuildDynamicCompoundBody(
            body,
            nativeShapes,
            massDesc->TotalMassKg,
            ToVec3(massDesc->CenterOfMassOffset),
            ToVec3(massDesc->PrincipalInertiaDiag, glm::vec3(1.0f)),
            massDesc->OverrideInertia != 0u);
        return ok ? SDK::PhysicsStatus::Ok : SDK::PhysicsStatus::InvalidArgument;
    };

    state.PhysicsApi.SetBodyAssemblyCollisionGroup = [](void* user, std::uint64_t owner, SDK::EntityRef entity,
                                                        std::uint32_t assemblyGroupId,
                                                        std::uint32_t subPartIndex) -> SDK::PhysicsStatus {
        PhysicsScene* physics = nullptr;
        PhysicsBodyHandle body{};
        if (const auto s = ValidatePhysicsBodyCall(user, owner, entity, physics, body, false); s != SDK::PhysicsStatus::Ok) {
            return s;
        }
        return physics->SetBodyAssemblyCollisionGroup(body, assemblyGroupId, subPartIndex)
            ? SDK::PhysicsStatus::Ok
            : SDK::PhysicsStatus::NoBody;
    };

    state.PhysicsApi.CreateDynamicJoint = [](void* user, std::uint64_t owner, std::uint64_t sceneId,
                                             const SDK::DynamicJointDescPOD* desc,
                                             std::uint64_t* outJointId) -> SDK::PhysicsStatus {
        if (!desc || !outJointId) return SDK::PhysicsStatus::InvalidArgument;
        *outJointId = 0u;
        if (desc->StructSize != sizeof(SDK::DynamicJointDescPOD)) return SDK::PhysicsStatus::InvalidArgument;
        if (desc->Version != SDK::Version) return SDK::PhysicsStatus::UnsupportedVersion;

        SceneData* sd = nullptr; Scene* rt = nullptr; PhysicsScene* physics = nullptr;
        if (const auto s = ValidatePhysicsSceneCall(user, owner, sceneId, sd, rt, physics); s != SDK::PhysicsStatus::Ok) {
            return s;
        }
        auto* st = static_cast<PluginServiceSession::State*>(user);
        if (!st->EnsureOwner(owner)) return SDK::PhysicsStatus::InactiveScope;

        auto resolveBody = [&](SDK::EntityRef ref) -> PhysicsBodyHandle {
            if (ref.Entity == 0u || ref.Scene != sceneId) return {};
            Entity e = sd->GetEntityByUUID(UUID(ref.Entity));
            if (!e || !e.HasComponent<RigidBody3D>()) return {};
            const auto h = e.GetComponent<RigidBody3D>().RuntimeBodyID;
            return (!h.IsInvalid() && physics->IsBodyAlive(h)) ? h : PhysicsBodyHandle{};
        };
        const PhysicsBodyHandle bodyA = resolveBody(desc->EntityA);
        if (bodyA.IsInvalid()) return SDK::PhysicsStatus::NoBody;
        const PhysicsBodyHandle bodyB = desc->EntityB.Entity ? resolveBody(desc->EntityB) : PhysicsBodyHandle{};

        PhysicsConstraintHandle ch{};
        switch (desc->Kind) {
            case SDK::DynamicJointKind::Fixed: {
                FixedConstraintDesc d{};
                d.BodyA = bodyA; d.BodyB = bodyB;
                d.CollideConnected = (desc->CollideConnected != 0u);
                d.WorldAnchorA = ToVec3(desc->WorldAnchorA);
                d.WorldAnchorB = ToVec3(desc->WorldAnchorB);
                d.WorldAxisX1 = ToVec3(desc->AxisA, { 1.0f, 0.0f, 0.0f });
                d.WorldAxisY1 = ToVec3(desc->NormalA, { 0.0f, 1.0f, 0.0f });
                d.WorldAxisX2 = ToVec3(desc->AxisB, { 1.0f, 0.0f, 0.0f });
                d.WorldAxisY2 = ToVec3(desc->NormalB, { 0.0f, 1.0f, 0.0f });
                ch = physics->CreateFixedConstraint(d);
                break;
            }
            case SDK::DynamicJointKind::Hinge: {
                HingeConstraintDesc d{};
                d.BodyA = bodyA; d.BodyB = bodyB;
                d.CollideConnected = (desc->CollideConnected != 0u);
                d.WorldAnchorA = ToVec3(desc->WorldAnchorA);
                d.WorldAnchorB = ToVec3(desc->WorldAnchorB);
                d.WorldHingeAxisA = ToVec3(desc->AxisA, { 0.0f, 1.0f, 0.0f });
                d.WorldNormalAxisA = ToVec3(desc->NormalA, { 1.0f, 0.0f, 0.0f });
                d.WorldHingeAxisB = ToVec3(desc->AxisB, { 0.0f, 1.0f, 0.0f });
                d.WorldNormalAxisB = ToVec3(desc->NormalB, { 1.0f, 0.0f, 0.0f });
                d.UseLimits = (desc->UseLimits != 0u);
                d.LimitsMinRad = desc->LimitMin;
                d.LimitsMaxRad = desc->LimitMax;
                d.MotorMode = desc->MotorMode;
                d.TargetVelocityRadPerSec = desc->MotorTargetVelocity;
                d.TargetAngleRad = desc->MotorTargetPosition;
                d.MaxMotorTorque = desc->MaxMotorForceOrTorque;
                ch = physics->CreateHingeConstraint(d);
                break;
            }
            case SDK::DynamicJointKind::Slider: {
                SliderConstraintDesc d{};
                d.BodyA = bodyA; d.BodyB = bodyB;
                d.CollideConnected = (desc->CollideConnected != 0u);
                d.WorldAnchorA = ToVec3(desc->WorldAnchorA);
                d.WorldAnchorB = ToVec3(desc->WorldAnchorB);
                d.WorldSliderAxisA = ToVec3(desc->AxisA, { 1.0f, 0.0f, 0.0f });
                d.WorldNormalAxisA = ToVec3(desc->NormalA, { 0.0f, 1.0f, 0.0f });
                d.WorldSliderAxisB = ToVec3(desc->AxisB, { 1.0f, 0.0f, 0.0f });
                d.WorldNormalAxisB = ToVec3(desc->NormalB, { 0.0f, 1.0f, 0.0f });
                d.UseLimits = (desc->UseLimits != 0u);
                d.LimitsMin = desc->LimitMin;
                d.LimitsMax = desc->LimitMax;
                d.MotorEnabled = (desc->MotorMode != 0u);
                d.MotorPositionMode = (desc->MotorMode == 2u);
                d.TargetVelocity = desc->MotorTargetVelocity;
                d.TargetPosition = desc->MotorTargetPosition;
                d.MaxMotorForce = desc->MaxMotorForceOrTorque;
                ch = physics->CreateSliderConstraint(d);
                break;
            }
            case SDK::DynamicJointKind::SixDOF: {
                SixDOFConstraintDesc d{};
                d.BodyA = bodyA; d.BodyB = bodyB;
                d.CollideConnected = (desc->CollideConnected != 0u);
                d.WorldAnchorA = ToVec3(desc->WorldAnchorA);
                d.WorldAnchorB = ToVec3(desc->WorldAnchorB);
                d.WorldAxisX1 = ToVec3(desc->AxisA, { 1.0f, 0.0f, 0.0f });
                d.WorldAxisY1 = ToVec3(desc->NormalA, { 0.0f, 1.0f, 0.0f });
                d.WorldAxisX2 = ToVec3(desc->AxisB, { 1.0f, 0.0f, 0.0f });
                d.WorldAxisY2 = ToVec3(desc->NormalB, { 0.0f, 1.0f, 0.0f });
                ch = physics->CreateSixDOFConstraint(d);
                break;
            }
            default:
                return SDK::PhysicsStatus::InvalidArgument;
        }
        if (!ch.IsValid()) return SDK::PhysicsStatus::InvalidArgument;
        const std::uint64_t jid = st->NextPluginPhysicsJointId++;
        st->PluginPhysicsJoints[owner].emplace(jid, PluginOwnedPhysicsJoint{ sceneId, ch });
        *outJointId = jid;
        return SDK::PhysicsStatus::Ok;
    };

    state.PhysicsApi.DestroyDynamicJoint = [](void* user, std::uint64_t owner, std::uint64_t sceneId,
                                              std::uint64_t jointId) -> SDK::PhysicsStatus {
        SceneData* sd = nullptr; Scene* rt = nullptr; PhysicsScene* physics = nullptr;
        if (const auto s = ValidatePhysicsSceneCall(user, owner, sceneId, sd, rt, physics); s != SDK::PhysicsStatus::Ok) {
            return s;
        }
        auto* st = static_cast<PluginServiceSession::State*>(user);
        const auto oIt = st->PluginPhysicsJoints.find(owner);
        if (oIt == st->PluginPhysicsJoints.end()) return SDK::PhysicsStatus::NoBody;
        const auto jIt = oIt->second.find(jointId);
        if (jIt == oIt->second.end() || jIt->second.SceneId != sceneId) return SDK::PhysicsStatus::NoBody;
        physics->DestroyConstraint(jIt->second.Handle);
        oIt->second.erase(jIt);
        return SDK::PhysicsStatus::Ok;
    };

    state.PhysicsApi.DrainAssemblyImpactEvents = [](void* user, std::uint64_t owner, std::uint64_t sceneId,
                                                    SDK::AssemblyImpactEventPOD* outEvents,
                                                    std::uint32_t maxEvents,
                                                    std::uint32_t* outCount) -> SDK::PhysicsStatus {
        if (!outCount || (maxEvents > 0u && !outEvents)) return SDK::PhysicsStatus::InvalidArgument;
        *outCount = 0u;
        SceneData* sd = nullptr; Scene* rt = nullptr; PhysicsScene* physics = nullptr;
        if (const auto s = ValidatePhysicsSceneCall(user, owner, sceneId, sd, rt, physics); s != SDK::PhysicsStatus::Ok) {
            return s;
        }
        if (maxEvents == 0u) return SDK::PhysicsStatus::Ok;

        std::array<PhysicsAssemblyImpactEvent, 256> nativeBuf{};
        const std::uint32_t cap = std::min<std::uint32_t>(maxEvents, static_cast<std::uint32_t>(nativeBuf.size()));
        const u32 drained = physics->DrainAssemblyImpactEvents(std::span<PhysicsAssemblyImpactEvent>(nativeBuf.data(), cap));
        for (u32 i = 0u; i < drained; ++i) {
            const auto& src = nativeBuf[i];
            auto& dst = outEvents[i];
            dst = {};
            dst.StructSize = sizeof(SDK::AssemblyImpactEventPOD);
            dst.Version = SDK::Version;
            const Entity eA = src.UserDataA ? sd->GetEntityByUUID(UUID(src.UserDataA))
                                            : ScenePhysicsBridge::FindEntityByBodyID(*sd, src.BodyA);
            const Entity eB = src.UserDataB ? sd->GetEntityByUUID(UUID(src.UserDataB))
                                            : ScenePhysicsBridge::FindEntityByBodyID(*sd, src.BodyB);
            if (eA) dst.EntityA = { sceneId, static_cast<std::uint64_t>(eA.GetUUID()) };
            if (eB) dst.EntityB = { sceneId, static_cast<std::uint64_t>(eB.GetUUID()) };
            dst.ContactPoint[0] = src.ContactPoint.x; dst.ContactPoint[1] = src.ContactPoint.y; dst.ContactPoint[2] = src.ContactPoint.z;
            dst.ContactNormal[0] = src.ContactNormal.x; dst.ContactNormal[1] = src.ContactNormal.y; dst.ContactNormal[2] = src.ContactNormal.z;
            dst.NormalImpulse = src.NormalImpulse;
            dst.RelativeImpactSpeed = src.RelativeSpeed;
            dst.SubShapeIndexA = src.SubShapeIndexA;
            dst.SubShapeIndexB = src.SubShapeIndexB;
            dst.SurfaceTagA = src.SurfaceTagA;
            dst.SurfaceTagB = src.SurfaceTagB;
        }
        *outCount = drained;
        return SDK::PhysicsStatus::Ok;
    };

    state.PhysicsApi.BatchWheelCast = [](void* user, std::uint64_t owner, std::uint64_t sceneId,
                                         const SDK::WheelCastRequestPOD* requests,
                                         SDK::WheelCastResultPOD* results,
                                         std::uint32_t count) -> SDK::PhysicsStatus {
        if (count == 0u) return SDK::PhysicsStatus::Ok;
        if (!requests || !results) return SDK::PhysicsStatus::InvalidArgument;
        SceneData* sd = nullptr; Scene* rt = nullptr; PhysicsScene* physics = nullptr;
        if (const auto s = ValidatePhysicsSceneCall(user, owner, sceneId, sd, rt, physics); s != SDK::PhysicsStatus::Ok) {
            return s;
        }
        for (std::uint32_t i = 0u; i < count; ++i) {
            const auto& req = requests[i];
            auto& out = results[i];
            out = {};
            out.StructSize = sizeof(SDK::WheelCastResultPOD);
            out.Version = SDK::Version;
            if (req.StructSize != sizeof(SDK::WheelCastRequestPOD) || req.Version != SDK::Version) {
                continue;
            }
            if (!IsFiniteFloat3Local(req.Origin) || !IsFiniteFloat3Local(req.Direction) ||
                !std::isfinite(req.MaxDistance) || req.MaxDistance <= 0.0f) {
                continue;
            }
            PhysicsQueryFilter filter{};
            filter.LayerMask = req.LayerMask;
            filter.TriggerMode = req.IgnoreTriggers ? QueryTriggerMode::Ignore : QueryTriggerMode::Include;
            PhysicsBodyHandle ignoreHandle{};
            if (req.IgnoreEntity.Entity != 0u && req.IgnoreEntity.Scene == sceneId) {
                if (Entity ign = sd->GetEntityByUUID(UUID(req.IgnoreEntity.Entity)); ign && ign.HasComponent<RigidBody3D>()) {
                    ignoreHandle = ign.GetComponent<RigidBody3D>().RuntimeBodyID;
                    if (!ignoreHandle.IsInvalid()) {
                        filter.IgnoreBodies = std::span<const PhysicsBodyHandle>(&ignoreHandle, 1u);
                    }
                }
            }
            RayCastHit hit{};
            const glm::vec3 origin = ToVec3(req.Origin);
            const glm::vec3 dir = ToVec3(req.Direction, { 0.0f, -1.0f, 0.0f });
            const bool hasHit = (req.UseSphereCast && std::isfinite(req.Radius) && req.Radius > 1e-4f)
                ? physics->SphereCast(origin, req.Radius, dir, req.MaxDistance, hit, filter)
                : physics->CastRay(origin, dir, req.MaxDistance, hit, filter);
            if (hasHit) {
                out.HasHit = 1u;
                out.IsTrigger = hit.IsTrigger ? 1u : 0u;
                if (const Entity hitEnt = ScenePhysicsBridge::FindEntityByBodyID(*sd, hit.HitBodyID)) {
                    out.HitEntity = { sceneId, static_cast<std::uint64_t>(hitEnt.GetUUID()) };
                }
                out.Position[0] = hit.Position.x; out.Position[1] = hit.Position.y; out.Position[2] = hit.Position.z;
                out.Normal[0] = hit.Normal.x; out.Normal[1] = hit.Normal.y; out.Normal[2] = hit.Normal.z;
                out.Distance = hit.Distance;
                out.Fraction = hit.Fraction;
                out.SubShapeIndex = hit.SubShapeIndex;
                out.SurfaceTagId = hit.SurfaceTagId;
            }
        }
        return SDK::PhysicsStatus::Ok;
    };

    state.PhysicsApi.ApplyDestructibleRadialDamage = [](void* user, std::uint64_t owner, std::uint64_t sceneId,
                                                        const float* worldCenter3, float radius, float damage,
                                                        float impulse, float falloff, std::uint32_t* outDetached) -> SDK::PhysicsStatus {
        if (!IsFiniteFloat3Local(worldCenter3) || !std::isfinite(radius) || !std::isfinite(damage)) {
            return SDK::PhysicsStatus::InvalidArgument;
        }
        SceneData* sd = nullptr; Scene* rt = nullptr; PhysicsScene* physics = nullptr;
        if (const auto s = ValidatePhysicsSceneCall(user, owner, sceneId, sd, rt, physics); s != SDK::PhysicsStatus::Ok) {
            return s;
        }
        const std::uint32_t detached = rt->GetDestructionSystem().ApplyRadialDamage(
            *rt, physics, ToVec3(worldCenter3), radius, damage, impulse, falloff);
        if (outDetached) *outDetached = detached;
        return SDK::PhysicsStatus::Ok;
    };

    state.PhysicsApi.ApplyDestructiblePointDamage = [](void* user, std::uint64_t owner, SDK::EntityRef target,
                                                       const float* worldPoint3, const float* worldDir3,
                                                       float damage, float impulse, bool* outHit) -> SDK::PhysicsStatus {
        if (!IsFiniteFloat3Local(worldPoint3) || !IsFiniteFloat3Local(worldDir3) || !std::isfinite(damage)) {
            return SDK::PhysicsStatus::InvalidArgument;
        }
        SceneData* sd = nullptr; Scene* rt = nullptr; PhysicsScene* physics = nullptr;
        if (const auto s = ValidatePhysicsSceneCall(user, owner, target.Scene, sd, rt, physics); s != SDK::PhysicsStatus::Ok) {
            return s;
        }
        Entity ent = sd->GetEntityByUUID(UUID(target.Entity));
        if (!ent) return SDK::PhysicsStatus::StaleEntity;
        const bool hit = rt->GetDestructionSystem().ApplyPointDamage(
            *rt, physics, static_cast<entt::entity>(ent), ToVec3(worldPoint3), ToVec3(worldDir3, {0.0f, 1.0f, 0.0f}), damage, impulse);
        if (outHit) *outHit = hit;
        return SDK::PhysicsStatus::Ok;
    };

    state.PhysicsApi.GetDestructibleIntactRatio = [](void* user, std::uint64_t owner, SDK::EntityRef target,
                                                     float* outRatio) -> SDK::PhysicsStatus {
        if (!outRatio) return SDK::PhysicsStatus::InvalidArgument;
        SceneData* sd = nullptr; Scene* rt = nullptr; PhysicsScene* physics = nullptr;
        if (const auto s = ValidatePhysicsSceneCall(user, owner, target.Scene, sd, rt, physics); s != SDK::PhysicsStatus::Ok) {
            return s;
        }
        Entity ent = sd->GetEntityByUUID(UUID(target.Entity));
        if (!ent) return SDK::PhysicsStatus::StaleEntity;
        *outRatio = ent.HasComponent<DestructibleComponent>() ? ent.GetComponent<DestructibleComponent>().RuntimeIntactRatio : 1.0f;
        return SDK::PhysicsStatus::Ok;
    };

    state.PhysicsApi.ResetDestructible = [](void* user, std::uint64_t owner, SDK::EntityRef target,
                                            bool* outReset) -> SDK::PhysicsStatus {
        SceneData* sd = nullptr; Scene* rt = nullptr; PhysicsScene* physics = nullptr;
        if (const auto s = ValidatePhysicsSceneCall(user, owner, target.Scene, sd, rt, physics); s != SDK::PhysicsStatus::Ok) {
            return s;
        }
        Entity ent = sd->GetEntityByUUID(UUID(target.Entity));
        if (!ent) return SDK::PhysicsStatus::StaleEntity;
        const bool reset = rt->GetDestructionSystem().ResetDestructible(*rt, physics, static_cast<entt::entity>(ent));
        if (outReset) *outReset = reset;
        return SDK::PhysicsStatus::Ok;
    };
}

} // namespace Kite::PluginServicesDetail
