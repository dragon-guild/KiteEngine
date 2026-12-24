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

#include <Kite/AICooker.hpp>

#include <algorithm>
#include <cctype>
#include <cstring>
#include <locale>
#include <sstream>

namespace Kite {
namespace {

std::uint32_t InternString(CookedBehaviorTreeAsset& tree, std::string_view sv) {
    if (sv.empty()) return 0u;
    if (tree.StringTable.empty()) tree.StringTable.push_back('\0');
    const std::uint32_t off = static_cast<std::uint32_t>(tree.StringTable.size());
    tree.StringTable.append(sv.data(), sv.size());
    tree.StringTable.push_back('\0');
    return off;
}

std::string Trim(std::string_view s) {
    std::size_t a = 0u;
    while (a < s.size() && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
    std::size_t b = s.size();
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1u]))) --b;
    return std::string(s.substr(a, b - a));
}

std::string Unquote(std::string_view s) {
    std::string t = Trim(s);
    if (t.size() >= 2u && ((t.front() == '"' && t.back() == '"') || (t.front() == '\'' && t.back() == '\''))) {
        return t.substr(1u, t.size() - 2u);
    }
    return t;
}

bool ParseVec3(std::string_view raw, float out3[3]) {
    std::string s = Trim(raw);
    if (!s.empty() && s.front() == '(') s.erase(0, 1);
    if (!s.empty() && s.back() == ')') s.pop_back();
    std::replace(s.begin(), s.end(), ',', ' ');
    std::istringstream in(s);
    in.imbue(std::locale::classic());
    return static_cast<bool>(in >> out3[0] >> out3[1] >> out3[2]);
}

bool ParseKeyType(std::string_view s, CookedBBKeyType& outType) {
    const std::string t = Trim(s);
    if (t == "Bool") { outType = CookedBBKeyType::Bool; return true; }
    if (t == "Int") { outType = CookedBBKeyType::Int; return true; }
    if (t == "Float") { outType = CookedBBKeyType::Float; return true; }
    if (t == "Vec3") { outType = CookedBBKeyType::Vec3; return true; }
    if (t == "Entity") { outType = CookedBBKeyType::Entity; return true; }
    if (t == "String") { outType = CookedBBKeyType::String; return true; }
    return false;
}

std::uint8_t ParseCompareOp(std::string_view s) {
    const std::string t = Trim(s);
    if (t == "IsTrue") return 0u;
    if (t == "IsFalse") return 1u;
    if (t == "Equals") return 2u;
    if (t == "NotEquals") return 3u;
    if (t == "GreaterThan") return 4u;
    if (t == "LessThan") return 5u;
    if (t == "EntityValid") return 6u;
    return 0u;
}

bool ParseNodeKind(std::string_view s, CookedBTNodeKind& outKind) {
    if (s == "Selector") { outKind = CookedBTNodeKind::Selector; return true; }
    if (s == "Sequence") { outKind = CookedBTNodeKind::Sequence; return true; }
    if (s == "Parallel") { outKind = CookedBTNodeKind::Parallel; return true; }
    if (s == "BlackboardCondition") { outKind = CookedBTNodeKind::BlackboardCondition; return true; }
    if (s == "Cooldown") { outKind = CookedBTNodeKind::Cooldown; return true; }
    if (s == "Inverter") { outKind = CookedBTNodeKind::Inverter; return true; }
    if (s == "TimeLimit") { outKind = CookedBTNodeKind::TimeLimit; return true; }
    if (s == "Loop") { outKind = CookedBTNodeKind::Loop; return true; }
    if (s == "UpdatePerception") { outKind = CookedBTNodeKind::UpdatePerception; return true; }
    if (s == "RunEQS") { outKind = CookedBTNodeKind::RunEQS; return true; }
    if (s == "MoveTo") { outKind = CookedBTNodeKind::MoveTo; return true; }
    if (s == "FollowSplinePatrol") { outKind = CookedBTNodeKind::FollowSplinePatrol; return true; }
    if (s == "Wait") { outKind = CookedBTNodeKind::Wait; return true; }
    if (s == "FaceTarget") { outKind = CookedBTNodeKind::FaceTarget; return true; }
    if (s == "Investigate") { outKind = CookedBTNodeKind::Investigate; return true; }
    if (s == "EmitAction") { outKind = CookedBTNodeKind::EmitAction; return true; }
    if (s == "SetBlackboard") { outKind = CookedBTNodeKind::SetBlackboard; return true; }
    return false;
}

