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
#include <Kite/Types.hpp>
#include <string>
#include <memory>

namespace Kite {

    enum class AudioFormat {
        Unknown = 0,
        WAV,
        MP3,
        FLAC
    };

    class AudioClip {
    public:
        AudioClip(const std::string& filepath, bool streamFromDisk = false);
        ~AudioClip();

        const std::string& GetFilePath() const { return m_FilePath; }
        const std::string& GetName() const { return m_Name; }
        bool IsLoaded() const { return m_IsLoaded; }
        bool IsStreaming() const { return m_StreamFromDisk; }
        f32 GetLengthSeconds() const { return m_LengthSeconds; }
        u32 GetChannels() const { return m_Channels; }
        u32 GetSampleRate() const { return m_SampleRate; }
        AudioFormat GetFormat() const { return m_Format; }

        static std::shared_ptr<AudioClip> Create(const std::string& filepath, bool streamFromDisk = false);

    private:
        std::string m_FilePath;
        std::string m_Name;
        bool m_StreamFromDisk = false;
        bool m_IsLoaded = false;
        f32 m_LengthSeconds = 0.0f;
        u32 m_Channels = 0;
        u32 m_SampleRate = 0;
        AudioFormat m_Format = AudioFormat::Unknown;
    };

}
