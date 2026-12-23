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
#include <Kite/MaterialGraph.hpp>
#include <algorithm>
#include <cmath>
#include <iomanip>
#include <limits>
#include <locale>
#include <sstream>

namespace Kite::MaterialGraphInternal {
    inline size_t Width(MaterialValueType type) {
        switch (type) {
            case MaterialValueType::Float: return 1;
            case MaterialValueType::Float2: return 2;
            case MaterialValueType::Float3: return 3;
            case MaterialValueType::Float4: return 4;
            case MaterialValueType::MaterialAttributes:
            case MaterialValueType::Texture2D:
            case MaterialValueType::Texture2DArray:
            case MaterialValueType::TextureCube:
            case MaterialValueType::Texture3D:
                return 0;
        }
        return 0;
    }

    inline std::string HLSLTypeName(MaterialValueType type) {
        if (type == MaterialValueType::MaterialAttributes) {
            return "KiteMaterialAttributes";
        }
        const auto width = Width(type);
        if (!width) return {};
        return width == 1 ? "float" : "float" + std::to_string(width);
    }

    inline std::string FormatHLSLLiteral(const MaterialValue& value) {
        if (value.Type == MaterialValueType::MaterialAttributes) {
            return value.Components.empty() ? std::string("KiteDefaultMaterialAttributes()") : std::string{};
        }
        const auto typeName = HLSLTypeName(value.Type);
        if (typeName.empty() || value.Components.size() != Width(value.Type)) return {};
        std::ostringstream out;
        out.imbue(std::locale::classic());
        out << std::scientific << std::setprecision(std::numeric_limits<float>::max_digits10);
        out << typeName << '(';
        for (size_t i = 0; i < value.Components.size(); ++i) {
            if (i) out << ", ";
            out << (value.Components[i] == 0 ? 0.0f : value.Components[i]);
        }
        return out.str() + ')';
    }

    inline std::string FormatHLSLScalarBroadcast(MaterialValueType type, float scalar) {
        if (type == MaterialValueType::MaterialAttributes) {
            return "KiteDefaultMaterialAttributes()";
        }
        const auto width = Width(type);
        return FormatHLSLLiteral(MaterialValue{type, std::vector<float>(width, scalar)});
    }

    inline bool ValidValue(const MaterialValue& value) {
        if (value.Type == MaterialValueType::MaterialAttributes ||
            IsMaterialTextureObjectType(value.Type)) {
            return value.Components.empty();
        }
        return Width(value.Type) != 0 && value.Components.size() == Width(value.Type) &&
            std::all_of(value.Components.begin(), value.Components.end(), [](float v){return std::isfinite(v);});
    }

    inline bool ValidPinType(MaterialValueType type) {
        return type == MaterialValueType::Float || type == MaterialValueType::Float2 ||
               type == MaterialValueType::Float3 || type == MaterialValueType::Float4 ||
               type == MaterialValueType::MaterialAttributes ||
               IsMaterialTextureObjectType(type);
    }

    inline std::string BindlessTexIdxExpr(uint32_t slot) {
        static constexpr const char* kComponents[4] = { "x", "y", "z", "w" };
        return std::string("mg_BindlessTex") + static_cast<char>('0' + (slot / 4u)) + "." + kComponents[slot % 4u];
    }

    inline std::string BindlessSmpIdxExpr(uint32_t slot) {
        static constexpr const char* kComponents[4] = { "x", "y", "z", "w" };
        return std::string("mg_BindlessSmp") + static_cast<char>('0' + (slot / 4u)) + "." + kComponents[slot % 4u];
    }

    inline bool CanonicalAssetPath(const std::string& path) {
        if (path.empty() || path.find_first_of("\\:") != std::string::npos || path.front() == '/') return false;
        if (std::any_of(path.begin(), path.end(), [](unsigned char c){return c < 32;})) return false;
        std::string_view rest(path);
        while (true) {
            const auto slash = rest.find('/'); const auto part = rest.substr(0, slash);
            if (part.empty() || part == "." || part == "..") return false;
            if (slash == std::string_view::npos) return true;
            rest.remove_prefix(slash+1);
        }
    }

    inline bool IsValidMaterialSampler(std::string_view sampler) noexcept {
        return sampler == "LinearRepeat" || sampler == "LinearClamp" ||
               sampler == "PointRepeat"  || sampler == "PointClamp"  ||
               sampler == "LinearMirror" || sampler == "PointMirror";
    }

    inline bool IsValidSamplerSource(std::string_view source) noexcept {
        return source.empty() || source == "FromAsset" ||
               source == "Wrap" || source == "Clamp" || source == "Mirror" ||
               source == "SharedWrap" || source == "SharedClamp";
    }

    inline std::string ResolveEffectiveSampler(std::string_view assetSampler, std::string_view samplerSource) {
        if (samplerSource.empty() || samplerSource == "FromAsset") {
            return std::string(assetSampler);
        }
        const bool isPoint = assetSampler.starts_with("Point");
        if (samplerSource == "Wrap") {
            return isPoint ? "PointRepeat" : "LinearRepeat";
        }
        if (samplerSource == "Clamp") {
            return isPoint ? "PointClamp" : "LinearClamp";
        }
        if (samplerSource == "Mirror") {
            return isPoint ? "PointMirror" : "LinearMirror";
        }
        if (samplerSource == "SharedWrap") {
            return "LinearRepeat";
        }
        if (samplerSource == "SharedClamp") {
            return "LinearClamp";
        }
        return {};
    }

    inline std::string FindNodeStringProp(const MaterialIRNode& node, std::string_view key, std::string_view fallback = {}) {
        for (const auto& [k, v] : node.Properties) {
            if (k == key) {
                if (const auto* s = std::get_if<std::string>(&v)) {
                    return *s;
                }
            }
        }
        return std::string(fallback);
    }
}

namespace Kite {
    class MaterialNodeRegistry;
    class MaterialHLSLRegistry;
    void RegisterM53SamplingNodes(MaterialNodeRegistry& registry);
    void RegisterM53SamplingLowerings(MaterialHLSLRegistry& registry);
    struct MaterialHLSLNodeContext;
    struct MaterialHLSLNodeEmission;
    bool EmitTerrainVirtualSplatBlendHLSL(
        const MaterialHLSLNodeContext& context,
        MaterialHLSLNodeEmission& output,
        MaterialGraphDiagnostic& error);

    struct ResolvedTextureObjectInfo {
        uint64_t SourceNodeID = 0;
        MaterialValueType TextureType = MaterialValueType::Texture2D;
        std::string TexturePath;
        std::string ColorSpace = "sRGB";
        std::string Sampler = "LinearRepeat";
        std::string Fallback = "Error";
        std::string ParameterName;
    };

    bool ResolveTextureObjectInput(
        const MaterialGraphIR& ir,
        const MaterialIRNode& consumerNode,
        std::string_view pinName,
        ResolvedTextureObjectInfo& outInfo,
        MaterialGraphDiagnostic* outError = nullptr);

    bool ValidateTextureObjectIR(
        const MaterialGraphIR& ir,
        MaterialGraphDiagnostic* outError = nullptr);
}
