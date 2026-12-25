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

#include <Kite/ChooserTable.hpp>
#include <Kite/SectionedBinaryContainer.hpp>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <unordered_map>

namespace Kite {
namespace {

    struct ChsrBinaryWriter {
        std::vector<uint8_t> Bytes;
        void U32(uint32_t v) {
            const size_t o = Bytes.size(); Bytes.resize(o + 4); std::memcpy(Bytes.data() + o, &v, 4);
        }
        void I32(int32_t v) { uint32_t u = 0; std::memcpy(&u, &v, 4); U32(u); }
        void F32(float v) { uint32_t u = 0; std::memcpy(&u, &v, 4); U32(u); }
        void Str(const std::string& s) {
            U32(static_cast<uint32_t>(s.size()));
            if (!s.empty()) {
                const size_t o = Bytes.size(); Bytes.resize(o + s.size()); std::memcpy(Bytes.data() + o, s.data(), s.size());
            }
        }
    };

    struct ChsrBinaryReader {
        std::span<const uint8_t> Data;
        size_t Pos = 0;
        bool Good = true;
        uint32_t U32() {
            if (Pos + 4 > Data.size()) { Good = false; return 0u; }
            uint32_t v = 0; std::memcpy(&v, Data.data() + Pos, 4); Pos += 4; return v;
        }
        int32_t I32() { uint32_t u = U32(); int32_t v = 0; std::memcpy(&v, &u, 4); return v; }
        float F32() { uint32_t u = U32(); float v = 0.0f; std::memcpy(&v, &u, 4); return v; }
        std::string Str() {
            const uint32_t n = U32();
            if (!Good || n > 1u * 1024u * 1024u || Pos + n > Data.size()) { Good = false; return {}; }
            std::string s(reinterpret_cast<const char*>(Data.data() + Pos), n);
            Pos += n;
            return s;
        }
    };

} // namespace

    const char* ChooserColumnKindToString(ChooserColumnKind kind) noexcept {
        switch (kind) {
            case ChooserColumnKind::Bool: return "Bool";
            case ChooserColumnKind::Int: return "Int";
            case ChooserColumnKind::FloatRange: return "FloatRange";
            case ChooserColumnKind::GameplayTag: return "GameplayTag";
            case ChooserColumnKind::ObjectValid: return "ObjectValid";
            default: return "Bool";
        }
    }

    bool ChooserColumnKindFromString(std::string_view s, ChooserColumnKind& outKind) noexcept {
        if (s == "Bool") { outKind = ChooserColumnKind::Bool; return true; }
        if (s == "Int" || s == "Enum") { outKind = ChooserColumnKind::Int; return true; }
        if (s == "FloatRange" || s == "Float") { outKind = ChooserColumnKind::FloatRange; return true; }
        if (s == "GameplayTag" || s == "Tag") { outKind = ChooserColumnKind::GameplayTag; return true; }
        if (s == "ObjectValid" || s == "Object") { outKind = ChooserColumnKind::ObjectValid; return true; }
        return false;
    }

    const char* ChooserCellMatchOpToString(ChooserCellMatchOp op) noexcept {
        switch (op) {
            case ChooserCellMatchOp::Any: return "Any";
            case ChooserCellMatchOp::Equal: return "Equal";
            case ChooserCellMatchOp::NotEqual: return "NotEqual";
            case ChooserCellMatchOp::InRange: return "InRange";
            case ChooserCellMatchOp::HasTag: return "HasTag";
            case ChooserCellMatchOp::LacksTag: return "LacksTag";
            case ChooserCellMatchOp::IsValid: return "IsValid";
            case ChooserCellMatchOp::IsNull: return "IsNull";
            default: return "Any";
        }
    }

