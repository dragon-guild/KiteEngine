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

#include <Kite/AnimationAssetCodec.hpp>
#include <Kite/ChooserTable.hpp>
#include <Kite/FileSystem.hpp>
#include <Kite/Path.hpp>
#include <cmath>
#include <unordered_set>

namespace Kite {

    bool AnimationAssetCodec::EncodeChooserTable(const ChooserTableDefinition& def, AssetDocument& outDoc) {
        if (!def.Validate()) return false;
        outDoc.Kind = AssetKind::ChooserTable;
        auto root = std::make_shared<AssetBlock>();
        root->Type = "ChooserTable";
        root->SetUInt("version", def.SchemaVersion);
        root->SetString("id", def.Id);
        root->SetString("name", def.Name);
        if (def.MultiSelect) root->SetBool("multiSelect", true);
        if (def.FallbackResultKind != ChooserResultKind::None) {
            root->SetString("fallbackResultKind", ChooserResultKindToString(def.FallbackResultKind));
            root->SetString("fallbackAssetRef", def.FallbackAssetRef);
        }

        for (const auto& col : def.Columns) {
            auto blk = std::make_shared<AssetBlock>();
            blk->Type = "Column";
            blk->SetString("name", col.Name);
            blk->SetString("kind", ChooserColumnKindToString(col.Kind));
            root->Children.push_back(std::move(blk));
        }

        for (const auto& row : def.Rows) {
            auto blk = std::make_shared<AssetBlock>();
            blk->Type = "Row";
            if (!row.Name.empty()) blk->SetString("name", row.Name);
            if (row.Priority != 0) blk->SetInt("priority", row.Priority);
            if (std::abs(row.ResultCostBias) > 1e-6f) blk->SetFloat("costBias", row.ResultCostBias);
            blk->SetString("resultKind", ChooserResultKindToString(row.ResultKind));
            if (!row.ResultAssetRef.empty()) blk->SetString("resultAssetRef", row.ResultAssetRef);
            if (!row.ResultTags.empty()) {
                std::string joined;
                for (size_t i = 0; i < row.ResultTags.size(); ++i) {
                    if (i > 0) joined += ",";
                    joined += row.ResultTags[i];
                }
                blk->SetString("resultTags", joined);
            }
            for (const auto& cell : row.Cells) {
                auto cBlk = std::make_shared<AssetBlock>();
                cBlk->Type = "Cell";
                cBlk->SetString("op", ChooserCellMatchOpToString(cell.Op));
                if (cell.BoolValue) cBlk->SetBool("boolValue", true);
                if (cell.IntValue != 0) cBlk->SetInt("intValue", cell.IntValue);
                if (cell.Op == ChooserCellMatchOp::InRange || cell.Op == ChooserCellMatchOp::Equal) {
                    if (std::abs(cell.FloatMin) > 1e-6f || std::abs(cell.FloatMax) > 1e-6f ||
                        cell.Op == ChooserCellMatchOp::InRange) {
                        cBlk->SetFloat("min", cell.FloatMin);
                        cBlk->SetFloat("max", cell.FloatMax);
                    }
                }
                if (!cell.TagValue.empty()) cBlk->SetString("tag", cell.TagValue);
                blk->Children.push_back(std::move(cBlk));
            }
            root->Children.push_back(std::move(blk));
        }

        outDoc.Root = root;
        return true;
    }

