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

#include <Kite/MaterialGraphStudioTools.hpp>

#include <Kite/BlockText.hpp>
#include <Kite/MaterialGraphResources.hpp>
#include <Kite/MaterialUsageFlags.hpp>

#include <algorithm>
#include <cctype>
#include <sstream>
#include <unordered_map>
#include <unordered_set>

namespace Kite {
namespace {

    std::string ToLowerAscii(std::string_view s) {
        std::string out;
        out.reserve(s.size());
        for (unsigned char c : s) out.push_back(static_cast<char>(std::tolower(c)));
        return out;
    }

    bool ContainsCI(std::string_view haystack, std::string_view needleLower) {
        if (needleLower.empty()) return true;
        return ToLowerAscii(haystack).find(needleLower) != std::string::npos;
    }

    std::string ValueTypeName(MaterialValueType t) {
        switch (t) {
            case MaterialValueType::Float: return "Float";
            case MaterialValueType::Float2: return "Float2";
            case MaterialValueType::Float3: return "Float3";
            case MaterialValueType::Float4: return "Float4";
            case MaterialValueType::MaterialAttributes: return "MaterialAttributes";
            case MaterialValueType::Texture2D: return "Texture2D";
            case MaterialValueType::Texture2DArray: return "Texture2DArray";
            case MaterialValueType::TextureCube: return "TextureCube";
            case MaterialValueType::Texture3D: return "Texture3D";
        }
        return "Unknown";
    }

    std::optional<MaterialValueType> ParseValueTypeName(std::string_view s) {
        if (s == "Float") return MaterialValueType::Float;
        if (s == "Float2") return MaterialValueType::Float2;
        if (s == "Float3") return MaterialValueType::Float3;
        if (s == "Float4") return MaterialValueType::Float4;
        if (s == "MaterialAttributes") return MaterialValueType::MaterialAttributes;
        if (s == "Texture2D") return MaterialValueType::Texture2D;
        if (s == "Texture2DArray") return MaterialValueType::Texture2DArray;
        if (s == "TextureCube") return MaterialValueType::TextureCube;
        if (s == "Texture3D") return MaterialValueType::Texture3D;
        return std::nullopt;
    }

    std::string FormatValueCompact(const MaterialValue& v) {
        std::ostringstream oss;
        if (v.Components.empty()) return ValueTypeName(v.Type);
        if (v.Components.size() == 1) {
            oss << v.Components[0];
            return oss.str();
        }
        oss << "(";
        for (size_t i = 0; i < v.Components.size(); ++i) {
            if (i > 0) oss << ", ";
            oss << v.Components[i];
        }
        oss << ")";
        return oss.str();
    }

    std::vector<float> ParseFloats(std::string_view s) {
        std::vector<float> out;
        std::string cur;
        for (char c : s) {
            if (c == ',' || c == ' ' || c == '\t' || c == '(' || c == ')') {
                if (!cur.empty()) {
                    try { out.push_back(std::stof(cur)); } catch (...) {}
                    cur.clear();
                }
            } else {
                cur.push_back(c);
            }
        }
        if (!cur.empty()) {
            try { out.push_back(std::stof(cur)); } catch (...) {}
        }
        return out;
    }

    std::string FormatPropValue(const MaterialNodePropertyValue& v) {
        if (const auto* s = std::get_if<std::string>(&v)) return "s:" + *s;
        if (const auto* b = std::get_if<bool>(&v)) return *b ? "b:true" : "b:false";
        const auto& mv = std::get<MaterialValue>(v);
        std::ostringstream oss;
        oss << "v:" << ValueTypeName(mv.Type) << ":";
        for (size_t i = 0; i < mv.Components.size(); ++i) {
            if (i > 0) oss << ",";
            oss << mv.Components[i];
        }
        return oss.str();
    }

    std::optional<MaterialNodePropertyValue> ParsePropValue(std::string_view encoded) {
        if (encoded.rfind("s:", 0) == 0) return std::string(encoded.substr(2));
        if (encoded == "b:true") return true;
        if (encoded == "b:false") return false;
        if (encoded.rfind("v:", 0) == 0) {
            const auto rest = encoded.substr(2);
            const size_t sep = rest.find(':');
            if (sep == std::string_view::npos) return std::nullopt;
            auto vt = ParseValueTypeName(rest.substr(0, sep));
            if (!vt) return std::nullopt;
            return MaterialValue{*vt, ParseFloats(rest.substr(sep + 1))};
        }
        return std::nullopt;
    }