    bool ChooserCellMatchOpFromString(std::string_view s, ChooserCellMatchOp& outOp) noexcept {
        if (s == "Any" || s.empty()) { outOp = ChooserCellMatchOp::Any; return true; }
        if (s == "Equal" || s == "Eq") { outOp = ChooserCellMatchOp::Equal; return true; }
        if (s == "NotEqual" || s == "Neq") { outOp = ChooserCellMatchOp::NotEqual; return true; }
        if (s == "InRange" || s == "Range") { outOp = ChooserCellMatchOp::InRange; return true; }
        if (s == "HasTag") { outOp = ChooserCellMatchOp::HasTag; return true; }
        if (s == "LacksTag") { outOp = ChooserCellMatchOp::LacksTag; return true; }
        if (s == "IsValid") { outOp = ChooserCellMatchOp::IsValid; return true; }
        if (s == "IsNull") { outOp = ChooserCellMatchOp::IsNull; return true; }
        return false;
    }

    const char* ChooserResultKindToString(ChooserResultKind kind) noexcept {
        switch (kind) {
            case ChooserResultKind::None: return "None";
            case ChooserResultKind::PoseSearchDatabase: return "PoseSearchDatabase";
            case ChooserResultKind::AnimationClip: return "AnimationClip";
            case ChooserResultKind::AnimationMontage: return "AnimationMontage";
            case ChooserResultKind::ChooserTable: return "ChooserTable";
            default: return "None";
        }
    }

    bool ChooserResultKindFromString(std::string_view s, ChooserResultKind& outKind) noexcept {
        if (s == "None" || s.empty()) { outKind = ChooserResultKind::None; return true; }
        if (s == "PoseSearchDatabase") { outKind = ChooserResultKind::PoseSearchDatabase; return true; }
        if (s == "AnimationClip") { outKind = ChooserResultKind::AnimationClip; return true; }
        if (s == "AnimationMontage") { outKind = ChooserResultKind::AnimationMontage; return true; }
        if (s == "ChooserTable") { outKind = ChooserResultKind::ChooserTable; return true; }
        return false;
    }

    bool ChooserTableDefinition::Validate(std::vector<std::string>* outErrors) const {
        bool valid = true;
        auto err = [&](const std::string& msg) {
            valid = false;
            if (outErrors) outErrors->push_back("ChooserTable '" + Name + "': " + msg);
        };
        if (SchemaVersion != kChooserSchemaVersion) err("Unsupported SchemaVersion");
        if (Id.empty()) err("Id cannot be empty");
        if (Name.empty()) err("Name cannot be empty");
        for (size_t c = 0; c < Columns.size(); ++c) {
            if (Columns[c].Name.empty()) {
                err("Columns[" + std::to_string(c) + "] has empty Name");
            }
        }
        for (size_t r = 0; r < Rows.size(); ++r) {
            const auto& row = Rows[r];
            if (!row.Cells.empty() && row.Cells.size() != Columns.size()) {
                err("Rows[" + std::to_string(r) + "] cell count does not match column count");
            }
            if (row.ResultKind != ChooserResultKind::None && row.ResultAssetRef.empty()) {
                err("Rows[" + std::to_string(r) + "] requires non-empty ResultAssetRef");
            }
            for (size_t c = 0; c < row.Cells.size() && c < Columns.size(); ++c) {
                const auto& cell = row.Cells[c];
                if (cell.Op == ChooserCellMatchOp::InRange) {
                    if (!std::isfinite(cell.FloatMin) || !std::isfinite(cell.FloatMax) || cell.FloatMin > cell.FloatMax) {
                        err("Rows[" + std::to_string(r) + "] cell[" + std::to_string(c) + "] has invalid FloatRange");
                    }
                }
            }
        }
        if (FallbackResultKind != ChooserResultKind::None && FallbackAssetRef.empty()) {
            err("FallbackResultKind requires non-empty FallbackAssetRef");
        }
        return valid;
    }

