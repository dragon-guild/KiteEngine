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

#include <Kite/PoseSearchCooker.hpp>
#include <Kite/AnimationAssetCodec.hpp>
#include <Kite/AnimationResources.hpp>
#include <Kite/Path.hpp>
#include <Kite/PoseSearchInteraction.hpp>
#include <Kite/PoseSearchNormalizationSet.hpp>

namespace Kite {

    SHA256Digest PoseSearchCooker::ComputePoseSearchProductKey(uint64_t canonicalUUID,
                                                               std::string_view normalizedPath,
                                                               const SHA256Digest& sourceContentHash,
                                                               const SHA256Digest& cookProfileHash) {
        SHA256Hasher h;
        h.UpdateLengthFramed("KitePoseSearchCookV1");
        h.UpdateU32(ProducerSchemaVersion);
        h.UpdateU64(canonicalUUID);
        h.UpdateLengthFramed(normalizedPath);
        h.Update(sourceContentHash.Bytes.data(), sourceContentHash.Bytes.size());
        h.Update(cookProfileHash.Bytes.data(), cookProfileHash.Bytes.size());
        return h.Finalize();
    }

    bool PoseSearchCooker::CookPoseSearchDatabaseBinary(const std::filesystem::path& dbAssetPath,
                                                        const SHA256Digest& productKey,
                                                        std::vector<uint8_t>& outKtdcBytes,
                                                        std::string& outError) {
        outKtdcBytes.clear();
        outError.clear();

        const std::string ownerPath = PathToUtf8(dbAssetPath);
        PoseSearchDatabaseDefinition def;
        if (!AnimationAssetCodec::LoadPoseSearchDatabase(ownerPath, def, &outError)) {
            if (outError.empty()) {
                outError = "Failed loading PoseSearchDatabase asset: " + ownerPath;
            }
            return false;
        }

        auto rig = LoadAnimationSkeleton(def.SkeletonRef, ownerPath, &outError);
        if (!rig) {
            if (outError.empty()) {
                outError = "Failed loading PoseSearchDatabase skeleton: " + def.SkeletonRef;
            }
            return false;
        }

        PoseSearchSchemaDefinition customSchema;
        bool hasCustomSchema = false;
        if (!def.SchemaRef.empty()) {
            const std::string schemaPath = ResolveAnimationReference(def.SchemaRef, ownerPath);
            if (schemaPath.empty() || !AnimationAssetCodec::LoadPoseSearchSchema(schemaPath, customSchema, &outError)) {
                if (outError.empty()) {
                    outError = "Failed loading PoseSearchSchema asset: " + def.SchemaRef;
                }
                return false;
            }
            hasCustomSchema = true;
        }

        std::vector<std::shared_ptr<const AnimationClip>> clips;
        clips.reserve(def.ClipRefs.size());
        for (const auto& clipRef : def.ClipRefs) {
            auto clip = LoadAnimationClipResource(clipRef, rig, ownerPath, &outError);
            if (!clip) {
                if (outError.empty()) {
                    outError = "Failed loading PoseSearchDatabase clip: " + clipRef;
                }
                return false;
            }
            clips.push_back(std::move(clip));
        }

        std::shared_ptr<MirrorDataTable> mirrorTable;
        if (!def.MirrorDataTableRef.empty()) {
            const std::string mirPath = ResolveAnimationReference(def.MirrorDataTableRef, ownerPath);
            MirrorDataTableDefinition mirDef;
            if (mirPath.empty() || !AnimationAssetCodec::LoadMirrorDataTable(mirPath, mirDef, &outError)) {
                if (outError.empty()) {
                    outError = "Failed loading MirrorDataTable asset: " + def.MirrorDataTableRef;
                }
                return false;
            }
            mirrorTable = MirrorDataTable::Compile(mirDef, *rig, &outError);
            if (!mirrorTable) return false;
        }

        std::shared_ptr<PoseSearchDatabase> db;
        const PoseSearchSchemaDefinition activeSchema = hasCustomSchema
            ? customSchema
            : PoseSearchSchemaDefinition::CreateLegacyM38Schema(
                  def.PelvisBoneName, def.LeftFootBoneName, def.RightFootBoneName,
                  def.TrajectoryWeight, def.PoseWeight, def.VelocityWeight);
        bool builtOk = false;
        if (!def.BlendSpaces.empty()) {
            std::vector<std::vector<std::shared_ptr<const AnimationClip>>> bsPointClips;
            bsPointClips.reserve(def.BlendSpaces.size());
            for (const auto& bs : def.BlendSpaces) {
                std::vector<std::shared_ptr<const AnimationClip>> ptClips;
                ptClips.reserve(bs.Points.size());
                for (const auto& pt : bs.Points) {
                    auto clip = LoadAnimationClipResource(pt.ClipRef, rig, ownerPath, &outError);
                    if (!clip) {
                        if (outError.empty()) {
                            outError = "Failed loading PoseSearchDatabase BlendSpace clip: " + pt.ClipRef;
                        }
                        return false;
                    }
                    ptClips.push_back(std::move(clip));
                }
                bsPointClips.push_back(std::move(ptClips));
            }
            builtOk = PoseSearchDatabase::BuildFromClipsAndBlendSpacesWithSchema(
                def, activeSchema, *rig, clips, bsPointClips, db, &outError, mirrorTable.get());
        } else {
            builtOk = PoseSearchDatabase::BuildFromClipsWithSchema(
                def, activeSchema, *rig, clips, db, &outError, mirrorTable.get());
        }
        if (!builtOk || !db) {
            if (outError.empty()) {
                outError = "Failed building PoseSearchDatabase index";
            }
            return false;
        }

        if (!def.NormalizationSetRef.empty()) {
            auto normSet = LoadPoseSearchNormalizationSetResource(def.NormalizationSetRef, rig, ownerPath, &outError);
            if (!normSet || !normSet->HasValidStats()) {
                if (outError.empty()) {
                    outError = "Failed loading PoseSearchNormalizationSet: " + def.NormalizationSetRef;
                }
                return false;
            }
            if (!db->ReNormalizeWithSharedStats(normSet->GetStats(), &outError)) {
                return false;
            }
        }

        if (!db->SerializeToKTDC(productKey, outKtdcBytes, &outError)) {
            if (outError.empty()) {
                outError = "Failed serializing PoseSearchDatabase KTDC POSE binary";
            }
            return false;
        }
        return true;
    }

