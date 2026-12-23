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

#include <Kite/MaterialInstanceAndCustomUV.hpp>
#include <Kite/MaterialCustomHLSL.hpp>
#include "MaterialGraphInternal.hpp"

#include <cmath>
#include <optional>
#include <stdexcept>

namespace Kite {
namespace {
    std::optional<int32_t> TryGetIntegerProperty(
        const std::vector<std::pair<std::string, MaterialNodePropertyValue>>& props,
        std::string_view key,
        int32_t defaultVal) {
        for (const auto& [name, val] : props) {
            if (name != key) continue;
            const auto* mv = std::get_if<MaterialValue>(&val);
            if (!mv || mv->Components.empty()) return std::nullopt;
            const float f = mv->Components[0];
            if (!std::isfinite(f) || std::floor(f) != f) return std::nullopt;
            if (f < -10000.0f || f > 10000.0f) return std::nullopt;
            return static_cast<int32_t>(f);
        }
        return defaultVal;
    }

    std::string FormatCustomScalarBroadcast(const MaterialValue& value) {
        return MaterialGraphInternal::FormatHLSLLiteral(value);
    }

    std::string SplatScalarIfNeeded(const std::string& expr, MaterialValueType targetType) {
        const size_t w = MaterialGraphInternal::Width(targetType);
        if (w <= 1u) return expr;
        std::string comps;
        for (size_t i = 0u; i < w; ++i) {
            if (i > 0u) comps += ", ";
            comps += expr;
        }
        return MaterialGraphInternal::HLSLTypeName(targetType) + '(' + comps + ')';
    }

    bool IsPixelOnlyCustomUVNode(std::string_view type) {
        return type == "ScreenPosition" || type == "SceneDepth" || type == "PixelDepth" ||
               type == "IsFrontFace" || type == "DitherTemporalAA" || type == "ParallaxOcclusionMapping" ||
               type == "DDX" || type == "DDY" ||
               type == "CameraVector" || type == "ReflectionVector" || type == "TwoSidedSign";
    }

    bool IsImplicitGradientTextureNode(std::string_view type) {
        return type == "SampleTexture2D" || type == "TextureSample" || type == "Texture2DSample" ||
               type == "TextureParameter2D" || type == "TriplanarSample" ||
               type == "VirtualTextureSample" || type == "RuntimeVirtualTextureSample" ||
               type == "SampleTextureCube" || type == "SampleTexture2DArray" || type == "SampleTexture3D";
    }

    bool IsParticleOnlyCustomUVNode(std::string_view type) {
        return type == "ParticlePosition" || type == "ParticleVelocity" || type == "ParticleAge" ||
               type == "ParticleNormalizedAge" || type == "ParticleSize" || type == "ParticleColor" ||
               type == "ParticleRandom";
    }

    bool EmitBindlessHeaderLoads(std::ostringstream& out, uint32_t headerBytes) {
        const uint32_t wordCount = headerBytes / 16u;
        for (uint32_t i = 0u; i < wordCount; ++i) {
            out << "    const uint4 mg_b" << i << " = g_MaterialGraphParamHeap.Load4(mg_paramBase + " << (i * 16u) << "u);\n";
        }
        return true;
    }

    bool EmitPerInstanceCustomDataNode(const MaterialHLSLNodeContext& ctx,
                                       MaterialHLSLNodeEmission& out,
                                       MaterialGraphDiagnostic& diag) {
        const auto idxOpt = TryGetIntegerProperty(ctx.Node.Properties, "index", 0);
        if (!idxOpt || *idxOpt < 0 || *idxOpt > 7) {
            diag = {"MG_CUSTOM_DATA_INDEX",
                    "PerInstanceCustomData index must be an integer in [0, 7]",
                    {}, ctx.Node.ID, "index", "Lowering"};
            return false;
        }
        out.Outputs["Value"] = "KiteReadInstanceCustomData(" + std::to_string(*idxOpt) + "u)";
        return true;
    }

