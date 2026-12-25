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

add_library(KitePluginServices STATIC
    src/PluginServices.cpp
    src/PluginScene.cpp
    src/PluginSchemaBridge.cpp
    src/ProceduralGeometryService.cpp
    src/ProceduralGeometryService_Nanite.cpp
    src/ProceduralGeometryService_Staging.cpp
    src/AssetIOService.cpp
    src/PhysicsServiceExtensions.cpp
    src/PhysicsServiceExtensions_V2.cpp
    src/NavigationServiceExtensions.cpp
    src/PluginServices_Environment.cpp
    src/PluginBusService.cpp
    src/WorldQueryService.cpp
    src/EditorViewportToolService.cpp
    src/EditorPanelService.cpp
    src/EditorPanelService_Host.cpp
    src/NetworkTransportService.cpp)
add_library(Kite::PluginServices ALIAS KitePluginServices)
target_include_directories(KitePluginServices PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_include_directories(KitePluginServices PRIVATE "${CMAKE_BINARY_DIR}/PluginSDK/$<CONFIG>")
target_link_libraries(KitePluginServices PUBLIC Kite::Engine Kite::RuntimeHost)
if(MSVC)
    target_compile_options(KitePluginServices PRIVATE /bigobj /FS)
endif()
