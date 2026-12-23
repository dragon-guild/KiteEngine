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

#include <Kite/MaterialShadingModelFromExpression.hpp>

#include <algorithm>
#include <cctype>
#include <set>
#include <sstream>
#include <stdexcept>
#include <vector>

namespace Kite {
namespace {

    std::string ToAsciiLower(std::string_view s) {
        std::string out(s);
        for (char& c : out) {
            c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        }
        return out;
    }

    std::string ResolveShadingModelProperty(const std::vector<std::pair<std::string, MaterialNodePropertyValue>>& props) {
        for (const auto& [name, val] : props) {
            if (name != "model") continue;
            if (const auto* s = std::get_if<std::string>(&val)) {
                return *s;
            }
        }
        return "DefaultLit";
    }

    bool EmitShadingModelIdNode(const MaterialHLSLNodeContext& ctx,
                                MaterialHLSLNodeEmission& out,
                                MaterialGraphDiagnostic& diag) {
        const std::string modelName = ResolveShadingModelProperty(ctx.Node.Properties);
        uint32_t modelId = 0u;
        if (!TryMapShadingModelNameToGBufferId(modelName, modelId)) {
            diag = {"MG_SHADING_MODEL_NAME",
                    "Unsupported shading model in ShadingModelId node: " + modelName,
                    {},
                    ctx.Node.ID,
                    "model",
                    "Lowering"};
            return false;
        }
        out.Outputs["id"] = std::to_string(modelId) + ".0";
        out.CompilerKeyContribution = "ShadingModelId=" + std::to_string(modelId);
        return true;
    }

    bool SetDiag(MaterialGraphDiagnostic* outError,
                 std::string code,
                 std::string msg,
                 const AssetSourceLocation& src = {},
                 uint64_t nodeId = 0u,
                 std::string pin = {}) {
        if (outError) {
            *outError = {std::move(code), std::move(msg), src, nodeId, std::move(pin), "Validation"};
        }
        return false;
    }

} // namespace

    bool TryMapShadingModelNameToGBufferId(std::string_view name, uint32_t& outModelId) {
        const std::string lower = ToAsciiLower(name);
        if (lower == "defaultlit" || lower == "standardpbr") {
            outModelId = 1u;
            return true;
        }
        if (lower == "clearcoat" || lower == "clearcoataniso") {
            outModelId = 2u;
            return true;
        }
        if (lower == "cloth" || lower == "sheen") {
            outModelId = 3u;
            return true;
        }
        if (lower == "twosidedfoliage") {
            outModelId = 4u;
            return true;
        }
        if (lower == "subsurfaceprofile" || lower == "subsurface") {
            outModelId = 6u;
            return true;
        }
        if (lower == "eye") {
            outModelId = 7u;
            return true;
        }
        if (lower == "hair") {
            outModelId = 8u;
            return true;
        }
        return false;
    }

    bool ValidateFromExpressionDocument(const MaterialGraphDocument& doc,
                                        MaterialGraphDiagnostic* outError) {
        const MaterialGraphNode* outputNode = nullptr;
        for (const auto& node : doc.Nodes) {
            if (node.Type == "PBRMasterOutput") {
                outputNode = &node;
                break;
            }
        }

        const bool isFromExpression = (doc.ShadingModel == "FromExpression");
        if (!isFromExpression) {
            if (!doc.ShadingModels.empty()) {
                return SetDiag(outError,
                               "MG_SHADING_MODEL_LIST",
                               "ShadingModels list is only valid when shadingModel = FromExpression",
                               doc.Source);
            }
            if (outputNode) {
                for (const auto& pin : outputNode->Inputs) {
                    if (pin.Name == "ShadingModel") {
                        return SetDiag(outError,
                                       "MG_SHADING_MODEL_PIN",
                                       "ShadingModel input pin on PBRMasterOutput requires shadingModel = FromExpression",
                                       pin.Source,
                                       outputNode->ID,
                                       pin.Name);
                    }
                }
            }
            return true;
        }

        if (doc.ShadingModels.empty()) {
            return SetDiag(outError,
                           "MG_SHADING_MODEL_LIST",
                           "FromExpression shadingModel requires at least 1 entry in ShadingModels",
                           doc.Source);
        }
        if (doc.ShadingModels.size() > kMaxFromExpressionShadingModels) {
            return SetDiag(outError,
                           "MG_SHADING_MODEL_COUNT",
                           "FromExpression shadingModel allows at most 4 declared shading models",
                           doc.Source);
        }

        std::set<uint32_t> seenModelIds;
        for (const auto& modelName : doc.ShadingModels) {
            uint32_t id = 0u;
            if (!TryMapShadingModelNameToGBufferId(modelName, id)) {
                return SetDiag(outError,
                               "MG_SHADING_MODEL_NAME",
                               "Unsupported shading model in FromExpression ShadingModels: " + modelName,
                               doc.Source);
            }
            if (!seenModelIds.insert(id).second) {
                return SetDiag(outError,
                               "MG_SHADING_MODEL_DUPLICATE",
                               "Duplicate shading model in FromExpression ShadingModels: " + modelName,
                               doc.Source);
            }
        }

        if (outputNode) {
            const MaterialGraphPin* shadingPin = nullptr;
            for (const auto& pin : outputNode->Inputs) {
                if (pin.Name == "ShadingModel") {
                    shadingPin = &pin;
                    break;
                }
            }
            if (!shadingPin) {
                return SetDiag(outError,
                               "MG_SHADING_MODEL_PIN",
                               "FromExpression shadingModel requires a ShadingModel (Float) input pin on PBRMasterOutput",
                               outputNode->Source,
                               outputNode->ID,
                               "ShadingModel");
            }
            if (shadingPin->Type != MaterialValueType::Float) {
                return SetDiag(outError,
                               "MG_SHADING_MODEL_PIN",
                               "ShadingModel input pin on PBRMasterOutput must have type Float",
                               shadingPin->Source,
                               outputNode->ID,
                               shadingPin->Name);
            }
        }
        return true;
    }

