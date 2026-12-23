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

add_library(KiteNavigation OBJECT
    src/NavigationModule.cpp
    src/NavGeometryBuilder.cpp
    src/NavMeshTileCache.cpp
    src/NavigationWorld.cpp
    src/NavMeshBaker.cpp
    src/NavMeshSerializer.cpp
)
add_library(Kite::Navigation ALIAS KiteNavigation)

target_include_directories(KiteNavigation PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
)

target_link_libraries(KiteNavigation
    PUBLIC
        Kite::Core
    PRIVATE
        KiteRecastNavigation
)

if(KITE_BUILD_SHARED_ENGINE)
    target_compile_definitions(KiteNavigation PRIVATE KITE_BUILDING_ENGINE_DLL)
endif()
if(KITE_ENABLE_PROFILER)
    target_compile_definitions(KiteNavigation PUBLIC KITE_ENABLE_PROFILER=1)
endif()
if(MSVC)
    target_compile_options(KiteNavigation PRIVATE /FS)
endif()
