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

#include <Kite/BuiltinMasterMaterials.hpp>
#include <Kite/MaterialFunction.hpp>
#include <Kite/UUID.hpp>

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace Kite {
namespace {

    using T = MaterialValueType;

    MaterialValue MakeVal(T t, std::initializer_list<float> vals) {
        MaterialValue v{};
        v.Type = t;
        v.Components.assign(vals.begin(), vals.end());
        return v;
    }

    MaterialGraphNode MakeConst(uint64_t id, T type, std::initializer_list<float> vals) {
        MaterialGraphNode n{};
        n.ID = id;
        n.Type = "Constant";
        const MaterialValue v = MakeVal(type, vals);
        n.Properties.push_back({ "value", v, {} });
        n.Outputs.push_back({ "value", type, {} });
        return n;
    }

    MaterialGraphNode MakeParamRef(uint64_t id, const std::string& paramName, T type) {
        MaterialGraphNode n{};
        n.ID = id;
        n.Type = "ParameterRef";
        n.Attributes.push_back({ "parameter", paramName, {} });
        n.Outputs.push_back({ "value", type, {} });
        return n;
    }

    MaterialGraphNode MakeBuiltinNode(uint64_t id, const std::string& type, size_t signatureIndex = 0u) {
        MaterialGraphNode out{};
        out.ID = id;
        out.Type = type;
        if (const auto* def = MaterialNodeRegistry::Builtins().Find(type);
            def && signatureIndex < def->Signatures.size()) {
            const auto& sig = def->Signatures[signatureIndex];
            for (const auto& pin : sig.Inputs) {
                out.Inputs.push_back({ pin.Name, pin.Type.value_or(T::Float), pin.Default, {} });
            }
            for (const auto& pin : sig.Outputs) {
                out.Outputs.push_back({ pin.Name, pin.Type.value_or(T::Float), pin.Default, {} });
            }
        }
        return out;
    }

    MaterialGraphNode MakeTypedNode(uint64_t id, const std::string& type, std::initializer_list<T> inputTypes) {
        const auto* def = MaterialNodeRegistry::Builtins().Find(type);
        if (!def || def->Signatures.empty()) return MakeBuiltinNode(id, type, 0u);
        std::vector<T> wanted(inputTypes.begin(), inputTypes.end());
        for (size_t sIdx = 0; sIdx < def->Signatures.size(); ++sIdx) {
            const auto& sig = def->Signatures[sIdx];
            if (sig.Inputs.size() != wanted.size()) continue;
            bool match = true;
            for (size_t i = 0; i < wanted.size(); ++i) {
                if (sig.Inputs[i].Type.value_or(T::Float) != wanted[i]) {
                    match = false;
                    break;
                }
            }
            if (match) return MakeBuiltinNode(id, type, sIdx);
        }
        return MakeBuiltinNode(id, type, 0u);
    }

    MaterialGraphNode MakePBRMasterNodeWithPins(std::initializer_list<std::string_view> requiredPins) {
        const auto* def = MaterialNodeRegistry::Builtins().Find("PBRMasterOutput");
        if (!def) return MakeBuiltinNode(1u, "PBRMasterOutput", 0u);
        for (size_t idx = 0; idx < def->Signatures.size(); ++idx) {
            const auto& pins = def->Signatures[idx].Inputs;
            bool hasAll = true;
            for (const std::string_view req : requiredPins) {
                if (std::none_of(pins.begin(), pins.end(), [&](const MaterialNodePinDefinition& p) { return p.Name == req; })) {
                    hasAll = false;
                    break;
                }
            }
            if (hasAll) return MakeBuiltinNode(1u, "PBRMasterOutput", idx);
        }
        return MakeBuiltinNode(1u, "PBRMasterOutput", 0u);
    }

    MaterialGraphNode MakeStaticSwitchNode(uint64_t id, const std::string& name, T valueType, bool defaultVal = false) {
        MaterialGraphNode sw = MakeTypedNode(id, "StaticSwitch", { valueType, valueType });
        sw.Properties = {
            { "name", name, {} },
            { "defaultValue", defaultVal, {} }
        };
        return sw;
    }

    MaterialGraphNode MakeTexParamNode(uint64_t id,
                                       const std::string& paramName,
                                       const std::string& texPath,
                                       const std::string& colorSpace,
                                       const std::string& fallback) {
        MaterialGraphNode n = MakeBuiltinNode(id, "TextureParameter2D", 0u);
        n.Properties = {
            { "parameterName", paramName, {} },
            { "texturePath", texPath, {} },
            { "colorSpace", colorSpace, {} },
            { "sampler", std::string("LinearRepeat"), {} },
            { "fallback", fallback, {} }
        };
        return n;
    }

    void AppendCorePBRNetwork(MaterialGraphDocument& doc) {
        doc.Parameters.push_back({ "BaseColor", MakeVal(T::Float3, { 0.8f, 0.8f, 0.8f }) });
        doc.Parameters.push_back({ "Roughness", MakeVal(T::Float, { 0.5f }) });
        doc.Parameters.push_back({ "Metallic", MakeVal(T::Float, { 0.0f }) });
        doc.Parameters.push_back({ "EmissiveColor", MakeVal(T::Float3, { 0.0f, 0.0f, 0.0f }) });
        doc.Parameters.push_back({ "NormalStrength", MakeVal(T::Float, { 1.0f }) });

        doc.Nodes.push_back(MakeParamRef(2u, "BaseColor", T::Float3));
        doc.Nodes.push_back(MakeParamRef(3u, "Roughness", T::Float));
        doc.Nodes.push_back(MakeParamRef(4u, "Metallic", T::Float));
        doc.Nodes.push_back(MakeParamRef(5u, "EmissiveColor", T::Float3));

        doc.Connections.push_back({ { 2u, "value" }, { 1u, "BaseColor" } });
        doc.Connections.push_back({ { 3u, "value" }, { 1u, "Roughness" } });
        doc.Connections.push_back({ { 4u, "value" }, { 1u, "Metallic" } });
        doc.Connections.push_back({ { 5u, "value" }, { 1u, "Emission" } });
    }

    void AppendStandardSurfaceNetwork(MaterialGraphDocument& doc) {
        // Legacy-compatible baseline parameters + canonical scalar/vector surface parameters
        doc.Parameters.push_back({ "BaseColor", MakeVal(T::Float3, { 0.8f, 0.8f, 0.8f }) });
        doc.Parameters.push_back({ "BaseColorTint", MakeVal(T::Float3, { 1.0f, 1.0f, 1.0f }) });
        doc.Parameters.push_back({ "UVTiling", MakeVal(T::Float2, { 1.0f, 1.0f }) });
        doc.Parameters.push_back({ "UVOffset", MakeVal(T::Float2, { 0.0f, 0.0f }) });
        doc.Parameters.push_back({ "Roughness", MakeVal(T::Float, { 0.5f }) });
        doc.Parameters.push_back({ "Metallic", MakeVal(T::Float, { 0.0f }) });
        doc.Parameters.push_back({ "Specular", MakeVal(T::Float, { 0.5f }) });
        doc.Parameters.push_back({ "AOStrength", MakeVal(T::Float, { 1.0f }) });
        doc.Parameters.push_back({ "NormalStrength", MakeVal(T::Float, { 1.0f }) });
        doc.Parameters.push_back({ "DetailNormalTiling", MakeVal(T::Float, { 4.0f }) });
        doc.Parameters.push_back({ "DetailNormalStrength", MakeVal(T::Float, { 0.35f }) });
        doc.Parameters.push_back({ "MicroShadowStrength", MakeVal(T::Float, { 0.0f }) });
        doc.Parameters.push_back({ "SpecularAAStrength", MakeVal(T::Float, { 0.25f }) });
        doc.Parameters.push_back({ "EmissiveColor", MakeVal(T::Float3, { 0.0f, 0.0f, 0.0f }) });
        doc.Parameters.push_back({ "EmissiveIntensity", MakeVal(T::Float, { 1.0f }) });
        doc.Parameters.push_back({ "HeightScale", MakeVal(T::Float, { 0.04f }) });
        doc.Parameters.push_back({ "ParallaxMinSteps", MakeVal(T::Float, { 4.0f }) });
        doc.Parameters.push_back({ "ParallaxMaxSteps", MakeVal(T::Float, { 16.0f }) });
        doc.Parameters.push_back({ "ParallaxReferencePlane", MakeVal(T::Float, { 0.5f }) });
        doc.Parameters.push_back({ "POMSelfShadowStrength", MakeVal(T::Float, { 0.65f }) });
        doc.Parameters.push_back({ "DisplacementMagnitude", MakeVal(T::Float, { 0.0f }) });
        doc.Parameters.push_back({ "DisplacementCenter", MakeVal(T::Float, { 0.5f }) });

        // UV Tiling/Offset -> POM -> offsetUV (nodes 20..39)
        doc.Nodes.push_back(MakeBuiltinNode(20u, "InputUV", 0u));
        doc.Nodes.push_back(MakeParamRef(21u, "UVTiling", T::Float2));
        doc.Nodes.push_back(MakeParamRef(22u, "UVOffset", T::Float2));
        doc.Nodes.push_back(MakeBuiltinNode(23u, "TilingAndOffset", 0u));
        doc.Nodes.push_back(MakeParamRef(24u, "HeightScale", T::Float));
        doc.Nodes.push_back(MakeParamRef(25u, "ParallaxMinSteps", T::Float));
        doc.Nodes.push_back(MakeParamRef(26u, "ParallaxMaxSteps", T::Float));
        doc.Nodes.push_back(MakeParamRef(27u, "ParallaxReferencePlane", T::Float));
        doc.Nodes.push_back(MakeParamRef(28u, "POMSelfShadowStrength", T::Float));

        MaterialGraphNode pomNode = MakeBuiltinNode(29u, "ParallaxOcclusionMapping", 0u);
        pomNode.Properties = {
            { "parameterName", std::string("HeightMap") },
            { "texturePath", std::string("textures/default_height.png") },
            { "colorSpace", std::string("Linear") },
            { "sampler", std::string("LinearRepeat") },
            { "fallback", std::string("White") }
        };
        doc.Nodes.push_back(std::move(pomNode));
        doc.Nodes.push_back(MakeStaticSwitchNode(30u, "EnableParallaxOcclusion", T::Float2, false)); // offsetUV

        // Albedo branch (nodes 40..49)
        doc.Nodes.push_back(MakeTexParamNode(40u, "AlbedoMap", "textures/default_albedo.png", "sRGB", "White"));
        doc.Nodes.push_back(MakeParamRef(41u, "BaseColor", T::Float3));
        doc.Nodes.push_back(MakeStaticSwitchNode(42u, "UseAlbedoMap", T::Float3, false));
        doc.Nodes.push_back(MakeParamRef(43u, "BaseColorTint", T::Float3));
        doc.Nodes.push_back(MakeTypedNode(44u, "Multiply", { T::Float3, T::Float3 }));

        // ORM branch: R=AO, G=Roughness, B=Metallic (nodes 50..69)
        doc.Nodes.push_back(MakeTexParamNode(50u, "ORMMap", "textures/default_orm.png", "Linear", "White"));
        doc.Nodes.push_back(MakeTypedNode(51u, "Split", { T::Float3 }));
        doc.Nodes.push_back(MakeParamRef(52u, "Roughness", T::Float));
        doc.Nodes.push_back(MakeTypedNode(53u, "Multiply", { T::Float, T::Float })); // ORM.g * Roughness
        doc.Nodes.push_back(MakeStaticSwitchNode(54u, "UseORMMap", T::Float, false)); // Roughness out
        doc.Nodes.push_back(MakeParamRef(55u, "Metallic", T::Float));
        doc.Nodes.push_back(MakeTypedNode(56u, "Multiply", { T::Float, T::Float })); // ORM.b * Metallic
        doc.Nodes.push_back(MakeStaticSwitchNode(57u, "UseORMMap", T::Float, false)); // Metallic out
        doc.Nodes.push_back(MakeConst(58u, T::Float, { 1.0f }));
        doc.Nodes.push_back(MakeParamRef(59u, "AOStrength", T::Float));
        doc.Nodes.push_back(MakeTypedNode(60u, "Lerp", { T::Float, T::Float, T::Float })); // lerp(1.0, ORM.r, AOStrength)
        doc.Nodes.push_back(MakeStaticSwitchNode(61u, "UseORMMap", T::Float, false));     // ORM AO or 1.0
        doc.Nodes.push_back(MakeStaticSwitchNode(62u, "EnableParallaxOcclusion", T::Float, false)); // POM shadowFactor or 1.0
        doc.Nodes.push_back(MakeTypedNode(63u, "Multiply", { T::Float, T::Float }));     // AO * POM shadow

        // Normal + FlipNormalY + DetailNormal branch (nodes 70..89)
        doc.Nodes.push_back(MakeTexParamNode(70u, "NormalMap", "textures/default_normal.png", "Linear", "FlatNormal"));
        doc.Nodes.push_back(MakeBuiltinNode(71u, "UnpackNormal", 0u));
        doc.Nodes.push_back(MakeTypedNode(72u, "Split", { T::Float3 }));
        doc.Nodes.push_back(MakeConst(73u, T::Float, { -1.0f }));
        doc.Nodes.push_back(MakeTypedNode(74u, "Multiply", { T::Float, T::Float })); // -g
        doc.Nodes.push_back(MakeStaticSwitchNode(75u, "FlipNormalY", T::Float, false));
        doc.Nodes.push_back(MakeParamRef(76u, "NormalStrength", T::Float));
        doc.Nodes.push_back(MakeTypedNode(77u, "Multiply", { T::Float, T::Float })); // r * NormalStrength
        doc.Nodes.push_back(MakeTypedNode(78u, "Multiply", { T::Float, T::Float })); // g_flip * NormalStrength
        doc.Nodes.push_back(MakeBuiltinNode(79u, "Combine", 0u));
        doc.Nodes.push_back(MakeTypedNode(80u, "Normalize", { T::Float3 }));
        doc.Nodes.push_back(MakeConst(81u, T::Float3, { 0.0f, 0.0f, 1.0f }));
        doc.Nodes.push_back(MakeStaticSwitchNode(82u, "UseNormalMap", T::Float3, false));
        doc.Nodes.push_back(MakeParamRef(83u, "DetailNormalTiling", T::Float));
        doc.Nodes.push_back(MakeTypedNode(84u, "Multiply", { T::Float2, T::Float })); // offsetUV * DetailNormalTiling
        doc.Nodes.push_back(MakeTexParamNode(85u, "DetailNormalMap", "textures/default_normal.png", "Linear", "FlatNormal"));
        doc.Nodes.push_back(MakeBuiltinNode(86u, "UnpackNormal", 0u));
        doc.Nodes.push_back(MakeParamRef(87u, "DetailNormalStrength", T::Float));
        doc.Nodes.push_back(MakeBuiltinNode(88u, "BlendNormal", 0u));
        doc.Nodes.push_back(MakeStaticSwitchNode(89u, "EnableDetailNormal", T::Float3, false));

        // Emissive branch (nodes 90..95)
        doc.Nodes.push_back(MakeTexParamNode(90u, "EmissiveMap", "textures/default_emissive.png", "sRGB", "White"));
        doc.Nodes.push_back(MakeConst(91u, T::Float3, { 1.0f, 1.0f, 1.0f }));
        doc.Nodes.push_back(MakeStaticSwitchNode(92u, "UseEmissiveMap", T::Float3, false));
        doc.Nodes.push_back(MakeParamRef(93u, "EmissiveColor", T::Float3));
        doc.Nodes.push_back(MakeParamRef(94u, "EmissiveIntensity", T::Float));
        doc.Nodes.push_back(MakeTypedNode(95u, "Multiply", { T::Float3, T::Float3 })); // switch * EmissiveColor
        doc.Nodes.push_back(MakeTypedNode(96u, "Multiply", { T::Float3, T::Float }));  // * EmissiveIntensity

        // Displacement + PDO branch (nodes 100..109)
        MaterialGraphNode heightLod = MakeBuiltinNode(100u, "SampleTexture2DLOD", 0u);
        heightLod.Properties = {
            { "parameterName", std::string("HeightMap") },
            { "texturePath", std::string("textures/default_height.png") },
            { "colorSpace", std::string("Linear") },
            { "sampler", std::string("LinearRepeat") },
            { "fallback", std::string("White") }
        };
        doc.Nodes.push_back(std::move(heightLod));
        doc.Nodes.push_back(MakeConst(101u, T::Float, { 0.0f }));
        doc.Nodes.push_back(MakeStaticSwitchNode(102u, "EnableDisplacement", T::Float, false)); // Height or 0
        doc.Nodes.push_back(MakeParamRef(103u, "DisplacementMagnitude", T::Float));
        doc.Nodes.push_back(MakeStaticSwitchNode(104u, "EnableDisplacement", T::Float, false)); // Mag or 0
        doc.Nodes.push_back(MakeParamRef(105u, "DisplacementCenter", T::Float));
        doc.Nodes.push_back(MakeStaticSwitchNode(106u, "EnableParallaxOcclusion", T::Float, false)); // POM PDO or 0

        uint64_t fidelityId = 110u;
        for (const char* name : {"Specular", "MicroShadowStrength", "SpecularAAStrength"}) {
            doc.Nodes.push_back(MakeParamRef(fidelityId, name, T::Float));
            doc.Connections.push_back({ { fidelityId, "value" }, { 1u, name } });
            ++fidelityId;
        }

        doc.Nodes.push_back(MakeStaticSwitchNode(113u, "EnablePOMPixelDepthOffset", T::Float, false));
        doc.Parameters.push_back({ "PixelDepthOffsetScale", MakeVal(T::Float, { 1.0f }) });
        doc.Nodes.push_back(MakeParamRef(114u, "PixelDepthOffsetScale", T::Float));
        doc.Nodes.push_back(MakeTypedNode(115u, "Multiply", { T::Float, T::Float }));

        // Connections: UV + POM
        doc.Connections.push_back({ { 20u, "uv" }, { 23u, "uv" } });
        doc.Connections.push_back({ { 21u, "value" }, { 23u, "tiling" } });
        doc.Connections.push_back({ { 22u, "value" }, { 23u, "offset" } });
        doc.Connections.push_back({ { 23u, "uv" }, { 29u, "uv" } });
        doc.Connections.push_back({ { 24u, "value" }, { 29u, "heightScale" } });
        doc.Connections.push_back({ { 25u, "value" }, { 29u, "minSteps" } });
        doc.Connections.push_back({ { 26u, "value" }, { 29u, "maxSteps" } });
        doc.Connections.push_back({ { 27u, "value" }, { 29u, "referencePlane" } });
        doc.Connections.push_back({ { 28u, "value" }, { 29u, "selfShadowStrength" } });
        doc.Connections.push_back({ { 29u, "uv" }, { 30u, "true" } });
        doc.Connections.push_back({ { 23u, "uv" }, { 30u, "false" } });

        // Albedo
        doc.Connections.push_back({ { 30u, "result" }, { 40u, "uv" } });
        doc.Connections.push_back({ { 40u, "rgb" }, { 42u, "true" } });
        doc.Connections.push_back({ { 41u, "value" }, { 42u, "false" } });
        doc.Connections.push_back({ { 42u, "result" }, { 44u, "a" } });
        doc.Connections.push_back({ { 43u, "value" }, { 44u, "b" } });
        doc.Connections.push_back({ { 44u, "result" }, { 1u, "BaseColor" } });

        // ORM (Roughness, Metallic, AO)
        doc.Connections.push_back({ { 30u, "result" }, { 50u, "uv" } });
        doc.Connections.push_back({ { 50u, "rgb" }, { 51u, "in" } });
        doc.Connections.push_back({ { 51u, "g" }, { 53u, "a" } });
        doc.Connections.push_back({ { 52u, "value" }, { 53, "b" } });
        doc.Connections.push_back({ { 53u, "result" }, { 54u, "true" } });
        doc.Connections.push_back({ { 52u, "value" }, { 54u, "false" } });
        doc.Connections.push_back({ { 54u, "result" }, { 1u, "Roughness" } });

        doc.Connections.push_back({ { 51u, "b" }, { 56u, "a" } });
        doc.Connections.push_back({ { 55u, "value" }, { 56u, "b" } });
        doc.Connections.push_back({ { 56u, "result" }, { 57u, "true" } });
        doc.Connections.push_back({ { 55u, "value" }, { 57u, "false" } });
        doc.Connections.push_back({ { 57u, "result" }, { 1u, "Metallic" } });

        doc.Connections.push_back({ { 58u, "value" }, { 60u, "a" } });
        doc.Connections.push_back({ { 51u, "r" }, { 60u, "b" } });
        doc.Connections.push_back({ { 59u, "value" }, { 60u, "alpha" } });
        doc.Connections.push_back({ { 60u, "result" }, { 61u, "true" } });
        doc.Connections.push_back({ { 58u, "value" }, { 61u, "false" } });
        doc.Connections.push_back({ { 29u, "shadowFactor" }, { 62u, "true" } });
        doc.Connections.push_back({ { 58u, "value" }, { 62u, "false" } });
        doc.Connections.push_back({ { 61u, "result" }, { 63u, "a" } });
        doc.Connections.push_back({ { 62u, "result" }, { 63u, "b" } });
        doc.Connections.push_back({ { 63u, "result" }, { 1u, "AO" } });

        // Normal
        doc.Connections.push_back({ { 30u, "result" }, { 70u, "uv" } });
        doc.Connections.push_back({ { 70u, "rgb" }, { 71u, "rgb" } });
        doc.Connections.push_back({ { 71u, "normal" }, { 72u, "in" } });
        doc.Connections.push_back({ { 72u, "g" }, { 74u, "a" } });
        doc.Connections.push_back({ { 73u, "value" }, { 74u, "b" } });
        doc.Connections.push_back({ { 74u, "result" }, { 75u, "true" } });
        doc.Connections.push_back({ { 72u, "g" }, { 75u, "false" } });
        doc.Connections.push_back({ { 72u, "r" }, { 77u, "a" } });
        doc.Connections.push_back({ { 76u, "value" }, { 77u, "b" } });
        doc.Connections.push_back({ { 75u, "result" }, { 78u, "a" } });
        doc.Connections.push_back({ { 76u, "value" }, { 78u, "b" } });
        doc.Connections.push_back({ { 77u, "result" }, { 79u, "r" } });
        doc.Connections.push_back({ { 78u, "result" }, { 79u, "g" } });
        doc.Connections.push_back({ { 72u, "b" }, { 79u, "b" } });
        doc.Connections.push_back({ { 79u, "rgb" }, { 80u, "x" } });
        doc.Connections.push_back({ { 80u, "result" }, { 82u, "true" } });
        doc.Connections.push_back({ { 81u, "value" }, { 82u, "false" } });
        doc.Connections.push_back({ { 30u, "result" }, { 84u, "a" } });
        doc.Connections.push_back({ { 83u, "value" }, { 84u, "b" } });
        doc.Connections.push_back({ { 84u, "result" }, { 85u, "uv" } });
        doc.Connections.push_back({ { 85u, "rgb" }, { 86u, "rgb" } });
        doc.Connections.push_back({ { 82u, "result" }, { 88u, "base" } });
        doc.Connections.push_back({ { 86u, "normal" }, { 88, "detail" } });
        doc.Connections.push_back({ { 87u, "value" }, { 88u, "strength" } });
        doc.Connections.push_back({ { 88u, "normal" }, { 89u, "true" } });
        doc.Connections.push_back({ { 82u, "result" }, { 89u, "false" } });
        doc.Connections.push_back({ { 89u, "result" }, { 1u, "Normal" } });

        // Emissive
        doc.Connections.push_back({ { 30u, "result" }, { 90u, "uv" } });
        doc.Connections.push_back({ { 90u, "rgb" }, { 92u, "true" } });
        doc.Connections.push_back({ { 91u, "value" }, { 92u, "false" } });
        doc.Connections.push_back({ { 92u, "result" }, { 95u, "a" } });
        doc.Connections.push_back({ { 93u, "value" }, { 95u, "b" } });
        doc.Connections.push_back({ { 95u, "result" }, { 96u, "a" } });
        doc.Connections.push_back({ { 94u, "value" }, { 96u, "b" } });
        doc.Connections.push_back({ { 96u, "result" }, { 1u, "Emission" } });

        // Displacement + PDO
        doc.Connections.push_back({ { 23u, "uv" }, { 100u, "uv" } });
        doc.Nodes.push_back(MakeTypedNode(107u, "Split", { T::Float3 }));
        doc.Connections.push_back({ { 100u, "rgb" }, { 107u, "in" } });
        doc.Connections.push_back({ { 107u, "r" }, { 102u, "true" } });
        doc.Connections.push_back({ { 101u, "value" }, { 102u, "false" } });
        doc.Connections.push_back({ { 102u, "result" }, { 1u, "Displacement" } });
        doc.Connections.push_back({ { 103u, "value" }, { 104u, "true" } });
        doc.Connections.push_back({ { 101u, "value" }, { 104u, "false" } });
        doc.Connections.push_back({ { 104u, "result" }, { 1u, "DisplacementMagnitude" } });
        doc.Connections.push_back({ { 105u, "value" }, { 1u, "DisplacementCenter" } });
        doc.Connections.push_back({ { 29u, "worldDepthOffset" }, { 106u, "true" } });
        doc.Connections.push_back({ { 101u, "value" }, { 106u, "false" } });
        doc.Connections.push_back({ { 106u, "result" }, { 115u, "a" } });
        doc.Connections.push_back({ { 114u, "value" }, { 115u, "b" } });
        doc.Connections.push_back({ { 115u, "result" }, { 113u, "true" } });
        doc.Connections.push_back({ { 101u, "value" }, { 113u, "false" } });
        doc.Connections.push_back({ { 113u, "result" }, { 1u, "PixelDepthOffset" } });
    }

    MaterialGraphDocument BuildM_StandardPBR() {
        MaterialGraphDocument doc{};
        doc.Identity = 360301ull;
        doc.SchemaVersion = 1u;
        doc.Name = "M_StandardPBR";
        doc.ShadingModel = "DefaultLit";
        doc.SurfaceType = "Opaque";
        doc.CullMode = "Back";
        doc.DepthWrite = true;
        doc.Nodes.push_back(MakePBRMasterNodeWithPins(
            { "BaseColor", "Opacity", "Displacement", "DisplacementMagnitude", "DisplacementCenter", "PixelDepthOffset", "SpecularAAStrength" }));
        AppendStandardSurfaceNetwork(doc);
        return doc;
    }

    MaterialGraphDocument BuildM_Clearcoat() {
        MaterialGraphDocument doc{};
        doc.Identity = 360302ull;
        doc.SchemaVersion = 1u;
        doc.Name = "M_Clearcoat";
        doc.ShadingModel = "DefaultLit";
        doc.SurfaceType = "Opaque";
        doc.CullMode = "Back";
        doc.DepthWrite = true;
        doc.Nodes.push_back(MakePBRMasterNodeWithPins(
            { "BaseColor", "Clearcoat", "ClearcoatRoughness", "WorldPositionOffset", "Displacement", "PixelDepthOffset", "SpecularAAStrength" }));
        AppendStandardSurfaceNetwork(doc);

        doc.Parameters.push_back({ "Clearcoat", MakeVal(T::Float, { 0.8f }) });
        doc.Parameters.push_back({ "ClearcoatRoughness", MakeVal(T::Float, { 0.04f }) });
        doc.Nodes.push_back(MakeParamRef(120u, "Clearcoat", T::Float));
        doc.Nodes.push_back(MakeParamRef(121u, "ClearcoatRoughness", T::Float));
        doc.Connections.push_back({ { 120u, "value" }, { 1u, "Clearcoat" } });
        doc.Connections.push_back({ { 121u, "value" }, { 1u, "ClearcoatRoughness" } });
        return doc;
    }

    MaterialGraphDocument BuildM_Subsurface() {
        MaterialGraphDocument doc{};
        doc.Identity = 360303ull;
        doc.SchemaVersion = 1u;
        doc.Name = "M_Subsurface";
        doc.ShadingModel = "DefaultLit";
        doc.SurfaceType = "Opaque";
        doc.CullMode = "Back";
        doc.DepthWrite = true;
        doc.Nodes.push_back(MakePBRMasterNodeWithPins(
            { "BaseColor", "SubsurfaceColor", "SubsurfaceRadius", "WorldPositionOffset", "Displacement", "PixelDepthOffset", "SpecularAAStrength" }));
        AppendStandardSurfaceNetwork(doc);

        doc.Parameters.push_back({ "SubsurfaceColor", MakeVal(T::Float3, { 1.0f, 0.72f, 0.62f }) });
        doc.Parameters.push_back({ "SubsurfaceRadius", MakeVal(T::Float, { 0.6f }) });
        doc.Nodes.push_back(MakeParamRef(120u, "SubsurfaceColor", T::Float3));
        doc.Nodes.push_back(MakeParamRef(121u, "SubsurfaceRadius", T::Float));
        doc.Connections.push_back({ { 120u, "value" }, { 1u, "SubsurfaceColor" } });
        doc.Connections.push_back({ { 121u, "value" }, { 1u, "SubsurfaceRadius" } });
        return doc;
    }

    MaterialGraphDocument BuildM_GlassRefraction() {
        MaterialGraphDocument doc{};
        doc.Identity = 360304ull;
        doc.SchemaVersion = 1u;
        doc.Name = "M_GlassRefraction";
        doc.ShadingModel = "DefaultLit";
        doc.SurfaceType = "Transparent";
        doc.CullMode = "Back";
        doc.DepthWrite = false;
        doc.Nodes.push_back(MakeBuiltinNode(1u, "PBRMasterOutput", 4u));
        AppendCorePBRNetwork(doc);

        doc.Parameters.push_back({ "Opacity", MakeVal(T::Float, { 0.25f }) });
        doc.Parameters.push_back({ "IOR", MakeVal(T::Float, { 1.52f }) });
        doc.Parameters.push_back({ "RefractionStrength", MakeVal(T::Float, { 1.0f }) });
        doc.Parameters.push_back({ "Thickness", MakeVal(T::Float, { 0.12f }) });
        doc.Parameters.push_back({ "AbsorptionColor", MakeVal(T::Float3, { 0.0f, 0.0f, 0.0f }) });
        doc.Parameters.push_back({ "Dispersion", MakeVal(T::Float, { 0.02f }) });

        doc.Nodes.push_back(MakeParamRef(10u, "Opacity", T::Float));
        doc.Nodes.push_back(MakeParamRef(11u, "IOR", T::Float));
        doc.Nodes.push_back(MakeParamRef(12u, "RefractionStrength", T::Float));
        doc.Nodes.push_back(MakeParamRef(13u, "Thickness", T::Float));
        doc.Nodes.push_back(MakeParamRef(14u, "AbsorptionColor", T::Float3));
        doc.Nodes.push_back(MakeParamRef(15u, "Dispersion", T::Float));

        doc.Connections.push_back({ { 10u, "value" }, { 1u, "Opacity" } });
        doc.Connections.push_back({ { 11u, "value" }, { 1u, "IOR" } });
        doc.Connections.push_back({ { 12u, "value" }, { 1u, "RefractionStrength" } });
        doc.Connections.push_back({ { 13u, "value" }, { 1u, "Thickness" } });
        doc.Connections.push_back({ { 14u, "value" }, { 1u, "AbsorptionColor" } });
        doc.Connections.push_back({ { 15u, "value" }, { 1u, "Dispersion" } });
        return doc;
    }

    MaterialGraphDocument BuildM_TerrainSplat() {
        MaterialGraphDocument doc{};
        doc.Identity = 360305ull;
        doc.SchemaVersion = 1u;
        doc.Name = "M_TerrainSplat";
        doc.ShadingModel = "DefaultLit";
        doc.SurfaceType = "Opaque";
        doc.CullMode = "Back";
        doc.DepthWrite = true;

        doc.Parameters.push_back({ "ChunkSliceIndex", MakeVal(T::Float, { 0.0f }) });
        doc.Parameters.push_back({ "LayerCount", MakeVal(T::Float, { 1.0f }) });
        doc.Parameters.push_back({ "TilingScale", MakeVal(T::Float, { 0.25f }) });
        doc.Parameters.push_back({ "DisplacementMagnitude", MakeVal(T::Float, { 0.0f }) });
        doc.Parameters.push_back({ "DisplacementCenter", MakeVal(T::Float, { 0.5f }) });
        doc.Parameters.push_back({ "RVTParams", MakeVal(T::Float4, { 16.0f, 32.0f, 16.0f, 0.0f }) });
        doc.Parameters.push_back({ "RVTOriginAndBorder", MakeVal(T::Float4, { 0.0f, 0.0f, 128.0f, 2.0f }) });

        doc.Nodes.push_back(MakeBuiltinNode(1u, "PBRMasterOutput", 12u));
        doc.Nodes.push_back(MakeBuiltinNode(2u, "InputUV", 0u));
        doc.Nodes.push_back(MakeParamRef(3u, "ChunkSliceIndex", T::Float));
        doc.Nodes.push_back(MakeParamRef(4u, "LayerCount", T::Float));
        doc.Nodes.push_back(MakeParamRef(5u, "TilingScale", T::Float));
        doc.Nodes.push_back(MakeBuiltinNode(6u, "TerrainSplatBlend", 0u));
        doc.Nodes.push_back(MakeParamRef(7u, "DisplacementMagnitude", T::Float));
        doc.Nodes.push_back(MakeParamRef(8u, "DisplacementCenter", T::Float));
        doc.Nodes.push_back(MakeParamRef(9u, "RVTParams", T::Float4));
        doc.Nodes.push_back(MakeParamRef(10u, "RVTOriginAndBorder", T::Float4));

        doc.Connections.push_back({ { 2u, "uv" }, { 6u, "uv" } });
        doc.Connections.push_back({ { 3u, "value" }, { 6u, "chunkSlice" } });
        doc.Connections.push_back({ { 4u, "value" }, { 6u, "layerCount" } });
        doc.Connections.push_back({ { 5u, "value" }, { 6u, "tilingScale" } });
        doc.Connections.push_back({ { 9u, "value" }, { 6u, "rvtParams" } });
        doc.Connections.push_back({ { 10u, "value" }, { 6u, "rvtOriginAndBorder" } });

        doc.Connections.push_back({ { 6u, "baseColor" }, { 1u, "BaseColor" } });
        doc.Connections.push_back({ { 6u, "metallic" }, { 1u, "Metallic" } });
        doc.Connections.push_back({ { 6u, "roughness" }, { 1u, "Roughness" } });
        doc.Connections.push_back({ { 6u, "normal" }, { 1u, "Normal" } });
        doc.Connections.push_back({ { 6u, "ao" }, { 1u, "AO" } });
        doc.Connections.push_back({ { 6u, "height" }, { 1u, "Displacement" } });
        doc.Connections.push_back({ { 7u, "value" }, { 1u, "DisplacementMagnitude" } });
        doc.Connections.push_back({ { 8u, "value" }, { 1u, "DisplacementCenter" } });
        return doc;
    }

    MaterialGraphDocument BuildM_Foliage() {
        MaterialGraphDocument doc{};
        doc.Identity = 360306ull;
        doc.SchemaVersion = 1u;
        doc.Name = "M_Foliage";
        doc.ShadingModel = "DefaultLit";
        doc.SurfaceType = "Cutout";
        doc.CullMode = "None";
        doc.DepthWrite = true;

        doc.Nodes.push_back(MakePBRMasterNodeWithPins(
            { "BaseColor", "SubsurfaceColor", "SubsurfaceRadius", "Opacity", "WorldPositionOffset", "TwoSidedFoliage" }));
        doc.Parameters.push_back({ "TwoSidedFoliage", MakeVal(T::Float, { 1.0f }) });
        doc.Nodes.push_back(MakeParamRef(110u, "TwoSidedFoliage", T::Float));

        doc.Parameters.push_back({ "BaseColor", MakeVal(T::Float3, { 0.22f, 0.48f, 0.16f }) });
        doc.Parameters.push_back({ "AlbedoTint", MakeVal(T::Float3, { 1.0f, 1.0f, 1.0f }) });
        doc.Parameters.push_back({ "GroundColorTint", MakeVal(T::Float3, { 0.35f, 0.30f, 0.18f }) });
        doc.Parameters.push_back({ "RootTintBlend", MakeVal(T::Float, { 0.35f }) });
        doc.Parameters.push_back({ "Roughness", MakeVal(T::Float, { 0.65f }) });
        doc.Parameters.push_back({ "WindStrength", MakeVal(T::Float, { 0.35f }) });
        doc.Parameters.push_back({ "WindFrequency", MakeVal(T::Float, { 1.5f }) });
        doc.Parameters.push_back({ "GrassMode", MakeVal(T::Float, { 1.0f }) });
        doc.Parameters.push_back({ "SubsurfaceColor", MakeVal(T::Float3, { 0.45f, 0.72f, 0.18f }) });
        doc.Parameters.push_back({ "SubsurfaceRadius", MakeVal(T::Float, { 0.6f }) });
        doc.Parameters.push_back({ "BacklightStrength", MakeVal(T::Float, { 0.6f }) });

        doc.Nodes.push_back(MakeBuiltinNode(2u, "InputUV", 0u));
        doc.Nodes.push_back(MakeTexParamNode(3u, "AlbedoMap", "textures/default_albedo.png", "sRGB", "White"));
        doc.Nodes.push_back(MakeParamRef(4u, "BaseColor", T::Float3));
        doc.Nodes.push_back(MakeStaticSwitchNode(5u, "UseAlbedoMap", T::Float3, false));
        doc.Nodes.push_back(MakeConst(6u, T::Float, { 1.0f }));
        doc.Nodes.push_back(MakeStaticSwitchNode(7u, "UseAlbedoMap", T::Float, false)); // Opacity alpha
        doc.Nodes.push_back(MakeTexParamNode(8u, "NormalMap", "textures/default_normal.png", "Linear", "FlatNormal"));
        doc.Nodes.push_back(MakeBuiltinNode(9u, "UnpackNormal", 0u));
        doc.Nodes.push_back(MakeConst(10u, T::Float3, { 0.0f, 0.0f, 1.0f }));
        doc.Nodes.push_back(MakeStaticSwitchNode(11u, "UseNormalMap", T::Float3, false));
        doc.Nodes.push_back(MakeTexParamNode(12u, "ORMMap", "textures/default_orm.png", "Linear", "White"));
        doc.Nodes.push_back(MakeTypedNode(13u, "Split", { T::Float3 }));
        doc.Nodes.push_back(MakeParamRef(14u, "Roughness", T::Float));
        doc.Nodes.push_back(MakeTypedNode(15u, "Multiply", { T::Float, T::Float }));
        doc.Nodes.push_back(MakeStaticSwitchNode(16u, "UseORMMap", T::Float, false));
        doc.Nodes.push_back(MakeStaticSwitchNode(17u, "UseORMMap", T::Float, false)); // AO

        doc.Nodes.push_back(MakeBuiltinNode(18u, "VertexColor", 0u));
        doc.Nodes.push_back(MakeParamRef(19u, "GroundColorTint", T::Float3));
        doc.Nodes.push_back(MakeParamRef(20u, "RootTintBlend", T::Float));
        doc.Nodes.push_back(MakeParamRef(21u, "WindStrength", T::Float));
        doc.Nodes.push_back(MakeParamRef(22u, "WindFrequency", T::Float));
        doc.Nodes.push_back(MakeParamRef(23u, "GrassMode", T::Float));
        doc.Nodes.push_back(MakeParamRef(24u, "SubsurfaceColor", T::Float3));
        doc.Nodes.push_back(MakeParamRef(25u, "BacklightStrength", T::Float));
        doc.Nodes.push_back(MakeParamRef(26u, "SubsurfaceRadius", T::Float));
        doc.Nodes.push_back(MakeBuiltinNode(27u, "FoliageWindBend", 0u));
        doc.Nodes.push_back(MakeParamRef(28u, "AlbedoTint", T::Float3));
        doc.Nodes.push_back(MakeTypedNode(29u, "Multiply", { T::Float3, T::Float3 }));

        doc.Connections = {
            { { 110u, "value" }, { 1u, "TwoSidedFoliage" } },
            { { 2u, "uv" }, { 3u, "uv" } },
            { { 3u, "rgb" }, { 29u, "a" } },
            { { 28u, "value" }, { 29u, "b" } },
            { { 29u, "result" }, { 5u, "true" } },
            { { 4u, "value" }, { 5u, "false" } },
            { { 3u, "a" }, { 7u, "true" } },
            { { 6u, "value" }, { 7u, "false" } },
            { { 7u, "result" }, { 1u, "Opacity" } },
            { { 2u, "uv" }, { 8u, "uv" } },
            { { 8u, "rgb" }, { 9u, "rgb" } },
            { { 9u, "normal" }, { 11u, "true" } },
            { { 10u, "value" }, { 11u, "false" } },
            { { 11u, "result" }, { 1u, "Normal" } },
            { { 2u, "uv" }, { 12u, "uv" } },
            { { 12u, "rgb" }, { 13u, "in" } },
            { { 13u, "g" }, { 15u, "a" } },
            { { 14u, "value" }, { 15u, "b" } },
            { { 15u, "result" }, { 16u, "true" } },
            { { 14u, "value" }, { 16u, "false" } },
            { { 16u, "result" }, { 1u, "Roughness" } },
            { { 13u, "r" }, { 17u, "true" } },
            { { 6u, "value" }, { 17u, "false" } },
            { { 17u, "result" }, { 1u, "AO" } },
            { { 5u, "result" }, { 27u, "baseColor" } },
            { { 19u, "value" }, { 27u, "groundColorTint" } },
            { { 20u, "value" }, { 27u, "rootTintBlend" } },
            { { 18u, "rgb" }, { 27u, "vertexWeights" } },
            { { 21u, "value" }, { 27u, "windStrength" } },
            { { 22u, "value" }, { 27u, "windFrequency" } },
            { { 23u, "value" }, { 27u, "grassMode" } },
            { { 24u, "value" }, { 27u, "subsurfaceTint" } },
            { { 25u, "value" }, { 27u, "backlightStrength" } },
            { { 27u, "baseColor" }, { 1u, "BaseColor" } },
            { { 27u, "subsurfaceColor" }, { 1u, "SubsurfaceColor" } },
            { { 26u, "value" }, { 1u, "SubsurfaceRadius" } },
            { { 27u, "worldPositionOffset" }, { 1u, "WorldPositionOffset" } }
        };
        return doc;
    }

    MaterialGraphDocument BuildM_Decal() {
        MaterialGraphDocument doc{};
        doc.Identity = 360307ull;
        doc.SchemaVersion = 1u;
        doc.Name = "M_Decal";
        doc.ShadingModel = "DefaultLit";
        doc.SurfaceType = "Transparent";
        doc.CullMode = "Back";
        doc.DepthWrite = false;

        doc.Nodes.push_back(MakePBRMasterNodeWithPins({ "BaseColor", "Opacity" }));
        doc.Parameters.push_back({ "BaseColor", MakeVal(T::Float3, { 0.8f, 0.8f, 0.8f }) });
        doc.Parameters.push_back({ "BaseColorTint", MakeVal(T::Float3, { 1.0f, 1.0f, 1.0f }) });
        doc.Parameters.push_back({ "Roughness", MakeVal(T::Float, { 0.55f }) });
        doc.Parameters.push_back({ "Metallic", MakeVal(T::Float, { 0.0f }) });
        doc.Parameters.push_back({ "Opacity", MakeVal(T::Float, { 0.9f }) });
        doc.Parameters.push_back({ "EmissiveColor", MakeVal(T::Float3, { 0.0f, 0.0f, 0.0f }) });

        doc.Nodes.push_back(MakeBuiltinNode(2u, "InputUV", 0u));
        doc.Nodes.push_back(MakeTexParamNode(3u, "AlbedoMap", "textures/default_albedo.png", "sRGB", "White"));
        doc.Nodes.push_back(MakeParamRef(4u, "BaseColor", T::Float3));
        doc.Nodes.push_back(MakeStaticSwitchNode(5u, "UseAlbedoMap", T::Float3, false));
        doc.Nodes.push_back(MakeParamRef(6u, "BaseColorTint", T::Float3));
        doc.Nodes.push_back(MakeTypedNode(7u, "Multiply", { T::Float3, T::Float3 }));
        doc.Nodes.push_back(MakeParamRef(8u, "Opacity", T::Float));
        doc.Nodes.push_back(MakeTypedNode(9u, "Multiply", { T::Float, T::Float }));
        doc.Nodes.push_back(MakeStaticSwitchNode(10u, "UseAlbedoMap", T::Float, false));
        doc.Nodes.push_back(MakeTexParamNode(11u, "NormalMap", "textures/default_normal.png", "Linear", "FlatNormal"));
        doc.Nodes.push_back(MakeBuiltinNode(12u, "UnpackNormal", 0u));
        doc.Nodes.push_back(MakeConst(13u, T::Float3, { 0.0f, 0.0f, 1.0f }));
        doc.Nodes.push_back(MakeStaticSwitchNode(14u, "UseNormalMap", T::Float3, false));
        doc.Nodes.push_back(MakeTexParamNode(15u, "ORMMap", "textures/default_orm.png", "Linear", "White"));
        doc.Nodes.push_back(MakeTypedNode(16u, "Split", { T::Float3 }));
        doc.Nodes.push_back(MakeParamRef(17u, "Roughness", T::Float));
        doc.Nodes.push_back(MakeTypedNode(18u, "Multiply", { T::Float, T::Float }));
        doc.Nodes.push_back(MakeStaticSwitchNode(19u, "UseORMMap", T::Float, false));
        doc.Nodes.push_back(MakeParamRef(20u, "Metallic", T::Float));
        doc.Nodes.push_back(MakeTypedNode(21u, "Multiply", { T::Float, T::Float }));
        doc.Nodes.push_back(MakeStaticSwitchNode(22u, "UseORMMap", T::Float, false));
        doc.Nodes.push_back(MakeParamRef(23u, "EmissiveColor", T::Float3));

        doc.Connections = {
            { { 2u, "uv" }, { 3u, "uv" } },
            { { 3u, "rgb" }, { 5u, "true" } },
            { { 4u, "value" }, { 5u, "false" } },
            { { 5u, "result" }, { 7u, "a" } },
            { { 6u, "value" }, { 7u, "b" } },
            { { 7u, "result" }, { 1u, "BaseColor" } },
            { { 3u, "a" }, { 9u, "a" } },
            { { 8u, "value" }, { 9u, "b" } },
            { { 9u, "result" }, { 10u, "true" } },
            { { 8u, "value" }, { 10u, "false" } },
            { { 10u, "result" }, { 1u, "Opacity" } },
            { { 2u, "uv" }, { 11u, "uv" } },
            { { 11u, "rgb" }, { 12u, "rgb" } },
            { { 12u, "normal" }, { 14u, "true" } },
            { { 13u, "value" }, { 14u, "false" } },
            { { 14u, "result" }, { 1u, "Normal" } },
            { { 2u, "uv" }, { 15u, "uv" } },
            { { 15u, "rgb" }, { 16u, "in" } },
            { { 16u, "g" }, { 18u, "a" } },
            { { 17u, "value" }, { 18u, "b" } },
            { { 18u, "result" }, { 19u, "true" } },
            { { 17u, "value" }, { 19u, "false" } },
            { { 19u, "result" }, { 1u, "Roughness" } },
            { { 16u, "b" }, { 21u, "a" } },
            { { 20u, "value" }, { 21u, "b" } },
            { { 21u, "result" }, { 22u, "true" } },
            { { 20u, "value" }, { 22u, "false" } },
            { { 22u, "result" }, { 1u, "Metallic" } },
            { { 23u, "value" }, { 1u, "Emission" } }
        };
        return doc;
    }

    MaterialGraphDocument BuildM_Skin() {
        MaterialGraphDocument doc{};
        doc.Identity = 360309ull;
        doc.SchemaVersion = 2u;
        doc.Name = "M_Skin";
        doc.ShadingModel = "SubsurfaceProfile";
        doc.SubsurfaceProfilePath = BuiltinSubsurfaceProfiles::kDefaultSkin;
        doc.SurfaceType = "Opaque";
        doc.CullMode = "Back";
        doc.DepthWrite = true;
        doc.Nodes.push_back(MakePBRMasterNodeWithPins(
            { "BaseColor", "Opacity", "Thickness", "Specular", "WorldPositionOffset", "Displacement", "PixelDepthOffset" }));
        AppendStandardSurfaceNetwork(doc);

        doc.Parameters.push_back({ "SubsurfaceOpacity", MakeVal(T::Float, { 1.0f }) });
        doc.Parameters.push_back({ "Thickness", MakeVal(T::Float, { 0.06f }) });
        doc.Nodes.push_back(MakeParamRef(120u, "SubsurfaceOpacity", T::Float));
        doc.Nodes.push_back(MakeParamRef(121u, "Thickness", T::Float));
        doc.Connections.push_back({ { 120u, "value" }, { 1u, "Opacity" } });
        doc.Connections.push_back({ { 121u, "value" }, { 1u, "Thickness" } });
        return doc;
    }

    MaterialGraphDocument BuildM_Eye() {
        MaterialGraphDocument doc{};
        doc.Identity = 360310ull;
        doc.SchemaVersion = 2u;
        doc.Name = "M_Eye";
        doc.ShadingModel = "Eye";
        doc.SurfaceType = "Opaque";
        doc.CullMode = "Back";
        doc.DepthWrite = true;

        doc.Parameters = {
            { "IrisCenterUV", MakeVal(T::Float2, { 0.5f, 0.5f }) },
            { "IrisRadius", MakeVal(T::Float, { 0.28f }) },
            { "CorneaIOR", MakeVal(T::Float, { 1.336f }) },
            { "IrisDepth", MakeVal(T::Float, { 0.18f }) },
            { "LimbusDarkening", MakeVal(T::Float, { 0.45f }) },
            { "IrisConcavity", MakeVal(T::Float, { 0.35f }) },
            { "PupilRadius", MakeVal(T::Float, { 0.32f }) },
            { "ScleraColor", MakeVal(T::Float3, { 0.88f, 0.85f, 0.82f }) },
            { "IrisColor", MakeVal(T::Float3, { 0.18f, 0.42f, 0.62f }) },
            { "CorneaRoughness", MakeVal(T::Float, { 0.05f }) },
            { "ScleraRoughness", MakeVal(T::Float, { 0.28f }) },
            { "CorneaSpecular", MakeVal(T::Float, { 0.55f }) },
            { "IrisNormalBias", MakeVal(T::Float3, { 0.0f, 0.0f, 0.0f }) }
        };

        doc.Nodes.push_back(MakePBRMasterNodeWithPins(
            { "BaseColor", "Roughness", "Specular", "WorldPositionOffset", "IrisNormal", "IrisMask", "IrisDistance" }));

        doc.Nodes.push_back(MakeBuiltinNode(2u, "InputUV"));
        doc.Nodes.push_back(MakeBuiltinNode(3u, "ViewDirection"));
        doc.Nodes.push_back(MakeBuiltinNode(4u, "WorldNormal"));
        doc.Nodes.push_back(MakeBuiltinNode(5u, "WorldTangent"));

        doc.Nodes.push_back(MakeParamRef(6u, "IrisCenterUV", T::Float2));
        doc.Nodes.push_back(MakeParamRef(7u, "IrisRadius", T::Float));
        doc.Nodes.push_back(MakeParamRef(8u, "CorneaIOR", T::Float));
        doc.Nodes.push_back(MakeParamRef(9u, "IrisDepth", T::Float));
        doc.Nodes.push_back(MakeParamRef(10u, "LimbusDarkening", T::Float));
        doc.Nodes.push_back(MakeParamRef(11u, "IrisConcavity", T::Float));
        doc.Nodes.push_back(MakeParamRef(12u, "PupilRadius", T::Float));
        doc.Nodes.push_back(MakeParamRef(13u, "ScleraColor", T::Float3));
        doc.Nodes.push_back(MakeParamRef(14u, "IrisColor", T::Float3));
        doc.Nodes.push_back(MakeParamRef(15u, "CorneaRoughness", T::Float));
        doc.Nodes.push_back(MakeParamRef(16u, "ScleraRoughness", T::Float));
        doc.Nodes.push_back(MakeParamRef(17u, "CorneaSpecular", T::Float));
        doc.Nodes.push_back(MakeParamRef(18u, "IrisNormalBias", T::Float3));

        MaterialGraphNode eyeCall{};
        eyeCall.ID = 19u;
        eyeCall.Type = "MaterialFunctionCall";
        eyeCall.Properties = { { "functionPath", std::string(MaterialFunctionRegistry::kEyeRefraction), {} } };
        eyeCall.Inputs = {
            { "uv", T::Float2, MakeVal(T::Float2, { 0.5f, 0.5f }), {} },
            { "viewDirWS", T::Float3, MakeVal(T::Float3, { 0.0f, 0.0f, 1.0f }), {} },
            { "worldNormal", T::Float3, MakeVal(T::Float3, { 0.0f, 0.0f, 1.0f }), {} },
            { "worldTangent", T::Float3, MakeVal(T::Float3, { 1.0f, 0.0f, 0.0f }), {} },
            { "tangentSign", T::Float, MakeVal(T::Float, { 1.0f }), {} },
            { "irisCenterUV", T::Float2, MakeVal(T::Float2, { 0.5f, 0.5f }), {} },
            { "irisRadius", T::Float, MakeVal(T::Float, { 0.28f }), {} },
            { "ior", T::Float, MakeVal(T::Float, { 1.336f }), {} },
            { "irisDepth", T::Float, MakeVal(T::Float, { 0.18f }), {} },
            { "limbusDarkening", T::Float, MakeVal(T::Float, { 0.45f }), {} },
            { "irisConcavity", T::Float, MakeVal(T::Float, { 0.35f }), {} }
        };
        eyeCall.Outputs = {
            { "refractedUV", T::Float2, {} },
            { "irisMask", T::Float, {} },
            { "limbusFactor", T::Float, {} },
            { "irisDistance", T::Float, {} },
            { "irisNormalTS", T::Float3, {} }
        };
        doc.Nodes.push_back(std::move(eyeCall));

        // Refracted radial distance & pupil mask
        doc.Nodes.push_back(MakeTypedNode(20u, "Subtract", { T::Float2, T::Float2 }));
        doc.Nodes.push_back(MakeTypedNode(21u, "Length", { T::Float2 }));
        doc.Nodes.push_back(MakeConst(22u, T::Float, { 0.001f }));
        doc.Nodes.push_back(MakeTypedNode(23u, "Max", { T::Float, T::Float }));
        doc.Nodes.push_back(MakeTypedNode(24u, "Divide", { T::Float, T::Float }));
        doc.Nodes.push_back(MakeConst(25u, T::Float, { 0.04f }));
        doc.Nodes.push_back(MakeTypedNode(26u, "Subtract", { T::Float, T::Float }));
        doc.Nodes.push_back(MakeTypedNode(27u, "Add", { T::Float, T::Float }));
        doc.Nodes.push_back(MakeTypedNode(28u, "Smoothstep", { T::Float, T::Float, T::Float }));
        doc.Nodes.push_back(MakeTypedNode(29u, "Multiply", { T::Float, T::Float })); // pupil * limbusFactor
        doc.Nodes.push_back(MakeTypedNode(30u, "Multiply", { T::Float3, T::Float })); // irisShaded
        doc.Nodes.push_back(MakeTypedNode(31u, "Lerp", { T::Float3, T::Float3, T::Float })); // BaseColor
        doc.Nodes.push_back(MakeTypedNode(32u, "Lerp", { T::Float, T::Float, T::Float }));   // Roughness

        // IrisNormal = normalize(irisNormalTS + IrisNormalBias)
        doc.Nodes.push_back(MakeTypedNode(33u, "Add", { T::Float3, T::Float3 }));
        doc.Nodes.push_back(MakeTypedNode(34u, "Normalize", { T::Float3 }));

        // Constants for Metallic=0, AO=1, Normal=(0,0,1)
        doc.Nodes.push_back(MakeConst(35u, T::Float, { 0.0f }));
        doc.Nodes.push_back(MakeConst(36u, T::Float, { 1.0f }));
        doc.Nodes.push_back(MakeConst(37u, T::Float3, { 0.0f, 0.0f, 1.0f }));

        doc.Connections = {
            { { 2u, "uv" }, { 19u, "uv" } },
            { { 3u, "direction" }, { 19u, "viewDirWS" } },
            { { 4u, "normal" }, { 19u, "worldNormal" } },
            { { 5u, "tangent" }, { 19u, "worldTangent" } },
            { { 5u, "sign" }, { 19u, "tangentSign" } },
            { { 6u, "value" }, { 19u, "irisCenterUV" } },
            { { 7u, "value" }, { 19u, "irisRadius" } },
            { { 8u, "value" }, { 19u, "ior" } },
            { { 9u, "value" }, { 19u, "irisDepth" } },
            { { 10u, "value" }, { 19u, "limbusDarkening" } },
            { { 11u, "value" }, { 19u, "irisConcavity" } },

            { { 19u, "refractedUV" }, { 20u, "a" } }, { { 6u, "value" }, { 20u, "b" } },
            { { 20u, "result" }, { 21u, "x" } },
            { { 7u, "value" }, { 23u, "a" } }, { { 22u, "value" }, { 23u, "b" } },
            { { 21u, "result" }, { 24u, "a" } }, { { 23u, "result" }, { 24u, "b" } },
            { { 12u, "value" }, { 26u, "a" } }, { { 25u, "value" }, { 26u, "b" } },
            { { 12u, "value" }, { 27u, "a" } }, { { 25u, "value" }, { 27u, "b" } },
            { { 26u, "result" }, { 28u, "min" } }, { { 27u, "result" }, { 28u, "max" } }, { { 24u, "result" }, { 28u, "x" } },
            { { 28u, "result" }, { 29u, "a" } }, { { 19u, "limbusFactor" }, { 29u, "b" } },
            { { 14u, "value" }, { 30u, "a" } }, { { 29u, "result" }, { 30u, "b" } },
            { { 13u, "value" }, { 31u, "a" } }, { { 30u, "result" }, { 31u, "b" } }, { { 19u, "irisMask" }, { 31u, "alpha" } },
            { { 16u, "value" }, { 32u, "a" } }, { { 15u, "value" }, { 32u, "b" } }, { { 19u, "irisMask" }, { 32u, "alpha" } },

            { { 19u, "irisNormalTS" }, { 33u, "a" } }, { { 18u, "value" }, { 33u, "b" } },
            { { 33u, "result" }, { 34u, "x" } },

            { { 31u, "result" }, { 1u, "BaseColor" } },
            { { 35u, "value" }, { 1u, "Metallic" } },
            { { 32u, "result" }, { 1u, "Roughness" } },
            { { 37u, "value" }, { 1u, "Normal" } },
            { { 36u, "value" }, { 1u, "AO" } },
            { { 17u, "value" }, { 1u, "Specular" } },
            { { 34u, "result" }, { 1u, "IrisNormal" } },
            { { 19u, "irisMask" }, { 1u, "IrisMask" } },
            { { 19u, "irisDistance" }, { 1u, "IrisDistance" } }
        };
        return doc;
    }

    MaterialGraphDocument BuildM_Hair() {
        MaterialGraphDocument doc{};
        doc.Identity = 360311ull;
        doc.SchemaVersion = 2u;
        doc.Name = "M_Hair";
        doc.ShadingModel = "Hair";
        doc.SurfaceType = "Cutout";
        doc.CullMode = "None";
        doc.DepthWrite = true;

        doc.Parameters = {
            { "RootColor", MakeVal(T::Float3, { 0.08f, 0.04f, 0.02f }) },
            { "TipColor", MakeVal(T::Float3, { 0.28f, 0.16f, 0.08f }) },
            { "Roughness", MakeVal(T::Float, { 0.32f }) },
            { "Specular", MakeVal(T::Float, { 0.5f }) },
            { "Scatter", MakeVal(T::Float, { 0.35f }) },
            { "Backlit", MakeVal(T::Float, { 0.5f }) },
            { "TangentShift", MakeVal(T::Float, { 0.0f }) },
            { "AlphaMaskCutoff", MakeVal(T::Float, { 0.35f }) },
            { "StrandFrequency", MakeVal(T::Float, { 24.0f }) }
        };

        doc.Nodes.push_back(MakePBRMasterNodeWithPins(
            { "BaseColor", "Roughness", "Opacity", "Specular", "WorldPositionOffset", "Tangent", "Scatter", "Backlit" }));

        doc.Nodes.push_back(MakeBuiltinNode(2u, "InputUV"));
        doc.Nodes.push_back(MakeTypedNode(3u, "Split", { T::Float2 }));
        doc.Nodes.push_back(MakeParamRef(4u, "RootColor", T::Float3));
        doc.Nodes.push_back(MakeParamRef(5u, "TipColor", T::Float3));
        doc.Nodes.push_back(MakeParamRef(6u, "Roughness", T::Float));
        doc.Nodes.push_back(MakeParamRef(7u, "Specular", T::Float));
        doc.Nodes.push_back(MakeParamRef(8u, "Scatter", T::Float));
        doc.Nodes.push_back(MakeParamRef(9u, "Backlit", T::Float));
        doc.Nodes.push_back(MakeParamRef(10u, "TangentShift", T::Float));
        doc.Nodes.push_back(MakeParamRef(11u, "AlphaMaskCutoff", T::Float));
        doc.Nodes.push_back(MakeParamRef(12u, "StrandFrequency", T::Float));

        // Root-to-tip blend along uv.y
        doc.Nodes.push_back(MakeTypedNode(13u, "Saturate", { T::Float }));
        doc.Nodes.push_back(MakeTypedNode(14u, "Lerp", { T::Float3, T::Float3, T::Float }));

        // Procedural hair strand pattern: 0.5 + 0.5 * sin(uv.x * StrandFrequency * 6.283185)
        doc.Nodes.push_back(MakeConst(15u, T::Float, { 6.283185f }));
        doc.Nodes.push_back(MakeTypedNode(16u, "Multiply", { T::Float, T::Float }));
        doc.Nodes.push_back(MakeTypedNode(17u, "Multiply", { T::Float, T::Float }));
        doc.Nodes.push_back(MakeTypedNode(18u, "Sin", { T::Float }));
        doc.Nodes.push_back(MakeConst(19u, T::Float, { 0.5f }));
        doc.Nodes.push_back(MakeTypedNode(20u, "Multiply", { T::Float, T::Float }));
        doc.Nodes.push_back(MakeTypedNode(21u, "Add", { T::Float, T::Float })); // strandWave in [0, 1]

        // BaseColor * lerp(0.82, 1.08, strandWave)
        doc.Nodes.push_back(MakeConst(22u, T::Float, { 0.82f }));
        doc.Nodes.push_back(MakeConst(23u, T::Float, { 1.08f }));
        doc.Nodes.push_back(MakeTypedNode(24u, "Lerp", { T::Float, T::Float, T::Float }));
        doc.Nodes.push_back(MakeTypedNode(25u, "Multiply", { T::Float3, T::Float }));

        // Hair card cutout envelope: (1 - (2*|uv.x - 0.5|)^2) * (1 - 0.35 * uv.y^2)
        doc.Nodes.push_back(MakeTypedNode(26u, "Subtract", { T::Float, T::Float }));
        doc.Nodes.push_back(MakeTypedNode(27u, "Abs", { T::Float }));
        doc.Nodes.push_back(MakeConst(28u, T::Float, { 2.0f }));
        doc.Nodes.push_back(MakeTypedNode(29u, "Multiply", { T::Float, T::Float }));
        doc.Nodes.push_back(MakeTypedNode(30u, "Multiply", { T::Float, T::Float }));
        doc.Nodes.push_back(MakeTypedNode(31u, "OneMinus", { T::Float }));
        doc.Nodes.push_back(MakeTypedNode(32u, "Multiply", { T::Float, T::Float })); // v^2
        doc.Nodes.push_back(MakeConst(33u, T::Float, { 0.35f }));
        doc.Nodes.push_back(MakeTypedNode(34u, "Multiply", { T::Float, T::Float }));
        doc.Nodes.push_back(MakeTypedNode(35u, "OneMinus", { T::Float }));
        doc.Nodes.push_back(MakeTypedNode(36u, "Multiply", { T::Float, T::Float })); // cardEnvelope

        // strandCoverage = lerp(0.55, 1.0, strandWave) * cardEnvelope
        doc.Nodes.push_back(MakeConst(37u, T::Float, { 0.55f }));
        doc.Nodes.push_back(MakeConst(38u, T::Float, { 1.0f }));
        doc.Nodes.push_back(MakeTypedNode(39u, "Lerp", { T::Float, T::Float, T::Float }));
        doc.Nodes.push_back(MakeTypedNode(40u, "Multiply", { T::Float, T::Float }));

        // Opacity = saturate(strandCoverage - AlphaMaskCutoff + 0.5)
        doc.Nodes.push_back(MakeTypedNode(41u, "Subtract", { T::Float, T::Float }));
        doc.Nodes.push_back(MakeTypedNode(42u, "Add", { T::Float, T::Float }));
        doc.Nodes.push_back(MakeTypedNode(43u, "Saturate", { T::Float }));

        // Tangent = normalize(float3(TangentShift, 1.0, 0.0))
        doc.Nodes.push_back(MakeConst(44u, T::Float, { 0.0f }));
        doc.Nodes.push_back(MakeTypedNode(45u, "Combine", { T::Float, T::Float, T::Float, T::Float }));
        doc.Nodes.push_back(MakeTypedNode(46u, "Normalize", { T::Float3 }));
        doc.Nodes.push_back(MakeConst(47u, T::Float3, { 0.0f, 0.0f, 1.0f }));

        doc.Connections = {
            { { 2u, "uv" }, { 3u, "in" } },
            { { 3u, "g" }, { 13u, "x" } },
            { { 4u, "value" }, { 14u, "a" } }, { { 5u, "value" }, { 14u, "b" } }, { { 13u, "result" }, { 14u, "alpha" } },

            { { 3u, "r" }, { 16u, "a" } }, { { 12u, "value" }, { 16u, "b" } },
            { { 16u, "result" }, { 17u, "a" } }, { { 15u, "value" }, { 17u, "b" } },
            { { 17u, "result" }, { 18u, "x" } },
            { { 18u, "result" }, { 20u, "a" } }, { { 19u, "value" }, { 20u, "b" } },
            { { 20u, "result" }, { 21u, "a" } }, { { 19u, "value" }, { 21u, "b" } },

            { { 22u, "value" }, { 24u, "a" } }, { { 23u, "value" }, { 24u, "b" } }, { { 21u, "result" }, { 24u, "alpha" } },
            { { 14u, "result" }, { 25u, "a" } }, { { 24u, "result" }, { 25u, "b" } },

            { { 3u, "r" }, { 26u, "a" } }, { { 19u, "value" }, { 26u, "b" } },
            { { 26u, "result" }, { 27u, "x" } },
            { { 27u, "result" }, { 29u, "a" } }, { { 28u, "value" }, { 29u, "b" } },
            { { 29u, "result" }, { 30u, "a" } }, { { 29u, "result" }, { 30u, "b" } },
            { { 30u, "result" }, { 31u, "x" } },
            { { 13u, "result" }, { 32u, "a" } }, { { 13u, "result" }, { 32u, "b" } },
            { { 32u, "result" }, { 34u, "a" } }, { { 33u, "value" }, { 34u, "b" } },
            { { 34u, "result" }, { 35u, "x" } },
            { { 31u, "result" }, { 36u, "a" } }, { { 35u, "result" }, { 36u, "b" } },

            { { 37u, "value" }, { 39u, "a" } }, { { 38u, "value" }, { 39u, "b" } }, { { 21u, "result" }, { 39u, "alpha" } },
            { { 39u, "result" }, { 40u, "a" } }, { { 36u, "result" }, { 40u, "b" } },
            { { 40u, "result" }, { 41u, "a" } }, { { 11u, "value" }, { 41u, "b" } },
            { { 41u, "result" }, { 42u, "a" } }, { { 19u, "value" }, { 42u, "b" } },
            { { 42u, "result" }, { 43u, "x" } },

            { { 10u, "value" }, { 45u, "r" } }, { { 38u, "value" }, { 45u, "g" } },
            { { 44u, "value" }, { 45u, "b" } }, { { 44u, "value" }, { 45u, "a" } },
            { { 45u, "rgb" }, { 46u, "x" } },

            { { 25u, "result" }, { 1u, "BaseColor" } },
            { { 44u, "value" }, { 1u, "Metallic" } },
            { { 6u, "value" }, { 1u, "Roughness" } },
            { { 47u, "value" }, { 1u, "Normal" } },
            { { 38u, "value" }, { 1u, "AO" } },
            { { 43u, "result" }, { 1u, "Opacity" } },
            { { 7u, "value" }, { 1u, "Specular" } },
            { { 46u, "result" }, { 1u, "Tangent" } },
            { { 8u, "value" }, { 1u, "Scatter" } },
            { { 9u, "value" }, { 1u, "Backlit" } }
        };
        return doc;
    }

    MaterialGraphDocument BuildM_SingleLayerWater() {
        MaterialGraphDocument doc{};
        doc.Identity = 360312ull;
        doc.SchemaVersion = 2u;
        doc.Name = "M_SingleLayerWater";
        doc.ShadingModel = "SingleLayerWater";
        doc.SurfaceType = "Opaque";
        doc.CullMode = "Back";
        doc.DepthWrite = true;

        doc.Parameters = {
            { "BaseColor", MakeVal(T::Float3, { 0.05f, 0.25f, 0.30f }) },
            { "Roughness", MakeVal(T::Float, { 0.06f }) },
            { "Specular", MakeVal(T::Float, { 0.5f }) },
            { "Normal", MakeVal(T::Float3, { 0.0f, 0.0f, 1.0f }) },
            { "IOR", MakeVal(T::Float, { 1.333f }) },
            { "RefractionStrength", MakeVal(T::Float, { 0.35f }) },
            { "AbsorptionCoefficients", MakeVal(T::Float3, { 0.45f, 0.14f, 0.05f }) },
            { "ScatteringCoefficients", MakeVal(T::Float3, { 0.02f, 0.06f, 0.10f }) },
            { "PhaseG", MakeVal(T::Float, { 0.35f }) }
        };

        doc.Nodes.push_back(MakePBRMasterNodeWithPins({
            "BaseColor", "Roughness", "Normal", "Specular",
            "IOR", "RefractionStrength", "AbsorptionColor",
            "ScatteringCoefficients", "PhaseG", "WorldPositionOffset"
        }));

        doc.Nodes.push_back(MakeParamRef(2u, "BaseColor", T::Float3));
        doc.Nodes.push_back(MakeConst(3u, T::Float, { 0.0f })); // Metallic
        doc.Nodes.push_back(MakeParamRef(4u, "Roughness", T::Float));
        doc.Nodes.push_back(MakeParamRef(5u, "Normal", T::Float3));
        doc.Nodes.push_back(MakeConst(6u, T::Float, { 1.0f })); // AO
        doc.Nodes.push_back(MakeParamRef(7u, "Specular", T::Float));
        doc.Nodes.push_back(MakeParamRef(8u, "IOR", T::Float));
        doc.Nodes.push_back(MakeParamRef(9u, "RefractionStrength", T::Float));
        doc.Nodes.push_back(MakeParamRef(10u, "AbsorptionCoefficients", T::Float3));
        doc.Nodes.push_back(MakeParamRef(11u, "ScatteringCoefficients", T::Float3));
        doc.Nodes.push_back(MakeParamRef(12u, "PhaseG", T::Float));

        doc.Connections = {
            { { 2u, "value" }, { 1u, "BaseColor" } },
            { { 3u, "value" }, { 1u, "Metallic" } },
            { { 4u, "value" }, { 1u, "Roughness" } },
            { { 5u, "value" }, { 1u, "Normal" } },
            { { 6u, "value" }, { 1u, "AO" } },
            { { 7u, "value" }, { 1u, "Specular" } },
            { { 8u, "value" }, { 1u, "IOR" } },
            { { 9u, "value" }, { 1u, "RefractionStrength" } },
            { { 10u, "value" }, { 1u, "AbsorptionColor" } },
            { { 11u, "value" }, { 1u, "ScatteringCoefficients" } },
            { { 12u, "value" }, { 1u, "PhaseG" } }
        };
        return doc;
    }

    MaterialGraphDocument BuildM_ThinGlass() {
        MaterialGraphDocument doc{};
        doc.Identity = 360313ull;
        doc.SchemaVersion = 2u;
        doc.Name = "M_ThinGlass";
        doc.ShadingModel = "ThinTranslucent";
        doc.SurfaceType = "Transparent";
        doc.BlendMode = "Translucent";
        doc.CullMode = "None";
        doc.DepthWrite = false;

        doc.Parameters = {
            { "BaseColor", MakeVal(T::Float3, { 0.92f, 0.98f, 0.94f }) },
            { "Roughness", MakeVal(T::Float, { 0.04f }) },
            { "Normal", MakeVal(T::Float3, { 0.0f, 0.0f, 1.0f }) },
            { "Emission", MakeVal(T::Float3, { 0.0f, 0.0f, 0.0f }) },
            { "Opacity", MakeVal(T::Float, { 0.02f }) },
            { "IOR", MakeVal(T::Float, { 1.5f }) },
            { "TransmittanceColor", MakeVal(T::Float3, { 0.18f, 0.78f, 0.34f }) }
        };

        doc.Nodes.push_back(MakePBRMasterNodeWithPins({
            "BaseColor", "Roughness", "Normal", "Emission", "Opacity", "IOR", "TransmittanceColor"
        }));

        doc.Nodes.push_back(MakeParamRef(2u, "BaseColor", T::Float3));
        doc.Nodes.push_back(MakeConst(3u, T::Float, { 0.0f })); // Metallic
        doc.Nodes.push_back(MakeParamRef(4u, "Roughness", T::Float));
        doc.Nodes.push_back(MakeParamRef(5u, "Normal", T::Float3));
        doc.Nodes.push_back(MakeParamRef(6u, "Emission", T::Float3));
        doc.Nodes.push_back(MakeConst(7u, T::Float, { 1.0f })); // AO
        doc.Nodes.push_back(MakeParamRef(8u, "Opacity", T::Float));
        doc.Nodes.push_back(MakeParamRef(9u, "IOR", T::Float));
        doc.Nodes.push_back(MakeParamRef(10u, "TransmittanceColor", T::Float3));

        doc.Connections = {
            { { 2u, "value" }, { 1u, "BaseColor" } },
            { { 3u, "value" }, { 1u, "Metallic" } },
            { { 4u, "value" }, { 1u, "Roughness" } },
            { { 5u, "value" }, { 1u, "Normal" } },
            { { 6u, "value" }, { 1u, "Emission" } },
            { { 7u, "value" }, { 1u, "AO" } },
            { { 8u, "value" }, { 1u, "Opacity" } },
            { { 9u, "value" }, { 1u, "IOR" } },
            { { 10u, "value" }, { 1u, "TransmittanceColor" } }
        };
        return doc;
    }

    const std::unordered_map<std::string, MaterialGraphDocument>& BuiltinMasterMap() {
        static const std::unordered_map<std::string, MaterialGraphDocument> map = [] {
            std::unordered_map<std::string, MaterialGraphDocument> m;
            m.emplace(BuiltinMasterMaterials::kStandardPBR, BuildM_StandardPBR());
            m.emplace(BuiltinMasterMaterials::kClearcoat, BuildM_Clearcoat());
            m.emplace(BuiltinMasterMaterials::kSubsurface, BuildM_Subsurface());
            m.emplace(BuiltinMasterMaterials::kGlassRefraction, BuildM_GlassRefraction());
            m.emplace(BuiltinMasterMaterials::kFoliage, BuildM_Foliage());
            m.emplace(BuiltinMasterMaterials::kDecal, BuildM_Decal());
            return m;
        }();
        return map;
    }

    const std::unordered_map<std::string, MaterialGraphDocument>& ExtendedBuiltinMasterMap() {
        static const std::unordered_map<std::string, MaterialGraphDocument> map = [] {
            std::unordered_map<std::string, MaterialGraphDocument> m;
            m.emplace(BuiltinMasterMaterials::kSkin, BuildM_Skin());
            m.emplace(BuiltinMasterMaterials::kEye, BuildM_Eye());
            m.emplace(BuiltinMasterMaterials::kHair, BuildM_Hair());
            m.emplace(BuiltinMasterMaterials::kSingleLayerWater, BuildM_SingleLayerWater());
            m.emplace(BuiltinMasterMaterials::kThinGlass, BuildM_ThinGlass());
            return m;
        }();
        return map;
    }

    std::string CanonicalizeBuiltinAlias(std::string_view path) {
        constexpr std::string_view kShortPrefix = "builtin://M_";
        if (path.rfind(kShortPrefix, 0) == 0) {
            return std::string(BuiltinMasterMaterials::kBuiltinPrefix) + std::string(path.substr(std::string_view("builtin://").size()));
        }
        return std::string(path);
    }

} // namespace

    bool BuiltinMasterMaterials::IsBuiltinPath(std::string_view path) {
        return path.rfind(kBuiltinPrefix, 0) == 0 ||
               path.rfind("builtin://M_", 0) == 0 ||
               path == kTerrainSplat;
    }

    const MaterialGraphDocument* BuiltinMasterMaterials::FindBuiltin(std::string_view path) {
        const std::string canonical = CanonicalizeBuiltinAlias(path);
        if (canonical == kTerrainSplat) {
            static const MaterialGraphDocument kTerrainDoc = BuildM_TerrainSplat();
            return &kTerrainDoc;
        }
        const auto& m = BuiltinMasterMap();
        auto it = m.find(canonical);
        if (it != m.end()) return &it->second;
        const auto& ext = ExtendedBuiltinMasterMap();
        auto extIt = ext.find(canonical);
        return (extIt != ext.end()) ? &extIt->second : nullptr;
    }

    std::vector<std::string> BuiltinMasterMaterials::ListBuiltinPaths() {
        std::vector<std::string> out;
        for (const auto& [k, _] : BuiltinMasterMap()) {
            out.push_back(k);
        }
        std::sort(out.begin(), out.end());
        return out;
    }

    std::vector<std::string> BuiltinMasterMaterials::ListAllBuiltinPaths() {
        std::vector<std::string> out = ListBuiltinPaths();
        for (const auto& [k, _] : ExtendedBuiltinMasterMap()) {
            out.push_back(k);
        }
        std::sort(out.begin(), out.end());
        return out;
    }

    bool BuiltinMasterMaterials::MigrateLegacyMaterialToInstance(
        const std::string& instanceName,
        const LegacyMaterialConversionInput& legacy,
        MaterialInstanceDocument& outInstance) {
        std::string masterPath = kStandardPBR;
        if (legacy.RefractionEnabled || legacy.SurfaceType == "Transparent") {
            masterPath = kGlassRefraction;
        } else if (legacy.SubsurfaceEnabled && legacy.SubsurfaceRadius > 1e-4f) {
            masterPath = kSubsurface;
        } else if (legacy.ClearcoatStrength > 1e-4f) {
            masterPath = kClearcoat;
        }

        const auto* masterDoc = FindBuiltin(masterPath);
        if (!masterDoc) return false;

        outInstance = MaterialInstanceCodec::Create(
            instanceName.empty() ? "MigratedMaterial" : instanceName,
            masterPath,
            masterDoc->Identity);
        outInstance.Identity = static_cast<uint64_t>(UUID());
        outInstance.ScalarOverrides["BaseColor"] = MakeVal(
            T::Float3, { legacy.AlbedoColor.r, legacy.AlbedoColor.g, legacy.AlbedoColor.b });
        outInstance.ScalarOverrides["Roughness"] = MakeVal(T::Float, { legacy.Roughness });
        outInstance.ScalarOverrides["Metallic"] = MakeVal(T::Float, { legacy.Metallic });
        outInstance.ScalarOverrides["EmissiveColor"] = MakeVal(
            T::Float3,
            { legacy.EmissionColor.r * legacy.EmissionIntensity,
              legacy.EmissionColor.g * legacy.EmissionIntensity,
              legacy.EmissionColor.b * legacy.EmissionIntensity });

        if (masterPath == kClearcoat) {
            outInstance.ScalarOverrides["Clearcoat"] = MakeVal(T::Float, { legacy.ClearcoatStrength });
            outInstance.ScalarOverrides["ClearcoatRoughness"] = MakeVal(T::Float, { legacy.ClearcoatRoughness });
        } else if (masterPath == kSubsurface) {
            outInstance.ScalarOverrides["SubsurfaceColor"] = MakeVal(
                T::Float3, { legacy.SubsurfaceColor.r, legacy.SubsurfaceColor.g, legacy.SubsurfaceColor.b });
            outInstance.ScalarOverrides["SubsurfaceRadius"] = MakeVal(T::Float, { legacy.SubsurfaceRadius });
        } else if (masterPath == kGlassRefraction) {
            outInstance.ScalarOverrides["Opacity"] = MakeVal(T::Float, { legacy.Opacity });
            outInstance.ScalarOverrides["IOR"] = MakeVal(T::Float, { legacy.RefractionIOR });
            outInstance.ScalarOverrides["RefractionStrength"] = MakeVal(T::Float, { legacy.RefractionStrength });
        }

        if (!legacy.SurfaceType.empty() && legacy.SurfaceType != masterDoc->SurfaceType) {
            outInstance.SurfaceTypeOverride = legacy.SurfaceType;
        }
        if (!legacy.CullMode.empty() && legacy.CullMode != masterDoc->CullMode) {
            outInstance.CullModeOverride = legacy.CullMode;
        }
        if (legacy.DepthWrite != masterDoc->DepthWrite) {
            outInstance.DepthWriteOverride = legacy.DepthWrite;
        }
        return true;
    }

    bool BuiltinMasterMaterials::VerifyLegacyMaterialMigrationParity(
        const LegacyMaterialConversionInput& legacy,
        const MaterialInstanceDocument& migratedInstance,
        std::string* outDiagnostic) {
        ResolvedMaterialInstance resolved{};
        MaterialGraphDiagnostic diag{};
        if (!MaterialInstanceResolver::Resolve(migratedInstance, migratedInstance.Name, nullptr, resolved, &diag)) {
            if (outDiagnostic) *outDiagnostic = diag.Code + ": " + diag.Message;
            return false;
        }
        MaterialGraphIR ir{};
        if (!MaterialGraph::Validate(resolved.EffectiveMasterGraph, ir, &diag)) {
            if (outDiagnostic) *outDiagnostic = diag.Code + ": " + diag.Message;
            return false;
        }
        auto checkVec3 = [&](std::string_view key, const glm::vec3& expected) -> bool {
            auto it = resolved.EffectiveScalarOverrides.find(std::string(key));
            if (it == resolved.EffectiveScalarOverrides.end() || it->second.Components.size() < 3u) return false;
            return std::abs(it->second.Components[0] - expected.r) < 1e-4f &&
                   std::abs(it->second.Components[1] - expected.g) < 1e-4f &&
                   std::abs(it->second.Components[2] - expected.b) < 1e-4f;
        };
        auto checkFloat = [&](std::string_view key, float expected) -> bool {
            auto it = resolved.EffectiveScalarOverrides.find(std::string(key));
            if (it == resolved.EffectiveScalarOverrides.end() || it->second.Components.empty()) return false;
            return std::abs(it->second.Components[0] - expected) < 1e-4f;
        };
        if (!checkVec3("BaseColor", glm::vec3(legacy.AlbedoColor)) ||
            !checkFloat("Roughness", legacy.Roughness) ||
            !checkFloat("Metallic", legacy.Metallic) ||
            !checkVec3("EmissiveColor", legacy.EmissionColor * legacy.EmissionIntensity)) {
            if (outDiagnostic) *outDiagnostic = "Migrated PBR core scalars deviate from legacy input";
            return false;
        }
        return true;
    }

} // namespace Kite
