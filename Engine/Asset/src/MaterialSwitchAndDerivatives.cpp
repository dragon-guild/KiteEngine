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

#include <Kite/MaterialSwitchAndDerivatives.hpp>
#include "MaterialGraphInternal.hpp"

#include <algorithm>
#include <unordered_set>

namespace Kite {
namespace {
    MaterialNodePinDefinition MakeInputPin(std::string name, MaterialValueType type, float scalar) {
        if (type == MaterialValueType::MaterialAttributes || IsMaterialTextureObjectType(type)) {
            return {std::move(name), type, MaterialValue{type, {}}};
        }
        return {std::move(name), type, MaterialValue{type, std::vector<float>(MaterialGraphInternal::Width(type), scalar)}};
    }

    MaterialNodePinDefinition MakeOptionalInputPin(std::string name, MaterialValueType type) {
        return {std::move(name), type, std::nullopt};
    }

    std::string FindStringProperty(const std::vector<std::pair<std::string, MaterialNodePropertyValue>>& properties,
                                   std::string_view key,
                                   std::string_view fallback) {
        for (const auto& [name, val] : properties) {
            if (name == key) {
                if (const auto* s = std::get_if<std::string>(&val)) {
                    return *s;
                }
            }
        }
        return std::string(fallback);
    }

    bool NodeHasPinValue(const MaterialIRNode& node, std::string_view pinName) {
        for (const auto& pin : node.Inputs) {
            if (pin.Name == pinName) {
                return pin.Connection.has_value() || pin.Default.has_value();
            }
        }
        return false;
    }

    bool QualitySwitchLowering(const MaterialHLSLNodeContext& context,
                               MaterialHLSLNodeEmission& output,
                               MaterialGraphDiagnostic&) {
        const std::string activePin = ResolveQualitySwitchActivePin(
            context.Node.Properties,
            [&](std::string_view pinName) { return NodeHasPinValue(context.Node, pinName); });
        output.Outputs["result"] = context.Inputs.at(activePin);
        output.CompilerKeyContribution = "QualitySwitch=" + activePin;
        return true;
    }

    bool ShadingPathSwitchLowering(const MaterialHLSLNodeContext& context,
                                   MaterialHLSLNodeEmission& output,
                                   MaterialGraphDiagnostic&) {
        const std::string activePin = ResolveShadingPathSwitchActivePin(
            context.Node.Properties,
            [&](std::string_view pinName) { return NodeHasPinValue(context.Node, pinName); });
        output.Outputs["result"] = context.Inputs.at(activePin);
        output.CompilerKeyContribution = "ShadingPathSwitch=" + activePin;
        return true;
    }

    bool DDXLowering(const MaterialHLSLNodeContext& context,
                     MaterialHLSLNodeEmission& output,
                     MaterialGraphDiagnostic& diag) {
        if (context.UseBindlessCompute) {
            diag.Code = "MG_HLSL_DERIVATIVE_ROUTE";
            diag.Message = "DDX VisBuffer compute lowering must go through EmitComputeDerivativeNodeHLSL";
            return false;
        }
        output.Outputs["result"] = "ddx(" + context.Inputs.at("value") + ")";
        return true;
    }

    bool DDYLowering(const MaterialHLSLNodeContext& context,
                     MaterialHLSLNodeEmission& output,
                     MaterialGraphDiagnostic& diag) {
        if (context.UseBindlessCompute) {
            diag.Code = "MG_HLSL_DERIVATIVE_ROUTE";
            diag.Message = "DDY VisBuffer compute lowering must go through EmitComputeDerivativeNodeHLSL";
            return false;
        }
        output.Outputs["result"] = "ddy(" + context.Inputs.at("value") + ")";
        return true;
    }

