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

#include <Kite/PostProcessService.hpp>
#include <cmath>

namespace Kite {

    PostProcessPolicy PostProcessService::BuildPolicy(const SceneRenderSettings& settings, bool hdrOutput) const {
        PostProcessPolicy policy;
        policy.ToneMapping = settings.EnableToneMapping;
        policy.Bloom = settings.EnableBloom;
        policy.AutoExposure = settings.EnableAutoExposure;
        policy.Output = hdrOutput ? PostProcessOutput::HDR : PostProcessOutput::SDR;
        policy.ToneMappingMode = settings.ToneMappingMode;
        policy.Exposure = settings.Exposure;
        policy.Gamma = settings.Gamma;
        policy.WhitePoint = settings.WhitePoint;
        policy.BloomThreshold = settings.BloomThreshold;
        policy.BloomIntensity = settings.BloomIntensity;
        policy.BloomKnee = settings.BloomKnee;
        policy.BloomRadius = settings.BloomRadius;
        policy.AutoExposureMin = std::min(settings.AutoExposureMin, settings.AutoExposureMax);
        policy.AutoExposureMax = std::max(settings.AutoExposureMin, settings.AutoExposureMax);
        policy.AutoExposureSpeed = std::max(settings.AutoExposureSpeed, 0.0f);
        policy.AutoExposureKeyValue = std::max(settings.AutoExposureKeyValue, 0.0001f);
        if (settings.MSAASamples > 1) policy.AntiAliasing = PostProcessAA::MSAA;
        else if (settings.EnableTAA) policy.AntiAliasing = PostProcessAA::TAA;
        else if (settings.EnableFXAA) policy.AntiAliasing = PostProcessAA::FXAA;
        return policy;
    }

    void PostProcessService::BeginFrame(const SceneRenderSettings& settings, bool hdrOutput) {
        const PostProcessPolicy next = BuildPolicy(settings, hdrOutput);
        if (!m_Configured || next.Output != m_Policy.Output || next.AntiAliasing != m_Policy.AntiAliasing) {
            m_AdaptedExposure = next.Exposure;
        }
        m_Policy = next;
        m_AdaptedExposure = std::clamp(m_AdaptedExposure, m_Policy.AutoExposureMin, m_Policy.AutoExposureMax);
        m_Configured = true;
    }

    void PostProcessService::Reset() {
        m_Policy = {};
        m_AdaptedExposure = 1.0f;
        m_Configured = false;
    }

    float PostProcessService::UpdateExposure(float averageLuminance, float deltaSeconds) {
        if (!m_Configured || !m_Policy.AutoExposure) {
            m_AdaptedExposure = m_Policy.Exposure;
            return m_AdaptedExposure;
        }
        const float luminance = std::max(averageLuminance, 0.0001f);
        const float target = std::clamp(m_Policy.AutoExposureKeyValue / luminance,
                                       m_Policy.AutoExposureMin, m_Policy.AutoExposureMax);
        const float blend = 1.0f - std::exp(-std::max(deltaSeconds, 0.0f) * m_Policy.AutoExposureSpeed);
        m_AdaptedExposure = std::clamp(m_AdaptedExposure + (target - m_AdaptedExposure) * blend,
                                       m_Policy.AutoExposureMin, m_Policy.AutoExposureMax);
        return m_AdaptedExposure;
    }
}
