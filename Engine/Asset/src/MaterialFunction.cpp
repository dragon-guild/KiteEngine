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

#include <Kite/MaterialFunction.hpp>
#include <Kite/AssetDSL.hpp>
#include <Kite/FileSystem.hpp>
#include <Kite/Path.hpp>
#include <Kite/UUID.hpp>

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cmath>
#include <iomanip>
#include <locale>
#include <map>
#include <set>
#include <sstream>
#include <unordered_map>

namespace Kite {
namespace {

    bool SetFuncDiag(MaterialGraphDiagnostic* outError,
                     std::string code,
                     std::string message,
                     uint64_t nodeID = 0,
                     std::string field = "MaterialFunction") {
        if (outError) {
            *outError = MaterialGraphDiagnostic{
                std::move(code), std::move(message), {}, nodeID, std::move(field), "MaterialFunction"
            };
        }
        return false;
    }

    size_t ValueWidth(MaterialValueType t) {
        switch (t) {
            case MaterialValueType::Float:  return 1u;
            case MaterialValueType::Float2: return 2u;
            case MaterialValueType::Float3: return 3u;
            case MaterialValueType::Float4: return 4u;
            case MaterialValueType::MaterialAttributes:
            case MaterialValueType::Texture2D:
            case MaterialValueType::Texture2DArray:
            case MaterialValueType::TextureCube:
            case MaterialValueType::Texture3D:
                return 0u;
        }
        return 1u;
    }

    std::string TypeToString(MaterialValueType t) {
        switch (t) {
            case MaterialValueType::Float:  return "Float";
            case MaterialValueType::Float2: return "Float2";
            case MaterialValueType::Float3: return "Float3";
            case MaterialValueType::Float4: return "Float4";
            case MaterialValueType::MaterialAttributes: return "MaterialAttributes";
            case MaterialValueType::Texture2D: return "Texture2D";
            case MaterialValueType::Texture2DArray: return "Texture2DArray";
            case MaterialValueType::TextureCube: return "TextureCube";
            case MaterialValueType::Texture3D: return "Texture3D";
        }
        return "Float";
    }

    bool ParseTypeString(std::string_view text, MaterialValueType& outType) {
        if (text == "Float")  { outType = MaterialValueType::Float; return true; }
        if (text == "Float2") { outType = MaterialValueType::Float2; return true; }
        if (text == "Float3") { outType = MaterialValueType::Float3; return true; }
        if (text == "Float4") { outType = MaterialValueType::Float4; return true; }
        if (text == "MaterialAttributes") { outType = MaterialValueType::MaterialAttributes; return true; }
        if (text == "Texture2D") { outType = MaterialValueType::Texture2D; return true; }
        if (text == "Texture2DArray") { outType = MaterialValueType::Texture2DArray; return true; }
        if (text == "TextureCube") { outType = MaterialValueType::TextureCube; return true; }
        if (text == "Texture3D") { outType = MaterialValueType::Texture3D; return true; }
        return false;
    }

    std::string FormatFloat(float v) {
        std::ostringstream ss;
        ss.imbue(std::locale::classic());
        ss << std::setprecision(7) << v;
        std::string s = ss.str();
        if (s == "-0") s = "0";
        return s;
    }

    std::string FormatVal(const MaterialValue& v) {
        if (v.Type == MaterialValueType::MaterialAttributes || IsMaterialTextureObjectType(v.Type)) {
            return "[]";
        }
        if (v.Type == MaterialValueType::Float) {
            return FormatFloat(v.Components.empty() ? 0.0f : v.Components[0]);
        }
        std::ostringstream ss;
        ss << "[";
        const size_t n = std::min<size_t>(v.Components.size(), 4u);
        for (size_t i = 0; i < n; ++i) {
            if (i > 0) ss << ", ";
            ss << FormatFloat(v.Components[i]);
        }
        ss << "]";
        return ss.str();
    }

    std::string FormatPropVal(const MaterialNodePropertyValue& v) {
        if (const auto* s = std::get_if<std::string>(&v)) return AssetDSL::QuoteString(*s);
        if (const auto* b = std::get_if<bool>(&v)) return *b ? "true" : "false";
        return FormatVal(std::get<MaterialValue>(v));
    }

    bool ParseValString(std::string_view text, MaterialValueType type, MaterialValue& outVal) {
        while (!text.empty() && std::isspace(static_cast<unsigned char>(text.front()))) text.remove_prefix(1);
        while (!text.empty() && std::isspace(static_cast<unsigned char>(text.back()))) text.remove_suffix(1);
        outVal = {};
        outVal.Type = type;
        const size_t expected = ValueWidth(type);
        if (type == MaterialValueType::MaterialAttributes || IsMaterialTextureObjectType(type)) {
            return text == "[]" || text == "default";
        }
        if (type == MaterialValueType::Float) {
            if (!text.empty() && text.front() == '[') {
                text.remove_prefix(1);
                if (!text.empty() && text.back() == ']') text.remove_suffix(1);
            }
            float f = 0.0f;
            auto [end, ec] = std::from_chars(text.data(), text.data() + text.size(), f);
            if (ec != std::errc{} || !std::isfinite(f)) return false;
            outVal.Components.push_back(f);
            return true;
        }
        if (text.size() < 2 || text.front() != '[' || text.back() != ']') return false;
        text = text.substr(1, text.size() - 2);
        std::string copy(text);
        std::replace(copy.begin(), copy.end(), ',', ' ');
        std::istringstream iss(copy);
        iss.imbue(std::locale::classic());
        float f = 0.0f;
        while (iss >> f) {
            if (!std::isfinite(f)) return false;
            outVal.Components.push_back(f);
        }
        return outVal.Components.size() == expected;
    }

    MaterialValue MakeVal(MaterialValueType type, std::initializer_list<float> comps) {
        MaterialValue v{};
        v.Type = type;
        v.Components.assign(comps.begin(), comps.end());
        return v;
    }

    MaterialNodePropertyValue ParseNodeProp(const AssetProperty& p,
                                            const std::vector<MaterialNodePropertyDefinition>& defs) {
        for (const auto& def : defs) {
            if (def.Name != p.Key) continue;
            if (def.Kind == MaterialPropertyKind::String) return p.AsString();
            if (def.Kind == MaterialPropertyKind::Boolean) return p.AsBool(false);
            if (def.Kind == MaterialPropertyKind::Number) {
                MaterialValue v{};
                const auto vec = p.AsFloatArray();
                if (!vec.empty() && vec.size() <= 4u) {
                    v.Type = static_cast<MaterialValueType>(vec.size() - 1u);
                    v.Components = vec;
                } else {
                    v.Type = MaterialValueType::Float;
                    v.Components = { p.AsFloat(0.0f) };
                }
                return v;
            }
        }
        if (p.RawValue == "true" || p.RawValue == "false") return p.AsBool(false);
        return p.AsString();
    }

    std::string NormalizePath(std::string_view p) {
        std::string s(p);
        std::replace(s.begin(), s.end(), '\\', '/');
        while (s.size() >= 2 && s[0] == '.' && s[1] == '/') s.erase(0, 2);
        return s;
    }

    MaterialGraphNode MakeFuncInputNode(uint64_t id, const std::string& name, MaterialValueType t, const MaterialValue& defVal) {
        MaterialGraphNode n{};
        n.ID = id;
        n.Type = "FunctionInput";
        n.Properties.push_back({ "name", name, {} });
        n.Properties.push_back({ "defaultValue", defVal, {} });
        n.Outputs.push_back({ "value", t, {} });
        return n;
    }

    MaterialGraphNode MakeFuncOutputNode(uint64_t id, const std::string& name, MaterialValueType t, const MaterialValue& defVal) {
        MaterialGraphNode n{};
        n.ID = id;
        n.Type = "FunctionOutput";
        n.Properties.push_back({ "name", name, {} });
        n.Inputs.push_back({ "value", t, defVal, {} });
        return n;
    }

