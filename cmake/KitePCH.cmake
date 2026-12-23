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

set(KITE_USE_PCH ${KITE_ENABLE_PCH})
if(KITE_USE_PCH AND KITE_ENABLE_SCCACHE AND MSVC)
    message(STATUS "KiteEngine: disabling KITE_USE_PCH when KITE_ENABLE_SCCACHE=ON on MSVC (sccache skips /Yc /Fp PCH units)")
    set(KITE_USE_PCH OFF)
endif()

function(kite_target_pch target_name layer)
    if(NOT KITE_USE_PCH OR NOT TARGET "${target_name}")
        return()
    endif()

    if(layer STREQUAL "CORE")
        set(_pch_header "${CMAKE_SOURCE_DIR}/Engine/Core/include/Kite/KiteCorePCH.hpp")
    elseif(layer STREQUAL "SCENE")
        set(_pch_header "${CMAKE_SOURCE_DIR}/Engine/Scene/include/Kite/KiteScenePCH.hpp")
    else()
        message(FATAL_ERROR "Unknown kite_target_pch layer '${layer}' for target '${target_name}'")
    endif()

    target_precompile_headers("${target_name}" PRIVATE "${_pch_header}")
endfunction()
