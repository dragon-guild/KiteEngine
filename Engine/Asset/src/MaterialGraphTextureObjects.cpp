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

#include <Kite/MaterialGraph.hpp>
#include <Kite/MaterialSwitchAndDerivatives.hpp>
#include "MaterialGraphInternal.hpp"

#include <algorithm>
#include <unordered_map>

namespace Kite {
namespace {

    bool SetTexObjError(MaterialGraphDiagnostic* outError,
                        std::string code,
                        std::string message,
                        uint64_t nodeID = 0,
                        std::string field = {}) {
        if (outError) {
            *outError = MaterialGraphDiagnostic{
                std::move(code),
                std::move(message),
                {},
                nodeID,
                std::move(field),
                "Validation"
            };
        }
        return false;
    }

    const std::string* FindStringProp(const MaterialIRNode& node, std::string_view name) {
        for (const auto& [k, v] : node.Properties) {
            if (k == name) {
                return std::get_if<std::string>(&v);
            }
        }
        return nullptr;
    }

    bool FindBoolProp(const MaterialIRNode& node, std::string_view name, bool defaultValue) {
        for (const auto& [k, v] : node.Properties) {
            if (k == name) {
                if (const auto* b = std::get_if<bool>(&v)) {
                    return *b;
                }
            }
        }
        return defaultValue;
    }

    bool ParseObjectTextureTypeString(std::string_view text, MaterialValueType& outType) {
        if (text == "Texture2D")      { outType = MaterialValueType::Texture2D; return true; }
        if (text == "Texture2DArray") { outType = MaterialValueType::Texture2DArray; return true; }
        if (text == "TextureCube")    { outType = MaterialValueType::TextureCube; return true; }
        if (text == "Texture3D")      { outType = MaterialValueType::Texture3D; return true; }
        return false;
    }

    bool IsAllowedTextureObjectConsumerNode(std::string_view nodeType) {
        return nodeType == "SampleTexture2D" ||
               nodeType == "SampleTexture2DLOD" ||
               nodeType == "SampleTextureCube" ||
               nodeType == "SampleTexture2DArray" ||
               nodeType == "SampleTexture3D" ||
               nodeType == "SampleTextureGrad" ||
               nodeType == "StaticSwitch" ||
               nodeType == "QualitySwitch" ||
               nodeType == "ShadingPathSwitch" ||
               nodeType == "CustomHLSL";
    }

    bool ValidateTextureResourceProps(const MaterialIRNode& node,
                                      bool allowEmptyArrayPath,
                                      bool requireParamName,
                                      ResolvedTextureObjectInfo& outInfo,
                                      MaterialGraphDiagnostic* outError) {
        const auto* pathPtr = FindStringProp(node, "texturePath");
        const auto* spacePtr = FindStringProp(node, "colorSpace");
        const auto* samplerPtr = FindStringProp(node, "sampler");
        const auto* fallbackPtr = FindStringProp(node, "fallback");
        const auto* paramPtr = FindStringProp(node, "parameterName");

        const std::string path = pathPtr ? *pathPtr : std::string{};
        if ((!allowEmptyArrayPath || !path.empty()) && !MaterialGraphInternal::CanonicalAssetPath(path)) {
            return SetTexObjError(outError, "MG_RESOURCE_PATH",
                                  "Texture node requires a canonical root-relative 'texturePath'",
                                  node.ID, "texturePath");
        }
        const std::string space = spacePtr ? *spacePtr : std::string("sRGB");
        if (space != "sRGB" && space != "Linear") {
            return SetTexObjError(outError, "MG_RESOURCE", "Unsupported texture colorSpace '" + space + "'", node.ID, "colorSpace");
        }
        const std::string sampler = samplerPtr ? *samplerPtr : std::string("LinearRepeat");
        if (!MaterialGraphInternal::IsValidMaterialSampler(sampler)) {
            return SetTexObjError(outError, "MG_RESOURCE", "Unsupported texture sampler '" + sampler + "'", node.ID, "sampler");
        }
        const std::string fallback = fallbackPtr ? *fallbackPtr : std::string("Error");
        if (fallback != "Error" && fallback != "White" && fallback != "FlatNormal" && fallback != "Magenta") {
            return SetTexObjError(outError, "MG_RESOURCE", "Unsupported texture fallback '" + fallback + "'", node.ID, "fallback");
        }
        if (fallback == "FlatNormal" && space != "Linear") {
            return SetTexObjError(outError, "MG_RESOURCE", "FlatNormal fallback requires Linear color space", node.ID, "fallback");
        }
        const std::string paramName = paramPtr ? *paramPtr : std::string{};
        if (requireParamName && paramName.empty()) {
            return SetTexObjError(outError, "MG_PARAMETER", "TextureObjectParameter requires a non-empty parameterName", node.ID, "parameterName");
        }

        outInfo.SourceNodeID = node.ID;
        outInfo.TexturePath = path;
        outInfo.ColorSpace = space;
        outInfo.Sampler = sampler;
        outInfo.Fallback = fallback;
        outInfo.ParameterName = paramName;
        return true;
    }

} // namespace

