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

#include <Kite/RHICascadedShadows.hpp>
#include <algorithm>
#include <cmath>
namespace Kite {
using namespace RHI;
bool RHICascadedShadows::Init() {
    RHI::RHIBufferRingDesc ringDesc{};
    ringDesc.BufferDesc = RHIBufferDesc::Constant(sizeof(m_Constants), RHIMemoryLocation::HostUpload, "CascadeReceiver");
    ringDesc.MinSlots = 3;
    ringDesc.MaxSlots = 8;
    const RHICascadeConstants initialConstants{};
    if (!m_ReceiverRing.Init(ringDesc, &initialConstants) || !m_Depth.Init()) return false;
    m_Supported = m_Depth.IsSupported();
    return true;
}
void RHICascadedShadows::Shutdown(){m_Depth.Shutdown();m_ReceiverRing.Shutdown();m_Constants={};m_Supported=false;m_Diagnostic.clear();}
nri::Descriptor* RHICascadedShadows::GetSRV() const{return m_Depth.GetSRV();}
bool RHICascadedShadows::Prepare(const RenderWorld& world,const PerspectiveCamera& camera,const SceneRenderSettings& settings,MaterialTextureCache& textures,const ShadowSkinningInputs* skinning,const ShadowGPUIndirectInputs* gpuIndirect,bool skipDirectionalCSM) {
    m_Constants={};m_Diagnostic.clear();std::vector<ShadowDepthView> views;
    auto* receiver = m_ReceiverRing.AcquireIdle();
    if (!receiver) return false;
    auto disabled=[&]{return m_Depth.Prepare(world,textures,views,0,false,false,skinning,ShadowLODSelectionPolicy{},nullptr)&&receiver->UpdateData(&m_Constants,sizeof(m_Constants));};
    if(skipDirectionalCSM||!settings.EnableShadows||!world.DirectionalLight||!world.DirectionalLight->CastsShadows)return disabled();
    if(!m_Supported){m_Diagnostic="CSM_UNSUPPORTED_FORMAT: D32 depth sampling/attachment is unavailable; shadows disabled.";return disabled();}
    if(camera.GetNearClip()<=0){m_Diagnostic="CSM_CAMERA_RANGE: non-positive camera near clip has no positive-depth cascade policy; shadows disabled.";return disabled();}
    const auto& light=*world.DirectionalLight;
    CascadedShadowMapSettings config;
    config.CascadeCount=settings.ShadowCascadeCount;config.Resolution=light.ShadowQuality==0?1024:light.ShadowQuality==2?4096:2048;
    config.NearClip=camera.GetNearClip();config.FarClip=camera.GetFarClip();config.MaxDistance=std::min(light.MaxShadowDistance,config.FarClip);config.SplitLambda=light.CascadeSplitLambda;
    config.DepthBias=light.ShadowBias;config.SlopeBias=light.ShadowSlopeBias;config.NormalBias=light.ShadowNormalBias;
    if(!std::isfinite(light.MaxShadowDistance)||!std::isfinite(light.ShadowFilterRadius)||light.ShadowFilterRadius<0||!m_CPU.Configure(config,&m_Diagnostic)||!m_CPU.Update(camera.GetViewMatrix(),camera.GetUnclippedProjectionMatrixZO(),light.Direction,&m_Diagnostic)) {
        if(m_Diagnostic.empty())m_Diagnostic="CSM_INVALID_SETTINGS: shadow distance/filter must be finite and non-negative.";return false;
    }
    const auto size=config.Resolution*2;
    m_Constants.Atlas={config.CascadeCount,1.f/size,config.Resolution,config.NearClip};
    constexpr float kReferenceOrthoDepthRange = 12.0f;
    const float cascade0DepthRange = (config.CascadeCount > 0u)
        ? std::max(m_CPU.GetCascade(0).DepthRange, 1.0f)
        : kReferenceOrthoDepthRange;
    const float depthBiasScale = std::min(1.0f, kReferenceOrthoDepthRange / cascade0DepthRange);
    m_Constants.Bias = {
        config.DepthBias * depthBiasScale,
        config.SlopeBias * depthBiasScale,
        config.NormalBias,
        std::min(light.ShadowFilterRadius, 2.0f)
    };
    for(uint32_t c=0;c<config.CascadeCount;++c){
        const auto& cascade=m_CPU.GetCascade(c);
        m_Constants.Matrices[c]=cascade.LightViewProjection;
        m_Constants.Splits[c]=cascade.FarDistance;
        ShadowDepthView view{};
        view.Matrix = cascade.LightViewProjection;
        view.X = (c%2)*config.Resolution;
        view.Y = (c/2)*config.Resolution;
        view.Size = config.Resolution;
        view.ProjectionKind = ShadowViewProjectionKind::OrthographicCascade;
        view.CascadeIndex = c;
        view.TexelWorldSize = cascade.TexelWorldSize;
        views.push_back(view);
    }
    if(!receiver->UpdateData(&m_Constants,sizeof(m_Constants)))return false;
    const ShadowLODSelectionPolicy lodPolicy = ShadowLODSelectionPolicy::FromSettings(settings);
    const bool success=m_Depth.Prepare(world,textures,views,size,false,false,skinning,lodPolicy,gpuIndirect);m_Diagnostic=m_Depth.GetDiagnostic();
    if(m_Diagnostic.starts_with("SHADOW_"))m_Diagnostic.replace(0,7,"CSM_");
    return success;
}
bool RHICascadedShadows::Record(RHICommandBuffer& commands){return m_Depth.Record(commands);}
}
