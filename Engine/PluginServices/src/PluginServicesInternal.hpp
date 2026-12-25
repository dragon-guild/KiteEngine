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
#include <Kite/PluginServices.hpp>
#include "PluginSDKConfig.hpp"
#include <Kite/Scene.hpp>
#include <Kite/SceneExtension.hpp>
#include <Kite/SceneNavigationBridge.hpp>
#include <Kite/WindField.hpp>
#include <Kite/Navigation/NavigationWorld.hpp>
#include <Kite/NavigationComponents.hpp>
#include <Kite/ScenePhysicsBridge.hpp>
#include <Kite/SceneSignificance.hpp>
#include <Kite/SceneTransactionHistory.hpp>
#include <Kite/Entity.hpp>
#include <Kite/Components.hpp>
#include <Kite/PhysicsComponents.hpp>
#include <Kite/ExtensionDocument.hpp>
#include <Kite/SceneDataDocument.hpp>
#include <Kite/PrefabSerializer.hpp>
#include <Kite/FileSystem.hpp>
#include <Kite/Project.hpp>
#include <Kite/JobSystem.hpp>
#include <Kite/Log.hpp>
#include <Kite/MemoryTelemetry.hpp>
#include <Kite/Profiler.hpp>
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstring>
#include <deque>
#include <map>
#include <memory>
#include <shared_mutex>
#include <string>
#include <string_view>
#include <thread>
#include <tuple>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace Kite::PluginServicesDetail {

using Registry = PluginRuntime::RegistrationRegistry;
inline constexpr const char* ExtensionKey = kNativePluginsExtensionKey;
inline constexpr std::uint64_t kPluginSceneExtensionTag = 0x4B495445504C474Eull; // "KITEPLGN"
inline const std::string& ExtensionKeyString() {
    static const std::string kKey(ExtensionKey);
    return kKey;
}

template<class F>
inline bool Checked(F&& operation) noexcept {
    try {
        return operation();
    } catch (...) {
        return false;
    }
}

struct CallbackScope {
    int& Depth;
    explicit CallbackScope(int& depth) : Depth(depth) { ++Depth; }
    ~CallbackScope() { --Depth; }
};

struct StoredEnumEntry {
    std::string Name;
    std::int64_t Value = 0;
};

struct StoredPropertyField {
    std::string Name;
    std::string DisplayName;
    std::string Category;
    std::string Tooltip;
    std::string AssetKindFilter;
    SDK::PropertyKind Kind = SDK::PropertyKind::Bool;
    std::uint32_t Flags = 0u;
    std::uint32_t ByteOffset = 0u;
    std::uint32_t ByteSize = 0u;
    float MinValue = 0.0f;
    float MaxValue = 0.0f;
    float Step = 0.1f;
    bool HasBounds = false;
    std::vector<StoredEnumEntry> EnumEntries;
};

struct StoredComponentSchema {
    std::uint32_t Version = 0u;
    std::uint32_t ComponentByteSize = 0u;
    std::vector<StoredPropertyField> Fields;
};

struct NativeType {
    std::shared_ptr<void> Code;
    SDK::ComponentType Hooks{};
    std::string Id;
    std::string PluginId;
    std::uint64_t PluginGroupId = 0;
    std::uint64_t Owner = 0;
    SDK::ComponentTypeHandle Handle = SDK::kInvalidComponentTypeHandle;
    std::int32_t ExecutionOrder = 0;
    std::shared_ptr<StoredComponentSchema> StoredSchema;
    std::uint64_t CodecOwnerId = 0;
    bool ReflectionRegistered = false;
    bool Active = true;
    bool OwnsUser = false;
    ~NativeType() {
        if (OwnsUser && Hooks.User && Hooks.DestroyUser) {
            Checked([&] { Hooks.DestroyUser(Hooks.User); return true; });
        }
    }
};

