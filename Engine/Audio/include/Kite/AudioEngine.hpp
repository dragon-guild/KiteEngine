// Copyright 2026 Nguyen Phong (phong-nn) <nguyenphong0210pt@gmail.com>
//
// Licensed under the Apache License, Version 2.0 (the "License");
// you may not use this file except in compliance with the License.
// You may obtain a copy of the License at
//
//     http://www.apache.org/licenses/LICENSE-2.0
//
// Unless required by applicable law or agreed to in writing, software
// distributed under the License is distributed on an "AS IS" BASIS,
// WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
// See the License for the specific language governing permissions and
// limitations under the License.

#pragma once
#include <Kite/Export.hpp>
#include <Kite/Types.hpp>
#include <Kite/AudioBusGraph.hpp>
#include <Kite/AudioClip.hpp>
#include <Kite/AudioMixerSnapshot.hpp>
#include <Kite/AudioSource.hpp>
#include <Kite/AudioListener.hpp>
#include <Kite/SoundCue.hpp>
#include <Kite/SoundCueEvaluator.hpp>
#include <Kite/VoicePool.hpp>
#include <glm/glm.hpp>
#include <cstdint>
#include <string>
#include <memory>
#include <unordered_map>
#include <vector>
#include <mutex>

struct ma_engine;

namespace Kite {

    struct AudioEngineSpecification {
        u32 SampleRate = 48000;
        u32 Channels = 2;
        f32 MasterVolume = 1.0f;
        u32 MaxActiveVoices = 64;
        f32 DopplerFactor = 1.0f;
        bool HeadlessSafe = true;
        bool NoDevice = false;
        std::vector<AudioBusDefaultConfig> BusDefaults;
    };

    class AudioEngine {
    public:
        KITE_API static bool Init(const AudioEngineSpecification& spec = AudioEngineSpecification{});
        KITE_API static void Shutdown();
        KITE_API static bool IsInitialized();
        KITE_API static bool IsHeadless();

        KITE_API static void SetMasterVolume(f32 volume);
        KITE_API static f32 GetMasterVolume();

        KITE_API static void Update();
        KITE_API static void Update(f32 deltaTimeSeconds);
        KITE_API static bool ReadPCMFrames(float* outFrames, uint64_t frameCount, uint64_t* outFramesRead = nullptr);

        // One-shot audio playback helpers
        KITE_API static void PlayOneShot(const std::string& filepath, f32 volume = 1.0f, f32 pitch = 1.0f);
        KITE_API static void PlayOneShot3D(const std::string& filepath, const glm::vec3& position, f32 volume = 1.0f, f32 pitch = 1.0f);

        // M61 SoundCue, Bus Graph, Mixer Snapshot & VoicePool APIs
        KITE_API static AudioBusGraph& GetBusGraph();
        KITE_API static AudioMixerController& GetMixerController();
        KITE_API static VoicePool& GetVoicePool();
        KITE_API static SoundCueEvaluator& GetCueEvaluator();

        KITE_API static void ApplyBusDefaults(const std::vector<AudioBusDefaultConfig>& defaults);
        KITE_API static bool SetBusVolume(const std::string& busName, f32 volume);
        KITE_API static f32 GetBusVolume(const std::string& busName);
        KITE_API static bool PushMixerSnapshot(const std::string& snapshotName, f32 fadeSeconds = 0.25f);
        KITE_API static bool PopMixerSnapshot(f32 fadeSeconds = 0.25f);
        KITE_API static void SetGlobalAudioSwitch(const std::string& paramName, const std::string& value);
        KITE_API static std::string GetGlobalAudioSwitch(const std::string& paramName);
        KITE_API static void SetGlobalDopplerFactor(f32 factor);
        KITE_API static f32 GetGlobalDopplerFactor();

        KITE_API static VoiceHandle PlaySoundCue(const SoundCueAsset& cue,
                                                 bool spatialized,
                                                 const glm::vec3& position,
                                                 f32 volumeScale = 1.0f,
                                                 f32 pitchScale = 1.0f,
                                                 const std::unordered_map<std::string, std::string>* switchOverrides = nullptr,
                                                 SoundCueEvalResult* outEval = nullptr);
        KITE_API static VoiceHandle PlaySoundCuePath(const std::string& cuePath,
                                                     bool spatialized,
                                                     const glm::vec3& position,
                                                     f32 volumeScale = 1.0f,
                                                     f32 pitchScale = 1.0f,
                                                     const std::unordered_map<std::string, std::string>* switchOverrides = nullptr,
                                                     SoundCueEvalResult* outEval = nullptr);

        // Native miniaudio engine handle access
        KITE_API static ma_engine* GetNativeEngine();

    private:
        static bool s_Initialized;
        static bool s_HeadlessMode;
        static f32 s_MasterVolume;
        static f32 s_GlobalDopplerFactor;
        static std::unique_ptr<ma_engine> s_NativeEngine;
        static std::vector<std::shared_ptr<AudioSource>> s_ActiveOneShots;
        static std::mutex s_AudioMutex;
        static AudioBusGraph s_BusGraph;
        static AudioMixerController s_MixerController;
        static VoicePool s_VoicePool;
        static SoundCueEvaluator s_CueEvaluator;
        static std::unordered_map<std::string, std::string> s_GlobalSwitches;
    };

}