    MaterialFunctionDocument BuildMF_Triplanar() {
        using T = MaterialValueType;
        MaterialFunctionDocument doc{};
        doc.Identity = 360201ull;
        doc.Name = "MF_Triplanar";
        doc.Category = "Texturing";
        doc.Inputs = {
            { "colorX", T::Float3, MakeVal(T::Float3, { 0.8f, 0.2f, 0.2f }) },
            { "colorY", T::Float3, MakeVal(T::Float3, { 0.2f, 0.8f, 0.2f }) },
            { "colorZ", T::Float3, MakeVal(T::Float3, { 0.2f, 0.2f, 0.8f }) },
            { "normalWS", T::Float3, MakeVal(T::Float3, { 0.0f, 1.0f, 0.0f }) },
            { "sharpness", T::Float, MakeVal(T::Float, { 4.0f }) }
        };
        doc.Outputs = { { "rgb", T::Float3 } };

        doc.Nodes.push_back(MakeFuncInputNode(1, "colorX", T::Float3, MakeVal(T::Float3, { 0.8f, 0.2f, 0.2f })));
        doc.Nodes.push_back(MakeFuncInputNode(2, "colorY", T::Float3, MakeVal(T::Float3, { 0.2f, 0.8f, 0.2f })));
        doc.Nodes.push_back(MakeFuncInputNode(3, "colorZ", T::Float3, MakeVal(T::Float3, { 0.2f, 0.2f, 0.8f })));
        doc.Nodes.push_back(MakeFuncInputNode(4, "normalWS", T::Float3, MakeVal(T::Float3, { 0.0f, 1.0f, 0.0f })));
        doc.Nodes.push_back(MakeFuncInputNode(5, "sharpness", T::Float, MakeVal(T::Float, { 4.0f })));

        // id=6 Abs(normalWS)
        {
            MaterialGraphNode n{};
            n.ID = 6; n.Type = "Abs";
            n.Inputs.push_back({ "x", T::Float3, MakeVal(T::Float3, { 0.0f, 1.0f, 0.0f }), {} });
            n.Outputs.push_back({ "result", T::Float3, {} });
            doc.Nodes.push_back(std::move(n));
        }
        // id=7 Power(absN, sharpness)
        {
            MaterialGraphNode n{};
            n.ID = 7; n.Type = "Power";
            n.Inputs.push_back({ "base", T::Float3, MakeVal(T::Float3, { 0.0f, 1.0f, 0.0f }), {} });
            n.Inputs.push_back({ "exponent", T::Float3, MakeVal(T::Float3, { 4.0f, 4.0f, 4.0f }), {} });
            n.Outputs.push_back({ "result", T::Float3, {} });
            doc.Nodes.push_back(std::move(n));
        }
        // id=8 Dot(weights, (1,1,1)) for normalization sum
        {
            MaterialGraphNode n{};
            n.ID = 8; n.Type = "Dot";
            n.Inputs.push_back({ "a", T::Float3, MakeVal(T::Float3, { 1.0f, 1.0f, 1.0f }), {} });
            n.Inputs.push_back({ "b", T::Float3, MakeVal(T::Float3, { 1.0f, 1.0f, 1.0f }), {} });
            n.Outputs.push_back({ "result", T::Float, {} });
            doc.Nodes.push_back(std::move(n));
        }
        // id=9 Max(sum, 1e-4)
        {
            MaterialGraphNode n{};
            n.ID = 9; n.Type = "Max";
            n.Inputs.push_back({ "a", T::Float, MakeVal(T::Float, { 1.0f }), {} });
            n.Inputs.push_back({ "b", T::Float, MakeVal(T::Float, { 0.0001f }), {} });
            n.Outputs.push_back({ "result", T::Float, {} });
            doc.Nodes.push_back(std::move(n));
        }
        // id=10 Divide(powWeights, safeSum) -> normalized float3 weights
        {
            MaterialGraphNode n{};
            n.ID = 10; n.Type = "Divide";
            n.Inputs.push_back({ "a", T::Float3, MakeVal(T::Float3, { 1.0f, 1.0f, 1.0f }), {} });
            n.Inputs.push_back({ "b", T::Float, MakeVal(T::Float, { 1.0f }), {} });
            n.Outputs.push_back({ "result", T::Float3, {} });
            doc.Nodes.push_back(std::move(n));
        }
        // id=11 Split(weights) -> r,g,b
        {
            MaterialGraphNode n{};
            n.ID = 11; n.Type = "Split";
            n.Inputs.push_back({ "in", T::Float3, MakeVal(T::Float3, { 0.0f, 1.0f, 0.0f }), {} });
            n.Outputs.push_back({ "r", T::Float, {} });
            n.Outputs.push_back({ "g", T::Float, {} });
            n.Outputs.push_back({ "b", T::Float, {} });
            doc.Nodes.push_back(std::move(n));
        }
        // id=12 Multiply(colorX, w.r), id=13 Multiply(colorY, w.g), id=14 Multiply(colorZ, w.b)
        for (uint64_t mid = 12; mid <= 14; ++mid) {
            MaterialGraphNode n{};
            n.ID = mid; n.Type = "Multiply";
            n.Inputs.push_back({ "a", T::Float3, MakeVal(T::Float3, { 1.0f, 1.0f, 1.0f }), {} });
            n.Inputs.push_back({ "b", T::Float, MakeVal(T::Float, { 1.0f }), {} });
            n.Outputs.push_back({ "result", T::Float3, {} });
            doc.Nodes.push_back(std::move(n));
        }
        // id=15 Add(wx, wy), id=16 Add(sumXY, wz)
        for (uint64_t aid = 15; aid <= 16; ++aid) {
            MaterialGraphNode n{};
            n.ID = aid; n.Type = "Add";
            n.Inputs.push_back({ "a", T::Float3, MakeVal(T::Float3, { 0.0f, 0.0f, 0.0f }), {} });
            n.Inputs.push_back({ "b", T::Float3, MakeVal(T::Float3, { 0.0f, 0.0f, 0.0f }), {} });
            n.Outputs.push_back({ "result", T::Float3, {} });
            doc.Nodes.push_back(std::move(n));
        }
        doc.Nodes.push_back(MakeFuncOutputNode(17, "rgb", T::Float3, MakeVal(T::Float3, { 0.0f, 0.0f, 0.0f })));

        doc.Connections = {
            { { 4, "value" }, { 6, "x" } },
            { { 6, "result" }, { 7, "base" } },
            { { 5, "value" }, { 7, "exponent" } },
            { { 7, "result" }, { 8, "a" } },
            { { 8, "result" }, { 9, "a" } },
            { { 7, "result" }, { 10, "a" } },
            { { 9, "result" }, { 10, "b" } },
            { { 10, "result" }, { 11, "in" } },
            { { 1, "value" }, { 12, "a" } },
            { { 11, "r" }, { 12, "b" } },
            { { 2, "value" }, { 13, "a" } },
            { { 11, "g" }, { 13, "b" } },
            { { 3, "value" }, { 14, "a" } },
            { { 11, "b" }, { 14, "b" } },
            { { 12, "result" }, { 15, "a" } },
            { { 13, "result" }, { 15, "b" } },
            { { 15, "result" }, { 16, "a" } },
            { { 14, "result" }, { 16, "b" } },
            { { 16, "result" }, { 17, "value" } }
        };
        return doc;
    }

    MaterialFunctionDocument BuildMF_DetailNormal() {
        using T = MaterialValueType;
        MaterialFunctionDocument doc{};
        doc.Identity = 360202ull;
        doc.Name = "MF_DetailNormal";
        doc.Category = "Normals";
        doc.Inputs = {
            { "baseNormal", T::Float3, MakeVal(T::Float3, { 0.0f, 0.0f, 1.0f }) },
            { "detailNormal", T::Float3, MakeVal(T::Float3, { 0.0f, 0.0f, 1.0f }) },
            { "intensity", T::Float, MakeVal(T::Float, { 0.5f }) }
        };
        doc.Outputs = { { "normal", T::Float3 } };

        doc.Nodes.push_back(MakeFuncInputNode(1, "baseNormal", T::Float3, MakeVal(T::Float3, { 0.0f, 0.0f, 1.0f })));
        doc.Nodes.push_back(MakeFuncInputNode(2, "detailNormal", T::Float3, MakeVal(T::Float3, { 0.0f, 0.0f, 1.0f })));
        doc.Nodes.push_back(MakeFuncInputNode(3, "intensity", T::Float, MakeVal(T::Float, { 0.5f })));
        {
            MaterialGraphNode n{};
            n.ID = 4; n.Type = "BlendNormal";
            n.Inputs.push_back({ "base", T::Float3, MakeVal(T::Float3, { 0.0f, 0.0f, 1.0f }), {} });
            n.Inputs.push_back({ "detail", T::Float3, MakeVal(T::Float3, { 0.0f, 0.0f, 1.0f }), {} });
            n.Inputs.push_back({ "strength", T::Float, MakeVal(T::Float, { 1.0f }), {} });
            n.Outputs.push_back({ "normal", T::Float3, {} });
            doc.Nodes.push_back(std::move(n));
        }
        doc.Nodes.push_back(MakeFuncOutputNode(5, "normal", T::Float3, MakeVal(T::Float3, { 0.0f, 0.0f, 1.0f })));

        doc.Connections = {
            { { 1, "value" }, { 4, "base" } },
            { { 2, "value" }, { 4, "detail" } },
            { { 3, "value" }, { 4, "strength" } },
            { { 4, "normal" }, { 5, "value" } }
        };
        return doc;
    }

    MaterialFunctionDocument BuildMF_WetnessPuddle() {
        using T = MaterialValueType;
        MaterialFunctionDocument doc{};
        doc.Identity = 360203ull;
        doc.Name = "MF_WetnessPuddle";
        doc.Category = "Weather";
        doc.Inputs = {
            { "baseColor", T::Float3, MakeVal(T::Float3, { 0.5f, 0.5f, 0.5f }) },
            { "roughness", T::Float, MakeVal(T::Float, { 0.6f }) },
            { "wetnessMask", T::Float, MakeVal(T::Float, { 0.5f }) }
        };
        doc.Outputs = {
            { "baseColor", T::Float3 },
            { "roughness", T::Float }
        };

        doc.Nodes.push_back(MakeFuncInputNode(1, "baseColor", T::Float3, MakeVal(T::Float3, { 0.5f, 0.5f, 0.5f })));
        doc.Nodes.push_back(MakeFuncInputNode(2, "roughness", T::Float, MakeVal(T::Float, { 0.6f })));
        doc.Nodes.push_back(MakeFuncInputNode(3, "wetnessMask", T::Float, MakeVal(T::Float, { 0.5f })));
        {
            MaterialGraphNode n{};
            n.ID = 4; n.Type = "Saturate";
            n.Inputs.push_back({ "x", T::Float, MakeVal(T::Float, { 0.5f }), {} });
            n.Outputs.push_back({ "result", T::Float, {} });
            doc.Nodes.push_back(std::move(n));
        }
        {
            MaterialGraphNode n{};
            n.ID = 5; n.Type = "Multiply";
            n.Inputs.push_back({ "a", T::Float3, MakeVal(T::Float3, { 0.5f, 0.5f, 0.5f }), {} });
            n.Inputs.push_back({ "b", T::Float, MakeVal(T::Float, { 0.45f }), {} });
            n.Outputs.push_back({ "result", T::Float3, {} });
            doc.Nodes.push_back(std::move(n));
        }
        {
            MaterialGraphNode n{};
            n.ID = 6; n.Type = "Lerp";
            n.Inputs.push_back({ "a", T::Float3, MakeVal(T::Float3, { 0.5f, 0.5f, 0.5f }), {} });
            n.Inputs.push_back({ "b", T::Float3, MakeVal(T::Float3, { 0.225f, 0.225f, 0.225f }), {} });
            n.Inputs.push_back({ "alpha", T::Float, MakeVal(T::Float, { 0.5f }), {} });
            n.Outputs.push_back({ "result", T::Float3, {} });
            doc.Nodes.push_back(std::move(n));
        }
        {
            MaterialGraphNode n{};
            n.ID = 7; n.Type = "Lerp";
            n.Inputs.push_back({ "a", T::Float, MakeVal(T::Float, { 0.6f }), {} });
            n.Inputs.push_back({ "b", T::Float, MakeVal(T::Float, { 0.05f }), {} });
            n.Inputs.push_back({ "alpha", T::Float, MakeVal(T::Float, { 0.5f }), {} });
            n.Outputs.push_back({ "result", T::Float, {} });
            doc.Nodes.push_back(std::move(n));
        }
        doc.Nodes.push_back(MakeFuncOutputNode(8, "baseColor", T::Float3, MakeVal(T::Float3, { 0.5f, 0.5f, 0.5f })));
        doc.Nodes.push_back(MakeFuncOutputNode(9, "roughness", T::Float, MakeVal(T::Float, { 0.6f })));

        doc.Connections = {
            { { 3, "value" }, { 4, "x" } },
            { { 1, "value" }, { 5, "a" } },
            { { 1, "value" }, { 6, "a" } },
            { { 5, "result" }, { 6, "b" } },
            { { 4, "result" }, { 6, "alpha" } },
            { { 2, "value" }, { 7, "a" } },
            { { 4, "result" }, { 7, "alpha" } },
            { { 6, "result" }, { 8, "value" } },
            { { 7, "result" }, { 9, "value" } }
        };
        return doc;
    }

