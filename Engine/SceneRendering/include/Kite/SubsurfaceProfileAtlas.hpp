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
#include <Kite/SubsurfaceProfile.hpp>
#include <Kite/RHI/RHIBuffer.hpp>
#include <Kite/RHI/RHICommandBuffer.hpp>
#include <Kite/RHI/RHITexture.hpp>

#include <array>
#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>

namespace Kite {

    /// Manages the 64x4 RGBA16F GPU atlas storing validated SubsurfaceProfile entries.
    /// Row 0: (MFP.rgb, MFP.distance)
    /// Row 1: (SubsurfaceColor.rgb, DualSpecRoughness0)
    /// Row 2: (FalloffColor.rgb, DualSpecRoughness1)
    /// Row 3: (TransmissionTintColor.rgb, DualSpecLobeMix + packed metadata)
    class KITE_API SubsurfaceProfileAtlas {
    public:
        static constexpr uint32_t kMaxProfiles = 64u;
        static constexpr uint32_t kAtlasWidth = kMaxProfiles;
        static constexpr uint32_t kAtlasHeight = 4u;
        static constexpr uint32_t kStagingSlots = 4u;

        SubsurfaceProfileAtlas() = default;
        ~SubsurfaceProfileAtlas();

        SubsurfaceProfileAtlas(const SubsurfaceProfileAtlas&) = delete;
        SubsurfaceProfileAtlas& operator=(const SubsurfaceProfileAtlas&) = delete;

        bool Init();
        void Shutdown();
        bool IsValid() const { return m_AtlasTexture.IsValid(); }

        /// Resolves a builtin ("builtin://subsurface/*") or disk SubsurfaceProfile path to a slot [0, 63].
        /// Empty/invalid/overflow paths safely resolve to slot 0 (SSP_DefaultSkin).
        uint32_t ResolveOrRegisterPath(std::string_view path);

        /// Registers or updates a validated in-memory profile under a stable key.
        uint32_t RegisterInlineProfile(const std::string& key, const SubsurfaceProfileDocument& doc);

        /// Uploads modified atlas texels inline on the graphics command buffer via ring-buffered
        /// HostUpload staging without blocking or issuing separate compute queues.
        void RecordUploadIfDirty(RHI::RHICommandBuffer& cmd);

        nri::Descriptor* GetSRV() const { return m_AtlasTexture.GetSRV(); }
        const RHI::RHITexture& GetTexture() const { return m_AtlasTexture; }
        uint32_t GetRegisteredCount() const { return m_Count; }

    private:
        struct SlotEntry {
            std::string Key;
            SubsurfaceProfileDocument Doc;
        };

        bool AllocateStagingBuffers();

        std::array<SlotEntry, kMaxProfiles> m_Slots{};
        std::unordered_map<std::string, uint32_t> m_PathToSlot;
        uint32_t m_Count = 0u;
        bool m_Dirty = true;

        RHI::RHITexture m_AtlasTexture;
        std::array<RHI::RHIBuffer, kStagingSlots> m_StagingBuffers{};
        uint32_t m_StagingCursor = 0u;
        uint32_t m_AlignedRowPitch = 512u;
        uint32_t m_AlignedSlicePitch = 2048u;
    };

} // namespace Kite