    bool IsTextureNodeType(std::string_view type) {
        return type.find("Texture") != std::string_view::npos;
    }

    std::string EscapeField(std::string_view s) {
        std::string out;
        out.reserve(s.size());
        for (char c : s) {
            if (c == '\\' || c == '|' || c == '\n' || c == '\r') {
                out.push_back('\\');
                if (c == '\n') out.push_back('n');
                else if (c == '\r') out.push_back('r');
                else out.push_back(c);
            } else {
                out.push_back(c);
            }
        }
        return out;
    }

    std::vector<std::string> SplitEscaped(std::string_view line) {
        std::vector<std::string> parts;
        std::string cur;
        for (size_t i = 0; i < line.size(); ++i) {
            if (line[i] == '\\' && i + 1 < line.size()) {
                const char n = line[++i];
                if (n == 'n') cur.push_back('\n');
                else if (n == 'r') cur.push_back('\r');
                else cur.push_back(n);
            } else if (line[i] == '|') {
                parts.push_back(std::move(cur));
                cur.clear();
            } else {
                cur.push_back(line[i]);
            }
        }
        parts.push_back(std::move(cur));
        return parts;
    }

} // namespace

    std::vector<MaterialNodeSearchItem> SearchMaterialNodeCatalog(
        const MaterialNodeRegistry& registry,
        std::string_view query,
        size_t maxResults) {
        const std::string q = ToLowerAscii(query);
        std::vector<MaterialNodeSearchItem> items;
        for (const auto& [key, def] : registry.Definitions()) {
            const std::string category = (def.Role == MaterialNodeRole::SurfaceOutput) ? "Output" : "Node";
            const std::string tLower = ToLowerAscii(def.Type);
            const std::string cLower = ToLowerAscii(category);
            int32_t score = 0;
            if (q.empty()) {
                score = 1;
            } else if (tLower == q) {
                score = 1000;
            } else if (tLower.rfind(q, 0) == 0) {
                score = 500;
            } else if (tLower.find(q) != std::string::npos) {
                score = 250;
            } else if (cLower.find(q) != std::string::npos) {
                score = 100;
            } else {
                continue;
            }
            items.push_back({def.Type, category, category + " " + def.Type, score});
        }
        std::sort(items.begin(), items.end(), [](const auto& a, const auto& b) {
            if (a.Score != b.Score) return a.Score > b.Score;
            return a.Type < b.Type;
        });
        if (items.size() > maxResults) items.resize(maxResults);
        return items;
    }

    std::string SerializeMaterialSubgraphClipboard(
        const MaterialGraphDocument& doc,
        std::span<const uint64_t> selectedNodeIDs) {
        std::unordered_set<uint64_t> sel(selectedNodeIDs.begin(), selectedNodeIDs.end());
        if (sel.empty()) return {};

        std::ostringstream out;
        out << "KITE_MAT_SUBGRAPH_V1\n";

        std::unordered_set<std::string> referencedParams;
        for (const auto& node : doc.Nodes) {
            if (!sel.count(node.ID)) continue;
            if (node.Type == "ParameterRef") {
                for (const auto& a : node.Attributes) {
                    if (a.Name == "parameter") {
                        if (const auto* s = std::get_if<std::string>(&a.Value)) referencedParams.insert(*s);
                    }
                }
            }
        }
        for (const auto& p : doc.Parameters) {
            if (!referencedParams.count(p.Name)) continue;
            out << "P|" << EscapeField(p.Name)
                << "|" << ValueTypeName(p.Default.Type)
                << "|";
            for (size_t i = 0; i < p.Default.Components.size(); ++i) {
                if (i > 0) out << ",";
                out << p.Default.Components[i];
            }
            out << "|" << EscapeField(p.Group)
                << "|" << p.SortPriority << "\n";
        }
        for (const auto& node : doc.Nodes) {
            if (!sel.count(node.ID)) continue;
            out << "N|" << node.ID
                << "|" << EscapeField(node.Type)
                << "|" << node.EditorPosition[0]
                << "|" << node.EditorPosition[1] << "\n";
            for (const auto& a : node.Attributes) {
                out << "A|" << node.ID << "|" << EscapeField(a.Name) << "|" << EscapeField(FormatPropValue(a.Value)) << "\n";
            }
            for (const auto& pr : node.Properties) {
                out << "R|" << node.ID << "|" << EscapeField(pr.Name) << "|" << EscapeField(FormatPropValue(pr.Value)) << "\n";
            }
        }
        for (const auto& c : doc.Connections) {
            if (sel.count(c.From.NodeID) && sel.count(c.To.NodeID)) {
                out << "C|" << c.From.NodeID << "|" << EscapeField(c.From.Pin)
                    << "|" << c.To.NodeID << "|" << EscapeField(c.To.Pin) << "\n";
            }
        }
        return out.str();
    }

