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

#include <Kite/AudioSource.hpp>
#include <Kite/AudioEngine.hpp>
#include <Kite/FileSystem.hpp>
#include <Kite/Log.hpp>
#include <Kite/Path.hpp>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <miniaudio.h>
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <mutex>
#include <unordered_map>

namespace Kite {

    namespace {
        struct SoundProtoDeleter {
            void operator()(ma_sound* s) const noexcept {
                if (!s) return;
                ma_sound_uninit(s);
                delete s;
            }
        };

        std::mutex s_ProtoCacheMutex;
        std::unordered_map<std::string, std::unique_ptr<ma_sound, SoundProtoDeleter>> s_ProtoCache;
        ma_engine* s_ProtoCacheEngine = nullptr;
        uint64_t s_ProtoCacheGen = 0;
        constexpr size_t kMaxProtoCacheEntries = 256u;
    }

    namespace Detail {
        void ClearAudioSourcePrototypeCache() {
            std::lock_guard<std::mutex> lock(s_ProtoCacheMutex);
            s_ProtoCache.clear();
            s_ProtoCacheEngine = nullptr;
            s_ProtoCacheGen = 0;
        }
    }

    struct KiteAudioLpfNode {
        ma_lpf_node Node{};
    };

    static ma_attenuation_model ToMAAttenuationModel(AttenuationModel model) {
        switch (model) {
            case AttenuationModel::None:        return ma_attenuation_model_none;
            case AttenuationModel::Inverse:     return ma_attenuation_model_inverse;
            case AttenuationModel::Linear:      return ma_attenuation_model_linear;
            case AttenuationModel::Exponential: return ma_attenuation_model_exponential;
            default:                            return ma_attenuation_model_inverse;
        }
    }

    AudioSource::AudioSource() = default;

    AudioSource::AudioSource(const std::shared_ptr<AudioClip>& clip) {
        Load(clip);
    }

    AudioSource::AudioSource(const std::string& filepath, bool streamFromDisk) {
        Load(filepath, streamFromDisk);
    }

    AudioSource::~AudioSource() {
        Unload();
    }

    AudioSource::AudioSource(AudioSource&& other) noexcept {
        *this = std::move(other);
    }

    AudioSource& AudioSource::operator=(AudioSource&& other) noexcept {
        if (this != &other) {
            Unload();

            m_Clip = std::move(other.m_Clip);
            m_Sound = std::move(other.m_Sound);
            m_LpfNode = std::move(other.m_LpfNode);
            m_LpfNodeReady = other.m_LpfNodeReady;
            m_LastAppliedLpfHz = other.m_LastAppliedLpfHz;
            m_BusName = std::move(other.m_BusName);
            m_LowPassCutoffHz = other.m_LowPassCutoffHz;
            m_Volume = other.m_Volume;
            m_Pitch = other.m_Pitch;
            m_Looping = other.m_Looping;
            m_Spatial = other.m_Spatial;
            m_Position = other.m_Position;
            m_Velocity = other.m_Velocity;
            m_Direction = other.m_Direction;
            m_AttenuationModel = other.m_AttenuationModel;
            m_MinDistance = other.m_MinDistance;
            m_MaxDistance = other.m_MaxDistance;
            m_RollOff = other.m_RollOff;
            m_DopplerFactor = other.m_DopplerFactor;
            m_ConeInnerAngle = other.m_ConeInnerAngle;
            m_ConeOuterAngle = other.m_ConeOuterAngle;
            m_ConeOuterGain = other.m_ConeOuterGain;
            m_IsInitialized = other.m_IsInitialized;

            other.m_LpfNodeReady = false;
            other.m_IsInitialized = false;
        }
        return *this;
    }

    bool AudioSource::Load(const std::shared_ptr<AudioClip>& clip) {
        if (!clip) return false;
        return Load(clip->GetFilePath(), clip->IsStreaming());
    }

