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
#include <Kite/FileSystem.hpp>
#include <Kite/Path.hpp>
#include <algorithm>
#include <unordered_set>

namespace Kite {

    bool AnimationAssetCodec::EncodePoseSearchDatabase(const PoseSearchDatabaseDefinition& def, AssetDocument& outDoc) {
        if (!def.Validate()) return false;
        outDoc.Kind = AssetKind::PoseSearchDatabase;
        auto root = std::make_shared<AssetBlock>();
        root->Type = "PoseSearchDatabase";
        root->SetUInt("version", def.SchemaVersion);
        root->SetString("id", def.Id);
        root->SetString("name", def.Name);
        if (!def.SkeletonRef.empty()) root->SetString("skeletonRef", def.SkeletonRef);
        if (!def.SchemaRef.empty()) root->SetString("schemaRef", def.SchemaRef);
        if (!def.NormalizationSetRef.empty()) root->SetString("normalizationSetRef", def.NormalizationSetRef);
        if (!def.MirrorDataTableRef.empty()) root->SetString("mirrorDataTableRef", def.MirrorDataTableRef);
        if (!def.CompatibilitySignature.empty()) root->SetString("compatibilitySignature", def.CompatibilitySignature);
        root->SetFloat("sampleRate", def.SampleRate);
        if (!def.PelvisBoneName.empty()) root->SetString("pelvisBone", def.PelvisBoneName);
        if (!def.LeftFootBoneName.empty()) root->SetString("leftFootBone", def.LeftFootBoneName);
        if (!def.RightFootBoneName.empty()) root->SetString("rightFootBone", def.RightFootBoneName);
        root->SetFloat("trajectoryWeight", def.TrajectoryWeight);
        root->SetFloat("poseWeight", def.PoseWeight);
        root->SetFloat("velocityWeight", def.VelocityWeight);
        root->SetFloat("continuingPoseBias", def.ContinuingPoseBias);
        root->SetFloat("inertializeDuration", def.InertializeDuration);
        if (def.ExcludeEndSeconds > 1e-4f) {
            root->SetFloat("excludeEndSeconds", def.ExcludeEndSeconds);
        }
        if (def.IndexMode == PoseSearchIndexMode::PCA_PQ) {
            root->SetString("indexMode", "PCA_PQ");
        }

        for (size_t i = 0; i < def.ClipRefs.size(); ++i) {
            auto cBlk = std::make_shared<AssetBlock>();
            cBlk->Type = "Clip";
            cBlk->SetString("ref", def.ClipRefs[i]);
            if (i < def.ClipMetadata.size()) {
                const auto& m = def.ClipMetadata[i];
                if (std::abs(m.CostBias) > 1e-6f) cBlk->SetFloat("costBias", m.CostBias);
                if (m.MirrorPolicy == PoseSearchMirrorPolicy::MirroredOnly) cBlk->SetString("mirrorPolicy", "MirroredOnly");
                else if (m.MirrorPolicy == PoseSearchMirrorPolicy::Both) cBlk->SetString("mirrorPolicy", "Both");
                if (m.LoopOverride == PoseSearchLoopOverride::ForceLoop) cBlk->SetString("loopOverride", "ForceLoop");
                else if (m.LoopOverride == PoseSearchLoopOverride::ForceNonLoop) cBlk->SetString("loopOverride", "ForceNonLoop");
                if (!m.Tags.empty()) {
                    std::string joined;
                    for (size_t t = 0; t < m.Tags.size(); ++t) {
                        if (t > 0) joined += ",";
                        joined += m.Tags[t];
                    }
                    cBlk->SetString("tags", joined);
                }
            }
            root->Children.push_back(std::move(cBlk));
        }

        for (const auto& bs : def.BlendSpaces) {
            auto bBlk = std::make_shared<AssetBlock>();
            bBlk->Type = "BlendSpace";
            bBlk->SetString("name", bs.Name);
            bBlk->SetBool("is2D", bs.Is2D);
            bBlk->SetUInt("gridSamplesX", bs.GridSamplesX);
            bBlk->SetUInt("gridSamplesY", bs.GridSamplesY);
            bBlk->SetFloat("minX", bs.MinX);
            bBlk->SetFloat("maxX", bs.MaxX);
            bBlk->SetFloat("minY", bs.MinY);
            bBlk->SetFloat("maxY", bs.MaxY);
            if (std::abs(bs.CostBias) > 1e-6f) bBlk->SetFloat("costBias", bs.CostBias);
            for (const auto& pt : bs.Points) {
                auto pBlk = std::make_shared<AssetBlock>();
                pBlk->Type = "Point";
                pBlk->SetFloat("x", pt.X);
                pBlk->SetFloat("y", pt.Y);
                pBlk->SetString("clipRef", pt.ClipRef);
                bBlk->Children.push_back(std::move(pBlk));
            }
            root->Children.push_back(std::move(bBlk));
        }

        outDoc.Root = root;
        return true;
    }

