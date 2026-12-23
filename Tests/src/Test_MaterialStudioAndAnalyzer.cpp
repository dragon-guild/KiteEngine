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
#include <Kite/MaterialGraphSession.hpp>
#include <Kite/MaterialGraphStudioTools.hpp>
#include <Kite/MaterialPreviewScheduler.hpp>

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <iostream>
#include <string>

using namespace Kite;

namespace {
    int g_Failures = 0;

    void Check(bool cond, const char* msg) {
        if (!cond) {
            std::cerr << "[FAIL] " << msg << "\n";
            ++g_Failures;
        }
    }
} // namespace

int main() {
    // 1. Node catalog search scoring
    const auto registry = MaterialNodeRegistry::Builtins();
    const auto addHits = SearchMaterialNodeCatalog(registry, "add");
    Check(!addHits.empty(), "SearchMaterialNodeCatalog('add') returns results");
    Check(addHits.front().Type == "Add", "Exact match 'Add' ranks first");

    // 2. Parameter Group/SortPriority + v1 omission serialization compatibility
    MaterialGraphSession src;
    src.NewDocument("StudioSrc");
    MaterialGraphDiagnostic diag;
    Check(src.AddParameter("Roughness", {MaterialValueType::Float, {0.4f}}, &diag), "Add Roughness param");
    Check(src.AddParameter("Tint", {MaterialValueType::Float3, {1.0f, 0.2f, 0.1f}}, &diag), "Add Tint param");

    std::string v1Text;
    Check(src.Serialize(v1Text, &diag), "Serialize default v1 graph");
    Check(v1Text.find("group") == std::string::npos && v1Text.find("sortPriority") == std::string::npos,
          "Empty Group and 0 SortPriority omitted on serialize (v1 byte-identical)");

    Check(src.SetParameterMetadata("Roughness", "Surface", 20, &diag), "Set Roughness metadata");
    Check(src.SetParameterMetadata("Tint", "Surface", 5, &diag), "Set Tint metadata");
    const auto buckets = BuildSortedMaterialParameterGroups(src.Document());
    Check(buckets.size() == 1 && buckets[0].GroupName == "Surface", "Parameters grouped under 'Surface'");
    Check(buckets[0].Parameters.size() == 2 &&
              buckets[0].Parameters[0].Name == "Tint" &&
              buckets[0].Parameters[1].Name == "Roughness",
          "Parameters sorted by SortPriority ascending");

    std::string v2Text;
    Check(src.Serialize(v2Text, &diag), "Serialize v2 graph with param metadata");
    Check(v2Text.find("group") != std::string::npos && v2Text.find("sortPriority") != std::string::npos,
          "Group & SortPriority serialized when non-default");

    // 3. Cross-graph subgraph copy/paste + single Undo/Redo + save/reopen
    const uint64_t paramRefId = src.AddNode("ParameterRef", {100.0f, 100.0f}, std::nullopt, {},
                                            {{"parameter", std::string("Roughness"), {}}}, &diag);
    const uint64_t constId = src.AddNode("Constant", {100.0f, 220.0f}, std::nullopt,
                                         {{"value", MaterialValue{MaterialValueType::Float, {0.5f}}, {}}}, {}, &diag);
    const uint64_t mulId = src.AddNode("Multiply", {280.0f, 140.0f}, std::nullopt, {}, {}, &diag);
    Check(paramRefId != 0 && constId != 0 && mulId != 0, "Add subgraph nodes in source");
    Check(src.ConnectPins({paramRefId, "value"}, {mulId, "a"}, true, &diag), "Connect paramRef -> mul.a");
    Check(src.ConnectPins({constId, "value"}, {mulId, "b"}, true, &diag), "Connect const -> mul.b");

    const std::array<uint64_t, 3> copyIds{paramRefId, constId, mulId};
    const std::string clipboard = SerializeMaterialSubgraphClipboard(src.Document(), copyIds);
    Check(clipboard.rfind("KITE_MAT_SUBGRAPH_V1", 0) == 0, "Clipboard header valid");

    MaterialGraphSession dst;
    dst.NewDocument("StudioDst");
    const size_t undoBefore = dst.History().UndoCount();
    const size_t nodesBefore = dst.Document().Nodes.size();
    const auto pasteRes = PasteMaterialSubgraphIntoSession(dst, clipboard, {50.0f, 60.0f});
    Check(pasteRes.Success, "Cross-graph paste succeeds");
    Check(pasteRes.NewNodeIDs.size() == 3, "Paste creates 3 new nodes");
    Check(dst.Document().Nodes.size() == nodesBefore + 3, "Destination node count grew by 3");
    Check(dst.FindParameter("Roughness") != nullptr, "Referenced parameter auto-added to destination");
    Check(dst.FindParameter("Roughness")->Group == "Surface" &&
              dst.FindParameter("Roughness")->SortPriority == 20,
          "Pasted parameter preserves Group/SortPriority");
    Check(dst.History().UndoCount() == undoBefore + 1, "Cross-graph paste is a single Undo transaction");

    // Save -> reopen check
    const auto tmpPath = std::filesystem::temp_directory_path() / "kite_s27_paste_roundtrip.kiteasset";
    Check(dst.SaveAs(tmpPath, &diag), "SaveAs pasted graph succeeds");
    MaterialGraphSession reopened;
    Check(reopened.OpenDocument(tmpPath, &diag), "Reopen pasted graph succeeds");
    Check(reopened.Document().Nodes.size() == nodesBefore + 3, "Reopened node count preserved");
    Check(reopened.FindParameter("Roughness") != nullptr &&
              reopened.FindParameter("Roughness")->Group == "Surface",
          "Reopened parameter metadata preserved");
    std::error_code ec;
    std::filesystem::remove(tmpPath, ec);

    // Undo / Redo check
    Check(dst.Undo(), "Single Undo reverts entire paste");
    Check(dst.Document().Nodes.size() == nodesBefore, "Node count restored after Undo");
    Check(dst.FindParameter("Roughness") == nullptr, "Added parameter reverted after Undo");
    Check(dst.Redo(), "Redo reapplies entire paste");
    Check(dst.Document().Nodes.size() == nodesBefore + 3, "Node count restored after Redo");

    // 4. Find-in-graph & pin hover preview
    const auto findHits = FindInMaterialGraph(dst.Document(), "roughness");
    Check(!findHits.empty(), "FindInMaterialGraph finds 'roughness'");
    const std::string hover = FormatMaterialPinHoverPreview(dst.Document(), pasteRes.NewNodeIDs[0], "value", true);
    Check(hover.find("Out value") != std::string::npos && hover.find("Roughness") != std::string::npos,
          "Pin hover preview formats direction, pin name, and parameter");

    // 5. Material Analyzer detects injected duplicate parameter & unused texture
    MaterialGraphDocument analyzeDoc = dst.Document();
    analyzeDoc.Parameters.push_back({"Roughness", {MaterialValueType::Float, {0.9f}}, {}}); // duplicate
    analyzeDoc.Parameters.push_back({"UnusedParam", {MaterialValueType::Float, {1.0f}}, {}}); // unused
    MaterialGraphNode unusedTex{};
    unusedTex.ID = 9999;
    unusedTex.Type = "TextureSample2D";
    unusedTex.Properties.push_back({"texture", std::string("textures/unused_moss.png"), {}});
    analyzeDoc.Nodes.push_back(unusedTex);
    const auto report = AnalyzeMaterialGraph(analyzeDoc);
    Check(std::find(report.DuplicateParameters.begin(), report.DuplicateParameters.end(), "Roughness") !=
              report.DuplicateParameters.end(),
          "Analyzer detects injected duplicate parameter 'Roughness'");
    Check(std::find(report.UnusedParameters.begin(), report.UnusedParameters.end(), "UnusedParam") !=
              report.UnusedParameters.end(),
          "Analyzer detects unused parameter 'UnusedParam'");
    Check(report.UnusedTextureSlots.size() == 1 &&
              report.UnusedTextureSlots[0].second.find("unused_moss.png") != std::string::npos,
          "Analyzer detects unused texture slot");

    // 6. MaterialPreviewScheduler idle skip, 20 Hz orbit throttle, main-viewport defer, tessellation gate
    MaterialPreviewScheduler sched;
    MaterialPreviewScheduleInput in{};
    in.HasValidFrame = true;
    in.NowSeconds = 1.0;
    Check(!sched.ShouldRender(in), "Idle preview skips render");

    in.OrbitingOrTurntable = true;
    Check(sched.ShouldRender(in), "First orbit frame renders");
    sched.MarkRendered(1.0);
    in.NowSeconds = 1.02;
    Check(!sched.ShouldRender(in), "Orbit frame within 50ms throttled (20 Hz)");
    in.NowSeconds = 1.055;
    Check(sched.ShouldRender(in), "Orbit frame after 50ms renders");

    in.Dirty = true;
    in.MainViewportInteracting = true;
    Check(!sched.ShouldRender(in), "Preview defers while main viewport is interacting");
    Check(sched.DeferredByMainViewportCount() == 1, "Deferral counter incremented");
    Check(!sched.ShouldEnableTessellation(true, false), "Tessellation disabled when no displacement output");
    Check(sched.ShouldEnableTessellation(true, true), "Tessellation enabled when requested and displaced");

    if (g_Failures == 0) {
        std::cout << "[PASS] KiteM53MaterialStudioAndAnalyzerTests\n";
        return 0;
    }
    return 1;
}