    std::shared_ptr<ChooserTable> ChooserTable::Compile(const ChooserTableDefinition& def, std::string* outError) {
        if (outError) outError->clear();
        std::vector<std::string> errs;
        if (!def.Validate(&errs)) {
            if (outError) *outError = errs.empty() ? "Invalid ChooserTableDefinition" : errs.front();
            return nullptr;
        }

        auto table = std::make_shared<ChooserTable>();
        table->m_Id = def.Id;
        table->m_Name = def.Name;
        table->m_TableHash = ChooserHashString(def.Id + ":" + def.Name);
        table->m_SourceDef = def;

        table->m_Columns.reserve(def.Columns.size());
        for (const auto& col : def.Columns) {
            table->m_Columns.push_back({ ChooserHashString(col.Name), col.Kind });
        }

        std::unordered_map<std::string, uint32_t> assetIndexMap;
        auto internAsset = [&](const std::string& ref) -> uint32_t {
            if (ref.empty()) return UINT32_MAX;
            if (auto it = assetIndexMap.find(ref); it != assetIndexMap.end()) return it->second;
            const uint32_t idx = static_cast<uint32_t>(table->m_AssetRefs.size());
            table->m_AssetRefs.push_back(ref);
            assetIndexMap.emplace(ref, idx);
            return idx;
        };

        table->m_FallbackKind = def.FallbackResultKind;
        table->m_FallbackAssetIndex = internAsset(def.FallbackAssetRef);

        table->m_Rows.reserve(def.Rows.size());
        for (size_t r = 0; r < def.Rows.size(); ++r) {
            const auto& rowDef = def.Rows[r];
            CompiledRow row;
            row.Priority = rowDef.Priority;
            row.SourceIndex = static_cast<int32_t>(r);
            row.ResultCostBias = std::isfinite(rowDef.ResultCostBias) ? rowDef.ResultCostBias : 0.0f;
            row.ResultKind = rowDef.ResultKind;
            row.AssetIndex = internAsset(rowDef.ResultAssetRef);
            row.FirstCell = static_cast<uint32_t>(table->m_Cells.size());
            row.CellCount = static_cast<uint32_t>(rowDef.Cells.size());
            for (const auto& cellDef : rowDef.Cells) {
                CompiledCell cc;
                cc.Op = cellDef.Op;
                cc.BoolValue = cellDef.BoolValue;
                cc.IntValue = cellDef.IntValue;
                cc.FloatMin = cellDef.FloatMin;
                cc.FloatMax = cellDef.FloatMax;
                cc.TagHash = cellDef.TagValue.empty() ? 0u : ChooserHashString(cellDef.TagValue);
                table->m_Cells.push_back(cc);
            }
            table->m_Rows.push_back(row);
        }

        std::stable_sort(table->m_Rows.begin(), table->m_Rows.end(), [](const CompiledRow& a, const CompiledRow& b) {
            if (a.Priority != b.Priority) return a.Priority > b.Priority;
            return a.SourceIndex < b.SourceIndex;
        });

        return table;
    }

    bool ChooserTable::Evaluate(const ChooserEvalContext& ctx,
                                ChooserEvalResult& outResult,
                                NestedResolverFn resolver,
                                const void* userData,
                                uint32_t maxDepth) const noexcept {
        outResult = ChooserEvalResult{};
        std::array<uint64_t, kMaxChooserRecursionDepth> visited{};
        const uint32_t cappedDepth = std::min(maxDepth, kMaxChooserRecursionDepth);
        return EvaluateInternal(ctx, outResult, resolver, userData, 0u, cappedDepth, visited);
    }

