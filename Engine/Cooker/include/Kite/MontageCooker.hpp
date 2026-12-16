#pragma once

#include <Kite/AnimationMontage.hpp>
#include <Kite/CryptoHash.hpp>
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace Kite {

    class MontageCooker {
    public:
        static constexpr uint32_t ProducerSchemaVersion = kAnimationMontageSchemaVersion;

        static SHA256Digest ComputeMontageProductKey(uint64_t canonicalUUID,
                                                     std::string_view normalizedPath,
                                                     const SHA256Digest& sourceContentHash,
                                                     const SHA256Digest& cookProfileHash);

        static bool CookMontageBinary(const std::filesystem::path& montageAssetPath,
                                      const SHA256Digest& productKey,
                                      std::vector<uint8_t>& outKtdcBytes,
                                      std::string& outError);
    };

} // namespace Kite
