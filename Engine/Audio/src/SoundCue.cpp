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

#include <Kite/SoundCue.hpp>
#include <Kite/BlockText.hpp>
#include <Kite/FileSystem.hpp>
#include <Kite/Path.hpp>
#include <Kite/SectionedBinaryContainer.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <iomanip>
#include <locale>
#include <sstream>
#include <unordered_map>

namespace Kite {
    namespace {

        std::string TrimView(std::string_view s) {
            size_t lo = 0;
            size_t hi = s.size();
            while (lo < hi && std::isspace(static_cast<unsigned char>(s[lo]))) ++lo;
            while (hi > lo && std::isspace(static_cast<unsigned char>(s[hi - 1]))) --hi;
            return std::string(s.substr(lo, hi - lo));
        }

        std::string Unquote(std::string_view raw) {
            std::string s = TrimView(raw);
            if (s.size() >= 2 && s.front() == '"' && s.back() == '"') {
                std::string out;
                out.reserve(s.size() - 2);
                for (size_t i = 1; i + 1 < s.size(); ++i) {
                    if (s[i] == '\\' && i + 2 < s.size()) {
                        const char n = s[++i];
                        switch (n) {
                            case 'n': out.push_back('\n'); break;
                            case 'r': out.push_back('\r'); break;
                            case 't': out.push_back('\t'); break;
                            default: out.push_back(n); break;
                        }
                    } else {
                        out.push_back(s[i]);
                    }
                }
                return out;
            }
            return s;
        }

        bool ParseBool(std::string_view raw, bool fallback = false) {
            std::string s = Unquote(raw);
            std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            if (s == "true" || s == "1" || s == "yes") return true;
            if (s == "false" || s == "0" || s == "no") return false;
            return fallback;
        }

        float ParseFloat(std::string_view raw, float fallback = 0.0f) {
            const std::string s = Unquote(raw);
            if (s.empty()) return fallback;
            char* end = nullptr;
            const double v = std::strtod(s.c_str(), &end);
            if (end == s.c_str() || !std::isfinite(v)) return fallback;
            return static_cast<float>(v);
        }

        uint32_t ParseU32(std::string_view raw, uint32_t fallback = 0u) {
            const std::string s = Unquote(raw);
            if (s.empty()) return fallback;
            char* end = nullptr;
            const unsigned long long v = std::strtoull(s.c_str(), &end, 10);
            if (end == s.c_str()) return fallback;
            return static_cast<uint32_t>(v);
        }

        std::vector<uint32_t> ParseU32Array(std::string_view raw) {
            std::vector<uint32_t> out;
            std::string s = TrimView(raw);
            if (s.size() >= 2 && s.front() == '[' && s.back() == ']') {
                s = s.substr(1, s.size() - 2);
            }
            std::string cur;
            for (char c : s) {
                if (c == ',' || std::isspace(static_cast<unsigned char>(c))) {
                    if (!cur.empty()) {
                        out.push_back(ParseU32(cur));
                        cur.clear();
                    }
                } else {
                    cur.push_back(c);
                }
            }
            if (!cur.empty()) out.push_back(ParseU32(cur));
            return out;
        }

        bool ParseCurvePoint(const BlockTextNode& node, SoundCueCurvePoint& outPt) {
            bool hasDist = false;
            bool hasVal = false;
            for (const auto& prop : node.Properties) {
                if (prop.Key == "distance" || prop.Key == "Distance" || prop.Key == "t") {
                    outPt.Distance01 = ParseFloat(prop.RawValue, 0.0f);
                    hasDist = true;
                } else if (prop.Key == "value" || prop.Key == "Value" || prop.Key == "v") {
                    outPt.Value = ParseFloat(prop.RawValue, 1.0f);
                    hasVal = true;
                }
            }
            return hasDist || hasVal;
        }

        std::string LowerAscii(std::string_view sv) {
            std::string out(sv);
            std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            return out;
        }

        // Binary helpers
        void AppendRaw(std::vector<uint8_t>& dst, const void* ptr, size_t n) {
            const auto* b = static_cast<const uint8_t*>(ptr);
            dst.insert(dst.end(), b, b + n);
        }

        template<typename T>
        void AppendVal(std::vector<uint8_t>& dst, const T& v) {
            AppendRaw(dst, &v, sizeof(T));
        }

        void AppendStr(std::vector<uint8_t>& dst, const std::string& s) {
            const uint32_t len = static_cast<uint32_t>(s.size());
            AppendVal(dst, len);
            if (len > 0) AppendRaw(dst, s.data(), len);
        }

        struct BinReader {
            const uint8_t* Data = nullptr;
            size_t Size = 0;
            size_t Pos = 0;

            bool ReadRaw(void* dst, size_t n) {
                if (Pos + n > Size || Pos + n < Pos) return false;
                if (n > 0) std::memcpy(dst, Data + Pos, n);
                Pos += n;
                return true;
            }