    bool AnimationAssetCodec::DecodePoseSearchDatabase(const AssetDocument& doc,
                                                       PoseSearchDatabaseDefinition& outDef,
                                                       std::string* outError) {
        if (!doc.Root || doc.Root->Type != "PoseSearchDatabase") {
            if (outError) *outError = "Document root is not of type PoseSearchDatabase";
            return false;
        }
        PoseSearchDatabaseDefinition cand;
        cand.SchemaVersion = doc.Root->GetUInt("version", 1u);
        cand.Id = doc.Root->GetString("id");
        cand.Name = doc.Root->GetString("name", "PoseSearchDatabase");
        cand.SkeletonRef = doc.Root->GetString("skeletonRef");
        cand.SchemaRef = doc.Root->GetString("schemaRef");
        cand.NormalizationSetRef = doc.Root->GetString("normalizationSetRef");
        cand.MirrorDataTableRef = doc.Root->GetString("mirrorDataTableRef");
        cand.CompatibilitySignature = doc.Root->GetString("compatibilitySignature");
        cand.SampleRate = doc.Root->GetFloat("sampleRate", 30.0f);
        cand.PelvisBoneName = doc.Root->GetString("pelvisBone", "Hips");
        cand.LeftFootBoneName = doc.Root->GetString("leftFootBone", "LeftFoot");
        cand.RightFootBoneName = doc.Root->GetString("rightFootBone", "RightFoot");
        cand.TrajectoryWeight = doc.Root->GetFloat("trajectoryWeight", 1.5f);
        cand.PoseWeight = doc.Root->GetFloat("poseWeight", 1.0f);
        cand.VelocityWeight = doc.Root->GetFloat("velocityWeight", 0.75f);
        cand.ContinuingPoseBias = doc.Root->GetFloat("continuingPoseBias", -0.15f);
        cand.InertializeDuration = doc.Root->GetFloat("inertializeDuration", 0.2f);
        cand.ExcludeEndSeconds = doc.Root->GetFloat("excludeEndSeconds", 0.0f);
        if (doc.Root->GetString("indexMode", "KDTree") == "PCA_PQ") {
            cand.IndexMode = PoseSearchIndexMode::PCA_PQ;
        }

        bool anyMeta = false;
        for (const auto& child : doc.Root->Children) {
            if (child->Type == "Clip") {
                cand.ClipRefs.push_back(child->GetString("ref"));
                PoseSearchClipMetadata m;
                m.CostBias = child->GetFloat("costBias", 0.0f);
                const std::string mp = child->GetString("mirrorPolicy", "OriginalOnly");
                if (mp == "MirroredOnly") m.MirrorPolicy = PoseSearchMirrorPolicy::MirroredOnly;
                else if (mp == "Both") m.MirrorPolicy = PoseSearchMirrorPolicy::Both;
                const std::string lo = child->GetString("loopOverride", "Auto");
                if (lo == "ForceLoop") m.LoopOverride = PoseSearchLoopOverride::ForceLoop;
                else if (lo == "ForceNonLoop") m.LoopOverride = PoseSearchLoopOverride::ForceNonLoop;
                const std::string tagsStr = child->GetString("tags");
                if (!tagsStr.empty()) {
                    size_t pos = 0;
                    while (pos < tagsStr.size()) {
                        const size_t comma = tagsStr.find(',', pos);
                        const std::string tok = (comma == std::string::npos) ? tagsStr.substr(pos) : tagsStr.substr(pos, comma - pos);
                        if (!tok.empty()) m.Tags.push_back(tok);
                        if (comma == std::string::npos) break;
                        pos = comma + 1;
                    }
                }
                if (std::abs(m.CostBias) > 1e-6f || m.MirrorPolicy != PoseSearchMirrorPolicy::OriginalOnly ||
                    m.LoopOverride != PoseSearchLoopOverride::Auto || !m.Tags.empty()) {
                    anyMeta = true;
                }
                cand.ClipMetadata.push_back(std::move(m));
            } else if (child->Type == "BlendSpace") {
                PoseSearchBlendSpaceDef bs;
                bs.Name = child->GetString("name", "BlendSpace");
                bs.Is2D = child->GetBool("is2D", false);
                bs.GridSamplesX = child->GetUInt("gridSamplesX", 5u);
                bs.GridSamplesY = child->GetUInt("gridSamplesY", bs.Is2D ? 5u : 1u);
                bs.MinX = child->GetFloat("minX", -1.0f);
                bs.MaxX = child->GetFloat("maxX", 1.0f);
                bs.MinY = child->GetFloat("minY", -1.0f);
                bs.MaxY = child->GetFloat("maxY", 1.0f);
                bs.CostBias = child->GetFloat("costBias", 0.0f);
                for (const auto& pBlk : child->Children) {
                    if (pBlk->Type != "Point") continue;
                    PoseSearchBlendSpacePointDef pt;
                    pt.X = pBlk->GetFloat("x", 0.0f);
                    pt.Y = pBlk->GetFloat("y", 0.0f);
                    pt.ClipRef = pBlk->GetString("clipRef");
                    bs.Points.push_back(std::move(pt));
                }
                cand.BlendSpaces.push_back(std::move(bs));
            }
        }
        if (!anyMeta) cand.ClipMetadata.clear();

        std::vector<std::string> errors;
        if (!cand.Validate(&errors)) {
            if (outError) *outError = errors.empty() ? "Invalid PoseSearchDatabase asset" : errors.front();
            return false;
        }
        outDef = std::move(cand);
        return true;
    }

