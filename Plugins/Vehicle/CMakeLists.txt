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

kite_add_plugin_module(VehicleRuntime runtime
    Runtime/src/VehiclePluginRuntime.cpp
    Runtime/src/VehicleAssemblySolver.cpp
    Runtime/src/VehicleModularRuntime.cpp
    Runtime/src/VehiclePowertrainSolver.cpp
    Runtime/src/VehiclePowertrainRuntime.cpp
    Runtime/src/VehicleWheelSolver.cpp
    Runtime/src/VehicleWheelRuntime.cpp
    Runtime/src/VehicleTrackSolver.cpp
    Runtime/src/VehicleTrackVisuals.cpp
    Runtime/src/VehicleTrackRuntime.cpp
    Runtime/src/VehicleContraptionBuilder.cpp
    Runtime/src/VehicleEcosystemCoupling.cpp
    Runtime/src/VehicleNetReplication.cpp
    Runtime/src/VehicleAeroWing.cpp
    Runtime/src/VehicleRotorBEMT.cpp
    Runtime/src/VehicleJetAndFCS.cpp
)
target_include_directories(VehicleRuntime PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/Runtime/include"
)

kite_add_plugin_module(VehicleEditor editor
    Editor/src/VehiclePluginEditor.cpp
)
if(TARGET VehicleEditor)
target_include_directories(VehicleEditor PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/Runtime/include"
)
endif()