    bool AudioSource::Load(const std::string& filepath, bool streamFromDisk) {
        Unload();

        if (filepath.empty()) return false;

        m_Clip = AudioClip::Create(filepath, streamFromDisk);
        if (!m_Clip || !m_Clip->IsLoaded()) {
            KITE_CORE_WARN("AudioSource: Failed to initialize clip from '{0}'", filepath);
            return false;
        }

        if (AudioEngine::IsHeadless() || !AudioEngine::IsInitialized()) {
            // Headless unit-testing fallback
            m_IsInitialized = true;
            return true;
        }

        ma_engine* engine = AudioEngine::GetNativeEngine();
        if (!engine) return false;

        const std::filesystem::path relPath = PathFromUtf8(filepath);
        const std::filesystem::path resolved = FileSystem::ResolveAssetPath(relPath);
        const std::filesystem::path loadPath = (!resolved.empty() && FileSystem::Exists(resolved)) ? resolved : relPath;
        if (loadPath.empty() || !FileSystem::Exists(loadPath)) {
            KITE_CORE_WARN("AudioSource: Audio file missing from VFS/filesystem: '{0}'", filepath);
            return false;
        }

        m_Sound = std::make_unique<ma_sound>();
        const std::string vfsPathUtf8 = PathToUtf8(loadPath);

        ma_uint32 flags = streamFromDisk ? MA_SOUND_FLAG_STREAM : MA_SOUND_FLAG_DECODE;
        auto* busGroup = static_cast<ma_sound_group*>(AudioEngine::GetBusGraph().GetNativeSoundGroup(m_BusName));
        ma_result result = MA_ERROR;

        if (!streamFromDisk) {
            const uint64_t gen = FileSystem::GetSourceGeneration();
            std::lock_guard<std::mutex> lock(s_ProtoCacheMutex);
            if (s_ProtoCacheEngine != engine || s_ProtoCacheGen != gen) {
                s_ProtoCache.clear();
                s_ProtoCacheEngine = engine;
                s_ProtoCacheGen = gen;
            }
            auto it = s_ProtoCache.find(vfsPathUtf8);
            if (it == s_ProtoCache.end() && s_ProtoCache.size() < kMaxProtoCacheEntries) {
                std::unique_ptr<ma_sound, SoundProtoDeleter> proto(new ma_sound());
                const ma_result protoRes = ma_sound_init_from_file(
                    engine,
                    vfsPathUtf8.c_str(),
                    MA_SOUND_FLAG_DECODE | MA_SOUND_FLAG_NO_DEFAULT_ATTACHMENT,
                    nullptr,
                    nullptr,
                    proto.get()
                );
                if (protoRes == MA_SUCCESS) {
                    it = s_ProtoCache.emplace(vfsPathUtf8, std::move(proto)).first;
                } else {
                    delete proto.release(); // init failed; delete without uninit
                }
            }
            if (it != s_ProtoCache.end() && it->second) {
                result = ma_sound_init_copy(engine, it->second.get(), MA_SOUND_FLAG_DECODE, busGroup, m_Sound.get());
            }
        }

        if (result != MA_SUCCESS) {
            result = ma_sound_init_from_file(
                engine,
                vfsPathUtf8.c_str(),
                flags,
                busGroup,
                nullptr,
                m_Sound.get()
            );
        }

        if (result != MA_SUCCESS) {
            KITE_CORE_WARN("AudioSource: miniaudio failed to initialize sound '{0}' (error: {1})", filepath, (int)result);
            m_Sound.reset();
            m_IsInitialized = false;
            return false;
        }

        m_IsInitialized = true;

        // Apply cached properties
        SetVolume(m_Volume);
        SetPitch(m_Pitch);
        SetLooping(m_Looping);
        SetSpatial(m_Spatial);
        SetPosition(m_Position);
        SetVelocity(m_Velocity);
        SetDirection(m_Direction);
        SetAttenuationModel(m_AttenuationModel);
        SetMinDistance(m_MinDistance);
        SetMaxDistance(m_MaxDistance);
        SetRollOff(m_RollOff);
        SetDopplerFactor(m_DopplerFactor);
        SetCone(m_ConeInnerAngle, m_ConeOuterAngle, m_ConeOuterGain);
        SetLowPassCutoffHz(m_LowPassCutoffHz);

        return true;
    }

    void AudioSource::Unload() {
        if (m_LpfNode && m_LpfNodeReady && AudioEngine::IsInitialized() && !AudioEngine::IsHeadless()) {
            ma_lpf_node_uninit(&m_LpfNode->Node, nullptr);
        }
        m_LpfNode.reset();
        m_LpfNodeReady = false;
        m_LastAppliedLpfHz = 20000.0f;
        if (m_Sound && m_IsInitialized && AudioEngine::IsInitialized() && !AudioEngine::IsHeadless()) {
            ma_sound_uninit(m_Sound.get());
        }
        m_Sound.reset();
        m_Clip = nullptr;
        m_IsInitialized = false;
    }

    void AudioSource::Play() {
        if (m_Sound && m_IsInitialized && !AudioEngine::IsHeadless()) {
            ma_sound_start(m_Sound.get());
        }
    }

    void AudioSource::Pause() {
        if (m_Sound && m_IsInitialized && !AudioEngine::IsHeadless()) {
            ma_sound_stop(m_Sound.get());
        }
    }

    void AudioSource::Stop() {
        if (m_Sound && m_IsInitialized && !AudioEngine::IsHeadless()) {
            ma_sound_stop(m_Sound.get());
            ma_sound_seek_to_pcm_frame(m_Sound.get(), 0);
        }
    }