            template<typename T>
            bool ReadVal(T& v) {
                return ReadRaw(&v, sizeof(T));
            }

            bool ReadStr(std::string& s, size_t maxLen = 1u << 20) {
                uint32_t len = 0u;
                if (!ReadVal(len) || len > maxLen || Pos + len > Size) return false;
                s.assign(reinterpret_cast<const char*>(Data + Pos), len);
                Pos += len;
                return true;
            }
        };

        void ParseNodeBlock(const BlockTextNode& block,
                            std::vector<SoundCueNode>& outNodes,
                            uint32_t& nextAutoId,
                            uint32_t& outNodeId) {
            SoundCueNode node{};
            bool hasExplicitId = false;

            // Allow shorthand block type e.g. WavePlayer { ... } or Node { kind: "WavePlayer" ... }
            SoundCueNodeKind shorthandKind{};
            if (block.Type != "Node" && SoundCueCodec::NodeKindFromString(block.Type, shorthandKind)) {
                node.Kind = shorthandKind;
            }

            for (const auto& prop : block.Properties) {
                const std::string key = LowerAscii(prop.Key);
                if (key == "id") {
                    node.Id = ParseU32(prop.RawValue, 0u);
                    hasExplicitId = true;
                } else if (key == "kind" || key == "type") {
                    SoundCueNodeKind parsed{};
                    if (SoundCueCodec::NodeKindFromString(Unquote(prop.RawValue), parsed)) {
                        node.Kind = parsed;
                    }
                } else if (key == "name") {
                    node.Name = Unquote(prop.RawValue);
                } else if (key == "clip" || key == "clippath" || key == "path" || key == "wave") {
                    node.ClipPath = Unquote(prop.RawValue);
                } else if (key == "streaming" || key == "stream") {
                    node.Streaming = ParseBool(prop.RawValue, false);
                } else if (key == "looping" || key == "loop") {
                    node.Looping = ParseBool(prop.RawValue, false);
                } else if (key == "weight") {
                    node.Weight = ParseFloat(prop.RawValue, 1.0f);
                } else if (key == "gain" || key == "volume") {
                    node.Gain = ParseFloat(prop.RawValue, 1.0f);
                } else if (key == "pitchmin") {
                    node.PitchMin = ParseFloat(prop.RawValue, 1.0f);
                } else if (key == "pitchmax") {
                    node.PitchMax = ParseFloat(prop.RawValue, 1.0f);
                } else if (key == "volumemin") {
                    node.VolumeMin = ParseFloat(prop.RawValue, 1.0f);
                } else if (key == "volumemax") {
                    node.VolumeMax = ParseFloat(prop.RawValue, 1.0f);
                } else if (key == "switchparam" || key == "param") {
                    node.SwitchParam = Unquote(prop.RawValue);
                } else if (key == "switchcase" || key == "case") {
                    node.SwitchCase = Unquote(prop.RawValue);
                } else if (key == "children") {
                    auto ids = ParseU32Array(prop.RawValue);
                    node.Children.insert(node.Children.end(), ids.begin(), ids.end());
                }
            }

            if (!hasExplicitId) {
                node.Id = nextAutoId++;
            } else {
                nextAutoId = std::max(nextAutoId, node.Id + 1u);
            }
            outNodeId = node.Id;

            for (const auto& childBlock : block.Children) {
                if (!childBlock) continue;
                const std::string ctype = LowerAscii(childBlock->Type);
                if (ctype == "case" || ctype == "branch" || ctype == "switchbranch") {
                    SoundCueSwitchBranch br{};
                    bool hasChildId = false;
                    for (const auto& prop : childBlock->Properties) {
                        const std::string key = LowerAscii(prop.Key);
                        if (key == "value" || key == "case" || key == "match") {
                            br.CaseValue = Unquote(prop.RawValue);
                        } else if (key == "child" || key == "childid" || key == "node") {
                            br.ChildNodeId = ParseU32(prop.RawValue, 0u);
                            hasChildId = true;
                        }
                    }
                    if (!hasChildId && !childBlock->Children.empty()) {
                        uint32_t nestedId = 0u;
                        ParseNodeBlock(*childBlock->Children.front(), outNodes, nextAutoId, nestedId);
                        br.ChildNodeId = nestedId;
                        hasChildId = true;
                    }
                    if (hasChildId) {
                        node.SwitchBranches.push_back(br);
                        if (std::find(node.Children.begin(), node.Children.end(), br.ChildNodeId) == node.Children.end()) {
                            node.Children.push_back(br.ChildNodeId);
                        }
                    }
                } else {
                    uint32_t nestedId = 0u;
                    ParseNodeBlock(*childBlock, outNodes, nextAutoId, nestedId);
                    node.Children.push_back(nestedId);
                }
            }

            outNodes.push_back(std::move(node));
        }

        std::string FmtFloat(float v) {
            std::ostringstream ss;
            ss.imbue(std::locale::classic());
            ss << std::setprecision(6) << v;
            return ss.str();
        }