std::uint32_t FindKeyIndex(const CookedBehaviorTreeAsset& tree, const char* name) noexcept {
    if (!name || name[0] == '\0') return UINT32_MAX;
    for (std::uint32_t i = 0u; i < static_cast<std::uint32_t>(tree.BlackboardKeys.size()); ++i) {
        if (std::strcmp(tree.Str(tree.BlackboardKeys[i].NameOffset), name) == 0) return i;
    }
    return UINT32_MAX;
}

struct Token {
    enum Kind { Ident, Str, LParen, RParen, LBrace, RBrace, Colon, Eq, Comma, End };
    Kind Type = End;
    std::string Text;
    int Line = 1;
};

std::vector<Token> Tokenize(std::string_view src) {
    std::vector<Token> toks;
    int line = 1;
    std::size_t i = 0u;
    while (i < src.size()) {
        const char c = src[i];
        if (c == '\n') { ++line; ++i; continue; }
        if (std::isspace(static_cast<unsigned char>(c))) { ++i; continue; }
        if (c == '#' || (c == '/' && i + 1u < src.size() && src[i + 1u] == '/')) {
            while (i < src.size() && src[i] != '\n') ++i;
            continue;
        }
        if (c == '{') { toks.push_back({Token::LBrace, "{", line}); ++i; continue; }
        if (c == '}') { toks.push_back({Token::RBrace, "}", line}); ++i; continue; }
        if (c == '(') { toks.push_back({Token::LParen, "(", line}); ++i; continue; }
        if (c == ')') { toks.push_back({Token::RParen, ")", line}); ++i; continue; }
        if (c == ':') { toks.push_back({Token::Colon, ":", line}); ++i; continue; }
        if (c == '=') { toks.push_back({Token::Eq, "=", line}); ++i; continue; }
        if (c == ',') { toks.push_back({Token::Comma, ",", line}); ++i; continue; }
        if (c == '"') {
            ++i;
            std::string val;
            while (i < src.size() && src[i] != '"') {
                if (src[i] == '\\' && i + 1u < src.size()) {
                    ++i;
                    val.push_back(src[i] == 'n' ? '\n' : src[i]);
                } else {
                    val.push_back(src[i]);
                }
                ++i;
            }
            if (i < src.size()) ++i;
            toks.push_back({Token::Str, std::move(val), line});
            continue;
        }
        std::size_t start = i;
        while (i < src.size() && !std::isspace(static_cast<unsigned char>(src[i])) &&
               std::strchr("{}():=,\"", src[i]) == nullptr) {
            ++i;
        }
        toks.push_back({Token::Ident, std::string(src.substr(start, i - start)), line});
    }
    toks.push_back({Token::End, "", line});
    return toks;
}

struct Parser {
    const std::vector<Token>& Tokens;
    std::size_t Pos = 0u;
    CookedBehaviorTreeAsset& Tree;
    std::string& Error;
    std::vector<std::pair<std::uint32_t, std::string>> PendingKeys;
    std::vector<std::pair<std::uint32_t, std::string>> PendingOutKeys;
    std::vector<std::vector<std::uint32_t>> TempChildren;
    std::vector<std::vector<std::uint32_t>> TempServices;

    const Token& Peek() const noexcept { return Tokens[std::min(Pos, Tokens.size() - 1u)]; }
    const Token& Next() noexcept { return Tokens[std::min(Pos++, Tokens.size() - 1u)]; }
    bool Expect(Token::Kind k, const char* what) {
        if (Peek().Type != k) {
            Error = "Line " + std::to_string(Peek().Line) + ": expected " + what + ", got '" + Peek().Text + "'";
            return false;
        }
        ++Pos;
        return true;
    }

    std::string ReadValueString() {
        if (Peek().Type == Token::LParen) {
            std::string s = "(";
            Next();
            while (Peek().Type != Token::RParen && Peek().Type != Token::End) {
                s += Next().Text;
                if (Peek().Type != Token::RParen) s += " ";
            }
            if (Peek().Type == Token::RParen) Next();
            s += ")";
            return s;
        }
        return Next().Text;
    }

