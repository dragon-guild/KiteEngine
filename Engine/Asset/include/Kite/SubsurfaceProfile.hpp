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

#include <glm/vec3.hpp>
#include <glm/vec4.hpp>
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace Kite {

    struct SubsurfaceProfileDocument {
        uint64_t Identity = 0;
        uint32_t Version = 1;
        std::string Name = "DefaultSkin";
        glm::vec3 MeanFreePathColor{ 1.0f, 0.35f, 0.22f };
        float MeanFreePathDistance = 0.012f;
        glm::vec3 SubsurfaceColor{ 0.96f, 0.78f, 0.68f };
        glm::vec3 FalloffColor{ 1.0f, 0.38f, 0.20f };
        glm::vec3 BoundaryColorBleed{ 1.0f, 1.0f, 1.0f };
        glm::vec3 TransmissionTintColor{ 1.0f, 0.26f, 0.14f };
        float DualSpecRoughness0 = 0.35f;
        float DualSpecRoughness1 = 0.72f;
        float DualSpecLobeMix = 0.15f;
        float NormalScale = 0.08f;
        float ScatteringDistribution = 0.55f;
        float WorldUnitScale = 1.0f;
        bool EnableBurley = true;

        bool operator==(const SubsurfaceProfileDocument&) const = default;
    };

    struct SubsurfaceProfileDiagnostic {
        std::string Code;
        std::string Field;
        std::string Message;
    };

    /// Packs a validated profile into the 4 RGBA16F rows of the GPU 64x4 profile atlas.
    KITE_API void PackSubsurfaceProfileAtlasRows(const SubsurfaceProfileDocument& doc, glm::vec4 outRows[4]);

    class SubsurfaceProfileCodec {
    public:
        KITE_API static SubsurfaceProfileDocument Create(std::string name = "DefaultSkin");

        KITE_API static bool Validate(const SubsurfaceProfileDocument& doc,
                                      SubsurfaceProfileDiagnostic* outError = nullptr);

        KITE_API static std::string Serialize(const SubsurfaceProfileDocument& doc);

        KITE_API static bool Parse(std::string_view source,
                                   SubsurfaceProfileDocument& outDoc,
                                   SubsurfaceProfileDiagnostic* outError = nullptr);

        KITE_API static bool Load(const std::filesystem::path& filepath,
                                  SubsurfaceProfileDocument& outDoc,
                                  SubsurfaceProfileDiagnostic* outError = nullptr);

        KITE_API static bool Save(const std::filesystem::path& filepath,
                                  const SubsurfaceProfileDocument& doc,
                                  std::string* outError = nullptr);
    };

    class BuiltinSubsurfaceProfiles {
    public:
        static constexpr const char* kBuiltinPrefix = "builtin://subsurface/";
        static constexpr const char* kDefaultSkin = "builtin://subsurface/SSP_DefaultSkin";
        static constexpr const char* kWax = "builtin://subsurface/SSP_Wax";

        KITE_API static bool IsBuiltinPath(std::string_view path);
        KITE_API static const SubsurfaceProfileDocument* FindBuiltin(std::string_view path);
        KITE_API static std::vector<std::string> ListBuiltinPaths();
    };

} // namespace Kite
