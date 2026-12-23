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

#include <Kite/MaterialCustomHLSL.hpp>
#include <Kite/FileSystem.hpp>
#include <Kite/Path.hpp>
#include "MaterialGraphInternal.hpp"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <iomanip>
#include <set>
#include <sstream>
#include <string_view>
#include <unordered_set>

namespace Kite {
namespace {

    constexpr std::string_view kAllowlistPrefix = "engine://Shaders/MaterialCustom/";
    constexpr std::string_view kAllowlistSuffix = ".hlsli";

    void HashMixBytes(uint64_t& h, std::string_view bytes) noexcept {
        for (unsigned char c : bytes) {
            h ^= c;
            h *= 1099511628211ull;
        }
        h ^= 0xffu;
        h *= 1099511628211ull;
    }

    std::string ToHex16(uint64_t v) {
        std::ostringstream oss;
        oss << std::hex << std::setfill('0') << std::setw(16) << v;
        return oss.str();
    }

    std::string TrimAscii(std::string_view sv) {
        size_t b = 0u;
        while (b < sv.size() && std::isspace(static_cast<unsigned char>(sv[b]))) ++b;
        size_t e = sv.size();
        while (e > b && std::isspace(static_cast<unsigned char>(sv[e - 1u]))) --e;
        return std::string(sv.substr(b, e - b));
    }

    bool IsIdentStart(unsigned char c) noexcept {
        return std::isalpha(c) || c == '_';
    }

    bool IsIdentChar(unsigned char c) noexcept {
        return std::isalnum(c) || c == '_';
    }

    bool IsValidHLSLPinIdentifier(std::string_view name) noexcept {
        if (name.empty() || !IsIdentStart(static_cast<unsigned char>(name.front()))) return false;
        for (char c : name) {
            if (!IsIdentChar(static_cast<unsigned char>(c))) return false;
        }
        if (name.starts_with("mg_") || name.starts_with("Kite") || name.starts_with("KITE_") || name.starts_with("kite_")) {
            return false;
        }
        static const std::unordered_set<std::string_view> kKeywords = {
            "return", "if", "else", "for", "while", "do", "switch", "case", "default", "break", "continue",
            "discard", "struct", "float", "float2", "float3", "float4", "half", "half2", "half3", "half4",
            "int", "int2", "int3", "int4", "uint", "uint2", "uint3", "uint4", "bool", "void",
            "float2x2", "float3x3", "float4x4", "in", "out", "inout", "const", "static", "uniform",
            "true", "false", "register", "cbuffer", "tbuffer", "groupshared", "numthreads"
        };
        return !kKeywords.contains(name);
    }

    bool IsAllowedCustomInputType(MaterialValueType t) noexcept {
        return IsMaterialNumericType(t) || IsMaterialTextureObjectType(t);
    }

    bool SetDiag(MaterialGraphDiagnostic* outErr,
                 const char* code,
                 std::string msg,
                 uint64_t nodeId,
                 std::string field,
                 uint32_t line = 0u,
                 std::string stage = "Validation") {
        if (outErr) {
            MaterialGraphDiagnostic d{};
            d.Code = code;
            d.Message = std::move(msg);
            d.NodeID = nodeId;
            d.Field = std::move(field);
            d.Stage = std::move(stage);
            d.Source.Line = line;
            *outErr = std::move(d);
        }
        return false;
    }

    std::filesystem::path FindCustomIncludeFile(std::string_view relUnderShaders) {
        std::error_code ec;
        std::vector<std::filesystem::path> roots;
#ifdef KITE_SOURCE_DIR
        roots.push_back(std::filesystem::path(KITE_SOURCE_DIR) / "Engine" / "Resources" / "Shaders");
#endif
        const std::filesystem::path assetDir = FileSystem::GetAssetDirectory();
        if (!assetDir.empty()) {
            roots.push_back(assetDir.parent_path() / "Engine" / "Resources" / "Shaders");
            roots.push_back(assetDir / "Shaders");
        }
        std::filesystem::path cur = std::filesystem::current_path(ec);
        for (int up = 0; up < 5 && !cur.empty(); ++up) {
            roots.push_back(cur / "Engine" / "Resources" / "Shaders");
            roots.push_back(cur / "Resources" / "Shaders");
            if (!cur.has_parent_path()) break;
            cur = cur.parent_path();
        }
        const std::filesystem::path sub = PathFromUtf8(relUnderShaders);
        for (const auto& r : roots) {
            const std::filesystem::path candidate = r / sub;
            if (std::filesystem::is_regular_file(candidate, ec)) {
                return candidate;
            }
        }
        return {};
    }

