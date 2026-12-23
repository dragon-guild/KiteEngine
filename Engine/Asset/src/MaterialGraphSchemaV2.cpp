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
#include <Kite/MaterialPostProcessDomain.hpp>

#include <algorithm>
#include <array>
#include <string>
#include <string_view>
#include <unordered_map>

namespace Kite {
namespace {

    constexpr std::array<std::string_view, 6> kValidDomains{
        "Surface", "DeferredDecal", "PostProcess", "LightFunction", "UI", "Volume"
    };
    constexpr std::array<std::string_view, 7> kValidBlendModes{
        "Opaque", "Masked", "Translucent", "Additive", "Modulate", "AlphaComposite", "AlphaHoldout"
    };
    constexpr std::array<std::string_view, 8> kValidUsageFlags{
        "StaticMesh", "SkeletalMesh", "Nanite", "Particles", "Terrain", "InstancedFoliage", "SplineMesh", "Decal"
    };
    constexpr std::array<std::string_view, 2> kValidTranslucencyLighting{
        "SurfaceForward", "VolumetricNonDirectional"
    };
    constexpr std::array<std::string_view, 4> kValidPostProcessLocations{
        "BeforeTranslucency", "BeforeBloom", "ReplacingTonemapper", "AfterTonemapping"
    };

    bool ContainsView(const auto& arr, std::string_view v) {
        return std::find(arr.begin(), arr.end(), v) != arr.end();
    }

    bool SetDiag(MaterialGraphDiagnostic* outError,
                 std::string code,
                 std::string message,
                 AssetSourceLocation src = {},
                 uint64_t nodeId = 0,
                 std::string field = {}) {
        if (outError) {
            *outError = MaterialGraphDiagnostic{
                std::move(code), std::move(message), src, nodeId, std::move(field), "Validation"
            };
        }
        return false;
    }

    bool IsParticleNode(std::string_view type) {
        return type.rfind("Particle", 0) == 0;
    }

    bool IsEmissivePin(std::string_view pin) {
        return pin == "Emission" || pin == "Emissive" || pin == "EmissiveColor";
    }

    bool IsNodeIllegalForDomain(std::string_view domain, std::string_view nodeType) {
        if (domain == "Surface") {
            return nodeType == "SceneTexture" || nodeType == "LightVector";
        }
        if (domain == "PostProcess") {
            return nodeType == "VertexColor" || nodeType == "VertexNormal" ||
                   nodeType == "WorldNormal" || nodeType == "ObjectPosition" ||
                   nodeType == "TerrainSplatBlend" || nodeType == "SceneWind" ||
                   nodeType == "FoliageWindBend" || IsParticleNode(nodeType);
        }
        if (domain == "DeferredDecal") {
            return nodeType == "TerrainSplatBlend" || nodeType == "FoliageWindBend" ||
                   nodeType == "SceneTexture" || nodeType == "LightVector" ||
                   IsParticleNode(nodeType);
        }
        if (domain == "LightFunction") {
            return nodeType == "VertexColor" || nodeType == "TerrainSplatBlend" ||
                   nodeType == "FoliageWindBend" || nodeType == "SceneTexture" ||
                   IsParticleNode(nodeType);
        }
        if (domain == "UI") {
            return nodeType == "TerrainSplatBlend" || nodeType == "SceneDepth" ||
                   nodeType == "PixelDepth" || nodeType == "WorldNormal" ||
                   nodeType == "ObjectPosition" || nodeType == "SceneWind" ||
                   nodeType == "FoliageWindBend" || nodeType == "SceneTexture" ||
                   nodeType == "LightVector" || IsParticleNode(nodeType);
        }
        if (domain == "Volume") {
            return nodeType == "VertexColor" || nodeType == "VertexNormal" ||
                   nodeType == "TerrainSplatBlend" || nodeType == "FoliageWindBend" ||
                   nodeType == "SceneTexture" || nodeType == "LightVector" ||
                   IsParticleNode(nodeType);
        }
        return false;
    }

    bool IsOutputPinIllegalForDomain(std::string_view domain, std::string_view pin) {
        if (domain == "Surface") {
            return false;
        }
        if (domain == "PostProcess") {
            return !IsEmissivePin(pin) && pin != "Opacity";
        }
        if (domain == "DeferredDecal") {
            return pin == "WorldPositionOffset" || pin == "Displacement";
        }
        if (domain == "LightFunction") {
            return !IsEmissivePin(pin);
        }
        if (domain == "UI") {
            return pin != "BaseColor" && pin != "FinalColor" && !IsEmissivePin(pin) && pin != "Opacity";
        }
        if (domain == "Volume") {
            return pin != "BaseColor" && !IsEmissivePin(pin) && pin != "Opacity";
        }
        return false;
    }

} // namespace

    bool IsValidMaterialDomain(std::string_view domain) {
        return ContainsView(kValidDomains, domain);
    }

    bool IsValidMaterialBlendMode(std::string_view blendMode) {
        return ContainsView(kValidBlendModes, blendMode);
    }

    bool IsValidMaterialUsageFlag(std::string_view usage) {
        return ContainsView(kValidUsageFlags, usage);
    }

    bool IsValidMaterialTranslucencyLighting(std::string_view mode) {
        return ContainsView(kValidTranslucencyLighting, mode);
    }

    bool IsValidMaterialPostProcessLocation(std::string_view loc) {
        return ContainsView(kValidPostProcessLocations, loc);
    }

    std::string DeriveBlendModeFromSurfaceType(std::string_view surfaceType) {
        if (surfaceType == "Cutout" || surfaceType == "AlphaCutout") return "Masked";
        if (surfaceType == "Transparent") return "Translucent";
        if (surfaceType == "Additive") return "Additive";
        if (surfaceType == "Modulate") return "Modulate";
        if (surfaceType == "AlphaComposite") return "AlphaComposite";
        if (surfaceType == "AlphaHoldout") return "AlphaHoldout";
        return "Opaque";
    }