    bool AnimationAssetCodec::SavePoseSearchDatabase(const std::string& filepath,
                                                     const PoseSearchDatabaseDefinition& def,
                                                     std::string* outError) {
        AssetDocument doc;
        if (!EncodePoseSearchDatabase(def, doc)) {
            if (outError) *outError = "Failed to encode PoseSearchDatabase";
            return false;
        }
        const std::string text = AssetDSL::SerializeDocument(doc);
        return FileSystem::WriteIdentifiedTextFile(PathFromUtf8(filepath), text, outError);
    }

    bool AnimationAssetCodec::LoadPoseSearchDatabase(const std::string& filepath,
                                                     PoseSearchDatabaseDefinition& outDef,
                                                     std::string* outError) {
        const std::string content = FileSystem::ReadTextFile(PathFromUtf8(filepath));
        if (content.empty() && !FileSystem::Exists(PathFromUtf8(filepath))) {
            if (outError) *outError = "PoseSearchDatabase file not found: " + filepath;
            return false;
        }
        AssetDocument doc;
        if (!AssetDSL::ParseSource(content, doc, outError)) {
            return false;
        }
        return DecodePoseSearchDatabase(doc, outDef, outError);
    }

    std::vector<AnimationDependencyEdge> AnimationAssetCodec::EnumerateAnimationDependencies(const PoseSearchDatabaseDefinition& def) {
        std::vector<AnimationDependencyEdge> edges;
        auto isExt = [](const std::string& r) {
            return !r.empty() && !r.starts_with("inline:") && !r.starts_with("procedural://");
        };
        if (isExt(def.SkeletonRef)) {
            edges.push_back({ "skeletonRef", def.SkeletonRef, AnimationDependencyKind::Skeleton, true });
        }
        if (isExt(def.SchemaRef)) {
            edges.push_back({ "schemaRef", def.SchemaRef, AnimationDependencyKind::PoseSearchSchema, true });
        }
        if (isExt(def.NormalizationSetRef)) {
            edges.push_back({ "normalizationSetRef", def.NormalizationSetRef, AnimationDependencyKind::PoseSearchNormalizationSet, true });
        }
        if (isExt(def.MirrorDataTableRef)) {
            edges.push_back({ "mirrorDataTableRef", def.MirrorDataTableRef, AnimationDependencyKind::MirrorDataTable, true });
        }
        std::unordered_set<std::string> seenClips;
        for (size_t i = 0; i < def.ClipRefs.size(); ++i) {
            if (isExt(def.ClipRefs[i]) && seenClips.insert(def.ClipRefs[i]).second) {
                edges.push_back({ "clips[" + std::to_string(i) + "].ref", def.ClipRefs[i], AnimationDependencyKind::AnimationClip, true });
            }
        }
        for (size_t bi = 0; bi < def.BlendSpaces.size(); ++bi) {
            for (size_t pi = 0; pi < def.BlendSpaces[bi].Points.size(); ++pi) {
                const auto& ref = def.BlendSpaces[bi].Points[pi].ClipRef;
                if (isExt(ref) && seenClips.insert(ref).second) {
                    edges.push_back({ "blendSpaces[" + std::to_string(bi) + "].points[" + std::to_string(pi) + "].clipRef",
                                      ref, AnimationDependencyKind::AnimationClip, true });
                }
            }
        }
        return edges;
    }