struct TypeBucket {
    struct UuidSlot {
        std::uint64_t Uuid = 0ull;
        void* Instance = nullptr;
    };
    std::shared_ptr<NativeType> Type;
    std::vector<void*> Instances;
    std::vector<SDK::EntityRef> Entities;
    std::vector<entt::entity> Handles;
    std::size_t ActiveCount = 0;
    std::unordered_map<entt::entity, std::uint32_t> EntityToSlot;
    std::vector<UuidSlot> UuidIndex;
    std::uint32_t UuidIndexMask = 0u;
    static std::uint32_t HashUuidSlot(std::uint64_t uuid) noexcept {
        uuid ^= uuid >> 30u;
        uuid *= 0xbf58476d1ce4e5b9ull;
        uuid ^= uuid >> 27u;
        uuid *= 0x94d049bb133111ebull;
        uuid ^= uuid >> 31u;
        return static_cast<std::uint32_t>(uuid);
    }
    void InsertUuid(std::uint64_t uuid, void* instance) {
        if (uuid == 0ull) return;
        if (UuidIndex.empty() || Instances.size() * 2u >= UuidIndex.size()) {
            const std::size_t newCap = UuidIndex.empty() ? 16u : UuidIndex.size() * 2u;
            std::vector<UuidSlot> table(newCap);
            const std::uint32_t newMask = static_cast<std::uint32_t>(newCap - 1u);
            for (const auto& entry : UuidIndex) {
                if (entry.Uuid == 0ull) continue;
                std::uint32_t pos = HashUuidSlot(entry.Uuid) & newMask;
                while (table[pos].Uuid != 0ull) pos = (pos + 1u) & newMask;
                table[pos] = entry;
            }
            UuidIndex.swap(table);
            UuidIndexMask = newMask;
        }
        std::uint32_t pos = HashUuidSlot(uuid) & UuidIndexMask;
        while (UuidIndex[pos].Uuid != 0ull) {
            if (UuidIndex[pos].Uuid == uuid) {
                UuidIndex[pos].Instance = instance;
                return;
            }
            pos = (pos + 1u) & UuidIndexMask;
        }
        UuidIndex[pos] = {uuid, instance};
    }
    void EraseUuid(std::uint64_t uuid) noexcept {
        if (uuid == 0ull || UuidIndex.empty()) return;
        const std::uint32_t mask = UuidIndexMask;
        std::uint32_t pos = HashUuidSlot(uuid) & mask;
        while (UuidIndex[pos].Uuid != 0ull) {
            if (UuidIndex[pos].Uuid == uuid) {
                std::uint32_t empty = pos;
                std::uint32_t cur = (pos + 1u) & mask;
                while (UuidIndex[cur].Uuid != 0ull) {
                    const std::uint32_t home = HashUuidSlot(UuidIndex[cur].Uuid) & mask;
                    if (((cur - home) & mask) >= ((cur - empty) & mask)) {
                        UuidIndex[empty] = UuidIndex[cur];
                        empty = cur;
                    }
                    cur = (cur + 1u) & mask;
                }
                UuidIndex[empty] = {};
                return;
            }
            pos = (pos + 1u) & mask;
        }
    }
    void* FindByUuid(std::uint64_t uuid) const noexcept {
        if (uuid == 0ull || UuidIndex.empty()) return nullptr;
        const std::uint32_t mask = UuidIndexMask;
        const UuidSlot* data = UuidIndex.data();
        std::uint32_t pos = HashUuidSlot(uuid) & mask;
        while (data[pos].Uuid != 0ull) {
            if (data[pos].Uuid == uuid) return data[pos].Instance;
            pos = (pos + 1u) & mask;
        }
        return nullptr;
    }
    ~TypeBucket() {
        while (!Instances.empty()) {
            const std::size_t idx = Instances.size() - 1;
            const bool wasStarted = idx < ActiveCount;
            void* data = Instances.back();
            const SDK::EntityRef ref = Entities.back();
            Instances.pop_back();
            Entities.pop_back();
            Handles.pop_back();
            if (wasStarted) --ActiveCount;
            if (wasStarted && Type && Type->Hooks.Stop) {
                Checked([&] { Type->Hooks.Stop(Type->Hooks.User, data, ref); return true; });
            }
            if (data && Type && Type->Hooks.Destroy) {
                Checked([&] { Type->Hooks.Destroy(Type->Hooks.User, data); return true; });
            }
        }
    }
};

struct StoredDebugLine {
    std::array<float, 3> From, To;
    std::array<float, 4> Color;
    std::uint16_t ChannelIndex = 0;
    bool DepthTest = true;
};

struct OwnerDebugBucket {
    std::shared_ptr<void> CodeLease;
    std::vector<std::string> Channels;
    std::vector<StoredDebugLine> Lines;
};

struct StoredProceduralProxy {
    std::uint64_t ProxyId = 0;
    std::uint64_t ContentRevision = 1;
    std::uint64_t EntityHandle = 0;
    std::array<float, 3> Position{0.0f, 0.0f, 0.0f};
    std::array<float, 4> RotationWxyz{1.0f, 0.0f, 0.0f, 0.0f};
    std::array<float, 3> Scale{1.0f, 1.0f, 1.0f};
    std::array<float, 3> LocalBoundsMin{0.0f, 0.0f, 0.0f};
    std::array<float, 3> LocalBoundsMax{0.0f, 0.0f, 0.0f};
    bool UseEntityTransform = false;
    bool Visible = true;
    bool CastsShadows = true;
    std::string MaterialPath;
    std::vector<ExtensionProceduralScalarOverride> ScalarOverrides;
    std::vector<ExtensionProceduralTextureBinding> TextureBindings;
    std::array<ExtensionProceduralLODLevel, 4> LODs;
    std::uint32_t LODCount = 0;
};

struct StoredProceduralTexture {
    std::uint64_t TextureId = 0;
    std::uint64_t ContentRevision = 1;
    std::uint64_t LastUpdateSeq = 0;
    std::uint32_t Width = 0;
    std::uint32_t Height = 0;
    std::uint32_t ArrayLayers = 1;
    bool IsTextureArray = false;
    bool FromAssets = false;
    ExtensionProceduralTextureFormat Format = ExtensionProceduralTextureFormat::RGBA8_UNORM;
    bool SRGB = false;
    std::shared_ptr<std::vector<std::uint8_t>> MutablePixels;
    std::shared_ptr<const std::vector<std::uint8_t>> Pixels;
    std::vector<ExtensionProceduralTextureSubrect> RecentSubrects;
    std::vector<std::string> AssetPaths;
};

struct PendingTextureStagingSlice {
    std::uint64_t SliceHandle = 0;
    std::uint64_t TextureId = 0;
    std::uint32_t Layer = 0;
    std::uint32_t X = 0;
    std::uint32_t Y = 0;
    std::uint32_t Width = 0;
    std::uint32_t Height = 0;
    std::uint32_t RowPitchBytes = 0;
    std::uint32_t BytesPerPixel = 0;
    std::shared_ptr<void> CodeLease;
    std::shared_ptr<std::vector<std::uint8_t>> Buffer;
};

