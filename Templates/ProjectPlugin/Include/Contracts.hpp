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

#include <cstdint>
#include <cstring>
#include <type_traits>

// Pure C-ABI / POD contract shared across @MODULE@_Runtime, @MODULE@_Editor, and KiteScripts.dll.
// Zero STL, EnTT, Jolt, or ImGui headers allowed.
namespace @MODULE@Contracts {

inline constexpr const char* kMoverTypeId = "@PLUGIN_ID@/Mover";
inline constexpr const char* kContractId = "@PLUGIN_ID@.contract.v1";
inline constexpr const char* kMovedEventTopic = "@PLUGIN_ID@.moved.v1";

struct MoverData {
    char Label[64];
    float Speed;
    bool Enabled;
    std::uint8_t Reserved[3];

    MoverData() noexcept : Label{}, Speed(2.0f), Enabled(true), Reserved{} {
        constexpr char kDefault[] = "Project mover";
        std::memcpy(Label, kDefault, sizeof(kDefault));
    }
};
static_assert(std::is_standard_layout_v<MoverData> && std::is_trivially_copyable_v<MoverData>);

struct @MODULE@MovedEventV1 {
    std::uint64_t SceneId;
    std::uint64_t EntityUUID;
    float PositionX;
    float Speed;
};
static_assert(std::is_standard_layout_v<@MODULE@MovedEventV1> && std::is_trivially_copyable_v<@MODULE@MovedEventV1>);

struct @MODULE@ContractV1 {
    std::uint32_t StructSize;
    std::uint32_t Version;
    void* User;
    bool (*GetSpeed)(void* user, std::uint64_t sceneId, std::uint64_t entityUuid, float* outSpeed);
    bool (*SetSpeed)(void* user, std::uint64_t sceneId, std::uint64_t entityUuid, float speed);
};
static_assert(std::is_standard_layout_v<@MODULE@ContractV1> && std::is_trivially_copyable_v<@MODULE@ContractV1>);

} // namespace @MODULE@Contracts