    bool ParseProps(CookedBTNodePOD& node, std::uint32_t nodeIdx) {
        if (Peek().Type != Token::LBrace) return true;
        Next();
        while (Peek().Type != Token::RBrace && Peek().Type != Token::End) {
            const std::string k = Next().Text;
            if (!Expect(Token::Colon, ":")) return false;
            const std::string v = Unquote(ReadValueString());
            if (k == "Key" || k == "TargetKey") PendingKeys.push_back({nodeIdx, v});
            else if (k == "OutKey") PendingOutKeys.push_back({nodeIdx, v});
            else if (k == "Op") node.OpOrPolicy = ParseCompareOp(v);
            else if (k == "Policy") node.OpOrPolicy = (v == "RequireOne") ? 1u : 0u;
            else if (k == "Value") {
                if (v == "true") { node.FloatParam0 = 1.0f; node.IntParam0 = 1; node.Flags |= 2u; }
                else if (v == "false") { node.FloatParam0 = 0.0f; node.IntParam0 = 0; }
                else { try { node.FloatParam0 = std::stof(v); node.IntParam0 = static_cast<std::int32_t>(std::stol(v)); } catch (...) {} }
            } else if (k == "Interval" || k == "Duration" || k == "Cooldown" || k == "AcceptanceRadius" || k == "Limit") {
                try { node.FloatParam0 = std::stof(v); } catch (...) {}
            } else if (k == "Timeout" || k == "SpeedHint") {
                try { node.FloatParam1 = std::stof(v); } catch (...) {}
            } else if (k == "Count") {
                try { node.IntParam0 = std::stoi(v); } catch (...) {}
            } else if (k == "Query" || k == "Action" || k == "Param") {
                node.ParamStringOffset = InternString(Tree, v);
            } else if (k == "UseNetwork") {
                node.OpOrPolicy = (v == "true" || v == "1") ? 1u : 0u;
            } else if (k == "SplineSource" && v == "AgentPatrolSpline") {
                node.Flags |= 1u;
            }
            if (Peek().Type == Token::Comma) Next();
        }
        return Expect(Token::RBrace, "}");
    }

    std::uint32_t ParseNode(bool isDecoratorOrService = false) {
        std::string kindTok = Next().Text;
        bool isDecorator = false;
        bool isService = false;
        if (kindTok == "Decorator") { isDecorator = true; kindTok = Next().Text; }
        else if (kindTok == "Service") { isService = true; kindTok = Next().Text; }
        else if (kindTok == "Leaf") { kindTok = Next().Text; }

        CookedBTNodeKind kind = CookedBTNodeKind::Wait;
        if (!ParseNodeKind(kindTok, kind)) {
            Error = "Line " + std::to_string(Peek().Line) + ": unknown BehaviorTree node '" + kindTok + "'";
            return UINT32_MAX;
        }
        const std::uint32_t nodeIdx = static_cast<std::uint32_t>(Tree.Nodes.size());
        Tree.Nodes.push_back({});
        TempChildren.emplace_back();
        TempServices.emplace_back();
        Tree.Nodes[nodeIdx].Kind = kind;
        Tree.Nodes[nodeIdx].NameOffset = InternString(Tree, kindTok);
        if (Peek().Type == Token::Str) Tree.Nodes[nodeIdx].NameOffset = InternString(Tree, Next().Text);

        if (isDecorator || isService ||
            (kind != CookedBTNodeKind::Selector && kind != CookedBTNodeKind::Sequence && kind != CookedBTNodeKind::Parallel)) {
            (void)isDecoratorOrService;
            if (!ParseProps(Tree.Nodes[nodeIdx], nodeIdx)) return UINT32_MAX;
            return nodeIdx;
        }

        if (!Expect(Token::LBrace, "{")) return UINT32_MAX;
        std::vector<std::uint32_t> pendingDecorators;
        while (Peek().Type != Token::RBrace && Peek().Type != Token::End) {
            const std::string look = Peek().Text;
            if (look == "Policy") {
                Next();
                if (!Expect(Token::Colon, ":")) return UINT32_MAX;
                const std::string v = Unquote(ReadValueString());
                Tree.Nodes[nodeIdx].OpOrPolicy = (v == "RequireOne") ? 1u : 0u;
                if (Peek().Type == Token::Comma) Next();
            } else if (look == "Service") {
                const std::uint32_t svcIdx = ParseNode(true);
                if (svcIdx == UINT32_MAX) return UINT32_MAX;
                TempServices[nodeIdx].push_back(svcIdx);
            } else if (look == "Decorator") {
                const std::uint32_t decIdx = ParseNode(true);
                if (decIdx == UINT32_MAX) return UINT32_MAX;
                pendingDecorators.push_back(decIdx);
            } else {
                std::uint32_t childIdx = ParseNode(false);
                if (childIdx == UINT32_MAX) return UINT32_MAX;
                for (auto it = pendingDecorators.rbegin(); it != pendingDecorators.rend(); ++it) {
                    TempChildren[*it].push_back(childIdx);
                    childIdx = *it;
                }
                pendingDecorators.clear();
                TempChildren[nodeIdx].push_back(childIdx);
            }
        }
        if (!pendingDecorators.empty()) {
            Error = "Line " + std::to_string(Peek().Line) + ": decorator has no following child node";
            return UINT32_MAX;
        }
        if (!Expect(Token::RBrace, "}")) return UINT32_MAX;
        return nodeIdx;
    }

