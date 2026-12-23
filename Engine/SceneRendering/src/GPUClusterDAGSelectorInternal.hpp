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

#include <Kite/GPUClusterDAGSelector.hpp>
#include <Kite/GPUClusterCuller.hpp>
#include <Kite/RHI/RHIDevice.hpp>
#include <Kite/RHI/RHIShaderLibrary.hpp>

#include <algorithm>
#include <array>
#include <cstring>
#include <vector>


namespace Kite::Detail {

        inline bool UploadFailOpenHiZTexture(RHI::RHITexture& tex, float value) {
            auto& device = RHI::RHIDevice::Get();
            if (!device.CanSubmit() || !tex.IsValid()) {
                return false;
            }
            const uint32_t rowAlign = std::max<uint32_t>(
                1u, device.GetNRICore().GetDeviceDesc(*device.GetNRIDevice()).memoryAlignment.uploadBufferTextureRow);
            const uint32_t rowPitch = (4u + rowAlign - 1u) & ~(rowAlign - 1u);

            RHI::RHIBuffer uploadBuf;
            RHI::RHIBufferDesc bufDesc{};
            bufDesc.Size = rowPitch;
            bufDesc.MemoryLocation = RHI::RHIMemoryLocation::HostUpload;
            bufDesc.Usage = RHI::RHIBufferUsage::ShaderResource;
            bufDesc.DebugName = "DAGSelectorFailOpenHiZUpload";
            std::vector<uint8_t> bytes(rowPitch, 0u);
            std::memcpy(bytes.data(), &value, sizeof(value));
            if (!uploadBuf.Init(bufDesc, bytes.data())) {
                return false;
            }

            RHI::RHICommandBuffer cmd;
            if (!cmd.Init() || !cmd.Begin()) {
                return false;
            }
            cmd.KeepAlive(tex.AcquireLease());
            cmd.KeepAlive(uploadBuf.AcquireLease());
            nri::TextureRegionDesc region{};
            region.width = 1;
            region.height = 1;
            region.depth = 1;
            nri::TextureDataLayoutDesc layout{};
            layout.rowPitch = rowPitch;
            layout.slicePitch = rowPitch;
            cmd.UploadBufferToTexture(*tex.GetNative(), region, *uploadBuf.GetNative(), layout);
            cmd.TransitionTexture(tex.GetNative(), RHI::RHIResourceLayout::CopyDest, RHI::RHIResourceLayout::ShaderResource);
            return cmd.End() && cmd.Submit() && device.WaitIdle();
        }


} // namespace Kite::Detail
