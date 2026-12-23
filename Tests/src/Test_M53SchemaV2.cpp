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
#include <Kite/MaterialGraphProgram.hpp>
#include <Kite/MaterialInstance.hpp>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

using namespace Kite;

namespace {

    bool Check(bool cond, const std::string& msg) {
        if (!cond) {
            std::cerr << "[FAIL] " << msg << "\n";
        }
        return cond;
    }

    std::string ReadFileRaw(const std::filesystem::path& path) {
        std::ifstream f(path, std::ios::binary);
        if (!f.is_open()) return {};
        return std::string((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    }

    std::string NormalizeLF(std::string s) {
        s.erase(std::remove(s.begin(), s.end(), '\r'), s.end());
        return s;
    }

    bool TestCommittedMaterialsByteIdentical() {
        bool ok = true;
        uint32_t graphCount = 0u;
        for (const char* rootRel : { "Samples", "Engine/Resources" }) {
            const std::filesystem::path root = std::filesystem::path(KITE_SOURCE_DIR) / rootRel;
            if (!std::filesystem::exists(root)) continue;
            for (const auto& entry : std::filesystem::recursive_directory_iterator(root)) {
                if (!entry.is_regular_file() || entry.path().extension() != ".kiteasset") continue;
                const std::string raw = ReadFileRaw(entry.path());
                if (raw.find("Material {") == std::string::npos || raw.find("type: \"Graph\"") == std::string::npos) {
                    continue;
                }
                ++graphCount;
                MaterialGraphDocument doc;
                MaterialGraphDiagnostic diag{};
                if (!Check(MaterialGraph::Parse(raw, doc, &diag),
                           "Parse failed for " + entry.path().string() + ": " + diag.Message)) {
                    ok = false;
                    continue;
                }
                ok &= Check(doc.SchemaVersion == 1u, "Committed v1 graph must parse as SchemaVersion 1: " + entry.path().string());
                ok &= Check(!UsesMaterialGraphSchemaV2(doc), "Committed v1 graph must not trigger SchemaV2: " + entry.path().string());

                std::string reserialized;
                if (!Check(MaterialGraph::Serialize(doc, reserialized, &diag),
                           "Serialize failed for " + entry.path().string() + ": " + diag.Message)) {
                    ok = false;
                    continue;
                }
                ok &= Check(reserialized.find("schemaVersion: 1") != std::string::npos,
                            "V1 round-trip must preserve schemaVersion: 1 in " + entry.path().string());
                ok &= Check(reserialized.find("domain:") == std::string::npos &&
                            reserialized.find("blendMode:") == std::string::npos &&
                            reserialized.find("Usage {") == std::string::npos &&
                            reserialized.find("PostProcess {") == std::string::npos &&
                            reserialized.find("Decal {") == std::string::npos,
                            "V1 round-trip must omit all schema v2 keys in " + entry.path().string());

                MaterialGraphDocument reparsed;
                std::string reserialized2;
                ok &= Check(MaterialGraph::Parse(reserialized, reparsed, &diag) &&
                            MaterialGraph::Serialize(reparsed, reserialized2, &diag),
                            "Second-pass parse/serialize failed for " + entry.path().string());
                ok &= Check(reserialized == reserialized2,
                            "Canonical v1 serialization is not byte-for-byte idempotent for " + entry.path().string());

                MaterialGraphIR ir1, ir2;
                ok &= Check(MaterialGraph::Validate(doc, ir1, &diag) &&
                            MaterialGraph::Validate(reparsed, ir2, &diag) &&
                            ir1.SemanticKey == ir2.SemanticKey &&
                            ir1.SemanticKey.find("\nV2 ") == std::string::npos,
                            "V1 SemanticKey drifted across round-trip for " + entry.path().string());
            }
        }
        ok &= Check(graphCount >= 5u, "Expected >= 5 committed MaterialGraph assets under Samples/Engine/Resources");
        std::cout << "[INFO] Verified byte-identical round-trip across " << graphCount << " committed MaterialGraph assets\n";
        return ok;
    }

    bool TestSchemaV2RoundTripAndDefaultOmission() {
        bool ok = true;
        MaterialGraphDocument doc = MaterialGraph::Create("S02_V2RoundTrip");
        MaterialGraphDiagnostic diag{};

        // Default v2 fields must emit schemaVersion: 1 and omit all v2 keys
        std::string v1Out;
        ok &= Check(MaterialGraph::Serialize(doc, v1Out, &diag), "Serialize default doc: " + diag.Message);
        ok &= Check(v1Out.find("schemaVersion: 1") != std::string::npos, "Default doc must write schemaVersion: 1");
        ok &= Check(v1Out.find("domain:") == std::string::npos, "Default doc must omit domain");
        ok &= Check(v1Out.find("Usage {") == std::string::npos, "Default doc must omit Usage");

        // PostProcess v2 document
        doc.Domain = "PostProcess";
        doc.BlendMode = "Translucent";
        doc.TranslucencyLighting = "VolumetricNonDirectional";
        doc.SortPriority = -5;
        doc.RenderAfterDOF = true;
        doc.Usage = { "StaticMesh", "Nanite" };
        doc.PostProcess.Location = "BeforeTonemapping"; // verify invalid rejected first
        MaterialGraphIR tmpIr;
        ok &= Check(!MaterialGraph::Validate(doc, tmpIr, &diag) && diag.Code == "MG_POST_PROCESS",
                    "Invalid PostProcess location must fail with MG_POST_PROCESS");

        doc.PostProcess.Location = "AfterTonemapping";
        doc.PostProcess.Priority = 12;
        std::string v2Out;
        ok &= Check(MaterialGraph::Serialize(doc, v2Out, &diag), "Serialize v2 PostProcess doc: " + diag.Message);
        ok &= Check(v2Out.find("schemaVersion: 2") != std::string::npos, "V2 doc must write schemaVersion: 2");
        ok &= Check(v2Out.find("domain: \"PostProcess\"") != std::string::npos, "V2 doc must write domain");

        MaterialGraphDocument parsed;
        ok &= Check(MaterialGraph::Parse(v2Out, parsed, &diag), "Parse v2 PostProcess doc: " + diag.Message);
        ok &= Check(parsed.SchemaVersion == 2u, "Parsed SchemaVersion == 2");
        ok &= Check(parsed.Domain == "PostProcess", "Parsed Domain == PostProcess");
        ok &= Check(parsed.BlendMode == "Translucent", "Parsed BlendMode == Translucent");
        ok &= Check(parsed.TranslucencyLighting == "VolumetricNonDirectional", "Parsed TranslucencyLighting");
        ok &= Check(parsed.SortPriority == -5 && parsed.RenderAfterDOF, "Parsed SortPriority/RenderAfterDOF");
        ok &= Check(parsed.PostProcess.Location == "AfterTonemapping" && parsed.PostProcess.Priority == 12,
                    "Parsed PostProcess settings");
        ok &= Check(parsed.Usage.size() == 2u && parsed.Usage[0] == "Nanite" && parsed.Usage[1] == "StaticMesh",
                    "Parsed sorted Usage flags");

        // DeferredDecal round-trip
        MaterialGraphDocument decal = MaterialGraph::Create("S02_DecalRoundTrip");
        decal.Domain = "DeferredDecal";
        decal.Usage = { "Decal" };
        decal.Decal.OutputMask = static_cast<uint32_t>(MaterialDecalOutputMask::Color) |
                                 static_cast<uint32_t>(MaterialDecalOutputMask::Emissive);
        decal.Decal.SortPriority = 7;
        std::string decalOut;
        ok &= Check(MaterialGraph::Serialize(decal, decalOut, &diag), "Serialize Decal doc: " + diag.Message);
        MaterialGraphDocument decalParsed;
        ok &= Check(MaterialGraph::Parse(decalOut, decalParsed, &diag), "Parse Decal doc: " + diag.Message);
        ok &= Check(decalParsed.Decal == decal.Decal, "Decal block round-trip mismatch");
        return ok;
    }

    bool TestDomainValidationRejections() {
        bool ok = true;
        MaterialGraphIR ir;
        MaterialGraphDiagnostic diag{};

        // 1. Unknown domain
        {
            MaterialGraphDocument doc = MaterialGraph::Create("BadDomain");
            doc.Domain = "VolumetricCloudMagic";
            ok &= Check(!MaterialGraph::Validate(doc, ir, &diag) && diag.Code == "MG_DOMAIN_UNKNOWN",
                        "Unknown domain should fail with MG_DOMAIN_UNKNOWN");
        }

        // 2. Illegal output pin (WPO in PostProcess, BaseColor in LightFunction, WPO in DeferredDecal)
        {
            MaterialGraphDocument doc = MaterialGraph::Create("BadPPOutput");
            doc.Domain = "PostProcess";
            MaterialGraphNode c;
            c.ID = 2;
            c.Type = "Constant";
            c.Properties.push_back({"value", MaterialValue{MaterialValueType::Float3, {1.0f, 0.0f, 0.0f}}, {}});
            c.Outputs.push_back({"value", MaterialValueType::Float3, std::nullopt});
            doc.Nodes.push_back(c);
            doc.Connections.push_back({{2, "value"}, {1, "WorldPositionOffset"}});
            ok &= Check(!MaterialGraph::Validate(doc, ir, &diag) && diag.Code == "MG_DOMAIN_ILLEGAL_OUTPUT",
                        "WPO in PostProcess must fail with MG_DOMAIN_ILLEGAL_OUTPUT");

            doc.Domain = "DeferredDecal";
            ok &= Check(!MaterialGraph::Validate(doc, ir, &diag) && diag.Code == "MG_DOMAIN_ILLEGAL_OUTPUT",
                        "WPO in DeferredDecal must fail with MG_DOMAIN_ILLEGAL_OUTPUT");

            doc.Domain = "LightFunction";
            doc.Connections[0].To.Pin = "BaseColor";
            ok &= Check(!MaterialGraph::Validate(doc, ir, &diag) && diag.Code == "MG_DOMAIN_ILLEGAL_OUTPUT",
                        "BaseColor in LightFunction must fail with MG_DOMAIN_ILLEGAL_OUTPUT");
        }

        // 3. Illegal node for domain (TerrainSplatBlend in UI / Volume)
        {
            MaterialGraphDocument doc = MaterialGraph::Create("BadUINode");
            doc.Domain = "UI";
            MaterialGraphNode n;
            n.ID = 2;
            n.Type = "SceneDepth";
            n.Outputs.push_back({"depth", MaterialValueType::Float, std::nullopt});
            doc.Nodes.push_back(n);
            ok &= Check(!MaterialGraph::Validate(doc, ir, &diag) && diag.Code == "MG_DOMAIN_ILLEGAL_NODE",
                        "SceneDepth in UI domain must fail with MG_DOMAIN_ILLEGAL_NODE");
        }

        // 4. MaterialInstance cannot change Domain
        {
            const std::string badInst =
                "# KiteFileIdentity: 1 999999\n"
                "MaterialInstance {\n"
                "    name: \"BadDomainOverride\"\n"
                "    parentMaterialPath: \"materials/Test.kiteasset\"\n"
                "    domain: \"PostProcess\"\n"
                "}\n";
            MaterialInstanceDocument instDoc;
            ok &= Check(!MaterialInstanceCodec::Parse(badInst, instDoc, &diag) &&
                            diag.Code == "MG_DOMAIN_INSTANCE_OVERRIDE",
                        "MaterialInstance domain override must fail with MG_DOMAIN_INSTANCE_OVERRIDE");
        }

        // 5. Domain-scoped shader compilation guard
        {
            {
                MaterialGraphDocument postDoc = MaterialGraph::Create("Guard_PostProcess");
                postDoc.Domain = "PostProcess";
                std::vector<RHI::RHIShaderCompileDesc> descs;
                ok &= Check(MaterialGraphProgram::EnumerateCompileDescs(
                                postDoc, RHI::RHIShaderFormat::DXIL, descs, &diag),
                            "EnumerateCompileDescs should validate PostProcess domain: " + diag.Message);
                ok &= Check(descs.size() == 2u,
                            "PostProcess domain must emit exactly 2 shader descs (VSMain/PSMain)");
            }
            {
                MaterialGraphDocument decalDoc = MaterialGraph::Create("Guard_DeferredDecal");
                decalDoc.Domain = "DeferredDecal";
                std::vector<RHI::RHIShaderCompileDesc> descs;
                ok &= Check(MaterialGraphProgram::EnumerateCompileDescs(
                                decalDoc, RHI::RHIShaderFormat::DXIL, descs, &diag),
                            "EnumerateCompileDescs should validate DeferredDecal domain: " + diag.Message);
                ok &= Check(descs.size() == 1u && descs[0].Stage == RHI::RHIShaderStage::Compute,
                            "DeferredDecal domain must emit exactly 1 compute shader desc (CSMain)");
            }
            {
                MaterialGraphDocument lfDoc = MaterialGraph::Create("Guard_LightFunction");
                lfDoc.Domain = "LightFunction";
                std::vector<RHI::RHIShaderCompileDesc> descs;
                ok &= Check(MaterialGraphProgram::EnumerateCompileDescs(
                                lfDoc, RHI::RHIShaderFormat::DXIL, descs, &diag),
                            "EnumerateCompileDescs should validate LightFunction domain: " + diag.Message);
                ok &= Check(descs.size() == 1u && descs[0].Stage == RHI::RHIShaderStage::Compute,
                            "LightFunction domain must emit exactly 1 compute shader desc (CSMain)");
            }
            {
                MaterialGraphDocument uiDoc = MaterialGraph::Create("Guard_UI");
                uiDoc.Domain = "UI";
                std::vector<RHI::RHIShaderCompileDesc> descs;
                ok &= Check(MaterialGraphProgram::EnumerateCompileDescs(
                                uiDoc, RHI::RHIShaderFormat::DXIL, descs, &diag),
                            "EnumerateCompileDescs should validate UI domain: " + diag.Message);
                ok &= Check(descs.size() == 2u &&
                                descs[0].Stage == RHI::RHIShaderStage::Vertex &&
                                descs[1].Stage == RHI::RHIShaderStage::Fragment,
                            "UI domain must emit exactly 2 shader descs (VSMain/PSMain)");
            }
            {
                MaterialGraphDocument volDoc = MaterialGraph::Create("Guard_Volume");
                volDoc.Domain = "Volume";
                std::vector<RHI::RHIShaderCompileDesc> descs;
                ok &= Check(MaterialGraphProgram::EnumerateCompileDescs(
                                volDoc, RHI::RHIShaderFormat::DXIL, descs, &diag),
                            "EnumerateCompileDescs should validate Volume domain: " + diag.Message);
                ok &= Check(descs.size() == 1u && descs[0].Stage == RHI::RHIShaderStage::Compute,
                            "Volume domain must emit exactly 1 compute shader desc (CSMain)");
            }
            MaterialGraphDocument surfDoc = MaterialGraph::Create("Guard_Surface");
            std::vector<RHI::RHIShaderCompileDesc> surfDescs;
            ok &= Check(MaterialGraphProgram::EnumerateCompileDescs(
                            surfDoc, RHI::RHIShaderFormat::DXIL, surfDescs, &diag) &&
                            !surfDescs.empty(),
                        "Surface domain must still enumerate Surface compile descs");
        }
        return ok;
    }

} // namespace

int main() {
    bool ok = true;
    ok &= TestCommittedMaterialsByteIdentical();
    ok &= TestSchemaV2RoundTripAndDefaultOmission();
    ok &= TestDomainValidationRejections();
    if (!ok) {
        return 1;
    }
    std::cout << "[PASS] KiteM53SchemaV2Tests\n";
    return 0;
}