    bool EmitFromExpressionShadingModelHLSL(const MaterialGraphIR& ir,
                                            const std::string& rawExpr,
                                            std::string& outHLSL,
                                            MaterialGraphDiagnostic* outError) {
        outHLSL.clear();
        if (ir.ShadingModel != "FromExpression") {
            return true;
        }
        if (ir.ShadingModels.empty() || ir.ShadingModels.size() > kMaxFromExpressionShadingModels) {
            return SetDiag(outError,
                           "MG_SHADING_MODEL_COUNT",
                           "FromExpression lowering requires 1..4 declared shading models");
        }

        std::vector<uint32_t> modelIds;
        modelIds.reserve(ir.ShadingModels.size());
        std::set<uint32_t> seen;
        for (const auto& modelName : ir.ShadingModels) {
            uint32_t id = 0u;
            if (!TryMapShadingModelNameToGBufferId(modelName, id) || !seen.insert(id).second) {
                return SetDiag(outError,
                               "MG_SHADING_MODEL_NAME",
                               "Invalid or duplicate shading model during FromExpression lowering: " + modelName);
            }
            modelIds.push_back(id);
        }

        std::ostringstream ss;
        ss << "    {\n"
           << "        uint mg_rawShadingId = uint(round(max(0.0, " << rawExpr << ")));\n"
           << "        uint mg_selectedShadingId = " << modelIds[0] << "u;\n";
        for (size_t i = 0; i < modelIds.size(); ++i) {
            ss << "        " << (i == 0u ? "if" : "else if")
               << " (mg_rawShadingId == " << modelIds[i] << "u) mg_selectedShadingId = " << modelIds[i] << "u;\n";
        }
        ss << "        surface.ShadingModelID = mg_selectedShadingId;\n"
           << "    }\n";
        outHLSL = ss.str();
        return true;
    }

    void RegisterShadingModelFromExpressionNodes(MaterialNodeRegistry& registry) {
        MaterialGraphDiagnostic err;
        MaterialNodeDefinition def;
        def.Type = "ShadingModelId";
        def.Revision = 1;

        MaterialNodePropertyDefinition modelProp;
        modelProp.Name = "model";
        modelProp.Kind = MaterialPropertyKind::String;
        modelProp.Required = false;
        modelProp.Default = std::string("DefaultLit");
        modelProp.AllowedStrings = {
            "DefaultLit",
            "StandardPBR",
            "ClearCoat",
            "Clearcoat",
            "ClearCoatAniso",
            "Cloth",
            "Sheen",
            "TwoSidedFoliage",
            "SubsurfaceProfile",
            "Subsurface",
            "Eye",
            "Hair"
        };
        modelProp.DiagnosticCode = "MG_SHADING_MODEL_NAME";
        def.Properties = {std::move(modelProp)};
        def.Signatures = {{{}, {{"id", MaterialValueType::Float, {}}}}};
        if (!registry.Register(std::move(def), &err)) {
            throw std::logic_error(err.Message);
        }
    }

    void RegisterShadingModelFromExpressionLowerings(MaterialHLSLRegistry& registry) {
        MaterialGraphDiagnostic err;
        if (!registry.Register({"ShadingModelId", 1, 1, EmitShadingModelIdNode, {}, {}, {}}, &err)) {
            throw std::logic_error(err.Message);
        }
    }

} // namespace Kite