    MaterialSubgraphPasteResult PasteMaterialSubgraphIntoSession(
        MaterialGraphSession& targetSession,
        std::string_view clipboardText,
        std::array<float, 2> pasteOffset) {
        MaterialSubgraphPasteResult res;
        if (clipboardText.empty()) {
            res.ErrorMessage = "Clipboard is empty";
            return res;
        }
        std::istringstream iss{std::string(clipboardText)};
        std::string line;
        if (!std::getline(iss, line) || line != "KITE_MAT_SUBGRAPH_V1") {
            res.ErrorMessage = "Invalid material subgraph clipboard header";
            return res;
        }

        struct PendingParam {
            std::string Name;
            MaterialValue Value;
            std::string Group;
            int32_t SortPriority = 0;
        };
        struct PendingNode {
            uint64_t OldID = 0;
            std::string Type;
            std::array<float, 2> Pos{};
            std::vector<MaterialNodeProperty> Attrs;
            std::vector<MaterialNodeProperty> Props;
        };
        struct PendingConn {
            uint64_t FromID = 0;
            std::string FromPin;
            uint64_t ToID = 0;
            std::string ToPin;
        };

        std::vector<PendingParam> params;
        std::vector<PendingNode> nodes;
        std::vector<PendingConn> conns;
        std::unordered_map<uint64_t, size_t> nodeIndex;

        while (std::getline(iss, line)) {
            if (line.empty()) continue;
            auto parts = SplitEscaped(line);
            if (parts.empty()) continue;
            if (parts[0] == "P" && parts.size() >= 6) {
                auto vt = ParseValueTypeName(parts[2]);
                if (!vt) continue;
                PendingParam pp;
                pp.Name = parts[1];
                pp.Value = {*vt, ParseFloats(parts[3])};
                pp.Group = parts[4];
                try { pp.SortPriority = std::stoi(parts[5]); } catch (...) {}
                params.push_back(std::move(pp));
            } else if (parts[0] == "N" && parts.size() >= 5) {
                PendingNode pn;
                try {
                    pn.OldID = std::stoull(parts[1]);
                    pn.Type = parts[2];
                    pn.Pos = {std::stof(parts[3]) + pasteOffset[0], std::stof(parts[4]) + pasteOffset[1]};
                } catch (...) { continue; }
                nodeIndex[pn.OldID] = nodes.size();
                nodes.push_back(std::move(pn));
            } else if (parts[0] == "A" && parts.size() >= 4) {
                uint64_t oldId = 0;
                try { oldId = std::stoull(parts[1]); } catch (...) { continue; }
                auto it = nodeIndex.find(oldId);
                auto pv = ParsePropValue(parts[3]);
                if (it != nodeIndex.end() && pv) {
                    nodes[it->second].Attrs.push_back({parts[2], *pv, {}});
                }
            } else if (parts[0] == "R" && parts.size() >= 4) {
                uint64_t oldId = 0;
                try { oldId = std::stoull(parts[1]); } catch (...) { continue; }
                auto it = nodeIndex.find(oldId);
                auto pv = ParsePropValue(parts[3]);
                if (it != nodeIndex.end() && pv) {
                    nodes[it->second].Props.push_back({parts[2], *pv, {}});
                }
            } else if (parts[0] == "C" && parts.size() >= 5) {
                PendingConn pc;
                try {
                    pc.FromID = std::stoull(parts[1]);
                    pc.FromPin = parts[2];
                    pc.ToID = std::stoull(parts[3]);
                    pc.ToPin = parts[4];
                } catch (...) { continue; }
                conns.push_back(std::move(pc));
            }
        }

        if (nodes.empty()) {
            res.ErrorMessage = "No nodes found in clipboard";
            return res;
        }

        targetSession.BeginTransaction("Paste Material Subgraph");
        MaterialGraphDiagnostic diag;
        for (const auto& pp : params) {
            if (!targetSession.FindParameter(pp.Name)) {
                if (!targetSession.AddParameter(pp.Name, pp.Value, &diag)) {
                    targetSession.CancelTransaction();
                    res.ErrorMessage = diag.Message;
                    return res;
                }
                if (!pp.Group.empty() || pp.SortPriority != 0) {
                    targetSession.SetParameterMetadata(pp.Name, pp.Group, pp.SortPriority, nullptr);
                }
                res.AddedParameters.push_back(pp.Name);
            }
        }

        std::unordered_map<uint64_t, uint64_t> idMap;
        for (const auto& pn : nodes) {
            const uint64_t newId = targetSession.AddNode(pn.Type, pn.Pos, std::nullopt, pn.Props, pn.Attrs, &diag);
            if (newId == 0) {
                targetSession.CancelTransaction();
                res.ErrorMessage = diag.Message;
                return res;
            }
            idMap[pn.OldID] = newId;
            res.NewNodeIDs.push_back(newId);
        }

        for (const auto& pc : conns) {
            auto fromIt = idMap.find(pc.FromID);
            auto toIt = idMap.find(pc.ToID);
            if (fromIt == idMap.end() || toIt == idMap.end()) continue;
            if (!targetSession.ConnectPins({fromIt->second, pc.FromPin}, {toIt->second, pc.ToPin}, true, &diag)) {
                targetSession.CancelTransaction();
                res.ErrorMessage = diag.Message;
                return res;
            }
        }

        targetSession.SetSelection(res.NewNodeIDs);
        if (!targetSession.CommitTransaction("Paste Material Subgraph")) {
            res.ErrorMessage = "Failed to commit paste transaction";
            return res;
        }
        res.Success = true;
        return res;
    }

