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

#pragma once
#include <Kite/SDK/CoreTypes.hpp>
#include <cstdint>
#include <type_traits>

namespace Kite::SDK {
enum class PhysicsStatus : std::uint32_t {
    Ok = 0,
    InvalidArgument = 1,
    UnsupportedVersion = 2,
    WrongThread = 3,
    InactiveScope = 4,
    SceneMismatchOrReloaded = 5,
    StaleEntity = 6,
    NoBody = 7
};

struct PhysicsRayHitPOD {
    std::uint32_t StructSize;
    std::uint32_t Version;
    EntityRef HitEntity;
    float Position[3];
    float Normal[3];
    float Distance;
    std::uint32_t SubShapeIndex;
    std::uint32_t SurfaceTagId;
    std::uint8_t IsTrigger;
    std::uint8_t Reserved[3];
};

struct StaticHeightFieldBodyDescPOD {
    std::uint32_t StructSize;
    std::uint32_t Version;
    float Position[3];
    float Scale[3];
    std::uint32_t SampleCount;
    float MinHeight;
    float MaxHeight;
    float ActiveEdgeCosThreshold;
    const float* Heights;
    std::uint32_t HeightSampleCount;
    const std::uint8_t* HoleMask;
    std::uint32_t HoleQuadCount;
    const std::uint8_t* MaterialIndices;
    std::uint32_t MaterialQuadCount;
    const std::uint32_t* SurfaceTagIds;
    std::uint32_t SurfaceTagCount;
    float Friction;
    float Restitution;
    std::uint8_t LayerIndex;
    std::uint8_t Reserved[3];
    std::uint64_t UserData;
};

struct StaticMeshBodyDescPOD {
    std::uint32_t StructSize;
    std::uint32_t Version;
    float Position[3];
    float RotationWxyz[4];
    const float* VerticesXYZ;
    std::uint32_t VertexCount;
    const std::uint32_t* Indices;
    std::uint32_t IndexCount;
    const std::uint32_t* PerTriangleSurfaceTagIds;
    std::uint32_t TriangleTagCount;
    float ActiveEdgeCosThreshold;
    float Friction;
    float Restitution;
    std::uint8_t LayerIndex;
    std::uint8_t IsTrigger;
    std::uint8_t Reserved[2];
    std::uint64_t UserData;
};

enum class StaticPrimitiveShape : std::uint32_t {
    Capsule = 0,
    Cylinder = 1
};

struct StaticPrimitiveBodyDescPOD {
    std::uint32_t StructSize;
    std::uint32_t Version;
    StaticPrimitiveShape Shape;
    std::uint32_t Reserved0;
    float Position[3];
    float RotationWxyz[4];
    float Radius;
    float HalfHeight;
    float Friction;
    float Restitution;
    std::uint8_t LayerIndex;
    std::uint8_t IsTrigger;
    std::uint8_t Reserved1[2];
    std::uint64_t UserData;
};

struct CookedStaticBodyDescPOD {
    std::uint32_t StructSize;
    std::uint32_t Version;
    const char* AuthoredRef;
    const char* ShapeKindTag;
    float Position[3];
    float RotationWxyz[4];
    float Scale[3];
    float Friction;
    float Restitution;
    std::uint8_t LayerIndex;
    std::uint8_t Reserved[3];
    std::uint64_t UserData;
};

enum class CompoundSubShapeKind : std::uint32_t {
    Box = 0,
    Sphere = 1,
    Capsule = 2,
    Cylinder = 3
};

struct CompoundSubShapePOD {
    std::uint32_t StructSize;
    std::uint32_t Version;
    CompoundSubShapeKind Kind;
    std::uint32_t SubShapeUserData;
    float LocalPosition[3];
    float LocalRotationWxyz[4];
    float HalfExtentsOrDims[3]; // Box: halfXYZ, Sphere: radius in [0], Capsule/Cylinder: halfHeight[0], radius[1]
    float Friction;
    float Restitution;
    std::uint32_t SurfaceTagId;
    std::uint8_t IsTrigger;
    std::uint8_t Reserved[3];
};

struct DynamicCompoundMassDescPOD {
    std::uint32_t StructSize;
    std::uint32_t Version;
    float TotalMassKg;
    float CenterOfMassOffset[3];
    float PrincipalInertiaDiag[3];
    std::uint8_t OverrideInertia;
    std::uint8_t Reserved[3];
};

enum class DynamicJointKind : std::uint32_t {
    Fixed = 0,
    Hinge = 1,
    Slider = 2,
    SixDOF = 3
};

struct DynamicJointDescPOD {
    std::uint32_t StructSize;
    std::uint32_t Version;
    DynamicJointKind Kind;
    std::uint32_t CollideConnected;
    EntityRef EntityA;
    EntityRef EntityB;
    float WorldAnchorA[3];
    float WorldAnchorB[3];
    float AxisA[3];
    float NormalA[3];
    float AxisB[3];
    float NormalB[3];
    std::uint8_t UseLimits;
    std::uint8_t Reserved0[3];
    float LimitMin;
    float LimitMax;
    std::uint8_t MotorMode;
    std::uint8_t Reserved1[3];
    float MotorTargetVelocity;
    float MotorTargetPosition;
    float MaxMotorForceOrTorque;
};

struct AssemblyImpactEventPOD {
    std::uint32_t StructSize;
    std::uint32_t Version;
    EntityRef EntityA;
    EntityRef EntityB;
    float ContactPoint[3];
    float ContactNormal[3];
    float NormalImpulse;
    float RelativeImpactSpeed;
    std::uint32_t SubShapeIndexA;
    std::uint32_t SubShapeIndexB;
    std::uint32_t SurfaceTagA;
    std::uint32_t SurfaceTagB;
};

struct WheelCastRequestPOD {
    std::uint32_t StructSize;
    std::uint32_t Version;
    float Origin[3];
    float Direction[3];
    float MaxDistance;
    float Radius;
    std::uint8_t UseSphereCast;
    std::uint8_t IgnoreTriggers;
    std::uint8_t Reserved[2];
    std::uint32_t LayerMask;
    EntityRef IgnoreEntity;
    std::uint32_t AssemblyGroupId;
};

struct WheelCastResultPOD {
    std::uint32_t StructSize;
    std::uint32_t Version;
    std::uint8_t HasHit;
    std::uint8_t IsTrigger;
    std::uint8_t Reserved[2];
    EntityRef HitEntity;
    float Position[3];
    float Normal[3];
    float Distance;
    float Fraction;
    std::uint32_t SubShapeIndex;
    std::uint32_t SurfaceTagId;
};

struct PhysicsService {
    std::uint32_t StructSize;
    std::uint32_t Version;
    const char* SdkFingerprint;
    void* User;
    PhysicsStatus (*AddForce)(void* user, std::uint64_t owner, EntityRef entity, const float* force3);
    PhysicsStatus (*AddForceAtPosition)(void* user, std::uint64_t owner, EntityRef entity, const float* force3, const float* worldPosition3);
    PhysicsStatus (*AddTorque)(void* user, std::uint64_t owner, EntityRef entity, const float* torque3);
    PhysicsStatus (*AddImpulse)(void* user, std::uint64_t owner, EntityRef entity, const float* impulse3);
    PhysicsStatus (*AddImpulseAtPosition)(void* user, std::uint64_t owner, EntityRef entity, const float* impulse3, const float* worldPosition3);
    PhysicsStatus (*AddAngularImpulse)(void* user, std::uint64_t owner, EntityRef entity, const float* angularImpulse3);
    PhysicsStatus (*MoveKinematic)(void* user, std::uint64_t owner, EntityRef entity, const float* targetPosition3, const float* targetRotationWxyz4, float deltaTime);
    PhysicsStatus (*GetLinearVelocity)(void* user, std::uint64_t owner, EntityRef entity, float* outVelocity3);
    PhysicsStatus (*SetLinearVelocity)(void* user, std::uint64_t owner, EntityRef entity, const float* velocity3);
    PhysicsStatus (*GetAngularVelocity)(void* user, std::uint64_t owner, EntityRef entity, float* outVelocity3);
    PhysicsStatus (*SetAngularVelocity)(void* user, std::uint64_t owner, EntityRef entity, const float* velocity3);
    PhysicsStatus (*CastRay)(void* user, std::uint64_t owner, std::uint64_t sceneId,
                             const float* origin3, const float* direction3, float maxDistance,
                             std::uint32_t layerMask, bool ignoreTriggers,
                             EntityRef ignoreEntity, PhysicsRayHitPOD* outHit, bool* outHasHit);
    PhysicsStatus (*SphereCast)(void* user, std::uint64_t owner, std::uint64_t sceneId,
                                const float* origin3, float radius, const float* direction3, float maxDistance,
                                std::uint32_t layerMask, bool ignoreTriggers,
                                EntityRef ignoreEntity, PhysicsRayHitPOD* outHit, bool* outHasHit);
    PhysicsStatus (*OverlapSphere)(void* user, std::uint64_t owner, std::uint64_t sceneId,
                                   const float* center3, float radius,
                                   std::uint32_t layerMask, bool ignoreTriggers,
                                   EntityRef* outEntities, std::uint32_t maxEntities, std::uint32_t* outCount);
    PhysicsStatus (*CreateStaticHeightFieldBody)(void* user, std::uint64_t owner, std::uint64_t sceneId,
                                                 const StaticHeightFieldBodyDescPOD* desc, std::uint64_t* outBodyId);
    PhysicsStatus (*UpdateStaticHeightFieldRegion)(void* user, std::uint64_t owner, std::uint64_t sceneId,
                                                   std::uint64_t bodyId, const StaticHeightFieldBodyDescPOD* desc,
                                                   std::uint32_t startX, std::uint32_t startZ,
                                                   std::uint32_t sizeX, std::uint32_t sizeZ);
    PhysicsStatus (*CreateStaticMeshBody)(void* user, std::uint64_t owner, std::uint64_t sceneId,
                                          const StaticMeshBodyDescPOD* desc, std::uint64_t* outBodyId);
    PhysicsStatus (*DestroyPluginBody)(void* user, std::uint64_t owner, std::uint64_t sceneId, std::uint64_t bodyId);
    PhysicsStatus (*CreateStaticPrimitiveBody)(void* user, std::uint64_t owner, std::uint64_t sceneId,
                                               const StaticPrimitiveBodyDescPOD* desc, std::uint64_t* outBodyId);
    PhysicsStatus (*CreateCookedStaticBody)(void* user, std::uint64_t owner, std::uint64_t sceneId,
                                            const CookedStaticBodyDescPOD* desc, std::uint64_t* outBodyId);
    PhysicsStatus (*QueueAsyncStaticHeightFieldRegion)(void* user, std::uint64_t owner, std::uint64_t sceneId,
                                                        std::uint64_t bodyId, const StaticHeightFieldBodyDescPOD* desc,
                                                        std::uint32_t startX, std::uint32_t startZ,
                                                        std::uint32_t sizeX, std::uint32_t sizeZ);
    PhysicsStatus (*PumpAsyncHeightFieldPatches)(void* user, std::uint64_t owner, std::uint64_t sceneId,
                                                 std::uint32_t maxApplyPerStep, bool waitForInFlight,
                                                 std::uint32_t* outAppliedCount, std::uint32_t* outPendingCount);
    // M66 modular assembly & batch wheel cast extensions.
    PhysicsStatus (*RebuildDynamicCompoundBody)(void* user, std::uint64_t owner, EntityRef entity,
                                                const CompoundSubShapePOD* subShapes, std::uint32_t subShapeCount,
                                                const DynamicCompoundMassDescPOD* massDesc);
    PhysicsStatus (*SetBodyAssemblyCollisionGroup)(void* user, std::uint64_t owner, EntityRef entity,
                                                   std::uint32_t assemblyGroupId, std::uint32_t subPartIndex);
    PhysicsStatus (*CreateDynamicJoint)(void* user, std::uint64_t owner, std::uint64_t sceneId,
                                        const DynamicJointDescPOD* desc, std::uint64_t* outJointId);
    PhysicsStatus (*DestroyDynamicJoint)(void* user, std::uint64_t owner, std::uint64_t sceneId,
                                         std::uint64_t jointId);
    PhysicsStatus (*DrainAssemblyImpactEvents)(void* user, std::uint64_t owner, std::uint64_t sceneId,
                                               AssemblyImpactEventPOD* outEvents, std::uint32_t maxEvents,
                                               std::uint32_t* outCount);
    PhysicsStatus (*BatchWheelCast)(void* user, std::uint64_t owner, std::uint64_t sceneId,
                                    const WheelCastRequestPOD* requests, WheelCastResultPOD* results,
                                    std::uint32_t count);
    // M70 Destruction 1.0 seam (appended at tail; preserves SDK::Version == 1).
    PhysicsStatus (*ApplyDestructibleRadialDamage)(void* user, std::uint64_t owner, std::uint64_t sceneId,
                                                   const float* worldCenter3, float radius, float damage,
                                                   float impulse, float falloff, std::uint32_t* outDetached);
    PhysicsStatus (*ApplyDestructiblePointDamage)(void* user, std::uint64_t owner, EntityRef target,
                                                  const float* worldPoint3, const float* worldDir3,
                                                  float damage, float impulse, bool* outHit);
    PhysicsStatus (*GetDestructibleIntactRatio)(void* user, std::uint64_t owner, EntityRef target,
                                                float* outRatio);
    PhysicsStatus (*ResetDestructible)(void* user, std::uint64_t owner, EntityRef target, bool* outReset);
};
static_assert(std::is_standard_layout_v<PhysicsRayHitPOD> && std::is_trivially_copyable_v<PhysicsRayHitPOD>);
static_assert(std::is_standard_layout_v<StaticHeightFieldBodyDescPOD> && std::is_trivially_copyable_v<StaticHeightFieldBodyDescPOD>);
static_assert(std::is_standard_layout_v<StaticMeshBodyDescPOD> && std::is_trivially_copyable_v<StaticMeshBodyDescPOD>);
static_assert(std::is_standard_layout_v<StaticPrimitiveBodyDescPOD> && std::is_trivially_copyable_v<StaticPrimitiveBodyDescPOD>);
static_assert(std::is_standard_layout_v<CookedStaticBodyDescPOD> && std::is_trivially_copyable_v<CookedStaticBodyDescPOD>);
static_assert(std::is_standard_layout_v<CompoundSubShapePOD> && std::is_trivially_copyable_v<CompoundSubShapePOD>);
static_assert(std::is_standard_layout_v<DynamicCompoundMassDescPOD> && std::is_trivially_copyable_v<DynamicCompoundMassDescPOD>);
static_assert(std::is_standard_layout_v<DynamicJointDescPOD> && std::is_trivially_copyable_v<DynamicJointDescPOD>);
static_assert(std::is_standard_layout_v<AssemblyImpactEventPOD> && std::is_trivially_copyable_v<AssemblyImpactEventPOD>);
static_assert(std::is_standard_layout_v<WheelCastRequestPOD> && std::is_trivially_copyable_v<WheelCastRequestPOD>);
static_assert(std::is_standard_layout_v<WheelCastResultPOD> && std::is_trivially_copyable_v<WheelCastResultPOD>);
static_assert(std::is_standard_layout_v<PhysicsService> && std::is_trivially_copyable_v<PhysicsService>);
} // namespace Kite::SDK