    bool EmitTexCoordNode(const MaterialHLSLNodeContext& ctx,
                          MaterialHLSLNodeEmission& out,
                          MaterialGraphDiagnostic& diag) {
        const auto chOpt = TryGetIntegerProperty(ctx.Node.Properties, "channel", 0);
        if (!chOpt || *chOpt < 0 || *chOpt > 3) {
            diag = {"MG_TEXCOORD_CHANNEL",
                    "TexCoord channel must be an integer in [0, 3]",
                    {}, ctx.Node.ID, "channel", "Lowering"};
            return false;
        }
        switch (*chOpt) {
            case 0: out.Outputs["UV"] = "graphUV"; break;
            case 1: out.Outputs["UV"] = "g_KiteGraphUV1"; break;
            case 2: out.Outputs["UV"] = "g_KiteGraphUV2"; break;
            case 3: out.Outputs["UV"] = "g_KiteGraphUV3"; break;
            default: return false;
        }
        return true;
    }
} // namespace

    void RegisterCustomDataAndUVMaterialNodes(MaterialNodeRegistry& registry) {
        MaterialGraphDiagnostic err;

        MaterialNodeDefinition customData;
        customData.Type = "PerInstanceCustomData";
        customData.Revision = 1;
        MaterialNodePropertyDefinition idxProp;
        idxProp.Name = "index";
        idxProp.Kind = MaterialPropertyKind::Number;
        idxProp.NumberType = MaterialValueType::Float;
        idxProp.Required = false;
        idxProp.Default = MaterialValue{MaterialValueType::Float, {0.0f}};
        idxProp.DiagnosticCode = "MG_CUSTOM_DATA_INDEX";
        customData.Properties = {std::move(idxProp)};
        customData.Signatures = {{{}, {{"Value", MaterialValueType::Float, {}}}}};
        if (!registry.Register(std::move(customData), &err)) {
            throw std::logic_error(err.Message);
        }

        MaterialNodeDefinition texCoord;
        texCoord.Type = "TexCoord";
        texCoord.Revision = 1;
        MaterialNodePropertyDefinition chProp;
        chProp.Name = "channel";
        chProp.Kind = MaterialPropertyKind::Number;
        chProp.NumberType = MaterialValueType::Float;
        chProp.Required = false;
        chProp.Default = MaterialValue{MaterialValueType::Float, {0.0f}};
        chProp.DiagnosticCode = "MG_TEXCOORD_CHANNEL";
        texCoord.Properties = {std::move(chProp)};
        texCoord.Signatures = {{{}, {{"UV", MaterialValueType::Float2, {}}}}};
        if (!registry.Register(std::move(texCoord), &err)) {
            throw std::logic_error(err.Message);
        }
    }

    void RegisterCustomDataAndUVMaterialLowerings(MaterialHLSLRegistry& registry) {
        MaterialGraphDiagnostic err;
        if (!registry.Register({"PerInstanceCustomData", 1, 1, EmitPerInstanceCustomDataNode, {}, {}, {}}, &err)) {
            throw std::logic_error(err.Message);
        }
        if (!registry.Register({"TexCoord", 1, 1, EmitTexCoordNode, {}, {}, {}}, &err)) {
            throw std::logic_error(err.Message);
        }
    }

    bool TryValidateCustomDataAndUVNodeContract(
        const MaterialGraphNode& node,
        const std::vector<std::pair<std::string, MaterialNodePropertyValue>>& resolvedProperties,
        MaterialGraphDiagnostic* outError) {
        if (node.Type == "PerInstanceCustomData") {
            const auto idxOpt = TryGetIntegerProperty(resolvedProperties, "index", 0);
            if (!idxOpt || *idxOpt < 0 || *idxOpt > 7) {
                if (outError) {
                    *outError = {"MG_CUSTOM_DATA_INDEX",
                                 "PerInstanceCustomData index must be an integer in [0, 7]",
                                 node.Source, node.ID, "index", "Validation"};
                }
                return false;
            }
        } else if (node.Type == "TexCoord") {
            const auto chOpt = TryGetIntegerProperty(resolvedProperties, "channel", 0);
            if (!chOpt || *chOpt < 0 || *chOpt > 3) {
                if (outError) {
                    *outError = {"MG_TEXCOORD_CHANNEL",
                                 "TexCoord channel must be an integer in [0, 3]",
                                 node.Source, node.ID, "channel", "Validation"};
                }
                return false;
            }
        }
        return true;
    }