    SHA256Digest PoseSearchCooker::ComputeNormalizationSetProductKey(uint64_t canonicalUUID,
                                                                     std::string_view normalizedPath,
                                                                     const SHA256Digest& sourceContentHash,
                                                                     const SHA256Digest& cookProfileHash) {
        SHA256Hasher h;
        h.UpdateLengthFramed("KitePoseSearchNormSetCookV1");
        h.UpdateU32(kPoseSearchNormSetBinaryVersion);
        h.UpdateU64(canonicalUUID);
        h.UpdateLengthFramed(normalizedPath);
        h.Update(sourceContentHash.Bytes.data(), sourceContentHash.Bytes.size());
        h.Update(cookProfileHash.Bytes.data(), cookProfileHash.Bytes.size());
        return h.Finalize();
    }

    bool PoseSearchCooker::CookPoseSearchNormalizationSetBinary(const std::filesystem::path& normSetAssetPath,
                                                                const SHA256Digest& productKey,
                                                                std::vector<uint8_t>& outKtdcBytes,
                                                                std::string& outError) {
        outKtdcBytes.clear();
        outError.clear();

        const std::string ownerPath = PathToUtf8(normSetAssetPath);
        PoseSearchNormalizationSetDefinition def;
        if (!AnimationAssetCodec::LoadPoseSearchNormalizationSet(ownerPath, def, &outError)) {
            if (outError.empty()) {
                outError = "Failed loading PoseSearchNormalizationSet asset: " + ownerPath;
            }
            return false;
        }

        auto rig = LoadAnimationSkeleton(def.SkeletonRef, ownerPath, &outError);
        if (!rig) {
            if (outError.empty()) {
                outError = "Failed loading PoseSearchNormalizationSet skeleton: " + def.SkeletonRef;
            }
            return false;
        }

        auto normSet = LoadPoseSearchNormalizationSetResource(ownerPath, rig, ownerPath, &outError);
        if (!normSet || !normSet->HasValidStats()) {
            if (outError.empty()) {
                outError = "Failed computing PoseSearchNormalizationSet shared stats: " + ownerPath;
            }
            return false;
        }

        return normSet->SerializeToKTDC(productKey, outKtdcBytes, &outError);
    }