    bool ChooserTable::EvaluateInternal(const ChooserEvalContext& ctx,
                                        ChooserEvalResult& outResult,
                                        NestedResolverFn resolver,
                                        const void* userData,
                                        uint32_t depth,
                                        uint32_t maxDepth,
                                        std::array<uint64_t, kMaxChooserRecursionDepth>& visited) const noexcept {
        if (depth >= maxDepth) {
            outResult.HitCycleOrDepthLimit = true;
            return false;
        }
        for (uint32_t d = 0; d < depth; ++d) {
            if (visited[d] == m_TableHash) {
                outResult.HitCycleOrDepthLimit = true;
                return false;
            }
        }
        visited[depth] = m_TableHash;

        auto cellMatches = [&](const CompiledColumn& col, const CompiledCell& cell) noexcept -> bool {
            if (cell.Op == ChooserCellMatchOp::Any) return true;
            switch (col.Kind) {
                case ChooserColumnKind::Bool: {
                    bool val = false;
                    if (!ctx.FindBool(col.NameHash, val)) return false;
                    if (cell.Op == ChooserCellMatchOp::Equal) return val == cell.BoolValue;
                    if (cell.Op == ChooserCellMatchOp::NotEqual) return val != cell.BoolValue;
                    return false;
                }
                case ChooserColumnKind::Int: {
                    int32_t val = 0;
                    if (!ctx.FindInt(col.NameHash, val)) return false;
                    if (cell.Op == ChooserCellMatchOp::Equal) return val == cell.IntValue;
                    if (cell.Op == ChooserCellMatchOp::NotEqual) return val != cell.IntValue;
                    return false;
                }
                case ChooserColumnKind::FloatRange: {
                    float val = 0.0f;
                    if (!ctx.FindFloat(col.NameHash, val)) return false;
                    if (cell.Op == ChooserCellMatchOp::InRange) return val >= cell.FloatMin && val <= cell.FloatMax;
                    if (cell.Op == ChooserCellMatchOp::Equal) return std::abs(val - cell.FloatMin) <= 1e-5f;
                    return false;
                }
                case ChooserColumnKind::GameplayTag: {
                    const bool has = ctx.HasTagHash(cell.TagHash);
                    if (cell.Op == ChooserCellMatchOp::HasTag) return has;
                    if (cell.Op == ChooserCellMatchOp::LacksTag) return !has;
                    return false;
                }
                case ChooserColumnKind::ObjectValid: {
                    bool valid = false;
                    ctx.FindObjectValid(col.NameHash, valid);
                    if (cell.Op == ChooserCellMatchOp::IsValid) return valid;
                    if (cell.Op == ChooserCellMatchOp::IsNull) return !valid;
                    return false;
                }
                default:
                    return false;
            }
        };

        for (const auto& row : m_Rows) {
            bool rowMatched = true;
            const uint32_t checkCols = std::min<uint32_t>(row.CellCount, static_cast<uint32_t>(m_Columns.size()));
            for (uint32_t c = 0; c < checkCols; ++c) {
                if (!cellMatches(m_Columns[c], m_Cells[row.FirstCell + c])) {
                    rowMatched = false;
                    break;
                }
            }
            if (!rowMatched) continue;

            if (row.ResultKind == ChooserResultKind::ChooserTable && row.AssetIndex < m_AssetRefs.size()) {
                if (resolver) {
                    if (const ChooserTable* nested = resolver(userData, m_AssetRefs[row.AssetIndex])) {
                        ChooserEvalResult subRes{};
                        if (nested->EvaluateInternal(ctx, subRes, resolver, userData, depth + 1u, maxDepth, visited)) {
                            outResult = subRes;
                            return true;
                        }
                        if (subRes.HitCycleOrDepthLimit) {
                            outResult.HitCycleOrDepthLimit = true;
                        }
                    }
                }
                continue;
            }

            outResult.Matched = true;
            outResult.MatchedRowIndex = row.SourceIndex;
            outResult.ResultKind = row.ResultKind;
            outResult.ResultAssetIndex = row.AssetIndex;
            outResult.ResultAssetRef = (row.AssetIndex < m_AssetRefs.size())
                ? std::string_view(m_AssetRefs[row.AssetIndex])
                : std::string_view{};
            return true;
        }

        if (m_FallbackKind != ChooserResultKind::None && m_FallbackAssetIndex < m_AssetRefs.size()) {
            outResult.Matched = true;
            outResult.MatchedRowIndex = -1;
            outResult.ResultKind = m_FallbackKind;
            outResult.ResultAssetIndex = m_FallbackAssetIndex;
            outResult.ResultAssetRef = m_AssetRefs[m_FallbackAssetIndex];
            return true;
        }
        return false;
    }

    bool ChooserTable::EvaluateMulti(const ChooserEvalContext& ctx,
                                     ChooserMultiEvalResult& outResults,
                                     NestedResolverFn resolver,
                                     const void* userData,
                                     uint32_t maxDepth) const noexcept {
        outResults = ChooserMultiEvalResult{};
        std::array<uint64_t, kMaxChooserRecursionDepth> visited{};
        const uint32_t cappedDepth = std::min(maxDepth, kMaxChooserRecursionDepth);
        EvaluateMultiInternal(ctx, outResults, resolver, userData, 0u, cappedDepth, visited);
        return outResults.Count > 0u;
    }