    bool IsCustomUVPinName(std::string_view pinName, uint32_t& outChannel) {
        if (pinName == "CustomizedUV0") { outChannel = 0u; return true; }
        if (pinName == "CustomizedUV1") { outChannel = 1u; return true; }
        if (pinName == "CustomizedUV2") { outChannel = 2u; return true; }
        if (pinName == "CustomizedUV3") { outChannel = 3u; return true; }
        return false;
    }

    bool CollectCustomUVSubgraphNodeIds(
        const MaterialGraphIR& ir,
        uint32_t& outMask,
        std::array<std::unordered_set<uint64_t>, 4>& outChannelNodeIds,
        std::unordered_set<uint64_t>& outAllNodeIds,
        MaterialGraphDiagnostic* outError) {
        outMask = 0u;
        for (auto& set : outChannelNodeIds) set.clear();
        outAllNodeIds.clear();
        if (outError) *outError = {};

        std::unordered_map<uint64_t, const MaterialIRNode*> nodeMap;
        nodeMap.reserve(ir.Nodes.size());
        const MaterialIRNode* outNode = nullptr;
        for (const auto& n : ir.Nodes) {
            nodeMap.emplace(n.ID, &n);
            if (n.ID == ir.OutputNode) outNode = &n;
        }
        if (!outNode) return true;

        std::array<const MaterialIRInput*, 4> customPins{};
        for (const auto& pin : outNode->Inputs) {
            uint32_t ch = 0u;
            if (IsCustomUVPinName(pin.Name, ch) && pin.Connection.has_value()) {
                customPins[ch] = &pin;
                outMask |= (1u << ch);
            }
        }
        if (outMask == 0u) return true;

        for (uint32_t ch = 0u; ch < 4u; ++ch) {
            if (!customPins[ch] || !customPins[ch]->Connection) continue;
            std::vector<uint64_t> stack{customPins[ch]->Connection->NodeID};
            while (!stack.empty()) {
                const uint64_t id = stack.back();
                stack.pop_back();
                if (!outChannelNodeIds[ch].insert(id).second) continue;
                outAllNodeIds.insert(id);
                const auto it = nodeMap.find(id);
                if (it == nodeMap.end()) continue;
                for (const auto& in : it->second->Inputs) {
                    if (in.Connection) {
                        stack.push_back(in.Connection->NodeID);
                    }
                }
            }
        }

        const std::string fieldName = "CustomizedUV";
        for (const auto& n : ir.Nodes) {
            if (!outAllNodeIds.contains(n.ID)) continue;
            if (IsPixelOnlyCustomUVNode(n.Type)) {
                if (outError) {
                    *outError = {"MG_CUSTOM_UV_PIXEL_ONLY",
                                 "Pixel-stage node '" + n.Type + "' cannot feed CustomizedUV0..3 (vertex stage)",
                                 {}, n.ID, fieldName, "Validation"};
                }
                return false;
            }
            if (n.Type == "CustomHLSL") {
                CustomHLSLAnalysis analysis{};
                if (AnalyzeCustomHLSLIRNode(n, analysis, nullptr) && analysis.UsesRawSample) {
                    if (outError) {
                        *outError = {"MG_CUSTOM_UV_IMPLICIT_GRAD",
                                     "CustomizedUV CustomHLSL node cannot use raw .Sample(); use KITE_SAMPLE_LEVEL",
                                     {}, n.ID, fieldName, "Validation"};
                    }
                    return false;
                }
            }
            if (IsImplicitGradientTextureNode(n.Type)) {
                if (outError) {
                    *outError = {"MG_CUSTOM_UV_IMPLICIT_GRAD",
                                 "CustomizedUV cannot use implicit-gradient texture node '" + n.Type +
                                 "'; use SampleTexture2DLOD instead",
                                 {}, n.ID, fieldName, "Validation"};
                }
                return false;
            }
            if (IsParticleOnlyCustomUVNode(n.Type) || n.Type == "WaterRibbonSurface") {
                if (outError) {
                    *outError = {"MG_CUSTOM_UV_UNSUPPORTED_NODE",
                                 "Node '" + n.Type + "' is unsupported in CustomizedUV subgraph",
                                 {}, n.ID, fieldName, "Validation"};
                }
                return false;
            }
        }
        return true;
    }

