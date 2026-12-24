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

add_library(KiteAudio OBJECT
    src/miniaudio_impl.cpp
    src/AudioEngine.cpp
    src/AudioClip.cpp
    src/AudioSource.cpp
    src/AudioListener.cpp
    src/SoundCue.cpp
    src/SoundCueEvaluator.cpp
    src/VoicePool.cpp
    src/AudioBusGraph.cpp
    src/AudioMixerSnapshot.cpp
    src/AudioAcoustics.cpp
    src/SurfaceAudioTable.cpp
)
add_library(Kite::Audio ALIAS KiteAudio)

target_include_directories(KiteAudio PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<BUILD_INTERFACE:${CMAKE_SOURCE_DIR}/ThirdParty/miniaudio>
)

target_link_libraries(KiteAudio
    PUBLIC
        Kite::Core
)

if(KITE_BUILD_SHARED_ENGINE)
    target_compile_definitions(KiteAudio PRIVATE KITE_BUILDING_ENGINE_DLL)
endif()
