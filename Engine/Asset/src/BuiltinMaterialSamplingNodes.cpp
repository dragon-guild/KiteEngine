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

#include <Kite/MaterialGraphHLSL.hpp>
#include "MaterialGraphInternal.hpp"

#include <algorithm>

namespace Kite {
namespace {
    using Type = MaterialValueType;

    MaterialNodePinDefinition Input(std::string name, Type type, float scalar) {
        return {std::move(name), type, MaterialValue{type, std::vector<float>(MaterialGraphInternal::Width(type), scalar)}};
    }

    MaterialNodePropertyDefinition StringProp(std::string name, std::vector<std::string> allowed = {}) {
        MaterialNodePropertyDefinition p;
        p.Name = std::move(name);
        p.Kind = MaterialPropertyKind::String;
        p.AllowedStrings = std::move(allowed);
        return p;
    }

    bool HasPropFlag(const MaterialIRNode& node, std::string_view key) {
        for (const auto& [k, v] : node.Properties) {
            if (k == key) {
                if (const auto* b = std::get_if<bool>(&v)) {
                    return *b;
                }
            }
        }
        return false;
    }

    bool HasConnectedInput(const MaterialIRNode& node, std::string_view name) {
        for (const auto& in : node.Inputs) {
            if (in.Name == name && in.Connection.has_value()) {
                return true;
            }
        }
        return false;
    }

    void AppendSamplingCommonProperties(MaterialNodeDefinition& def, std::string defaultColorSpace, std::string defaultSampler) {
        auto path = StringProp("texturePath");
        path.AssetPath = false;
        path.Required = false;
        path.Default = std::string("");
        path.DiagnosticCode = "MG_RESOURCE_PATH";

        auto space = StringProp("colorSpace", {"sRGB", "Linear"});
        space.Required = false;
        space.Default = std::move(defaultColorSpace);
        space.DiagnosticCode = "MG_RESOURCE";

        auto sampler = StringProp("sampler", {"LinearRepeat", "LinearClamp", "PointRepeat", "PointClamp", "LinearMirror", "PointMirror"});
        sampler.Required = false;
        sampler.Default = std::move(defaultSampler);
        sampler.DiagnosticCode = "MG_RESOURCE";

        auto samplerSource = StringProp("samplerSource", {"FromAsset", "Wrap", "Clamp", "Mirror", "SharedWrap", "SharedClamp"});
        samplerSource.Required = false;
        samplerSource.Default = std::string("FromAsset");
        samplerSource.DiagnosticCode = "MG_RESOURCE";

        auto fallback = StringProp("fallback", {"Error", "White", "FlatNormal", "Magenta"});
        fallback.Required = false;
        fallback.Default = std::string("Error");
        fallback.DiagnosticCode = "MG_RESOURCE";

        def.Properties.push_back(std::move(path));
        def.Properties.push_back(std::move(space));
        def.Properties.push_back(std::move(sampler));
        def.Properties.push_back(std::move(samplerSource));
        def.Properties.push_back(std::move(fallback));
    }

    std::pair<std::string, std::string> ResolveTextureAndSamplerExprs(const MaterialHLSLNodeContext& context, const char* bindlessArrayName) {
        if (context.UseBindlessSpace9) {
            const uint32_t slot = context.BindlessTextureSlot;
            const std::string texIdxExpr = MaterialGraphInternal::BindlessTexIdxExpr(slot);
            const std::string smpIdxExpr = MaterialGraphInternal::BindlessSmpIdxExpr(slot);
            return {
                std::string(bindlessArrayName) + "[NonUniformResourceIndex(" + texIdxExpr + ")]",
                "g_BindlessSamplers[NonUniformResourceIndex(" + smpIdxExpr + ")]"
            };
        }
        return {
            context.TextureSymbol ? *context.TextureSymbol : std::string{},
            context.SamplerSymbol ? *context.SamplerSymbol : std::string{}
        };
    }

    void SetRGBAOutputs(MaterialHLSLNodeEmission& output, const std::string& temp) {
        output.Outputs = {
            {"rgba", temp},
            {"rgb", temp + ".rgb"},
            {"a", temp + ".a"}
        };
    }