    bool ApplySwitchPropertyOnDoc(MaterialGraphDocument& result,
                                  std::string_view nodeType,
                                  std::string_view propName,
                                  std::string_view newVal,
                                  bool onlyWhenDefault) {
        bool anyModified = false;
        for (auto& node : result.Nodes) {
            if (node.Type != nodeType) continue;
            bool found = false;
            for (auto& prop : node.Properties) {
                if (prop.Name == propName) {
                    found = true;
                    const auto* cur = std::get_if<std::string>(&prop.Value);
                    if (!onlyWhenDefault || !cur || cur->empty() || *cur == "Default") {
                        prop.Value = std::string(newVal);
                        anyModified = true;
                    }
                    break;
                }
            }
            if (!found) {
                node.Properties.push_back({std::string(propName), std::string(newVal), {}});
                anyModified = true;
            }
        }
        return anyModified;
    }

} // namespace

    bool IsValidMaterialQualityLevel(std::string_view qualityLevel) {
        return qualityLevel == "Default" || qualityLevel == "Low" ||
               qualityLevel == "Medium" || qualityLevel == "High" ||
               qualityLevel == "Ultra";
    }

    bool IsValidMaterialShadingPath(std::string_view shadingPath) {
        return shadingPath == "Default" || shadingPath == "Forward" ||
               shadingPath == "Visibility" || shadingPath == "Decal" ||
               shadingPath == "Preview";
    }

    std::string ResolveQualitySwitchActivePin(
        const std::vector<std::pair<std::string, MaterialNodePropertyValue>>& properties,
        const std::function<bool(std::string_view)>& hasPinValue) {
        const std::string tier = FindStringProperty(properties, "activeQuality", "Default");
        if ((tier == "Low" || tier == "Medium" || tier == "High" || tier == "Ultra") &&
            hasPinValue && hasPinValue(tier)) {
            return tier;
        }
        return "Default";
    }

    std::string ResolveShadingPathSwitchActivePin(
        const std::vector<std::pair<std::string, MaterialNodePropertyValue>>& properties,
        const std::function<bool(std::string_view)>& hasPinValue) {
        const std::string path = FindStringProperty(properties, "activeShadingPath", "Default");
        if ((path == "Forward" || path == "Visibility" || path == "Decal" || path == "Preview") &&
            hasPinValue && hasPinValue(path)) {
            return path;
        }
        return "Default";
    }

