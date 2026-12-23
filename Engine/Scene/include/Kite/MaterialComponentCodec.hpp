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
#include <ostream>
#include <string_view>
namespace Kite {
    struct MaterialComponent;
    // One authored material schema for Scene and both Assembly save/load paths.
    // GPU caches and transient diagnostics/generation IDs are never serialized.
    KITE_API void WriteMaterialComponent(std::ostream& stream,const MaterialComponent& material);
    KITE_API bool ReadMaterialComponentLine(MaterialComponent& material,std::string_view line);
}
