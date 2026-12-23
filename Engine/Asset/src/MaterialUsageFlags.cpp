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

#include <Kite/MaterialUsageFlags.hpp>
#include <Kite/MaterialGraph.hpp>

#include <algorithm>
#include <array>

namespace Kite {
namespace {

    constexpr std::array<MaterialUsageFlag, 8> kAllUsageFlags{
        MaterialUsageFlag::Decal,
        MaterialUsageFlag::InstancedFoliage,
        MaterialUsageFlag::Nanite,
        MaterialUsageFlag::Particles,
        MaterialUsageFlag::SkeletalMesh,
        MaterialUsageFlag::SplineMesh,
        MaterialUsageFlag::StaticMesh,
        MaterialUsageFlag::Terrain
    };

} // namespace

    const char* MaterialUsageFlagName(MaterialUsageFlag flag) {
        switch (flag) {
            case MaterialUsageFlag::StaticMesh:       return "StaticMesh";
            case MaterialUsageFlag::SkeletalMesh:     return "SkeletalMesh";
            case MaterialUsageFlag::Nanite:           return "Nanite";
            case MaterialUsageFlag::Particles:        return "Particles";
            case MaterialUsageFlag::Terrain:          return "Terrain";
            case MaterialUsageFlag::InstancedFoliage: return "InstancedFoliage";
            case MaterialUsageFlag::SplineMesh:       return "SplineMesh";
            case MaterialUsageFlag::Decal:            return "Decal";
            case MaterialUsageFlag::All:              return "All";
            case MaterialUsageFlag::None:
            default:                                  return "None";
        }
    }

    bool TryParseMaterialUsageFlag(std::string_view name, MaterialUsageFlag& outFlag) {
        if (name == "StaticMesh")       { outFlag = MaterialUsageFlag::StaticMesh; return true; }
        if (name == "SkeletalMesh")     { outFlag = MaterialUsageFlag::SkeletalMesh; return true; }
        if (name == "Nanite")           { outFlag = MaterialUsageFlag::Nanite; return true; }
        if (name == "Particles")        { outFlag = MaterialUsageFlag::Particles; return true; }
        if (name == "Terrain")          { outFlag = MaterialUsageFlag::Terrain; return true; }
        if (name == "InstancedFoliage") { outFlag = MaterialUsageFlag::InstancedFoliage; return true; }
        if (name == "SplineMesh")       { outFlag = MaterialUsageFlag::SplineMesh; return true; }
        if (name == "Decal")            { outFlag = MaterialUsageFlag::Decal; return true; }
        return false;
    }

    uint32_t MaterialUsageMaskFromList(const std::vector<std::string>& usage) {
        uint32_t mask = 0u;
        for (const auto& name : usage) {
            MaterialUsageFlag flag = MaterialUsageFlag::None;
            if (TryParseMaterialUsageFlag(name, flag)) {
                mask |= static_cast<uint32_t>(flag);
            }
        }
        return mask;
    }

    std::vector<std::string> MaterialUsageListFromMask(uint32_t mask) {
        std::vector<std::string> out;
        for (const MaterialUsageFlag flag : kAllUsageFlags) {
            if ((mask & static_cast<uint32_t>(flag)) != 0u) {
                out.emplace_back(MaterialUsageFlagName(flag));
            }
        }
        return out;
    }

    bool HasMaterialUsage(uint32_t usageMask, bool hasExplicitUsage, MaterialUsageFlag requiredFlag) {
        if (!hasExplicitUsage) {
            return true;
        }
        if (requiredFlag == MaterialUsageFlag::None) {
            return true;
        }
        return (usageMask & static_cast<uint32_t>(requiredFlag)) != 0u;
    }

    bool EnsureMaterialUsageFlag(MaterialGraphDocument& doc,
                                 MaterialUsageFlag flag,
                                 bool* outModified) {
        if (outModified) {
            *outModified = false;
        }
        if (flag == MaterialUsageFlag::None || flag == MaterialUsageFlag::All) {
            return false;
        }
        const char* name = MaterialUsageFlagName(flag);
        if (!name || std::string_view(name) == "None") {
            return false;
        }
        const bool alreadyPresent =
            std::find(doc.Usage.begin(), doc.Usage.end(), name) != doc.Usage.end();
        if (alreadyPresent) {
            return true;
        }
        doc.Usage.emplace_back(name);
        std::sort(doc.Usage.begin(), doc.Usage.end());
        doc.Usage.erase(std::unique(doc.Usage.begin(), doc.Usage.end()), doc.Usage.end());
        if (outModified) {
            *outModified = true;
        }
        return true;
    }

} // namespace Kite