    MaterialFunctionDocument BuildMF_WeatherSnow() {
        using T = MaterialValueType;
        MaterialFunctionDocument doc{};
        doc.Identity = 360204ull;
        doc.Name = "MF_WeatherSnow";
        doc.Category = "Weather";
        doc.Inputs = {
            { "baseColor", T::Float3, MakeVal(T::Float3, { 0.4f, 0.35f, 0.3f }) },
            { "roughness", T::Float, MakeVal(T::Float, { 0.7f }) },
            { "worldNormal", T::Float3, MakeVal(T::Float3, { 0.0f, 1.0f, 0.0f }) },
            { "snowAmount", T::Float, MakeVal(T::Float, { 0.6f }) }
        };
        doc.Outputs = {
            { "baseColor", T::Float3 },
            { "roughness", T::Float },
            { "snowMask", T::Float }
        };

        doc.Nodes.push_back(MakeFuncInputNode(1, "baseColor", T::Float3, MakeVal(T::Float3, { 0.4f, 0.35f, 0.3f })));
        doc.Nodes.push_back(MakeFuncInputNode(2, "roughness", T::Float, MakeVal(T::Float, { 0.7f })));
        doc.Nodes.push_back(MakeFuncInputNode(3, "worldNormal", T::Float3, MakeVal(T::Float3, { 0.0f, 1.0f, 0.0f })));
        doc.Nodes.push_back(MakeFuncInputNode(4, "snowAmount", T::Float, MakeVal(T::Float, { 0.6f })));
        {
            MaterialGraphNode n{};
            n.ID = 5; n.Type = "Split";
            n.Inputs.push_back({ "in", T::Float3, MakeVal(T::Float3, { 0.0f, 1.0f, 0.0f }), {} });
            n.Outputs.push_back({ "r", T::Float, {} });
            n.Outputs.push_back({ "g", T::Float, {} });
            n.Outputs.push_back({ "b", T::Float, {} });
            doc.Nodes.push_back(std::move(n));
        }
        {
            MaterialGraphNode n{};
            n.ID = 6; n.Type = "Multiply";
            n.Inputs.push_back({ "a", T::Float, MakeVal(T::Float, { 1.0f }), {} });
            n.Inputs.push_back({ "b", T::Float, MakeVal(T::Float, { 0.6f }), {} });
            n.Outputs.push_back({ "result", T::Float, {} });
            doc.Nodes.push_back(std::move(n));
        }
        {
            MaterialGraphNode n{};
            n.ID = 7; n.Type = "Saturate";
            n.Inputs.push_back({ "x", T::Float, MakeVal(T::Float, { 0.6f }), {} });
            n.Outputs.push_back({ "result", T::Float, {} });
            doc.Nodes.push_back(std::move(n));
        }
        {
            MaterialGraphNode n{};
            n.ID = 8; n.Type = "Lerp";
            n.Inputs.push_back({ "a", T::Float3, MakeVal(T::Float3, { 0.4f, 0.35f, 0.3f }), {} });
            n.Inputs.push_back({ "b", T::Float3, MakeVal(T::Float3, { 0.92f, 0.95f, 0.98f }), {} });
            n.Inputs.push_back({ "alpha", T::Float, MakeVal(T::Float, { 0.5f }), {} });
            n.Outputs.push_back({ "result", T::Float3, {} });
            doc.Nodes.push_back(std::move(n));
        }
        {
            MaterialGraphNode n{};
            n.ID = 9; n.Type = "Lerp";
            n.Inputs.push_back({ "a", T::Float, MakeVal(T::Float, { 0.7f }), {} });
            n.Inputs.push_back({ "b", T::Float, MakeVal(T::Float, { 0.35f }), {} });
            n.Inputs.push_back({ "alpha", T::Float, MakeVal(T::Float, { 0.5f }), {} });
            n.Outputs.push_back({ "result", T::Float, {} });
            doc.Nodes.push_back(std::move(n));
        }
        doc.Nodes.push_back(MakeFuncOutputNode(10, "baseColor", T::Float3, MakeVal(T::Float3, { 0.92f, 0.95f, 0.98f })));
        doc.Nodes.push_back(MakeFuncOutputNode(11, "roughness", T::Float, MakeVal(T::Float, { 0.35f })));
        doc.Nodes.push_back(MakeFuncOutputNode(12, "snowMask", T::Float, MakeVal(T::Float, { 0.0f })));

        doc.Connections = {
            { { 3, "value" }, { 5, "in" } },
            { { 5, "g" }, { 6, "a" } },
            { { 4, "value" }, { 6, "b" } },
            { { 6, "result" }, { 7, "x" } },
            { { 1, "value" }, { 8, "a" } },
            { { 7, "result" }, { 8, "alpha" } },
            { { 2, "value" }, { 9, "a" } },
            { { 7, "result" }, { 9, "alpha" } },
            { { 8, "result" }, { 10, "value" } },
            { { 9, "result" }, { 11, "value" } },
            { { 7, "result" }, { 12, "value" } }
        };
        return doc;
    }

    MaterialGraphNode MakeFnConst(uint64_t id, MaterialValueType type, std::initializer_list<float> comps) {
        MaterialGraphNode n{};
        n.ID = id;
        n.Type = "Constant";
        n.Properties.push_back({ "value", MakeVal(type, comps), {} });
        n.Outputs.push_back({ "value", type, {} });
        return n;
    }

    MaterialGraphNode MakeFnBuiltin(uint64_t id, const std::string& type, std::initializer_list<MaterialValueType> inputTypes) {
        using T = MaterialValueType;
        MaterialGraphNode out{};
        out.ID = id;
        out.Type = type;
        const auto* def = MaterialNodeRegistry::Builtins().Find(type);
        if (!def || def->Signatures.empty()) return out;

        const MaterialNodeSignature* matched = &def->Signatures.front();
        if (inputTypes.size() > 0u) {
            std::vector<T> wanted(inputTypes.begin(), inputTypes.end());
            for (const auto& sig : def->Signatures) {
                if (sig.Inputs.size() != wanted.size()) continue;
                bool ok = true;
                for (size_t i = 0; i < wanted.size(); ++i) {
                    if (sig.Inputs[i].Type.value_or(T::Float) != wanted[i]) {
                        ok = false;
                        break;
                    }
                }
                if (ok) {
                    matched = &sig;
                    break;
                }
            }
        }
        for (const auto& pin : matched->Inputs) {
            out.Inputs.push_back({ pin.Name, pin.Type.value_or(T::Float), pin.Default, {} });
        }
        for (const auto& pin : matched->Outputs) {
            out.Outputs.push_back({ pin.Name, pin.Type.value_or(T::Float), pin.Default, {} });
        }
        return out;
    }

    MaterialFunctionDocument BuildMF_WorldAlignedTexture() {
        using T = MaterialValueType;
        MaterialFunctionDocument doc{};
        doc.Identity = 360205ull;
        doc.Name = "MF_WorldAlignedTexture";
        doc.Category = "Coordinates";
        doc.Inputs = {
            { "worldPos", T::Float3, MakeVal(T::Float3, { 0.0f, 0.0f, 0.0f }) },
            { "worldNormal", T::Float3, MakeVal(T::Float3, { 0.0f, 1.0f, 0.0f }) },
            { "textureSize", T::Float, MakeVal(T::Float, { 1.0f }) },
            { "blendSharpness", T::Float, MakeVal(T::Float, { 4.0f }) }
        };
        doc.Outputs = {
            { "uvXY", T::Float2 },
            { "uvXZ", T::Float2 },
            { "uvZY", T::Float2 },
            { "weights", T::Float3 }
        };

        doc.Nodes.push_back(MakeFuncInputNode(1, "worldPos", T::Float3, MakeVal(T::Float3, { 0.0f, 0.0f, 0.0f })));
        doc.Nodes.push_back(MakeFuncInputNode(2, "worldNormal", T::Float3, MakeVal(T::Float3, { 0.0f, 1.0f, 0.0f })));
        doc.Nodes.push_back(MakeFuncInputNode(3, "textureSize", T::Float, MakeVal(T::Float, { 1.0f })));
        doc.Nodes.push_back(MakeFuncInputNode(4, "blendSharpness", T::Float, MakeVal(T::Float, { 4.0f })));

        doc.Nodes.push_back(MakeFnConst(5, T::Float, { 1e-4f }));
        doc.Nodes.push_back(MakeFnBuiltin(6, "Max", { T::Float, T::Float }));
        doc.Nodes.push_back(MakeFnBuiltin(7, "Divide", { T::Float3, T::Float }));
        doc.Nodes.push_back(MakeFnBuiltin(8, "Split", { T::Float3 }));
        doc.Nodes.push_back(MakeFnBuiltin(9, "Combine", { T::Float, T::Float, T::Float, T::Float }));
        doc.Nodes.push_back(MakeFnBuiltin(10, "Combine", { T::Float, T::Float, T::Float, T::Float }));
        doc.Nodes.push_back(MakeFnBuiltin(11, "Combine", { T::Float, T::Float, T::Float, T::Float }));
        doc.Nodes.push_back(MakeFnBuiltin(12, "Abs", { T::Float3 }));
        doc.Nodes.push_back(MakeFnBuiltin(13, "Max", { T::Float, T::Float }));
        doc.Nodes.push_back(MakeFnBuiltin(14, "Power", { T::Float3, T::Float3 }));
        doc.Nodes.push_back(MakeFnConst(15, T::Float3, { 1.0f, 1.0f, 1.0f }));
        doc.Nodes.push_back(MakeFnBuiltin(24, "Multiply", { T::Float3, T::Float }));
        doc.Nodes.push_back(MakeFnBuiltin(16, "Dot", { T::Float3, T::Float3 }));
        doc.Nodes.push_back(MakeFnConst(17, T::Float, { 1e-5f }));
        doc.Nodes.push_back(MakeFnBuiltin(18, "Max", { T::Float, T::Float }));
        doc.Nodes.push_back(MakeFnBuiltin(19, "Divide", { T::Float3, T::Float }));

        doc.Nodes.push_back(MakeFuncOutputNode(20, "uvXY", T::Float2, MakeVal(T::Float2, { 0.0f, 0.0f })));
        doc.Nodes.push_back(MakeFuncOutputNode(21, "uvXZ", T::Float2, MakeVal(T::Float2, { 0.0f, 0.0f })));
        doc.Nodes.push_back(MakeFuncOutputNode(22, "uvZY", T::Float2, MakeVal(T::Float2, { 0.0f, 0.0f })));
        doc.Nodes.push_back(MakeFuncOutputNode(23, "weights", T::Float3, MakeVal(T::Float3, { 0.0f, 1.0f, 0.0f })));

        doc.Connections = {
            { { 3, "value" }, { 6, "a" } }, { { 5, "value" }, { 6, "b" } },
            { { 1, "value" }, { 7, "a" } }, { { 6, "result" }, { 7, "b" } },
            { { 7, "result" }, { 8, "in" } },
            { { 8, "r" }, { 9, "r" } }, { { 8, "g" }, { 9, "g" } },
            { { 8, "r" }, { 10, "r" } }, { { 8, "b" }, { 10, "g" } },
            { { 8, "b" }, { 11, "r" } }, { { 8, "g" }, { 11, "g" } },
            { { 9, "rg" }, { 20, "value" } }, { { 10, "rg" }, { 21, "value" } }, { { 11, "rg" }, { 22, "value" } },
            { { 2, "value" }, { 12, "x" } },
            { { 4, "value" }, { 13, "a" } }, { { 5, "value" }, { 13, "b" } },
            { { 12, "result" }, { 14, "base" } }, { { 15, "value" }, { 24, "a" } }, { { 13, "result" }, { 24, "b" } }, { { 24, "result" }, { 14, "exponent" } },
            { { 14, "result" }, { 16, "a" } }, { { 15, "value" }, { 16, "b" } },
            { { 16, "result" }, { 18, "a" } }, { { 17, "value" }, { 18, "b" } },
            { { 14, "result" }, { 19, "a" } }, { { 18, "result" }, { 19, "b" } },
            { { 19, "result" }, { 23, "value" } }
        };
        return doc;
    }