    bool AnimationAssetCodec::EncodePoseSearchSchema(const PoseSearchSchemaDefinition& def, AssetDocument& outDoc) {
        if (!def.Validate()) return false;
        outDoc.Kind = AssetKind::PoseSearchSchema;
        auto root = std::make_shared<AssetBlock>();
        root->Type = "PoseSearchSchema";
        root->SetUInt("version", def.SchemaVersion);
        root->SetString("id", def.Id);
        root->SetString("name", def.Name);
        if (!def.SkeletonRef.empty()) root->SetString("skeletonRef", def.SkeletonRef);
        if (!def.CompatibilitySignature.empty()) root->SetString("compatibilitySignature", def.CompatibilitySignature);
        root->SetString("normalizationMode", PoseSearchNormalizationModeToString(def.NormalizationMode));

        for (const auto& ch : def.Channels) {
            auto blk = std::make_shared<AssetBlock>();
            blk->Type = "Channel";
            blk->SetString("kind", PoseSearchChannelKindToString(ch.Kind));
            if (ch.IsTrajectoryChannel()) {
                blk->SetFloat("timeOffset", ch.TimeOffset);
            }
            if (!ch.BoneName.empty()) {
                blk->SetString("bone", ch.BoneName);
            }
            blk->SetFloat("weight", ch.Weight);
            if (ch.MinStdDev > 0.0f) {
                blk->SetFloat("minStdDev", ch.MinStdDev);
            }
            if (ch.InteractionRole != PoseSearchInteractionRole::None) {
                blk->SetString("interactionRole", PoseSearchInteractionRoleToString(ch.InteractionRole));
            }
            root->Children.push_back(std::move(blk));
        }

        outDoc.Root = root;
        return true;
    }

    bool AnimationAssetCodec::DecodePoseSearchSchema(const AssetDocument& doc,
                                                     PoseSearchSchemaDefinition& outDef,
                                                     std::string* outError) {
        if (!doc.Root || doc.Root->Type != "PoseSearchSchema") {
            if (outError) *outError = "Document root is not of type PoseSearchSchema";
            return false;
        }
        PoseSearchSchemaDefinition cand;
        cand.SchemaVersion = doc.Root->GetUInt("version", 1u);
        cand.Id = doc.Root->GetString("id");
        cand.Name = doc.Root->GetString("name", "PoseSearchSchema");
        cand.SkeletonRef = doc.Root->GetString("skeletonRef");
        cand.CompatibilitySignature = doc.Root->GetString("compatibilitySignature");
        cand.NormalizationMode = PoseSearchNormalizationModeFromString(
            doc.Root->GetString("normalizationMode", "BoundedZScore"));

        for (const auto& child : doc.Root->Children) {
            if (child->Type != "Channel") continue;
            PoseSearchChannelDef ch;
            const std::string kindStr = child->GetString("kind");
            if (!PoseSearchChannelKindFromString(kindStr, ch.Kind)) {
                if (outError) *outError = "Unknown PoseSearchSchema channel kind: " + kindStr;
                return false;
            }
            ch.TimeOffset = child->GetFloat("timeOffset", 0.0f);
            ch.BoneName = child->GetString("bone");
            ch.Weight = child->GetFloat("weight", 1.0f);
            ch.MinStdDev = child->GetFloat("minStdDev", 0.0f);
            ch.InteractionRole = PoseSearchInteractionRoleFromString(child->GetString("interactionRole", "None"));
            cand.Channels.push_back(std::move(ch));
        }

        std::vector<std::string> errors;
        if (!cand.Validate(&errors)) {
            if (outError) *outError = errors.empty() ? "Invalid PoseSearchSchema asset" : errors.front();
            return false;
        }
        outDef = std::move(cand);
        return true;
    }

