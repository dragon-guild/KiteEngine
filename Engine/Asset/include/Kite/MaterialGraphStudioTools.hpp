#pragma once

#include <Kite/Export.hpp>
#include <Kite/MaterialGraph.hpp>
#include <Kite/MaterialGraphSession.hpp>

#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace Kite {

    struct MaterialNodeSearchItem {
        std::string Type;
        std::string Category;
        std::string Keywords;
        int32_t Score = 0;
    };

    struct MaterialGraphFindHit {
        enum class Kind : uint8_t { Node, Parameter, TextureSlot, Comment };
        Kind HitKind = Kind::Node;
        uint64_t NodeID = 0;
        std::string Label;
        std::string Detail;
    };

    struct MaterialParameterGroupBucket {
        std::string GroupName;
        std::vector<MaterialGraphParameter> Parameters;
    };

    struct MaterialAnalyzerReport {
        uint32_t NodeCount = 0;
        uint32_t ConnectionCount = 0;
        uint32_t ParameterCount = 0;
        uint32_t TextureSlotCount = 0;
        uint32_t StaticSwitchCount = 0;
        uint32_t EstimatedPermutations = 1;
        std::vector<std::string> DuplicateParameters;
        std::vector<std::string> UnusedParameters;
        std::vector<std::pair<uint64_t, std::string>> UnusedTextureSlots;
        std::vector<std::pair<std::string, uint32_t>> ParameterWhereUsed;
        std::vector<std::string> InferredUsageFlags;
    };

    struct MaterialSubgraphPasteResult {
        bool Success = false;
        std::vector<uint64_t> NewNodeIDs;
        std::vector<std::string> AddedParameters;
        std::string ErrorMessage;
    };

    KITE_API std::vector<MaterialNodeSearchItem> SearchMaterialNodeCatalog(
        const MaterialNodeRegistry& registry,
        std::string_view query,
        size_t maxResults = 32);

    KITE_API std::string SerializeMaterialSubgraphClipboard(
        const MaterialGraphDocument& doc,
        std::span<const uint64_t> selectedNodeIDs);

    KITE_API MaterialSubgraphPasteResult PasteMaterialSubgraphIntoSession(
        MaterialGraphSession& targetSession,
        std::string_view clipboardText,
        std::array<float, 2> pasteOffset = {40.0f, 40.0f});

    KITE_API std::vector<MaterialGraphFindHit> FindInMaterialGraph(
        const MaterialGraphDocument& doc,
        std::string_view query);

    KITE_API std::string FormatMaterialPinHoverPreview(
        const MaterialGraphDocument& doc,
        uint64_t nodeID,
        std::string_view pinName,
        bool isOutput);

    KITE_API std::vector<MaterialParameterGroupBucket> BuildSortedMaterialParameterGroups(
        const MaterialGraphDocument& doc);

    KITE_API MaterialAnalyzerReport AnalyzeMaterialGraph(
        const MaterialGraphDocument& doc);

} // namespace Kite
