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

#include <KiteAI/BehaviorTreeVM.hpp>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <sstream>
#include <unordered_map>

namespace KiteAI {

std::uint32_t CompiledBehaviorTree::FindKeyIndex(const char* name) const noexcept {
    if (!name || name[0] == '\0') return kInvalidKeyIndex;
    for (std::uint32_t i = 0u; i < static_cast<std::uint32_t>(BlackboardKeys.size()); ++i) {
        if (std::strcmp(Str(BlackboardKeys[i].NameOffset), name) == 0) {
            return i;
        }
    }
    return kInvalidKeyIndex;
}

namespace {

std::uint32_t InternString(CompiledBehaviorTree& tree, std::string_view sv) {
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
    return static_cast<bool>(in >> out3[0] >> out3[1] >> out3[2]);
}

bool ParseKeyType(std::string_view s, BBKeyType& outType) {
    const std::string t = Trim(s);
    if (t == "Bool") { outType = BBKeyType::Bool; return true; }
    if (t == "Int") { outType = BBKeyType::Int; return true; }
    if (t == "Float") { outType = BBKeyType::Float; return true; }
    if (t == "Vec3") { outType = BBKeyType::Vec3; return true; }
    if (t == "Entity") { outType = BBKeyType::Entity; return true; }
    if (t == "String") { outType = BBKeyType::String; return true; }
    return false;
}

BBCompareOp ParseCompareOp(std::string_view s) {
    const std::string t = Trim(s);
    if (t == "IsTrue") return BBCompareOp::IsTrue;
    if (t == "IsFalse") return BBCompareOp::IsFalse;
    if (t == "Equals") return BBCompareOp::Equals;
    if (t == "NotEquals") return BBCompareOp::NotEquals;
    if (t == "GreaterThan") return BBCompareOp::GreaterThan;
    if (t == "LessThan") return BBCompareOp::LessThan;
    if (t == "EntityValid") return BBCompareOp::EntityValid;
    return BBCompareOp::IsTrue;
}

bool ParseNodeKind(std::string_view s, BTNodeKind& outKind) {
    if (s == "Selector") { outKind = BTNodeKind::Selector; return true; }
    if (s == "Sequence") { outKind = BTNodeKind::Sequence; return true; }
    if (s == "Parallel") { outKind = BTNodeKind::Parallel; return true; }
    if (s == "BlackboardCondition") { outKind = BTNodeKind::BlackboardCondition; return true; }
    if (s == "Cooldown") { outKind = BTNodeKind::Cooldown; return true; }
    if (s == "Inverter") { outKind = BTNodeKind::Inverter; return true; }
    if (s == "TimeLimit") { outKind = BTNodeKind::TimeLimit; return true; }
    if (s == "Loop") { outKind = BTNodeKind::Loop; return true; }
    if (s == "UpdatePerception") { outKind = BTNodeKind::UpdatePerception; return true; }
    if (s == "RunEQS") { outKind = BTNodeKind::RunEQS; return true; }
    if (s == "MoveTo") { outKind = BTNodeKind::MoveTo; return true; }
    if (s == "FollowSplinePatrol") { outKind = BTNodeKind::FollowSplinePatrol; return true; }
    if (s == "Wait") { outKind = BTNodeKind::Wait; return true; }
    if (s == "FaceTarget") { outKind = BTNodeKind::FaceTarget; return true; }
    if (s == "Investigate") { outKind = BTNodeKind::Investigate; return true; }
    if (s == "EmitAction") { outKind = BTNodeKind::EmitAction; return true; }
    if (s == "SetBlackboard") { outKind = BTNodeKind::SetBlackboard; return true; }
    return false;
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
                    if (src[i] == 'n') val.push_back('\n');
                    else val.push_back(src[i]);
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
    CompiledBehaviorTree& Tree;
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

    bool ParseProps(BTNodePOD& node, std::uint32_t nodeIdx) {
        if (Peek().Type != Token::LBrace) return true;
        Next();
        while (Peek().Type != Token::RBrace && Peek().Type != Token::End) {
            const std::string k = Next().Text;
            if (!Expect(Token::Colon, ":")) return false;
            const std::string v = Unquote(ReadValueString());
            if (k == "Key" || k == "TargetKey") PendingKeys.push_back({nodeIdx, v});
            else if (k == "OutKey") PendingOutKeys.push_back({nodeIdx, v});
            else if (k == "Op") node.OpOrPolicy = static_cast<std::uint8_t>(ParseCompareOp(v));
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

        BTNodeKind kind = BTNodeKind::Wait;
        if (!ParseNodeKind(kindTok, kind)) {
            Error = "Line " + std::to_string(Peek().Line) + ": unknown BehaviorTree node '" + kindTok + "'";
            return kInvalidNodeIndex;
        }

        const std::uint32_t nodeIdx = static_cast<std::uint32_t>(Tree.Nodes.size());
        Tree.Nodes.push_back({});
        TempChildren.emplace_back();
        TempServices.emplace_back();
        Tree.Nodes[nodeIdx].Kind = kind;
        Tree.Nodes[nodeIdx].NameOffset = InternString(Tree, kindTok);

        if (Peek().Type == Token::Str) {
            Tree.Nodes[nodeIdx].NameOffset = InternString(Tree, Next().Text);
        }

        if (isDecorator || isService || kind == BTNodeKind::BlackboardCondition || kind == BTNodeKind::Cooldown ||
            kind == BTNodeKind::Inverter || kind == BTNodeKind::TimeLimit || kind == BTNodeKind::Loop ||
            kind == BTNodeKind::UpdatePerception || kind == BTNodeKind::RunEQS || kind == BTNodeKind::MoveTo ||
            kind == BTNodeKind::FollowSplinePatrol || kind == BTNodeKind::Wait || kind == BTNodeKind::FaceTarget ||
            kind == BTNodeKind::Investigate || kind == BTNodeKind::EmitAction || kind == BTNodeKind::SetBlackboard) {
            (void)isDecoratorOrService;
            if (!ParseProps(Tree.Nodes[nodeIdx], nodeIdx)) return kInvalidNodeIndex;
            return nodeIdx;
        }

        if (!Expect(Token::LBrace, "{")) return kInvalidNodeIndex;
        std::vector<std::uint32_t> pendingDecorators;
        while (Peek().Type != Token::RBrace && Peek().Type != Token::End) {
            const std::string look = Peek().Text;
            if (look == "Policy") {
                Next();
                if (!Expect(Token::Colon, ":")) return kInvalidNodeIndex;
                const std::string v = Unquote(ReadValueString());
                Tree.Nodes[nodeIdx].OpOrPolicy = (v == "RequireOne") ? 1u : 0u;
                if (Peek().Type == Token::Comma) Next();
            } else if (look == "Service") {
                const std::uint32_t svcIdx = ParseNode(true);
                if (svcIdx == kInvalidNodeIndex) return kInvalidNodeIndex;
                TempServices[nodeIdx].push_back(svcIdx);
            } else if (look == "Decorator") {
                const std::uint32_t decIdx = ParseNode(true);
                if (decIdx == kInvalidNodeIndex) return kInvalidNodeIndex;
                pendingDecorators.push_back(decIdx);
            } else {
                std::uint32_t childIdx = ParseNode(false);
                if (childIdx == kInvalidNodeIndex) return kInvalidNodeIndex;
                // Wrap child inside any pending decorators in reverse order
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
            return kInvalidNodeIndex;
        }
        if (!Expect(Token::RBrace, "}")) return kInvalidNodeIndex;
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
                    const std::string kw = Next().Text;
                    if (kw != "Key") {
                        Error = "Line " + std::to_string(Peek().Line) + ": expected Key in Blackboard";
                        return false;
                    }
                    BTBlackboardKeyDef def{};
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
                            case BBKeyType::Bool: def.DefaultBool = (val == "true" || val == "1"); break;
                            case BBKeyType::Int: try { def.DefaultInt = std::stoi(val); } catch (...) {} break;
                            case BBKeyType::Float: try { def.DefaultFloat = std::stof(val); } catch (...) {} break;
                            case BBKeyType::Vec3: (void)ParseVec3(val, def.DefaultVec3); break;
                            case BBKeyType::Entity: try { def.DefaultEntity = std::stoull(val); } catch (...) {} break;
                            case BBKeyType::String: def.DefaultStringOffset = InternString(Tree, val); break;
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
                        if (d == kInvalidNodeIndex) return false;
                        rootDecorators.push_back(d);
                    } else {
                        std::uint32_t r = ParseNode(false);
                        if (r == kInvalidNodeIndex) return false;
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

        // Flatten children and services
        for (std::uint32_t i = 0u; i < static_cast<std::uint32_t>(Tree.Nodes.size()); ++i) {
            auto& n = Tree.Nodes[i];
            n.FirstChild = static_cast<std::uint32_t>(Tree.ChildIndices.size());
            n.ChildCount = static_cast<std::uint32_t>(TempChildren[i].size());
            Tree.ChildIndices.insert(Tree.ChildIndices.end(), TempChildren[i].begin(), TempChildren[i].end());
            n.FirstService = static_cast<std::uint32_t>(Tree.ServiceIndices.size());
            n.ServiceCount = static_cast<std::uint32_t>(TempServices[i].size());
            Tree.ServiceIndices.insert(Tree.ServiceIndices.end(), TempServices[i].begin(), TempServices[i].end());
        }

        // Resolve blackboard key indices
        for (const auto& [nodeIdx, keyName] : PendingKeys) {
            const std::uint32_t idx = Tree.FindKeyIndex(keyName.c_str());
            if (idx == kInvalidKeyIndex) {
                Error = "Undeclared Blackboard key '" + keyName + "'";
                return false;
            }
            Tree.Nodes[nodeIdx].KeyIndex = idx;
        }
        for (const auto& [nodeIdx, keyName] : PendingOutKeys) {
            const std::uint32_t idx = Tree.FindKeyIndex(keyName.c_str());
            if (idx == kInvalidKeyIndex) {
                Error = "Undeclared Blackboard out-key '" + keyName + "'";
                return false;
            }
            Tree.Nodes[nodeIdx].OutKeyIndex = idx;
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

template <typename T>
bool ReadPod(const std::uint8_t* data, std::size_t size, std::size_t& off, T& outVal) {
    if (off + sizeof(T) > size) return false;
    std::memcpy(&outVal, data + off, sizeof(T));
    off += sizeof(T);
    return true;
}

const char* KeyTypeName(BBKeyType t) noexcept {
    switch (t) {
        case BBKeyType::Bool: return "Bool";
        case BBKeyType::Int: return "Int";
        case BBKeyType::Float: return "Float";
        case BBKeyType::Vec3: return "Vec3";
        case BBKeyType::Entity: return "Entity";
        case BBKeyType::String: return "String";
        default: return "Float";
    }
}

const char* NodeKindName(BTNodeKind k) noexcept {
    switch (k) {
        case BTNodeKind::Selector: return "Selector";
        case BTNodeKind::Sequence: return "Sequence";
        case BTNodeKind::Parallel: return "Parallel";
        case BTNodeKind::BlackboardCondition: return "BlackboardCondition";
        case BTNodeKind::Cooldown: return "Cooldown";
        case BTNodeKind::Inverter: return "Inverter";
        case BTNodeKind::TimeLimit: return "TimeLimit";
        case BTNodeKind::Loop: return "Loop";
        case BTNodeKind::UpdatePerception: return "UpdatePerception";
        case BTNodeKind::RunEQS: return "RunEQS";
        case BTNodeKind::MoveTo: return "MoveTo";
        case BTNodeKind::FollowSplinePatrol: return "FollowSplinePatrol";
        case BTNodeKind::Wait: return "Wait";
        case BTNodeKind::FaceTarget: return "FaceTarget";
        case BTNodeKind::Investigate: return "Investigate";
        case BTNodeKind::EmitAction: return "EmitAction";
        case BTNodeKind::SetBlackboard: return "SetBlackboard";
        default: return "Wait";
    }
}

void EmitNodeText(const CompiledBehaviorTree& tree, std::uint32_t idx, int indent, std::ostringstream& out) {
    if (idx >= tree.Nodes.size()) return;
    const auto& n = tree.Nodes[idx];
    const std::string pad(static_cast<std::size_t>(indent) * 4u, ' ');
    const bool isComp = (n.Kind == BTNodeKind::Selector || n.Kind == BTNodeKind::Sequence || n.Kind == BTNodeKind::Parallel);
    const bool isDec = (n.Kind == BTNodeKind::BlackboardCondition || n.Kind == BTNodeKind::Cooldown ||
                        n.Kind == BTNodeKind::Inverter || n.Kind == BTNodeKind::TimeLimit || n.Kind == BTNodeKind::Loop);
    if (isComp) {
        out << pad << NodeKindName(n.Kind) << " \"" << tree.Str(n.NameOffset) << "\" {\n";
        for (std::uint32_t s = 0u; s < n.ServiceCount; ++s) {
            const auto& svc = tree.Nodes[tree.ServiceIndices[n.FirstService + s]];
            out << pad << "    Service " << NodeKindName(svc.Kind) << " { Interval: " << svc.FloatParam0 << " }\n";
        }
        for (std::uint32_t c = 0u; c < n.ChildCount; ++c) {
            EmitNodeText(tree, tree.ChildIndices[n.FirstChild + c], indent + 1, out);
        }
        out << pad << "}\n";
    } else if (isDec) {
        out << pad << "Decorator " << NodeKindName(n.Kind) << " { ";
        if (n.KeyIndex != kInvalidKeyIndex) out << "Key: " << tree.Str(tree.BlackboardKeys[n.KeyIndex].NameOffset) << ", ";
        out << "Value: " << n.FloatParam0 << " }\n";
        if (n.ChildCount > 0u) EmitNodeText(tree, tree.ChildIndices[n.FirstChild], indent, out);
    } else {
        out << pad << "Leaf " << NodeKindName(n.Kind) << " { ";
        if (n.KeyIndex != kInvalidKeyIndex) out << "TargetKey: " << tree.Str(tree.BlackboardKeys[n.KeyIndex].NameOffset) << ", ";
        if (n.ParamStringOffset != 0u) out << "Action: \"" << tree.Str(n.ParamStringOffset) << "\", ";
        out << "Duration: " << n.FloatParam0 << " }\n";
    }
}

} // namespace

bool ParseBehaviorTreeAssetText(std::string_view text, CompiledBehaviorTree& outTree, std::string& outError) {
    outError.clear();
    const auto tokens = Tokenize(text);
    Parser p{tokens, 0u, outTree, outError};
    return p.ParseRoot();
}

std::string SerializeBehaviorTreeAssetText(const CompiledBehaviorTree& tree) {
    std::ostringstream out;
    out << "Asset {\n    Kind: BehaviorTree\n    Version: " << tree.Version
        << "\n    Name: \"" << tree.Str(tree.NameOffset) << "\"\n}\n";
    out << "Blackboard {\n";
    for (const auto& k : tree.BlackboardKeys) {
        out << "    Key " << tree.Str(k.NameOffset) << " : " << KeyTypeName(k.Type) << " = ";
        switch (k.Type) {
            case BBKeyType::Bool: out << (k.DefaultBool ? "true" : "false"); break;
            case BBKeyType::Int: out << k.DefaultInt; break;
            case BBKeyType::Float: out << k.DefaultFloat; break;
            case BBKeyType::Vec3: out << "(" << k.DefaultVec3[0] << ", " << k.DefaultVec3[1] << ", " << k.DefaultVec3[2] << ")"; break;
            case BBKeyType::Entity: out << k.DefaultEntity; break;
            case BBKeyType::String: out << "\"" << tree.Str(k.DefaultStringOffset) << "\""; break;
        }
        out << "\n";
    }
    out << "}\nTree {\n";
    if (tree.IsValid()) EmitNodeText(tree, tree.RootNodeIndex, 1, out);
    out << "}\n";
    return out.str();
}

bool SerializeBehaviorTreeBinary(const CompiledBehaviorTree& tree, std::vector<std::uint8_t>& outBytes) {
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
    if (keyCount) WriteBytes(outBytes, tree.BlackboardKeys.data(), keyCount * sizeof(BTBlackboardKeyDef));
    if (nodeCount) WriteBytes(outBytes, tree.Nodes.data(), nodeCount * sizeof(BTNodePOD));
    if (childCount) WriteBytes(outBytes, tree.ChildIndices.data(), childCount * sizeof(std::uint32_t));
    if (svcCount) WriteBytes(outBytes, tree.ServiceIndices.data(), svcCount * sizeof(std::uint32_t));
    if (strLen) WriteBytes(outBytes, tree.StringTable.data(), strLen);
    return true;
}

bool DeserializeBehaviorTreeBinary(const std::uint8_t* data, std::size_t size,
                                   CompiledBehaviorTree& outTree, std::string& outError) {
    outTree = {};
    outError.clear();
    if (!data || size < 36u) {
        outError = "KTDC BHTR buffer too small";
        return false;
    }
    std::size_t off = 0u;
    std::uint32_t magic = 0u, ver = 0u, keyCount = 0u, nodeCount = 0u, childCount = 0u, svcCount = 0u, strLen = 0u;
    if (!ReadPod(data, size, off, magic) || !ReadPod(data, size, off, ver) ||
        !ReadPod(data, size, off, outTree.NameOffset) || !ReadPod(data, size, off, outTree.RootNodeIndex) ||
        !ReadPod(data, size, off, keyCount) || !ReadPod(data, size, off, nodeCount) ||
        !ReadPod(data, size, off, childCount) || !ReadPod(data, size, off, svcCount) ||
        !ReadPod(data, size, off, strLen)) {
        outError = "Truncated KTDC BHTR header";
        return false;
    }
    if (magic != kBhtrMagic || ver != kBhtrVersion) {
        outError = "Invalid KTDC BHTR magic/version";
        return false;
    }
    const std::size_t payloadNeed =
        static_cast<std::size_t>(keyCount) * sizeof(BTBlackboardKeyDef) +
        static_cast<std::size_t>(nodeCount) * sizeof(BTNodePOD) +
        static_cast<std::size_t>(childCount) * sizeof(std::uint32_t) +
        static_cast<std::size_t>(svcCount) * sizeof(std::uint32_t) +
        static_cast<std::size_t>(strLen);
    if (off + payloadNeed > size) {
        outError = "Truncated KTDC BHTR payload";
        return false;
    }
    outTree.Version = ver;
    outTree.BlackboardKeys.resize(keyCount);
    outTree.Nodes.resize(nodeCount);
    outTree.ChildIndices.resize(childCount);
    outTree.ServiceIndices.resize(svcCount);
    outTree.StringTable.resize(strLen);
    if (keyCount) { std::memcpy(outTree.BlackboardKeys.data(), data + off, keyCount * sizeof(BTBlackboardKeyDef)); off += keyCount * sizeof(BTBlackboardKeyDef); }
    if (nodeCount) { std::memcpy(outTree.Nodes.data(), data + off, nodeCount * sizeof(BTNodePOD)); off += nodeCount * sizeof(BTNodePOD); }
    if (childCount) { std::memcpy(outTree.ChildIndices.data(), data + off, childCount * sizeof(std::uint32_t)); off += childCount * sizeof(std::uint32_t); }
    if (svcCount) { std::memcpy(outTree.ServiceIndices.data(), data + off, svcCount * sizeof(std::uint32_t)); off += svcCount * sizeof(std::uint32_t); }
    if (strLen) { std::memcpy(outTree.StringTable.data(), data + off, strLen); }
    if (!outTree.IsValid()) {
        outError = "Invalid KTDC BHTR root index";
        return false;
    }
    return true;
}

} // namespace KiteAI
