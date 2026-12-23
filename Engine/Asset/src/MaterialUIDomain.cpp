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

#include <Kite/MaterialUIDomain.hpp>

#include <cmath>
#include <string>
#include <string_view>

namespace Kite {
namespace {

    template <typename PinRange>
    bool HasConnectedPinUI(const PinRange& inputs,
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
    bool HasNonZeroDefaultUI(const PinRange& inputs, std::string_view pinName) {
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
    std::string FindStringPropertyUI(const PropRange& props, std::string_view name) {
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

    template <typename NodeT>
    bool NodeIsTimeVaryingUI(const NodeT& node,
                             const std::vector<MaterialGraphConnection>* docConnections) {
        if (node.Type == "Time" || node.Type == "InputTime") {
            return true;
        }
        if (node.Type == "Panner" || node.Type == "Rotator") {
            if (HasConnectedPinUI(node.Inputs, node.ID, docConnections, "time")) {
                return true;
            }
            if (HasConnectedPinUI(node.Inputs, node.ID, docConnections, "speed") ||
                HasNonZeroDefaultUI(node.Inputs, "speed")) {
                return true;
            }
            return false;
        }
        if (node.Type == "CustomHLSL") {
            const std::string code = FindStringPropertyUI(node.Properties, "code");
            if (code.find("g_KiteGraphTime") != std::string::npos ||
                code.find("KITE_TIME") != std::string::npos) {
                return true;
            }
        }
        return false;
    }

    bool IsTextureSamplingNodeTypeUI(std::string_view type) {
        return type == "SampleTexture2D" || type == "SampleTexture2DLOD" ||
               type == "SampleTexture2DArray" || type == "SampleTextureCube" ||
               type == "SampleTexture3D" || type == "TextureParameter2D" ||
               type == "TextureObjectParameter" || type == "TriplanarTexture2D" ||
               type == "SampleTextureObject" || type == "Texture2D" ||
               type == "TextureSample" || type == "TextureSampleLOD" ||
               type == "TextureParameter" || type == "NormalMap" ||
               type == "Texture2DArray" || type == "TextureCube" || type == "Texture3D";
    }

} // namespace

    bool IsUIMaterialTimeVarying(const MaterialGraphDocument& document) {
        for (const auto& node : document.Nodes) {
            if (NodeIsTimeVaryingUI(node, &document.Connections)) return true;
        }
        return false;
    }

    bool IsUIMaterialTimeVaryingFromIR(const MaterialGraphIR& ir) {
        for (const auto& node : ir.Nodes) {
            if (NodeIsTimeVaryingUI(node, nullptr)) return true;
        }
        return false;
    }

    bool ValidateUIMaterialGraph(const MaterialGraphDocument& document,
                                 MaterialGraphDiagnostic* outError,
                                 const MaterialNodeRegistry& definitions) {
        if (document.Domain != "UI") {
            if (outError) {
                outError->Code = "MG_DOMAIN_MISMATCH";
                outError->Message = "Expected Domain='UI', got '" + document.Domain + "'";
                outError->Field = "domain";
                outError->Stage = "Validation";
            }
            return false;
        }

        MaterialGraphIR ir{};
        if (!MaterialGraph::Validate(document, ir, outError, definitions)) {
            return false;
        }

        uint32_t texCount = 0u;
        for (const auto& node : ir.Nodes) {
            if (IsTextureSamplingNodeTypeUI(node.Type)) {
                ++texCount;
            }
        }
        if (texCount > kMaxUIMaterialTextures) {
            if (outError) {
                outError->Code = "MG_UI_TEXTURE_BUDGET";
                outError->Message = "UI MaterialGraph exceeds maximum texture binding count (" +
                    std::to_string(texCount) + " > " + std::to_string(kMaxUIMaterialTextures) + ")";
                outError->Field = "textures";
                outError->Stage = "Validation";
            }
            return false;
        }

        return true;
    }

} // namespace Kite