    void AudioSource::Rewind() {
        if (m_Sound && m_IsInitialized && !AudioEngine::IsHeadless()) {
            ma_sound_seek_to_pcm_frame(m_Sound.get(), 0);
        }
    }

    bool AudioSource::IsPlaying() const {
        if (m_Sound && m_IsInitialized && !AudioEngine::IsHeadless()) {
            return ma_sound_is_playing(m_Sound.get()) == MA_TRUE;
        }
        return false;
    }

    bool AudioSource::IsPaused() const {
        return !IsPlaying() && (GetCursorSeconds() > 0.0f);
    }

    bool AudioSource::IsStopped() const {
        return !IsPlaying() && (GetCursorSeconds() == 0.0f);
    }

    SoundPlayState AudioSource::GetPlayState() const {
        if (IsPlaying()) return SoundPlayState::Playing;
        if (GetCursorSeconds() > 0.0f) return SoundPlayState::Paused;
        return SoundPlayState::Stopped;
    }

    void AudioSource::SetLooping(bool loop) {
        m_Looping = loop;
        if (m_Sound && m_IsInitialized && !AudioEngine::IsHeadless()) {
            ma_sound_set_looping(m_Sound.get(), loop ? MA_TRUE : MA_FALSE);
        }
    }

    void AudioSource::SetVolume(f32 volume) {
        m_Volume = std::max(0.0f, volume);
        if (m_Sound && m_IsInitialized && !AudioEngine::IsHeadless()) {
            ma_sound_set_volume(m_Sound.get(), m_Volume);
        }
    }

    void AudioSource::SetPitch(f32 pitch) {
        m_Pitch = std::clamp(pitch, 0.05f, 5.0f);
        if (m_Sound && m_IsInitialized && !AudioEngine::IsHeadless()) {
            ma_sound_set_pitch(m_Sound.get(), m_Pitch);
        }
    }

    void AudioSource::SetSpatial(bool spatial) {
        m_Spatial = spatial;
        if (m_Sound && m_IsInitialized && !AudioEngine::IsHeadless()) {
            ma_sound_set_spatialization_enabled(m_Sound.get(), spatial ? MA_TRUE : MA_FALSE);
        }
    }

    void AudioSource::SetPosition(const glm::vec3& position) {
        m_Position = position;
        if (m_Sound && m_IsInitialized && !AudioEngine::IsHeadless()) {
            ma_sound_set_position(m_Sound.get(), position.x, position.y, position.z);
        }
    }

    void AudioSource::SetVelocity(const glm::vec3& velocity) {
        m_Velocity = velocity;
        if (m_Sound && m_IsInitialized && !AudioEngine::IsHeadless()) {
            ma_sound_set_velocity(m_Sound.get(), velocity.x, velocity.y, velocity.z);
        }
    }

    void AudioSource::SetDirection(const glm::vec3& direction) {
        m_Direction = direction;
        if (m_Sound && m_IsInitialized && !AudioEngine::IsHeadless()) {
            ma_sound_set_direction(m_Sound.get(), direction.x, direction.y, direction.z);
        }
    }

    void AudioSource::SetAttenuationModel(AttenuationModel model) {
        m_AttenuationModel = model;
        if (m_Sound && m_IsInitialized && !AudioEngine::IsHeadless()) {
            ma_sound_set_attenuation_model(m_Sound.get(), ToMAAttenuationModel(model));
        }
    }

    void AudioSource::SetMinDistance(f32 minDistance) {
        m_MinDistance = std::max(0.001f, minDistance);
        if (m_Sound && m_IsInitialized && !AudioEngine::IsHeadless()) {
            ma_sound_set_min_distance(m_Sound.get(), m_MinDistance);
        }
    }

    void AudioSource::SetMaxDistance(f32 maxDistance) {
        m_MaxDistance = std::max(m_MinDistance, maxDistance);
        if (m_Sound && m_IsInitialized && !AudioEngine::IsHeadless()) {
            ma_sound_set_max_distance(m_Sound.get(), m_MaxDistance);
        }
    }

    void AudioSource::SetRollOff(f32 rollOff) {
        m_RollOff = std::max(0.0f, rollOff);
        if (m_Sound && m_IsInitialized && !AudioEngine::IsHeadless()) {
            ma_sound_set_rolloff(m_Sound.get(), m_RollOff);
        }
    }

    void AudioSource::SetDopplerFactor(f32 factor) {
        m_DopplerFactor = std::max(0.0f, factor);
        if (m_Sound && m_IsInitialized && !AudioEngine::IsHeadless()) {
            ma_sound_set_doppler_factor(m_Sound.get(), m_DopplerFactor);
        }
    }