    bool AnimationAssetCodec::SavePoseSearchSchema(const std::string& filepath,
                                                   const PoseSearchSchemaDefinition& def,
                                                   std::string* outError) {
        AssetDocument doc;
        if (!EncodePoseSearchSchema(def, doc)) {
            if (outError) *outError = "Failed to encode PoseSearchSchema";
            return false;
        }
        const std::string text = AssetDSL::SerializeDocument(doc);
        return FileSystem::WriteIdentifiedTextFile(PathFromUtf8(filepath), text, outError);
    }

    bool AnimationAssetCodec::LoadPoseSearchSchema(const std::string& filepath,
                                                   PoseSearchSchemaDefinition& outDef,
                                                   std::string* outError) {
        const std::string content = FileSystem::ReadTextFile(PathFromUtf8(filepath));
        if (content.empty() && !FileSystem::Exists(PathFromUtf8(filepath))) {
            if (outError) *outError = "PoseSearchSchema file not found: " + filepath;
            return false;
        }
        AssetDocument doc;
        if (!AssetDSL::ParseSource(content, doc, outError)) {
            return false;
        }
        return DecodePoseSearchSchema(doc, outDef, outError);
    }

    std::vector<AnimationDependencyEdge> AnimationAssetCodec::EnumerateAnimationDependencies(const PoseSearchSchemaDefinition& def) {
        std::vector<AnimationDependencyEdge> edges;
        if (!def.SkeletonRef.empty() && !def.SkeletonRef.starts_with("inline:") && !def.SkeletonRef.starts_with("procedural://")) {
            edges.push_back({ "skeletonRef", def.SkeletonRef, AnimationDependencyKind::Skeleton, true });
        }
        return edges;
    }

    bool AnimationAssetCodec::EncodeMirrorDataTable(const MirrorDataTableDefinition& def, AssetDocument& outDoc) {
        if (!def.Validate()) return false;
        outDoc.Kind = AssetKind::MirrorDataTable;
        auto root = std::make_shared<AssetBlock>();
        root->Type = "MirrorDataTable";
        root->SetUInt("version", def.SchemaVersion);
        root->SetString("id", def.Id);
        root->SetString("name", def.Name);
        if (!def.SkeletonRef.empty()) root->SetString("skeletonRef", def.SkeletonRef);
        if (!def.CompatibilitySignature.empty()) root->SetString("compatibilitySignature", def.CompatibilitySignature);
        root->SetString("axis", MirrorAxisToString(def.Axis));
        for (const auto& pair : def.BonePairs) {
            auto blk = std::make_shared<AssetBlock>();
            blk->Type = "Pair";
            blk->SetString("left", pair.LeftBone);
            blk->SetString("right", pair.RightBone);
            root->Children.push_back(std::move(blk));
        }
        outDoc.Root = root;
        return true;
    }

    bool AnimationAssetCodec::DecodeMirrorDataTable(const AssetDocument& doc,
                                                    MirrorDataTableDefinition& outDef,
                                                    std::string* outError) {
        if (!doc.Root || doc.Root->Type != "MirrorDataTable") {
            if (outError) *outError = "Document root is not of type MirrorDataTable";
            return false;
        }
        MirrorDataTableDefinition cand;
        cand.SchemaVersion = doc.Root->GetUInt("version", 1u);
        cand.Id = doc.Root->GetString("id");
        cand.Name = doc.Root->GetString("name", "MirrorDataTable");
        cand.SkeletonRef = doc.Root->GetString("skeletonRef");
        cand.CompatibilitySignature = doc.Root->GetString("compatibilitySignature");
        cand.Axis = MirrorAxisFromString(doc.Root->GetString("axis", "X"));
        for (const auto& child : doc.Root->Children) {
            if (child->Type == "Pair") {
                cand.BonePairs.push_back({ child->GetString("left"), child->GetString("right") });
            }
        }
        std::vector<std::string> errs;
        if (!cand.Validate(&errs)) {
            if (outError) *outError = errs.empty() ? "Invalid MirrorDataTable asset" : errs.front();
            return false;
        }
        outDef = std::move(cand);
        return true;
    }

    bool AnimationAssetCodec::SaveMirrorDataTable(const std::string& filepath,
                                                  const MirrorDataTableDefinition& def,
                                                  std::string* outError) {
        AssetDocument doc;
        if (!EncodeMirrorDataTable(def, doc)) {
            if (outError) *outError = "Failed to encode MirrorDataTable";
            return false;
        }
        return FileSystem::WriteIdentifiedTextFile(PathFromUtf8(filepath), AssetDSL::SerializeDocument(doc), outError);
    }