    MaterialFunctionDocument BuildMF_MacroVariation() {
        using T = MaterialValueType;
        MaterialFunctionDocument doc{};
        doc.Identity = 360206ull;
        doc.Name = "MF_MacroVariation";
        doc.Category = "Texturing";
        doc.Inputs = {
            { "uv", T::Float2, MakeVal(T::Float2, { 0.0f, 0.0f }) },
            { "baseColor", T::Float3, MakeVal(T::Float3, { 1.0f, 1.0f, 1.0f }) },
            { "macroScale", T::Float, MakeVal(T::Float, { 0.15f }) },
            { "macroContrast", T::Float, MakeVal(T::Float, { 0.35f }) }
        };
        doc.Outputs = { { "color", T::Float3 }, { "mask", T::Float } };

        doc.Nodes.push_back(MakeFuncInputNode(1, "uv", T::Float2, MakeVal(T::Float2, { 0.0f, 0.0f })));
        doc.Nodes.push_back(MakeFuncInputNode(2, "baseColor", T::Float3, MakeVal(T::Float3, { 1.0f, 1.0f, 1.0f })));
        doc.Nodes.push_back(MakeFuncInputNode(3, "macroScale", T::Float, MakeVal(T::Float, { 0.15f })));
        doc.Nodes.push_back(MakeFuncInputNode(4, "macroContrast", T::Float, MakeVal(T::Float, { 0.35f })));

        doc.Nodes.push_back(MakeFnConst(5, T::Float, { 0.37f }));
        doc.Nodes.push_back(MakeFnBuiltin(6, "Multiply", { T::Float, T::Float }));
        doc.Nodes.push_back(MakeFnBuiltin(7, "SimplexNoise", { T::Float2, T::Float }));
        doc.Nodes.push_back(MakeFnBuiltin(8, "SimplexNoise", { T::Float2, T::Float }));
        doc.Nodes.push_back(MakeFnBuiltin(9, "Add", { T::Float, T::Float }));
        doc.Nodes.push_back(MakeFnConst(10, T::Float, { 0.5f }));
        doc.Nodes.push_back(MakeFnBuiltin(11, "Multiply", { T::Float, T::Float }));
        doc.Nodes.push_back(MakeFnBuiltin(12, "Saturate", { T::Float }));
        doc.Nodes.push_back(MakeFnConst(13, T::Float, { 1.0f }));
        doc.Nodes.push_back(MakeFnBuiltin(14, "Subtract", { T::Float, T::Float }));
        doc.Nodes.push_back(MakeFnBuiltin(15, "Add", { T::Float, T::Float }));
        doc.Nodes.push_back(MakeFnBuiltin(16, "Lerp", { T::Float, T::Float, T::Float }));
        doc.Nodes.push_back(MakeFnBuiltin(17, "Multiply", { T::Float3, T::Float }));
        doc.Nodes.push_back(MakeFnBuiltin(18, "Saturate", { T::Float3 }));

        doc.Nodes.push_back(MakeFuncOutputNode(19, "color", T::Float3, MakeVal(T::Float3, { 1.0f, 1.0f, 1.0f })));
        doc.Nodes.push_back(MakeFuncOutputNode(20, "mask", T::Float, MakeVal(T::Float, { 0.5f })));

        doc.Connections = {
            { { 3, "value" }, { 6, "a" } }, { { 5, "value" }, { 6, "b" } },
            { { 1, "value" }, { 7, "position" } }, { { 3, "value" }, { 7, "scale" } },
            { { 1, "value" }, { 8, "position" } }, { { 6, "result" }, { 8, "scale" } },
            { { 7, "value" }, { 9, "a" } }, { { 8, "value" }, { 9, "b" } },
            { { 9, "result" }, { 11, "a" } }, { { 10, "value" }, { 11, "b" } },
            { { 11, "result" }, { 12, "x" } },
            { { 13, "value" }, { 14, "a" } }, { { 4, "value" }, { 14, "b" } },
            { { 13, "value" }, { 15, "a" } }, { { 4, "value" }, { 15, "b" } },
            { { 14, "result" }, { 16, "a" } }, { { 15, "result" }, { 16, "b" } }, { { 12, "result" }, { 16, "alpha" } },
            { { 2, "value" }, { 17, "a" } }, { { 16, "result" }, { 17, "b" } },
            { { 17, "result" }, { 18, "x" } },
            { { 18, "result" }, { 19, "value" } }, { { 12, "result" }, { 20, "value" } }
        };
        return doc;
    }

    MaterialFunctionDocument BuildMF_DetailTexturing() {
        using T = MaterialValueType;
        MaterialFunctionDocument doc{};
        doc.Identity = 360207ull;
        doc.Name = "MF_DetailTexturing";
        doc.Category = "Texturing";
        doc.Inputs = {
            { "baseColor", T::Float3, MakeVal(T::Float3, { 0.8f, 0.8f, 0.8f }) },
            { "detailDiffuse", T::Float3, MakeVal(T::Float3, { 0.5f, 0.5f, 0.5f }) },
            { "baseNormal", T::Float3, MakeVal(T::Float3, { 0.0f, 0.0f, 1.0f }) },
            { "detailNormal", T::Float3, MakeVal(T::Float3, { 0.0f, 0.0f, 1.0f }) },
            { "diffuseIntensity", T::Float, MakeVal(T::Float, { 0.5f }) },
            { "normalIntensity", T::Float, MakeVal(T::Float, { 0.5f }) }
        };
        doc.Outputs = { { "baseColor", T::Float3 }, { "normal", T::Float3 } };

        doc.Nodes.push_back(MakeFuncInputNode(1, "baseColor", T::Float3, MakeVal(T::Float3, { 0.8f, 0.8f, 0.8f })));
        doc.Nodes.push_back(MakeFuncInputNode(2, "detailDiffuse", T::Float3, MakeVal(T::Float3, { 0.5f, 0.5f, 0.5f })));
        doc.Nodes.push_back(MakeFuncInputNode(3, "baseNormal", T::Float3, MakeVal(T::Float3, { 0.0f, 0.0f, 1.0f })));
        doc.Nodes.push_back(MakeFuncInputNode(4, "detailNormal", T::Float3, MakeVal(T::Float3, { 0.0f, 0.0f, 1.0f })));
        doc.Nodes.push_back(MakeFuncInputNode(5, "diffuseIntensity", T::Float, MakeVal(T::Float, { 0.5f })));
        doc.Nodes.push_back(MakeFuncInputNode(6, "normalIntensity", T::Float, MakeVal(T::Float, { 0.5f })));

        doc.Nodes.push_back(MakeFnConst(7, T::Float3, { 2.0f, 2.0f, 2.0f }));
        doc.Nodes.push_back(MakeFnBuiltin(8, "Multiply", { T::Float3, T::Float3 }));
        doc.Nodes.push_back(MakeFnConst(9, T::Float3, { 1.0f, 1.0f, 1.0f }));
        doc.Nodes.push_back(MakeFnBuiltin(10, "Saturate", { T::Float }));
        doc.Nodes.push_back(MakeFnBuiltin(11, "Lerp", { T::Float3, T::Float3, T::Float }));
        doc.Nodes.push_back(MakeFnBuiltin(12, "Multiply", { T::Float3, T::Float3 }));
        doc.Nodes.push_back(MakeFnBuiltin(13, "Saturate", { T::Float3 }));
        doc.Nodes.push_back(MakeFnBuiltin(14, "BlendNormal", {}));

        doc.Nodes.push_back(MakeFuncOutputNode(15, "baseColor", T::Float3, MakeVal(T::Float3, { 0.8f, 0.8f, 0.8f })));
        doc.Nodes.push_back(MakeFuncOutputNode(16, "normal", T::Float3, MakeVal(T::Float3, { 0.0f, 0.0f, 1.0f })));

        doc.Connections = {
            { { 2, "value" }, { 8, "a" } }, { { 7, "value" }, { 8, "b" } },
            { { 5, "value" }, { 10, "x" } },
            { { 9, "value" }, { 11, "a" } }, { { 8, "result" }, { 11, "b" } }, { { 10, "result" }, { 11, "alpha" } },
            { { 1, "value" }, { 12, "a" } }, { { 11, "result" }, { 12, "b" } },
            { { 12, "result" }, { 13, "x" } }, { { 13, "result" }, { 15, "value" } },
            { { 3, "value" }, { 14, "base" } }, { { 4, "value" }, { 14, "detail" } }, { { 6, "value" }, { 14, "strength" } },
            { { 14, "normal" }, { 16, "value" } }
        };
        return doc;
    }

    MaterialFunctionDocument BuildMF_ParallaxOcclusion() {
        using T = MaterialValueType;
        MaterialFunctionDocument doc{};
        doc.Identity = 360208ull;
        doc.Name = "MF_ParallaxOcclusion";
        doc.Category = "Coordinates";
        doc.Inputs = {
            { "uv", T::Float2, MakeVal(T::Float2, { 0.0f, 0.0f }) },
            { "height", T::Float, MakeVal(T::Float, { 0.5f }) },
            { "viewDirTS", T::Float3, MakeVal(T::Float3, { 0.0f, 0.0f, 1.0f }) },
            { "heightScale", T::Float, MakeVal(T::Float, { 0.04f }) },
            { "referencePlane", T::Float, MakeVal(T::Float, { 0.5f }) }
        };
        doc.Outputs = { { "offsetUV", T::Float2 }, { "parallaxDepth", T::Float } };

        doc.Nodes.push_back(MakeFuncInputNode(1, "uv", T::Float2, MakeVal(T::Float2, { 0.0f, 0.0f })));
        doc.Nodes.push_back(MakeFuncInputNode(2, "height", T::Float, MakeVal(T::Float, { 0.5f })));
        doc.Nodes.push_back(MakeFuncInputNode(3, "viewDirTS", T::Float3, MakeVal(T::Float3, { 0.0f, 0.0f, 1.0f })));
        doc.Nodes.push_back(MakeFuncInputNode(4, "heightScale", T::Float, MakeVal(T::Float, { 0.04f })));
        doc.Nodes.push_back(MakeFuncInputNode(5, "referencePlane", T::Float, MakeVal(T::Float, { 0.5f })));

        doc.Nodes.push_back(MakeFnBuiltin(6, "Split", { T::Float3 }));
        doc.Nodes.push_back(MakeFnBuiltin(7, "Combine", { T::Float, T::Float, T::Float, T::Float }));
        doc.Nodes.push_back(MakeFnBuiltin(8, "Abs", { T::Float }));
        doc.Nodes.push_back(MakeFnConst(9, T::Float, { 0.15f }));
        doc.Nodes.push_back(MakeFnBuiltin(10, "Max", { T::Float, T::Float }));
        doc.Nodes.push_back(MakeFnBuiltin(11, "Subtract", { T::Float, T::Float }));
        doc.Nodes.push_back(MakeFnBuiltin(12, "Multiply", { T::Float, T::Float }));
        doc.Nodes.push_back(MakeFnBuiltin(13, "Divide", { T::Float, T::Float }));
        doc.Nodes.push_back(MakeFnBuiltin(14, "Multiply", { T::Float2, T::Float }));
        doc.Nodes.push_back(MakeFnBuiltin(15, "Add", { T::Float2, T::Float2 }));
        doc.Nodes.push_back(MakeFnBuiltin(16, "Saturate", { T::Float }));

        doc.Nodes.push_back(MakeFuncOutputNode(17, "offsetUV", T::Float2, MakeVal(T::Float2, { 0.0f, 0.0f })));
        doc.Nodes.push_back(MakeFuncOutputNode(18, "parallaxDepth", T::Float, MakeVal(T::Float, { 0.5f })));

        doc.Connections = {
            { { 3, "value" }, { 6, "in" } },
            { { 6, "r" }, { 7, "r" } }, { { 6, "g" }, { 7, "g" } },
            { { 6, "b" }, { 8, "x" } },
            { { 8, "result" }, { 10, "a" } }, { { 9, "value" }, { 10, "b" } },
            { { 5, "value" }, { 11, "a" } }, { { 2, "value" }, { 11, "b" } },
            { { 11, "result" }, { 12, "a" } }, { { 4, "value" }, { 12, "b" } },
            { { 12, "result" }, { 13, "a" } }, { { 10, "result" }, { 13, "b" } },
            { { 7, "rg" }, { 14, "a" } }, { { 13, "result" }, { 14, "b" } },
            { { 1, "value" }, { 15, "a" } }, { { 14, "result" }, { 15, "b" } },
            { { 2, "value" }, { 16, "x" } },
            { { 15, "result" }, { 17, "value" } }, { { 16, "result" }, { 18, "value" } }
        };
        return doc;
    }