        bool HasCycleDFS(const SoundCueAsset& cue,
                         uint32_t nodeId,
                         std::unordered_map<uint32_t, int>& colors,
                         std::vector<std::string>& outErrors) {
            auto it = colors.find(nodeId);
            if (it != colors.end()) {
                if (it->second == 1) {
                    outErrors.push_back("Cycle detected in SoundCue node graph at node id " + std::to_string(nodeId));
                    return true;
                }
                if (it->second == 2) return false;
            }
            const SoundCueNode* node = cue.FindNode(nodeId);
            if (!node) {
                outErrors.push_back("Dangling child reference to missing node id " + std::to_string(nodeId));
                return false;
            }
            colors[nodeId] = 1;
            bool cyclic = false;
            for (uint32_t cid : node->Children) {
                if (HasCycleDFS(cue, cid, colors, outErrors)) cyclic = true;
            }
            for (const auto& br : node->SwitchBranches) {
                if (std::find(node->Children.begin(), node->Children.end(), br.ChildNodeId) == node->Children.end()) {
                    if (HasCycleDFS(cue, br.ChildNodeId, colors, outErrors)) cyclic = true;
                }
            }
            colors[nodeId] = 2;
            return cyclic;
        }

    } // namespace

    const SoundCueNode* SoundCueAsset::FindNode(uint32_t id) const noexcept {
        for (const auto& n : Nodes) {
            if (n.Id == id) return &n;
        }
        return nullptr;
    }

    bool SoundCueAsset::IsValidBusName() const noexcept {
        return !Bus.empty();
    }

    const char* SoundCueCodec::NodeKindToString(SoundCueNodeKind kind) noexcept {
        switch (kind) {
            case SoundCueNodeKind::WavePlayer: return "WavePlayer";
            case SoundCueNodeKind::Random:     return "Random";
            case SoundCueNodeKind::Sequence:   return "Sequence";
            case SoundCueNodeKind::Mixer:      return "Mixer";
            case SoundCueNodeKind::Switch:     return "Switch";
            case SoundCueNodeKind::Modulator:  return "Modulator";
            default:                           return "WavePlayer";
        }
    }

    bool SoundCueCodec::NodeKindFromString(std::string_view text, SoundCueNodeKind& outKind) noexcept {
        const std::string s = LowerAscii(text);
        if (s == "waveplayer" || s == "wave" || s == "clip") { outKind = SoundCueNodeKind::WavePlayer; return true; }
        if (s == "random")                                    { outKind = SoundCueNodeKind::Random; return true; }
        if (s == "sequence" || s == "seq")                    { outKind = SoundCueNodeKind::Sequence; return true; }
        if (s == "mixer" || s == "mix" || s == "layer")       { outKind = SoundCueNodeKind::Mixer; return true; }
        if (s == "switch")                                    { outKind = SoundCueNodeKind::Switch; return true; }
        if (s == "modulator" || s == "mod")                   { outKind = SoundCueNodeKind::Modulator; return true; }
        return false;
    }

    const char* SoundCueCodec::AttenuationCurveToString(AttenuationCurveKind kind) noexcept {
        switch (kind) {
            case AttenuationCurveKind::Linear:        return "Linear";
            case AttenuationCurveKind::Logarithmic:   return "Logarithmic";
            case AttenuationCurveKind::InverseSquare: return "InverseSquare";
            case AttenuationCurveKind::Custom:        return "Custom";
            default:                                  return "InverseSquare";
        }
    }

    bool SoundCueCodec::AttenuationCurveFromString(std::string_view text, AttenuationCurveKind& outKind) noexcept {
        const std::string s = LowerAscii(text);
        if (s == "linear")                                   { outKind = AttenuationCurveKind::Linear; return true; }
        if (s == "logarithmic" || s == "log")                { outKind = AttenuationCurveKind::Logarithmic; return true; }
        if (s == "inversesquare" || s == "inverse_square" || s == "inverse") {
            outKind = AttenuationCurveKind::InverseSquare;
            return true;
        }
        if (s == "custom")                                   { outKind = AttenuationCurveKind::Custom; return true; }
        return false;
    }

    const char* SoundCueCodec::StealPolicyToString(VoiceStealPolicy policy) noexcept {
        switch (policy) {
            case VoiceStealPolicy::Quietest:  return "Quietest";
            case VoiceStealPolicy::Oldest:    return "Oldest";
            case VoiceStealPolicy::Furthest:  return "Furthest";
            case VoiceStealPolicy::RejectNew: return "RejectNew";
            default:                          return "Quietest";
        }
    }