    bool AnimationAssetCodec::LoadMirrorDataTable(const std::string& filepath,
                                                  MirrorDataTableDefinition& outDef,
                                                  std::string* outError) {
        const std::string content = FileSystem::ReadTextFile(PathFromUtf8(filepath));
        if (content.empty() && !FileSystem::Exists(PathFromUtf8(filepath))) {
            if (outError) *outError = "MirrorDataTable file not found: " + filepath;
            return false;
        }
        AssetDocument doc;
        if (!AssetDSL::ParseSource(content, doc, outError)) {
            return false;
        }
        return DecodeMirrorDataTable(doc, outDef, outError);
    }

    std::vector<AnimationDependencyEdge> AnimationAssetCodec::EnumerateAnimationDependencies(const MirrorDataTableDefinition& def) {
        std::vector<AnimationDependencyEdge> edges;
        if (!def.SkeletonRef.empty() && !def.SkeletonRef.starts_with("inline:") && !def.SkeletonRef.starts_with("procedural://")) {
            edges.push_back({ "skeletonRef", def.SkeletonRef, AnimationDependencyKind::Skeleton, true });
        }
        return edges;
    }

    bool AnimationAssetCodec::EncodePoseSearchNormalizationSet(const PoseSearchNormalizationSetDefinition& def, AssetDocument& outDoc) {
        if (!def.Validate()) return false;
        outDoc.Kind = AssetKind::PoseSearchNormalizationSet;
        auto root = std::make_shared<AssetBlock>();
        root->Type = "PoseSearchNormalizationSet";
        root->SetUInt("version", def.SchemaVersion);
        root->SetString("id", def.Id);
        root->SetString("name", def.Name);
        if (!def.SkeletonRef.empty()) root->SetString("skeletonRef", def.SkeletonRef);
        if (!def.SchemaRef.empty()) root->SetString("schemaRef", def.SchemaRef);
        if (!def.CompatibilitySignature.empty()) root->SetString("compatibilitySignature", def.CompatibilitySignature);
        for (const auto& dbRef : def.DatabaseRefs) {
            auto blk = std::make_shared<AssetBlock>();
            blk->Type = "Database";
            blk->SetString("ref", dbRef);
            root->Children.push_back(std::move(blk));
        }
        outDoc.Root = root;
        return true;
    }

    bool AnimationAssetCodec::DecodePoseSearchNormalizationSet(const AssetDocument& doc,
                                                               PoseSearchNormalizationSetDefinition& outDef,
                                                               std::string* outError) {
        if (!doc.Root || doc.Root->Type != "PoseSearchNormalizationSet") {
            if (outError) *outError = "Document root is not of type PoseSearchNormalizationSet";
            return false;
        }
        PoseSearchNormalizationSetDefinition cand;
        cand.SchemaVersion = doc.Root->GetUInt("version", 1u);
        cand.Id = doc.Root->GetString("id");
        cand.Name = doc.Root->GetString("name", "PoseSearchNormalizationSet");
        cand.SkeletonRef = doc.Root->GetString("skeletonRef");
        cand.SchemaRef = doc.Root->GetString("schemaRef");
        cand.CompatibilitySignature = doc.Root->GetString("compatibilitySignature");
        for (const auto& child : doc.Root->Children) {
            if (child->Type == "Database") {
                cand.DatabaseRefs.push_back(child->GetString("ref"));
            }
        }
        std::vector<std::string> errs;
        if (!cand.Validate(&errs)) {
            if (outError) *outError = errs.empty() ? "Invalid PoseSearchNormalizationSet asset" : errs.front();
            return false;
        }
        outDef = std::move(cand);
        return true;
    }

    bool AnimationAssetCodec::SavePoseSearchNormalizationSet(const std::string& filepath,
                                                             const PoseSearchNormalizationSetDefinition& def,
                                                             std::string* outError) {
        AssetDocument doc;
        if (!EncodePoseSearchNormalizationSet(def, doc)) {
            if (outError) *outError = "Failed to encode PoseSearchNormalizationSet";
            return false;
        }
        return FileSystem::WriteIdentifiedTextFile(PathFromUtf8(filepath), AssetDSL::SerializeDocument(doc), outError);
    }

    bool AnimationAssetCodec::LoadPoseSearchNormalizationSet(const std::string& filepath,
                                                             PoseSearchNormalizationSetDefinition& outDef,
                                                             std::string* outError) {
        const std::string content = FileSystem::ReadTextFile(PathFromUtf8(filepath));
        if (content.empty() && !FileSystem::Exists(PathFromUtf8(filepath))) {
            if (outError) *outError = "PoseSearchNormalizationSet file not found: " + filepath;
            return false;
        }
        AssetDocument doc;
        if (!AssetDSL::ParseSource(content, doc, outError)) {
            return false;
        }
        return DecodePoseSearchNormalizationSet(doc, outDef, outError);
    }

