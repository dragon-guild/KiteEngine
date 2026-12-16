#pragma once

#include <Kite/CryptoHash.hpp>
#include <Kite/RigGraph.hpp>
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace Kite {

    class RigGraphCooker {
    public:
        static constexpr uint32_t ProducerSchemaVersion = kRigGraphSchemaVersion;

        static SHA256Digest ComputeRigGraphProductKey(uint64_t canonicalUUID,
                                                      std::string_view normalizedPath,
                                                      const SHA256Digest& sourceContentHash,
                                                      const SHA256Digest& cookProfileHash);

        static bool CookRigGraphBinary(const std::filesystem::path& rigGraphAssetPath,
                                       const SHA256Digest& productKey,
                                       std::vector<uint8_t>& outKtdcBytes,
                                       std::string& outError);
    };

} // namespace Kite
