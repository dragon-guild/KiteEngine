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

#include <Kite/MaterialPostProcessDomain.hpp>

#include <algorithm>
#include <array>
#include <cctype>
#include <string>
#include <unordered_map>
#include <unordered_set>

namespace Kite {
namespace {

    std::string ToLowerAsciiPP(std::string_view s) {
        std::string out(s);
        for (char& c : out) {
            c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        }
        return out;
    }

    template <typename PropVec>
    std::string FindStringProp(const PropVec& props,
                               std::string_view key,
                               std::string_view defVal) {
        for (const auto& entry : props) {
            if constexpr (requires { entry.Name; }) {
                if (entry.Name != key) continue;
                if (const auto* s = std::get_if<std::string>(&entry.Value)) {
                    return *s;
                }
            } else {
                if (entry.first != key) continue;
                if (const auto* s = std::get_if<std::string>(&entry.second)) {
                    return *s;
                }
            }
        }
        return std::string(defVal);
    }

    template <typename PropVec>
    bool FindBoolProp(const PropVec& props,
                      std::string_view key,
                      bool defVal) {
        for (const auto& entry : props) {
            const MaterialNodePropertyValue* val = nullptr;
            if constexpr (requires { entry.Name; }) {
                if (entry.Name != key) continue;
                val = &entry.Value;
            } else {
                if (entry.first != key) continue;
                val = &entry.second;
            }
            if (const auto* b = std::get_if<bool>(val)) {
                return *b;
            }
            if (const auto* s = std::get_if<std::string>(val)) {
                return *s == "true" || *s == "1";
            }
        }
        return defVal;
    }

    template <typename NodeRange, typename GetProps>
    void AccumulateSceneTextures(const NodeRange& nodes,
                                 const GetProps& getProps,
                                 uint32_t& outMask,
                                 uint32_t& outErrorMask) {
        outMask = 0u;
        outErrorMask = 0u;
        for (const auto& n : nodes) {
            if (n.Type != "SceneTexture") continue;
            const auto& props = getProps(n);
            const std::string texName = FindStringProp(props, "texture", "PostProcessInput0");
            const std::string fallback = ToLowerAsciiPP(FindStringProp(props, "fallback", "Error"));
            MaterialSceneTextureId id = MaterialSceneTextureId::PostProcessInput0;
            if (!TryParseMaterialSceneTextureId(texName, id)) continue;
            const uint32_t bit = MaterialSceneTextureBit(id);
            outMask |= bit;
            if (fallback != "constant") {
                outErrorMask |= bit;
            }
        }
    }

    bool EmitSceneTextureHLSL(const MaterialHLSLNodeContext& ctx,
                              MaterialHLSLNodeEmission& out,
                              MaterialGraphDiagnostic& diag) {
        const std::string texName = FindStringProp(ctx.Node.Properties, "texture", "PostProcessInput0");
        MaterialSceneTextureId id = MaterialSceneTextureId::PostProcessInput0;
        if (!TryParseMaterialSceneTextureId(texName, id)) {
            diag = { "MG_POST_PROCESS_SCENE_TEXTURE_UNKNOWN",
                     "Unknown SceneTexture slot '" + texName + "'",
                     {},
                     ctx.Node.ID,
                     "texture",
                     "Lowering" };
            return false;
        }
        const bool filtered = FindBoolProp(ctx.Node.Properties, "filtered", true);
        std::string uvExpr = "graphUV";
        if (const auto it = ctx.Inputs.find("UV"); it != ctx.Inputs.end() && !it->second.empty()) {
            uvExpr = it->second;
        }
        const uint32_t idVal = static_cast<uint32_t>(id);
        const std::string sampleSym = ctx.Temporary + "_rgba";
        const std::string sizeSym = ctx.Temporary + "_sz";
        const std::string invSizeSym = ctx.Temporary + "_invSz";
        out.Statements =
            "    float4 " + sampleSym + " = KiteSampleSceneTexture(" + std::to_string(idVal) + "u, " +
            uvExpr + ", " + (filtered ? "true" : "false") + ");\n" +
            "    float2 " + sizeSym + " = KiteSceneTextureSize(" + std::to_string(idVal) + "u);\n" +
            "    float2 " + invSizeSym + " = KiteSceneTextureInvSize(" + std::to_string(idVal) + "u);\n";
        out.Outputs["Color"] = sampleSym;
        out.Outputs["RGB"] = sampleSym + ".xyz";
        out.Outputs["R"] = sampleSym + ".x";
        out.Outputs["Size"] = sizeSym;
        out.Outputs["InvSize"] = invSizeSym;
        out.CompilerKeyContribution = "SceneTexture=" + std::string(MaterialSceneTextureIdToString(id)) +
                                      ":" + (filtered ? "1" : "0");
        return true;
    }

} // namespace