    MaterialFunctionDocument BuildMF_EyeRefraction() {
        using T = MaterialValueType;
        MaterialFunctionDocument doc{};
        doc.Identity = 360209ull;
        doc.Name = "MF_EyeRefraction";
        doc.Category = "Character";
        doc.Inputs = {
            { "uv", T::Float2, MakeVal(T::Float2, { 0.5f, 0.5f }) },
            { "viewDirWS", T::Float3, MakeVal(T::Float3, { 0.0f, 0.0f, 1.0f }) },
            { "worldNormal", T::Float3, MakeVal(T::Float3, { 0.0f, 0.0f, 1.0f }) },
            { "worldTangent", T::Float3, MakeVal(T::Float3, { 1.0f, 0.0f, 0.0f }) },
            { "tangentSign", T::Float, MakeVal(T::Float, { 1.0f }) },
            { "irisCenterUV", T::Float2, MakeVal(T::Float2, { 0.5f, 0.5f }) },
            { "irisRadius", T::Float, MakeVal(T::Float, { 0.28f }) },
            { "ior", T::Float, MakeVal(T::Float, { 1.336f }) },
            { "irisDepth", T::Float, MakeVal(T::Float, { 0.18f }) },
            { "limbusDarkening", T::Float, MakeVal(T::Float, { 0.45f }) },
            { "irisConcavity", T::Float, MakeVal(T::Float, { 0.35f }) }
        };
        doc.Outputs = {
            { "refractedUV", T::Float2 },
            { "irisMask", T::Float },
            { "limbusFactor", T::Float },
            { "irisDistance", T::Float },
            { "irisNormalTS", T::Float3 }
        };

        doc.Nodes.push_back(MakeFuncInputNode(1, "uv", T::Float2, MakeVal(T::Float2, { 0.5f, 0.5f })));
        doc.Nodes.push_back(MakeFuncInputNode(2, "viewDirWS", T::Float3, MakeVal(T::Float3, { 0.0f, 0.0f, 1.0f })));
        doc.Nodes.push_back(MakeFuncInputNode(3, "worldNormal", T::Float3, MakeVal(T::Float3, { 0.0f, 0.0f, 1.0f })));
        doc.Nodes.push_back(MakeFuncInputNode(4, "worldTangent", T::Float3, MakeVal(T::Float3, { 1.0f, 0.0f, 0.0f })));
        doc.Nodes.push_back(MakeFuncInputNode(5, "tangentSign", T::Float, MakeVal(T::Float, { 1.0f })));
        doc.Nodes.push_back(MakeFuncInputNode(6, "irisCenterUV", T::Float2, MakeVal(T::Float2, { 0.5f, 0.5f })));
        doc.Nodes.push_back(MakeFuncInputNode(7, "irisRadius", T::Float, MakeVal(T::Float, { 0.28f })));
        doc.Nodes.push_back(MakeFuncInputNode(8, "ior", T::Float, MakeVal(T::Float, { 1.336f })));
        doc.Nodes.push_back(MakeFuncInputNode(9, "irisDepth", T::Float, MakeVal(T::Float, { 0.18f })));
        doc.Nodes.push_back(MakeFuncInputNode(10, "limbusDarkening", T::Float, MakeVal(T::Float, { 0.45f })));
        doc.Nodes.push_back(MakeFuncInputNode(11, "irisConcavity", T::Float, MakeVal(T::Float, { 0.35f })));

        // Radial coordinates
        doc.Nodes.push_back(MakeFnBuiltin(12, "Subtract", { T::Float2, T::Float2 }));
        doc.Nodes.push_back(MakeFnBuiltin(13, "Length", { T::Float2 }));
        doc.Nodes.push_back(MakeFnConst(14, T::Float, { 0.001f }));
        doc.Nodes.push_back(MakeFnBuiltin(15, "Max", { T::Float, T::Float }));
        doc.Nodes.push_back(MakeFnBuiltin(16, "Divide", { T::Float, T::Float }));
        doc.Nodes.push_back(MakeFnBuiltin(17, "Saturate", { T::Float }));

        // Iris mask
        doc.Nodes.push_back(MakeFnConst(18, T::Float, { 0.92f }));
        doc.Nodes.push_back(MakeFnConst(19, T::Float, { 1.0f }));
        doc.Nodes.push_back(MakeFnBuiltin(20, "Smoothstep", { T::Float, T::Float, T::Float }));
        doc.Nodes.push_back(MakeFnBuiltin(21, "OneMinus", { T::Float }));

        // Cornea dome height -> irisDistance
        doc.Nodes.push_back(MakeFnBuiltin(22, "Multiply", { T::Float, T::Float }));
        doc.Nodes.push_back(MakeFnBuiltin(23, "OneMinus", { T::Float }));
        doc.Nodes.push_back(MakeFnConst(24, T::Float, { 0.0f }));
        doc.Nodes.push_back(MakeFnBuiltin(25, "Max", { T::Float, T::Float }));
        doc.Nodes.push_back(MakeFnBuiltin(26, "Sqrt", { T::Float }));
        doc.Nodes.push_back(MakeFnBuiltin(27, "Multiply", { T::Float, T::Float }));
        doc.Nodes.push_back(MakeFnBuiltin(28, "Multiply", { T::Float, T::Float }));

        // Orthonormal TBN + view vector in TS
        doc.Nodes.push_back(MakeFnBuiltin(29, "Normalize", { T::Float3 }));
        doc.Nodes.push_back(MakeFnBuiltin(30, "Normalize", { T::Float3 }));
        doc.Nodes.push_back(MakeFnBuiltin(31, "Normalize", { T::Float3 }));
        doc.Nodes.push_back(MakeFnBuiltin(32, "Cross", { T::Float3, T::Float3 }));
        doc.Nodes.push_back(MakeFnBuiltin(33, "Multiply", { T::Float3, T::Float }));
        doc.Nodes.push_back(MakeFnBuiltin(34, "Dot", { T::Float3, T::Float3 }));
        doc.Nodes.push_back(MakeFnBuiltin(35, "Dot", { T::Float3, T::Float3 }));
        doc.Nodes.push_back(MakeFnBuiltin(36, "Dot", { T::Float3, T::Float3 }));
        doc.Nodes.push_back(MakeFnConst(37, T::Float, { 0.05f }));
        doc.Nodes.push_back(MakeFnBuiltin(38, "Clamp", { T::Float, T::Float, T::Float }));

        // Snell cornea refraction & iris parallax offset
        doc.Nodes.push_back(MakeFnBuiltin(39, "Max", { T::Float, T::Float }));
        doc.Nodes.push_back(MakeFnBuiltin(40, "Divide", { T::Float, T::Float }));
        doc.Nodes.push_back(MakeFnBuiltin(41, "Multiply", { T::Float, T::Float }));
        doc.Nodes.push_back(MakeFnBuiltin(42, "Multiply", { T::Float, T::Float }));
        doc.Nodes.push_back(MakeFnBuiltin(43, "OneMinus", { T::Float }));
        doc.Nodes.push_back(MakeFnBuiltin(44, "Multiply", { T::Float, T::Float }));
        doc.Nodes.push_back(MakeFnConst(45, T::Float, { 0.96f }));
        doc.Nodes.push_back(MakeFnBuiltin(46, "Min", { T::Float, T::Float }));
        doc.Nodes.push_back(MakeFnBuiltin(47, "OneMinus", { T::Float }));
        doc.Nodes.push_back(MakeFnBuiltin(48, "Sqrt", { T::Float }));
        doc.Nodes.push_back(MakeFnBuiltin(49, "Multiply", { T::Float, T::Float }));
        doc.Nodes.push_back(MakeFnBuiltin(50, "Divide", { T::Float, T::Float }));
        doc.Nodes.push_back(MakeFnBuiltin(51, "Combine", { T::Float, T::Float, T::Float, T::Float }));
        doc.Nodes.push_back(MakeFnBuiltin(52, "Multiply", { T::Float2, T::Float }));
        doc.Nodes.push_back(MakeFnBuiltin(53, "Subtract", { T::Float2, T::Float2 }));

        // Limbus darkening
        doc.Nodes.push_back(MakeFnConst(54, T::Float, { 0.68f }));
        doc.Nodes.push_back(MakeFnConst(55, T::Float, { 0.98f }));
        doc.Nodes.push_back(MakeFnBuiltin(56, "Smoothstep", { T::Float, T::Float, T::Float }));
        doc.Nodes.push_back(MakeFnBuiltin(57, "Multiply", { T::Float, T::Float }));
        doc.Nodes.push_back(MakeFnBuiltin(58, "Saturate", { T::Float }));
        doc.Nodes.push_back(MakeFnBuiltin(59, "Multiply", { T::Float, T::Float }));
        doc.Nodes.push_back(MakeFnBuiltin(60, "OneMinus", { T::Float }));

        // Concave iris normal TS
        doc.Nodes.push_back(MakeFnBuiltin(61, "Multiply", { T::Float, T::Float }));
        doc.Nodes.push_back(MakeFnConst(62, T::Float, { -1.0f }));
        doc.Nodes.push_back(MakeFnBuiltin(63, "Multiply", { T::Float, T::Float }));
        doc.Nodes.push_back(MakeFnBuiltin(64, "Divide", { T::Float2, T::Float }));
        doc.Nodes.push_back(MakeFnBuiltin(65, "Multiply", { T::Float2, T::Float }));
        doc.Nodes.push_back(MakeFnBuiltin(66, "Split", { T::Float2 }));
        doc.Nodes.push_back(MakeFnBuiltin(67, "Combine", { T::Float, T::Float, T::Float, T::Float }));
        doc.Nodes.push_back(MakeFnBuiltin(68, "Normalize", { T::Float3 }));

        doc.Nodes.push_back(MakeFuncOutputNode(69, "refractedUV", T::Float2, MakeVal(T::Float2, { 0.5f, 0.5f })));
        doc.Nodes.push_back(MakeFuncOutputNode(70, "irisMask", T::Float, MakeVal(T::Float, { 0.0f })));
        doc.Nodes.push_back(MakeFuncOutputNode(71, "limbusFactor", T::Float, MakeVal(T::Float, { 1.0f })));
        doc.Nodes.push_back(MakeFuncOutputNode(72, "irisDistance", T::Float, MakeVal(T::Float, { 0.0f })));
        doc.Nodes.push_back(MakeFuncOutputNode(73, "irisNormalTS", T::Float3, MakeVal(T::Float3, { 0.0f, 0.0f, 1.0f })));

        doc.Connections = {
            // Radial coordinates
            { { 1, "value" }, { 12, "a" } }, { { 6, "value" }, { 12, "b" } },
            { { 12, "result" }, { 13, "x" } },
            { { 7, "value" }, { 15, "a" } }, { { 14, "value" }, { 15, "b" } },
            { { 13, "result" }, { 16, "a" } }, { { 15, "result" }, { 16, "b" } },
            { { 16, "result" }, { 17, "x" } },
            // Iris mask
            { { 18, "value" }, { 20, "min" } }, { { 19, "value" }, { 20, "max" } }, { { 16, "result" }, { 20, "x" } },
            { { 20, "result" }, { 21, "x" } },
            // Cornea dome height
            { { 17, "result" }, { 22, "a" } }, { { 17, "result" }, { 22, "b" } },
            { { 22, "result" }, { 23, "x" } },
            { { 23, "result" }, { 25, "a" } }, { { 24, "value" }, { 25, "b" } },
            { { 25, "result" }, { 26, "x" } },
            { { 26, "result" }, { 27, "a" } }, { { 9, "value" }, { 27, "b" } },
            { { 27, "result" }, { 28, "a" } }, { { 21, "result" }, { 28, "b" } },
            // TBN & tangent view
            { { 3, "value" }, { 29, "x" } },
            { { 4, "value" }, { 30, "x" } },
            { { 2, "value" }, { 31, "x" } },
            { { 29, "result" }, { 32, "a" } }, { { 30, "result" }, { 32, "b" } },
            { { 32, "result" }, { 33, "a" } }, { { 5, "value" }, { 33, "b" } },
            { { 31, "result" }, { 34, "a" } }, { { 30, "result" }, { 34, "b" } },
            { { 31, "result" }, { 35, "a" } }, { { 33, "result" }, { 35, "b" } },
            { { 31, "result" }, { 36, "a" } }, { { 29, "result" }, { 36, "b" } },
            { { 36, "result" }, { 38, "x" } }, { { 37, "value" }, { 38, "min" } }, { { 19, "value" }, { 38, "max" } },
            // Snell refraction
            { { 8, "value" }, { 39, "a" } }, { { 19, "value" }, { 39, "b" } },
            { { 19, "value" }, { 40, "a" } }, { { 39, "result" }, { 40, "b" } },
            { { 40, "result" }, { 41, "a" } }, { { 40, "result" }, { 41, "b" } },
            { { 38, "result" }, { 42, "a" } }, { { 38, "result" }, { 42, "b" } },
            { { 42, "result" }, { 43, "x" } },
            { { 41, "result" }, { 44, "a" } }, { { 43, "result" }, { 44, "b" } },
            { { 44, "result" }, { 46, "a" } }, { { 45, "value" }, { 46, "b" } },
            { { 46, "result" }, { 47, "x" } },
            { { 47, "result" }, { 48, "x" } },
            { { 40, "result" }, { 49, "a" } }, { { 28, "result" }, { 49, "b" } },
            { { 49, "result" }, { 50, "a" } }, { { 48, "result" }, { 50, "b" } },
            { { 34, "result" }, { 51, "r" } }, { { 35, "result" }, { 51, "g" } },
            { { 51, "rg" }, { 52, "a" } }, { { 50, "result" }, { 52, "b" } },
            { { 1, "value" }, { 53, "a" } }, { { 52, "result" }, { 53, "b" } },
            // Limbus darkening
            { { 54, "value" }, { 56, "min" } }, { { 55, "value" }, { 56, "max" } }, { { 17, "result" }, { 56, "x" } },
            { { 56, "result" }, { 57, "a" } }, { { 21, "result" }, { 57, "b" } },
            { { 10, "value" }, { 58, "x" } },
            { { 58, "result" }, { 59, "a" } }, { { 57, "result" }, { 59, "b" } },
            { { 59, "result" }, { 60, "x" } },
            // Concave iris normal
            { { 11, "value" }, { 61, "a" } }, { { 21, "result" }, { 61, "b" } },
            { { 61, "result" }, { 63, "a" } }, { { 62, "value" }, { 63, "b" } },
            { { 12, "result" }, { 64, "a" } }, { { 15, "result" }, { 64, "b" } },
            { { 64, "result" }, { 65, "a" } }, { { 63, "result" }, { 65, "b" } },
            { { 65, "result" }, { 66, "in" } },
            { { 66, "r" }, { 67, "r" } }, { { 66, "g" }, { 67, "g" } }, { { 19, "value" }, { 67, "b" } },
            { { 67, "rgb" }, { 68, "x" } },
            // Outputs
            { { 53, "result" }, { 69, "value" } },
            { { 21, "result" }, { 70, "value" } },
            { { 60, "result" }, { 71, "value" } },
            { { 28, "result" }, { 72, "value" } },
            { { 68, "result" }, { 73, "value" } }
        };
        return doc;
    }

