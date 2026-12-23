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
    kite_add_plugin_module(FoliageRuntime runtime
        Runtime/src/FoliagePluginRuntime.cpp
        Runtime/src/FoliageContainer.cpp
        Runtime/src/FoliagePersistence.cpp
        Runtime/src/FoliageVolumeDsl.cpp
        Runtime/src/FoliageScatterEngine.cpp
        Runtime/src/FoliageProceduralGrass.cpp
        Runtime/src/FoliageCellManager.cpp
        Runtime/src/FoliagePhysicsPool.cpp
    )
    if(TARGET FoliageRuntime)
        target_include_directories(FoliageRuntime PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/Runtime/include")
    endif()
    kite_add_plugin_module(FoliageEditor editor
        Editor/src/FoliagePluginEditor.cpp
        Editor/src/FoliageSpeciesPalettePanel.cpp
        Editor/src/FoliageBrushes.cpp
        Editor/src/FoliageSelection.cpp
    )
    if(TARGET FoliageEditor)
        target_include_directories(FoliageEditor PRIVATE
            "${CMAKE_CURRENT_SOURCE_DIR}/Runtime/include"
            "${CMAKE_CURRENT_SOURCE_DIR}/Editor/include"
        )
        target_link_libraries(FoliageEditor PRIVATE FoliageRuntime)
    endif()
    return()
endif()