    void RegisterSwitchAndDerivativeMaterialNodes(MaterialNodeRegistry& registry) {
        const std::array types{
            MaterialValueType::Float,
            MaterialValueType::Float2,
            MaterialValueType::Float3,
            MaterialValueType::Float4
        };
        const std::array objTypes{
            MaterialValueType::Texture2D,
            MaterialValueType::Texture2DArray,
            MaterialValueType::TextureCube,
            MaterialValueType::Texture3D
        };

        // QualitySwitch: Default, Low, Medium, High, Ultra -> result
        {
            MaterialNodeDefinition nodeDef;
            nodeDef.Type = "QualitySwitch";
            MaterialNodePropertyDefinition activeProp{};
            activeProp.Name = "activeQuality";
            activeProp.Kind = MaterialPropertyKind::String;
            activeProp.Required = false;
            activeProp.Default = std::string("Default");
            activeProp.AllowedStrings = {"Default", "Low", "Medium", "High", "Ultra"};
            activeProp.DiagnosticCode = "MG_PROPERTY";
            nodeDef.Properties = {std::move(activeProp)};

            for (auto t : types) {
                nodeDef.Signatures.push_back({
                    {
                        MakeInputPin("Default", t, 0.0f),
                        MakeOptionalInputPin("Low", t),
                        MakeOptionalInputPin("Medium", t),
                        MakeOptionalInputPin("High", t),
                        MakeOptionalInputPin("Ultra", t)
                    },
                    {{"result", t, {}}}
                });
            }
            nodeDef.Signatures.push_back({
                {
                    MakeInputPin("Default", MaterialValueType::MaterialAttributes, 0.0f),
                    MakeOptionalInputPin("Low", MaterialValueType::MaterialAttributes),
                    MakeOptionalInputPin("Medium", MaterialValueType::MaterialAttributes),
                    MakeOptionalInputPin("High", MaterialValueType::MaterialAttributes),
                    MakeOptionalInputPin("Ultra", MaterialValueType::MaterialAttributes)
                },
                {{"result", MaterialValueType::MaterialAttributes, {}}}
            });
            for (auto ot : objTypes) {
                nodeDef.Signatures.push_back({
                    {
                        MakeOptionalInputPin("Default", ot),
                        MakeOptionalInputPin("Low", ot),
                        MakeOptionalInputPin("Medium", ot),
                        MakeOptionalInputPin("High", ot),
                        MakeOptionalInputPin("Ultra", ot)
                    },
                    {{"result", ot, {}}}
                });
            }
            MaterialGraphDiagnostic err;
            (void)registry.Register(std::move(nodeDef), &err);
        }

        // ShadingPathSwitch: Default, Forward, Visibility, Decal, Preview -> result
        {
            MaterialNodeDefinition nodeDef;
            nodeDef.Type = "ShadingPathSwitch";
            MaterialNodePropertyDefinition activeProp{};
            activeProp.Name = "activeShadingPath";
            activeProp.Kind = MaterialPropertyKind::String;
            activeProp.Required = false;
            activeProp.Default = std::string("Default");
            activeProp.AllowedStrings = {"Default", "Forward", "Visibility", "Decal", "Preview"};
            activeProp.DiagnosticCode = "MG_PROPERTY";
            nodeDef.Properties = {std::move(activeProp)};

            for (auto t : types) {
                nodeDef.Signatures.push_back({
                    {
                        MakeInputPin("Default", t, 0.0f),
                        MakeOptionalInputPin("Forward", t),
                        MakeOptionalInputPin("Visibility", t),
                        MakeOptionalInputPin("Decal", t),
                        MakeOptionalInputPin("Preview", t)
                    },
                    {{"result", t, {}}}
                });
            }
            nodeDef.Signatures.push_back({
                {
                    MakeInputPin("Default", MaterialValueType::MaterialAttributes, 0.0f),
                    MakeOptionalInputPin("Forward", MaterialValueType::MaterialAttributes),
                    MakeOptionalInputPin("Visibility", MaterialValueType::MaterialAttributes),
                    MakeOptionalInputPin("Decal", MaterialValueType::MaterialAttributes),
                    MakeOptionalInputPin("Preview", MaterialValueType::MaterialAttributes)
                },
                {{"result", MaterialValueType::MaterialAttributes, {}}}
            });
            for (auto ot : objTypes) {
                nodeDef.Signatures.push_back({
                    {
                        MakeOptionalInputPin("Default", ot),
                        MakeOptionalInputPin("Forward", ot),
                        MakeOptionalInputPin("Visibility", ot),
                        MakeOptionalInputPin("Decal", ot),
                        MakeOptionalInputPin("Preview", ot)
                    },
                    {{"result", ot, {}}}
                });
            }
            MaterialGraphDiagnostic err;
            (void)registry.Register(std::move(nodeDef), &err);
        }

        // DDX / DDY analytic screen-space derivatives
        for (const char* derivType : {"DDX", "DDY"}) {
            MaterialNodeDefinition nodeDef;
            nodeDef.Type = derivType;
            for (auto t : types) {
                nodeDef.Signatures.push_back({
                    {MakeInputPin("value", t, 0.0f)},
                    {{"result", t, {}}}
                });
            }
            MaterialGraphDiagnostic err;
            (void)registry.Register(std::move(nodeDef), &err);
        }
    }

