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
#include <Kite/Project.hpp>

namespace Kite {
    // Explicit projects win; only the configured development default may be auto-opened.
    inline std::filesystem::path ResolveEditorStartupProject(
        const std::filesystem::path& explicitProject,
        const std::filesystem::path& developerDefault = {}, bool emptyProject = false) {
        if (!explicitProject.empty()) return std::filesystem::absolute(explicitProject);
        std::error_code error;
        if (!emptyProject && !developerDefault.empty() && std::filesystem::is_regular_file(developerDefault, error))
            return std::filesystem::absolute(developerDefault);
        return {};
    }

    // Empty selection means a fresh unsaved workspace, never nearby-project discovery.
    inline std::shared_ptr<Project> OpenEditorStartupProject(const std::filesystem::path& explicitProject = {}) {
        return explicitProject.empty() ? Project::CreateUntitled() : Project::Load(explicitProject);
    }
}
