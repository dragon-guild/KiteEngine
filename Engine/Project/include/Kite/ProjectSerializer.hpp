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
#include <Kite/Project.hpp>
#include <filesystem>
#include <iosfwd>
#include <memory>

namespace Kite {

    class ProjectSerializer {
    public:
        KITE_API ProjectSerializer(std::shared_ptr<Project> project);

        KITE_API std::string SerializeToString() const;
        KITE_API bool Serialize(const std::filesystem::path& filepath);
        KITE_API bool Deserialize(const std::filesystem::path& filepath);

        KITE_API static void AppendRenderSettingsYaml(std::ostream& out, const ProjectRenderSettings& settings);
        KITE_API static void AppendPhysicsSettingsYaml(std::ostream& out, const ProjectPhysicsSettings& settings);
        KITE_API static void AppendAudioSettingsYaml(std::ostream& out, const ProjectAudioSettings& settings);
        KITE_API static void AppendNetworkSettingsYaml(std::ostream& out, const ProjectNetworkSettings& settings);

    private:
        std::shared_ptr<Project> m_Project;
    };

}
