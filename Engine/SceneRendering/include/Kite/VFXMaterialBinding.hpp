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

#include <Kite/Material.hpp>
#include <Kite/ParticleEffectDefinition.hpp>
#include <Kite/ParticleEmitter.hpp>
#include <Kite/VFXCommon.hpp>
#include <Kite/VFXRenderTypes.hpp>
#include <functional>
#include <memory>
#include <string>
#include <unordered_map>

namespace Kite {

    inline VFXBlendMode ToVFXBlendMode(ParticleBlendMode mode) {
        return static_cast<VFXBlendMode>(static_cast<uint8_t>(mode));
    }

    inline VFXShadingModel ToVFXShadingModel(ParticleShadingModel model) {
        return static_cast<VFXShadingModel>(static_cast<uint8_t>(model));
    }

    inline VFXOrientationMode ToVFXOrientationMode(ParticleOrientation orient) {
        return static_cast<VFXOrientationMode>(static_cast<uint8_t>(orient));
    }

    inline VFXSimulationSpaceMode ToVFXSimulationSpaceMode(ParticleSimulationSpace space) {
        return static_cast<VFXSimulationSpaceMode>(static_cast<uint8_t>(space));
    }

    inline VFXGeometryMode ToVFXGeometryMode(VFXOutputKind kind) {
        return static_cast<VFXGeometryMode>(static_cast<uint8_t>(kind));
    }

    struct VFXMaterialCacheEntry {
        uint64_t SourceGeneration = 0;
        uint64_t FileWriteRevision = 0;
        bool IsGraphMaterial = false;
        std::shared_ptr<Material> MaterialAsset;
    };

    class VFXMaterialCache {
    public:
        std::shared_ptr<Material> Acquire(const std::string& path, bool* outIsGraph = nullptr);
        void Clear() { m_Entries.clear(); }

    private:
        std::unordered_map<std::string, VFXMaterialCacheEntry> m_Entries;
    };

    class VFXMaterialBinding {
    public:
        using MaterialLoaderFunc = std::function<std::shared_ptr<Material>(const std::string& path)>;

        KITE_API static VFXMaterialSettings Resolve(
            const ParticleEmitterConfig& config,
            const EmitterResources& resources,
            MaterialLoaderFunc materialLoader = nullptr);
    };

} // namespace Kite