    std::string BuildInstanceCustomDataHelperHLSL() {
        return
            "#ifndef KITE_CUSTOM_DATA_HELPER_DEFINED\n"
            "#define KITE_CUSTOM_DATA_HELPER_DEFINED 1\n"
            "float KiteReadInstanceCustomData(uint idx) {\n"
            "    if (idx < 4u) {\n"
            "        return (idx == 0u) ? g_KiteGraphCustomData.Data0.x\n"
            "             : (idx == 1u) ? g_KiteGraphCustomData.Data0.y\n"
            "             : (idx == 2u) ? g_KiteGraphCustomData.Data0.z\n"
            "                           : g_KiteGraphCustomData.Data0.w;\n"
            "    }\n"
            "    const uint hi = idx - 4u;\n"
            "    return (hi == 0u) ? g_KiteGraphCustomData.Data1.x\n"
            "         : (hi == 1u) ? g_KiteGraphCustomData.Data1.y\n"
            "         : (hi == 2u) ? g_KiteGraphCustomData.Data1.z\n"
            "                       : g_KiteGraphCustomData.Data1.w;\n"
            "}\n"
            "#endif\n";
    }

    bool EmitCustomUVFunctionHLSL(
        const MaterialGraphIR& ir,
        uint32_t customUVMask,
        const std::array<std::unordered_set<uint64_t>, 4>&,
        const std::unordered_set<uint64_t>& allCustomUVNodeIds,
        const MaterialNodeRegistry& definitions,
        const MaterialHLSLRegistry& lowerings,
        const std::map<std::string, std::string>& parameterSymbols,
        const std::unordered_map<uint64_t, MaterialHLSLTexture>& nodeTextures,
        const std::unordered_map<uint64_t, std::map<std::string, std::pair<std::string, std::string>>>& nodeNamedSlots,
        bool emitBindlessSpace9,
        bool emitBindlessCompute,
        uint32_t bindlessHeaderBytes,
        const std::string& computeParamLoads,
        std::ostringstream& declarations,
        std::set<std::string>& emittedCustomIncludes,
        std::set<std::string>& emittedCustomDeclKeys,
        std::string& outCustomUVFunction,
        MaterialGraphDiagnostic* outError) {
        if (outError) *outError = {};

        std::ostringstream uvStream;
        uvStream << "#ifndef KITE_MATERIAL_GRAPH_CUSTOM_UV_MASK\n"
                 << "#define KITE_MATERIAL_GRAPH_CUSTOM_UV_MASK " << customUVMask << "u\n"
                 << "#endif\n";
        if (emitBindlessCompute) {
            uvStream << "void KiteEvaluateCustomUVs(KiteWPOInput wpoIn, float time, uint mg_paramBase, "
                     << "out float2 outUV0, out float2 outUV1, out float2 outUV2, out float2 outUV3) {\n";
        } else {
            uvStream << "void KiteEvaluateCustomUVs(KiteWPOInput wpoIn, float time, "
                     << "out float2 outUV0, out float2 outUV1, out float2 outUV2, out float2 outUV3) {\n";
        }
        uvStream << "    outUV0 = wpoIn.TexCoord;\n"
                 << "    outUV1 = wpoIn.UV1;\n"
                 << "    outUV2 = float2(0.0, 0.0);\n"
                 << "    outUV3 = float2(0.0, 0.0);\n";

        if (customUVMask == 0u) {
            uvStream << "}\n";
            outCustomUVFunction = uvStream.str();
            return true;
        }

        bool customUVHasTex = false;
        const MaterialIRNode* outNodePtr = nullptr;
        for (const auto& node : ir.Nodes) {
            if (allCustomUVNodeIds.contains(node.ID) &&
                (nodeTextures.contains(node.ID) || nodeNamedSlots.contains(node.ID))) {
                customUVHasTex = true;
            }
            if (node.ID == ir.OutputNode) {
                outNodePtr = &node;
            }
        }
        if (emitBindlessSpace9 && !emitBindlessCompute && (customUVHasTex || !ir.Parameters.empty())) {
            uvStream << "    const uint mg_paramBase = g_KiteBindlessParamBase;\n";
        }
        if ((emitBindlessCompute || emitBindlessSpace9) && customUVHasTex) {
            EmitBindlessHeaderLoads(uvStream, bindlessHeaderBytes);
        }
        if (emitBindlessCompute || emitBindlessSpace9) {
            uvStream << computeParamLoads;
        }

        uvStream << "    float2 graphUV = wpoIn.TexCoord;\n"
                 << "    float  g_KiteGraphTime = time;\n"
                 << "    float3 g_KiteGraphWorldPos = wpoIn.WorldPos;\n"
                 << "    float3 g_KiteGraphLocalPos = wpoIn.LocalPos;\n"
                 << "    float3 g_KiteGraphWorldNormal = wpoIn.WorldNormal;\n"
                 << "    float4 g_KiteGraphWorldTangent = float4(1.0, 0.0, 0.0, 1.0);\n"
                 << "    float3 g_KiteGraphViewDir = normalize(wpoIn.CameraPos - wpoIn.WorldPos + float3(0.0, 0.0, 1e-5));\n"
                 << "    float4 g_KiteGraphVertexColor = wpoIn.VertexColor;\n"
                 << "    float2 g_KiteGraphUV1 = wpoIn.UV1;\n"
                 << "    float2 g_KiteGraphUV2 = float2(0.0, 0.0);\n"
                 << "    float2 g_KiteGraphUV3 = float2(0.0, 0.0);\n"
                 << "    float3 g_KiteGraphCameraPos = wpoIn.CameraPos;\n"
                 << "    float3 g_KiteGraphObjectPos = wpoIn.ObjectPos;\n"
                 << "    float4 g_KiteGraphObjectBounds = wpoIn.ObjectBounds;\n"
                 << "    float  g_KiteGraphInstanceRandom = wpoIn.InstanceRandom;\n";

        std::map<std::pair<uint64_t, std::string>, std::string> customOutputs;
        for (const auto& node : ir.Nodes) {
            if (!allCustomUVNodeIds.contains(node.ID) || node.ID == ir.OutputNode) continue;
            const auto* definition = definitions.Find(node.Type);
            const auto* lowering = lowerings.Find(node.Type);
            if (!definition || !lowering) {
                if (outError) {
                    *outError = {"MG_CUSTOM_UV_NODE",
                                 "Node '" + node.Type + "' missing definition or lowering in CustomizedUV",
                                 {}, node.ID, "CustomizedUV", "Lowering"};
                }
                return false;
            }
            std::map<std::string, std::string> nodeInputs;
            for (const auto& input : node.Inputs) {
                std::string expr;
                if (input.Connection) {
                    const auto found = customOutputs.find({input.Connection->NodeID, input.Connection->Pin});
                    if (found == customOutputs.end()) {
                        if (node.Type == "MakeMaterialAttributes" || node.Type == "SetMaterialAttributes" ||
                            node.Type == "FoliageWindBend") {
                            expr = input.Default
                                ? FormatCustomScalarBroadcast(*input.Default)
                                : MaterialGraphInternal::FormatHLSLScalarBroadcast(input.Type, 0.0f);
                        } else {
                            if (outError) {
                                *outError = {"MG_CUSTOM_UV_INPUT",
                                             "CustomizedUV input is unavailable in topological order",
                                             {}, node.ID, input.Name, "Lowering"};
                            }
                            return false;
                        }
                    } else {
                        expr = found->second;
                        if (input.Conversion == MaterialInputConversion::ScalarSplat) {
                            expr = SplatScalarIfNeeded(expr, input.Type);
                        }
                    }
                } else if (IsMaterialTextureObjectType(input.Type) || !input.Default.has_value()) {
                    expr = "";
                } else {
                    expr = FormatCustomScalarBroadcast(*input.Default);
                }
                nodeInputs.emplace(input.Name, std::move(expr));
            }

            std::optional<MaterialHLSLTexture> texOpt;
            if (auto texIt = nodeTextures.find(node.ID); texIt != nodeTextures.end()) {
                texOpt = texIt->second;
            }
            const std::map<std::string, std::pair<std::string, std::string>>* namedSlots = nullptr;
            if (auto nsIt = nodeNamedSlots.find(node.ID); nsIt != nodeNamedSlots.end()) {
                namedSlots = &nsIt->second;
            }
            const std::string tempName = "mg_cuv_n" + std::to_string(node.ID) + "_temp";
            MaterialHLSLNodeContext ctx{
                node, *definition, nodeInputs, parameterSymbols,
                texOpt ? &texOpt->TextureSymbol : nullptr,
                texOpt ? &texOpt->SamplerSymbol : nullptr,
                tempName,
                (emitBindlessSpace9 || emitBindlessCompute),
                texOpt ? texOpt->Binding : 0u,
                emitBindlessCompute,
                nullptr,
                namedSlots
            };
            ctx.IsWPOStage = true;
            MaterialHLSLNodeEmission emission;
            MaterialGraphDiagnostic diag;
            if (!lowering->Emit(ctx, emission, diag)) {
                if (outError) {
                    if (diag.Code.empty()) diag.Code = "MG_CUSTOM_UV_EMIT";
                    if (diag.Message.empty()) diag.Message = "Registered node lowering failed in CustomizedUV";
                    if (!diag.NodeID) diag.NodeID = node.ID;
                    *outError = std::move(diag);
                }
                return false;
            }
            for (const auto& inc : emission.Includes) {
                if (emittedCustomIncludes.insert(inc).second) {
                    declarations << "#include \"" << inc << "\"\n";
                }
            }
            if (!emission.Declarations.empty()) {
                const std::string declKey = emission.DeclarationKey.empty()
                    ? ("cuv_decl_" + std::to_string(node.ID))
                    : emission.DeclarationKey;
                if (emittedCustomDeclKeys.insert(declKey).second) {
                    declarations << emission.Declarations;
                    if (emission.Declarations.back() != '\n') declarations << '\n';
                }
            }
            uvStream << emission.Statements;
            if (!emission.Statements.empty() && emission.Statements.back() != '\n') uvStream << '\n';
            for (const auto& [name, type] : node.Outputs) {
                const auto exprIt = emission.Outputs.find(name);
                if (exprIt == emission.Outputs.end() || exprIt->second.empty()) {
                    if (outError) {
                        *outError = {"MG_CUSTOM_UV_OUTPUT",
                                     "Missing CustomizedUV lowering output expression",
                                     {}, node.ID, name, "Lowering"};
                    }
                    return false;
                }
                if (IsMaterialTextureObjectType(type)) {
                    customOutputs.emplace(std::pair{node.ID, name}, exprIt->second);
                    continue;
                }
                const std::string sym = "mg_cuv_n" + std::to_string(node.ID) + "_o" + std::to_string(customOutputs.size());
                const std::string typeStr = MaterialGraphInternal::HLSLTypeName(type);
                if (typeStr.empty()) {
                    if (outError) *outError = {"MG_HLSL_TYPE", "Unsupported numeric type", {}, node.ID, name, "Lowering"};
                    return false;
                }
                uvStream << "    " << typeStr << ' ' << sym << " = " << exprIt->second << ";\n";
                customOutputs.emplace(std::pair{node.ID, name}, sym);
            }
        }

        if (outNodePtr) {
            for (const auto& pin : outNodePtr->Inputs) {
                uint32_t ch = 0u;
                if (!IsCustomUVPinName(pin.Name, ch) || !pin.Connection) continue;
                std::string expr = customOutputs.at({pin.Connection->NodeID, pin.Connection->Pin});
                if (pin.Conversion == MaterialInputConversion::ScalarSplat) {
                    expr = SplatScalarIfNeeded(expr, MaterialValueType::Float2);
                }
                uvStream << "    outUV" << ch << " = " << expr << ";\n";
            }
        }
        uvStream << "}\n";
        outCustomUVFunction = uvStream.str();
        return true;
    }

} // namespace Kite