    bool ResolveTextureObjectInput(const MaterialGraphIR& ir,
                                   const MaterialIRNode& consumerNode,
                                   std::string_view pinName,
                                   ResolvedTextureObjectInfo& outInfo,
                                   MaterialGraphDiagnostic* outError) {
        outInfo = {};
        const MaterialIRInput* targetInput = nullptr;
        for (const auto& pin : consumerNode.Inputs) {
            if (pin.Name == pinName) {
                targetInput = &pin;
                break;
            }
        }
        if (!targetInput) {
            return SetTexObjError(outError, "MG_TEXTURE_OBJECT_UNRESOLVED",
                                  "Node lacks texture object input pin '" + std::string(pinName) + "'",
                                  consumerNode.ID, std::string(pinName));
        }
        if (!IsMaterialTextureObjectType(targetInput->Type)) {
            return SetTexObjError(outError, "MG_TEXTURE_OBJECT_TYPE_MISMATCH",
                                  "Pin '" + std::string(pinName) + "' is not a texture object type",
                                  consumerNode.ID, std::string(pinName));
        }
        if (!targetInput->Connection) {
            return SetTexObjError(outError, "MG_TEXTURE_OBJECT_UNRESOLVED",
                                  "Texture object input pin '" + std::string(pinName) + "' must resolve to a TextureObject or TextureObjectParameter",
                                  consumerNode.ID, std::string(pinName));
        }

        std::unordered_map<uint64_t, const MaterialIRNode*> nodeMap;
        nodeMap.reserve(ir.Nodes.size());
        for (const auto& n : ir.Nodes) {
            nodeMap.emplace(n.ID, &n);
        }

        const MaterialValueType expectedType = targetInput->Type;
        uint64_t cursorNodeID = targetInput->Connection->NodeID;
        for (size_t depth = 0u; depth < 32u; ++depth) {
            auto it = nodeMap.find(cursorNodeID);
            if (it == nodeMap.end()) {
                return SetTexObjError(outError, "MG_TEXTURE_OBJECT_UNRESOLVED",
                                      "Texture object source node is missing from IR",
                                      consumerNode.ID, std::string(pinName));
            }
            const MaterialIRNode& src = *it->second;
            if (src.Type == "TextureObject" || src.Type == "TextureObjectParameter") {
                const MaterialValueType outType = src.Outputs.empty() ? MaterialValueType::Texture2D : src.Outputs.front().second;
                if (outType != expectedType) {
                    return SetTexObjError(outError, "MG_TEXTURE_OBJECT_TYPE_MISMATCH",
                                          "Connected texture object dimension does not match consumer input pin",
                                          consumerNode.ID, std::string(pinName));
                }
                if (const auto* declaredType = FindStringProp(src, "textureType")) {
                    MaterialValueType parsedType = MaterialValueType::Texture2D;
                    if (!ParseObjectTextureTypeString(*declaredType, parsedType) || parsedType != outType) {
                        return SetTexObjError(outError, "MG_TEXTURE_OBJECT_TYPE_MISMATCH",
                                              "Texture object 'textureType' property does not match output pin type",
                                              src.ID, "textureType");
                    }
                }
                outInfo.TextureType = outType;
                return ValidateTextureResourceProps(
                    src,
                    outType != MaterialValueType::Texture2D,
                    src.Type == "TextureObjectParameter",
                    outInfo,
                    outError);
            }
            if (src.Type == "StaticSwitch" || src.Type == "QualitySwitch" || src.Type == "ShadingPathSwitch") {
                auto hasIRPin = [&](std::string_view pinName) -> bool {
                    for (const auto& p : src.Inputs) {
                        if (p.Name == pinName) return p.Connection.has_value();
                    }
                    return false;
                };
                std::string activePin;
                if (src.Type == "StaticSwitch") {
                    activePin = FindBoolProp(src, "defaultValue", false) ? "true" : "false";
                } else if (src.Type == "QualitySwitch") {
                    activePin = ResolveQualitySwitchActivePin(src.Properties, hasIRPin);
                } else {
                    activePin = ResolveShadingPathSwitchActivePin(src.Properties, hasIRPin);
                }
                const MaterialIRInput* branchPin = nullptr;
                for (const auto& p : src.Inputs) {
                    if (p.Name == activePin) {
                        branchPin = &p;
                        break;
                    }
                }
                if (!branchPin || !branchPin->Connection) {
                    return SetTexObjError(outError, "MG_TEXTURE_OBJECT_UNRESOLVED",
                                          "Active " + src.Type + " branch must resolve to a TextureObject",
                                          src.ID, std::string(activePin));
                }
                cursorNodeID = branchPin->Connection->NodeID;
                continue;
            }
            return SetTexObjError(outError, "MG_TEXTURE_OBJECT_UNRESOLVED",
                                  "Texture object input cannot depend on node type '" + src.Type + "'",
                                  consumerNode.ID, std::string(pinName));
        }

        return SetTexObjError(outError, "MG_TEXTURE_OBJECT_UNRESOLVED",
                              "Exceeded maximum texture object resolution depth",
                              consumerNode.ID, std::string(pinName));
    }

