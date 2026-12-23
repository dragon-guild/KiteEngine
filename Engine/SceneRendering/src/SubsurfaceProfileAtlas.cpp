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

#include <Kite/SubsurfaceProfileAtlas.hpp>
#include <Kite/FileSystem.hpp>
#include <Kite/Log.hpp>
#include <Kite/RHI/RHIDevice.hpp>

#include <glm/gtc/packing.hpp>
#include <algorithm>
#include <cstring>
#include <vector>

namespace Kite {

    namespace {
        std::filesystem::path PathFromUtf8(std::string_view utf8) {
            std::u8string u8;
            u8.reserve(utf8.size());
            for (const char ch : utf8) {
                u8.push_back(static_cast<char8_t>(static_cast<unsigned char>(ch)));
            }
            return std::filesystem::path(u8);
        }

        void PackVec4Half(const glm::vec4& v, uint16_t* dstHalf4) {
            dstHalf4[0] = static_cast<uint16_t>(glm::packHalf1x16(v.x));
            dstHalf4[1] = static_cast<uint16_t>(glm::packHalf1x16(v.y));
            dstHalf4[2] = static_cast<uint16_t>(glm::packHalf1x16(v.z));
            dstHalf4[3] = static_cast<uint16_t>(glm::packHalf1x16(v.w));
        }
    } // namespace

    SubsurfaceProfileAtlas::~SubsurfaceProfileAtlas() {
        Shutdown();
    }

    bool SubsurfaceProfileAtlas::AllocateStagingBuffers() {
        auto& device = RHI::RHIDevice::Get();
        if (!device.GetNRIDevice()) {
            return false;
        }
        const auto& alignDesc = device.GetNRICore().GetDeviceDesc(*device.GetNRIDevice()).memoryAlignment;
        const uint32_t rowAlign = (std::max)(1u, static_cast<uint32_t>(alignDesc.uploadBufferTextureRow));
        const uint32_t sliceAlign = (std::max)(1u, static_cast<uint32_t>(alignDesc.uploadBufferTextureSlice));
        const uint32_t rawRowBytes = kAtlasWidth * 4u * static_cast<uint32_t>(sizeof(uint16_t));
        m_AlignedRowPitch = ((rawRowBytes + rowAlign - 1u) / rowAlign) * rowAlign;
        const uint32_t rawSliceBytes = m_AlignedRowPitch * kAtlasHeight;
        m_AlignedSlicePitch = ((rawSliceBytes + sliceAlign - 1u) / sliceAlign) * sliceAlign;

        for (uint32_t i = 0u; i < kStagingSlots; ++i) {
            RHI::RHIBufferDesc bufDesc;
            bufDesc.Size = m_AlignedSlicePitch;
            bufDesc.Usage = RHI::RHIBufferUsage::None;
            bufDesc.MemoryLocation = RHI::RHIMemoryLocation::HostUpload;
            bufDesc.DebugName = "SubsurfaceProfileAtlasStaging";
            if (!m_StagingBuffers[i].Init(bufDesc)) {
                return false;
            }
        }
        return true;
    }

    bool SubsurfaceProfileAtlas::Init() {
        Shutdown();

        if (m_Count == 0u) {
            const SubsurfaceProfileDocument* defSkin = BuiltinSubsurfaceProfiles::FindBuiltin(BuiltinSubsurfaceProfiles::kDefaultSkin);
            SubsurfaceProfileDocument fallback = defSkin ? *defSkin : SubsurfaceProfileCodec::Create("DefaultSkin");
            m_Slots[0] = { BuiltinSubsurfaceProfiles::kDefaultSkin, fallback };
            m_PathToSlot[BuiltinSubsurfaceProfiles::kDefaultSkin] = 0u;
            m_Count = 1u;
        }

        if (!RHI::RHIDevice::Get().GetNRIDevice()) {
            return false;
        }

        RHI::RHITextureDesc texDesc;
        texDesc.Width = kAtlasWidth;
        texDesc.Height = kAtlasHeight;
        texDesc.MipLevels = 1u;
        texDesc.ArrayLayers = 1u;
        texDesc.Format = RHI::RHITextureFormat::RGBA16_FLOAT;
        texDesc.Usage = RHI::RHITextureUsage::ShaderResource | RHI::RHITextureUsage::CopyDest;
        texDesc.DebugName = "SubsurfaceProfileAtlas";
        if (!m_AtlasTexture.Init(texDesc)) {
            return false;
        }

        if (!AllocateStagingBuffers()) {
            m_AtlasTexture.Shutdown();
            return false;
        }

        m_StagingCursor = 0u;
        m_Dirty = true;
        return true;
    }

    void SubsurfaceProfileAtlas::Shutdown() {
        for (auto& buf : m_StagingBuffers) {
            buf.Shutdown();
        }
        m_AtlasTexture.Shutdown();
        m_StagingCursor = 0u;
        m_Dirty = true;
    }