    bool SoundCueCodec::StealPolicyFromString(std::string_view text, VoiceStealPolicy& outPolicy) noexcept {
        const std::string s = LowerAscii(text);
        if (s == "quietest")                              { outPolicy = VoiceStealPolicy::Quietest; return true; }
        if (s == "oldest")                                { outPolicy = VoiceStealPolicy::Oldest; return true; }
        if (s == "furthest" || s == "farthest")           { outPolicy = VoiceStealPolicy::Furthest; return true; }
        if (s == "rejectnew" || s == "reject_new" || s == "reject") {
            outPolicy = VoiceStealPolicy::RejectNew;
            return true;
        }
        return false;
    }

    bool SoundCueCodec::ParseText(std::string_view source, SoundCueAsset& outCue, std::string* outError) {
        std::shared_ptr<BlockTextNode> root;
        TextSourceLocation loc{};
        std::string err;
        if (!BlockText::Parse(source, root, &err, &loc) || !root) {
            if (outError) *outError = err.empty() ? "Empty SoundCue document" : err;
            return false;
        }
        if (root->Type != "SoundCue") {
            if (outError) *outError = "Expected root block 'SoundCue', got '" + root->Type + "'";
            return false;
        }

        SoundCueAsset cue{};
        bool hasRootId = false;
        for (const auto& prop : root->Properties) {
            const std::string key = LowerAscii(prop.Key);
            if (key == "name") cue.Name = Unquote(prop.RawValue);
            else if (key == "bus") cue.Bus = Unquote(prop.RawValue);
            else if (key == "volume") cue.Volume = ParseFloat(prop.RawValue, 1.0f);
            else if (key == "pitch") cue.Pitch = ParseFloat(prop.RawValue, 1.0f);
            else if (key == "spatialized" || key == "spatial") cue.Spatialized = ParseBool(prop.RawValue, true);
            else if (key == "virtualize") cue.Virtualize = ParseBool(prop.RawValue, true);
            else if (key == "noiseradius") cue.NoiseRadius = ParseFloat(prop.RawValue, 0.0f);
            else if (key == "noiseloudness") cue.NoiseLoudness = ParseFloat(prop.RawValue, 0.0f);
            else if (key == "root" || key == "rootnodeid" || key == "rootid") {
                cue.RootNodeId = ParseU32(prop.RawValue, 0u);
                hasRootId = true;
            }
        }

        uint32_t nextAutoId = 1u;
        for (const auto& child : root->Children) {
            if (!child) continue;
            const std::string ctype = LowerAscii(child->Type);
            if (ctype == "attenuation") {
                for (const auto& prop : child->Properties) {
                    const std::string key = LowerAscii(prop.Key);
                    if (key == "curve" || key == "model") {
                        AttenuationCurveKind k{};
                        if (AttenuationCurveFromString(Unquote(prop.RawValue), k)) cue.Attenuation.Curve = k;
                    } else if (key == "innerradius" || key == "mindistance") {
                        cue.Attenuation.InnerRadius = ParseFloat(prop.RawValue, 1.0f);
                    } else if (key == "maxradius" || key == "maxdistance") {
                        cue.Attenuation.MaxRadius = ParseFloat(prop.RawValue, 50.0f);
                    } else if (key == "rolloff") {
                        cue.Attenuation.Rolloff = ParseFloat(prop.RawValue, 1.0f);
                    } else if (key == "enabledoppler") {
                        cue.Attenuation.EnableDoppler = ParseBool(prop.RawValue, true);
                    } else if (key == "dopplerfactor") {
                        cue.Attenuation.DopplerFactor = ParseFloat(prop.RawValue, 1.0f);
                    }
                }
                for (const auto& ptBlock : child->Children) {
                    if (!ptBlock) continue;
                    const std::string ptype = LowerAscii(ptBlock->Type);
                    SoundCueCurvePoint pt{};
                    if ((ptype == "gainpoint" || ptype == "point") && ParseCurvePoint(*ptBlock, pt)) {
                        cue.Attenuation.GainPoints.push_back(pt);
                    } else if (ptype == "lpfpoint" && ParseCurvePoint(*ptBlock, pt)) {
                        cue.Attenuation.LpfPoints.push_back(pt);
                    }
                }
            } else if (ctype == "concurrency") {
                for (const auto& prop : child->Properties) {
                    const std::string key = LowerAscii(prop.Key);
                    if (key == "group") cue.Concurrency.Group = Unquote(prop.RawValue);
                    else if (key == "maxvoices") cue.Concurrency.MaxVoices = ParseU32(prop.RawValue, 8u);
                    else if (key == "stealpolicy" || key == "policy") {
                        VoiceStealPolicy p{};
                        if (StealPolicyFromString(Unquote(prop.RawValue), p)) cue.Concurrency.StealPolicy = p;
                    } else if (key == "priority") {
                        cue.Concurrency.Priority = ParseFloat(prop.RawValue, 1.0f);
                    }
                }
            } else if (ctype == "nodes") {
                for (const auto& nodeBlock : child->Children) {
                    if (!nodeBlock) continue;
                    uint32_t nid = 0u;
                    ParseNodeBlock(*nodeBlock, cue.Nodes, nextAutoId, nid);
                    if (!hasRootId) {
                        cue.RootNodeId = nid;
                        hasRootId = true;
                    }
                }
            } else {
                uint32_t nid = 0u;
                ParseNodeBlock(*child, cue.Nodes, nextAutoId, nid);
                if (!hasRootId) {
                    cue.RootNodeId = nid;
                    hasRootId = true;
                }
            }
        }

        std::sort(cue.Nodes.begin(), cue.Nodes.end(), [](const SoundCueNode& a, const SoundCueNode& b) {
            return a.Id < b.Id;
        });

        outCue = std::move(cue);
        return true;
    }