    void RegisterSwitchAndDerivativeMaterialLowerings(MaterialHLSLRegistry& registry) {
        MaterialGraphDiagnostic err;
        (void)registry.Register({"QualitySwitch", 1, 1, QualitySwitchLowering}, &err);
        (void)registry.Register({"ShadingPathSwitch", 1, 1, ShadingPathSwitchLowering}, &err);
        (void)registry.Register({"DDX", 1, 1, DDXLowering}, &err);
        (void)registry.Register({"DDY", 1, 1, DDYLowering}, &err);
    }

    MaterialGraphDocument MaterialGraph::ApplyQualityOverride(
        const MaterialGraphDocument& document,
        std::string_view qualityTier) {
        MaterialGraphDocument result = document;
        if (!IsValidMaterialQualityLevel(qualityTier)) {
            return result;
        }
        (void)ApplySwitchPropertyOnDoc(result, "QualitySwitch", "activeQuality", qualityTier, false);
        return result;
    }

    MaterialGraphDocument MaterialGraph::ApplyShadingPathOverride(
        const MaterialGraphDocument& document,
        std::string_view shadingPath,
        bool onlyWhenDefault) {
        MaterialGraphDocument result = document;
        if (!IsValidMaterialShadingPath(shadingPath)) {
            return result;
        }
        (void)ApplySwitchPropertyOnDoc(result, "ShadingPathSwitch", "activeShadingPath", shadingPath, onlyWhenDefault);
        return result;
    }

