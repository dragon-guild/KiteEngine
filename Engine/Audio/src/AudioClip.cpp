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

#include <Kite/AudioClip.hpp>
#include <Kite/AudioEngine.hpp>
#include <Kite/FileSystem.hpp>
#include <Kite/Log.hpp>
#include <Kite/Path.hpp>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <miniaudio.h>
#include <filesystem>
#include <mutex>
#include <unordered_map>

namespace Kite {

    namespace {
        std::mutex s_ClipCacheMutex;
        std::unordered_map<std::string, std::shared_ptr<AudioClip>> s_ClipCache;
        uint64_t s_ClipCacheGen = 0;
    }

    namespace Detail {
        void ClearAudioClipCache() {
            std::lock_guard<std::mutex> lock(s_ClipCacheMutex);
            s_ClipCache.clear();
            s_ClipCacheGen = 0;
        }
    }

    static AudioFormat DetectFormat(const std::filesystem::path& path) {
        std::string ext = PathToUtf8(path.extension());
        for (auto& c : ext) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        if (ext == ".wav") return AudioFormat::WAV;
        if (ext == ".mp3") return AudioFormat::MP3;
        if (ext == ".flac") return AudioFormat::FLAC;
        return AudioFormat::Unknown;
    }

    AudioClip::AudioClip(const std::string& filepath, bool streamFromDisk)
        : m_FilePath(filepath), m_StreamFromDisk(streamFromDisk) {

        const std::filesystem::path relPath = PathFromUtf8(filepath);
        const std::filesystem::path resolved = FileSystem::ResolveAssetPath(relPath);
        const std::filesystem::path loadPath = (!resolved.empty() && FileSystem::Exists(resolved)) ? resolved : relPath;
        m_Name = PathToUtf8(relPath.stem());
        m_Format = DetectFormat(relPath);

        if (loadPath.empty() || !FileSystem::Exists(loadPath)) {
            KITE_CORE_WARN("AudioClip: File not found in VFS/filesystem at '{0}'", filepath);
            m_IsLoaded = false;
            return;
        }

        // Read binary strictly through FileSystem VFS and decode header/duration from memory
        auto buffer = FileSystem::ReadBinaryFile(loadPath);
        if (!buffer.empty()) {
            ma_decoder decoder;
            ma_result result = ma_decoder_init_memory(buffer.data(), buffer.size(), nullptr, &decoder);
            if (result == MA_SUCCESS) {
                m_Channels = decoder.outputChannels;
                m_SampleRate = decoder.outputSampleRate;

                ma_uint64 totalFrames = 0;
                if (ma_decoder_get_length_in_pcm_frames(&decoder, &totalFrames) == MA_SUCCESS && m_SampleRate > 0) {
                    m_LengthSeconds = static_cast<f32>(totalFrames) / static_cast<f32>(m_SampleRate);
                }

                ma_decoder_uninit(&decoder);
                m_IsLoaded = true;

                KITE_CORE_INFO("AudioClip: Loaded '{0}' via VFS ({1}ch, {2}Hz, {3:.2f}s, Stream: {4})",
                    m_Name, m_Channels, m_SampleRate, m_LengthSeconds, m_StreamFromDisk ? "Yes" : "No");
                return;
            }
        }

        KITE_CORE_WARN("AudioClip: Failed to open or decode audio file '{0}'", filepath);
        m_IsLoaded = false;
    }

    AudioClip::~AudioClip() = default;

    std::shared_ptr<AudioClip> AudioClip::Create(const std::string& filepath, bool streamFromDisk) {
        if (filepath.empty()) {
            return std::make_shared<AudioClip>(filepath, streamFromDisk);
        }
        const std::filesystem::path relPath = PathFromUtf8(filepath);
        const std::filesystem::path resolved = FileSystem::ResolveAssetPath(relPath);
        const std::filesystem::path loadPath = (!resolved.empty() && FileSystem::Exists(resolved)) ? resolved : relPath;
        const uint64_t gen = FileSystem::GetSourceGeneration();
        const std::string key = PathToUtf8(loadPath) + (streamFromDisk ? "|1" : "|0");

        {
            std::lock_guard<std::mutex> lock(s_ClipCacheMutex);
            if (s_ClipCacheGen != gen) {
                s_ClipCache.clear();
                s_ClipCacheGen = gen;
            }
            if (auto it = s_ClipCache.find(key); it != s_ClipCache.end()) {
                return it->second;
            }
        }

        auto clip = std::make_shared<AudioClip>(filepath, streamFromDisk);
        if (clip && clip->IsLoaded()) {
            std::lock_guard<std::mutex> lock(s_ClipCacheMutex);
            if (s_ClipCacheGen == gen && s_ClipCache.size() < 512u) {
                s_ClipCache[key] = clip;
            }
        }
        return clip;
    }

}