struct StoredInstancedBatch {
    std::uint64_t BatchId = 0;
    std::uint64_t ContentRevision = 1;
    std::array<float, 3> BoundsMin{0.0f, 0.0f, 0.0f};
    std::array<float, 3> BoundsMax{0.0f, 0.0f, 0.0f};
    ExtensionFoliageShadowPolicy ShadowPolicy = ExtensionFoliageShadowPolicy::Full;
    bool Visible = true;
    bool EnableNanite = true;
    float CullDistance = 250.0f;
    float ScaleToZeroStart = 200.0f;
    float DitherTransitionWidth = 8.0f;
    std::string SpeciesId;
    std::string MaterialPath;
    std::array<std::string, 4> MeshPaths{};
    std::array<float, 4> LODDistances{25.0f, 75.0f, 150.0f, 250.0f};
    std::uint32_t LODCount = 1;
    std::string ImpostorAlbedoPath;
    std::string ImpostorNormalPath;
    std::string ImpostorDepthPath;
    std::array<ExtensionProceduralLODLevel, 4> InlineLODs;
    std::uint32_t InlineLODCount = 0;
    std::shared_ptr<std::vector<ExtensionFoliageInstancePOD>> Instances;
    std::vector<std::uint64_t> VisibilityBitmask;
};

struct StoredFoliageBendStamp {
    std::uint64_t StampId = 0;
    std::array<float, 3> Position{0.0f, 0.0f, 0.0f};
    float Radius = 1.0f;
    std::array<float, 3> Velocity{0.0f, 0.0f, 0.0f};
    float Strength = 1.0f;
};

struct StoredVirtualGeometryTile {
    std::uint64_t TileId = 0;
    std::int32_t TileX = 0;
    std::int32_t TileZ = 0;
    std::uint64_t ContentRevision = 1;
    ExtensionVirtualGeometryTileMode Mode = ExtensionVirtualGeometryTileMode::NaniteVirtualTile;
    std::uint32_t Flags = 0u;
    std::array<double, 3> WorldOriginD{0.0, 0.0, 0.0};
    std::array<float, 3> LocalBoundsMin{0.0f, 0.0f, 0.0f};
    std::array<float, 3> LocalBoundsMax{0.0f, 0.0f, 0.0f};
    std::int32_t QuantizeStepShift = -13;
    std::uint32_t GridWidth = 0;
    std::uint32_t GridDepth = 0;
    std::string MaterialPath;
    std::string CookedVPAGVfsPath;
    std::shared_ptr<const std::vector<std::uint8_t>> CookedVPAGBytes;
    std::shared_ptr<const std::vector<std::uint8_t>> CookedCDAGBytes;
    std::shared_ptr<const std::vector<ExtensionProceduralVertex>> InlineVertices;
    std::shared_ptr<const std::vector<std::uint32_t>> InlineIndices;
    std::shared_ptr<const std::vector<std::uint8_t>> LockedVertexMask;
    std::vector<ExtensionProceduralScalarOverride> ScalarOverrides;
    std::vector<ExtensionProceduralTextureBinding> TextureBindings;
};

struct StoredVirtualSplatPage {
    std::int32_t TileX = 0;
    std::int32_t TileZ = 0;
    std::uint64_t ContentRevision = 1;
    std::uint32_t PageResolution = 0;
    std::uint32_t Flags = 0;
    std::shared_ptr<const std::vector<std::uint8_t>> Splat0RGBA;
    std::shared_ptr<const std::vector<std::uint8_t>> Splat1RGBA;
};

struct StoredWaterBody {
    std::uint64_t WaterId = 0;
    std::uint64_t EntityHandle = 0;
    std::uint64_t MeshProxyId = 0;
    std::uint64_t ContentRevision = 1;
    ExtensionWaterBodyKind Kind = ExtensionWaterBodyKind::Ocean;
    std::uint32_t Flags = 0u;
    std::array<double, 3> WorldOriginD{0.0, 0.0, 0.0};
    std::array<float, 3> BoundsMin{0.0f, 0.0f, 0.0f};
    std::array<float, 3> BoundsMax{0.0f, 0.0f, 0.0f};
    float SwellAmplitude = 0.85f;
    float SwellWavelength = 42.0f;
    float SwellSteepness = 0.55f;
    float Choppiness = 0.65f;
    float WindCoupling = 1.0f;
    float WindDirectionDeg = 35.0f;
    std::uint32_t WaveOctaves = 6u;
    float ClipmapRadiusMeters = 32768.0f;
    float ClipmapBaseCellMeters = 0.15f;
    std::uint32_t ClipmapRingCount = 10u;
    float DepthMeters = 12.0f;
    float ShorelineWidth = 1.5f;
    float FlowSpeed = 0.0f;
    float FluidDensity = 1000.0f;
    std::array<float, 3> AbsorptionRGB{0.35f, 0.09f, 0.05f};
    std::array<float, 3> ScatterRGB{0.02f, 0.14f, 0.18f};
    float Turbidity = 0.18f;
    float SubsurfaceStrength = 0.65f;
    float IndexOfRefraction = 1.333f;
    float RefractionDistortion = 0.35f;
    float NormalStrength = 1.0f;
    float Roughness = 0.04f;
    float FoamDepthFadeMeters = 1.2f;
    float FoamCrestThreshold = 0.55f;
    float CausticsIntensity = 1.0f;
    float ShorelineWetnessHeight = 0.45f;
    std::string MaterialPath;
};

struct StoredWaterWakeStamp {
    std::uint64_t StampId = 0;
    std::array<double, 3> WorldPositionD{0.0, 0.0, 0.0};
    float RadiusMeters = 1.0f;
    std::array<float, 2> VelocityXZ{0.0f, 0.0f};
    float Strength = 1.0f;
    float TurbidityDeposit = 0.0f;
    std::uint32_t Flags = 0u;
};