    bool ValidateTextureObjectIR(const MaterialGraphIR& ir, MaterialGraphDiagnostic* outError) {
        for (const auto& node : ir.Nodes) {
            if (node.Type == "TextureObject" || node.Type == "TextureObjectParameter") {
                const MaterialValueType outType = node.Outputs.empty() ? MaterialValueType::Texture2D : node.Outputs.front().second;
                if (!IsMaterialTextureObjectType(outType)) {
                    return SetTexObjError(outError, "MG_TEXTURE_OBJECT_TYPE_MISMATCH",
                                          "Texture object node must expose a texture object output pin",
                                          node.ID, "texture");
                }
                if (const auto* declaredType = FindStringProp(node, "textureType")) {
                    MaterialValueType parsedType = MaterialValueType::Texture2D;
                    if (!ParseObjectTextureTypeString(*declaredType, parsedType) || parsedType != outType) {
                        return SetTexObjError(outError, "MG_TEXTURE_OBJECT_TYPE_MISMATCH",
                                              "Texture object 'textureType' property does not match output pin type",
                                              node.ID, "textureType");
                    }
                }
                ResolvedTextureObjectInfo info{};
                info.TextureType = outType;
                if (!ValidateTextureResourceProps(
                        node,
                        outType != MaterialValueType::Texture2D,
                        node.Type == "TextureObjectParameter",
                        info,
                        outError)) {
                    return false;
                }
                continue;
            }

            bool hasObjectInput = false;
            for (const auto& input : node.Inputs) {
                if (!IsMaterialTextureObjectType(input.Type)) continue;
                hasObjectInput = true;
                if (!IsAllowedTextureObjectConsumerNode(node.Type)) {
                    return SetTexObjError(outError, "MG_OBJECT_TYPE_UNSUPPORTED",
                                          "Node '" + node.Type + "' does not support texture object inputs",
                                          node.ID, input.Name);
                }
                if (node.Type == "StaticSwitch") {
                    const bool takeTrue = FindBoolProp(node, "defaultValue", false);
                    if (input.Name != (takeTrue ? "true" : "false")) continue;
                } else if (node.Type == "QualitySwitch" || node.Type == "ShadingPathSwitch") {
                    auto hasIRPin = [&](std::string_view pinName) -> bool {
                        for (const auto& p : node.Inputs) {
                            if (p.Name == pinName) return p.Connection.has_value();
                        }
                        return false;
                    };
                    const std::string activePin = (node.Type == "QualitySwitch")
                        ? ResolveQualitySwitchActivePin(node.Properties, hasIRPin)
                        : ResolveShadingPathSwitchActivePin(node.Properties, hasIRPin);
                    if (input.Name != activePin) continue;
                }
                ResolvedTextureObjectInfo resolved{};
                if (!ResolveTextureObjectInput(ir, node, input.Name, resolved, outError)) {
                    return false;
                }
            }

            // Legacy v1 SampleTexture2D / SampleTexture2DLOD without a 'texture' input pin must still
            // enforce canonical texturePath, colorSpace, and sampler properties at validation time.
            if (!hasObjectInput && (node.Type == "SampleTexture2D" || node.Type == "SampleTexture2DLOD")) {
                ResolvedTextureObjectInfo legacyInfo{};
                legacyInfo.TextureType = MaterialValueType::Texture2D;
                if (!ValidateTextureResourceProps(node, false, false, legacyInfo, outError)) {
                    return false;
                }
            }
        }
        return true;
    }

} // namespace Kite
