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

#include <Kite/RigGraphCooker.hpp>
#include <Kite/AnimationAssetCodec.hpp>
#include <Kite/AnimationResources.hpp>
#include <Kite/Path.hpp>

namespace Kite {

    SHA256Digest RigGraphCooker::ComputeRigGraphProductKey(uint64_t canonicalUUID,
                                                           std::string_view normalizedPath,
                                                           const SHA256Digest& sourceContentHash,
                                                           const SHA256Digest& cookProfileHash) {
        SHA256Hasher h;
        h.UpdateLengthFramed("KiteRigGraphCookV2");
        h.UpdateU32(ProducerSchemaVersion);
        h.UpdateU64(canonicalUUID);
        h.UpdateLengthFramed(normalizedPath);
        h.Update(sourceContentHash.Bytes.data(), sourceContentHash.Bytes.size());
        h.Update(cookProfileHash.Bytes.data(), cookProfileHash.Bytes.size());
        return h.Finalize();
    }

    bool RigGraphCooker::CookRigGraphBinary(const std::filesystem::path& rigGraphAssetPath,
                                            const SHA256Digest& productKey,
                                            std::vector<uint8_t>& outKtdcBytes,
                                            std::string& outError) {
        outKtdcBytes.clear();
        outError.clear();

        const std::string ownerPath = PathToUtf8(rigGraphAssetPath);
        RigGraphDefinition def;
        if (!AnimationAssetCodec::LoadRigGraph(ownerPath, def, &outError)) {
            if (outError.empty()) {
                outError = "Failed loading AnimationRigGraph asset: " + ownerPath;
            }
            return false;
        }

        auto rig = LoadAnimationSkeleton(def.SkeletonRef, ownerPath, &outError);
        if (!rig) {
            if (outError.empty()) {
                outError = "Failed loading AnimationRigGraph skeleton: " + def.SkeletonRef;
            }
            return false;
        }

        std::shared_ptr<RigGraphProgram> program;
        if (!RigGraphProgram::Compile(def, *rig, program, &outError) || !program) {
            if (outError.empty()) {
                outError = "Failed compiling AnimationRigGraph: " + ownerPath;
            }
            return false;
        }

        if (!program->SerializeToKTDC(productKey, outKtdcBytes, &outError)) {
            if (outError.empty()) {
                outError = "Failed serializing AnimationRigGraph KTDC RIGG payload";
            }
            return false;
        }
        return true;
    }

} // namespace Kite