    std::vector<MaterialGraphFindHit> FindInMaterialGraph(
        const MaterialGraphDocument& doc,
        std::string_view query) {
        std::vector<MaterialGraphFindHit> hits;
        const std::string q = ToLowerAscii(query);
        if (q.empty()) return hits;

        for (const auto& p : doc.Parameters) {
            if (ContainsCI(p.Name, q) || ContainsCI(p.Group, q)) {
                hits.push_back({MaterialGraphFindHit::Kind::Parameter, 0, p.Name,
                                p.Group.empty() ? "General" : p.Group});
            }
        }
        for (const auto& n : doc.Nodes) {
            if (ContainsCI(n.Type, q)) {
                hits.push_back({MaterialGraphFindHit::Kind::Node, n.ID, n.Type, "Node #" + std::to_string(n.ID)});
            }
            for (const auto& prop : n.Properties) {
                if (const auto* s = std::get_if<std::string>(&prop.Value)) {
                    if (ContainsCI(*s, q)) {
                        const auto kind = (prop.Name == "comment")
                            ? MaterialGraphFindHit::Kind::Comment
                            : (IsTextureNodeType(n.Type) ? MaterialGraphFindHit::Kind::TextureSlot
                                                         : MaterialGraphFindHit::Kind::Node);
                        hits.push_back({kind, n.ID, n.Type + "." + prop.Name, *s});
                    }
                }
            }
            for (const auto& attr : n.Attributes) {
                if (const auto* s = std::get_if<std::string>(&attr.Value)) {
                    if (ContainsCI(*s, q)) {
                        hits.push_back({MaterialGraphFindHit::Kind::Node, n.ID, n.Type + "." + attr.Name, *s});
                    }
                }
            }
        }
        return hits;
    }

    std::string FormatMaterialPinHoverPreview(
        const MaterialGraphDocument& doc,
        uint64_t nodeID,
        std::string_view pinName,
        bool isOutput) {
        for (const auto& n : doc.Nodes) {
            if (n.ID != nodeID) continue;
            const auto& list = isOutput ? n.Outputs : n.Inputs;
            for (const auto& pin : list) {
                if (pin.Name != pinName) continue;
                std::ostringstream oss;
                oss << (isOutput ? "Out" : "In") << " " << pin.Name
                    << " : " << ValueTypeName(pin.Type)
                    << " [" << doc.Domain << "]";
                if (pin.Default) {
                    oss << " = " << FormatValueCompact(*pin.Default);
                }
                if (isOutput && n.Type == "ParameterRef") {
                    for (const auto& a : n.Attributes) {
                        if (a.Name == "parameter") {
                            if (const auto* s = std::get_if<std::string>(&a.Value)) {
                                oss << " (param: " << *s << ")";
                            }
                        }
                    }
                }
                return oss.str();
            }
        }
        return {};
    }