    bool ResolveAllowlistedInclude(std::string_view token,
                                   uint64_t nodeId,
                                   uint32_t line,
                                   std::string& outRelUnderShaders,
                                   std::string& outFileContent,
                                   MaterialGraphDiagnostic* outErr) {
        const std::string trimmed = TrimAscii(token);
        if (!trimmed.starts_with(kAllowlistPrefix) || !trimmed.ends_with(kAllowlistSuffix) ||
            trimmed.find("..") != std::string::npos || trimmed.find('\\') != std::string::npos) {
            return SetDiag(outErr, "MG_CUSTOM_HLSL_INCLUDE",
                "CustomHLSL include must match 'engine://Shaders/MaterialCustom/*.hlsli' without path traversal: '" +
                    trimmed + "'",
                nodeId, "includes", line);
        }
        const std::string_view tail = std::string_view(trimmed).substr(kAllowlistPrefix.size());
        if (tail.size() <= kAllowlistSuffix.size() || tail.find('/') != std::string_view::npos) {
            return SetDiag(outErr, "MG_CUSTOM_HLSL_INCLUDE",
                "CustomHLSL include must name a file directly under 'engine://Shaders/MaterialCustom/': '" + trimmed + "'",
                nodeId, "includes", line);
        }
        for (char c : tail) {
            const unsigned char uc = static_cast<unsigned char>(c);
            if (!std::isalnum(uc) && c != '_' && c != '-' && c != '.') {
                return SetDiag(outErr, "MG_CUSTOM_HLSL_INCLUDE",
                    "CustomHLSL include contains unsafe filename character in '" + trimmed + "'",
                    nodeId, "includes", line);
            }
        }
        outRelUnderShaders = std::string("MaterialCustom/") + std::string(tail);
        const std::filesystem::path absPath = FindCustomIncludeFile(outRelUnderShaders);
        if (absPath.empty()) {
            return SetDiag(outErr, "MG_CUSTOM_HLSL_INCLUDE",
                "Allowlisted CustomHLSL include does not exist: '" + trimmed + "'",
                nodeId, "includes", line);
        }
        outFileContent = FileSystem::ReadTextFile(absPath);
        if (outFileContent.empty()) {
            return SetDiag(outErr, "MG_CUSTOM_HLSL_INCLUDE",
                "Allowlisted CustomHLSL include could not be read: '" + trimmed + "'",
                nodeId, "includes", line);
        }
        return true;
    }

    bool IsForbiddenIdentifierToken(std::string_view tok) noexcept {
        static const std::unordered_set<std::string_view> kForbidden = {
            "register", "cbuffer", "tbuffer", "groupshared", "numthreads",
            "Texture1D", "Texture1DArray", "Texture2D", "Texture2DArray",
            "Texture2DMS", "Texture2DMSArray", "Texture3D",
            "TextureCube", "TextureCubeArray",
            "SamplerState", "SamplerComparisonState",
            "Buffer", "StructuredBuffer", "ByteAddressBuffer",
            "RaytracingAccelerationStructure", "ConstantBuffer",
            "AppendStructuredBuffer", "ConsumeStructuredBuffer"
        };
        if (kForbidden.contains(tok)) return true;
        if (tok.starts_with("RW") && tok.size() > 2u && std::isupper(static_cast<unsigned char>(tok[2]))) {
            return true;
        }
        return false;
    }

