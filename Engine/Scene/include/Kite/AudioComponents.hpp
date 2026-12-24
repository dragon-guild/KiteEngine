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

#include <Kite/AudioSource.hpp>
#include <Kite/AudioListener.hpp>
#include <glm/glm.hpp>

#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace Kite {

    struct AudioListenerComponent {
        bool Active = true;

        AudioListenerComponent() = default;
        AudioListenerComponent(bool active)
            : Active(active) {}
    };

    struct AudioSourceComponent {
        std::string AssetPath;
        float Volume = 1.0f;
        float Pitch = 1.0f;
        bool Loop = false;
        bool PlayOnAwake = true;
        bool Spatialized = true;
        AttenuationModel Attenuation = AttenuationModel::Inverse;
        float MinDistance = 1.0f;
        float MaxDistance = 50.0f;
        float RollOff = 1.0f;
        float InnerAngle = 360.0f; // Cone inner angle in degrees
        float OuterAngle = 360.0f; // Cone outer angle in degrees
        float OuterGain = 0.0f;
        float DopplerFactor = 1.0f;

        // Budgeted Physics Audio Occlusion (CastRayAny from listener to source)
        bool OcclusionEnabled = false;
        float OcclusionGain = 0.35f;
        float OcclusionLpfHz = 1200.0f;
        float OcclusionSmoothing = 10.0f;
        uint32_t OcclusionLayerMask = 0xFFFFFFFFu;
        bool UseObstructionRays = false;
        bool VirtualizeWhenOutOfRange = true;
        std::string Bus = "SFX";
        bool IsSoundCue = false;
        float WindVolumeScale = 0.0f;
        float WindPitchScale = 0.0f;

        // Runtime playback, occlusion, Doppler & M22 virtualization state (excluded from serialization)
        bool IsOccluded = false;
        float OcclusionAmount = 0.0f;
        float CurrentOcclusionFactor = 1.0f;
        float CurrentOcclusionLpfHz = 20000.0f;
        float CurrentDopplerPitch = 1.0f;
        bool IsVirtualized = false;
        bool IsDormantAudio = false;
        float VirtualPlayheadSeconds = 0.0f;
        float VirtualDurationFallbackSeconds = 0.0f;
        float CurrentWindVolumeFactor = 1.0f;
        float CurrentWindPitchFactor = 1.0f;
        std::shared_ptr<AudioSource> Source;

        AudioSourceComponent() = default;
        AudioSourceComponent(const std::string& assetPath, bool playOnAwake = true, bool loop = false, float volume = 1.0f)
            : AssetPath(assetPath), Volume(volume), Loop(loop), PlayOnAwake(playOnAwake) {}

        void Play() {
            if (!Source) {
                InitSource();
            }
            if (Source) {
                SyncProperties();
                Source->Play();
            }
        }

        void Pause() {
            if (Source) Source->Pause();
        }

        void Stop() {
            if (Source) Source->Stop();
        }

        bool IsPlaying() const {
            return Source && Source->IsPlaying();
        }

        void SetVolume(float vol) {
            Volume = vol;
            if (Source) Source->SetVolume(vol);
        }

        void SetPitch(float pitch) {
            Pitch = pitch;
            if (Source) Source->SetPitch(pitch);
        }

        void SetLooping(bool loop) {
            Loop = loop;
            if (Source) Source->SetLooping(loop);
        }

        void InitSource() {
            if (AssetPath.empty()) {
                Source = nullptr;
                return;
            }
            Source = AudioSource::Create(AssetPath);
            if (Source) {
                SyncProperties();
            }
        }

        void SyncProperties() {
            if (!Source) return;
            Source->SetBus(Bus);
            Source->SetVolume(Volume * CurrentOcclusionFactor * CurrentWindVolumeFactor);
            Source->SetPitch(Pitch * CurrentWindPitchFactor * CurrentDopplerPitch);
            Source->SetLowPassCutoffHz(CurrentOcclusionLpfHz);
            Source->SetLooping(Loop);
            Source->SetSpatial(Spatialized);
            Source->SetAttenuationModel(Attenuation);
            Source->SetMinDistance(MinDistance);
            Source->SetMaxDistance(MaxDistance);
            Source->SetRollOff(RollOff);
            Source->SetDopplerFactor(DopplerFactor);
            Source->SetCone(glm::radians(InnerAngle), glm::radians(OuterAngle), OuterGain);
        }
    };

    enum class ReverbZoneShape : int32_t {
        Box = 0,
        Sphere = 1
    };

    struct ReverbZoneComponent {
        bool Enabled = true;
        ReverbZoneShape Shape = ReverbZoneShape::Box;
        glm::vec3 HalfExtents{ 10.0f, 5.0f, 10.0f };
        float Radius = 10.0f;
        float FadeDistance = 3.0f;
        int32_t Priority = 0;
        float WetMix = 0.35f;
        float DecaySeconds = 1.5f;
        float HfDamping = 0.5f;
        std::string TargetBus = "SFX";
    };

    struct PhysicsImpactAudioRule {
        std::string SurfaceTag = "Default";
        std::string AudioAssetPath;
        float VolumeScale = 1.0f;
        float MinPitch = 0.92f;
        float MaxPitch = 1.08f;
    };

    struct PhysicsImpactAudioComponent {
        bool Enabled = true;
        std::string DefaultAudioAssetPath;
        float MinImpactSpeed = 1.0f;
        float MinNormalImpulse = 0.5f;
        float ReferenceImpulse = 25.0f;
        float MinVolume = 0.1f;
        float MaxVolume = 1.0f;
        float CooldownSeconds = 0.12f;
        uint32_t MaxVoices = 4;
        std::vector<PhysicsImpactAudioRule> SurfaceRules;

        // Runtime tracking & voice pool (excluded from scene serialization)
        float RuntimeTimeSeconds = 0.0f;
        uint32_t TotalTriggeredCount = 0;
        uint32_t TotalSuppressedByCooldown = 0;
        uint32_t LastTriggeredSurfaceTagId = 0;
        float LastTriggeredVolume = 0.0f;
        std::unordered_map<uint64_t, float> PairCooldownUntil;
        std::vector<std::shared_ptr<AudioSource>> ActiveVoices;
    };

} // namespace Kite