struct StoredTerrainClipmap {
    std::uint64_t ClipmapId = 0;
    std::uint64_t EntityHandle = 0;
    std::uint64_t ContentRevision = 1;
    std::uint32_t Flags = 0u;
    std::uint32_t ClipmapRings = 8u;
    std::uint64_t HeightmapAtlasTexId = 0u;
    std::uint64_t Splat0AtlasTexId = 0u;
    std::uint64_t Splat1AtlasTexId = 0u;
    std::uint64_t HoleMaskTexId = 0u;
    std::uint64_t AlbedoArrayTexId = 0u;
    std::uint64_t NormalArrayTexId = 0u;
    std::uint64_t ORMArrayTexId = 0u;
    std::array<double, 3> WorldOriginD{0.0, 0.0, 0.0};
    std::array<float, 3> BoundsMin{0.0f, 0.0f, 0.0f};
    std::array<float, 3> BoundsMax{0.0f, 0.0f, 0.0f};
    float SpacingMeters = 2.0f;
    float BaseCellMeters = 0.5f;
    float ClipmapRadiusMeters = 16384.0f;
    float ElevationMeters = 0.0f;
    float MinHeightMeters = -500.0f;
    float MaxHeightMeters = 2000.0f;
    std::uint32_t TileVertsPerSide = 129u;
    std::uint32_t AtlasGridTilesX = 1u;
    std::uint32_t AtlasGridTilesZ = 1u;
    std::uint32_t AtlasTexWidth = 1u;
    std::uint32_t AtlasTexHeight = 1u;
    float DeformGridMeters = 128.0f;
    std::uint32_t DeformResolution = 1024u;
    float CollisionDeformThreshold = 0.15f;
    float RTProxyRadiusMeters = 192.0f;
    std::uint32_t LayerCount = 1u;
    std::string MaterialPath;
    std::array<float, 8> LayerTiling{0.25f, 0.25f, 0.25f, 0.25f, 0.25f, 0.25f, 0.25f, 0.25f};
    float POMHeightScale = 0.05f;
};

struct StoredTerrainDeformStamp {
    std::uint64_t StampId = 0;
    std::array<double, 3> WorldPositionD{0.0, 0.0, 0.0};
    std::array<double, 3> PrevWorldPositionD{0.0, 0.0, 0.0};
    float RadiusMeters = 2.0f;
    float DepthDeltaMeters = -0.8f;
    float RimHeightMeters = 0.2f;
    float ScorchOrMudFactor = 0.8f;
    ExtensionTerrainDeformKind Kind = ExtensionTerrainDeformKind::Crater;
    std::uint32_t Flags = 0u;
};

struct OwnerProceduralBucket {
    std::shared_ptr<void> CodeLease;
    std::unordered_map<std::uint64_t, StoredProceduralProxy> Proxies;
    std::unordered_map<std::uint64_t, StoredProceduralTexture> Textures;
    std::unordered_map<std::uint64_t, StoredInstancedBatch> InstancedBatches;
    std::vector<StoredFoliageBendStamp> BendStamps;
    std::unordered_map<std::uint64_t, StoredVirtualGeometryTile> VirtualGeometryTiles;
    std::unordered_map<std::uint64_t, StoredVirtualSplatPage> VirtualSplatPages;
    std::unordered_map<std::uint64_t, StoredWaterBody> WaterBodies;
    std::vector<StoredWaterWakeStamp> WaterWakeStamps;
    std::unordered_map<std::uint64_t, StoredTerrainClipmap> TerrainClipmaps;
    std::vector<StoredTerrainDeformStamp> TerrainDeformStamps;
    std::unordered_set<std::uint64_t> TriggeredDebrisHashes;
    std::deque<std::uint64_t> TriggeredDebrisOrder;
    std::uint64_t NextStagingSliceHandle = 1;
    std::unordered_map<std::uint64_t, PendingTextureStagingSlice> ActiveStagingSlices;
    std::vector<std::shared_ptr<std::vector<std::uint8_t>>> StagingRecyclePool;
};

// EnTT owns one host-compiled wrapper pool storing non-owning TypeBucket*
// pointers for O(k) per-entity access; PluginScene owns the SoA TypeBuckets.
struct NativeComponents { std::vector<TypeBucket*> Buckets; };

struct OwnerContext {
    std::shared_ptr<void> Code;
    OperationOwner Completions;
    std::string PluginId;
    std::uint64_t PluginGroupId = 0;
    std::atomic<bool> Active{true};
    bool Initialized = false;
};

struct PluginJob {
    std::shared_ptr<void> Code;
    JobHandle Handle;
    std::uint64_t Owner = 0, Scene = 0;
    bool Posted = false;
    std::atomic<bool> Succeeded{false};
    void (*Complete)(void*) = nullptr;
    void (*Destroy)(void*) = nullptr;
    void* Data = nullptr;
    ~PluginJob() { if (Destroy) Checked([&] { Destroy(Data); return true; }); }
};

struct PluginOwnedPhysicsBody {
    std::uint64_t SceneId = 0;
    PhysicsBodyHandle Handle{};
};

struct PluginOwnedPhysicsJoint {
    std::uint64_t SceneId = 0;
    PhysicsConstraintHandle Handle{};
};

struct PluginBusInterfaceEntry {
    std::uint64_t Owner = 0;
    std::shared_ptr<void> CodeLease;
    const void* VTablePtr = nullptr;
    std::uint32_t StructSize = 0;
};

struct PluginBusSubscriptionEntry {
    std::uint64_t SubscriptionId = 0;
    std::uint64_t Owner = 0;
    std::shared_ptr<void> CodeLease;
    std::string Topic;
    SDK::PluginEventCallback Callback = nullptr;
    void* SubscriberUser = nullptr;
};