    std::string SoundCueCodec::SerializeText(const SoundCueAsset& cue) {
        std::ostringstream out;
        out.imbue(std::locale::classic());
        out << "SoundCue {\n";
        out << "  name: " << BlockText::QuoteString(cue.Name) << "\n";
        out << "  bus: " << BlockText::QuoteString(cue.Bus) << "\n";
        out << "  volume: " << FmtFloat(cue.Volume) << "\n";
        out << "  pitch: " << FmtFloat(cue.Pitch) << "\n";
        out << "  spatialized: " << (cue.Spatialized ? "true" : "false") << "\n";
        out << "  virtualize: " << (cue.Virtualize ? "true" : "false") << "\n";
        if (cue.NoiseRadius > 0.0f) out << "  noiseRadius: " << FmtFloat(cue.NoiseRadius) << "\n";
        if (cue.NoiseLoudness > 0.0f) out << "  noiseLoudness: " << FmtFloat(cue.NoiseLoudness) << "\n";
        out << "  rootNodeId: " << cue.RootNodeId << "\n";

        out << "  Attenuation {\n";
        out << "    curve: " << BlockText::QuoteString(AttenuationCurveToString(cue.Attenuation.Curve)) << "\n";
        out << "    innerRadius: " << FmtFloat(cue.Attenuation.InnerRadius) << "\n";
        out << "    maxRadius: " << FmtFloat(cue.Attenuation.MaxRadius) << "\n";
        out << "    rolloff: " << FmtFloat(cue.Attenuation.Rolloff) << "\n";
        out << "    enableDoppler: " << (cue.Attenuation.EnableDoppler ? "true" : "false") << "\n";
        out << "    dopplerFactor: " << FmtFloat(cue.Attenuation.DopplerFactor) << "\n";
        for (const auto& pt : cue.Attenuation.GainPoints) {
            out << "    GainPoint { distance: " << FmtFloat(pt.Distance01) << " value: " << FmtFloat(pt.Value) << " }\n";
        }
        for (const auto& pt : cue.Attenuation.LpfPoints) {
            out << "    LpfPoint { distance: " << FmtFloat(pt.Distance01) << " value: " << FmtFloat(pt.Value) << " }\n";
        }
        out << "  }\n";

        out << "  Concurrency {\n";
        out << "    group: " << BlockText::QuoteString(cue.Concurrency.Group) << "\n";
        out << "    maxVoices: " << cue.Concurrency.MaxVoices << "\n";
        out << "    stealPolicy: " << BlockText::QuoteString(StealPolicyToString(cue.Concurrency.StealPolicy)) << "\n";
        out << "    priority: " << FmtFloat(cue.Concurrency.Priority) << "\n";
        out << "  }\n";

        for (const auto& n : cue.Nodes) {
            out << "  Node {\n";
            out << "    id: " << n.Id << "\n";
            out << "    kind: " << BlockText::QuoteString(NodeKindToString(n.Kind)) << "\n";
            if (!n.Name.empty()) out << "    name: " << BlockText::QuoteString(n.Name) << "\n";
            if (!n.ClipPath.empty()) out << "    clip: " << BlockText::QuoteString(n.ClipPath) << "\n";
            if (n.Streaming) out << "    streaming: true\n";
            if (n.Looping) out << "    looping: true\n";
            if (n.Weight != 1.0f) out << "    weight: " << FmtFloat(n.Weight) << "\n";
            if (n.Gain != 1.0f) out << "    gain: " << FmtFloat(n.Gain) << "\n";
            if (n.PitchMin != 1.0f) out << "    pitchMin: " << FmtFloat(n.PitchMin) << "\n";
            if (n.PitchMax != 1.0f) out << "    pitchMax: " << FmtFloat(n.PitchMax) << "\n";
            if (n.VolumeMin != 1.0f) out << "    volumeMin: " << FmtFloat(n.VolumeMin) << "\n";
            if (n.VolumeMax != 1.0f) out << "    volumeMax: " << FmtFloat(n.VolumeMax) << "\n";
            if (!n.SwitchParam.empty()) out << "    switchParam: " << BlockText::QuoteString(n.SwitchParam) << "\n";
            if (!n.SwitchCase.empty()) out << "    switchCase: " << BlockText::QuoteString(n.SwitchCase) << "\n";
            if (!n.Children.empty()) {
                out << "    children: [";
                for (size_t i = 0; i < n.Children.size(); ++i) {
                    if (i > 0) out << ", ";
                    out << n.Children[i];
                }
                out << "]\n";
            }
            for (const auto& br : n.SwitchBranches) {
                out << "    Branch { value: " << BlockText::QuoteString(br.CaseValue)
                    << " child: " << br.ChildNodeId << " }\n";
            }
            out << "  }\n";
        }
        out << "}\n";
        return out.str();
    }