    void AudioSource::SetCone(f32 innerAngleRadians, f32 outerAngleRadians, f32 outerGain) {
        m_ConeInnerAngle = innerAngleRadians;
        m_ConeOuterAngle = outerAngleRadians;
        m_ConeOuterGain = outerGain;
        if (m_Sound && m_IsInitialized && !AudioEngine::IsHeadless()) {
            ma_sound_set_cone(m_Sound.get(), innerAngleRadians, outerAngleRadians, outerGain);
        }
    }

    void AudioSource::SetBus(const std::string& busName) {
        m_BusName = busName.empty() ? "SFX" : busName;
        if (m_Sound && m_IsInitialized && AudioEngine::IsInitialized() && !AudioEngine::IsHeadless() && !m_LpfNodeReady) {
            ma_engine* engine = AudioEngine::GetNativeEngine();
            auto* group = static_cast<ma_sound_group*>(AudioEngine::GetBusGraph().GetNativeSoundGroup(m_BusName));
            ma_node* target = group ? reinterpret_cast<ma_node*>(group) : (engine ? ma_engine_get_endpoint(engine) : nullptr);
            if (target) {
                ma_node_attach_output_bus(reinterpret_cast<ma_node*>(m_Sound.get()), 0, target, 0);
            }
        }
    }

    void AudioSource::SetLowPassCutoffHz(f32 cutoffHz) {
        m_LowPassCutoffHz = std::clamp(cutoffHz, 80.0f, 20000.0f);
        if (!m_Sound || !m_IsInitialized || !AudioEngine::IsInitialized() || AudioEngine::IsHeadless()) {
            return;
        }
        ma_engine* engine = AudioEngine::GetNativeEngine();
        if (!engine) return;
        const bool needsFilter = (m_LowPassCutoffHz < 19900.0f);
        if (!needsFilter && !m_LpfNodeReady) {
            return;
        }
        const ma_uint32 ch = ma_engine_get_channels(engine);
        const ma_uint32 sr = ma_engine_get_sample_rate(engine);
        if (!m_LpfNodeReady) {
            m_LpfNode = std::make_unique<KiteAudioLpfNode>();
            ma_node_graph* graph = ma_engine_get_node_graph(engine);
            ma_lpf_node_config cfg = ma_lpf_node_config_init(ch, sr, static_cast<double>(m_LowPassCutoffHz), 2);
            if (graph && ma_lpf_node_init(graph, &cfg, nullptr, &m_LpfNode->Node) == MA_SUCCESS) {
                auto* group = static_cast<ma_sound_group*>(AudioEngine::GetBusGraph().GetNativeSoundGroup(m_BusName));
                ma_node* target = group ? reinterpret_cast<ma_node*>(group) : ma_engine_get_endpoint(engine);
                if (target) {
                    ma_node_attach_output_bus(reinterpret_cast<ma_node*>(&m_LpfNode->Node), 0, target, 0);
                    ma_node_attach_output_bus(reinterpret_cast<ma_node*>(m_Sound.get()), 0, reinterpret_cast<ma_node*>(&m_LpfNode->Node), 0);
                    m_LpfNodeReady = true;
                    m_LastAppliedLpfHz = m_LowPassCutoffHz;
                }
            }
            return;
        }
        if (std::fabs(m_LastAppliedLpfHz - m_LowPassCutoffHz) > 8.0f) {
            ma_lpf_config cfg = ma_lpf_config_init(ma_format_f32, ch, sr, static_cast<double>(m_LowPassCutoffHz), 2);
            ma_lpf_node_reinit(&cfg, &m_LpfNode->Node);
            m_LastAppliedLpfHz = m_LowPassCutoffHz;
        }
    }

    f32 AudioSource::GetCursorSeconds() const {
        if (m_Sound && m_IsInitialized && !AudioEngine::IsHeadless()) {
            float cursor = 0.0f;
            if (ma_sound_get_cursor_in_seconds(m_Sound.get(), &cursor) == MA_SUCCESS) {
                return cursor;
            }
        }
        return 0.0f;
    }

    void AudioSource::SetCursorSeconds(f32 seconds) {
        if (m_Sound && m_IsInitialized && !AudioEngine::IsHeadless()) {
            ma_sound_seek_to_second(m_Sound.get(), std::max(0.0f, seconds));
        }
    }

    std::shared_ptr<AudioSource> AudioSource::Create(const std::shared_ptr<AudioClip>& clip) {
        return std::make_shared<AudioSource>(clip);
    }

    std::shared_ptr<AudioSource> AudioSource::Create(const std::string& filepath, bool streamFromDisk) {
        return std::make_shared<AudioSource>(filepath, streamFromDisk);
    }

}