    std::string BuildMaskCodeForLexer(std::string_view code, std::vector<uint32_t>& outLineOfChar) {
        std::string masked(code.size(), ' ');
        outLineOfChar.assign(code.size(), 1u);
        uint32_t line = 1u;
        bool inLineComment = false;
        bool inBlockComment = false;
        bool inString = false;
        for (size_t i = 0u; i < code.size(); ++i) {
            const char c = code[i];
            outLineOfChar[i] = line;
            if (c == '\n') {
                masked[i] = '\n';
                inLineComment = false;
                inString = false;
                ++line;
                continue;
            }
            if (inLineComment) continue;
            if (inBlockComment) {
                if (c == '*' && i + 1u < code.size() && code[i + 1u] == '/') {
                    outLineOfChar[i + 1u] = line;
                    inBlockComment = false;
                    ++i;
                }
                continue;
            }
            if (inString) {
                if (c == '\\' && i + 1u < code.size() && code[i + 1u] != '\n') {
                    outLineOfChar[i + 1u] = line;
                    ++i;
                } else if (c == '"') {
                    inString = false;
                }
                continue;
            }
            if (c == '/' && i + 1u < code.size()) {
                if (code[i + 1u] == '/') {
                    outLineOfChar[i + 1u] = line;
                    inLineComment = true;
                    ++i;
                    continue;
                }
                if (code[i + 1u] == '*') {
                    outLineOfChar[i + 1u] = line;
                    inBlockComment = true;
                    ++i;
                    continue;
                }
            }
            if (c == '"') {
                inString = true;
                continue;
            }
            masked[i] = c;
        }
        return masked;
    }

    bool LexAndValidateCustomCode(std::string_view code,
                                  const std::set<std::string>& allowlistedFullPaths,
                                  uint64_t nodeId,
                                  bool& outUsesRawSample,
                                  uint32_t& outRawSampleLine,
                                  MaterialGraphDiagnostic* outErr) {
        outUsesRawSample = false;
        outRawSampleLine = 0u;

        std::vector<uint32_t> lineOf;
        const std::string masked = BuildMaskCodeForLexer(code, lineOf);

        // 1. Preprocessor directives (#pragma, #include) per logical line
        size_t pos = 0u;
        uint32_t lineNo = 1u;
        while (pos < code.size()) {
            size_t eol = code.find('\n', pos);
            if (eol == std::string_view::npos) eol = code.size();
            const std::string_view rawLine = code.substr(pos, eol - pos);
            const std::string_view maskedLine = std::string_view(masked).substr(pos, eol - pos);
            std::string trimmedMasked = TrimAscii(maskedLine);
            if (!trimmedMasked.empty() && trimmedMasked[0] == '#') {
                std::string afterHash = TrimAscii(std::string_view(trimmedMasked).substr(1u));
                if (afterHash.starts_with("pragma") &&
                    (afterHash.size() == 6u || !IsIdentChar(static_cast<unsigned char>(afterHash[6])))) {
                    return SetDiag(outErr, "MG_CUSTOM_HLSL_FORBIDDEN",
                        "CustomHLSL node " + std::to_string(nodeId) + " line " + std::to_string(lineNo) +
                            ": forbidden '#pragma' directive",
                        nodeId, "code", lineNo);
                }
                if (afterHash.starts_with("include") &&
                    (afterHash.size() == 7u || !IsIdentChar(static_cast<unsigned char>(afterHash[7])))) {
                    std::string trimmedRaw = TrimAscii(rawLine);
                    const size_t q1 = trimmedRaw.find('"');
                    const size_t q2 = (q1 != std::string::npos) ? trimmedRaw.find('"', q1 + 1u) : std::string::npos;
                    const std::string incArg = (q1 != std::string::npos && q2 != std::string::npos)
                        ? trimmedRaw.substr(q1 + 1u, q2 - q1 - 1u)
                        : std::string{};
                    if (incArg.empty() || !allowlistedFullPaths.contains(incArg)) {
                        return SetDiag(outErr, "MG_CUSTOM_HLSL_FORBIDDEN",
                            "CustomHLSL node " + std::to_string(nodeId) + " line " + std::to_string(lineNo) +
                                ": '#include' target '" + (incArg.empty() ? trimmedRaw : incArg) +
                                "' is outside node allowlist",
                            nodeId, "code", lineNo);
                    }
                }
            }
            if (eol == code.size()) break;
            pos = eol + 1u;
            ++lineNo;
        }

        // 2. Identifier token scan + raw .Sample( / .SampleBias( / .SampleCmp( detection
        for (size_t i = 0u; i < masked.size();) {
            const char c = masked[i];
            if (c == '.') {
                size_t j = i + 1u;
                while (j < masked.size() && std::isspace(static_cast<unsigned char>(masked[j]))) ++j;
                if (j < masked.size() && IsIdentStart(static_cast<unsigned char>(masked[j]))) {
                    size_t k = j;
                    while (k < masked.size() && IsIdentChar(static_cast<unsigned char>(masked[k]))) ++k;
                    const std::string_view member(&masked[j], k - j);
                    if (member == "Sample" || member == "SampleBias" || member == "SampleCmp") {
                        size_t p = k;
                        while (p < masked.size() && std::isspace(static_cast<unsigned char>(masked[p]))) ++p;
                        if (p < masked.size() && masked[p] == '(' && !outUsesRawSample) {
                            outUsesRawSample = true;
                            outRawSampleLine = lineOf[j];
                        }
                    }
                }
                ++i;
                continue;
            }
            if (IsIdentStart(static_cast<unsigned char>(c))) {
                size_t k = i;
                while (k < masked.size() && IsIdentChar(static_cast<unsigned char>(masked[k]))) ++k;
                const std::string_view tok(&masked[i], k - i);
                if (IsForbiddenIdentifierToken(tok)) {
                    return SetDiag(outErr, "MG_CUSTOM_HLSL_FORBIDDEN",
                        "CustomHLSL node " + std::to_string(nodeId) + " line " + std::to_string(lineOf[i]) +
                            ": forbidden HLSL token '" + std::string(tok) + "'",
                        nodeId, "code", lineOf[i]);
                }
                i = k;
                continue;
            }
            ++i;
        }
        return true;
    }