    uint32_t SubsurfaceProfileAtlas::ResolveOrRegisterPath(std::string_view path) {
        if (path.empty()) {
            return 0u;
        }

        const std::string key(path);
        if (const auto it = m_PathToSlot.find(key); it != m_PathToSlot.end()) {
            return it->second;
        }

        if (const SubsurfaceProfileDocument* builtin = BuiltinSubsurfaceProfiles::FindBuiltin(path)) {
            return RegisterInlineProfile(key, *builtin);
        }

        SubsurfaceProfileDocument loaded{};
        SubsurfaceProfileDiagnostic diag{};
        const std::filesystem::path resolved = FileSystem::ResolveAssetPath(PathFromUtf8(path));
        if (!SubsurfaceProfileCodec::Load(resolved, loaded, &diag)) {
            KITE_CORE_WARN("SubsurfaceProfileAtlas: failed to load '{}' ({}); using DefaultSkin slot 0",
                key, diag.Message.empty() ? "io/parse error" : diag.Message);
            m_PathToSlot[key] = 0u;
            return 0u;
        }

        return RegisterInlineProfile(key, loaded);
    }

    uint32_t SubsurfaceProfileAtlas::RegisterInlineProfile(const std::string& key, const SubsurfaceProfileDocument& doc) {
        if (key.empty()) {
            return 0u;
        }

        SubsurfaceProfileDocument validated = doc;
        if (!SubsurfaceProfileCodec::Validate(validated, nullptr)) {
            KITE_CORE_WARN("SubsurfaceProfileAtlas: invalid profile '{}'; using DefaultSkin slot 0", key);
            return 0u;
        }

        if (const auto it = m_PathToSlot.find(key); it != m_PathToSlot.end()) {
            const uint32_t slot = it->second;
            if (slot < m_Count && !(m_Slots[slot].Doc == validated)) {
                m_Slots[slot].Doc = validated;
                m_Dirty = true;
            }
            return slot;
        }

        if (m_Count >= kMaxProfiles) {
            KITE_CORE_WARN("SubsurfaceProfileAtlas: atlas full ({} slots); '{}' falls back to slot 0", kMaxProfiles, key);
            return 0u;
        }

        const uint32_t slot = m_Count++;
        m_Slots[slot] = { key, validated };
        m_PathToSlot[key] = slot;
        m_Dirty = true;
        return slot;
    }

    void SubsurfaceProfileAtlas::RecordUploadIfDirty(RHI::RHICommandBuffer& cmd) {
        if (!m_Dirty || !m_AtlasTexture.IsValid() || !cmd.IsRecording()) {
            return;
        }

        auto& staging = m_StagingBuffers[m_StagingCursor];
        if (!staging.IsValid()) {
            return;
        }

        std::vector<uint8_t> packed(m_AlignedSlicePitch, 0u);
        for (uint32_t profileIdx = 0u; profileIdx < kMaxProfiles; ++profileIdx) {
            const SubsurfaceProfileDocument& doc =
                (profileIdx < m_Count) ? m_Slots[profileIdx].Doc : m_Slots[0].Doc;
            glm::vec4 rows[4]{};
            PackSubsurfaceProfileAtlasRows(doc, rows);
            for (uint32_t row = 0u; row < kAtlasHeight; ++row) {
                uint8_t* rowPtr = packed.data() + static_cast<size_t>(row) * m_AlignedRowPitch;
                auto* halfDst = reinterpret_cast<uint16_t*>(rowPtr + static_cast<size_t>(profileIdx) * 8u);
                PackVec4Half(rows[row], halfDst);
            }
        }

        if (!staging.UpdateData(packed.data(), packed.size(), 0u)) {
            return;
        }

        cmd.KeepAlive(m_AtlasTexture.AcquireLease());
        cmd.KeepAlive(staging.AcquireLease());

        nri::TextureRegionDesc region{};
        region.width = static_cast<nri::Dim_t>(kAtlasWidth);
        region.height = static_cast<nri::Dim_t>(kAtlasHeight);
        region.depth = 1u;
        region.planes = nri::PlaneBits::ALL;

        nri::TextureDataLayoutDesc layout{};
        layout.offset = 0u;
        layout.rowPitch = m_AlignedRowPitch;
        layout.slicePitch = m_AlignedSlicePitch;

        cmd.UploadBufferToTexture(*m_AtlasTexture.GetNative(), region, *staging.GetNative(), layout);
        cmd.TransitionTexture(m_AtlasTexture.GetNative(), RHI::RHIResourceLayout::CopyDest, RHI::RHIResourceLayout::ShaderResource);

        m_StagingCursor = (m_StagingCursor + 1u) % kStagingSlots;
        m_Dirty = false;
    }

} // namespace Kite