    bool SoundCueCodec::Validate(const SoundCueAsset& cue, std::vector<std::string>& outErrors) {
        outErrors.clear();
        if (cue.Nodes.empty()) {
            outErrors.push_back("SoundCue contains no nodes");
            return false;
        }
        if (cue.Bus.empty()) {
            outErrors.push_back("SoundCue bus name is empty");
        }
        if (cue.Attenuation.InnerRadius < 0.0f || cue.Attenuation.MaxRadius < cue.Attenuation.InnerRadius) {
            outErrors.push_back("Invalid attenuation radii (require 0 <= InnerRadius <= MaxRadius)");
        }
        if (cue.Concurrency.MaxVoices == 0u) {
            outErrors.push_back("Concurrency maxVoices must be >= 1");
        }

        std::unordered_map<uint32_t, size_t> idCount;
        for (const auto& n : cue.Nodes) {
            if (++idCount[n.Id] > 1u) {
                outErrors.push_back("Duplicate SoundCue node id: " + std::to_string(n.Id));
            }
            if (n.Weight < 0.0f) {
                outErrors.push_back("Negative weight on SoundCue node id " + std::to_string(n.Id));
            }
            if (n.PitchMin <= 0.0f || n.PitchMax < n.PitchMin) {
                outErrors.push_back("Invalid pitch range on SoundCue node id " + std::to_string(n.Id));
            }
            if (n.VolumeMin < 0.0f || n.VolumeMax < n.VolumeMin) {
                outErrors.push_back("Invalid volume range on SoundCue node id " + std::to_string(n.Id));
            }
            if (n.Kind == SoundCueNodeKind::WavePlayer && n.ClipPath.empty()) {
                outErrors.push_back("WavePlayer node id " + std::to_string(n.Id) + " has empty clip path");
            }
        }

        if (!cue.FindNode(cue.RootNodeId)) {
            outErrors.push_back("RootNodeId " + std::to_string(cue.RootNodeId) + " does not exist in SoundCue");
        } else {
            std::unordered_map<uint32_t, int> colors;
            HasCycleDFS(cue, cue.RootNodeId, colors, outErrors);
        }

        return outErrors.empty();
    }