    SHA256Digest PoseSearchCooker::ComputeInteractionDatabaseProductKey(uint64_t canonicalUUID,
                                                                        std::string_view normalizedPath,
                                                                        const SHA256Digest& sourceContentHash,
                                                                        const SHA256Digest& cookProfileHash) {
        SHA256Hasher h;
        h.UpdateLengthFramed("KitePoseSearchInteractionCookV1");
        h.UpdateU32(kPoseSearchInteractionSchemaVersion);
        h.UpdateU64(canonicalUUID);
        h.UpdateLengthFramed(normalizedPath);
        h.Update(sourceContentHash.Bytes.data(), sourceContentHash.Bytes.size());
        h.Update(cookProfileHash.Bytes.data(), cookProfileHash.Bytes.size());
        return h.Finalize();
    }

    bool PoseSearchCooker::CookPoseSearchInteractionDatabaseBinary(const std::filesystem::path& interactionDbAssetPath,
                                                                   const SHA256Digest& productKey,
                                                                   std::vector<uint8_t>& outKtdcBytes,
                                                                   std::string& outError) {
        outKtdcBytes.clear();
        outError.clear();

        const std::string ownerPath = PathToUtf8(interactionDbAssetPath);
        PoseSearchInteractionDatabaseDefinition def;
        if (!AnimationAssetCodec::LoadPoseSearchInteractionDatabase(ownerPath, def, &outError)) {
            if (outError.empty()) {
                outError = "Failed loading PoseSearchInteractionDatabase asset: " + ownerPath;
            }
            return false;
        }

        auto rigA = LoadAnimationSkeleton(def.SkeletonARef, ownerPath, &outError);
        if (!rigA) {
            if (outError.empty()) outError = "Failed loading ActorA skeleton: " + def.SkeletonARef;
            return false;
        }
        auto rigB = LoadAnimationSkeleton(def.SkeletonBRef, ownerPath, &outError);
        if (!rigB) {
            if (outError.empty()) outError = "Failed loading ActorB skeleton: " + def.SkeletonBRef;
            return false;
        }

        PoseSearchSchemaDefinition schemaDef;
        const PoseSearchSchemaDefinition* optionalSchema = nullptr;
        if (!def.SchemaRef.empty()) {
            const std::string schemaPath = ResolveAnimationReference(def.SchemaRef, ownerPath);
            if (schemaPath.empty() || !AnimationAssetCodec::LoadPoseSearchSchema(schemaPath, schemaDef, &outError)) {
                if (outError.empty()) outError = "Failed loading PoseSearchSchema asset: " + def.SchemaRef;
                return false;
            }
            optionalSchema = &schemaDef;
        }

        std::vector<PoseSearchInteractionPairDef> pairs = def.Pairs;
        for (auto& pair : pairs) {
            pair.ActorAClip = LoadAnimationClipResource(pair.ActorAClipRef, rigA, ownerPath, &outError);
            if (!pair.ActorAClip) {
                if (outError.empty()) outError = "Failed loading ActorA clip: " + pair.ActorAClipRef;
                return false;
            }
            pair.ActorBClip = LoadAnimationClipResource(pair.ActorBClipRef, rigB, ownerPath, &outError);
            if (!pair.ActorBClip) {
                if (outError.empty()) outError = "Failed loading ActorB clip: " + pair.ActorBClipRef;
                return false;
            }
        }

        auto db = std::make_shared<PoseSearchInteractionDatabase>();
        db->SetMetadata(def);
        if (!db->BuildFromPairs(*rigA, *rigB, pairs, &outError, optionalSchema)) {
            if (outError.empty()) outError = "Failed building PoseSearchInteractionDatabase index";
            return false;
        }
        return db->SerializeToKTDC(productKey, outKtdcBytes, &outError);
    }

} // namespace Kite
