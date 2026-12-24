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

#include <Kite/SurfaceAudioTable.hpp>
#include <Kite/BlockText.hpp>
#include <Kite/FileSystem.hpp>
#include <Kite/Path.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <iomanip>
#include <locale>
#include <sstream>

namespace Kite {
    namespace {

        std::string TrimLower(std::string_view s) {
            size_t lo = 0, hi = s.size();
            while (lo < hi && std::isspace(static_cast<unsigned char>(s[lo]))) ++lo;
            while (hi > lo && std::isspace(static_cast<unsigned char>(s[hi - 1]))) --hi;
            std::string out(s.substr(lo, hi - lo));
            std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            return out;
        }

        std::string Unquote(std::string_view raw) {
            size_t lo = 0, hi = raw.size();
            while (lo < hi && std::isspace(static_cast<unsigned char>(raw[lo]))) ++lo;
            while (hi > lo && std::isspace(static_cast<unsigned char>(raw[hi - 1]))) --hi;
            std::string s(raw.substr(lo, hi - lo));
            if (s.size() >= 2 && s.front() == '"' && s.back() == '"') {
                return s.substr(1, s.size() - 2);
            }
            return s;
        }

        float ParseFloat(std::string_view raw, float fallback = 0.0f) {
            const std::string s = Unquote(raw);
            if (s.empty()) return fallback;
            char* end = nullptr;
            const double v = std::strtod(s.c_str(), &end);
            if (end == s.c_str() || !std::isfinite(v)) return fallback;
            return static_cast<float>(v);
        }

        bool EqNoCase(std::string_view a, std::string_view b) noexcept {
            if (a.size() != b.size()) return false;
            for (size_t i = 0; i < a.size(); ++i) {
                if (std::tolower(static_cast<unsigned char>(a[i])) !=
                    std::tolower(static_cast<unsigned char>(b[i]))) {
                    return false;
                }
            }
            return true;
        }

        std::string FmtFloat(float v) {
            std::ostringstream ss;
            ss.imbue(std::locale::classic());
            ss << std::setprecision(6) << v;
            return ss.str();
        }

    } // namespace

    uint32_t SurfaceAudioTable::ComputeSurfaceTagId(std::string_view tag) noexcept {
        const std::string norm = TrimLower(tag);
        if (norm.empty() || norm == "default") {
            return 0u;
        }
        uint32_t hash = 2166136261u;
        for (unsigned char c : norm) {
            hash ^= c;
            hash *= 16777619u;
        }
        return hash;
    }

    void SurfaceAudioTable::AddEntry(SurfaceAudioEntry entry) {
        if (entry.SurfaceTag.empty()) entry.SurfaceTag = "Default";
        entry.SurfaceTagId = ComputeSurfaceTagId(entry.SurfaceTag);
        entry.VolumeScale = std::max(0.0f, entry.VolumeScale);
        m_Entries.push_back(std::move(entry));
    }

    const SurfaceAudioEntry* SurfaceAudioTable::Resolve(std::string_view eventCategory,
                                                        std::string_view surfaceTag) const noexcept {
        const SurfaceAudioEntry* fallback = nullptr;
        for (const auto& e : m_Entries) {
            if (!EqNoCase(e.EventCategory, eventCategory)) continue;
            if (EqNoCase(e.SurfaceTag, surfaceTag)) return &e;
            if (e.SurfaceTagId == 0u || EqNoCase(e.SurfaceTag, "Default")) fallback = &e;
        }
        return fallback;
    }

    const SurfaceAudioEntry* SurfaceAudioTable::ResolveByTagId(std::string_view eventCategory,
                                                               uint32_t surfaceTagId) const noexcept {
        const SurfaceAudioEntry* fallback = nullptr;
        for (const auto& e : m_Entries) {
            if (!EqNoCase(e.EventCategory, eventCategory)) continue;
            if (e.SurfaceTagId == surfaceTagId) return &e;
            if (e.SurfaceTagId == 0u) fallback = &e;
        }
        return fallback;
    }