    bool EmitComputeDerivativeNodeHLSL(
        const MaterialGraphIR& ir,
        const MaterialIRNode& node,
        const MaterialNodeRegistry& definitions,
        const MaterialHLSLRegistry& lowerings,
        const std::map<std::string, std::string>& parameterSymbols,
        const std::unordered_map<uint64_t, MaterialHLSLTexture>& nodeTextures,
        const std::unordered_map<uint64_t, std::map<std::string, std::pair<std::string, std::string>>>& nodeNamedSlots,
        const std::map<std::pair<uint64_t, std::string>, std::pair<std::string, std::string>>& outputUVGrads,
        const std::map<std::pair<uint64_t, std::string>, std::string>& centerOutputs,
        const std::string& centerValueExpr,
        const std::string& nodeTemp,
        bool emitBindlessSpace9,
        MaterialHLSLSource& source,
        std::ostringstream& functionStream,
        std::string& outResultSymbol,
        MaterialGraphDiagnostic* outError) {
        if (outError) *outError = {};
        if (node.Outputs.empty() || node.Inputs.empty()) {
            if (outError) {
                *outError = {"MG_HLSL_OUTPUT", "Derivative node missing input/output pin", {}, node.ID, {}, "Lowering"};
            }
            return false;
        }

        const MaterialValueType outType = node.Outputs[0].second;
        const std::string hlslType = MaterialGraphInternal::HLSLTypeName(outType);
        const std::string zeroLit = MaterialGraphInternal::FormatHLSLScalarBroadcast(outType, 0.0f);
        if (hlslType.empty() || zeroLit.empty()) {
            if (outError) {
                *outError = {"MG_HLSL_TYPE", "Unsupported type on DDX/DDY node", {}, node.ID, {}, "Lowering"};
            }
            return false;
        }

        source.UsesComputeDerivatives = true;
        ++source.ComputeDerivativeNodeCount;

        const MaterialIRInput& valInput = node.Inputs[0];
        if (!valInput.Connection.has_value()) {
            functionStream << "    " << hlslType << ' ' << nodeTemp << " = " << zeroLit << ";\n";
            outResultSymbol = nodeTemp;
            return true;
        }

        // Collect transitive upstream nodes feeding valInput in topological IR order.
        std::unordered_map<uint64_t, const MaterialIRNode*> nodeById;
        nodeById.reserve(ir.Nodes.size());
        for (const auto& irNode : ir.Nodes) {
            nodeById.emplace(irNode.ID, &irNode);
        }

        std::unordered_set<uint64_t> ancestorSet;
        std::vector<uint64_t> stack{valInput.Connection->NodeID};
        while (!stack.empty()) {
            const uint64_t curId = stack.back();
            stack.pop_back();
            if (!ancestorSet.insert(curId).second) continue;
            auto it = nodeById.find(curId);
            if (it == nodeById.end()) continue;
            const MaterialIRNode& cur = *it->second;
            // Second-order DDX/DDY across linear attribute steps evaluates to zero;
            // do not unroll nested derivative blocks exponentially.
            if (cur.Type == "DDX" || cur.Type == "DDY") continue;
            for (const auto& in : cur.Inputs) {
                if (in.Connection.has_value()) {
                    stack.push_back(in.Connection->NodeID);
                }
            }
        }

        std::vector<const MaterialIRNode*> orderedAncestors;
        orderedAncestors.reserve(ancestorSet.size());
        for (const auto& irNode : ir.Nodes) {
            if (ancestorSet.contains(irNode.ID)) {
                orderedAncestors.push_back(&irNode);
            }
        }
        source.ComputeDerivativeAncestorEvalCount += static_cast<uint32_t>(orderedAncestors.size());

        const bool isX = (node.Type == "DDX");
        const char* uvStep = isX ? "graphUVdx" : "graphUVdy";
        const char* wpStep = isX ? "g_KiteGraphWorldPosDX" : "g_KiteGraphWorldPosDY";
        const char* lpStep = isX ? "g_KiteGraphLocalPosDX" : "g_KiteGraphLocalPosDY";
        const char* wnStep = isX ? "g_KiteGraphWorldNormalDX" : "g_KiteGraphWorldNormalDY";
        const char* vcStep = isX ? "g_KiteGraphVertexColorDX" : "g_KiteGraphVertexColorDY";
        const char* uv1Step = isX ? "g_KiteGraphUV1DX" : "g_KiteGraphUV1DY";
        const char* uv2Step = isX ? "g_KiteGraphUV2DX" : "g_KiteGraphUV2DY";
        const char* uv3Step = isX ? "g_KiteGraphUV3DX" : "g_KiteGraphUV3DY";
        const char* spStep = isX ? "g_KiteGraphScreenPosDX" : "g_KiteGraphScreenPosDY";
        const char* pdStep = isX ? "g_KiteGraphPixelDepthDX" : "g_KiteGraphPixelDepthDY";

        functionStream << "    " << hlslType << ' ' << nodeTemp << ";\n";
        functionStream << "    {\n"
                       << "        const float2 mg_sv_uv = graphUV; graphUV = mg_sv_uv + (" << uvStep << ");\n"
                       << "        const float3 mg_sv_wp = g_KiteGraphWorldPos; g_KiteGraphWorldPos = mg_sv_wp + (" << wpStep << ");\n"
                       << "        const float3 mg_sv_lp = g_KiteGraphLocalPos; g_KiteGraphLocalPos = mg_sv_lp + (" << lpStep << ");\n"
                       << "        const float3 mg_sv_wn = g_KiteGraphWorldNormal; g_KiteGraphWorldNormal = KiteSafeNormal(mg_sv_wn + (" << wnStep << "), mg_sv_wn);\n"
                       << "        const float3 mg_sv_vd = g_KiteGraphViewDir; g_KiteGraphViewDir = KiteSafeNormal(g_KiteGraphCameraPos - g_KiteGraphWorldPos, g_KiteGraphWorldNormal);\n"
                       << "        const float4 mg_sv_vc = g_KiteGraphVertexColor; g_KiteGraphVertexColor = mg_sv_vc + (" << vcStep << ");\n"
                       << "        const float2 mg_sv_uv1 = g_KiteGraphUV1; g_KiteGraphUV1 = mg_sv_uv1 + (" << uv1Step << ");\n"
                       << "        const float2 mg_sv_uv2 = g_KiteGraphUV2; g_KiteGraphUV2 = mg_sv_uv2 + (" << uv2Step << ");\n"
                       << "        const float2 mg_sv_uv3 = g_KiteGraphUV3; g_KiteGraphUV3 = mg_sv_uv3 + (" << uv3Step << ");\n"
                       << "        const float4 mg_sv_sp = g_KiteGraphScreenPos; g_KiteGraphScreenPos = mg_sv_sp + (" << spStep << ");\n"
                       << "        const float  mg_sv_pd = g_KiteGraphPixelDepth; g_KiteGraphPixelDepth = mg_sv_pd + (" << pdStep << ");\n";

        std::map<std::pair<uint64_t, std::string>, std::string> neighborOutputs = centerOutputs;
        const std::string blockPrefix = "mg_d" + std::to_string(node.ID);
        size_t ancOutCounter = 0u;

        for (const auto* anc : orderedAncestors) {
            if (anc->Type == "DDX" || anc->Type == "DDY") {
                for (const auto& [outName, ancOutType] : anc->Outputs) {
                    const std::string sym = blockPrefix + "_n" + std::to_string(anc->ID) + "_z";
                    const std::string ancZero = MaterialGraphInternal::FormatHLSLScalarBroadcast(ancOutType, 0.0f);
                    functionStream << "        " << MaterialGraphInternal::HLSLTypeName(ancOutType) << ' ' << sym
                                   << " = " << (ancZero.empty() ? "0.0" : ancZero) << ";\n";
                    neighborOutputs[{anc->ID, outName}] = sym;
                }
                continue;
            }

            const auto* ancDef = definitions.Find(anc->Type);
            const auto* ancLow = lowerings.Find(anc->Type);
            if (!ancDef || !ancLow) {
                if (outError) {
                    *outError = {"MG_HLSL_NODE", "Ancestor node missing definition/lowering in derivative block", {}, anc->ID, {}, "Lowering"};
                }
                return false;
            }

            std::map<std::string, std::string> ancInputs;
            std::map<std::string, std::pair<std::string, std::string>> ancInputUVGrads;
            for (const auto& in : anc->Inputs) {
                std::string expr;
                if (in.Connection) {
                    auto outIt = neighborOutputs.find({in.Connection->NodeID, in.Connection->Pin});
                    if (outIt == neighborOutputs.end()) {
                        if (outError) {
                            *outError = {"MG_HLSL_INPUT", "Missing neighbor input during derivative evaluation", {}, anc->ID, in.Name, "Lowering"};
                        }
                        return false;
                    }
                    expr = outIt->second;
                    if (auto gIt = outputUVGrads.find({in.Connection->NodeID, in.Connection->Pin}); gIt != outputUVGrads.end()) {
                        ancInputUVGrads.emplace(in.Name, gIt->second);
                    }
                    if (in.Conversion == MaterialInputConversion::ScalarSplat) {
                        std::string comps;
                        for (size_t i = 0; i < MaterialGraphInternal::Width(in.Type); ++i) {
                            if (i) comps += ", ";
                            comps += expr;
                        }
                        expr = MaterialGraphInternal::HLSLTypeName(in.Type) + '(' + comps + ')';
                    }
                } else if (IsMaterialTextureObjectType(in.Type) || !in.Default.has_value()) {
                    expr.clear();
                } else {
                    expr = MaterialGraphInternal::FormatHLSLLiteral(*in.Default);
                }
                ancInputs.emplace(in.Name, std::move(expr));
            }

            std::optional<MaterialHLSLTexture> texOpt;
            if (auto tIt = nodeTextures.find(anc->ID); tIt != nodeTextures.end()) {
                texOpt = tIt->second;
            }
            const std::map<std::string, std::pair<std::string, std::string>>* ancNamedSlots = nullptr;
            if (auto nsIt = nodeNamedSlots.find(anc->ID); nsIt != nodeNamedSlots.end()) {
                ancNamedSlots = &nsIt->second;
            }

            const std::string ancTemp = blockPrefix + "_n" + std::to_string(anc->ID) + "_temp";
            MaterialHLSLNodeContext ancCtx{
                *anc, *ancDef, ancInputs, parameterSymbols,
                texOpt ? &texOpt->TextureSymbol : nullptr,
                texOpt ? &texOpt->SamplerSymbol : nullptr,
                ancTemp,
                emitBindlessSpace9,
                texOpt ? texOpt->Binding : 0u,
                true,
                &ancInputUVGrads,
                ancNamedSlots
            };
            MaterialHLSLNodeEmission ancEmission;
            MaterialGraphDiagnostic ancDiag;
            if (!ancLow->Emit(ancCtx, ancEmission, ancDiag)) {
                if (outError) {
                    *outError = ancDiag;
                    if (!outError->NodeID) outError->NodeID = anc->ID;
                }
                return false;
            }
            functionStream << ancEmission.Statements;
            if (!ancEmission.Statements.empty() && ancEmission.Statements.back() != '\n') {
                functionStream << '\n';
            }
            for (const auto& [outName, ancOutType] : anc->Outputs) {
                const auto exprIt = ancEmission.Outputs.find(outName);
                if (exprIt == ancEmission.Outputs.end() || exprIt->second.empty()) {
                    if (outError) {
                        *outError = {"MG_HLSL_OUTPUT", "Missing ancestor output expression in derivative block", {}, anc->ID, outName, "Lowering"};
                    }
                    return false;
                }
                if (IsMaterialTextureObjectType(ancOutType)) {
                    neighborOutputs[{anc->ID, outName}] = exprIt->second;
                    continue;
                }
                const std::string ancSym = blockPrefix + "_n" + std::to_string(anc->ID) + "_o" + std::to_string(ancOutCounter++);
                functionStream << "        " << MaterialGraphInternal::HLSLTypeName(ancOutType) << ' ' << ancSym
                               << " = " << exprIt->second << ";\n";
                neighborOutputs[{anc->ID, outName}] = ancSym;
            }
        }

        auto finalIt = neighborOutputs.find({valInput.Connection->NodeID, valInput.Connection->Pin});
        if (finalIt == neighborOutputs.end()) {
            if (outError) {
                *outError = {"MG_HLSL_INPUT", "Neighbor value expression missing after derivative expansion", {}, node.ID, "value", "Lowering"};
            }
            return false;
        }
        std::string neighborExpr = finalIt->second;
        if (valInput.Conversion == MaterialInputConversion::ScalarSplat) {
            std::string comps;
            for (size_t i = 0; i < MaterialGraphInternal::Width(valInput.Type); ++i) {
                if (i) comps += ", ";
                comps += neighborExpr;
            }
            neighborExpr = MaterialGraphInternal::HLSLTypeName(valInput.Type) + '(' + comps + ')';
        }

        functionStream << "        " << nodeTemp << " = (" << neighborExpr << ") - (" << centerValueExpr << ");\n"
                       << "        graphUV = mg_sv_uv;\n"
                       << "        g_KiteGraphWorldPos = mg_sv_wp;\n"
                       << "        g_KiteGraphLocalPos = mg_sv_lp;\n"
                       << "        g_KiteGraphWorldNormal = mg_sv_wn;\n"
                       << "        g_KiteGraphViewDir = mg_sv_vd;\n"
                       << "        g_KiteGraphVertexColor = mg_sv_vc;\n"
                       << "        g_KiteGraphUV1 = mg_sv_uv1;\n"
                       << "        g_KiteGraphUV2 = mg_sv_uv2;\n"
                       << "        g_KiteGraphUV3 = mg_sv_uv3;\n"
                       << "        g_KiteGraphScreenPos = mg_sv_sp;\n"
                       << "        g_KiteGraphPixelDepth = mg_sv_pd;\n"
                       << "    }\n";

        outResultSymbol = nodeTemp;
        return true;
    }
}