    const std::unordered_map<std::string, MaterialFunctionDocument>& BuiltinFunctionMap() {
        static const std::unordered_map<std::string, MaterialFunctionDocument> map = [] {
            std::unordered_map<std::string, MaterialFunctionDocument> m;
            m.emplace("builtin://functions/MF_Triplanar", BuildMF_Triplanar());
            m.emplace("builtin://functions/MF_DetailNormal", BuildMF_DetailNormal());
            m.emplace("builtin://functions/MF_WetnessPuddle", BuildMF_WetnessPuddle());
            m.emplace("builtin://functions/MF_WeatherSnow", BuildMF_WeatherSnow());
            m.emplace("builtin://functions/MF_WorldAlignedTexture", BuildMF_WorldAlignedTexture());
            m.emplace("builtin://functions/MF_MacroVariation", BuildMF_MacroVariation());
            m.emplace("builtin://functions/MF_DetailTexturing", BuildMF_DetailTexturing());
            m.emplace("builtin://functions/MF_ParallaxOcclusion", BuildMF_ParallaxOcclusion());
            return m;
        }();
        return map;
    }

    const std::unordered_map<std::string, MaterialFunctionDocument>& ExtendedBuiltinFunctionMap() {
        static const std::unordered_map<std::string, MaterialFunctionDocument> map = [] {
            std::unordered_map<std::string, MaterialFunctionDocument> m;
            m.emplace(MaterialFunctionRegistry::kEyeRefraction, BuildMF_EyeRefraction());
            return m;
        }();
        return map;
    }