    bool AnimationAssetCodec::DecodeChooserTable(const AssetDocument& doc,
                                                 ChooserTableDefinition& outDef,
                                                 std::string* outError) {
        if (!doc.Root || doc.Root->Type != "ChooserTable") {
            if (outError) *outError = "Document root is not of type ChooserTable";
            return false;
        }
        ChooserTableDefinition cand;
        cand.SchemaVersion = doc.Root->GetUInt("version", kChooserSchemaVersion);
        cand.Id = doc.Root->GetString("id");
        cand.Name = doc.Root->GetString("name", "ChooserTable");
        cand.MultiSelect = doc.Root->GetBool("multiSelect", false);
        const std::string fbKindStr = doc.Root->GetString("fallbackResultKind", "None");
        if (!ChooserResultKindFromString(fbKindStr, cand.FallbackResultKind)) {
            if (outError) *outError = "Unknown ChooserTable fallbackResultKind: " + fbKindStr;
            return false;
        }
        cand.FallbackAssetRef = doc.Root->GetString("fallbackAssetRef");

        for (const auto& child : doc.Root->Children) {
            if (child->Type == "Column") {
                ChooserColumnDefinition col;
                col.Name = child->GetString("name");
                const std::string kindStr = child->GetString("kind", "Bool");
                if (!ChooserColumnKindFromString(kindStr, col.Kind)) {
                    if (outError) *outError = "Unknown ChooserTable column kind: " + kindStr;
                    return false;
                }
                cand.Columns.push_back(std::move(col));
            } else if (child->Type == "Row") {
                ChooserRowDefinition row;
                row.Name = child->GetString("name");
                row.Priority = child->GetInt("priority", 0);
                row.ResultCostBias = child->GetFloat("costBias", 0.0f);
                const std::string rkStr = child->GetString("resultKind", "None");
                if (!ChooserResultKindFromString(rkStr, row.ResultKind)) {
                    if (outError) *outError = "Unknown ChooserTable resultKind: " + rkStr;
                    return false;
                }
                row.ResultAssetRef = child->GetString("resultAssetRef");
                const std::string tagsStr = child->GetString("resultTags");
                if (!tagsStr.empty()) {
                    size_t pos = 0;
                    while (pos < tagsStr.size()) {
                        const size_t comma = tagsStr.find(',', pos);
                        const std::string tok = (comma == std::string::npos) ? tagsStr.substr(pos) : tagsStr.substr(pos, comma - pos);
                        if (!tok.empty()) row.ResultTags.push_back(tok);
                        if (comma == std::string::npos) break;
                        pos = comma + 1;
                    }
                }
                for (const auto& cBlk : child->Children) {
                    if (cBlk->Type != "Cell") continue;
                    ChooserCellPredicate cell;
                    const std::string opStr = cBlk->GetString("op", "Any");
                    if (!ChooserCellMatchOpFromString(opStr, cell.Op)) {
                        if (outError) *outError = "Unknown ChooserTable cell op: " + opStr;
                        return false;
                    }
                    cell.BoolValue = cBlk->GetBool("boolValue", false);
                    cell.IntValue = cBlk->GetInt("intValue", 0);
                    cell.FloatMin = cBlk->GetFloat("min", 0.0f);
                    cell.FloatMax = cBlk->GetFloat("max", 0.0f);
                    cell.TagValue = cBlk->GetString("tag");
                    row.Cells.push_back(std::move(cell));
                }
                cand.Rows.push_back(std::move(row));
            }
        }

        std::vector<std::string> errors;
        if (!cand.Validate(&errors)) {
            if (outError) *outError = errors.empty() ? "Invalid ChooserTable asset" : errors.front();
            return false;
        }
        outDef = std::move(cand);
        return true;
    }

    bool AnimationAssetCodec::SaveChooserTable(const std::string& filepath,
                                               const ChooserTableDefinition& def,
                                               std::string* outError) {
        AssetDocument doc;
        if (!EncodeChooserTable(def, doc)) {
            if (outError) *outError = "Failed to encode ChooserTable";
            return false;
        }
        const std::string text = AssetDSL::SerializeDocument(doc);
        return FileSystem::WriteIdentifiedTextFile(PathFromUtf8(filepath), text, outError);
    }

    bool AnimationAssetCodec::LoadChooserTable(const std::string& filepath,
                                               ChooserTableDefinition& outDef,
                                               std::string* outError) {
        const std::string content = FileSystem::ReadTextFile(PathFromUtf8(filepath));
        if (content.empty() && !FileSystem::Exists(PathFromUtf8(filepath))) {
            if (outError) *outError = "ChooserTable file not found: " + filepath;
            return false;
        }
        AssetDocument doc;
        if (!AssetDSL::ParseSource(content, doc, outError)) {
            return false;
        }
        return DecodeChooserTable(doc, outDef, outError);
    }

    std::vector<AnimationDependencyEdge> AnimationAssetCodec::EnumerateAnimationDependencies(const ChooserTableDefinition& def) {
        std::vector<AnimationDependencyEdge> edges;
        auto isExt = [](const std::string& r) {
            return !r.empty() && !r.starts_with("inline:") && !r.starts_with("procedural://");
        };
        auto mapKind = [](ChooserResultKind rk) -> AnimationDependencyKind {
            switch (rk) {
                case ChooserResultKind::PoseSearchDatabase: return AnimationDependencyKind::PoseSearchDatabase;
                case ChooserResultKind::AnimationClip: return AnimationDependencyKind::AnimationClip;
                case ChooserResultKind::AnimationMontage: return AnimationDependencyKind::AnimationMontage;
                case ChooserResultKind::ChooserTable: return AnimationDependencyKind::ChooserTable;
                default: return AnimationDependencyKind::AnimationClip;
            }
        };
        std::unordered_set<std::string> seen;
        for (size_t i = 0; i < def.Rows.size(); ++i) {
            const auto& row = def.Rows[i];
            if (row.ResultKind != ChooserResultKind::None && isExt(row.ResultAssetRef) &&
                seen.insert(row.ResultAssetRef).second) {
                edges.push_back({ "rows[" + std::to_string(i) + "].resultAssetRef",
                                  row.ResultAssetRef, mapKind(row.ResultKind), true });
            }
        }
        if (def.FallbackResultKind != ChooserResultKind::None && isExt(def.FallbackAssetRef) &&
            seen.insert(def.FallbackAssetRef).second) {
            edges.push_back({ "fallbackAssetRef", def.FallbackAssetRef, mapKind(def.FallbackResultKind), true });
        }
        return edges;
    }

} // namespace Kite