    bool EmitSampleTextureCube(const MaterialHLSLNodeContext& context, MaterialHLSLNodeEmission& output, MaterialGraphDiagnostic&) {
        const auto [texExpr, smpExpr] = ResolveTextureAndSamplerExprs(context, "g_BindlessTexturesCube");
        if (texExpr.empty() || smpExpr.empty()) return false;
        const bool explicitLod = context.IsWPOStage || context.IsDisplacementStage || context.UseBindlessCompute ||
                                 HasPropFlag(context.Node, "useMipLevel") || HasConnectedInput(context.Node, "mipLevel");
        if (explicitLod) {
            output.Statements = "    float4 " + context.Temporary + " = " + texExpr + ".SampleLevel(" +
                smpExpr + ", " + context.Inputs.at("dir") + ", " + context.Inputs.at("mipLevel") + ");\n";
        } else {
            output.Statements = "    float4 " + context.Temporary + " = " + texExpr + ".Sample(" +
                smpExpr + ", " + context.Inputs.at("dir") + ");\n";
        }
        SetRGBAOutputs(output, context.Temporary);
        return true;
    }

    bool EmitSampleTexture2DArray(const MaterialHLSLNodeContext& context, MaterialHLSLNodeEmission& output, MaterialGraphDiagnostic&) {
        const auto [texExpr, smpExpr] = ResolveTextureAndSamplerExprs(context, "g_BindlessTextures2DArray");
        if (texExpr.empty() || smpExpr.empty()) return false;
        const std::string coord = "float3((" + context.Inputs.at("uv") + "), floor((" + context.Inputs.at("slice") + ") + 0.5))";
        if (context.IsWPOStage || context.IsDisplacementStage) {
            output.Statements = "    float4 " + context.Temporary + " = " + texExpr + ".SampleLevel(" +
                smpExpr + ", " + coord + ", 0.0);\n";
        } else if (context.UseBindlessCompute) {
            std::string duvdx = "float2(0.0, 0.0)";
            std::string duvdy = "float2(0.0, 0.0)";
            if (context.InputUVGrads) {
                if (auto it = context.InputUVGrads->find("uv"); it != context.InputUVGrads->end()) {
                    duvdx = it->second.first;
                    duvdy = it->second.second;
                }
            }
            output.Statements = "    float4 " + context.Temporary + " = " + texExpr + ".SampleGrad(" +
                smpExpr + ", " + coord + ", " + duvdx + ", " + duvdy + ");\n";
        } else {
            output.Statements = "    float4 " + context.Temporary + " = " + texExpr + ".Sample(" +
                smpExpr + ", " + coord + ");\n";
        }
        SetRGBAOutputs(output, context.Temporary);
        return true;
    }

    bool EmitSampleTexture3D(const MaterialHLSLNodeContext& context, MaterialHLSLNodeEmission& output, MaterialGraphDiagnostic&) {
        const auto [texExpr, smpExpr] = ResolveTextureAndSamplerExprs(context, "g_BindlessTextures3D");
        if (texExpr.empty() || smpExpr.empty()) return false;
        const bool explicitLod = context.IsWPOStage || context.IsDisplacementStage || context.UseBindlessCompute ||
                                 HasConnectedInput(context.Node, "mipLevel");
        if (explicitLod) {
            output.Statements = "    float4 " + context.Temporary + " = " + texExpr + ".SampleLevel(" +
                smpExpr + ", " + context.Inputs.at("uvw") + ", " + context.Inputs.at("mipLevel") + ");\n";
        } else {
            output.Statements = "    float4 " + context.Temporary + " = " + texExpr + ".Sample(" +
                smpExpr + ", " + context.Inputs.at("uvw") + ");\n";
        }
        SetRGBAOutputs(output, context.Temporary);
        return true;
    }