    bool ParseRoot() {
        Tree = {};
        Tree.StringTable.push_back('\0');
        while (Peek().Type != Token::End) {
            const std::string sec = Next().Text;
            if (!Expect(Token::LBrace, "{")) return false;
            if (sec == "Asset") {
                while (Peek().Type != Token::RBrace && Peek().Type != Token::End) {
                    const std::string k = Next().Text;
                    if (!Expect(Token::Colon, ":")) return false;
                    const std::string v = Unquote(ReadValueString());
                    if (k == "Name") Tree.NameOffset = InternString(Tree, v);
                    else if (k == "Version") { try { Tree.Version = static_cast<std::uint32_t>(std::stoul(v)); } catch (...) {} }
                }
                if (!Expect(Token::RBrace, "}")) return false;
            } else if (sec == "Blackboard") {
                while (Peek().Type != Token::RBrace && Peek().Type != Token::End) {
                    if (Next().Text != "Key") {
                        Error = "Line " + std::to_string(Peek().Line) + ": expected Key in Blackboard";
                        return false;
                    }
                    CookedBTBlackboardKeyDef def{};
                    def.NameOffset = InternString(Tree, Next().Text);
                    if (!Expect(Token::Colon, ":")) return false;
                    if (!ParseKeyType(Next().Text, def.Type)) {
                        Error = "Line " + std::to_string(Peek().Line) + ": unknown Blackboard key type";
                        return false;
                    }
                    if (Peek().Type == Token::Eq) {
                        Next();
                        const std::string val = Unquote(ReadValueString());
                        switch (def.Type) {
                            case CookedBBKeyType::Bool: def.DefaultBool = (val == "true" || val == "1"); break;
                            case CookedBBKeyType::Int: try { def.DefaultInt = std::stoi(val); } catch (...) {} break;
                            case CookedBBKeyType::Float: try { def.DefaultFloat = std::stof(val); } catch (...) {} break;
                            case CookedBBKeyType::Vec3: (void)ParseVec3(val, def.DefaultVec3); break;
                            case CookedBBKeyType::Entity: try { def.DefaultEntity = std::stoull(val); } catch (...) {} break;
                            case CookedBBKeyType::String: def.DefaultStringOffset = InternString(Tree, val); break;
                        }
                    }
                    Tree.BlackboardKeys.push_back(def);
                }
                if (!Expect(Token::RBrace, "}")) return false;
            } else if (sec == "Tree") {
                std::vector<std::uint32_t> rootDecorators;
                while (Peek().Type != Token::RBrace && Peek().Type != Token::End) {
                    if (Peek().Text == "Decorator") {
                        const std::uint32_t d = ParseNode(true);
                        if (d == UINT32_MAX) return false;
                        rootDecorators.push_back(d);
                    } else {
                        std::uint32_t r = ParseNode(false);
                        if (r == UINT32_MAX) return false;
                        for (auto it = rootDecorators.rbegin(); it != rootDecorators.rend(); ++it) {
                            TempChildren[*it].push_back(r);
                            r = *it;
                        }
                        rootDecorators.clear();
                        Tree.RootNodeIndex = r;
                    }
                }
                if (!Expect(Token::RBrace, "}")) return false;
            } else {
                Error = "Line " + std::to_string(Peek().Line) + ": unknown top-level section '" + sec + "'";
                return false;
            }
        }

        for (std::uint32_t i = 0u; i < static_cast<std::uint32_t>(Tree.Nodes.size()); ++i) {
            auto& n = Tree.Nodes[i];
            n.FirstChild = static_cast<std::uint32_t>(Tree.ChildIndices.size());
            n.ChildCount = static_cast<std::uint32_t>(TempChildren[i].size());
            Tree.ChildIndices.insert(Tree.ChildIndices.end(), TempChildren[i].begin(), TempChildren[i].end());
            n.FirstService = static_cast<std::uint32_t>(Tree.ServiceIndices.size());
            n.ServiceCount = static_cast<std::uint32_t>(TempServices[i].size());
            Tree.ServiceIndices.insert(Tree.ServiceIndices.end(), TempServices[i].begin(), TempServices[i].end());
        }

        for (const auto& [nodeIdx, keyName] : PendingKeys) {
            const std::uint32_t idx = FindKeyIndex(Tree, keyName.c_str());
            if (idx == UINT32_MAX) {
                Tree.UndeclaredKeys.push_back(keyName);
            } else {
                Tree.Nodes[nodeIdx].KeyIndex = idx;
            }
        }
        for (const auto& [nodeIdx, keyName] : PendingOutKeys) {
            const std::uint32_t idx = FindKeyIndex(Tree, keyName.c_str());
            if (idx == UINT32_MAX) {
                Tree.UndeclaredKeys.push_back(keyName);
            } else {
                Tree.Nodes[nodeIdx].OutKeyIndex = idx;
            }
        }
        if (!Tree.UndeclaredKeys.empty()) {
            Error = "Undeclared Blackboard key '" + Tree.UndeclaredKeys.front() + "'";
            return false;
        }
        if (!Tree.IsValid()) {
            Error = "BehaviorTree has no valid root node";
            return false;
        }
        return true;
    }
};

