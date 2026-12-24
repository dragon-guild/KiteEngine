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
#include <Kite/AudioClip.hpp>
#include <glm/glm.hpp>
#include <memory>
#include <string>

struct ma_sound;

namespace Kite {

    struct KiteAudioLpfNode;

    enum class AttenuationModel {
        None = 0,
        Inverse,
        Linear,
        Exponential
    };

    enum class SoundPlayState {
        Stopped = 0,
        Playing,
        Paused
    };

    class AudioSource {
    public:
        KITE_API AudioSource();
        KITE_API explicit AudioSource(const std::shared_ptr<AudioClip>& clip);
        KITE_API explicit AudioSource(const std::string& filepath, bool streamFromDisk = false);
        KITE_API ~AudioSource();

        AudioSource(const AudioSource&) = delete;
        AudioSource& operator=(const AudioSource&) = delete;

        KITE_API AudioSource(AudioSource&& other) noexcept;
        KITE_API AudioSource& operator=(AudioSource&& other) noexcept;

        KITE_API bool Load(const std::shared_ptr<AudioClip>& clip);
        KITE_API bool Load(const std::string& filepath, bool streamFromDisk = false);
        KITE_API void Unload();

        KITE_API void Play();
        KITE_API void Pause();
        KITE_API void Stop();
        KITE_API void Rewind();

        KITE_API bool IsPlaying() const;
        KITE_API bool IsPaused() const;
        KITE_API bool IsStopped() const;
        KITE_API SoundPlayState GetPlayState() const;

        KITE_API void SetLooping(bool loop);
        bool IsLooping() const { return m_Looping; }

        KITE_API void SetVolume(f32 volume);
        f32 GetVolume() const { return m_Volume; }

        KITE_API void SetPitch(f32 pitch);
        f32 GetPitch() const { return m_Pitch; }

        // 3D Spatial Audio properties
        KITE_API void SetSpatial(bool spatial);
        bool IsSpatial() const { return m_Spatial; }

        KITE_API void SetPosition(const glm::vec3& position);
        glm::vec3 GetPosition() const { return m_Position; }

        KITE_API void SetVelocity(const glm::vec3& velocity);
        glm::vec3 GetVelocity() const { return m_Velocity; }

        KITE_API void SetDirection(const glm::vec3& direction);
        glm::vec3 GetDirection() const { return m_Direction; }

        KITE_API void SetAttenuationModel(AttenuationModel model);
        AttenuationModel GetAttenuationModel() const { return m_AttenuationModel; }

        KITE_API void SetMinDistance(f32 minDistance);
        f32 GetMinDistance() const { return m_MinDistance; }

        KITE_API void SetMaxDistance(f32 maxDistance);
        f32 GetMaxDistance() const { return m_MaxDistance; }

        KITE_API void SetRollOff(f32 rollOff);
        f32 GetRollOff() const { return m_RollOff; }

        KITE_API void SetDopplerFactor(f32 factor);
        f32 GetDopplerFactor() const { return m_DopplerFactor; }

        KITE_API void SetCone(f32 innerAngleRadians, f32 outerAngleRadians, f32 outerGain);
        f32 GetConeInnerAngle() const { return m_ConeInnerAngle; }
        f32 GetConeOuterAngle() const { return m_ConeOuterAngle; }
        f32 GetConeOuterGain() const { return m_ConeOuterGain; }

        KITE_API void SetBus(const std::string& busName);
        const std::string& GetBus() const { return m_BusName; }

        KITE_API void SetLowPassCutoffHz(f32 cutoffHz);
        f32 GetLowPassCutoffHz() const { return m_LowPassCutoffHz; }

        KITE_API f32 GetCursorSeconds() const;
        KITE_API void SetCursorSeconds(f32 seconds);

        std::shared_ptr<AudioClip> GetClip() const { return m_Clip; }

        KITE_API static std::shared_ptr<AudioSource> Create(const std::shared_ptr<AudioClip>& clip);
        KITE_API static std::shared_ptr<AudioSource> Create(const std::string& filepath, bool streamFromDisk = false);

    private:
        std::shared_ptr<AudioClip> m_Clip;
        std::unique_ptr<ma_sound> m_Sound;
        std::unique_ptr<KiteAudioLpfNode> m_LpfNode;
        bool m_LpfNodeReady = false;
        f32 m_LastAppliedLpfHz = 20000.0f;
        std::string m_BusName = "SFX";
        f32 m_LowPassCutoffHz = 20000.0f;

        f32 m_Volume = 1.0f;
        f32 m_Pitch = 1.0f;
        bool m_Looping = false;
        bool m_Spatial = true;

        glm::vec3 m_Position = glm::vec3(0.0f);
        glm::vec3 m_Velocity = glm::vec3(0.0f);
        glm::vec3 m_Direction = glm::vec3(0.0f, 0.0f, -1.0f);

        AttenuationModel m_AttenuationModel = AttenuationModel::Inverse;
        f32 m_MinDistance = 1.0f;
        f32 m_MaxDistance = 50.0f;
        f32 m_RollOff = 1.0f;
        f32 m_DopplerFactor = 1.0f;

        f32 m_ConeInnerAngle = 6.2831853f; // 2 * PI (omnidirectional by default)
        f32 m_ConeOuterAngle = 6.2831853f;
        f32 m_ConeOuterGain = 0.0f;

        bool m_IsInitialized = false;
    };

}
