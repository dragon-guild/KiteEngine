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

add_executable(KiteCooker
    src/Main.cpp
    src/AnimClipCli.cpp
    src/AICli.cpp
    src/FractureCli.cpp
    src/MeshCli.cpp
    src/MotionMatchCli.cpp
    src/PluginCli.cpp
    src/SplineCli.cpp
    src/VFXCli.cpp
    src/VehicleCli.cpp
    src/WeatherCli.cpp
)

target_link_libraries(KiteCooker PRIVATE
    Kite::Cooker
    Kite::Engine
)

if(MSVC)
    target_compile_options(KiteCooker PRIVATE /FS)
endif()

kite_stage_runtime_dlls(KiteCooker WITH_DXC)