void WriteBytes(std::vector<std::uint8_t>& out, const void* ptr, std::size_t bytes) {
    const auto* b = static_cast<const std::uint8_t*>(ptr);
    out.insert(out.end(), b, b + bytes);
}

} // namespace

bool AICooker::ParseBehaviorTreeText(std::string_view text,
                                     CookedBehaviorTreeAsset& outTree,
                                     std::string& outError) {
    outError.clear();
    const auto tokens = Tokenize(text);
    Parser p{tokens, 0u, outTree, outError};
    return p.ParseRoot();
}

bool AICooker::CompileToBhtrBinary(const CookedBehaviorTreeAsset& tree,
                                   std::vector<std::uint8_t>& outBytes) {
    outBytes.clear();
    if (!tree.IsValid()) return false;
    const std::uint32_t magic = kBhtrMagic;
    const std::uint32_t ver = kBhtrVersion;
    const std::uint32_t keyCount = static_cast<std::uint32_t>(tree.BlackboardKeys.size());
    const std::uint32_t nodeCount = static_cast<std::uint32_t>(tree.Nodes.size());
    const std::uint32_t childCount = static_cast<std::uint32_t>(tree.ChildIndices.size());
    const std::uint32_t svcCount = static_cast<std::uint32_t>(tree.ServiceIndices.size());
    const std::uint32_t strLen = static_cast<std::uint32_t>(tree.StringTable.size());

    WriteBytes(outBytes, &magic, sizeof(magic));
    WriteBytes(outBytes, &ver, sizeof(ver));
    WriteBytes(outBytes, &tree.NameOffset, sizeof(tree.NameOffset));
    WriteBytes(outBytes, &tree.RootNodeIndex, sizeof(tree.RootNodeIndex));
    WriteBytes(outBytes, &keyCount, sizeof(keyCount));
    WriteBytes(outBytes, &nodeCount, sizeof(nodeCount));
    WriteBytes(outBytes, &childCount, sizeof(childCount));
    WriteBytes(outBytes, &svcCount, sizeof(svcCount));
    WriteBytes(outBytes, &strLen, sizeof(strLen));
    if (keyCount) WriteBytes(outBytes, tree.BlackboardKeys.data(), keyCount * sizeof(CookedBTBlackboardKeyDef));
    if (nodeCount) WriteBytes(outBytes, tree.Nodes.data(), nodeCount * sizeof(CookedBTNodePOD));
    if (childCount) WriteBytes(outBytes, tree.ChildIndices.data(), childCount * sizeof(std::uint32_t));
    if (svcCount) WriteBytes(outBytes, tree.ServiceIndices.data(), svcCount * sizeof(std::uint32_t));
    if (strLen) WriteBytes(outBytes, tree.StringTable.data(), strLen);
    return true;
}

bool AICooker::CookBehaviorTreeTextToBinary(std::string_view text,
                                            std::vector<std::uint8_t>& outBytes,
                                            std::string& outError) {
    CookedBehaviorTreeAsset tree{};
    if (!ParseBehaviorTreeText(text, tree, outError)) return false;
    return CompileToBhtrBinary(tree, outBytes);
}

