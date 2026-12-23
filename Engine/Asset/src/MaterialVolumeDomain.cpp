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

#include <Kite/MaterialVolumeDomain.hpp>

#include <cmath>
#include <string>
#include <string_view>

namespace Kite {
namespace {

    template <typename PinRange>
    bool HasConnectedPinVolume(const PinRange& inputs,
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
    bool HasNonZeroDefaultVolume(const PinRange& inputs, std::string_view pinName) {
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
    std::string FindStringPropertyVolume(const PropRange& props, std::string_view name) {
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
    bool NodeIsTimeVaryingVolume(const NodeT& node,
                                 const std::vector<MaterialGraphConnection>* docConnections) {
        if (node.Type == "Time" || node.Type == "InputTime") {
            return true;
        }
        if (node.Type == "Panner" || node.Type == "Rotator") {
            if (HasConnectedPinVolume(node.Inputs, node.ID, docConnections, "time")) {
                return true;
            }
            if (HasConnectedPinVolume(node.Inputs, node.ID, docConnections, "speed") ||
                HasNonZeroDefaultVolume(node.Inputs, "speed")) {
                return true;
            }
            return false;
        }
        if (node.Type == "CustomHLSL") {
            const std::string code = FindStringPropertyVolume(node.Properties, "code");
            if (code.find("g_KiteGraphTime") != std::string::npos ||
                code.find("KITE_TIME") != std::string::npos) {
                return true;
            }
        }
        return false;
    }

    bool IsTextureSamplingNodeTypeVolume(std::string_view type) {
        return type == "SampleTexture2D" || type == "SampleTexture2DLOD" ||
               type == "SampleTexture2DArray" || type == "SampleTextureCube" ||
               type == "SampleTexture3D" || type == "TextureParameter2D" ||
               type == "TextureObjectParameter" || type == "TriplanarTexture2D" ||
               type == "SampleTextureObject" || type == "Texture2D" ||
               type == "TextureSample" || type == "TextureSampleLOD" ||
               type == "TextureParameter" || type == "NormalMap" ||
               type == "Texture2DArray" || type == "TextureCube" || type == "Texture3D" ||
               type == "SampleTextureGrad";
    }

} // namespace

    bool IsVolumeMaterialTimeVarying(const MaterialGraphDocument& document) {
        for (const auto& node : document.Nodes) {
            if (NodeIsTimeVaryingVolume(node, &document.Connections)) return true;
        }
        return false;
    }

    bool IsVolumeMaterialTimeVaryingFromIR(const MaterialGraphIR& ir) {
        for (const auto& node : ir.Nodes) {
            if (NodeIsTimeVaryingVolume(node, nullptr)) return true;
        }
        return false;
    }

    bool ValidateVolumeMaterialGraph(const MaterialGraphDocument& document,
                                     MaterialGraphDiagnostic* outError,
                                     const MaterialNodeRegistry& definitions) {
        if (document.Domain != "Volume") {
            if (outError) {
                outError->Code = "MG_DOMAIN_MISMATCH";
                outError->Message = "Expected Domain='Volume', got '" + document.Domain + "'";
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
            if (IsTextureSamplingNodeTypeVolume(node.Type)) {
                ++texCount;
            }
        }
        if (texCount > kMaxVolumeMaterialTextures) {
            if (outError) {
                outError->Code = "MG_VOLUME_TEXTURE_BUDGET";
                outError->Message = "Volume MaterialGraph exceeds maximum texture binding count (" +
                    std::to_string(texCount) + " > " + std::to_string(kMaxVolumeMaterialTextures) + ")";
                outError->Field = "textures";
                outError->Stage = "Validation";
            }
            return false;
        }

        return true;
    }

} // namespace Kite