    bool EmitSampleTextureGrad(const MaterialHLSLNodeContext& context, MaterialHLSLNodeEmission& output, MaterialGraphDiagnostic&) {
        const auto [texExpr, smpExpr] = ResolveTextureAndSamplerExprs(context, "g_BindlessTextures2D");
        if (texExpr.empty() || smpExpr.empty()) return false;
        output.Statements = "    float4 " + context.Temporary + " = " + texExpr + ".SampleGrad(" +
            smpExpr + ", " + context.Inputs.at("uv") + ", " + context.Inputs.at("ddx") + ", " + context.Inputs.at("ddy") + ");\n";
        SetRGBAOutputs(output, context.Temporary);
        return true;
    }
}

void RegisterM53SamplingNodes(MaterialNodeRegistry& registry) {
    auto add = [&](MaterialNodeDefinition def) {
        MaterialGraphDiagnostic diag;
        (void)registry.Register(std::move(def), &diag);
    };

    {
        MaterialNodeDefinition def;
        def.Type = "SampleTextureCube";
        def.Revision = 1;
        AppendSamplingCommonProperties(def, "sRGB", "LinearClamp");
        MaterialNodePropertyDefinition useMip;
        useMip.Name = "useMipLevel";
        useMip.Kind = MaterialPropertyKind::Boolean;
        useMip.Required = false;
        useMip.Default = false;
        def.Properties.push_back(std::move(useMip));
        def.Signatures = {
            {{Input("dir", Type::Float3, 0.0f), Input("mipLevel", Type::Float, 0.0f)}, {{"rgba", Type::Float4, {}}, {"rgb", Type::Float3, {}}, {"a", Type::Float, {}}}},
            {{{"texture", Type::TextureCube, std::nullopt}, Input("dir", Type::Float3, 0.0f), Input("mipLevel", Type::Float, 0.0f)}, {{"rgba", Type::Float4, {}}, {"rgb", Type::Float3, {}}, {"a", Type::Float, {}}}}
        };
        add(std::move(def));
    }

    {
        MaterialNodeDefinition def;
        def.Type = "SampleTexture2DArray";
        def.Revision = 1;
        AppendSamplingCommonProperties(def, "sRGB", "LinearRepeat");
        def.Signatures = {
            {{Input("uv", Type::Float2, 0.0f), Input("slice", Type::Float, 0.0f)}, {{"rgba", Type::Float4, {}}, {"rgb", Type::Float3, {}}, {"a", Type::Float, {}}}},
            {{{"texture", Type::Texture2DArray, std::nullopt}, Input("uv", Type::Float2, 0.0f), Input("slice", Type::Float, 0.0f)}, {{"rgba", Type::Float4, {}}, {"rgb", Type::Float3, {}}, {"a", Type::Float, {}}}}
        };
        add(std::move(def));
    }

    {
        MaterialNodeDefinition def;
        def.Type = "SampleTexture3D";
        def.Revision = 1;
        AppendSamplingCommonProperties(def, "Linear", "LinearClamp");
        def.Signatures = {
            {{Input("uvw", Type::Float3, 0.0f), Input("mipLevel", Type::Float, 0.0f)}, {{"rgba", Type::Float4, {}}, {"rgb", Type::Float3, {}}, {"a", Type::Float, {}}}},
            {{{"texture", Type::Texture3D, std::nullopt}, Input("uvw", Type::Float3, 0.0f), Input("mipLevel", Type::Float, 0.0f)}, {{"rgba", Type::Float4, {}}, {"rgb", Type::Float3, {}}, {"a", Type::Float, {}}}}
        };
        add(std::move(def));
    }

    {
        MaterialNodeDefinition def;
        def.Type = "SampleTextureGrad";
        def.Revision = 1;
        AppendSamplingCommonProperties(def, "sRGB", "LinearRepeat");
        def.Signatures = {
            {{Input("uv", Type::Float2, 0.0f), Input("ddx", Type::Float2, 0.0f), Input("ddy", Type::Float2, 0.0f)}, {{"rgba", Type::Float4, {}}, {"rgb", Type::Float3, {}}, {"a", Type::Float, {}}}},
            {{{"texture", Type::Texture2D, std::nullopt}, Input("uv", Type::Float2, 0.0f), Input("ddx", Type::Float2, 0.0f), Input("ddy", Type::Float2, 0.0f)}, {{"rgba", Type::Float4, {}}, {"rgb", Type::Float3, {}}, {"a", Type::Float, {}}}}
        };
        add(std::move(def));
    }
}

void RegisterM53SamplingLowerings(MaterialHLSLRegistry& registry) {
    auto add = [&](MaterialHLSLNodeLowering lowering) {
        MaterialGraphDiagnostic diag;
        (void)registry.Register(std::move(lowering), &diag);
    };

    add({"SampleTextureCube", 1, 1, EmitSampleTextureCube, "texturePath", "colorSpace", "sampler", "fallback", false, {}, std::nullopt, MaterialTextureDimension::TextureCube});
    add({"SampleTexture2DArray", 1, 1, EmitSampleTexture2DArray, "texturePath", "colorSpace", "sampler", "fallback", true, {}, std::nullopt, MaterialTextureDimension::Texture2DArray});
    add({"SampleTexture3D", 1, 1, EmitSampleTexture3D, "texturePath", "colorSpace", "sampler", "fallback", false, {}, std::nullopt, MaterialTextureDimension::Texture3D});
    add({"SampleTextureGrad", 1, 1, EmitSampleTextureGrad, "texturePath", "colorSpace", "sampler", "fallback", false, {}, std::nullopt, MaterialTextureDimension::Texture2D});
}

} // namespace Kite