    void ChooserTable::EvaluateMultiInternal(const ChooserEvalContext& ctx,
                                             ChooserMultiEvalResult& outResults,
                                             NestedResolverFn resolver,
                                             const void* userData,
                                             uint32_t depth,
                                             uint32_t maxDepth,
                                             std::array<uint64_t, kMaxChooserRecursionDepth>& visited) const noexcept {
        if (depth >= maxDepth) {
            outResults.HitCycleOrDepthLimit = true;
            return;
        }
        for (uint32_t d = 0u; d < depth; ++d) {
            if (visited[d] == m_TableHash) {
                outResults.HitCycleOrDepthLimit = true;
                return;
            }
        }
        visited[depth] = m_TableHash;

        auto cellMatches = [&](const CompiledColumn& col, const CompiledCell& cell) noexcept -> bool {
            if (cell.Op == ChooserCellMatchOp::Any) return true;
            switch (col.Kind) {
                case ChooserColumnKind::Bool: {
                    bool val = false;
                    if (!ctx.FindBool(col.NameHash, val)) return false;
                    if (cell.Op == ChooserCellMatchOp::Equal) return val == cell.BoolValue;
                    if (cell.Op == ChooserCellMatchOp::NotEqual) return val != cell.BoolValue;
                    return false;
                }
                case ChooserColumnKind::Int: {
                    int32_t val = 0;
                    if (!ctx.FindInt(col.NameHash, val)) return false;
                    if (cell.Op == ChooserCellMatchOp::Equal) return val == cell.IntValue;
                    if (cell.Op == ChooserCellMatchOp::NotEqual) return val != cell.IntValue;
                    return false;
                }
                case ChooserColumnKind::FloatRange: {
                    float val = 0.0f;
                    if (!ctx.FindFloat(col.NameHash, val)) return false;
                    if (cell.Op == ChooserCellMatchOp::InRange) return val >= cell.FloatMin && val <= cell.FloatMax;
                    if (cell.Op == ChooserCellMatchOp::Equal) return std::abs(val - cell.FloatMin) <= 1e-5f;
                    return false;
                }
                case ChooserColumnKind::GameplayTag: {
                    const bool has = ctx.HasTagHash(cell.TagHash);
                    if (cell.Op == ChooserCellMatchOp::HasTag) return has;
                    if (cell.Op == ChooserCellMatchOp::LacksTag) return !has;
                    return false;
                }
                case ChooserColumnKind::ObjectValid: {
                    bool valid = false;
                    ctx.FindObjectValid(col.NameHash, valid);
                    if (cell.Op == ChooserCellMatchOp::IsValid) return valid;
                    if (cell.Op == ChooserCellMatchOp::IsNull) return !valid;
                    return false;
                }
                default:
                    return false;
            }
        };

        auto pushUnique = [&](ChooserResultKind rk, uint32_t assetIdx, std::string_view ref, int32_t rowIdx, float bias) noexcept {
            for (uint32_t i = 0u; i < outResults.Count; ++i) {
                if (outResults.Entries[i].ResultKind == rk &&
                    outResults.Entries[i].ResultAssetRef == ref) {
                    return; // Deduplicate; higher-priority row already recorded.
                }
            }
            if (outResults.Count >= kMaxChooserMultiResults) return;
            const uint32_t slot = outResults.Count++;
            auto& e = outResults.Entries[slot];
            e.Matched = true;
            e.MatchedRowIndex = rowIdx;
            e.ResultKind = rk;
            e.ResultAssetIndex = assetIdx;
            e.ResultAssetRef = ref;
            outResults.CostBiases[slot] = bias;
        };

        for (const auto& row : m_Rows) {
            if (outResults.Count >= kMaxChooserMultiResults) break;
            bool rowMatched = true;
            const uint32_t checkCols = std::min<uint32_t>(row.CellCount, static_cast<uint32_t>(m_Columns.size()));
            for (uint32_t c = 0u; c < checkCols; ++c) {
                if (!cellMatches(m_Columns[c], m_Cells[row.FirstCell + c])) {
                    rowMatched = false;
                    break;
                }
            }
            if (!rowMatched) continue;

            if (row.ResultKind == ChooserResultKind::ChooserTable && row.AssetIndex < m_AssetRefs.size()) {
                if (resolver) {
                    if (const ChooserTable* nested = resolver(userData, m_AssetRefs[row.AssetIndex])) {
                        nested->EvaluateMultiInternal(ctx, outResults, resolver, userData, depth + 1u, maxDepth, visited);
                    }
                }
                continue;
            }
            if (row.ResultKind != ChooserResultKind::None && row.AssetIndex < m_AssetRefs.size()) {
                pushUnique(row.ResultKind, row.AssetIndex, m_AssetRefs[row.AssetIndex], row.SourceIndex, row.ResultCostBias);
            }
        }

        if (outResults.Count == 0u && m_FallbackKind != ChooserResultKind::None && m_FallbackAssetIndex < m_AssetRefs.size()) {
            pushUnique(m_FallbackKind, m_FallbackAssetIndex, m_AssetRefs[m_FallbackAssetIndex], -1, 0.0f);
        }
    }