    bool SurfaceAudioTable::ParseText(std::string_view source, SurfaceAudioTable& outTable, std::string* outError) {
        std::shared_ptr<BlockTextNode> root;
        TextSourceLocation loc{};
        std::string err;
        if (!BlockText::Parse(source, root, &err, &loc) || !root) {
            if (outError) *outError = err.empty() ? "Empty SurfaceAudioTable document" : err;
            return false;
        }
        if (root->Type != "SurfaceAudioTable") {
            if (outError) *outError = "Expected root block 'SurfaceAudioTable', got '" + root->Type + "'";
            return false;
        }

        SurfaceAudioTable table{};
        for (const auto& prop : root->Properties) {
            const std::string key = TrimLower(prop.Key);
            if (key == "name") table.m_Name = Unquote(prop.RawValue);
        }
        for (const auto& child : root->Children) {
            if (!child) continue;
            SurfaceAudioEntry e{};
            for (const auto& prop : child->Properties) {
                const std::string key = TrimLower(prop.Key);
                if (key == "event" || key == "category" || key == "eventcategory") e.EventCategory = Unquote(prop.RawValue);
                else if (key == "surface" || key == "surfacetag" || key == "tag") e.SurfaceTag = Unquote(prop.RawValue);
                else if (key == "cue" || key == "soundcue" || key == "cuepath" || key == "path") e.SoundCuePath = Unquote(prop.RawValue);
                else if (key == "volume" || key == "volumescale") e.VolumeScale = ParseFloat(prop.RawValue, 1.0f);
                else if (key == "noiseradius") e.NoiseRadius = ParseFloat(prop.RawValue, 0.0f);
                else if (key == "noiseloudness") e.NoiseLoudness = ParseFloat(prop.RawValue, 0.0f);
            }
            if (!e.EventCategory.empty()) {
                table.AddEntry(std::move(e));
            }
        }
        outTable = std::move(table);
        return true;
    }

    std::string SurfaceAudioTable::SerializeText(const SurfaceAudioTable& table) {
        std::ostringstream out;
        out.imbue(std::locale::classic());
        out << "SurfaceAudioTable {\n";
        out << "  name: " << BlockText::QuoteString(table.m_Name) << "\n";
        for (const auto& e : table.m_Entries) {
            out << "  Entry {\n";
            out << "    event: " << BlockText::QuoteString(e.EventCategory) << "\n";
            out << "    surface: " << BlockText::QuoteString(e.SurfaceTag) << "\n";
            out << "    cue: " << BlockText::QuoteString(e.SoundCuePath) << "\n";
            out << "    volume: " << FmtFloat(e.VolumeScale) << "\n";
            if (e.NoiseRadius > 0.0f) out << "    noiseRadius: " << FmtFloat(e.NoiseRadius) << "\n";
            if (e.NoiseLoudness > 0.0f) out << "    noiseLoudness: " << FmtFloat(e.NoiseLoudness) << "\n";
            out << "  }\n";
        }
        out << "}\n";
        return out.str();
    }

    bool SurfaceAudioTable::LoadFromVFS(const std::string& path, SurfaceAudioTable& outTable, std::string* outError) {
        if (path.empty()) {
            if (outError) *outError = "Empty SurfaceAudioTable path";
            return false;
        }
        const std::filesystem::path rel = PathFromUtf8(path);
        const std::filesystem::path resolved = FileSystem::ResolveAssetPath(rel);
        const std::filesystem::path loadPath = (!resolved.empty() && FileSystem::Exists(resolved)) ? resolved : rel;
        const std::string text = FileSystem::ReadTextFile(loadPath);
        if (text.empty()) {
            if (outError) *outError = "Failed to read SurfaceAudioTable file: " + path;
            return false;
        }
        return ParseText(text, outTable, outError);
    }

} // namespace Kite