    bool SoundCueCodec::SerializeBinary(const SoundCueAsset& cue,
                                        const SHA256Digest& productKey,
                                        std::vector<uint8_t>& outBytes,
                                        std::string* outError) {
        std::vector<std::string> errors;
        if (!Validate(cue, errors)) {
            if (outError) *outError = errors.empty() ? "SoundCue validation failed" : errors.front();
            return false;
        }

        std::vector<uint8_t> payload;
        payload.reserve(256 + cue.Nodes.size() * 64);

        AppendStr(payload, cue.Name);
        AppendStr(payload, cue.Bus);
        AppendVal(payload, cue.Volume);
        AppendVal(payload, cue.Pitch);
        const uint8_t flags = static_cast<uint8_t>((cue.Spatialized ? 1u : 0u) | (cue.Virtualize ? 2u : 0u));
        AppendVal(payload, flags);
        AppendVal(payload, cue.NoiseRadius);
        AppendVal(payload, cue.NoiseLoudness);
        AppendVal(payload, cue.RootNodeId);

        // Attenuation
        const uint8_t curveByte = static_cast<uint8_t>(cue.Attenuation.Curve);
        AppendVal(payload, curveByte);
        AppendVal(payload, cue.Attenuation.InnerRadius);
        AppendVal(payload, cue.Attenuation.MaxRadius);
        AppendVal(payload, cue.Attenuation.Rolloff);
        const uint8_t dopplerFlag = cue.Attenuation.EnableDoppler ? 1u : 0u;
        AppendVal(payload, dopplerFlag);
        AppendVal(payload, cue.Attenuation.DopplerFactor);
        const uint32_t gainPtCount = static_cast<uint32_t>(cue.Attenuation.GainPoints.size());
        AppendVal(payload, gainPtCount);
        for (const auto& pt : cue.Attenuation.GainPoints) {
            AppendVal(payload, pt.Distance01);
            AppendVal(payload, pt.Value);
        }
        const uint32_t lpfPtCount = static_cast<uint32_t>(cue.Attenuation.LpfPoints.size());
        AppendVal(payload, lpfPtCount);
        for (const auto& pt : cue.Attenuation.LpfPoints) {
            AppendVal(payload, pt.Distance01);
            AppendVal(payload, pt.Value);
        }

        // Concurrency
        AppendStr(payload, cue.Concurrency.Group);
        AppendVal(payload, cue.Concurrency.MaxVoices);
        const uint8_t stealByte = static_cast<uint8_t>(cue.Concurrency.StealPolicy);
        AppendVal(payload, stealByte);
        AppendVal(payload, cue.Concurrency.Priority);

        // Nodes
        const uint32_t nodeCount = static_cast<uint32_t>(cue.Nodes.size());
        AppendVal(payload, nodeCount);
        for (const auto& n : cue.Nodes) {
            AppendVal(payload, n.Id);
            const uint8_t kindByte = static_cast<uint8_t>(n.Kind);
            AppendVal(payload, kindByte);
            AppendStr(payload, n.Name);
            AppendStr(payload, n.ClipPath);
            const uint8_t nflags = static_cast<uint8_t>((n.Streaming ? 1u : 0u) | (n.Looping ? 2u : 0u));
            AppendVal(payload, nflags);
            AppendVal(payload, n.Weight);
            AppendVal(payload, n.Gain);
            AppendVal(payload, n.PitchMin);
            AppendVal(payload, n.PitchMax);
            AppendVal(payload, n.VolumeMin);
            AppendVal(payload, n.VolumeMax);
            AppendStr(payload, n.SwitchParam);
            AppendStr(payload, n.SwitchCase);
            const uint32_t childCount = static_cast<uint32_t>(n.Children.size());
            AppendVal(payload, childCount);
            for (uint32_t cid : n.Children) AppendVal(payload, cid);
            const uint32_t brCount = static_cast<uint32_t>(n.SwitchBranches.size());
            AppendVal(payload, brCount);
            for (const auto& br : n.SwitchBranches) {
                AppendStr(payload, br.CaseValue);
                AppendVal(payload, br.ChildNodeId);
            }
        }

        SectionedBinaryWriter::SectionInput sec{};
        std::memcpy(sec.FourCC, kSoundCueSectionFourCC, 4);
        sec.SchemaVersion = kSoundCueBinarySchemaVersion;
        sec.Flags = KTDC_SECTION_MANDATORY;
        sec.Data = std::move(payload);

        return SectionedBinaryWriter::Serialize(kSoundCueDomainFourCC, productKey, { sec }, outBytes, 0, outError);
    }

    bool SoundCueCodec::IsSoundCueBinary(std::span<const uint8_t> bytes) noexcept {
        return bytes.size() >= 12 &&
               bytes[0] == 'K' && bytes[1] == 'T' && bytes[2] == 'D' && bytes[3] == 'C' &&
               bytes[8] == 'S' && bytes[9] == 'C' && bytes[10] == 'U' && bytes[11] == 'E';
    }