    bool ExpandRecursive(
        std::vector<MaterialGraphParameter>& targetParameters,
        std::vector<MaterialGraphNode>& targetNodes,
        std::vector<MaterialGraphConnection>& targetConnections,
        uint64_t& nextNodeID,
        std::vector<std::string>& callStack,
        std::set<std::string>& referencedSet,
        const MaterialFunctionLookupFn& lookup,
        MaterialGraphDiagnostic* outError) {

        for (;;) {
            auto callIt = std::find_if(targetNodes.begin(), targetNodes.end(),
                [](const MaterialGraphNode& n) { return n.Type == "MaterialFunctionCall"; });
            if (callIt == targetNodes.end()) {
                return true;
            }

            const MaterialGraphNode callNode = *callIt;
            std::string funcPath;
            for (const auto& prop : callNode.Properties) {
                if (prop.Name == "functionPath") {
                    if (const auto* s = std::get_if<std::string>(&prop.Value)) {
                        funcPath = NormalizePath(*s);
                    }
                    break;
                }
            }
            if (funcPath.empty()) {
                return SetFuncDiag(outError, "MG_FUNCTION_MISSING",
                                   "MaterialFunctionCall missing 'functionPath' property", callNode.ID, "functionPath");
            }

            const size_t callDepth = callStack.size() + 1u;
            if (callDepth > MaterialGraphFunctionInliner::MaxCallDepth) {
                return SetFuncDiag(outError, "MG_FUNCTION_DEPTH_EXCEEDED",
                                   "MaterialFunction call depth exceeded maximum (" +
                                       std::to_string(MaterialGraphFunctionInliner::MaxCallDepth) + ")",
                                   callNode.ID, "functionPath");
            }
            if (std::find(callStack.begin(), callStack.end(), funcPath) != callStack.end()) {
                return SetFuncDiag(outError, "MG_FUNCTION_CYCLE",
                                   "Cyclic MaterialFunction reference detected at '" + funcPath + "'",
                                   callNode.ID, "functionPath");
            }

            MaterialFunctionDocument funcDoc;
            MaterialGraphDiagnostic loadDiag{};
            if (!lookup(funcPath, funcDoc, &loadDiag)) {
                return SetFuncDiag(outError,
                                   loadDiag.Code.empty() ? "MG_FUNCTION_MISSING" : loadDiag.Code,
                                   loadDiag.Message.empty() ? ("Cannot load MaterialFunction: " + funcPath) : loadDiag.Message,
                                   callNode.ID, "functionPath");
            }

            referencedSet.insert(funcPath);
            callStack.push_back(funcPath);

            // Recursively expand nested MaterialFunctionCall nodes inside funcDoc before wiring
            MaterialGraphDocument innerAsDoc{};
            innerAsDoc.Identity = funcDoc.Identity ? funcDoc.Identity : 1ull;
            innerAsDoc.Name = funcDoc.Name;
            innerAsDoc.Parameters = funcDoc.Parameters;
            innerAsDoc.Nodes = funcDoc.Nodes;
            innerAsDoc.Connections = funcDoc.Connections;

            uint64_t innerMaxID = 1u;
            for (const auto& n : innerAsDoc.Nodes) innerMaxID = std::max(innerMaxID, n.ID);
            uint64_t innerNext = innerMaxID + 1u;
            if (!ExpandRecursive(innerAsDoc.Parameters, innerAsDoc.Nodes, innerAsDoc.Connections,
                                 innerNext, callStack, referencedSet, lookup, outError)) {
                callStack.pop_back();
                return false;
            }
            callStack.pop_back();

            // Merge function parameters without clobbering parent defaults
            for (const auto& fp : innerAsDoc.Parameters) {
                const bool exists = std::any_of(targetParameters.begin(), targetParameters.end(),
                    [&](const MaterialGraphParameter& p) { return p.Name == fp.Name; });
                if (!exists) {
                    targetParameters.push_back(fp);
                }
            }

            // Collect incoming connections to callNode and remove them from targetConnections
            std::unordered_map<std::string, MaterialGraphEndpoint> incomingToCall;
            targetConnections.erase(std::remove_if(targetConnections.begin(), targetConnections.end(),
                [&](const MaterialGraphConnection& c) {
                    if (c.To.NodeID == callNode.ID) {
                        incomingToCall[c.To.Pin] = c.From;
                        return true;
                    }
                    return false;
                }), targetConnections.end());

            // Map every node in innerAsDoc: FunctionInput -> bypass/constant, FunctionOutput -> bypass, others -> fresh IDs
            std::unordered_map<uint64_t, uint64_t> idRemap;
            std::unordered_map<uint64_t, MaterialGraphEndpoint> inputSubstitution;
            std::unordered_map<std::string, uint64_t> funcOutputNodeByName;

            // Index inner incoming connections
            std::unordered_map<uint64_t, std::vector<const MaterialGraphConnection*>> innerIncoming;
            for (const auto& c : innerAsDoc.Connections) {
                innerIncoming[c.To.NodeID].push_back(&c);
            }

            for (const auto& n : innerAsDoc.Nodes) {
                if (n.Type == "FunctionInput") {
                    std::string inName;
                    MaterialValue defVal{};
                    for (const auto& p : n.Properties) {
                        if (p.Name == "name") {
                            if (const auto* s = std::get_if<std::string>(&p.Value)) inName = *s;
                        } else if (p.Name == "defaultValue") {
                            if (const auto* v = std::get_if<MaterialValue>(&p.Value)) defVal = *v;
                        }
                    }
                    MaterialValueType inType = n.Outputs.empty() ? MaterialValueType::Float : n.Outputs.front().Type;
                    if (inType == MaterialValueType::MaterialAttributes) {
                        if (auto inIt = incomingToCall.find(inName); inIt != incomingToCall.end()) {
                            inputSubstitution[n.ID] = inIt->second;
                        } else {
                            MaterialGraphNode attrNode{};
                            attrNode.ID = nextNodeID++;
                            attrNode.Type = "MakeMaterialAttributes";
                            if (const auto* def = MaterialNodeRegistry::Builtins().Find("MakeMaterialAttributes");
                                def && !def->Signatures.empty()) {
                                for (const auto& pdef : def->Signatures.front().Inputs) {
                                    attrNode.Inputs.push_back({ pdef.Name, pdef.Type.value_or(MaterialValueType::Float), pdef.Default, {} });
                                }
                            }
                            attrNode.Outputs.push_back({ "attributes", MaterialValueType::MaterialAttributes, {} });
                            targetNodes.push_back(std::move(attrNode));
                            inputSubstitution[n.ID] = { targetNodes.back().ID, "attributes" };
                        }
                        continue;
                    }
                    if (IsMaterialTextureObjectType(inType)) {
                        if (auto inIt = incomingToCall.find(inName); inIt != incomingToCall.end()) {
                            inputSubstitution[n.ID] = inIt->second;
                        } else {
                            std::string defaultTexPath;
                            for (const auto& p : n.Properties) {
                                if (p.Name == "texturePath") {
                                    if (const auto* s = std::get_if<std::string>(&p.Value)) defaultTexPath = *s;
                                }
                            }
                            if (defaultTexPath.empty()) {
                                return SetFuncDiag(outError, "MG_TEXTURE_OBJECT_UNRESOLVED",
                                                   "FunctionInput texture object '" + inName + "' is unconnected and has no default texturePath",
                                                   callNode.ID, inName);
                            }
                            MaterialGraphNode texObj{};
                            texObj.ID = nextNodeID++;
                            texObj.Type = "TextureObject";
                            texObj.Properties.push_back({ "texturePath", defaultTexPath, {} });
                            texObj.Properties.push_back({ "textureType", TypeToString(inType), {} });
                            texObj.Outputs.push_back({ "texture", inType, {} });
                            targetNodes.push_back(std::move(texObj));
                            inputSubstitution[n.ID] = { targetNodes.back().ID, "texture" };
                        }
                        continue;
                    }
                    if (defVal.Components.empty()) {
                        defVal = MaterialValue{ inType, std::vector<float>(ValueWidth(inType), 0.0f) };
                    }
                    if (auto inIt = incomingToCall.find(inName); inIt != incomingToCall.end()) {
                        inputSubstitution[n.ID] = inIt->second;
                    } else {
                        // Look for matching input default on callNode
                        MaterialValue resolvedDef = defVal;
                        for (const auto& ci : callNode.Inputs) {
                            if (ci.Name == inName && ci.Default.has_value()) {
                                resolvedDef = *ci.Default;
                                break;
                            }
                        }
                        MaterialGraphNode constNode{};
                        constNode.ID = nextNodeID++;
                        constNode.Type = "Constant";
                        constNode.Properties.push_back({ "value", resolvedDef, {} });
                        constNode.Outputs.push_back({ "value", resolvedDef.Type, {} });
                        targetNodes.push_back(constNode);
                        inputSubstitution[n.ID] = { constNode.ID, "value" };
                    }
                } else if (n.Type == "FunctionOutput") {
                    std::string outName;
                    for (const auto& p : n.Properties) {
                        if (p.Name == "name") {
                            if (const auto* s = std::get_if<std::string>(&p.Value)) outName = *s;
                        }
                    }
                    funcOutputNodeByName[outName] = n.ID;
                } else {
                    MaterialGraphNode cloned = n;
                    const uint64_t newID = nextNodeID++;
                    idRemap[n.ID] = newID;
                    cloned.ID = newID;
                    targetNodes.push_back(std::move(cloned));
                }
            }

            // Rewire inner connections excluding edges feeding FunctionOutput nodes (handled next)
            for (const auto& c : innerAsDoc.Connections) {
                if (std::any_of(innerAsDoc.Nodes.begin(), innerAsDoc.Nodes.end(),
                        [&](const MaterialGraphNode& fn) { return fn.ID == c.To.NodeID && fn.Type == "FunctionOutput"; })) {
                    continue;
                }
                auto toIt = idRemap.find(c.To.NodeID);
                if (toIt == idRemap.end()) continue;

                MaterialGraphEndpoint fromEp = c.From;
                if (auto subIt = inputSubstitution.find(c.From.NodeID); subIt != inputSubstitution.end()) {
                    fromEp = subIt->second;
                } else if (auto remapFrom = idRemap.find(c.From.NodeID); remapFrom != idRemap.end()) {
                    fromEp.NodeID = remapFrom->second;
                } else {
                    continue;
                }
                targetConnections.push_back({ fromEp, { toIt->second, c.To.Pin }, callNode.Source });
            }

            // Determine final producer endpoint for each FunctionOutput
            std::unordered_map<std::string, MaterialGraphEndpoint> resolvedOutputs;
            for (const auto& [outName, outNodeID] : funcOutputNodeByName) {
                bool connected = false;
                for (const auto& c : innerAsDoc.Connections) {
                    if (c.To.NodeID == outNodeID && c.To.Pin == "value") {
                        MaterialGraphEndpoint ep = c.From;
                        if (auto subIt = inputSubstitution.find(c.From.NodeID); subIt != inputSubstitution.end()) {
                            ep = subIt->second;
                        } else if (auto remapIt = idRemap.find(c.From.NodeID); remapIt != idRemap.end()) {
                            ep.NodeID = remapIt->second;
                        }
                        resolvedOutputs[outName] = ep;
                        connected = true;
                        break;
                    }
                }
                if (!connected) {
                    // Fallback Constant from FunctionOutput input pin default
                    MaterialValue defOut = MakeVal(MaterialValueType::Float, { 0.0f });
                    for (const auto& fn : innerAsDoc.Nodes) {
                        if (fn.ID == outNodeID && !fn.Inputs.empty() && fn.Inputs.front().Default.has_value()) {
                            defOut = *fn.Inputs.front().Default;
                            break;
                        }
                    }
                    MaterialGraphNode constNode{};
                    constNode.ID = nextNodeID++;
                    constNode.Type = "Constant";
                    constNode.Properties.push_back({ "value", defOut, {} });
                    constNode.Outputs.push_back({ "value", defOut.Type, {} });
                    targetNodes.push_back(constNode);
                    resolvedOutputs[outName] = { constNode.ID, "value" };
                }
            }

            // Rewire any downstream consumers of callNode in targetConnections
            for (auto& c : targetConnections) {
                if (c.From.NodeID == callNode.ID) {
                    auto outEpIt = resolvedOutputs.find(c.From.Pin);
                    if (outEpIt == resolvedOutputs.end()) {
                        return SetFuncDiag(outError, "MG_ENDPOINT",
                                           "MaterialFunction '" + funcPath + "' missing output pin '" + c.From.Pin + "'",
                                           callNode.ID, c.From.Pin);
                    }
                    c.From = outEpIt->second;
                }
            }

            // Erase the expanded MaterialFunctionCall node
            targetNodes.erase(std::remove_if(targetNodes.begin(), targetNodes.end(),
                [&](const MaterialGraphNode& n) { return n.ID == callNode.ID; }), targetNodes.end());
        }
    }

} // namespace

    MaterialFunctionDocument MaterialFunctionCodec::Create(std::string name, std::string category) {
        MaterialFunctionDocument doc;
        doc.Identity = static_cast<uint64_t>(UUID());
        doc.Name = name.empty() ? std::string("NewMaterialFunction") : std::move(name);
        doc.Category = category.empty() ? std::string("Custom") : std::move(category);
        return doc;
    }

    std::string MaterialFunctionCodec::Serialize(const MaterialFunctionDocument& doc) {
        AssetDocument asset{ AssetKind::MaterialFunction, std::make_shared<AssetBlock>() };
        auto& root = *asset.Root;
        root.Type = "MaterialFunction";
        root.SetString("name", doc.Name.empty() ? "NewMaterialFunction" : doc.Name);
        root.SetString("category", doc.Category.empty() ? "Custom" : doc.Category);

        auto addChild = [](AssetBlock& parent, std::string type) {
            auto b = std::make_shared<AssetBlock>();
            b->Type = std::move(type);
            parent.Children.push_back(b);
            return b;
        };

        auto ins = addChild(root, "Inputs");
        for (const auto& inDef : doc.Inputs) {
            auto b = addChild(*ins, "Input");
            b->SetString("name", inDef.Name);
            b->SetString("type", TypeToString(inDef.Type));
            if (inDef.Default) b->Properties.push_back({ "default", FormatVal(*inDef.Default) });
        }

        auto outs = addChild(root, "Outputs");
        for (const auto& outDef : doc.Outputs) {
            auto b = addChild(*outs, "Output");
            b->SetString("name", outDef.Name);
            b->SetString("type", TypeToString(outDef.Type));
        }

        auto params = addChild(root, "Parameters");
        for (const auto& p : doc.Parameters) {
            auto b = addChild(*params, "Parameter");
            b->SetString("name", p.Name);
            b->SetString("type", TypeToString(p.Default.Type));
            b->Properties.push_back({ "default", FormatVal(p.Default) });
        }

        auto graph = addChild(root, "Graph");
        for (const auto& node : doc.Nodes) {
            auto b = addChild(*graph, "Node");
            b->Properties.push_back({ "id", std::to_string(node.ID) });
            b->SetString("type", node.Type);
            b->Properties.push_back({ "editorPos", FormatVal(MakeVal(MaterialValueType::Float2, { node.EditorPosition[0], node.EditorPosition[1] })) });
            for (const auto& attr : node.Attributes) b->Properties.push_back({ attr.Name, FormatPropVal(attr.Value) });
            if (!node.Properties.empty()) {
                auto pb = addChild(*b, "properties");
                for (const auto& prop : node.Properties) pb->Properties.push_back({ prop.Name, FormatPropVal(prop.Value) });
            }
            if (!node.Inputs.empty()) {
                auto ib = addChild(*b, "inputs");
                for (const auto& pin : node.Inputs) {
                    auto pb = addChild(*ib, "Pin");
                    pb->SetString("name", pin.Name);
                    pb->SetString("type", TypeToString(pin.Type));
                    if (pin.Default) pb->Properties.push_back({ "default", FormatVal(*pin.Default) });
                }
            }
            if (!node.Outputs.empty()) {
                auto ob = addChild(*b, "outputs");
                for (const auto& pin : node.Outputs) {
                    auto pb = addChild(*ob, "Pin");
                    pb->SetString("name", pin.Name);
                    pb->SetString("type", TypeToString(pin.Type));
                }
            }
        }
        auto conns = addChild(*graph, "Connections");
        for (const auto& c : doc.Connections) {
            auto b = addChild(*conns, "Connection");
            b->SetString("from", std::to_string(c.From.NodeID) + "." + c.From.Pin);
            b->SetString("to", std::to_string(c.To.NodeID) + "." + c.To.Pin);
        }

        std::string prefix;
        if (doc.Identity != 0) {
            prefix = "# KiteFileIdentity: 1 " + std::to_string(doc.Identity) + "\n\n";
        }
        return prefix + AssetDSL::SerializeDocument(asset);
    }