struct RegisteredViewportTool {
    std::uint64_t Owner = 0;
    std::shared_ptr<void> CodeLease;
    std::string ToolId;
    std::string DisplayName;
    SDK::ViewportToolCallbacksPOD Callbacks{};
    bool Active = true;
    ~RegisteredViewportTool() {
        Active = false;
        if (Callbacks.User && Callbacks.DestroyUser) {
            Checked([&] { Callbacks.DestroyUser(Callbacks.User); return true; });
        }
        Callbacks.User = nullptr;
        Callbacks.DestroyUser = nullptr;
        CodeLease.reset();
    }
};

struct RegisteredEditorPanel {
    std::uint64_t Owner = 0;
    std::shared_ptr<void> CodeLease;
    std::string PanelId;
    std::string Title;
    std::string ShortLabel;
    std::string IconName;
    std::string Tooltip;
    std::string LinkedViewportToolId;
    std::string TargetComponentTypeId;
    SDK::EditorPanelDescPOD Desc{};
    bool Open = false;
    mutable std::uint64_t LastTargetEntityUUID = 0;
    bool Active = true;
    ~RegisteredEditorPanel() {
        Active = false;
        if (Desc.User && Desc.DestroyUser) {
            Checked([&] { Desc.DestroyUser(Desc.User); return true; });
        }
        Desc.User = nullptr;
        Desc.DestroyUser = nullptr;
        CodeLease.reset();
    }
};

struct RegisteredEntityTemplate {
    std::uint64_t Owner = 0;
    std::shared_ptr<void> CodeLease;
    std::string TemplateId;
    std::string DisplayName;
    std::string Category;
    std::string IconName;
    std::string ComponentTypeId;
    std::string ActivatePanelId;
    std::array<float, 3> DefaultPosition{0.0f, 0.0f, 0.0f};
    std::int32_t SortOrder = 0;
    bool Active = true;
    ~RegisteredEntityTemplate() {
        Active = false;
        CodeLease.reset();
    }
};

struct RegisteredPluginIcon {
    std::uint64_t Owner = 0;
    std::shared_ptr<void> CodeLease;
    std::string IconName;
    std::string SvgContent;
    bool Active = true;
    ~RegisteredPluginIcon() {
        Active = false;
        CodeLease.reset();
    }
};

struct PluginUndoEntry {
    std::weak_ptr<PluginServiceSession::State> State;
    std::uint64_t Owner = 0;
    std::shared_ptr<void> CodeLease;
    void* Data = nullptr;
    bool (*Undo)(void*) = nullptr;
    bool (*Redo)(void*) = nullptr;
    void (*Destroy)(void*) = nullptr;
    bool Disarmed = false;

    void DisarmAndDestroy() {
        if (Disarmed) return;
        Disarmed = true;
        if (Destroy) {
            Checked([&] { Destroy(Data); return true; });
        }
        Data = nullptr;
        Undo = nullptr;
        Redo = nullptr;
        Destroy = nullptr;
        CodeLease.reset();
    }

    void AbandonWithoutDestroy() noexcept {
        Disarmed = true;
        Data = nullptr;
        Undo = nullptr;
        Redo = nullptr;
        Destroy = nullptr;
        CodeLease.reset();
    }

    ~PluginUndoEntry() { DisarmAndDestroy(); }
};

class PluginScene;

} // namespace Kite::PluginServicesDetail

