#pragma once

#include <Kite/MaterialUsageFlags.hpp>
#include <filesystem>
#include <string>

namespace Kite {

    struct MaterialGraphDocument;

    class MaterialUsageEditorService {
    public:
        // Ensures `requiredFlag` is present on an in-memory MaterialGraphDocument.
        // Sets `*outDirtied = true` when the document was mutated.
        static bool EnsureUsageOnDocument(MaterialGraphDocument& doc,
                                          MaterialUsageFlag requiredFlag,
                                          bool* outDirtied = nullptr,
                                          std::string* outError = nullptr);

        // Loads a MaterialGraph (or resolves a MaterialInstance to its parent master graph),
        // ensures `requiredFlag` is set, and optionally persists the updated master graph.
        // Sets `*outAssetDirtied = true` when a modification was needed.
        static bool EnsureUsageOnAssign(const std::filesystem::path& materialAssetPath,
                                        MaterialUsageFlag requiredFlag,
                                        bool* outAssetDirtied = nullptr,
                                        bool persistToDisk = false,
                                        std::string* outError = nullptr);
    };

} // namespace Kite