    template <typename PinRange, typename PropRange>
    bool AnalyzeCustomHLSLImpl(uint64_t nodeId,
                               const PinRange& inputs,
                               const PinRange& outputs,
                               const PropRange& props,
                               bool isIR,
                               CustomHLSLAnalysis& outAnalysis,
                               MaterialGraphDiagnostic* outErr) {
        outAnalysis = {};
        if (outputs.empty() || outputs.size() > 5u) {
            return SetDiag(outErr, "MG_PIN",
                "CustomHLSL node requires 1 primary output and at most 4 extra outputs (1..5 total)",
                nodeId, "outputs");
        }
        std::unordered_set<std::string> seenNames;
        auto validatePin = [&](const std::string& name, MaterialValueType type, bool allowTex, bool hasDefault, const char* dir) -> bool {
            if (!IsValidHLSLPinIdentifier(name)) {
                return SetDiag(outErr, "MG_PIN",
                    std::string("CustomHLSL ") + dir + " pin '" + name + "' must be a valid non-reserved HLSL identifier",
                    nodeId, dir);
            }
            if (!seenNames.insert(name).second) {
                return SetDiag(outErr, "MG_PIN",
                    std::string("CustomHLSL duplicate pin identifier '") + name + "'",
                    nodeId, dir);
            }
            if (allowTex ? !IsAllowedCustomInputType(type) : !IsMaterialNumericType(type)) {
                return SetDiag(outErr, "MG_PIN",
                    std::string("CustomHLSL unsupported pin type on '") + name + "'",
                    nodeId, dir);
            }
            if (allowTex && IsMaterialTextureObjectType(type) && hasDefault) {
                return SetDiag(outErr, "MG_PIN",
                    std::string("CustomHLSL texture input '") + name + "' cannot carry a default value",
                    nodeId, dir);
            }
            if (!allowTex && hasDefault) {
                return SetDiag(outErr, "MG_PIN",
                    std::string("CustomHLSL output '") + name + "' cannot carry a default value",
                    nodeId, dir);
            }
            return true;
        };

        for (const auto& in : inputs) {
            const bool hasDef = isIR ? false : in.Default.has_value();
            if (!validatePin(in.Name, in.Type, true, isIR ? false : (IsMaterialTextureObjectType(in.Type) && hasDef), "inputs")) {
                return false;
            }
        }
        for (const auto& out : outputs) {
            if (!validatePin(out.Name, out.Type, false, out.HasDefault, "outputs")) {
                return false;
            }
        }

        std::string code;
        std::string includesProp;
        for (const auto& [k, v] : props) {
            if (k == "code") {
                if (const auto* s = std::get_if<std::string>(&v)) code = *s;
            } else if (k == "includes") {
                if (const auto* s = std::get_if<std::string>(&v)) includesProp = *s;
            }
        }
        if (TrimAscii(code).empty()) {
            return SetDiag(outErr, "MG_CUSTOM_HLSL_CODE",
                "CustomHLSL requires a non-empty 'code' property", nodeId, "code");
        }

        uint64_t hash = 14695981039346656037ull;
        HashMixBytes(hash, code);
        for (const auto& in : inputs) {
            HashMixBytes(hash, in.Name);
            HashMixBytes(hash, std::to_string(static_cast<uint32_t>(in.Type)));
        }
        for (const auto& out : outputs) {
            HashMixBytes(hash, out.Name);
            HashMixBytes(hash, std::to_string(static_cast<uint32_t>(out.Type)));
        }

        std::set<std::string> allowlistedFullPaths;
        std::set<std::string> dedupRelIncludes;
        size_t pos = 0u;
        while (pos <= includesProp.size()) {
            size_t sep = includesProp.find_first_of(",;\n", pos);
            if (sep == std::string::npos) sep = includesProp.size();
            const std::string tok = TrimAscii(std::string_view(includesProp).substr(pos, sep - pos));
            if (!tok.empty()) {
                std::string relUnderShaders;
                std::string incBody;
                if (!ResolveAllowlistedInclude(tok, nodeId, 0u, relUnderShaders, incBody, outErr)) {
                    return false;
                }
                allowlistedFullPaths.insert(tok);
                if (dedupRelIncludes.insert(relUnderShaders).second) {
                    outAnalysis.ResolvedIncludeRelPaths.push_back(relUnderShaders);
                }
                HashMixBytes(hash, tok);
                HashMixBytes(hash, incBody);
            }
            if (sep == includesProp.size()) break;
            pos = sep + 1u;
        }

        if (!LexAndValidateCustomCode(code, allowlistedFullPaths, nodeId,
                outAnalysis.UsesRawSample, outAnalysis.RawSampleLine, outErr)) {
            return false;
        }

        outAnalysis.Valid = true;
        outAnalysis.ContentHash = hash;
        outAnalysis.CompilerKeyTag = "CustomHLSL:" + ToHex16(hash);
        return true;
    }