namespace Kite {

struct PluginServiceSession::State : std::enable_shared_from_this<State> {
    std::shared_ptr<PluginServicesDetail::Registry::State> Registrations;
    const std::thread::id Thread = std::this_thread::get_id();
    std::atomic<bool> Alive{false};
    bool AcceptJobs = true;
    int CallbackDepth = 0;
    std::map<std::string, std::shared_ptr<PluginServicesDetail::NativeType>> Types;
    std::vector<std::shared_ptr<PluginServicesDetail::NativeType>> TypesByHandle{nullptr};
    std::unordered_map<std::string, std::uint64_t> PluginGroupIds;
    std::uint64_t NextPluginGroupId = 1;
    mutable std::shared_mutex OwnersMutex;
    std::map<std::uint64_t, std::shared_ptr<PluginServicesDetail::OwnerContext>> Owners;
    std::uint64_t InternPluginGroupId(const std::string& pluginId) {
        if (pluginId.empty()) return 0ull;
        auto [it, inserted] = PluginGroupIds.emplace(pluginId, NextPluginGroupId);
        if (inserted) ++NextPluginGroupId;
        return it->second;
    }
    std::uint64_t GroupIdForOwner(std::uint64_t owner) const {
        if (const auto it = Owners.find(owner); it != Owners.end() && it->second && it->second->PluginGroupId != 0ull) {
            return it->second->PluginGroupId;
        }
        return 0ull;
    }
    std::map<std::uint64_t, std::unique_ptr<PluginServicesDetail::PluginJob>> Jobs;
    std::uint64_t NextJob = 1;
    const SDK::EditorServices* EditorServices = nullptr;
    std::shared_ptr<void> EditorLifetime;
    SDK::SimulationScaleService SimScaleService{};
    SDK::PhysicsService PhysicsApi{};
    SDK::NavigationService NavApi{};
    SDK::EnvironmentService EnvironmentApi{};
    SDK::ProceduralGeometryService ProceduralApi{};
    SDK::AssetIOService AssetIOApi{};
    SDK::PluginBusService PluginBusApi{};
    SDK::WorldQueryService WorldQueryApi{};
    SDK::EditorViewportToolService ViewportToolApi{};
    EditorViewportToolHostCallbacks ViewportToolHost{};
    std::shared_ptr<void> ViewportToolHostLifetime;
    SDK::EditorPanelService EditorPanelApi{};
    EditorPanelHostCallbacks EditorPanelHost{};
    std::shared_ptr<void> EditorPanelHostLifetime;
    SDK::NetworkTransportService NetworkTransportApi{};
    std::unordered_map<std::uint64_t, std::vector<std::shared_ptr<void>>> NetworkTransportLeases;
    std::map<std::uint64_t, std::vector<std::uint64_t>> WeatherWindOverrideScenes;
    std::unordered_map<std::uint64_t, std::unordered_map<std::uint64_t, PluginServicesDetail::PluginOwnedPhysicsBody>> PluginPhysicsBodies;
    std::uint64_t NextPluginPhysicsBodyId = 1;
    std::unordered_map<std::uint64_t, std::unordered_map<std::uint64_t, PluginServicesDetail::PluginOwnedPhysicsJoint>> PluginPhysicsJoints;
    std::uint64_t NextPluginPhysicsJointId = 1;
    std::unordered_map<std::string, PluginServicesDetail::PluginBusInterfaceEntry> PluginBusInterfaces;
    std::vector<PluginServicesDetail::PluginBusSubscriptionEntry> PluginBusSubscriptions;
    std::uint64_t NextPluginBusSubscriptionId = 1;
    std::unordered_map<std::uint64_t, SceneTransactionHistory*> SceneTransactionHistories;
    std::map<std::string, std::shared_ptr<PluginServicesDetail::RegisteredViewportTool>> ViewportTools;
    std::string ExplicitActiveViewportToolId;
    std::map<std::string, std::shared_ptr<PluginServicesDetail::RegisteredEditorPanel>> EditorPanels;
    std::map<std::string, std::shared_ptr<PluginServicesDetail::RegisteredEntityTemplate>> EntityTemplates;
    std::unordered_set<std::uint64_t> EntityTemplateCleanupOwners;
    std::map<std::string, std::shared_ptr<PluginServicesDetail::RegisteredPluginIcon>> PluginIcons;
    std::unordered_set<std::uint64_t> PluginIconCleanupOwners;
    std::string ActiveViewportModePanelId;
    bool ViewportModeSuspendedForPlay = false;
    std::uint64_t ActivePanelDrawingOwner = 0;
    std::unordered_map<std::uint64_t, std::vector<std::pair<std::uint64_t, PluginViewportOverlayLine>>> SceneViewportOverlayLines;
    std::unordered_map<std::uint64_t, std::vector<std::weak_ptr<PluginServicesDetail::PluginUndoEntry>>> OwnerUndoEntries;
    std::unordered_map<std::uint64_t, std::unordered_map<std::string, std::uint32_t>> OwnerMemoryGauges;
    std::vector<std::weak_ptr<SceneExtension>> Scenes;
    struct ActiveBatchContext {
        PluginServicesDetail::PluginScene* Scene = nullptr;
        const PluginServicesDetail::TypeBucket* Bucket = nullptr;
        const SDK::EntityRef* Entities = nullptr;
        std::uint32_t Count = 0u;
    } ActiveBatch{};
    std::uint64_t CachedSceneId = 0ull;
    PluginServicesDetail::PluginScene* CachedPluginScene = nullptr;

    bool Access(std::uint64_t owner) const {
        return Thread == std::this_thread::get_id() &&
               JobSystem::GetActiveTaskDepth() == 0 &&
               Alive &&
               PluginServicesDetail::Registry::OwnerIsActive(Registrations, owner);
    }

    bool AccessThreadSafe(std::uint64_t owner) const {
        if (Thread == std::this_thread::get_id() && JobSystem::GetActiveTaskDepth() == 0) {
            return Access(owner);
        }
        std::shared_lock<std::shared_mutex> lock(OwnersMutex);
        if (!Alive.load(std::memory_order_acquire)) return false;
        const auto found = Owners.find(owner);
        return found != Owners.end() && found->second &&
               found->second->Active.load(std::memory_order_acquire) &&
               found->second->Code != nullptr;
    }

    using OwnerTeardownFn = void (*)(State&, std::uint64_t owner);
    std::vector<OwnerTeardownFn> OwnerTeardownHooks;

    void RegisterOwnerTeardownHook(OwnerTeardownFn fn) {
        if (!fn) return;
        if (std::find(OwnerTeardownHooks.begin(), OwnerTeardownHooks.end(), fn) == OwnerTeardownHooks.end()) {
            OwnerTeardownHooks.push_back(fn);
        }
    }

    void StopOwner(std::uint64_t owner);

    std::shared_ptr<PluginServicesDetail::OwnerContext> EnsureOwner(std::uint64_t owner) {
        if (!Access(owner)) return {};
        const auto found = Owners.find(owner);
        if (found != Owners.end()) return found->second;
        auto context = std::make_shared<PluginServicesDetail::OwnerContext>();
        context->Code = PluginServicesDetail::Registry::LeaseFor(Registrations, owner);
        if (!context->Code) return {};
        context->PluginId = PluginServicesDetail::Registry::PluginIdFor(Registrations, owner);
        context->PluginGroupId = InternPluginGroupId(context->PluginId);
        struct Token { std::weak_ptr<State> Session; std::uint64_t Owner; };
        auto token = std::make_unique<Token>(Token{weak_from_this(), owner});
        const auto id = "kite.native.owner/" + std::to_string(owner);
        {
            std::unique_lock<std::shared_mutex> lock(OwnersMutex);
            Owners.emplace(owner, context);
        }
        bool registered = false;
        try {
            registered = PluginServicesDetail::Registry::RegisterFor(Registrations, owner, id.c_str(), token.get(), [](void* value) {
                std::unique_ptr<Token> tok(static_cast<Token*>(value));
                if (auto state = tok->Session.lock()) state->StopOwner(tok->Owner);
            });
        } catch (...) {
            std::unique_lock<std::shared_mutex> lock(OwnersMutex);
            Owners.erase(owner);
            throw;
        }
        if (!registered) {
            std::unique_lock<std::shared_mutex> lock(OwnersMutex);
            Owners.erase(owner);
            return {};
        }
        token.release();
        return context;
    }

