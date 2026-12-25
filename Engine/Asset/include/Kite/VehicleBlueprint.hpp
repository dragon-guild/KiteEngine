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

#include <Kite/Export.hpp>
#include <Kite/Types.hpp>
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace Kite {

    enum class MountSocketCategory : uint8_t {
        StructuralBolt = 0,
        ShaftPort = 1,
        WheelHub = 2,
        FluidPipe = 3,
        ElectricWire = 4,
        ControlWire = 5
    };

    enum class MountSocketGender : uint8_t {
        Male = 0,
        Female = 1,
        Bidirectional = 2
    };

    enum class MountSocketSizeTier : uint8_t {
        Small = 0,
        Standard = 1,
        Heavy = 2
    };

    KITE_API const char* MountSocketCategoryToString(MountSocketCategory cat) noexcept;
    KITE_API bool MountSocketCategoryFromString(std::string_view text, MountSocketCategory& outCat) noexcept;
    KITE_API const char* MountSocketGenderToString(MountSocketGender g) noexcept;
    KITE_API bool MountSocketGenderFromString(std::string_view text, MountSocketGender& outGender) noexcept;
    KITE_API const char* MountSocketSizeTierToString(MountSocketSizeTier t) noexcept;
    KITE_API bool MountSocketSizeTierFromString(std::string_view text, MountSocketSizeTier& outTier) noexcept;

    KITE_API uint64_t ComputeMountSocketId(std::string_view name) noexcept;
    KITE_API bool AreMountSocketsCompatible(MountSocketCategory catA, MountSocketGender genA, MountSocketSizeTier tierA,
                                            MountSocketCategory catB, MountSocketGender genB, MountSocketSizeTier tierB) noexcept;

    struct MountSocketDef {
        uint64_t SocketId = 0u;
        std::string Name;
        MountSocketCategory Category = MountSocketCategory::StructuralBolt;
        MountSocketGender Gender = MountSocketGender::Bidirectional;
        MountSocketSizeTier SizeTier = MountSocketSizeTier::Standard;
        glm::vec3 Offset{ 0.0f };
        glm::quat Rotation{ 1.0f, 0.0f, 0.0f, 0.0f };
        float BreakImpulseThreshold = 15000.0f;
        float MaxShaftAngleDeg = 35.0f;

        bool operator==(const MountSocketDef&) const = default;
    };

    struct VehicleBlueprintPart {
        std::string PartId;
        std::string PrefabPath;
        std::string PartRole;
        glm::vec3 LocalPosition{ 0.0f };
        glm::quat LocalRotation{ 1.0f, 0.0f, 0.0f, 0.0f };
        float MassKg = 50.0f;
        glm::vec3 HalfExtents{ 0.5f, 0.25f, 0.5f };
        std::vector<MountSocketDef> Sockets;

        bool operator==(const VehicleBlueprintPart&) const = default;
    };

    struct VehicleBlueprintSocketLink {
        std::string ParentPartId;
        std::string ParentSocketName;
        std::string ChildPartId;
        std::string ChildSocketName;
        bool Articulated = false;
        uint8_t JointKind = 0u; // 0 = Fixed, 1 = Hinge, 2 = Slider, 3 = SixDOF

        bool operator==(const VehicleBlueprintSocketLink&) const = default;
    };

    struct VehicleBlueprintShaftLink {
        std::string SourcePartId;
        std::string SourceSocketName;
        std::string TargetPartId;
        std::string TargetSocketName;
        float MaxTorqueNm = 2500.0f;
        float MaxAngleDeg = 35.0f;
        float MaxStretchMeters = 0.5f;

        bool operator==(const VehicleBlueprintShaftLink&) const = default;
    };

    struct VehicleBlueprintWireLink {
        std::string SourcePartId;
        std::string TargetPartId;
        uint8_t ChannelKind = 0u; // 0 = Control, 1 = Electric
        uint8_t AuxChannel = 0u;

        bool operator==(const VehicleBlueprintWireLink&) const = default;
    };

    struct VehicleBlueprintPipeLink {
        std::string TankPartId;
        std::string ConsumerPartId;
        uint8_t ResourceKind = 0u; // 0 = Fuel, 1 = ElectricCharge
        float MaxFlowRate = 10.0f;

        bool operator==(const VehicleBlueprintPipeLink&) const = default;
    };

    struct VehicleBlueprintData {
        std::string Name = "VehicleBlueprint";
        uint32_t SchemaVersion = 1u;
        std::vector<VehicleBlueprintPart> Parts;
        std::vector<VehicleBlueprintSocketLink> SocketLinks;
        std::vector<VehicleBlueprintShaftLink> ShaftLinks;
        std::vector<VehicleBlueprintWireLink> WireLinks;
        std::vector<VehicleBlueprintPipeLink> PipeLinks;
        std::string SoundCuePath;
        std::string VfxPresetPath;

        bool operator==(const VehicleBlueprintData&) const = default;
    };

    class VehicleBlueprintCodec {
    public:
        static constexpr uint32_t kBinaryVersion = 1u;

        KITE_API static bool Validate(const VehicleBlueprintData& data, std::string* outError = nullptr);
        KITE_API static std::string SerializeText(const VehicleBlueprintData& data);
        KITE_API static bool ParseText(std::string_view source,
                                       VehicleBlueprintData& outData,
                                       std::string* outError = nullptr);

        KITE_API static bool SaveText(const std::filesystem::path& filepath,
                                      const VehicleBlueprintData& data,
                                      std::string* outError = nullptr);
        KITE_API static bool LoadText(const std::filesystem::path& filepath,
                                      VehicleBlueprintData& outData,
                                      std::string* outError = nullptr);

        // KTDC VBLP sectioned binary container (PART, SOCK, SHFT, WIRE, PIPE sub-chunks).
        KITE_API static bool EncodeBinary(const VehicleBlueprintData& data,
                                          std::vector<u8>& outBytes,
                                          std::string* outError = nullptr);
        KITE_API static bool DecodeBinary(const u8* bytes,
                                          size_t byteCount,
                                          VehicleBlueprintData& outData,
                                          std::string* outError = nullptr);

        KITE_API static bool LoadFromVFS(std::string_view vfsOrPath,
                                         VehicleBlueprintData& outData,
                                         std::string* outError = nullptr);

        // Losslessly migrates legacy "chassis-v1 ..." + "wheel-v1 ..." scene payloads into a 5-part blueprint.
        KITE_API static bool MigrateLegacyVehicleV1(const std::string& chassisPayload,
                                                    const std::vector<std::string>& wheelPayloads,
                                                    VehicleBlueprintData& outBlueprint,
                                                    std::string* outError = nullptr);
    };

} // namespace Kite