    std::vector<AnimationDependencyEdge> AnimationAssetCodec::EnumerateAnimationDependencies(const PoseSearchNormalizationSetDefinition& def) {
        std::vector<AnimationDependencyEdge> edges;
        auto isExt = [](const std::string& r) {
            return !r.empty() && !r.starts_with("inline:") && !r.starts_with("procedural://");
        };
        if (isExt(def.SkeletonRef)) {
            edges.push_back({ "skeletonRef", def.SkeletonRef, AnimationDependencyKind::Skeleton, true });
        }
        if (isExt(def.SchemaRef)) {
            edges.push_back({ "schemaRef", def.SchemaRef, AnimationDependencyKind::PoseSearchSchema, true });
        }
        std::unordered_set<std::string> seen;
        for (size_t i = 0; i < def.DatabaseRefs.size(); ++i) {
            if (isExt(def.DatabaseRefs[i]) && seen.insert(def.DatabaseRefs[i]).second) {
                edges.push_back({ "databases[" + std::to_string(i) + "].ref",
                                  def.DatabaseRefs[i], AnimationDependencyKind::PoseSearchDatabase, true });
            }
        }
        return edges;
    }

    bool AnimationAssetCodec::EncodePoseSearchInteractionDatabase(const PoseSearchInteractionDatabaseDefinition& def, AssetDocument& outDoc) {
        if (!def.Validate()) return false;
        outDoc.Kind = AssetKind::PoseSearchInteractionDatabase;
        auto root = std::make_shared<AssetBlock>();
        root->Type = "PoseSearchInteractionDatabase";
        root->SetUInt("version", def.SchemaVersion);
        root->SetString("id", def.Id);
        root->SetString("name", def.Name);
        if (!def.SkeletonARef.empty()) root->SetString("skeletonARef", def.SkeletonARef);
        if (!def.SkeletonBRef.empty()) root->SetString("skeletonBRef", def.SkeletonBRef);
        if (!def.SchemaRef.empty()) root->SetString("schemaRef", def.SchemaRef);
        if (!def.CompatibilitySignatureA.empty()) root->SetString("compatibilitySignatureA", def.CompatibilitySignatureA);
        if (!def.CompatibilitySignatureB.empty()) root->SetString("compatibilitySignatureB", def.CompatibilitySignatureB);
        for (const auto& pair : def.Pairs) {
            auto blk = std::make_shared<AssetBlock>();
            blk->Type = "Pair";
            if (!pair.PairId.empty()) blk->SetString("id", pair.PairId);
            blk->SetString("actorAClipRef", pair.ActorAClipRef);
            blk->SetString("actorBClipRef", pair.ActorBClipRef);
            if (std::abs(pair.CostBias) > 1e-6f) blk->SetFloat("costBias", pair.CostBias);
            blk->SetFloat("sampleRate", pair.SampleRate);
            blk->SetFloat("offsetX", pair.InitialActorBOffsetLocal.x);
            blk->SetFloat("offsetY", pair.InitialActorBOffsetLocal.y);
            blk->SetFloat("offsetZ", pair.InitialActorBOffsetLocal.z);
            blk->SetFloat("yawOffsetRad", pair.InitialActorBYawOffsetRad);
            root->Children.push_back(std::move(blk));
        }
        outDoc.Root = root;
        return true;
    }

