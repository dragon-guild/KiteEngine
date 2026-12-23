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

#include <Kite/Path.hpp>
#include <Kite/VFXStudioPanel.hpp>
#include <Kite/CurveEditorWidget.hpp>
#include <Kite/EditorTheme.hpp>
#include <Kite/EditorIcons.hpp>
#include <Kite/EditorWidgets.hpp>
#include <Kite/Components.hpp>
#include <Kite/LightingComponents.hpp>
#include <Kite/VFXComponents.hpp>
#include <Kite/VFXMaterialBinding.hpp>
#include <Kite/RenderService.hpp>
#include <Kite/RHIMeshRegistry.hpp>
#include <Kite/FileSystem.hpp>
#include <Kite/Scene.hpp>
#include <Kite/RHI/RHIDevice.hpp>
#include <Kite/ParticleMeshSampler.hpp>
#include <Kite/ShaderDragDropDecoder.hpp>
#include <Kite/AssetDSL.hpp>
#include <Kite/VFXHashPRNG.hpp>
#include <Kite/VFXRoutePolicy.hpp>
#include <imgui.h>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <iostream>
#include <algorithm>
#include <atomic>
#include <cstring>
#include <limits>
#include <thread>
#include <unordered_map>