    std::vector<MaterialParameterGroupBucket> BuildSortedMaterialParameterGroups(
        const MaterialGraphDocument& doc) {
        std::unordered_map<std::string, std::vector<MaterialGraphParameter>> grouped;
        for (const auto& p : doc.Parameters) {
            const std::string g = p.Group.empty() ? "General" : p.Group;
            grouped[g].push_back(p);
        }
        std::vector<MaterialParameterGroupBucket> buckets;
        buckets.reserve(grouped.size());
        for (auto& [name, vec] : grouped) {
            std::sort(vec.begin(), vec.end(), [](const auto& a, const auto& b) {
                if (a.SortPriority != b.SortPriority) return a.SortPriority < b.SortPriority;
                return a.Name < b.Name;
            });
            buckets.push_back({name, std::move(vec)});
        }
        std::sort(buckets.begin(), buckets.end(), [](const auto& a, const auto& b) {
            if (a.GroupName == "General" && b.GroupName != "General") return true;
            if (b.GroupName == "General" && a.GroupName != "General") return false;
            return a.GroupName < b.GroupName;
        });
        return buckets;
    }

    MaterialAnalyzerReport AnalyzeMaterialGraph(const MaterialGraphDocument& doc) {
        MaterialAnalyzerReport report;
        report.NodeCount = static_cast<uint32_t>(doc.Nodes.size());
        report.ConnectionCount = static_cast<uint32_t>(doc.Connections.size());
        report.ParameterCount = static_cast<uint32_t>(doc.Parameters.size());

        std::unordered_map<std::string, uint32_t> paramSeen;
        std::unordered_map<std::string, uint32_t> paramUseCount;
        for (const auto& p : doc.Parameters) {
            ++paramSeen[p.Name];
            paramUseCount.try_emplace(p.Name, 0u);
        }
        for (const auto& [name, count] : paramSeen) {
            if (count > 1u) report.DuplicateParameters.push_back(name);
        }
        std::sort(report.DuplicateParameters.begin(), report.DuplicateParameters.end());

        std::unordered_set<uint64_t> nodesWithOutgoing;
        for (const auto& c : doc.Connections) {
            nodesWithOutgoing.insert(c.From.NodeID);
        }

        for (const auto& n : doc.Nodes) {
            if (n.Type == "ParameterRef") {
                for (const auto& a : n.Attributes) {
                    if (a.Name == "parameter") {
                        if (const auto* s = std::get_if<std::string>(&a.Value)) {
                            ++paramUseCount[*s];
                        }
                    }
                }
            }
            if (n.Type == "StaticSwitch" || n.Type == "StaticSwitchParameter") {
                ++report.StaticSwitchCount;
            }
            if (IsTextureNodeType(n.Type)) {
                ++report.TextureSlotCount;
                std::string texPath;
                for (const auto& pr : n.Properties) {
                    if (pr.Name == "texture" || pr.Name == "assetPath") {
                        if (const auto* s = std::get_if<std::string>(&pr.Value)) texPath = *s;
                    }
                }
                if (!nodesWithOutgoing.count(n.ID)) {
                    report.UnusedTextureSlots.push_back({n.ID, texPath.empty() ? n.Type : texPath});
                }
            }
        }

        for (const auto& [name, count] : paramUseCount) {
            report.ParameterWhereUsed.push_back({name, count});
            if (count == 0u) report.UnusedParameters.push_back(name);
        }
        std::sort(report.UnusedParameters.begin(), report.UnusedParameters.end());
        std::sort(report.ParameterWhereUsed.begin(), report.ParameterWhereUsed.end());

        const uint32_t clampedSwitches = std::min<uint32_t>(report.StaticSwitchCount, 10u);
        report.EstimatedPermutations = 1u << clampedSwitches;
        report.InferredUsageFlags = doc.Usage;
        return report;
    }

} // namespace Kite