    bool ChooserTable::SerializeToKTDC(const SHA256Digest& productKey,
                                       std::vector<uint8_t>& outBytes,
                                       std::string* outError) const {
        ChsrBinaryWriter w;
        w.U32(kChooserSchemaVersion);
        w.Str(m_SourceDef.Id);
        w.Str(m_SourceDef.Name);
        w.U32(static_cast<uint32_t>(m_SourceDef.FallbackResultKind));
        w.Str(m_SourceDef.FallbackAssetRef);

        w.U32(static_cast<uint32_t>(m_SourceDef.Columns.size()));
        for (const auto& col : m_SourceDef.Columns) {
            w.Str(col.Name);
            w.U32(static_cast<uint32_t>(col.Kind));
        }

        w.U32(static_cast<uint32_t>(m_SourceDef.Rows.size()));
        for (const auto& row : m_SourceDef.Rows) {
            w.Str(row.Name);
            w.I32(row.Priority);
            w.U32(static_cast<uint32_t>(row.ResultKind));
            w.Str(row.ResultAssetRef);
            w.U32(static_cast<uint32_t>(row.ResultTags.size()));
            for (const auto& t : row.ResultTags) w.Str(t);
            w.U32(static_cast<uint32_t>(row.Cells.size()));
            for (const auto& cell : row.Cells) {
                w.U32(static_cast<uint32_t>(cell.Op));
                w.U32(cell.BoolValue ? 1u : 0u);
                w.I32(cell.IntValue);
                w.F32(cell.FloatMin);
                w.F32(cell.FloatMax);
                w.Str(cell.TagValue);
            }
        }

        std::vector<SectionedBinaryWriter::SectionInput> sections;
        sections.emplace_back();
        std::memcpy(sections[0].FourCC, kChooserSectionFourCC, 4u);
        sections[0].SchemaVersion = kChooserSchemaVersion;
        sections[0].Flags = KTDC_SECTION_MANDATORY;
        sections[0].Data = std::move(w.Bytes);

        bool anyBias = false;
        for (const auto& row : m_SourceDef.Rows) {
            if (std::abs(row.ResultCostBias) > 1e-6f) { anyBias = true; break; }
        }
        if (m_SourceDef.MultiSelect || anyBias) {
            ChsrBinaryWriter mw;
            mw.U32(m_SourceDef.MultiSelect ? 1u : 0u);
            mw.U32(static_cast<uint32_t>(m_SourceDef.Rows.size()));
            for (const auto& row : m_SourceDef.Rows) mw.F32(row.ResultCostBias);
            sections.emplace_back();
            std::memcpy(sections.back().FourCC, kChooserMultiSectionFourCC, 4u);
            sections.back().SchemaVersion = 1u;
            sections.back().Flags = 0u;
            sections.back().Data = std::move(mw.Bytes);
        }
        return SectionedBinaryWriter::Serialize(kChooserKTDCDomain, productKey, sections, outBytes, 0u, outError);
    }

