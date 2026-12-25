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

namespace Kite::SDK::Contracts {

inline constexpr const char* kTerrainSurfaceInterfaceV1 = "kite.terrain.surface/v1";
inline constexpr const char* kTerrainWorldGridInterfaceV1 = "kite.terrain.worldgrid/v1";
inline constexpr const char* kTerrainFlowmapInterfaceV1 = "kite.terrain.flowmap/v1";
inline constexpr const char* kSplineCurveInterfaceV1 = "kite.spline.curve/v1";
inline constexpr const char* kSplineJunctionInterfaceV1 = "kite.spline.junction/v1";
inline constexpr const char* kSplineNetworkInterfaceV1 = "kite.spline.network/v1";
inline constexpr const char* kWaterSurfaceInterfaceV1 = "kite.water.surface/v1";
inline constexpr const char* kTerrainBasinCarveInterfaceV1 = "kite.terrain.basin_carve/v1";
inline constexpr const char* kWeatherStateInterfaceV1 = "kite.weather.state/v1";
inline constexpr const char* kTerrainModifiedEventTopic = "world.terrain.modified";
inline constexpr const char* kTerrainDeformEventTopic = "world.terrain.deform";
inline constexpr const char* kSplineModifiedEventTopic = "world.spline.modified";
inline constexpr const char* kWaterModifiedEventTopic = "world.water.modified";
inline constexpr const char* kWeatherStateChangedTopic = "world.weather.changed";
inline constexpr const char* kSplineFollowerEventTopic = "world.spline.follower.event";
inline constexpr const char* kFoliageExclusionCorridorTopic = "world.terrain.foliage_exclusion";

struct TerrainSurfaceSampleV1 {
    std::uint32_t StructSize;
    std::uint32_t Version;
    std::uint8_t Found;
    std::uint8_t IsHole;
    std::uint8_t Reserved[2];
    float Height;
    float Normal[3];
    std::uint32_t DominantSurfaceTagId;
    std::uint32_t LayerIndices[4];
    float LayerWeights[4];
    float GroundAlbedoRGB[3];
};
static_assert(std::is_standard_layout_v<TerrainSurfaceSampleV1> &&
              std::is_trivially_copyable_v<TerrainSurfaceSampleV1>);

struct TerrainSurfaceInterfaceV1 {
    std::uint32_t StructSize;
    std::uint32_t Version;
    void* User;
    bool (*SampleSurface)(void* user, std::uint64_t sceneId, float worldX, float worldZ,
        TerrainSurfaceSampleV1* outSample);
};
static_assert(std::is_standard_layout_v<TerrainSurfaceInterfaceV1> &&
              std::is_trivially_copyable_v<TerrainSurfaceInterfaceV1>);

struct TerrainFlowmapSampleV1 {
    std::uint32_t StructSize;
    std::uint32_t Version;
    std::uint8_t Found;
    std::uint8_t Reserved[3];
    float FlowWeight;
    float DepositionWeight;
};
static_assert(std::is_standard_layout_v<TerrainFlowmapSampleV1> &&
              std::is_trivially_copyable_v<TerrainFlowmapSampleV1>);

struct TerrainFlowmapInterfaceV1 {
    std::uint32_t StructSize;
    std::uint32_t Version;
    void* User;
    bool (*SampleFlowmap)(void* user, std::uint64_t sceneId, float worldX, float worldZ,
        TerrainFlowmapSampleV1* outSample);
};
static_assert(std::is_standard_layout_v<TerrainFlowmapInterfaceV1> &&
              std::is_trivially_copyable_v<TerrainFlowmapInterfaceV1>);

struct SplineSampleV1 {
    std::uint32_t StructSize;
    std::uint32_t Version;
    std::uint8_t Valid;
    std::uint8_t ClosedLoop;
    std::uint8_t Reserved[2];
    float Position[3];
    float Tangent[3];
    float Up[3];
    float Right[3];
    float Distance;
    float Width;
    float RollDeg;
    std::uint32_t SurfaceTagId;
};
static_assert(std::is_standard_layout_v<SplineSampleV1> &&
              std::is_trivially_copyable_v<SplineSampleV1>);

struct SplineCurveInterfaceV1 {
    std::uint32_t StructSize;
    std::uint32_t Version;
    void* User;
    bool (*GetTotalLength)(void* user, std::uint64_t sceneId, std::uint64_t entityId, float* outLength);
    bool (*SampleAtDistance)(void* user, std::uint64_t sceneId, std::uint64_t entityId, float distance,
        SplineSampleV1* outSample);
    bool (*ClosestPoint)(void* user, std::uint64_t sceneId, std::uint64_t entityId, const float* worldPos3,
        SplineSampleV1* outSample);
    std::uint32_t (*ListSceneSplines)(void* user, std::uint64_t sceneId,
        std::uint64_t* outEntityIds, std::uint32_t maxCount);
};
static_assert(std::is_standard_layout_v<SplineCurveInterfaceV1> &&
              std::is_trivially_copyable_v<SplineCurveInterfaceV1>);

struct TerrainModifiedEventV1 {
    std::uint32_t StructSize;
    std::uint32_t Version;
    std::uint64_t SceneId;
    float BoundsMin[3];
    float BoundsMax[3];
    std::uint32_t ModificationMask; // bit 0: heights, bit 1: holes, bit 2: splats
    std::uint32_t Reserved;
};
static_assert(std::is_standard_layout_v<TerrainModifiedEventV1> &&
              std::is_trivially_copyable_v<TerrainModifiedEventV1>);

struct TerrainDeformEventV1 {
    std::uint32_t StructSize;
    std::uint32_t Version;
    std::uint64_t SceneId;
    double WorldPositionD[3];
    double PrevWorldPositionD[3];
    float RadiusMeters;
    float DepthDeltaMeters;
    float RimHeightMeters;
    float ScorchOrMudFactor;
    std::uint32_t Kind;  // 0 = Crater, 1 = WheelTrack, 2 = MudSink, 3 = Flatten
    std::uint32_t Flags; // TerrainDeformStampFlagsPOD bitmask
};
static_assert(std::is_standard_layout_v<TerrainDeformEventV1> &&
              std::is_trivially_copyable_v<TerrainDeformEventV1>);

struct SplineModifiedEventV1 {
    std::uint32_t StructSize;
    std::uint32_t Version;
    std::uint64_t SceneId;
    std::uint64_t EntityId;
    float BoundsMin[3];
    float BoundsMax[3];
};
static_assert(std::is_standard_layout_v<SplineModifiedEventV1> &&
              std::is_trivially_copyable_v<SplineModifiedEventV1>);

struct SplineJunctionFootprintV1 {
    std::uint32_t StructSize;
    std::uint32_t Version;
    std::uint8_t Valid;
    std::uint8_t Topology;
    std::uint8_t ArmCount;
    std::uint8_t Reserved;
    float Center[3];
    float Radius;
    float InnerIslandRadius;
    float FilletRadius;
    std::uint32_t SurfaceTagId;
    float ArmDirsXZ[8][2];
    float ArmWidths[8];
    std::uint64_t ArmSplineUUIDs[8];
};
static_assert(std::is_standard_layout_v<SplineJunctionFootprintV1> &&
              std::is_trivially_copyable_v<SplineJunctionFootprintV1>);

struct SplineJunctionInterfaceV1 {
    std::uint32_t StructSize;
    std::uint32_t Version;
    void* User;
    std::uint32_t (*ListSceneJunctions)(void* user, std::uint64_t sceneId,
        std::uint64_t* outEntityIds, std::uint32_t maxCount);
    bool (*GetJunctionFootprint)(void* user, std::uint64_t sceneId, std::uint64_t junctionEntityId,
        SplineJunctionFootprintV1* outFootprint);
};
static_assert(std::is_standard_layout_v<SplineJunctionInterfaceV1> &&
              std::is_trivially_copyable_v<SplineJunctionInterfaceV1>);

struct SplineFollowerEventV1 {
    std::uint32_t StructSize;
    std::uint32_t Version;
    std::uint64_t SceneId;
    std::uint64_t FollowerEntityId;
    std::uint64_t TargetSplineEntityId;
    std::uint32_t EventKind; // 1 = ReachedEnd, 2 = Looped, 3 = PingPongBounced
    float NormalizedProgress;
    float Distance;
};
static_assert(std::is_standard_layout_v<SplineFollowerEventV1> &&
              std::is_trivially_copyable_v<SplineFollowerEventV1>);

struct TerrainWorldGridInterfaceV1 {
    std::uint32_t StructSize;
    std::uint32_t Version;
    void* User;
    bool (*SampleSurfaceD)(void* user, std::uint64_t sceneId, double worldX, double worldZ,
        TerrainSurfaceSampleV1* outSample);
    std::uint32_t (*GetResidentTileCount)(void* user, std::uint64_t sceneId);
    bool (*GetTileOriginD)(void* user, std::uint64_t sceneId, std::int32_t tileX, std::int32_t tileZ,
        double* outOriginXZ2);
};
static_assert(std::is_standard_layout_v<TerrainWorldGridInterfaceV1> &&
              std::is_trivially_copyable_v<TerrainWorldGridInterfaceV1>);

struct FoliageExclusionCorridorV1 {
    std::uint32_t StructSize;
    std::uint32_t Version;
    std::uint64_t SceneId;
    std::uint64_t SourceEntityId;
    float HalfWidthMeters;
    float VerticalClearanceMeters;
    float BoundsMin[3];
    float BoundsMax[3];
};
static_assert(std::is_standard_layout_v<FoliageExclusionCorridorV1> &&
              std::is_trivially_copyable_v<FoliageExclusionCorridorV1>);

struct WaterSurfaceSampleV1 {
    std::uint32_t StructSize;
    std::uint32_t Version;
    std::uint8_t Found;
    std::uint8_t BodyKind; // 0 = Ocean, 1 = Lake, 2 = River, 3 = Volume
    std::uint8_t Reserved[2];
    std::uint32_t Flags;
    double SurfaceHeightD;
    float WaterDepth;
    float FluidDensity;
    float Turbidity;
    float ShoreDistanceMeters;
    float Normal[3];
    float FlowVelocity[3];
    float WaveVelocity[3];
    std::uint64_t WaterEntityUUID;
};
static_assert(std::is_standard_layout_v<WaterSurfaceSampleV1> &&
              std::is_trivially_copyable_v<WaterSurfaceSampleV1>);

struct WaterSurfaceInterfaceV1 {
    std::uint32_t StructSize;
    std::uint32_t Version;
    void* User;
    bool (*SampleWaterSurface)(void* user, std::uint64_t sceneId, double worldX, double worldZ,
        WaterSurfaceSampleV1* outSample);
};
static_assert(std::is_standard_layout_v<WaterSurfaceInterfaceV1> &&
              std::is_trivially_copyable_v<WaterSurfaceInterfaceV1>);

struct WaterModifiedEventV1 {
    std::uint32_t StructSize;
    std::uint32_t Version;
    std::uint64_t SceneId;
    std::uint64_t EntityId;
    float BoundsMin[3];
    float BoundsMax[3];
    std::uint32_t ModificationMask; // bit 0: surface/waves, bit 1: basin/carve, bit 2: optics, bit 3: removed
    std::uint32_t Reserved;
};
static_assert(std::is_standard_layout_v<WaterModifiedEventV1> &&
              std::is_trivially_copyable_v<WaterModifiedEventV1>);

struct WaterBasinPolygonPointV1 {
    float LocalX;
    float LocalZ;
    float ShoreSlopeWidth;
};
static_assert(std::is_standard_layout_v<WaterBasinPolygonPointV1> &&
              std::is_trivially_copyable_v<WaterBasinPolygonPointV1>);

struct WaterBasinCarveRequestV1 {
    std::uint32_t StructSize;
    std::uint32_t Version;
    std::uint64_t SceneId;
    std::uint64_t WaterEntityId;
    double WorldCenterXZ[2];
    double WaterSurfaceY;
    float BasinDepthMeters;
    float DefaultBlendWidth;
    const WaterBasinPolygonPointV1* Points;
    std::uint32_t PointCount;
    std::uint32_t Flags; // bit 0: force re-carve even if locked/unchanged
};
static_assert(std::is_standard_layout_v<WaterBasinCarveRequestV1> &&
              std::is_trivially_copyable_v<WaterBasinCarveRequestV1>);

struct TerrainBasinCarveInterfaceV1 {
    std::uint32_t StructSize;
    std::uint32_t Version;
    void* User;
    bool (*CarveLakeBasin)(void* user, const WaterBasinCarveRequestV1* request);
};
static_assert(std::is_standard_layout_v<TerrainBasinCarveInterfaceV1> &&
              std::is_trivially_copyable_v<TerrainBasinCarveInterfaceV1>);

// Spline Network & Patrol Graph Contract (M60-A1.2)
enum class SplineNetworkBranchMode : std::uint32_t {
    RoundRobin = 0,
    Random = 1,
    ClosestHeading = 2
};

struct SplineNetworkArmV1 {
    std::uint32_t StructSize;
    std::uint32_t Version;
    std::uint64_t SplineEntityUUID;
    std::uint8_t AttachEnd;  // 0 = spline start, 1 = spline end
    std::uint8_t OneWayFlag; // 0 = bidirectional, 1 = outbound/entry restricted per knot 0/end
    std::uint8_t Reserved[6];
    float OutDirXZ[2];
    float Width;
    float SpeedHintMps;
};
static_assert(std::is_standard_layout_v<SplineNetworkArmV1> &&
              std::is_trivially_copyable_v<SplineNetworkArmV1>);

struct SplineWaypointMetaV1 {
    std::uint32_t StructSize;
    std::uint32_t Version;
    std::uint8_t Valid;
    std::uint8_t OneWayFlag;
    std::uint8_t Reserved[2];
    float DwellTimeSec;
    float SpeedHintMps;
};
static_assert(std::is_standard_layout_v<SplineWaypointMetaV1> &&
              std::is_trivially_copyable_v<SplineWaypointMetaV1>);

struct SplineNetworkInterfaceV1 {
    std::uint32_t StructSize;
    std::uint32_t Version;
    void* User;
    bool (*GetSplineEndpoints)(void* user, std::uint64_t sceneId, std::uint64_t splineEntityUUID,
                               std::uint64_t* outStartJunctionUUID, std::uint64_t* outEndJunctionUUID);
    std::uint32_t (*GetJunctionArms)(void* user, std::uint64_t sceneId, std::uint64_t junctionEntityUUID,
                                     SplineNetworkArmV1* outArms, std::uint32_t maxArms,
                                     std::uint32_t* outTotalCount);
    bool (*GetNextPatrolSegment)(void* user, std::uint64_t sceneId, std::uint64_t currentSplineUUID,
                                 std::uint8_t atEnd, SplineNetworkBranchMode branchMode,
                                 std::uint32_t seedOrCounter,
                                 std::uint64_t* outNextSplineUUID, std::uint8_t* outNextAtEnd,
                                 std::uint64_t* outViaJunctionUUID);
    bool (*GetKnotPatrolMeta)(void* user, std::uint64_t sceneId, std::uint64_t splineEntityUUID,
                              std::uint32_t knotIndex, SplineWaypointMetaV1* outMeta);
};
static_assert(std::is_standard_layout_v<SplineNetworkInterfaceV1> &&
              std::is_trivially_copyable_v<SplineNetworkInterfaceV1>);

// Dynamic Weather & Time-of-Day Contract (M62)
struct WeatherStateSampleV1 {
    std::uint32_t StructSize;
    std::uint32_t Version;
    float TimeOfDayHours;
    float RainIntensity;
    float SnowIntensity;
    float WindSpeed;
    float WindDirection[3];
    float Wetness;
    float PuddleAmount;
    float SnowCoverage;
    float LightningFlash;
    float ShelterFactor;
    std::uint32_t ActivePreset;
    std::uint8_t Valid;
    std::uint8_t IsSheltered;
    std::uint8_t Reserved[2];
};
static_assert(std::is_standard_layout_v<WeatherStateSampleV1> &&
              std::is_trivially_copyable_v<WeatherStateSampleV1>);

struct WeatherStateChangedEventV1 {
    std::uint32_t StructSize;
    std::uint32_t Version;
    std::uint64_t SceneId;
    std::uint32_t ActivePreset;
    std::uint32_t TargetPreset;
    float TimeOfDayHours;
    float RainIntensity;
    float SnowIntensity;
    float WindSpeed;
    float LightningFlash;
    std::uint8_t IsLightningStrike;
    std::uint8_t Reserved[3];
};
static_assert(std::is_standard_layout_v<WeatherStateChangedEventV1> &&
              std::is_trivially_copyable_v<WeatherStateChangedEventV1>);

struct WeatherStateInterfaceV1 {
    std::uint32_t StructSize;
    std::uint32_t Version;
    void* User;
    bool (*QueryGlobalState)(void* user, std::uint64_t sceneId, WeatherStateSampleV1* outSample);
    bool (*QueryStateAtPosition)(void* user, std::uint64_t sceneId, const float* worldPos3,
                                 WeatherStateSampleV1* outSample);
    bool (*IsPositionSheltered)(void* user, std::uint64_t sceneId, const float* worldPos3,
                                float* outShelterFactor);
};
static_assert(std::is_standard_layout_v<WeatherStateInterfaceV1> &&
              std::is_trivially_copyable_v<WeatherStateInterfaceV1>);

// Modular Vehicle & In-Game Contraption System Contract (M66)
inline constexpr const char* kVehicleAssemblyInterfaceV1 = "kite.vehicle.assembly/v1";
inline constexpr const char* kVehicleTopologyChangedTopic = "world.vehicle.topology_changed";

enum class VehiclePlacementValidity : std::uint32_t {
    Valid = 0,
    NoCompatibleSocket = 1,
    ClearanceBlocked = 2,
    DriveshaftAngleExceeded = 3,
    DriveshaftLengthExceeded = 4,
    InvalidEntity = 5
};

struct VehicleSocketSnapResultV1 {
    std::uint32_t StructSize;
    std::uint32_t Version;
    std::uint8_t Found;
    std::uint8_t Reserved[3];
    VehiclePlacementValidity Validity;
    std::uint64_t TargetPartEntity;
    std::uint64_t TargetSocketIdHash;
    float GhostPosition[3];
    float GhostRotationWxyz[4];
    float SnapDistance;
};
static_assert(std::is_standard_layout_v<VehicleSocketSnapResultV1> &&
              std::is_trivially_copyable_v<VehicleSocketSnapResultV1>);

struct VehicleControlInputV1 {
    std::uint32_t StructSize;
    std::uint32_t Version;
    float Throttle;
    float Brake;
    float Steer;
    float Handbrake;
    float Clutch;
    std::int32_t RequestedGear;
    float AuxChannels[8];
};
static_assert(std::is_standard_layout_v<VehicleControlInputV1> &&
              std::is_trivially_copyable_v<VehicleControlInputV1>);

struct VehicleAssemblyTelemetryV1 {
    std::uint32_t StructSize;
    std::uint32_t Version;
    std::uint8_t Valid;
    std::uint8_t IsDetrackedAny;
    std::uint8_t Reserved[2];
    std::uint32_t PartCount;
    std::uint32_t TopologyRevision;
    float TotalMassKg;
    float CenterOfMass[3];
    float SpeedMps;
    float EngineRpm;
    std::int32_t CurrentGear;
    float FuelFraction;
    float BatteryFraction;
};
static_assert(std::is_standard_layout_v<VehicleAssemblyTelemetryV1> &&
              std::is_trivially_copyable_v<VehicleAssemblyTelemetryV1>);

struct VehicleAeroTelemetryV1 {
    std::uint32_t StructSize;
    std::uint32_t Version;
    std::uint8_t Valid;
    std::uint8_t HasFixedWing;
    std::uint8_t HasRotor;
    std::uint8_t IsStallingAny;
    float CenterOfLift[3];
    float MeanAerodynamicChord;
    float StaticPitchMargin; // (CoM.z - CoL.z) / MAC (positive = nose-stable when CoL aft of CoM)
    float TotalWingAreaM2;
    float WingLoadingKgM2;
    float RotorDiskLoadingKgM2;
    float EstimatedStallSpeedMps;
    std::uint32_t ActiveFcsMode;
};
static_assert(std::is_standard_layout_v<VehicleAeroTelemetryV1> &&
              std::is_trivially_copyable_v<VehicleAeroTelemetryV1>);

struct VehicleTopologyChangedEventV1 {
    std::uint32_t StructSize;
    std::uint32_t Version;
    std::uint64_t SceneId;
    std::uint64_t AssemblyRootEntity;
    std::uint64_t AffectedPartEntity;
    std::uint32_t ChangeKind; // 0=Attach, 1=Detach, 2=Shear, 3=Wire, 4=Unwire
    std::uint32_t TopologyRevision;
};
static_assert(std::is_standard_layout_v<VehicleTopologyChangedEventV1> &&
              std::is_trivially_copyable_v<VehicleTopologyChangedEventV1>);

struct VehicleAssemblyInterfaceV1 {
    std::uint32_t StructSize;
    std::uint32_t Version;
    void* User;
    bool (*FindNearestCompatibleSocket)(void* user, std::uint64_t sceneId,
                                        std::uint64_t assemblyRootEntity,
                                        std::uint64_t loosePartEntity,
                                        const float* worldHintPos3,
                                        float maxSnapRadius,
                                        VehicleSocketSnapResultV1* outResult);
    bool (*ValidatePartPlacement)(void* user, std::uint64_t sceneId,
                                  std::uint64_t assemblyRootEntity,
                                  std::uint64_t loosePartEntity,
                                  const float* candidatePos3,
                                  const float* candidateRotWxyz4,
                                  VehiclePlacementValidity* outValidity);
    bool (*AttachModularPart)(void* user, std::uint64_t sceneId,
                              std::uint64_t assemblyRootEntity,
                              std::uint64_t parentPartEntity,
                              std::uint64_t loosePartEntity,
                              std::uint64_t socketIdHash,
                              const float* localOffset3,
                              const float* localRotWxyz4);
    bool (*DetachModularPart)(void* user, std::uint64_t sceneId,
                              std::uint64_t assemblyRootEntity,
                              std::uint64_t partEntity);
    bool (*ConnectMechanicalPort)(void* user, std::uint64_t sceneId,
                                  std::uint64_t sourceEntity,
                                  std::uint64_t targetEntity,
                                  std::uint32_t portSlot);
    bool (*DisconnectMechanicalPort)(void* user, std::uint64_t sceneId,
                                     std::uint64_t sourceEntity,
                                     std::uint64_t targetEntity);
    bool (*SetVehicleControlInput)(void* user, std::uint64_t sceneId,
                                   std::uint64_t assemblyRootEntity,
                                   const VehicleControlInputV1* input);
    bool (*GetVehicleAssemblyTelemetry)(void* user, std::uint64_t sceneId,
                                        std::uint64_t assemblyRootEntity,
                                        VehicleAssemblyTelemetryV1* outTelemetry);
    bool (*SaveContraptionBlueprint)(void* user, std::uint64_t sceneId,
                                     std::uint64_t assemblyRootEntity,
                                     char* outTextBuf, std::uint32_t maxBufBytes,
                                     std::uint32_t* outWrittenBytes);
    bool (*SpawnContraptionBlueprint)(void* user, std::uint64_t sceneId,
                                      const char* blueprintText, std::uint32_t textBytes,
                                      const float* spawnPos3, const float* spawnRotWxyz4,
                                      std::uint64_t* outAssemblyRootEntity);
    bool (*GetVehicleAeroTelemetry)(void* user, std::uint64_t sceneId,
                                    std::uint64_t assemblyRootEntity,
                                    VehicleAeroTelemetryV1* outAeroTelemetry);
};
inline constexpr std::uint32_t kVehicleAssemblyInterfaceV1CoreSize =
    static_cast<std::uint32_t>(offsetof(VehicleAssemblyInterfaceV1, GetVehicleAeroTelemetry));
static_assert(std::is_standard_layout_v<VehicleAssemblyInterfaceV1> &&
              std::is_trivially_copyable_v<VehicleAssemblyInterfaceV1>);

} // namespace Kite::SDK::Contracts
