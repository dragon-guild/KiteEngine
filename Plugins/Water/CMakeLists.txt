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

if(COMMAND kite_add_plugin_module)
    kite_add_plugin_module(WaterRuntime runtime
        Runtime/src/WaterPersistence.cpp
        Runtime/src/WaterSpatialIndex.cpp
        Runtime/src/WaterBuoyancySystem.cpp
        Runtime/src/WaterClipmapBuilder.cpp
        Runtime/src/WaterLakeMeshBuilder.cpp
        Runtime/src/WaterRuntimeExports.cpp
        Runtime/src/WaterPluginRuntime.cpp
    )
    if(TARGET WaterRuntime)
        target_include_directories(WaterRuntime PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/Runtime/include")
        target_compile_definitions(WaterRuntime PRIVATE KITE_WATER_RUNTIME_EXPORTS)
    endif()
    kite_add_plugin_module(WaterEditor editor
        Editor/src/WaterPluginEditor.cpp
        Editor/src/WaterEditorInspectors.cpp
        Editor/src/WaterEditorViewportTool.cpp
    )
    if(TARGET WaterEditor)
        target_include_directories(WaterEditor PRIVATE
            "${CMAKE_CURRENT_SOURCE_DIR}/Runtime/include"
            "${CMAKE_CURRENT_SOURCE_DIR}/Editor/include"
            "${CMAKE_CURRENT_SOURCE_DIR}/Editor/src"
        )
        target_link_libraries(WaterEditor PRIVATE WaterRuntime)
    endif()
    return()
endif()