    bool ChooserTable::DeserializeFromKTDC(std::span<const uint8_t> bytes,
                                           std::shared_ptr<ChooserTable>& outTable,
                                           std::string* outError) {
        if (outError) outError->clear();
        auto fail = [&](const std::string& msg) {
            if (outError) *outError = msg;
            return false;
        };

        SectionedBinaryReader reader;
        if (!reader.Parse(bytes, kChooserKTDCDomain, outError)) return false;

        std::span<const uint8_t> payload;
        if (reader.ReadSection(kChooserSectionFourCC, kChooserSchemaVersion, payload, outError) !=
            SectionedBinaryReader::SectionReadStatus::Ok || payload.empty()) {
            if (outError && outError->empty()) *outError = "Missing CHSR section in KTDC payload";
            return false;
        }

        ChsrBinaryReader r{ payload };
        ChooserTableDefinition def;
        def.SchemaVersion = r.U32();
        def.Id = r.Str();
        def.Name = r.Str();
        const uint32_t fbKind = r.U32();
        if (fbKind > static_cast<uint32_t>(ChooserResultKind::ChooserTable)) return fail("Invalid CHSR fallback kind");
        def.FallbackResultKind = static_cast<ChooserResultKind>(fbKind);
        def.FallbackAssetRef = r.Str();

        const uint32_t colCount = r.U32();
        if (!r.Good || colCount > 64u) return fail("Invalid CHSR column count");
        def.Columns.resize(colCount);
        for (uint32_t c = 0; c < colCount; ++c) {
            def.Columns[c].Name = r.Str();
            const uint32_t k = r.U32();
            if (k > static_cast<uint32_t>(ChooserColumnKind::ObjectValid)) return fail("Invalid CHSR column kind");
            def.Columns[c].Kind = static_cast<ChooserColumnKind>(k);
        }

        const uint32_t rowCount = r.U32();
        if (!r.Good || rowCount > 10000u) return fail("Invalid CHSR row count");
        def.Rows.resize(rowCount);
        for (uint32_t i = 0; i < rowCount; ++i) {
            auto& row = def.Rows[i];
            row.Name = r.Str();
            row.Priority = r.I32();
            const uint32_t rk = r.U32();
            if (rk > static_cast<uint32_t>(ChooserResultKind::ChooserTable)) return fail("Invalid CHSR row result kind");
            row.ResultKind = static_cast<ChooserResultKind>(rk);
            row.ResultAssetRef = r.Str();
            const uint32_t tagCount = r.U32();
            if (!r.Good || tagCount > 64u) return fail("Invalid CHSR row tag count");
            row.ResultTags.resize(tagCount);
            for (uint32_t t = 0; t < tagCount; ++t) row.ResultTags[t] = r.Str();
            const uint32_t cellCount = r.U32();
            if (!r.Good || cellCount > 64u) return fail("Invalid CHSR row cell count");
            row.Cells.resize(cellCount);
            for (uint32_t c = 0; c < cellCount; ++c) {
                const uint32_t op = r.U32();
                if (op > static_cast<uint32_t>(ChooserCellMatchOp::IsNull)) return fail("Invalid CHSR cell op");
                row.Cells[c].Op = static_cast<ChooserCellMatchOp>(op);
                row.Cells[c].BoolValue = (r.U32() != 0u);
                row.Cells[c].IntValue = r.I32();
                row.Cells[c].FloatMin = r.F32();
                row.Cells[c].FloatMax = r.F32();
                row.Cells[c].TagValue = r.Str();
            }
        }
        if (!r.Good) return fail("Truncated CHSR payload");

        std::span<const uint8_t> mselPayload;
        if (reader.ReadSection(kChooserMultiSectionFourCC, 1u, mselPayload, nullptr) ==
                SectionedBinaryReader::SectionReadStatus::Ok && !mselPayload.empty()) {
            ChsrBinaryReader mr{ mselPayload };
            def.MultiSelect = (mr.U32() != 0u);
            const uint32_t biasCount = mr.U32();
            if (mr.Good && biasCount == rowCount) {
                for (uint32_t i = 0u; i < biasCount; ++i) {
                    const float b = mr.F32();
                    if (std::isfinite(b)) def.Rows[i].ResultCostBias = b;
                }
            }
        }
        outTable = Compile(def, outError);
        return outTable != nullptr;
    }

} // namespace Kite
