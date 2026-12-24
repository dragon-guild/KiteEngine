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

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace Kite {

    struct SurfaceAudioEntry {
        std::string EventCategory = "Footstep"; // Footstep, Land, WeaponFire, Reload, Impact, etc.
        std::string SurfaceTag = "Default";
        uint32_t SurfaceTagId = 0u;
        std::string SoundCuePath;
        float VolumeScale = 1.0f;
        float NoiseRadius = 0.0f;
        float NoiseLoudness = 0.0f;
    };

    class SurfaceAudioTable {
    public:
        KITE_API static uint32_t ComputeSurfaceTagId(std::string_view tag) noexcept;

        KITE_API static bool ParseText(std::string_view source, SurfaceAudioTable& outTable, std::string* outError = nullptr);
        KITE_API static std::string SerializeText(const SurfaceAudioTable& table);
        KITE_API static bool LoadFromVFS(const std::string& path, SurfaceAudioTable& outTable, std::string* outError = nullptr);

        KITE_API void AddEntry(SurfaceAudioEntry entry);
        KITE_API void Clear() noexcept { m_Entries.clear(); }

        const std::vector<SurfaceAudioEntry>& GetEntries() const noexcept { return m_Entries; }
        const std::string& GetName() const noexcept { return m_Name; }
        void SetName(std::string name) { m_Name = std::move(name); }

        KITE_API const SurfaceAudioEntry* Resolve(std::string_view eventCategory, std::string_view surfaceTag) const noexcept;
        KITE_API const SurfaceAudioEntry* ResolveByTagId(std::string_view eventCategory, uint32_t surfaceTagId) const noexcept;

    private:
        std::string m_Name = "SurfaceAudioTable";
        std::vector<SurfaceAudioEntry> m_Entries;
    };

} // namespace Kite
