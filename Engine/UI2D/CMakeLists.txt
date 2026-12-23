# Copyright 2026 Nguyen Phong (phong-nn) <nguyenphong0210pt@gmail.com>
#
# Licensed under the Apache License, Version 2.0 (the "License");
# you may not use this file except in compliance with the License.
# You may obtain a copy of the License at
#
#     http://www.apache.org/licenses/LICENSE-2.0
#
# Unless required by applicable law or agreed to in writing, software
# distributed under the License is distributed on an "AS IS" BASIS,
# WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
# See the License for the specific language governing permissions and
# limitations under the License.

# ==============================================================================
# KiteUI2D Library (Decoupled In-Game UI Subsystem - Level 2)
# ==============================================================================
add_library(KiteUI2D OBJECT
    src/UITypes.cpp
    src/UICanvasMapping.cpp
    src/RectTransform.cpp
    src/UILayoutEngine.cpp
    src/Canvas2D.cpp
    src/UIFont.cpp
    src/UINode.cpp
    src/UIDocumentDef.cpp
    src/UIInstance.cpp
    src/UICanvasSession.cpp
    src/UIDocument.cpp
    src/UIParser.cpp
)
add_library(Kite::UI2D ALIAS KiteUI2D)

target_include_directories(KiteUI2D PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<BUILD_INTERFACE:${CMAKE_SOURCE_DIR}/ThirdParty/glm>
)

target_link_libraries(KiteUI2D
    PUBLIC
        Kite::Core
        Kite::Platform
        Kite::Renderer
        Kite::RHI
)

kite_target_pch(KiteUI2D CORE)

if(KITE_BUILD_SHARED_ENGINE)
    target_compile_definitions(KiteUI2D PRIVATE KITE_BUILDING_ENGINE_DLL)
endif()