    bool AnimationAssetCodec::DecodePoseSearchInteractionDatabase(const AssetDocument& doc,
                                                                  PoseSearchInteractionDatabaseDefinition& outDef,
                                                                  std::string* outError) {
        if (!doc.Root || doc.Root->Type != "PoseSearchInteractionDatabase") {
            if (outError) *outError = "Document root is not of type PoseSearchInteractionDatabase";
            return false;
        }
        PoseSearchInteractionDatabaseDefinition cand;
        cand.SchemaVersion = doc.Root->GetUInt("version", 1u);
        cand.Id = doc.Root->GetString("id");
        cand.Name = doc.Root->GetString("name", "PoseSearchInteractionDatabase");
        cand.SkeletonARef = doc.Root->GetString("skeletonARef");
        cand.SkeletonBRef = doc.Root->GetString("skeletonBRef");
        cand.SchemaRef = doc.Root->GetString("schemaRef");
        cand.CompatibilitySignatureA = doc.Root->GetString("compatibilitySignatureA");
        cand.CompatibilitySignatureB = doc.Root->GetString("compatibilitySignatureB");
        for (const auto& child : doc.Root->Children) {
            if (child->Type != "Pair") continue;
            PoseSearchInteractionPairDef p;
            p.PairId = child->GetString("id");
            p.ActorAClipRef = child->GetString("actorAClipRef");
            p.ActorBClipRef = child->GetString("actorBClipRef");
            p.CostBias = child->GetFloat("costBias", 0.0f);
            p.SampleRate = child->GetFloat("sampleRate", 30.0f);
            p.InitialActorBOffsetLocal.x = child->GetFloat("offsetX", 0.0f);
            p.InitialActorBOffsetLocal.y = child->GetFloat("offsetY", 0.0f);
            p.InitialActorBOffsetLocal.z = child->GetFloat("offsetZ", 1.5f);
            p.InitialActorBYawOffsetRad = child->GetFloat("yawOffsetRad", 3.14159265f);
            cand.Pairs.push_back(std::move(p));
        }
        std::vector<std::string> errs;
        if (!cand.Validate(&errs)) {
            if (outError) *outError = errs.empty() ? "Invalid PoseSearchInteractionDatabase asset" : errs.front();
            return false;
        }
        outDef = std::move(cand);
        return true;
    }

    bool AnimationAssetCodec::SavePoseSearchInteractionDatabase(const std::string& filepath,
                                                                const PoseSearchInteractionDatabaseDefinition& def,
                                                                std::string* outError) {
        AssetDocument doc;
        if (!EncodePoseSearchInteractionDatabase(def, doc)) {
            if (outError) *outError = "Failed to encode PoseSearchInteractionDatabase";
            return false;
        }
        return FileSystem::WriteIdentifiedTextFile(PathFromUtf8(filepath), AssetDSL::SerializeDocument(doc), outError);
    }

    bool AnimationAssetCodec::LoadPoseSearchInteractionDatabase(const std::string& filepath,
                                                                PoseSearchInteractionDatabaseDefinition& outDef,
                                                                std::string* outError) {
        const std::string content = FileSystem::ReadTextFile(PathFromUtf8(filepath));
        if (content.empty() && !FileSystem::Exists(PathFromUtf8(filepath))) {
            if (outError) *outError = "PoseSearchInteractionDatabase file not found: " + filepath;
            return false;
        }
        AssetDocument doc;
        if (!AssetDSL::ParseSource(content, doc, outError)) {
            return false;
        }
        return DecodePoseSearchInteractionDatabase(doc, outDef, outError);
    }

    std::vector<AnimationDependencyEdge> AnimationAssetCodec::EnumerateAnimationDependencies(const PoseSearchInteractionDatabaseDefinition& def) {
        std::vector<AnimationDependencyEdge> edges;
        auto isExt = [](const std::string& r) {
            return !r.empty() && !r.starts_with("inline:") && !r.starts_with("procedural://");
        };
        if (isExt(def.SkeletonARef)) {
            edges.push_back({ "skeletonARef", def.SkeletonARef, AnimationDependencyKind::Skeleton, true });
        }
        if (isExt(def.SkeletonBRef)) {
            edges.push_back({ "skeletonBRef", def.SkeletonBRef, AnimationDependencyKind::Skeleton, true });
        }
        if (isExt(def.SchemaRef)) {
            edges.push_back({ "schemaRef", def.SchemaRef, AnimationDependencyKind::PoseSearchSchema, true });
        }
        std::unordered_set<std::string> seen;
        for (size_t i = 0; i < def.Pairs.size(); ++i) {
            const auto& p = def.Pairs[i];
            if (isExt(p.ActorAClipRef) && seen.insert(p.ActorAClipRef).second) {
                edges.push_back({ "pairs[" + std::to_string(i) + "].actorAClipRef",
                                  p.ActorAClipRef, AnimationDependencyKind::AnimationClip, true });
            }
            if (isExt(p.ActorBClipRef) && seen.insert(p.ActorBClipRef).second) {
                edges.push_back({ "pairs[" + std::to_string(i) + "].actorBClipRef",
                                  p.ActorBClipRef, AnimationDependencyKind::AnimationClip, true });
            }
        }
        return edges;
    }

} // namespace Kite