    void Drain() {
        if (Thread != std::this_thread::get_id()) return;
        if (!Jobs.empty()) {
            std::vector<std::uint64_t> ready;
            for (auto& [id, job] : Jobs) if (!job->Posted && job->Handle.IsComplete()) ready.push_back(id);
            for (auto id : ready) {
                auto found = Jobs.find(id); if (found == Jobs.end()) continue;
                auto& job = *found->second;
                job.Handle.Wait(); job.Posted = true;
                auto context = Owners.find(job.Owner);
                if (context == Owners.end() || !Access(job.Owner)) { Jobs.erase(found); continue; }
                const auto posted = JobSystem::PostToMainThread(context->second->Completions.GetToken(), [weak = weak_from_this(), id] {
                    auto state = weak.lock(); if (!state) return;
                    const auto f = state->Jobs.find(id); if (f == state->Jobs.end()) return;
                    auto job = std::move(f->second); state->Jobs.erase(f);
                    if (state->Access(job->Owner) && job->Succeeded && SceneData::FindInstance(job->Scene) && job->Complete)
                        PluginServicesDetail::Checked([&] { job->Complete(job->Data); return true; });
                });
                if (posted != PostResult::Success) Jobs.erase(id);
            }
        }
        PluginRuntime::NativePlugin::CollectRetiredModules();
    }
};

} // namespace Kite

namespace Kite::PluginServicesDetail {

void UpdateTerrainClipmapTelemetry(const PluginServiceSession::State& state);

class PluginScene final : public SceneExtension {
public:
    SceneData& Scene;
    std::shared_ptr<PluginServiceSession::State> State;
    std::map<std::string, std::shared_ptr<NativeType>> TypePins;
    std::unordered_map<std::string, std::unique_ptr<TypeBucket>> Buckets;
    std::vector<TypeBucket*> BucketsByHandle;
    mutable std::vector<TypeBucket*> OrderedBuckets;
    mutable bool OrderDirty = true;
    std::unordered_map<std::uint64_t, OwnerDebugBucket> DebugBuckets;
    std::unordered_map<std::uint64_t, OwnerProceduralBucket> ProceduralBuckets;

    static std::uint64_t AllocateUniquePluginResourceId() noexcept;
    bool Running = false, Faulted = false;
    unsigned Transactions = 0;

    PluginScene(SceneData& scene, std::shared_ptr<PluginServiceSession::State> state);
    ~PluginScene() override;
    std::uint64_t GetExtensionTypeTag() const noexcept override { return kPluginSceneExtensionTag; }

    SDK::EntityRef Ref(Entity entity) const;
    void EnsureOrderedBuckets() const;
    void SwapSlots(TypeBucket& bucket, std::uint32_t a, std::uint32_t b);
    std::uint32_t AddSlot(TypeBucket& bucket, Entity entity, const SDK::EntityRef& ref, void* data);
    void StartSlot(TypeBucket& bucket, std::uint32_t slot);
    bool RemoveSlot(TypeBucket& bucket, entt::entity handle, bool invokeStopAndDestroy);
    std::pair<TypeBucket*, std::uint32_t> FindData(Entity entity, const std::string& id) const;
    std::pair<TypeBucket*, std::uint32_t> FindDataByHandle(Entity entity, SDK::ComponentTypeHandle handle) const;
    TypeBucket* GetBucketByHandle(SDK::ComponentTypeHandle handle) const noexcept;
    void IndexBucketHandle(TypeBucket& bucket);
    void UnindexBucketHandle(SDK::ComponentTypeHandle handle) noexcept;
    bool Set(std::uint64_t owner, Entity entity, const std::string& id, const std::string& text);
    bool Remove(std::uint64_t owner, Entity entity, const std::string& id);
    void Destroy(Entity entity) override;
    void Clear() override;
    void ClearOwnerProcedural(std::uint64_t owner);
    void RollbackOwner(std::uint64_t owner);
    bool CanCopy(Entity entity) const override;
    bool Copy(Entity destination, const SceneExtension& extension, Entity source,
              const std::unordered_map<std::uint64_t, std::uint64_t>& remap) override;
    bool Serialize(Entity entity, std::ostream& output) const override;
    bool Deserialize(Entity entity, const std::string& section, const std::vector<std::string>& lines) override;
    bool Ready(std::vector<std::string>& errors) const override;
    void StartBucketTail(TypeBucket& bucket);
    void Start() override;
    void Stop() override;
    void Update(ExtensionPhase phase, float dt) override;
    std::uint16_t InternDebugChannel(OwnerDebugBucket& bucket, const char* channel);
    void ExtractDebug(std::vector<ExtensionDebugLine>& output) const override;
    void ExtractProceduralMeshes(std::vector<ExtensionProceduralMesh>& output) const override;
    void ExtractProceduralTextures(std::vector<ExtensionProceduralTexture>& output) const override;
    void ExtractInstancedBatches(std::vector<ExtensionInstancedBatch>& output) const override;
    void ExtractFoliageBendStamps(std::vector<ExtensionFoliageBendStamp>& output) const override;
    void ExtractVirtualGeometryTiles(std::vector<ExtensionVirtualGeometryTile>& output) const override;
    void ExtractVirtualSplatPages(std::vector<ExtensionVirtualSplatPage>& output) const override;
    void ExtractWaterBodies(std::vector<ExtensionWaterBody>& output) const override;
    void ExtractWaterWakeStamps(std::vector<ExtensionWaterWakeStamp>& output) const override;
    void ExtractTerrainClipmaps(std::vector<ExtensionTerrainClipmap>& output) const override;
    void ExtractTerrainDeformStamps(std::vector<ExtensionTerrainDeformStamp>& output) const override;
    void BeginTransaction() override;
    bool EndTransaction(bool commit) override;
};

inline PluginServiceSession::State* Access(void* user, std::uint64_t owner) {
    auto* state = static_cast<PluginServiceSession::State*>(user);
    return state && state->Access(owner) ? state : nullptr;
}

inline PluginScene* FindPluginScene(PluginServiceSession::State& state, std::uint64_t sceneId) {
    SceneData* sd = SceneData::FindInstance(sceneId);
    if (!sd) return nullptr;
    SceneExtension* ext = sd->GetFastExtension(SceneExtensionSlot::NativePlugins);
    if (!ext || ext->GetExtensionTypeTag() != kPluginSceneExtensionTag) return nullptr;
    auto* pluginScene = static_cast<PluginScene*>(ext);
    return pluginScene->State.get() == &state ? pluginScene : nullptr;
}

inline PluginScene* FastPluginScene(const SceneData* sd) noexcept {
    if (!sd) return nullptr;
    SceneExtension* ext = sd->GetFastExtension(SceneExtensionSlot::NativePlugins);
    if (!ext || ext->GetExtensionTypeTag() != kPluginSceneExtensionTag) return nullptr;
    return static_cast<PluginScene*>(ext);
}

inline bool IsFiniteFloat3(const float* p) {
    return p && std::isfinite(p[0]) && std::isfinite(p[1]) && std::isfinite(p[2]);
}

inline bool IsFiniteQuat4(const float* q) {
    return q && std::isfinite(q[0]) && std::isfinite(q[1]) && std::isfinite(q[2]) && std::isfinite(q[3]) &&
           (q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]) > 1e-8f;
}