    bool TryParseMaterialSceneTextureId(std::string_view name, MaterialSceneTextureId& outId) {
        const std::string lower = ToLowerAsciiPP(name);
        if (lower == "postprocessinput0" || lower == "input0" || lower == "ppi0") {
            outId = MaterialSceneTextureId::PostProcessInput0; return true;
        }
        if (lower == "scenecolor") {
            outId = MaterialSceneTextureId::SceneColor; return true;
        }
        if (lower == "scenedepth") {
            outId = MaterialSceneTextureId::SceneDepth; return true;
        }
        if (lower == "worldnormal") {
            outId = MaterialSceneTextureId::WorldNormal; return true;
        }
        if (lower == "basecolor" || lower == "diffusecolor") {
            outId = MaterialSceneTextureId::BaseColor; return true;
        }
        if (lower == "roughness") {
            outId = MaterialSceneTextureId::Roughness; return true;
        }
        if (lower == "metallic") {
            outId = MaterialSceneTextureId::Metallic; return true;
        }
        if (lower == "shadingmodel") {
            outId = MaterialSceneTextureId::ShadingModel; return true;
        }
        if (lower == "velocity") {
            outId = MaterialSceneTextureId::Velocity; return true;
        }
        if (lower == "customdepth") {
            outId = MaterialSceneTextureId::CustomDepth; return true;
        }
        if (lower == "customstencil") {
            outId = MaterialSceneTextureId::CustomStencil; return true;
        }
        return false;
    }

    std::string_view MaterialSceneTextureIdToString(MaterialSceneTextureId id) {
        switch (id) {
            case MaterialSceneTextureId::PostProcessInput0: return "PostProcessInput0";
            case MaterialSceneTextureId::SceneColor:        return "SceneColor";
            case MaterialSceneTextureId::SceneDepth:        return "SceneDepth";
            case MaterialSceneTextureId::WorldNormal:       return "WorldNormal";
            case MaterialSceneTextureId::BaseColor:         return "BaseColor";
            case MaterialSceneTextureId::Roughness:         return "Roughness";
            case MaterialSceneTextureId::Metallic:          return "Metallic";
            case MaterialSceneTextureId::ShadingModel:      return "ShadingModel";
            case MaterialSceneTextureId::Velocity:          return "Velocity";
            case MaterialSceneTextureId::CustomDepth:       return "CustomDepth";
            case MaterialSceneTextureId::CustomStencil:     return "CustomStencil";
            default:                                        return "PostProcessInput0";
        }
    }

    void AnalyzePostProcessSceneTextures(const MaterialGraphDocument& document,
                                         uint32_t& outMask,
                                         uint32_t& outErrorMask) {
        AccumulateSceneTextures(document.Nodes, [](const MaterialGraphNode& n) -> const auto& { return n.Properties; },
                                outMask, outErrorMask);
    }

    void AnalyzePostProcessSceneTexturesFromIR(const MaterialGraphIR& ir,
                                               uint32_t& outMask,
                                               uint32_t& outErrorMask) {
        AccumulateSceneTextures(ir.Nodes, [](const MaterialIRNode& n) -> const auto& { return n.Properties; },
                                outMask, outErrorMask);
    }

    bool IsSceneTextureAvailableAtLocation(MaterialSceneTextureId id,
                                           std::string_view location,
                                           bool isVisibilityRoute,
                                           bool hasScreenNormal,
                                           bool hasVelocity,
                                           std::string* outReason) {
        const auto fail = [&](std::string msg) {
            if (outReason) *outReason = std::move(msg);
            return false;
        };
        if (IsGBufferSceneTextureId(id)) {
            if (location == "AfterTonemapping") {
                return fail("SceneTexture '" + std::string(MaterialSceneTextureIdToString(id)) +
                            "' is unavailable after tonemapping");
            }
            if (!isVisibilityRoute) {
                return fail("SceneTexture '" + std::string(MaterialSceneTextureIdToString(id)) +
                            "' requires VisibilityBuffer GBuffer (unavailable on Forward route)");
            }
            return true;
        }
        if (RequiresNormalSceneTextureId(id)) {
            if (location == "AfterTonemapping") {
                return fail("SceneTexture 'WorldNormal' is unavailable after tonemapping");
            }
            if (!isVisibilityRoute && !hasScreenNormal) {
                return fail("SceneTexture 'WorldNormal' is unavailable on Forward route without ScreenNormal prepass");
            }
            return true;
        }
        if (id == MaterialSceneTextureId::Velocity && !hasVelocity) {
            return fail("SceneTexture 'Velocity' is unavailable when motion/velocity buffer is inactive");
        }
        return true;
    }

