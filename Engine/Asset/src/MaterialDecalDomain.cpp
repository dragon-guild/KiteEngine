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

#include <Kite/MaterialDecalDomain.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <string_view>

namespace Kite {
    namespace {
        std::string TrimLower(std::string_view sv) {
            while (!sv.empty() && std::isspace(static_cast<unsigned char>(sv.front()))) sv.remove_prefix(1);
            while (!sv.empty() && std::isspace(static_cast<unsigned char>(sv.back()))) sv.remove_suffix(1);
            std::string out(sv);
            for (char& ch : out) {
                ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
            }
            return out;
        }

        bool IsNonZeroVec(const std::optional<MaterialValue>& val) {
            if (!val) return false;
            for (float c : val->Components) {
                if (std::abs(c) > 1e-6f) return true;
            }
            return false;
        }
        bool HasInputConnection(const MaterialGraphDocument& document, uint64_t nodeID, std::string_view pinName) {
            for (const auto& conn : document.Connections) {
                if (conn.To.NodeID == nodeID && conn.To.Pin == pinName) {
                    return true;
                }
            }
            return false;
        }

        const std::string* FindStringProperty(const MaterialGraphNode& node, std::string_view name) {
            for (const auto& prop : node.Properties) {
                if (prop.Name == name && std::holds_alternative<std::string>(prop.Value)) {
                    return &std::get<std::string>(prop.Value);
                }
            }
            return nullptr;
        }

        bool IsEmissivePinName(std::string_view pinName) {
            return pinName == "Emission" || pinName == "EmissiveColor";
        }
    } // namespace

    DecalChannelMask MaterialDecalOutputMaskToChannelMask(uint32_t outputMask) {
        DecalChannelMask mask = DecalChannelMask::None;
        if ((outputMask & static_cast<uint32_t>(MaterialDecalOutputMask::Color)) != 0u) {
            mask = mask | DecalChannelMask::BaseColor;
        }
        if ((outputMask & static_cast<uint32_t>(MaterialDecalOutputMask::Normal)) != 0u) {
            mask = mask | DecalChannelMask::Normal;
        }
        if ((outputMask & static_cast<uint32_t>(MaterialDecalOutputMask::RoughnessMetallicSpecular)) != 0u) {
            mask = mask | DecalChannelMask::Roughness | DecalChannelMask::Metallic;
        }
        return mask;
    }

    bool HasDecalEmissiveOutput(const MaterialGraphDocument& document) {
        if ((document.Decal.OutputMask & static_cast<uint32_t>(MaterialDecalOutputMask::Emissive)) == 0u) {
            return false;
        }
        for (const auto& node : document.Nodes) {
            if (node.Type != "PBRMasterOutput" && node.Type != "SurfaceOutput") {
                continue;
            }
            if (HasInputConnection(document, node.ID, "Emission") ||
                HasInputConnection(document, node.ID, "EmissiveColor")) {
                return true;
            }
            for (const auto& pin : node.Inputs) {
                if (IsEmissivePinName(pin.Name) && IsNonZeroVec(pin.Default)) {
                    return true;
                }
            }
            break;
        }
        for (const auto& node : document.Nodes) {
            if (node.Type == "MakeMaterialAttributes") {
                if (HasInputConnection(document, node.ID, "Emission") ||
                    HasInputConnection(document, node.ID, "EmissiveColor")) {
                    return true;
                }
                for (const auto& pin : node.Inputs) {
                    if (IsEmissivePinName(pin.Name) && IsNonZeroVec(pin.Default)) {
                        return true;
                    }
                }
            } else if (node.Type == "SetMaterialAttributes") {
                if (const std::string* attr = FindStringProperty(node, "attribute")) {
                    if (IsEmissivePinName(*attr)) {
                        return true;
                    }
                }
            }
        }
        return false;
    }

    DecalExecutionPath ResolveDeferredDecalExecutionPath(
        const MaterialGraphDocument& document,
        DecalMaterialEligibility* outFastPathElig,
        MaterialGraphDiagnostic* error,
        const MaterialNodeRegistry& definitions,
        const MaterialHLSLRegistry& lowerings,
        const std::unordered_map<std::string, MaterialValue>* parameterOverrides) {
        const std::string domainLower = TrimLower(document.Domain);
        const bool isSurface = domainLower.empty() || domainLower == "surface";
        const bool isDeferredDecal = (domainLower == "deferreddecal");
        if (!isSurface && !isDeferredDecal) {
            if (outFastPathElig) {
                *outFastPathElig = {};
                outFastPathElig->DiagnosticCode = "DECAL_MAT_WRONG_DOMAIN";
                outFastPathElig->Reason = "Decal material requires Surface or DeferredDecal domain (got '" + document.Domain + "')";
            }
            if (error) {
                *error = { "DECAL_MAT_WRONG_DOMAIN",
                           "Decal material requires Surface or DeferredDecal domain (got '" + document.Domain + "')",
                           {}, 0, "domain", "Validation" };
            }
            return DecalExecutionPath::Ineligible;
        }

        DecalMaterialEligibility localElig{};
        DecalMaterialEligibility& elig = outFastPathElig ? *outFastPathElig : localElig;
        MaterialGraphDiagnostic fastDiag{};
        const bool fastOk = MaterialGraphHLSL::ValidateDecalMaterialEligibility(
            document, elig, &fastDiag, definitions, lowerings, parameterOverrides);

        if (isSurface) {
            if (!fastOk && error) *error = fastDiag;
            return fastOk ? DecalExecutionPath::FastPath : DecalExecutionPath::Ineligible;
        }

        if (fastOk && !HasDecalEmissiveOutput(document)) {
            return DecalExecutionPath::FastPath;
        }

        MaterialGraphIR ir;
        if (!MaterialGraph::Validate(document, ir, error, definitions)) {
            return DecalExecutionPath::Ineligible;
        }
        MaterialGraphBindlessEligibility computeElig{};
        MaterialGraphDiagnostic computeErr{};
        if (!MaterialGraphHLSL::EvaluateBindlessComputeEligibility(document, computeElig, &computeErr, definitions, lowerings) ||
            !computeElig.Eligible) {
            if (outFastPathElig) {
                outFastPathElig->Eligible = false;
                outFastPathElig->DiagnosticCode = "DECAL_MAT_INELIGIBLE";
                outFastPathElig->Reason = computeElig.Reason.empty() ? computeErr.Message : computeElig.Reason;
            }
            if (error) {
                *error = computeErr.Code.empty()
                    ? MaterialGraphDiagnostic{ "DECAL_MAT_INELIGIBLE", computeElig.Reason, {}, 0, {}, "Validation" }
                    : computeErr;
            }
            return DecalExecutionPath::Ineligible;
        }
        return DecalExecutionPath::FullGraph;
    }

} // namespace Kite