    bool MaterialFunctionCodec::Parse(std::string_view source,
                                      MaterialFunctionDocument& outDoc,
                                      MaterialGraphDiagnostic* outError) {
        if (outError) *outError = {};
        uint64_t identity = 0;
        FileSystem::ParseFileIdentity(source, identity);

        AssetDocument doc;
        std::string parseErr;
        if (!AssetDSL::ParseSource(source, doc, &parseErr) || !doc.Root) {
            return SetFuncDiag(outError, "MG_FUNCTION_PARSE",
                               parseErr.empty() ? "Failed parsing MaterialFunction DSL" : parseErr);
        }
        if (doc.Kind != AssetKind::MaterialFunction && doc.Root->Type != "MaterialFunction") {
            return SetFuncDiag(outError, "MG_FUNCTION_PARSE",
                               "Expected AssetKind::MaterialFunction, found '" + doc.Root->Type + "'");
        }

        MaterialFunctionDocument parsed;
        parsed.Identity = identity;
        parsed.Name = doc.Root->GetString("name", "NewMaterialFunction");
        parsed.Category = doc.Root->GetString("category", "Custom");

        const auto& registry = MaterialNodeRegistry::Builtins();
        for (const auto& child : doc.Root->Children) {
            if (!child) continue;
            if (child->Type == "Inputs") {
                for (const auto& b : child->Children) {
                    if (!b || b->Type != "Input") continue;
                    MaterialFunctionInputDef def{};
                    def.Name = b->GetString("name", "");
                    if (!ParseTypeString(b->GetString("type", "Float"), def.Type)) {
                        return SetFuncDiag(outError, "MG_FUNCTION_PARSE", "Invalid input pin type on MaterialFunction");
                    }
                    if (const auto* dp = b->GetProperty("default")) {
                        MaterialValue dv{};
                        if (ParseValString(dp->RawValue, def.Type, dv)) def.Default = std::move(dv);
                    }
                    parsed.Inputs.push_back(std::move(def));
                }
            } else if (child->Type == "Outputs") {
                for (const auto& b : child->Children) {
                    if (!b || b->Type != "Output") continue;
                    MaterialFunctionOutputDef def{};
                    def.Name = b->GetString("name", "");
                    if (!ParseTypeString(b->GetString("type", "Float"), def.Type)) {
                        return SetFuncDiag(outError, "MG_FUNCTION_PARSE", "Invalid output pin type on MaterialFunction");
                    }
                    parsed.Outputs.push_back(std::move(def));
                }
            } else if (child->Type == "Parameters") {
                for (const auto& b : child->Children) {
                    if (!b || b->Type != "Parameter") continue;
                    MaterialValueType pt = MaterialValueType::Float;
                    if (!ParseTypeString(b->GetString("type", "Float"), pt)) {
                        return SetFuncDiag(outError, "MG_FUNCTION_PARSE", "Invalid parameter type in MaterialFunction");
                    }
                    MaterialValue pv{};
                    if (const auto* dp = b->GetProperty("default")) {
                        ParseValString(dp->RawValue, pt, pv);
                    }
                    parsed.Parameters.push_back({ b->GetString("name", ""), std::move(pv), b->Source });
                }
            } else if (child->Type == "Graph") {
                for (const auto& gb : child->Children) {
                    if (!gb) continue;
                    if (gb->Type == "Node") {
                        MaterialGraphNode node{};
                        node.ID = gb->GetUInt("id", 0ull);
                        node.Type = gb->GetString("type", "");
                        const auto* def = registry.Find(node.Type);
                        if (!def) {
                            return SetFuncDiag(outError, "MG_NODE", "Unregistered node type '" + node.Type + "'", node.ID);
                        }
                        if (const auto* ep = gb->GetProperty("editorPos")) {
                            MaterialValue ev{};
                            if (ParseValString(ep->RawValue, MaterialValueType::Float2, ev) && ev.Components.size() == 2u) {
                                node.EditorPosition = { ev.Components[0], ev.Components[1] };
                            }
                        }
                        for (const auto& prop : gb->Properties) {
                            if (prop.Key != "id" && prop.Key != "type" && prop.Key != "editorPos") {
                                node.Attributes.push_back({ prop.Key, ParseNodeProp(prop, def->Attributes), prop.Source });
                            }
                        }
                        for (const auto& nb : gb->Children) {
                            if (!nb) continue;
                            if (nb->Type == "properties") {
                                for (const auto& prop : nb->Properties) {
                                    node.Properties.push_back({ prop.Key, ParseNodeProp(prop, def->Properties), prop.Source });
                                }
                            } else if (nb->Type == "inputs" || nb->Type == "outputs") {
                                const bool isOut = (nb->Type == "outputs");
                                for (const auto& pb : nb->Children) {
                                    if (!pb || pb->Type != "Pin") continue;
                                    MaterialGraphPin pin{};
                                    pin.Name = pb->GetString("name", "");
                                    if (!ParseTypeString(pb->GetString("type", "Float"), pin.Type)) {
                                        return SetFuncDiag(outError, "MG_PIN", "Invalid pin type on MaterialFunction node", node.ID);
                                    }
                                    if (!isOut) {
                                        if (const auto* dp = pb->GetProperty("default")) {
                                            MaterialValue dv{};
                                            if (ParseValString(dp->RawValue, pin.Type, dv)) pin.Default = std::move(dv);
                                        }
                                    }
                                    if (isOut) node.Outputs.push_back(std::move(pin));
                                    else node.Inputs.push_back(std::move(pin));
                                }
                            }
                        }
                        parsed.Nodes.push_back(std::move(node));
                    } else if (gb->Type == "Connections") {
                        for (const auto& cb : gb->Children) {
                            if (!cb || cb->Type != "Connection") continue;
                            auto splitEp = [](const std::string& raw, MaterialGraphEndpoint& ep) -> bool {
                                const auto dot = raw.find('.');
                                if (dot == std::string::npos || dot == 0 || dot + 1 >= raw.size()) return false;
                                uint64_t nid = 0;
                                auto [end, ec] = std::from_chars(raw.data(), raw.data() + dot, nid);
                                if (ec != std::errc{} || end != raw.data() + dot || nid == 0) return false;
                                ep.NodeID = nid;
                                ep.Pin = raw.substr(dot + 1);
                                return true;
                            };
                            MaterialGraphConnection conn{};
                            if (!splitEp(cb->GetString("from", ""), conn.From) ||
                                !splitEp(cb->GetString("to", ""), conn.To)) {
                                return SetFuncDiag(outError, "MG_ENDPOINT", "Malformed connection endpoint in MaterialFunction");
                            }
                            parsed.Connections.push_back(std::move(conn));
                        }
                    }
                }
            }
        }

        outDoc = std::move(parsed);
        return true;
    }

    bool MaterialFunctionCodec::Load(const std::filesystem::path& filepath,
                                     MaterialFunctionDocument& outDoc,
                                     MaterialGraphDiagnostic* outError) {
        const std::filesystem::path resolved = FileSystem::ResolveAssetPath(filepath);
        const std::filesystem::path& effective = resolved.empty() ? filepath : resolved;
        const std::string text = FileSystem::ReadTextFile(effective);
        if (text.empty()) {
            return SetFuncDiag(outError, "MG_FUNCTION_MISSING",
                               "MaterialFunction file missing or empty: " + PathToUtf8(filepath));
        }
        if (!Parse(text, outDoc, outError)) {
            return false;
        }
        if (outDoc.Identity == 0) {
            uint64_t id = 0;
            if (FileSystem::ReadFileIdentity(effective, id)) outDoc.Identity = id;
        }
        return true;
    }

    bool MaterialFunctionCodec::Save(const std::filesystem::path& filepath,
                                     const MaterialFunctionDocument& doc,
                                     std::string* outError) {
        const std::string serialized = Serialize(doc);
        if (doc.Identity != 0) {
            return FileSystem::WriteIdentifiedTextFile(filepath, serialized, outError, doc.Identity);
        }
        return FileSystem::WriteTextFileAtomically(filepath, serialized, outError);
    }

    bool MaterialFunctionRegistry::IsBuiltinPath(std::string_view path) {
        return path.rfind(kBuiltinPrefix, 0) == 0 || path.rfind("builtin://MF_", 0) == 0;
    }

    const MaterialFunctionDocument* MaterialFunctionRegistry::FindBuiltin(std::string_view path) {
        std::string lookupKey(path);
        if (path.rfind("builtin://MF_", 0) == 0) {
            lookupKey = std::string(kBuiltinPrefix) + std::string(path.substr(std::string_view("builtin://").size()));
        }
        const auto& m = BuiltinFunctionMap();
        auto it = m.find(lookupKey);
        if (it != m.end()) return &it->second;
        const auto& ext = ExtendedBuiltinFunctionMap();
        auto extIt = ext.find(lookupKey);
        return (extIt != ext.end()) ? &extIt->second : nullptr;
    }

    std::vector<std::string> MaterialFunctionRegistry::ListBuiltinPaths() {
        std::vector<std::string> paths;
        for (const auto& [k, _] : BuiltinFunctionMap()) {
            paths.push_back(k);
        }
        std::sort(paths.begin(), paths.end());
        return paths;
    }

    std::vector<std::string> MaterialFunctionRegistry::ListAllBuiltinPaths() {
        std::vector<std::string> paths = ListBuiltinPaths();
        for (const auto& [k, _] : ExtendedBuiltinFunctionMap()) {
            paths.push_back(k);
        }
        std::sort(paths.begin(), paths.end());
        return paths;
    }

    bool MaterialFunctionRegistry::DefaultLookup(std::string_view functionPath,
                                                 MaterialFunctionDocument& outDoc,
                                                 MaterialGraphDiagnostic* outError) {
        const std::string norm = NormalizePath(functionPath);
        if (const auto* builtin = FindBuiltin(norm)) {
            outDoc = *builtin;
            return true;
        }
        const std::filesystem::path resolved = FileSystem::ResolveAssetPath(PathFromUtf8(norm));
        if (resolved.empty() || !FileSystem::Exists(resolved)) {
            return SetFuncDiag(outError, "MG_FUNCTION_MISSING",
                               "MaterialFunction not found: " + norm);
        }
        return MaterialFunctionCodec::Load(resolved, outDoc, outError);
    }

    bool MaterialGraphFunctionInliner::ExpandDocument(
        const MaterialGraphDocument& sourceDoc,
        MaterialGraphDocument& outExpanded,
        std::vector<std::string>& outReferencedFunctions,
        const MaterialFunctionLookupFn& lookupFn,
        MaterialGraphDiagnostic* outError) {
        outExpanded = sourceDoc;
        outReferencedFunctions.clear();

        uint64_t maxNodeID = 1u;
        for (const auto& n : outExpanded.Nodes) {
            maxNodeID = std::max(maxNodeID, n.ID);
        }
        uint64_t nextNodeID = maxNodeID + 1u;

        const MaterialFunctionLookupFn& lookup = lookupFn ? lookupFn : MaterialFunctionLookupFn(MaterialFunctionRegistry::DefaultLookup);
        std::vector<std::string> callStack;
        std::set<std::string> referencedSet;

        if (!ExpandRecursive(outExpanded.Parameters, outExpanded.Nodes, outExpanded.Connections,
                             nextNodeID, callStack, referencedSet, lookup, outError)) {
            return false;
        }

        outReferencedFunctions.assign(referencedSet.begin(), referencedSet.end());
        return true;
    }

} // namespace Kite