    std::string DeriveSurfaceTypeFromBlendMode(std::string_view blendMode) {
        if (blendMode == "Masked") return "Cutout";
        if (blendMode == "Translucent") return "Transparent";
        if (blendMode == "Additive") return "Additive";
        if (blendMode == "Modulate") return "Modulate";
        if (blendMode == "AlphaComposite") return "AlphaComposite";
        if (blendMode == "AlphaHoldout") return "AlphaHoldout";
        return "Opaque";
    }

    bool UsesMaterialGraphSchemaV2(const MaterialGraphDocument& doc) {
        const MaterialPostProcessSettings defaultPost{};
        const MaterialDecalSettings defaultDecal{};
        const bool hasParamMetadata = std::any_of(doc.Parameters.begin(), doc.Parameters.end(),
            [](const MaterialGraphParameter& p) { return !p.Group.empty() || p.SortPriority != 0; });
        return doc.Domain != "Surface" ||
               doc.SurfaceType == "Modulate" ||
               doc.SurfaceType == "AlphaComposite" ||
               doc.SurfaceType == "AlphaHoldout" ||
               doc.ShadingModel == "FromExpression" ||
               doc.ShadingModel == "SubsurfaceProfile" ||
               doc.ShadingModel == "Eye" ||
               doc.ShadingModel == "Hair" ||
               doc.ShadingModel == "SingleLayerWater" ||
               doc.ShadingModel == "ThinTranslucent" ||
               !doc.SubsurfaceProfilePath.empty() ||
               !doc.ShadingModels.empty() ||
               !doc.BlendMode.empty() ||
               !doc.Usage.empty() ||
               doc.TranslucencyLighting != "SurfaceForward" ||
               doc.SortPriority != 0 ||
               doc.RenderAfterDOF ||
               doc.PostProcess != defaultPost ||
               doc.Decal != defaultDecal ||
               hasParamMetadata;
    }

    bool ValidateMaterialGraphDomainContract(const MaterialGraphDocument& doc, MaterialGraphDiagnostic* outError) {
        if (outError) *outError = {};

        if (!IsValidMaterialDomain(doc.Domain)) {
            return SetDiag(outError, "MG_DOMAIN_UNKNOWN",
                           "Unsupported material domain '" + doc.Domain + "'", doc.Source, 0, "domain");
        }
        if (!doc.BlendMode.empty() && !IsValidMaterialBlendMode(doc.BlendMode)) {
            return SetDiag(outError, "MG_BLEND_MODE",
                           "Unsupported blendMode '" + doc.BlendMode + "'", doc.Source, 0, "blendMode");
        }
        for (const auto& flag : doc.Usage) {
            if (!IsValidMaterialUsageFlag(flag)) {
                return SetDiag(outError, "MG_USAGE",
                               "Unsupported material usage flag '" + flag + "'", doc.Source, 0, "Usage");
            }
        }
        if (!IsValidMaterialTranslucencyLighting(doc.TranslucencyLighting)) {
            return SetDiag(outError, "MG_TRANSLUCENCY_LIGHTING",
                           "Unsupported translucencyLighting '" + doc.TranslucencyLighting + "'",
                           doc.Source, 0, "translucencyLighting");
        }
        if (!IsValidMaterialPostProcessLocation(doc.PostProcess.Location)) {
            return SetDiag(outError, "MG_POST_PROCESS",
                           "Unsupported PostProcess.location '" + doc.PostProcess.Location + "'",
                           doc.Source, 0, "PostProcess.location");
        }
        if (doc.Domain == "DeferredDecal" && doc.Decal.OutputMask == 0u) {
            return SetDiag(outError, "MG_DECAL",
                           "DeferredDecal must enable at least one DBuffer output channel",
                           doc.Source, 0, "Decal");
        }

        uint64_t outputNodeId = 0u;
        for (const auto& node : doc.Nodes) {
            if (IsNodeIllegalForDomain(doc.Domain, node.Type)) {
                return SetDiag(outError, "MG_DOMAIN_ILLEGAL_NODE",
                               "Node '" + node.Type + "' is not legal in domain '" + doc.Domain + "'",
                               node.Source, node.ID, node.Type);
            }
            if (doc.Domain == "PostProcess" && node.Type == "SceneTexture") {
                std::string texName = "PostProcessInput0";
                for (const auto& prop : node.Properties) {
                    if (prop.Name == "texture" && std::holds_alternative<std::string>(prop.Value)) {
                        texName = std::get<std::string>(prop.Value);
                    }
                }
                MaterialSceneTextureId dummyId = MaterialSceneTextureId::PostProcessInput0;
                if (!TryParseMaterialSceneTextureId(texName, dummyId)) {
                    return SetDiag(outError, "MG_POST_PROCESS_SCENE_TEXTURE_UNKNOWN",
                                   "Unknown SceneTexture slot '" + texName + "'",
                                   node.Source, node.ID, "texture");
                }
            }
            if (node.Type == "PBRMasterOutput") {
                outputNodeId = node.ID;
            }
        }

        if (outputNodeId != 0u) {
            for (const auto& conn : doc.Connections) {
                if (conn.To.NodeID == outputNodeId && IsOutputPinIllegalForDomain(doc.Domain, conn.To.Pin)) {
                    return SetDiag(outError, "MG_DOMAIN_ILLEGAL_OUTPUT",
                                   "Master output pin '" + conn.To.Pin + "' is not legal in domain '" + doc.Domain + "'",
                                   conn.Source, outputNodeId, conn.To.Pin);
                }
            }
        }
        return true;
    }

} // namespace Kite
