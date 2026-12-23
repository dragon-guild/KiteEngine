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

#include <Kite/MaterialLightFunctionDomain.hpp>

#include <cmath>
#include <string_view>

namespace Kite {
namespace {

    template <typename PinRange>
    bool HasConnectedPin(const PinRange& inputs,
                         uint64_t nodeId,
                         const std::vector<MaterialGraphConnection>* docConnections,
                         std::string_view pinName) {
        if (docConnections) {
            for (const auto& c : *docConnections) {
                if (c.To.NodeID == nodeId && c.To.Pin == pinName) {
                    return true;
                }
            }
            return false;
        }
        for (const auto& pin : inputs) {
            if constexpr (requires { pin.Connection; }) {
                if (pin.Name == pinName && pin.Connection.has_value()) {
                    return true;
                }
            }
        }
        return false;
    }

    template <typename PinRange>
    bool HasNonZeroScalarOrVecDefault(const PinRange& inputs, std::string_view pinName) {
        for (const auto& pin : inputs) {
            if (pin.Name != pinName || !pin.Default.has_value()) continue;
            for (float v : pin.Default->Components) {
                if (std::abs(v) > 1e-6f) return true;
            }
            return false;
        }
        return false;
    }

    template <typename PropRange>
    std::string FindStringProperty(const PropRange& props, std::string_view name) {
        for (const auto& p : props) {
            if constexpr (requires { p.Name; }) {
                if (p.Name == name) {
                    if (const auto* s = std::get_if<std::string>(&p.Value)) return *s;
                }
            } else {
                if (p.first == name) {
                    if (const auto* s = std::get_if<std::string>(&p.second)) return *s;
                }
            }
        }
        return {};
    }

    template <typename PropRange>
    bool FindBoolProperty(const PropRange& props, std::string_view name) {
        for (const auto& p : props) {
            if constexpr (requires { p.Name; }) {
                if (p.Name == name) {
                    if (const auto* b = std::get_if<bool>(&p.Value)) return *b;
                }
            } else {
                if (p.first == name) {
                    if (const auto* b = std::get_if<bool>(&p.second)) return *b;
                }
            }
        }
        return false;
    }

    template <typename NodeT>
    bool NodeIsTimeVarying(const NodeT& node,
                           const std::vector<MaterialGraphConnection>* docConnections) {
        if (node.Type == "Time" || node.Type == "InputTime") {
            return true;
        }
        if (node.Type == "Panner" || node.Type == "Rotator") {
            if (HasConnectedPin(node.Inputs, node.ID, docConnections, "time")) {
                return true;
            }
            if (HasConnectedPin(node.Inputs, node.ID, docConnections, "speed") ||
                HasNonZeroScalarOrVecDefault(node.Inputs, "speed")) {
                return true;
            }
            return false;
        }
        if (node.Type == "CustomHLSL") {
            if (FindBoolProperty(node.Properties, "timeVarying")) {
                return true;
            }
            const std::string code = FindStringProperty(node.Properties, "code");
            if (code.find("g_KiteGraphTime") != std::string::npos ||
                code.find("KITE_TIME") != std::string::npos) {
                return true;
            }
        }
        return false;
    }

    bool EmitLightVectorHLSL(const MaterialHLSLNodeContext& ctx,
                             MaterialHLSLNodeEmission& out,
                             MaterialGraphDiagnostic& diag) {
        (void)ctx;
        (void)diag;
        out.Outputs["vector"] = "g_KiteGraphLightVector";
        out.Outputs["uv"] = "g_KiteGraphLightUV";
        out.CompilerKeyContribution = "LightVector";
        return true;
    }

} // namespace

    bool IsLightFunctionTimeVarying(const MaterialGraphDocument& document) {
        for (const auto& node : document.Nodes) {
            if (NodeIsTimeVarying(node, &document.Connections)) return true;
        }
        return false;
    }

    bool IsLightFunctionTimeVaryingFromIR(const MaterialGraphIR& ir) {
        for (const auto& node : ir.Nodes) {
            if (NodeIsTimeVarying(node, nullptr)) return true;
        }
        return false;
    }

    bool ValidateLightFunctionGraph(const MaterialGraphDocument& document,
                                    MaterialGraphDiagnostic* outError,
                                    const MaterialNodeRegistry& definitions) {
        if (outError) *outError = {};
        if (document.Domain != "LightFunction") {
            if (outError) {
                *outError = {
                    "MG_LIGHT_FUNCTION_DOMAIN",
                    "LightFunction material requires Domain = 'LightFunction' (got '" + document.Domain + "')",
                    document.Source, 0u, "domain", "Validation"
                };
            }
            return false;
        }
        MaterialGraphIR ir;
        if (!MaterialGraph::Validate(document, ir, outError, definitions)) {
            return false;
        }
        return true;
    }

    void RegisterLightFunctionMaterialNodes(MaterialNodeRegistry& registry) {
        MaterialNodeDefinition def;
        def.Type = "LightVector";
        def.Revision = 1u;
        MaterialNodeSignature sig;
        sig.Inputs = {};
        sig.Outputs = {
            { "vector", MaterialValueType::Float3, std::nullopt },
            { "uv",     MaterialValueType::Float2, std::nullopt }
        };
        def.Signatures = { std::move(sig) };
        MaterialGraphDiagnostic regErr{};
        (void)registry.Register(std::move(def), &regErr);
    }

    void RegisterLightFunctionMaterialLowerings(MaterialHLSLRegistry& registry) {
        MaterialHLSLNodeLowering l{};
        l.Type = "LightVector";
        l.DefinitionRevision = 1u;
        l.LoweringRevision = 1u;
        l.Emit = EmitLightVectorHLSL;
        MaterialGraphDiagnostic regErr{};
        (void)registry.Register(std::move(l), &regErr);
    }

} // namespace Kite
