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

#include "GeometrySurfacePass.hpp"
#include "ForwardOpaquePass.hpp"
#include "SceneDrawListBuilder.hpp"
#include "SceneFrameState.hpp"
#include "VFXTranslucentPass.hpp"
#include <Kite/RenderContracts.hpp>
#include <Kite/ScenePassConstants.hpp>
#include <Kite/RHI/RHIMaterial.hpp>
#include <Kite/RHI/RHISampler.hpp>
#include <algorithm>
#include <glm/gtc/matrix_inverse.hpp>


namespace Kite::Passes::Detail {
    using namespace RHI;
    inline constexpr uint32_t kGeometryForwardTextureCount = static_cast<uint32_t>(RHITextureSlot::Count) + 7;
} // namespace Kite::Passes::Detail
