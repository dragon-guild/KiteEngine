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

#include <Kite/VectorFieldCooker.hpp>
#include <Kite/Path.hpp>

namespace Kite {

    SHA256Digest VectorFieldCooker::ComputeVectorFieldProductKey(uint64_t canonicalUUID,
                                                                 std::string_view normalizedPath,
                                                                 const SHA256Digest& sourceContentHash,
                                                                 const SHA256Digest& cookProfileHash) {
        SHA256Hasher h;
        h.UpdateLengthFramed("KiteVectorFieldCookV1");
        h.UpdateU32(ProducerSchemaVersion);
        h.UpdateU64(canonicalUUID);
        h.UpdateLengthFramed(normalizedPath);
        h.Update(sourceContentHash.Bytes.data(), sourceContentHash.Bytes.size());
        h.Update(cookProfileHash.Bytes.data(), cookProfileHash.Bytes.size());
        return h.Finalize();
    }

    bool VectorFieldCooker::CookVectorFieldBinary(const std::filesystem::path& vfPath,
                                                  const SHA256Digest& productKey,
                                                  std::vector<uint8_t>& outKtdcBytes,
                                                  std::string& outError) {
        outKtdcBytes.clear();
        outError.clear();

        ParticleVectorFieldData vfData;
        const std::string utf8Path = PathToUtf8(vfPath);
        if (!ParticleVectorFieldData::LoadFromFile(utf8Path, vfData, &outError) || !vfData.IsValid()) {
            if (outError.empty()) {
                outError = "Failed loading vector field source: " + utf8Path;
            }
            return false;
        }

        if (!ParticleVectorFieldData::SerializeToKTDC(vfData, productKey.Bytes, outKtdcBytes, &outError)) {
            if (outError.empty()) {
                outError = "Failed serializing vector field to KTDC VFLD binary: " + utf8Path;
            }
            return false;
        }
        return true;
    }

} // namespace Kite