    bool SoundCueCodec::DeserializeBinary(std::span<const uint8_t> bytes, SoundCueAsset& outCue, std::string* outError) {
        SectionedBinaryReader reader;
        if (!reader.Parse(bytes, "SCUE", outError)) {
            return false;
        }
        std::span<const uint8_t> payload;
        const auto status = reader.ReadSection(kSoundCueSectionFourCC, kSoundCueBinarySchemaVersion, payload, outError);
        if (status != SectionedBinaryReader::SectionReadStatus::Ok) {
            return false;
        }

        BinReader br{ payload.data(), payload.size(), 0 };
        SoundCueAsset cue{};
        uint8_t flags = 0u;
        if (!br.ReadStr(cue.Name) || !br.ReadStr(cue.Bus) ||
            !br.ReadVal(cue.Volume) || !br.ReadVal(cue.Pitch) || !br.ReadVal(flags) ||
            !br.ReadVal(cue.NoiseRadius) || !br.ReadVal(cue.NoiseLoudness) || !br.ReadVal(cue.RootNodeId)) {
            if (outError) *outError = "Truncated SoundCue binary header";
            return false;
        }
        cue.Spatialized = (flags & 1u) != 0u;
        cue.Virtualize = (flags & 2u) != 0u;

        uint8_t curveByte = 0u, dopplerFlag = 1u;
        uint32_t gainPtCount = 0u, lpfPtCount = 0u;
        if (!br.ReadVal(curveByte) || !br.ReadVal(cue.Attenuation.InnerRadius) ||
            !br.ReadVal(cue.Attenuation.MaxRadius) || !br.ReadVal(cue.Attenuation.Rolloff) ||
            !br.ReadVal(dopplerFlag) || !br.ReadVal(cue.Attenuation.DopplerFactor) ||
            !br.ReadVal(gainPtCount) || gainPtCount > 4096u) {
            if (outError) *outError = "Truncated SoundCue attenuation block";
            return false;
        }
        cue.Attenuation.Curve = static_cast<AttenuationCurveKind>(std::min<uint8_t>(curveByte, 3u));
        cue.Attenuation.EnableDoppler = dopplerFlag != 0u;
        cue.Attenuation.GainPoints.resize(gainPtCount);
        for (uint32_t i = 0; i < gainPtCount; ++i) {
            if (!br.ReadVal(cue.Attenuation.GainPoints[i].Distance01) || !br.ReadVal(cue.Attenuation.GainPoints[i].Value)) {
                if (outError) *outError = "Truncated SoundCue gain curve points";
                return false;
            }
        }
        if (!br.ReadVal(lpfPtCount) || lpfPtCount > 4096u) {
            if (outError) *outError = "Truncated SoundCue LPF curve count";
            return false;
        }
        cue.Attenuation.LpfPoints.resize(lpfPtCount);
        for (uint32_t i = 0; i < lpfPtCount; ++i) {
            if (!br.ReadVal(cue.Attenuation.LpfPoints[i].Distance01) || !br.ReadVal(cue.Attenuation.LpfPoints[i].Value)) {
                if (outError) *outError = "Truncated SoundCue LPF curve points";
                return false;
            }
        }

        uint8_t stealByte = 0u;
        if (!br.ReadStr(cue.Concurrency.Group) || !br.ReadVal(cue.Concurrency.MaxVoices) ||
            !br.ReadVal(stealByte) || !br.ReadVal(cue.Concurrency.Priority)) {
            if (outError) *outError = "Truncated SoundCue concurrency block";
            return false;
        }
        cue.Concurrency.StealPolicy = static_cast<VoiceStealPolicy>(std::min<uint8_t>(stealByte, 3u));

        uint32_t nodeCount = 0u;
        if (!br.ReadVal(nodeCount) || nodeCount > 4096u) {
            if (outError) *outError = "Invalid SoundCue node count";
            return false;
        }
        cue.Nodes.reserve(nodeCount);
        for (uint32_t i = 0; i < nodeCount; ++i) {
            SoundCueNode n{};
            uint8_t kindByte = 0u, nflags = 0u;
            uint32_t childCount = 0u, brCount = 0u;
            if (!br.ReadVal(n.Id) || !br.ReadVal(kindByte) || !br.ReadStr(n.Name) ||
                !br.ReadStr(n.ClipPath) || !br.ReadVal(nflags) || !br.ReadVal(n.Weight) ||
                !br.ReadVal(n.Gain) || !br.ReadVal(n.PitchMin) || !br.ReadVal(n.PitchMax) ||
                !br.ReadVal(n.VolumeMin) || !br.ReadVal(n.VolumeMax) ||
                !br.ReadStr(n.SwitchParam) || !br.ReadStr(n.SwitchCase) ||
                !br.ReadVal(childCount) || childCount > 1024u) {
                if (outError) *outError = "Truncated SoundCue node entry";
                return false;
            }
            n.Kind = static_cast<SoundCueNodeKind>(std::min<uint8_t>(kindByte, 5u));
            n.Streaming = (nflags & 1u) != 0u;
            n.Looping = (nflags & 2u) != 0u;
            n.Children.resize(childCount);
            for (uint32_t c = 0; c < childCount; ++c) {
                if (!br.ReadVal(n.Children[c])) {
                    if (outError) *outError = "Truncated SoundCue child list";
                    return false;
                }
            }
            if (!br.ReadVal(brCount) || brCount > 1024u) {
                if (outError) *outError = "Invalid SoundCue branch count";
                return false;
            }
            n.SwitchBranches.resize(brCount);
            for (uint32_t b = 0; b < brCount; ++b) {
                if (!br.ReadStr(n.SwitchBranches[b].CaseValue) || !br.ReadVal(n.SwitchBranches[b].ChildNodeId)) {
                    if (outError) *outError = "Truncated SoundCue branch entry";
                    return false;
                }
            }
            cue.Nodes.push_back(std::move(n));
        }

        outCue = std::move(cue);
        return true;
    }

    bool SoundCueCodec::LoadFromVFS(const std::string& path, SoundCueAsset& outCue, std::string* outError) {
        if (path.empty()) {
            if (outError) *outError = "Empty SoundCue path";
            return false;
        }
        const std::filesystem::path rel = PathFromUtf8(path);
        const std::filesystem::path resolved = FileSystem::ResolveAssetPath(rel);
        const std::filesystem::path loadPath = (!resolved.empty() && FileSystem::Exists(resolved)) ? resolved : rel;
        const std::vector<uint8_t> bytes = FileSystem::ReadBinaryFile(loadPath);
        if (bytes.empty()) {
            if (outError) *outError = "Failed to read SoundCue file: " + path;
            return false;
        }
        if (IsSoundCueBinary(bytes)) {
            return DeserializeBinary(bytes, outCue, outError);
        }
        const std::string_view text(reinterpret_cast<const char*>(bytes.data()), bytes.size());
        return ParseText(text, outCue, outError);
    }

} // namespace Kite
