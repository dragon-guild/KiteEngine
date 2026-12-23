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

add_library(KitePluginRuntime OBJECT
    src/PluginRuntime.cpp
)
add_library(Kite::PluginRuntime ALIAS KitePluginRuntime)
target_include_directories(KitePluginRuntime PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
)
target_link_libraries(KitePluginRuntime PUBLIC Kite::Plugin Kite::PluginSDK)
if(UNIX AND NOT APPLE)
    target_link_libraries(KitePluginRuntime PRIVATE dl)
endif()
if(MSVC)
    target_compile_options(KitePluginRuntime PRIVATE /W4 /FS)
endif()

if(KITE_BUILD_SHARED_ENGINE)
    target_compile_definitions(KitePluginRuntime PRIVATE KITE_BUILDING_ENGINE_DLL)
endif()

