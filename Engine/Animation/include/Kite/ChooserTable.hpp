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

#pragma once

#include <Kite/Export.hpp>
#include <Kite/AnimationDefinition.hpp>
#include <Kite/CryptoHash.hpp>
#include <array>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace Kite {

    inline constexpr char kChooserKTDCDomain[4] = { 'C', 'H', 'S', 'R' };
    inline constexpr char kChooserSectionFourCC[4] = { 'C', 'H', 'S', 'R' };
    inline constexpr char kChooserMultiSectionFourCC[4] = { 'M', 'S', 'E', 'L' };
    inline constexpr uint32_t kChooserSchemaVersion = 1u;
    inline constexpr uint32_t kMaxChooserContextEntries = 32u;
    inline constexpr uint32_t kMaxChooserRecursionDepth = 8u;
    inline constexpr uint32_t kMaxChooserMultiResults = 8u;

    inline constexpr uint64_t ChooserHashString(std::string_view sv) noexcept {
        uint64_t h = 14695981039346656037ull;
        for (unsigned char c : sv) {
            h ^= static_cast<uint64_t>(c);
            h *= 1099511628211ull;
        }
        return h;
    }

    enum class ChooserColumnKind : uint32_t {
        Bool = 0,
        Int = 1,
        FloatRange = 2,
        GameplayTag = 3,
        ObjectValid = 4
    };

    enum class ChooserCellMatchOp : uint32_t {
        Any = 0,
        Equal = 1,
        NotEqual = 2,
        InRange = 3,
        HasTag = 4,
        LacksTag = 5,
        IsValid = 6,
        IsNull = 7
    };

    enum class ChooserResultKind : uint32_t {
        None = 0,
        PoseSearchDatabase = 1,
        AnimationClip = 2,
        AnimationMontage = 3,
        ChooserTable = 4
    };

    struct ChooserColumnDefinition {
        std::string Name;
        ChooserColumnKind Kind = ChooserColumnKind::Bool;
    };

    struct ChooserCellPredicate {
        ChooserCellMatchOp Op = ChooserCellMatchOp::Any;
        bool BoolValue = false;
        int32_t IntValue = 0;
        float FloatMin = 0.0f;
        float FloatMax = 0.0f;
        std::string TagValue;
    };

    struct ChooserRowDefinition {
        std::string Name;
        int32_t Priority = 0;
        ChooserResultKind ResultKind = ChooserResultKind::None;
        std::string ResultAssetRef;
        std::vector<std::string> ResultTags;
        std::vector<ChooserCellPredicate> Cells;
        float ResultCostBias = 0.0f;
    };

    struct ChooserTableDefinition {
        uint32_t SchemaVersion = kChooserSchemaVersion;
        AnimationId Id;
        std::string Name = "ChooserTable";
        std::vector<ChooserColumnDefinition> Columns;
        std::vector<ChooserRowDefinition> Rows;
        ChooserResultKind FallbackResultKind = ChooserResultKind::None;
        std::string FallbackAssetRef;
        bool MultiSelect = false;

        KITE_API bool Validate(std::vector<std::string>* outErrors = nullptr) const;
    };

    /// Fixed-capacity zero-allocation evaluation context for ChooserTable queries.
    struct ChooserEvalContext {
        struct BoolEntry { uint64_t KeyHash = 0u; bool Value = false; };
        struct IntEntry { uint64_t KeyHash = 0u; int32_t Value = 0; };
        struct FloatEntry { uint64_t KeyHash = 0u; float Value = 0.0f; };
        struct ObjectEntry { uint64_t KeyHash = 0u; bool Valid = false; };

        uint32_t BoolCount = 0u;
        std::array<BoolEntry, kMaxChooserContextEntries> Bools{};
        uint32_t IntCount = 0u;
        std::array<IntEntry, kMaxChooserContextEntries> Ints{};
        uint32_t FloatCount = 0u;
        std::array<FloatEntry, kMaxChooserContextEntries> Floats{};
        uint32_t TagCount = 0u;
        std::array<uint64_t, kMaxChooserContextEntries> Tags{};
        uint32_t ObjectCount = 0u;
        std::array<ObjectEntry, kMaxChooserContextEntries> Objects{};

        void Clear() noexcept {
            BoolCount = 0u;
            IntCount = 0u;
            FloatCount = 0u;
            TagCount = 0u;
            ObjectCount = 0u;
        }

        void SetBoolHash(uint64_t h, bool value) noexcept {
            for (uint32_t i = 0; i < BoolCount; ++i) {
                if (Bools[i].KeyHash == h) { Bools[i].Value = value; return; }
            }
            if (BoolCount < kMaxChooserContextEntries) Bools[BoolCount++] = { h, value };
        }

        void SetBool(std::string_view name, bool value) noexcept {
            SetBoolHash(ChooserHashString(name), value);
        }

        void SetIntHash(uint64_t h, int32_t value) noexcept {
            for (uint32_t i = 0; i < IntCount; ++i) {
                if (Ints[i].KeyHash == h) { Ints[i].Value = value; return; }
            }
            if (IntCount < kMaxChooserContextEntries) Ints[IntCount++] = { h, value };
        }

        void SetInt(std::string_view name, int32_t value) noexcept {
            SetIntHash(ChooserHashString(name), value);
        }

        void SetFloatHash(uint64_t h, float value) noexcept {
            for (uint32_t i = 0; i < FloatCount; ++i) {
                if (Floats[i].KeyHash == h) { Floats[i].Value = value; return; }
            }
            if (FloatCount < kMaxChooserContextEntries) Floats[FloatCount++] = { h, value };
        }

        void SetFloat(std::string_view name, float value) noexcept {
            SetFloatHash(ChooserHashString(name), value);
        }

        void AddGameplayTag(std::string_view tag) noexcept {
            const uint64_t h = ChooserHashString(tag);
            for (uint32_t i = 0; i < TagCount; ++i) {
                if (Tags[i] == h) return;
            }
            if (TagCount < kMaxChooserContextEntries) Tags[TagCount++] = h;
        }

        void SetObjectValid(std::string_view name, bool isValid) noexcept {
            const uint64_t h = ChooserHashString(name);
            for (uint32_t i = 0; i < ObjectCount; ++i) {
                if (Objects[i].KeyHash == h) { Objects[i].Valid = isValid; return; }
            }
            if (ObjectCount < kMaxChooserContextEntries) Objects[ObjectCount++] = { h, isValid };
        }

        bool FindBool(uint64_t keyHash, bool& outVal) const noexcept {
            for (uint32_t i = 0; i < BoolCount; ++i) {
                if (Bools[i].KeyHash == keyHash) { outVal = Bools[i].Value; return true; }
            }
            return false;
        }

        bool FindInt(uint64_t keyHash, int32_t& outVal) const noexcept {
            for (uint32_t i = 0; i < IntCount; ++i) {
                if (Ints[i].KeyHash == keyHash) { outVal = Ints[i].Value; return true; }
            }
            return false;
        }

        bool FindFloat(uint64_t keyHash, float& outVal) const noexcept {
            for (uint32_t i = 0; i < FloatCount; ++i) {
                if (Floats[i].KeyHash == keyHash) { outVal = Floats[i].Value; return true; }
            }
            return false;
        }

        bool HasTagHash(uint64_t tagHash) const noexcept {
            for (uint32_t i = 0; i < TagCount; ++i) {
                if (Tags[i] == tagHash) return true;
            }
            return false;
        }

        bool FindObjectValid(uint64_t keyHash, bool& outVal) const noexcept {
            for (uint32_t i = 0; i < ObjectCount; ++i) {
                if (Objects[i].KeyHash == keyHash) { outVal = Objects[i].Valid; return true; }
            }
            return false;
        }
    };

    /// Zero-allocation result referencing compiled table storage.
    struct ChooserEvalResult {
        bool Matched = false;
        bool HitCycleOrDepthLimit = false;
        int32_t MatchedRowIndex = -1;
        ChooserResultKind ResultKind = ChooserResultKind::None;
        uint32_t ResultAssetIndex = 0u;
        std::string_view ResultAssetRef;
    };

    /// Fixed-capacity zero-allocation multi-result buffer for joint Multi-DB Motion Matching queries.
    struct ChooserMultiEvalResult {
        uint32_t Count = 0u;
        bool HitCycleOrDepthLimit = false;
        std::array<ChooserEvalResult, kMaxChooserMultiResults> Entries{};
        std::array<float, kMaxChooserMultiResults> CostBiases{};
    };

    /// Compiled multi-column ChooserTable supporting zero-alloc evaluation,
    /// priority ordering, cycle-safe nested tables, and KTDC CHSR serialization.
    class ChooserTable {
    public:
        using NestedResolverFn = const ChooserTable*(*)(const void* userData, std::string_view assetRef);

        ChooserTable() = default;

        KITE_API static std::shared_ptr<ChooserTable> Compile(
            const ChooserTableDefinition& def,
            std::string* outError = nullptr);

        /// Evaluates rows in descending priority order (stable file order for ties) with zero heap allocs.
        KITE_API bool Evaluate(const ChooserEvalContext& ctx,
                               ChooserEvalResult& outResult,
                               NestedResolverFn resolver = nullptr,
                               const void* userData = nullptr,
                               uint32_t maxDepth = kMaxChooserRecursionDepth) const noexcept;

        /// Collects all matching rows up to kMaxChooserMultiResults (zero heap allocs) for Multi-DB joint search.
        KITE_API bool EvaluateMulti(const ChooserEvalContext& ctx,
                                    ChooserMultiEvalResult& outResults,
                                    NestedResolverFn resolver = nullptr,
                                    const void* userData = nullptr,
                                    uint32_t maxDepth = kMaxChooserRecursionDepth) const noexcept;

        KITE_API bool SerializeToKTDC(const SHA256Digest& productKey,
                                      std::vector<uint8_t>& outBytes,
                                      std::string* outError = nullptr) const;

        KITE_API static bool DeserializeFromKTDC(std::span<const uint8_t> bytes,
                                                 std::shared_ptr<ChooserTable>& outTable,
                                                 std::string* outError = nullptr);

        const std::string& GetName() const noexcept { return m_Name; }
        const std::string& GetId() const noexcept { return m_Id; }
        uint64_t GetNameHash() const noexcept { return m_TableHash; }
        size_t GetColumnCount() const noexcept { return m_Columns.size(); }
        size_t GetRowCount() const noexcept { return m_Rows.size(); }
        const std::vector<std::string>& GetAssetTable() const noexcept { return m_AssetRefs; }
        const ChooserTableDefinition& GetDefinition() const noexcept { return m_SourceDef; }

    private:
        struct CompiledColumn {
            uint64_t NameHash = 0u;
            ChooserColumnKind Kind = ChooserColumnKind::Bool;
        };
        struct CompiledCell {
            ChooserCellMatchOp Op = ChooserCellMatchOp::Any;
            bool BoolValue = false;
            int32_t IntValue = 0;
            float FloatMin = 0.0f;
            float FloatMax = 0.0f;
            uint64_t TagHash = 0u;
        };
        struct CompiledRow {
            int32_t Priority = 0;
            int32_t SourceIndex = 0;
            float ResultCostBias = 0.0f;
            ChooserResultKind ResultKind = ChooserResultKind::None;
            uint32_t AssetIndex = UINT32_MAX;
            uint32_t FirstCell = 0u;
            uint32_t CellCount = 0u;
        };

        bool EvaluateInternal(const ChooserEvalContext& ctx,
                              ChooserEvalResult& outResult,
                              NestedResolverFn resolver,
                              const void* userData,
                              uint32_t depth,
                              uint32_t maxDepth,
                              std::array<uint64_t, kMaxChooserRecursionDepth>& visited) const noexcept;

        void EvaluateMultiInternal(const ChooserEvalContext& ctx,
                                   ChooserMultiEvalResult& outResults,
                                   NestedResolverFn resolver,
                                   const void* userData,
                                   uint32_t depth,
                                   uint32_t maxDepth,
                                   std::array<uint64_t, kMaxChooserRecursionDepth>& visited) const noexcept;

        std::string m_Id;
        std::string m_Name;
        uint64_t m_TableHash = 0u;
        ChooserTableDefinition m_SourceDef;

        std::vector<CompiledColumn> m_Columns;
        std::vector<CompiledCell> m_Cells;
        std::vector<CompiledRow> m_Rows; // sorted by descending Priority, then SourceIndex
        std::vector<std::string> m_AssetRefs;
        ChooserResultKind m_FallbackKind = ChooserResultKind::None;
        uint32_t m_FallbackAssetIndex = UINT32_MAX;
    };

    KITE_API const char* ChooserColumnKindToString(ChooserColumnKind kind) noexcept;
    KITE_API bool ChooserColumnKindFromString(std::string_view s, ChooserColumnKind& outKind) noexcept;
    KITE_API const char* ChooserCellMatchOpToString(ChooserCellMatchOp op) noexcept;
    KITE_API bool ChooserCellMatchOpFromString(std::string_view s, ChooserCellMatchOp& outOp) noexcept;
    KITE_API const char* ChooserResultKindToString(ChooserResultKind kind) noexcept;
    KITE_API bool ChooserResultKindFromString(std::string_view s, ChooserResultKind& outKind) noexcept;

} // namespace Kite