    bool ValidatePostProcessSceneTextures(const MaterialGraphDocument& document,
                                          bool isVisibilityRoute,
                                          bool hasScreenNormal,
                                          bool hasVelocity,
                                          MaterialGraphDiagnostic* outError) {
        if (outError) *outError = {};
        if (document.Domain != "PostProcess") return true;

        for (const auto& node : document.Nodes) {
            if (node.Type != "SceneTexture") continue;
            const std::string texName = FindStringProp(node.Properties, "texture", "PostProcessInput0");
            MaterialSceneTextureId id = MaterialSceneTextureId::PostProcessInput0;
            if (!TryParseMaterialSceneTextureId(texName, id)) {
                if (outError) {
                    *outError = { "MG_POST_PROCESS_SCENE_TEXTURE_UNKNOWN",
                                  "Unknown SceneTexture slot '" + texName + "'",
                                  node.Source, node.ID, "texture", "Validation" };
                }
                return false;
            }
            const std::string fallback = ToLowerAsciiPP(FindStringProp(node.Properties, "fallback", "Error"));
            std::string reason;
            if (!IsSceneTextureAvailableAtLocation(id, document.PostProcess.Location,
                                                   isVisibilityRoute, hasScreenNormal, hasVelocity, &reason)) {
                if (fallback != "constant") {
                    if (outError) {
                        *outError = { "MG_POST_PROCESS_SCENE_TEXTURE_UNAVAILABLE",
                                      std::move(reason),
                                      node.Source, node.ID, "texture", "Validation" };
                    }
                    return false;
                }
            }
        }
        return true;
    }

    void RegisterPostProcessMaterialNodes(MaterialNodeRegistry& registry) {
        MaterialNodeDefinition def;
        def.Type = "SceneTexture";
        def.Revision = 1u;

        MaterialNodePropertyDefinition texProp;
        texProp.Name = "texture";
        texProp.Kind = MaterialPropertyKind::String;
        texProp.Required = false;
        texProp.Default = std::string("PostProcessInput0");
        texProp.AllowedStrings = {
            "PostProcessInput0", "SceneColor", "SceneDepth", "WorldNormal",
            "BaseColor", "Roughness", "Metallic", "ShadingModel",
            "Velocity", "CustomDepth", "CustomStencil"
        };
        texProp.DiagnosticCode = "MG_POST_PROCESS_SCENE_TEXTURE_UNKNOWN";

        MaterialNodePropertyDefinition fbProp;
        fbProp.Name = "fallback";
        fbProp.Kind = MaterialPropertyKind::String;
        fbProp.Required = false;
        fbProp.Default = std::string("Error");
        fbProp.AllowedStrings = { "Error", "Constant" };
        fbProp.DiagnosticCode = "MG_POST_PROCESS_SCENE_TEXTURE";

        MaterialNodePropertyDefinition filtProp;
        filtProp.Name = "filtered";
        filtProp.Kind = MaterialPropertyKind::Boolean;
        filtProp.Required = false;
        filtProp.Default = true;

        def.Properties = { std::move(texProp), std::move(fbProp), std::move(filtProp) };

        MaterialNodePinDefinition uvPin;
        uvPin.Name = "UV";
        uvPin.Type = MaterialValueType::Float2;
        uvPin.Default = MaterialValue{ MaterialValueType::Float2, { 0.0f, 0.0f } };

        // Two signatures: disconnected UV uses screen-space graphUV cleanly; connected UV samples at custom UV.
        MaterialNodeSignature sigScreenUV;
        sigScreenUV.Inputs = {};
        sigScreenUV.Outputs = {
            { "Color",   MaterialValueType::Float4, std::nullopt },
            { "RGB",     MaterialValueType::Float3, std::nullopt },
            { "R",       MaterialValueType::Float,  std::nullopt },
            { "Size",    MaterialValueType::Float2, std::nullopt },
            { "InvSize", MaterialValueType::Float2, std::nullopt }
        };

        MaterialNodeSignature sigExplicitUV;
        sigExplicitUV.Inputs = { uvPin };
        sigExplicitUV.Outputs = sigScreenUV.Outputs;

        def.Signatures = { std::move(sigScreenUV), std::move(sigExplicitUV) };
        MaterialGraphDiagnostic regErr{};
        (void)registry.Register(std::move(def), &regErr);
    }

    void RegisterPostProcessMaterialLowerings(MaterialHLSLRegistry& registry) {
        MaterialHLSLNodeLowering l{};
        l.Type = "SceneTexture";
        l.DefinitionRevision = 1u;
        l.LoweringRevision = 1u;
        l.Emit = EmitSceneTextureHLSL;
        MaterialGraphDiagnostic regErr{};
        (void)registry.Register(std::move(l), &regErr);
    }

} // namespace Kite