    struct NormalizedPinView {
        std::string Name;
        MaterialValueType Type = MaterialValueType::Float;
        std::optional<MaterialValue> Default;
        bool HasDefault = false;
    };

    const char* BindlessTableForType(MaterialValueType t) noexcept {
        switch (t) {
            case MaterialValueType::Texture2DArray: return "g_BindlessTextures2DArray";
            case MaterialValueType::TextureCube:    return "g_BindlessTexturesCube";
            case MaterialValueType::Texture3D:      return "g_BindlessTextures3D";
            default:                                return "g_BindlessTextures2D";
        }
    }

    std::string StripRedundantAllowlistedIncludesPreserveLines(std::string_view code, uint64_t nodeId) {
        std::ostringstream out;
        size_t pos = 0u;
        while (pos < code.size()) {
            size_t eol = code.find('\n', pos);
            const bool hasNl = (eol != std::string_view::npos);
            if (!hasNl) eol = code.size();
            const std::string_view line = code.substr(pos, eol - pos);
            std::string trimmed = TrimAscii(line);
            bool skipLine = false;
            if (!trimmed.empty() && trimmed[0] == '#') {
                std::string afterHash = TrimAscii(std::string_view(trimmed).substr(1u));
                if (afterHash.starts_with("include") &&
                    (afterHash.size() == 7u || !IsIdentChar(static_cast<unsigned char>(afterHash[7])))) {
                    skipLine = true;
                }
            }
            if (!skipLine) {
                out << "    " << line;
            } else {
                out << "    // [CustomHLSL hoisted include node " << nodeId << "]";
            }
            if (hasNl) out << '\n';
            if (!hasNl) break;
            pos = eol + 1u;
        }
        return out.str();
    }

} // namespace

bool ValidateCustomHLSLNode(const MaterialGraphNode& node,
                            CustomHLSLAnalysis* outAnalysis,
                            MaterialGraphDiagnostic* outError) {
    std::vector<NormalizedPinView> ins, outs;
    ins.reserve(node.Inputs.size());
    for (const auto& p : node.Inputs) {
        ins.push_back({ p.Name, p.Type, p.Default, p.Default.has_value() });
    }
    outs.reserve(node.Outputs.size());
    for (const auto& p : node.Outputs) {
        outs.push_back({ p.Name, p.Type, p.Default, p.Default.has_value() });
    }
    std::vector<std::pair<std::string, MaterialNodePropertyValue>> props;
    props.reserve(node.Properties.size());
    for (const auto& p : node.Properties) {
        props.emplace_back(p.Name, p.Value);
    }
    CustomHLSLAnalysis local{};
    const bool ok = AnalyzeCustomHLSLImpl(node.ID, ins, outs, props, false, local, outError);
    if (ok && outAnalysis) *outAnalysis = std::move(local);
    return ok;
}

bool AnalyzeCustomHLSLIRNode(const MaterialIRNode& node,
                             CustomHLSLAnalysis& outAnalysis,
                             MaterialGraphDiagnostic* outError) {
    std::vector<NormalizedPinView> ins, outs;
    ins.reserve(node.Inputs.size());
    for (const auto& p : node.Inputs) {
        ins.push_back({ p.Name, p.Type, p.Default, p.Default.has_value() });
    }
    outs.reserve(node.Outputs.size());
    for (const auto& [name, type] : node.Outputs) {
        outs.push_back({ name, type, std::nullopt, false });
    }
    return AnalyzeCustomHLSLImpl(node.ID, ins, outs, node.Properties, true, outAnalysis, outError);
}

void RegisterCustomHLSLNodeDefinition(MaterialNodeRegistry& registry) {
    MaterialNodeDefinition custom{};
    custom.Type = "CustomHLSL";
    custom.Revision = 1u;

    MaterialNodePropertyDefinition codeProp{};
    codeProp.Name = "code";
    codeProp.Kind = MaterialPropertyKind::String;
    codeProp.Required = true;
    codeProp.DiagnosticCode = "MG_CUSTOM_HLSL_CODE";

    MaterialNodePropertyDefinition incProp{};
    incProp.Name = "includes";
    incProp.Kind = MaterialPropertyKind::String;
    incProp.Required = false;
    incProp.Default = std::string("");
    incProp.DiagnosticCode = "MG_CUSTOM_HLSL_INCLUDE";

    MaterialNodePropertyDefinition descProp{};
    descProp.Name = "description";
    descProp.Kind = MaterialPropertyKind::String;
    descProp.Required = false;
    descProp.Default = std::string("");
    descProp.DiagnosticCode = "MG_PROPERTY";

    custom.Properties = { std::move(codeProp), std::move(incProp), std::move(descProp) };
    custom.Signatures = {{
        {{ "in", MaterialValueType::Float3, MaterialValue{ MaterialValueType::Float3, { 0.0f, 0.0f, 0.0f } } }},
        {{ "out", MaterialValueType::Float3, std::nullopt }}
    }};

    MaterialGraphDiagnostic ignoreErr{};
    (void)registry.Register(std::move(custom), &ignoreErr);
}

void RegisterCustomHLSLNodeLowering(MaterialHLSLRegistry& registry) {
    MaterialHLSLNodeLowering lowering{};
    lowering.Type = "CustomHLSL";
    lowering.DefinitionRevision = 1u;
    lowering.LoweringRevision = 1u;
    lowering.Emit = [](const MaterialHLSLNodeContext& ctx, MaterialHLSLNodeEmission& output, MaterialGraphDiagnostic& error) -> bool {
        CustomHLSLAnalysis analysis{};
        if (!AnalyzeCustomHLSLIRNode(ctx.Node, analysis, &error)) {
            return false;
        }
        std::string code;
        for (const auto& [k, v] : ctx.Node.Properties) {
            if (k == "code") {
                if (const auto* s = std::get_if<std::string>(&v)) code = *s;
                break;
            }
        }

        const char stageChar = ctx.IsWPOStage ? 'W' : ctx.IsDisplacementStage ? 'D' : ctx.UseBindlessCompute ? 'C' : 'S';
        const char modeChar = ctx.UseBindlessSpace9 ? 'B' : 'F';
        const std::string funcName = "KiteCustomHLSL_" + ToHex16(analysis.ContentHash) + "_" + stageChar + modeChar;
        const std::string returnType = MaterialGraphInternal::HLSLTypeName(ctx.Node.Outputs[0].second);

        std::vector<const MaterialIRInput*> texInputs;
        for (const auto& in : ctx.Node.Inputs) {
            if (IsMaterialTextureObjectType(in.Type)) {
                texInputs.push_back(&in);
            }
        }

        std::ostringstream decl;
        // Define KITE_TEX_<pin>, KITE_SMP_<pin>, KITE_SAMPLE, KITE_SAMPLE_LEVEL, and KITE_SAMPLE_GRAD around the function.
        for (const MaterialIRInput* texPin : texInputs) {
            const auto slotIt = ctx.NamedTextureSlots ? ctx.NamedTextureSlots->find(texPin->Name) : ctx.NamedTextureSlots->end();
            if (!ctx.NamedTextureSlots || slotIt == ctx.NamedTextureSlots->end()) {
                return SetDiag(&error, "MG_CUSTOM_HLSL_TEXTURE",
                    "Missing resolved texture slot for CustomHLSL input '" + texPin->Name + "'", ctx.Node.ID, texPin->Name);
            }
            const std::string texMacro = "KITE_TEX_" + texPin->Name;
            const std::string smpMacro = "KITE_SMP_" + texPin->Name;
            const std::string callMacro = "KITE_SAMPLE_CALL_" + texPin->Name;
            if (ctx.UseBindlessSpace9) {
                decl << "#define " << texMacro << " " << BindlessTableForType(texPin->Type)
                     << "[NonUniformResourceIndex(kite_tex_" << texPin->Name << ")]\n"
                     << "#define " << smpMacro << " g_BindlessSamplers[NonUniformResourceIndex(kite_smp_"
                     << texPin->Name << ")]\n";
            } else {
                decl << "#define " << texMacro << " " << slotIt->second.first << "\n"
                     << "#define " << smpMacro << " " << slotIt->second.second << "\n";
            }
            decl << "#define " << texPin->Name << " " << texMacro << "\n"
                 << "#define " << texPin->Name << "_Sampler " << smpMacro << "\n";
            if (ctx.IsWPOStage || ctx.IsDisplacementStage ||
                (ctx.UseBindlessCompute && (texPin->Type == MaterialValueType::TextureCube || texPin->Type == MaterialValueType::Texture3D))) {
                decl << "#define " << callMacro << "(c) (" << texMacro << ".SampleLevel(" << smpMacro << ", (c), 0.0))\n";
            } else if (ctx.UseBindlessCompute) {
                decl << "#define " << callMacro << "(c) (" << texMacro << ".SampleGrad(" << smpMacro
                     << ", (c), kite_uvdx, kite_uvdy))\n";
            } else {
                decl << "#define " << callMacro << "(c) (" << texMacro << ".Sample(" << smpMacro << ", (c)))\n";
            }
        }
        decl << "#ifndef KITE_SAMPLE\n"
             << "#define KITE_SAMPLE(tex, coord) KITE_SAMPLE_CALL_##tex(coord)\n"
             << "#endif\n"
             << "#ifndef KITE_SAMPLE_LEVEL\n"
             << "#define KITE_SAMPLE_LEVEL(tex, coord, lod) (KITE_TEX_##tex.SampleLevel(KITE_SMP_##tex, (coord), (lod)))\n"
             << "#endif\n"
             << "#ifndef KITE_SAMPLE_GRAD\n"
             << "#define KITE_SAMPLE_GRAD(tex, coord, ddxVal, ddyVal) (KITE_TEX_##tex.SampleGrad(KITE_SMP_##tex, (coord), (ddxVal), (ddyVal)))\n"
             << "#endif\n";

        decl << returnType << " " << funcName << "(";
        bool firstParam = true;
        auto comma = [&]() {
            if (!firstParam) decl << ", ";
            firstParam = false;
        };
        for (const auto& in : ctx.Node.Inputs) {
            if (IsMaterialTextureObjectType(in.Type)) continue;
            comma();
            decl << MaterialGraphInternal::HLSLTypeName(in.Type) << " " << in.Name;
        }
        for (size_t oi = 1u; oi < ctx.Node.Outputs.size(); ++oi) {
            comma();
            decl << "out " << MaterialGraphInternal::HLSLTypeName(ctx.Node.Outputs[oi].second)
                 << " " << ctx.Node.Outputs[oi].first;
        }
        if (ctx.UseBindlessSpace9) {
            for (const MaterialIRInput* texPin : texInputs) {
                comma();
                decl << "uint kite_tex_" << texPin->Name;
                comma();
                decl << "uint kite_smp_" << texPin->Name;
            }
        }
        if (ctx.UseBindlessCompute && !texInputs.empty()) {
            comma();
            decl << "float2 kite_uvdx";
            comma();
            decl << "float2 kite_uvdy";
        }
        decl << ") {\n";
        for (size_t oi = 1u; oi < ctx.Node.Outputs.size(); ++oi) {
            decl << "    " << ctx.Node.Outputs[oi].first << " = "
                 << MaterialGraphInternal::FormatHLSLScalarBroadcast(ctx.Node.Outputs[oi].second, 0.0f) << ";\n";
        }
        decl << "#line 1 \"mg_node_" << ctx.Node.ID << "\"\n"
             << StripRedundantAllowlistedIncludesPreserveLines(code, ctx.Node.ID)
             << "\n#line 1 \"mg_custom_epilogue\"\n}\n";
        for (const MaterialIRInput* texPin : texInputs) {
            decl << "#undef KITE_SAMPLE_CALL_" << texPin->Name << "\n"
                 << "#undef " << texPin->Name << "_Sampler\n"
                 << "#undef " << texPin->Name << "\n"
                 << "#undef KITE_SMP_" << texPin->Name << "\n"
                 << "#undef KITE_TEX_" << texPin->Name << "\n";
        }
        decl << "#undef KITE_SAMPLE_GRAD\n"
             << "#undef KITE_SAMPLE_LEVEL\n"
             << "#undef KITE_SAMPLE\n";

        std::ostringstream stmts;
        for (size_t oi = 1u; oi < ctx.Node.Outputs.size(); ++oi) {
            const std::string outVar = ctx.Temporary + "_e" + std::to_string(oi);
            stmts << "    " << MaterialGraphInternal::HLSLTypeName(ctx.Node.Outputs[oi].second)
                  << " " << outVar << " = "
                  << MaterialGraphInternal::FormatHLSLScalarBroadcast(ctx.Node.Outputs[oi].second, 0.0f) << ";\n";
            output.Outputs[ctx.Node.Outputs[oi].first] = outVar;
        }
        const std::string primaryVar = ctx.Temporary + "_ret";
        stmts << "    " << returnType << " " << primaryVar << " = " << funcName << "(";
        bool firstArg = true;
        auto argComma = [&]() {
            if (!firstArg) stmts << ", ";
            firstArg = false;
        };
        for (const auto& in : ctx.Node.Inputs) {
            if (IsMaterialTextureObjectType(in.Type)) continue;
            argComma();
            stmts << ctx.Inputs.at(in.Name);
        }
        for (size_t oi = 1u; oi < ctx.Node.Outputs.size(); ++oi) {
            argComma();
            stmts << ctx.Temporary << "_e" << oi;
        }
        if (ctx.UseBindlessSpace9) {
            for (const MaterialIRInput* texPin : texInputs) {
                const auto& slotPair = ctx.NamedTextureSlots->at(texPin->Name);
                argComma();
                stmts << slotPair.first;
                argComma();
                stmts << slotPair.second;
            }
        }
        if (ctx.UseBindlessCompute && !texInputs.empty()) {
            std::string dxExpr = "graphUVdx";
            std::string dyExpr = "graphUVdy";
            if (ctx.InputUVGrads) {
                if (auto uvIt = ctx.InputUVGrads->find("uv"); uvIt != ctx.InputUVGrads->end()) {
                    dxExpr = uvIt->second.first;
                    dyExpr = uvIt->second.second;
                }
            }
            argComma();
            stmts << dxExpr;
            argComma();
            stmts << dyExpr;
        }
        stmts << ");\n";

        output.Statements = stmts.str();
        output.Outputs[ctx.Node.Outputs[0].first] = primaryVar;
        output.Includes = std::move(analysis.ResolvedIncludeRelPaths);
        output.DeclarationKey = funcName;
        output.Declarations = decl.str();
        output.CompilerKeyContribution = analysis.CompilerKeyTag;
        return true;
    };

    MaterialGraphDiagnostic ignoreErr{};
    (void)registry.Register(std::move(lowering), &ignoreErr);
}

} // namespace Kite