SHA256Digest AICooker::ComputeBehaviorTreeProductKey(std::string_view normalizedText,
                                                     const SHA256Digest& profileHash) {
    SHA256Hasher hasher;
    hasher.Update("KiteAICooker-BHTR-v1", 20u);
    hasher.Update(profileHash.Bytes.data(), profileHash.Bytes.size());
    hasher.Update(normalizedText.data(), normalizedText.size());
    return hasher.Finalize();
}

bool AICooker::ParsePassiveAIAgentPayload(std::string_view payload, ParsedPassiveAIAgent& outAgent) {
    outAgent = {};
    std::istringstream in{std::string(payload)};
    in.imbue(std::locale::classic());
    std::string hdr, pathTok;
    std::uint32_t enabled = 1u;
    if (!(in >> hdr) || hdr != "ai-agent-v1") return false;
    if (!(in >> outAgent.NavAgentTypeId >> outAgent.PatrolSplineUUID >> outAgent.PatrolMode
             >> outAgent.SpeedScale >> enabled >> pathTok)) {
        return false;
    }
    outAgent.Enabled = (enabled != 0u);
    outAgent.BehaviorTreeAssetPath = (pathTok == "-") ? "" : pathTok;
    return true;
}

bool AICooker::ParsePassiveAIPerceptionPayload(std::string_view payload, ParsedPassiveAIPerception& outPerc) {
    outPerc = {};
    std::istringstream in{std::string(payload)};
    in.imbue(std::locale::classic());
    std::string hdr;
    if (!(in >> hdr) || hdr != "ai-perception-v1") return false;
    return static_cast<bool>(
        in >> outPerc.SightRange >> outPerc.PeripheralRange >> outPerc.HorizontalFovDeg
           >> outPerc.EyeHeightOffset >> outPerc.AwarenessBuildRate >> outPerc.AwarenessDecayRate
           >> outPerc.HearingSensitivity >> outPerc.ThreatMemoryDurationSec >> outPerc.TeamId);
}

bool AICooker::ParsePassiveAIEqsPayload(std::string_view payload, ParsedPassiveAIEqs& outEqs) {
    outEqs = {};
    std::istringstream in{std::string(payload)};
    in.imbue(std::locale::classic());
    std::string hdr;
    if (!(in >> hdr) || hdr != "ai-eqs-v1") return false;
    return static_cast<bool>(in >> outEqs.Generator >> outEqs.SearchRadius >> outEqs.SampleCount >> outEqs.PreferredDistance);
}

bool AICooker::TreeContainsNodeKind(const CookedBehaviorTreeAsset& tree, CookedBTNodeKind kind) noexcept {
    for (const auto& n : tree.Nodes) {
        if (n.Kind == kind) return true;
    }
    return false;
}

const char* AICooker::NodeKindName(CookedBTNodeKind k) noexcept {
    switch (k) {
        case CookedBTNodeKind::Selector: return "Selector";
        case CookedBTNodeKind::Sequence: return "Sequence";
        case CookedBTNodeKind::Parallel: return "Parallel";
        case CookedBTNodeKind::BlackboardCondition: return "BlackboardCondition";
        case CookedBTNodeKind::Cooldown: return "Cooldown";
        case CookedBTNodeKind::Inverter: return "Inverter";
        case CookedBTNodeKind::TimeLimit: return "TimeLimit";
        case CookedBTNodeKind::Loop: return "Loop";
        case CookedBTNodeKind::UpdatePerception: return "UpdatePerception";
        case CookedBTNodeKind::RunEQS: return "RunEQS";
        case CookedBTNodeKind::MoveTo: return "MoveTo";
        case CookedBTNodeKind::FollowSplinePatrol: return "FollowSplinePatrol";
        case CookedBTNodeKind::Wait: return "Wait";
        case CookedBTNodeKind::FaceTarget: return "FaceTarget";
        case CookedBTNodeKind::Investigate: return "Investigate";
        case CookedBTNodeKind::EmitAction: return "EmitAction";
        case CookedBTNodeKind::SetBlackboard: return "SetBlackboard";
        default: return "Wait";
    }
}

const char* AICooker::KeyTypeName(CookedBBKeyType t) noexcept {
    switch (t) {
        case CookedBBKeyType::Bool: return "Bool";
        case CookedBBKeyType::Int: return "Int";
        case CookedBBKeyType::Float: return "Float";
        case CookedBBKeyType::Vec3: return "Vec3";
        case CookedBBKeyType::Entity: return "Entity";
        case CookedBBKeyType::String: return "String";
        default: return "Float";
    }
}

} // namespace Kite