void InitProceduralGeometryService(PluginServiceSession::State& state);
void InitProceduralGeometryService_Nanite(PluginServiceSession::State& state);
void InitProceduralGeometryService_Staging(PluginServiceSession::State& state);
void UpdateTerrainClipmapTelemetry(const PluginServiceSession::State& state);
void InitAssetIOService(PluginServiceSession::State& state);
void InitPhysicsBaseService(PluginServiceSession::State& state);
void InitPhysicsServiceExtensions(PluginServiceSession::State& state);
void InitPhysicsServiceV2Extensions(PluginServiceSession::State& state);
void DestroyOwnerPluginPhysicsBodies(PluginServiceSession::State& state, std::uint64_t owner);
SDK::PhysicsStatus ValidatePhysicsSceneCall(void* user, std::uint64_t owner, std::uint64_t sceneId,
                                            SceneData*& outSceneData, Scene*& outRuntimeScene, PhysicsScene*& outPhysics);
SDK::PhysicsStatus ValidatePhysicsBodyCall(void* user, std::uint64_t owner, SDK::EntityRef ref,
                                           PhysicsScene*& outPhysics, PhysicsBodyHandle& outBody, bool requireMovable = false);
void InitNavigationBaseService(PluginServiceSession::State& state);
void InitNavigationServiceExtensions(PluginServiceSession::State& state);
void InitEnvironmentBaseService(PluginServiceSession::State& state);
void InitEnvironmentServiceExtensions(PluginServiceSession::State& state);
void ClearOwnerWeatherOverrides(PluginServiceSession::State& state, std::uint64_t owner);
void InitPluginBusService(PluginServiceSession::State& state);
void ClearOwnerPluginBus(PluginServiceSession::State& state, std::uint64_t owner);
void ClearPluginBusHostBridge(PluginServiceSession::State& state) noexcept;
void InitWorldQueryService(PluginServiceSession::State& state);
void InitEditorViewportToolService(PluginServiceSession::State& state);
void ClearOwnerEditorViewportTools(PluginServiceSession::State& state, std::uint64_t owner);
void InitEditorPanelService(PluginServiceSession::State& state);
void InitEditorPanelWidgetCallbacks(PluginServiceSession::State& state);
void ClearOwnerEditorPanels(PluginServiceSession::State& state, std::uint64_t owner);
SDK::EditorPanelContextPOD BuildEditorPanelContext(const PluginServiceSession::State& state,
                                                   const RegisteredEditorPanel& panel,
                                                   std::uint64_t sceneId,
                                                   std::uint64_t selectedEntityUUID,
                                                   bool isPlayMode);
void InitNetworkTransportService(PluginServiceSession::State& state);
void ClearOwnerNetworkTransports(PluginServiceSession::State& state, std::uint64_t owner);
void InitPluginSchemaBridge(PluginServiceSession::State& state);
std::shared_ptr<StoredComponentSchema> CopyPodSchema(const SDK::ComponentSchemaDescPOD& src);
bool SerializePodSchemaPayload(const StoredComponentSchema& schema, const void* component, std::string& outPayload);
bool DeserializePodSchemaPayload(const StoredComponentSchema& schema, void* component, std::string_view payload);
void ClonePodSchemaFields(const StoredComponentSchema& schema,
                          const void* src,
                          void* dst,
                          const SDK::EntityRemap* remaps,
                          std::uint32_t remapCount) noexcept;
bool RegisterSchemaForNativeType(PluginServiceSession::State& state, const std::shared_ptr<NativeType>& type);
void UnregisterSchemaForNativeType(NativeType& type) noexcept;
std::uint64_t ResolveEditorPanelTargetEntity(const PluginServiceSession::State& state,
                                             const PluginServicesDetail::RegisteredEditorPanel& panel,
                                             std::uint64_t sceneId,
                                             std::uint64_t selectedEntityUUID);

} // namespace Kite::PluginServicesDetail
