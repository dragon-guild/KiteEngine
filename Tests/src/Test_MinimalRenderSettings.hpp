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

#include <Kite/SceneRenderSettings.hpp>

namespace Kite::TestSupport {

    // Legacy minimal offscreen test baseline (pre-M30 all-off optional post/GI/VSM toggles).
    // Tests that manually build an explicit minimal RHIViewTargetDesc (e.g. without GTAO, Bloom,
    // AutoExposure, PlanarReflections, VolumetricFog, TAA, or VSM) start from this baseline and opt
    // into only the specific features validated by that test.
    inline SceneRenderSettings MakeMinimalRenderSettings() {
        SceneRenderSettings s{};
        s.EnableToneMapping = false;
        s.EnableFXAA = false;
        s.EnableGTAO = false;
        s.EnableContactShadows = false;
        s.EnableSSR = false;
        s.EnablePlanarReflections = false;
        s.EnableVolumetricFog = false;
        s.EnableDDGI = false;
        s.EnableBloom = false;
        s.EnableAutoExposure = false;
        s.EnableTAA = false;
        s.EnableClusteredLighting = false;
        s.EnableBindlessMaterials = false;
        s.EnableVirtualShadowMaps = false;
        s.ReflectionCaptureMaxProbesPerFrame = 1u;
        s.ReflectionCaptureMaxFacesPerFrame = 6u;
        s.QualityPreset = RenderQualityPreset::Custom;
        return s;
    }

} // namespace Kite::TestSupport
