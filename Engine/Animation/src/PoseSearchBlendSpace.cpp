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

#include <Kite/PoseSearchDatabase.hpp>
#include <Kite/AnimationPose.hpp>
#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>

namespace Kite {
namespace {

    glm::vec2 RotateXZIntoCharFrame(const glm::vec2& worldVecXZ, const glm::vec2& frameFwdXZ) noexcept {
        const glm::vec2 right(frameFwdXZ.y, -frameFwdXZ.x);
        return glm::vec2(glm::dot(worldVecXZ, right), glm::dot(worldVecXZ, frameFwdXZ));
    }

    glm::vec3 RotateVec3ByCharFrameYaw(const glm::vec3& worldVec, const glm::vec2& frameFwdXZ) noexcept {
        const glm::vec2 rotatedXZ = RotateXZIntoCharFrame(glm::vec2(worldVec.x, worldVec.z), frameFwdXZ);
        return glm::vec3(rotatedXZ.x, worldVec.y, rotatedXZ.y);
    }

    glm::mat3 OrthonormalizeUpper3x3BS(const glm::mat4& m) noexcept {
        glm::vec3 c0(m[0]), c1(m[1]), c2(m[2]);
        const float l0 = glm::length(c0), l1 = glm::length(c1), l2 = glm::length(c2);
        c0 = (l0 > 1e-6f) ? (c0 / l0) : glm::vec3(1.0f, 0.0f, 0.0f);
        c1 = (l1 > 1e-6f) ? (c1 / l1) : glm::vec3(0.0f, 1.0f, 0.0f);
        c2 = (l2 > 1e-6f) ? (c2 / l2) : glm::vec3(0.0f, 0.0f, 1.0f);
        return glm::mat3(c0, c1, c2);
    }

    glm::vec2 ForwardXZRelativeToBindBS(const glm::mat4& curMat, const glm::mat4& bindMat) noexcept {
        const glm::mat3 rCur = OrthonormalizeUpper3x3BS(curMat);
        const glm::mat3 rBind = OrthonormalizeUpper3x3BS(bindMat);
        const glm::mat3 rDelta = rCur * glm::transpose(rBind);
        const glm::vec3 fwd = rDelta * glm::vec3(0.0f, 0.0f, 1.0f);
        glm::vec2 h(fwd.x, fwd.z);
        const float lenSq = glm::dot(h, h);
        if (lenSq < 1e-8f) return glm::vec2(0.0f, 1.0f);
        return h / std::sqrt(lenSq);
    }

    int FindBoneFallbackBS(const Skeleton& rig, const std::string& name) {
        if (!name.empty()) {
            const int idx = rig.FindBoneIndex(name);
            if (idx >= 0) return idx;
        }
        if (name == "Hips" || name == "pelvis" || name == "Pelvis") {
            for (const char* n : { "pelvis", "Hips", "Pelvis", "hips" }) {
                if (const int idx = rig.FindBoneIndex(n); idx >= 0) return idx;
            }
        }
        if (name == "LeftFoot" || name == "foot_l") {
            for (const char* n : { "foot_l", "LeftFoot", "Foot_L", "L_Foot" }) {
                if (const int idx = rig.FindBoneIndex(n); idx >= 0) return idx;
            }
        }
        if (name == "RightFoot" || name == "foot_r") {
            for (const char* n : { "foot_r", "RightFoot", "Foot_R", "R_Foot" }) {
                if (const int idx = rig.FindBoneIndex(n); idx >= 0) return idx;
            }
        }
        return -1;
    }

} // namespace

    bool PoseSearchDatabase::EvaluateBlendSpacePose(uint32_t bsIndex,
                                                    float paramX,
                                                    float paramY,
                                                    float timeSeconds,
                                                    bool loop,
                                                    const Skeleton& rig,
                                                    AnimationPose& outPose) const noexcept {
        if (bsIndex >= m_BlendSpaces.size()) {
            return false;
        }
        const auto& rt = m_BlendSpaces[bsIndex];
        const size_t boneCount = rig.GetBoneCount();
        if (boneCount == 0u || rt.BindPose.size() != boneCount) {
            return false;
        }
        if (outPose.Transforms.size() != boneCount) {
            return false; // Zero-alloc: caller must pre-size outPose.
        }
        std::vector<const std::vector<int>*> maps(rt.PointBoneChannelMaps.size());
        for (size_t i = 0; i < rt.PointBoneChannelMaps.size(); ++i) {
            maps[i] = &rt.PointBoneChannelMaps[i];
        }

        if (!rt.Is2D && rt.Space1D) {
            if (rt.ScratchPoses.size() < 2u) return false;
            rt.Space1D->SamplePoseScratch(
                paramX, timeSeconds, false, rig, maps, rt.BindPose,
                rt.ScratchPoses[0], rt.ScratchPoses[1], outPose, loop);
            outPose.BindSkeleton(rig);
            return true;
        }
        if (rt.Is2D && rt.Space2D) {
            if (rt.ScratchPoses.size() < BlendSpace2D::MaxActiveSamples) return false;
            rt.Space2D->SamplePoseScratch(
                glm::vec2(paramX, paramY), timeSeconds, false, rig, maps, rt.BindPose,
                rt.ScratchPoses.data(), rt.ScratchPoses.size(), outPose, loop);
            outPose.BindSkeleton(rig);
            return true;
        }
        return false;
    }

    bool PoseSearchDatabase::BuildFromClipsAndBlendSpacesWithSchema(
        const PoseSearchDatabaseDefinition& def,
        const PoseSearchSchemaDefinition& schema,
        const Skeleton& rig,
        const std::vector<std::shared_ptr<const AnimationClip>>& clips,
        const std::vector<std::vector<std::shared_ptr<const AnimationClip>>>& blendSpacePointClips,
        std::shared_ptr<PoseSearchDatabase>& outDb,
        std::string* outError,
        const MirrorDataTable* mirrorTable) {
        if (outError) outError->clear();
        auto fail = [&](const std::string& msg) {
            if (outError) *outError = msg;
            return false;
        };

        if (def.BlendSpaces.empty()) {
            const bool ok = BuildFromClipsWithSchema(def, schema, rig, clips, outDb, outError, mirrorTable);
            if (ok && outDb && def.IndexMode == PoseSearchIndexMode::PCA_PQ) {
                if (!outDb->BuildPCAPQIndex(outError)) return false;
            }
            return ok;
        }

        if (blendSpacePointClips.size() != def.BlendSpaces.size()) {
            return fail("blendSpacePointClips size must match def.BlendSpaces size");
        }
        std::vector<std::string> schemaErrs;
        if (!schema.Validate(&schemaErrs)) {
            return fail(schemaErrs.empty() ? "Invalid PoseSearchSchema" : schemaErrs.front());
        }
        if (!rig.IsValid() || rig.GetBoneCount() == 0u) {
            return fail("Valid skeleton required for PoseSearchDatabase with BlendSpaces");
        }

        const size_t boneCount = rig.GetBoneCount();
        std::vector<size_t> evalOrder;
        if (!rig.BuildEvaluationOrder(evalOrder)) {
            return fail("Failed building evaluation order");
        }
        std::vector<BoneTransform> bindPose(boneCount);
        for (size_t i = 0; i < boneCount; ++i) {
            if (!rig.GetBones()[i].GetBindTransform(bindPose[i])) {
                bindPose[i] = BoneTransform::FromMatrix(rig.GetBones()[i].LocalTransform);
            }
        }

        // Compile BlendSpace runtime objects first.
        std::vector<PoseSearchBlendSpaceRuntime> bsRuntimes;
        bsRuntimes.reserve(def.BlendSpaces.size());
        for (size_t bi = 0; bi < def.BlendSpaces.size(); ++bi) {
            const auto& bsDef = def.BlendSpaces[bi];
            const auto& ptClips = blendSpacePointClips[bi];
            if (bsDef.Points.empty() || ptClips.size() != bsDef.Points.size()) {
                return fail("BlendSpace '" + bsDef.Name + "' point/clip mismatch");
            }
            PoseSearchBlendSpaceRuntime rt;
            rt.Name = bsDef.Name;
            rt.Is2D = bsDef.Is2D;
            rt.BindPose = bindPose;
            rt.ScratchPoses.resize(BlendSpace2D::MaxActiveSamples);
            for (auto& sp : rt.ScratchPoses) sp.Transforms.resize(boneCount);

            float durSum = 0.0f;
            if (!bsDef.Is2D) {
                auto bs1 = std::make_shared<BlendSpace1D>(bsDef.Name);
                std::vector<size_t> order(bsDef.Points.size());
                std::iota(order.begin(), order.end(), 0u);
                std::sort(order.begin(), order.end(), [&](size_t a, size_t b) {
                    return bsDef.Points[a].X < bsDef.Points[b].X;
                });
                for (size_t idx : order) {
                    if (!ptClips[idx]) return fail("Null clip in BlendSpace1D '" + bsDef.Name + "'");
                    bs1->AddPoint(bsDef.Points[idx].X, std::const_pointer_cast<AnimationClip>(ptClips[idx]));
                    std::vector<int> chMap;
                    ptClips[idx]->BuildBoneChannelMap(rig, chMap);
                    rt.PointBoneChannelMaps.push_back(std::move(chMap));
                    durSum += std::max(0.1f, ptClips[idx]->GetDuration());
                }
                rt.Space1D = std::move(bs1);
            } else {
                auto bs2 = std::make_shared<BlendSpace2D>(bsDef.Name);
                for (size_t idx = 0; idx < bsDef.Points.size(); ++idx) {
                    if (!ptClips[idx]) return fail("Null clip in BlendSpace2D '" + bsDef.Name + "'");
                    std::string b2Err;
                    if (!bs2->AddPoint(glm::vec2(bsDef.Points[idx].X, bsDef.Points[idx].Y), ptClips[idx],
                                       bsDef.Name + "_p" + std::to_string(idx), &b2Err)) {
                        return fail("BlendSpace2D '" + bsDef.Name + "': " + b2Err);
                    }
                    std::vector<int> chMap;
                    ptClips[idx]->BuildBoneChannelMap(rig, chMap);
                    rt.PointBoneChannelMaps.push_back(std::move(chMap));
                    durSum += std::max(0.1f, ptClips[idx]->GetDuration());
                }
                rt.Space2D = std::move(bs2);
            }
            rt.NominalDuration = durSum / static_cast<float>(bsDef.Points.size());
            bsRuntimes.push_back(std::move(rt));
        }

        // Start from clip-based DB if clips exist, otherwise initialize fresh DB with schema.
        std::shared_ptr<PoseSearchDatabase> db;
        if (!clips.empty()) {
            PoseSearchDatabaseDefinition clipsOnly = def;
            clipsOnly.BlendSpaces.clear();
            clipsOnly.IndexMode = PoseSearchIndexMode::KDTree;
            if (!BuildFromClipsWithSchema(clipsOnly, schema, rig, clips, db, outError, mirrorTable)) {
                return false;
            }
        } else {
            db = std::make_shared<PoseSearchDatabase>();
            db->m_Name = def.Name;
            db->m_CompatibilitySignature = SkeletonDefinition::ComputeSignature(rig.GetBones());
            db->m_NormalizationSetRef = def.NormalizationSetRef;
            db->m_MirrorDataTableRef = def.MirrorDataTableRef;
            db->m_Schema = schema;
            db->m_FeatureDim = schema.ComputeTotalFeatureDim();
            db->m_SampleRate = def.SampleRate;
            db->m_TrajectoryWeight = def.TrajectoryWeight;
            db->m_PoseWeight = def.PoseWeight;
            db->m_VelocityWeight = def.VelocityWeight;
            db->m_ContinuingPoseBias = def.ContinuingPoseBias;
            db->m_InertializeDuration = def.InertializeDuration;
            db->m_FeatureMeans.fill(0.0f);
            db->m_FeatureInvStdWeight.fill(1.0f);
            db->RebuildDimCostBuckets();
        }

        const uint32_t dim = db->m_FeatureDim;
        const size_t existingEntries = db->m_Entries.size();

        // Append sampled BlendSpace grid entries in raw feature space, then normalize & rebuild KD-tree.
        struct BSFeatureSample {
            PoseSearchEntry Entry;
            std::array<float, kMaxPoseSearchFeatureDim> Raw{};
        };
        std::vector<BSFeatureSample> newSamples;
        const float sampleStep = 1.0f / std::max(5.0f, def.SampleRate);
        int rootIdx = (rig.GetRootBoneIndex() >= 0) ? rig.GetRootBoneIndex() : 0;
        if (rootIdx >= 0 && static_cast<size_t>(rootIdx) < boneCount &&
            rig.GetBones()[static_cast<size_t>(rootIdx)].Name == "FBX_Node_0") {
            const int fbxRoot = rig.FindBoneIndex("root");
            if (fbxRoot >= 0) rootIdx = fbxRoot;
        }

        AnimationPose bindPoseObj(boneCount);
        bindPoseObj.Transforms = bindPose;
        std::vector<glm::mat4> bindGlobals(boneCount, glm::mat4(1.0f));
        bindPoseObj.ComputeGlobalMatricesWithOrder(rig, evalOrder, bindGlobals);
        const glm::mat4& rootBindMat = bindGlobals[static_cast<size_t>(rootIdx)];

        AnimationPose poseA(boneCount), posePrev(boneCount), poseNext(boneCount), poseT(boneCount);
        std::vector<glm::mat4> globA(boneCount), globPrev(boneCount), globNext(boneCount), globT(boneCount);

        for (size_t bi = 0; bi < def.BlendSpaces.size(); ++bi) {
            const auto& bsDef = def.BlendSpaces[bi];
            const auto& rt = bsRuntimes[bi];
            const uint32_t gx = std::max(1u, bsDef.GridSamplesX);
            const uint32_t gy = bsDef.Is2D ? std::max(1u, bsDef.GridSamplesY) : 1u;

            // Temporarily attach runtime into db to reuse EvaluateBlendSpacePose.
            db->m_BlendSpaces.push_back(rt);
            const uint32_t bsSlot = static_cast<uint32_t>(db->m_BlendSpaces.size() - 1u);

            for (uint32_t iy = 0; iy < gy; ++iy) {
                const float ty = (gy > 1u) ? (static_cast<float>(iy) / static_cast<float>(gy - 1u)) : 0.0f;
                const float py = bsDef.Is2D ? std::lerp(bsDef.MinY, bsDef.MaxY, ty) : 0.0f;
                for (uint32_t ix = 0; ix < gx; ++ix) {
                    const float tx = (gx > 1u) ? (static_cast<float>(ix) / static_cast<float>(gx - 1u)) : 0.0f;
                    const float px = std::lerp(bsDef.MinX, bsDef.MaxX, tx);

                    const float dur = std::max(0.1f, rt.NominalDuration);
                    const uint32_t sampleCount = std::max(1u, static_cast<uint32_t>(std::floor(dur / sampleStep)));

                    for (uint32_t s = 0; s < sampleCount; ++s) {
                        const float t = std::min(dur, static_cast<float>(s) * sampleStep);
                        const float dtVel = 1.0f / 30.0f;
                        const float tPrev = std::fmod(t - dtVel + dur, dur);
                        const float tNext = std::fmod(t + dtVel, dur);

                        db->EvaluateBlendSpacePose(bsSlot, px, py, t, true, rig, poseA);
                        db->EvaluateBlendSpacePose(bsSlot, px, py, tPrev, true, rig, posePrev);
                        db->EvaluateBlendSpacePose(bsSlot, px, py, tNext, true, rig, poseNext);
                        poseA.ComputeGlobalMatricesWithOrder(rig, evalOrder, globA);
                        posePrev.ComputeGlobalMatricesWithOrder(rig, evalOrder, globPrev);
                        poseNext.ComputeGlobalMatricesWithOrder(rig, evalOrder, globNext);

                        const glm::mat4& rootMat = globA[static_cast<size_t>(rootIdx)];
                        const glm::vec3 basePos = glm::vec3(rootMat[3]);
                        const glm::vec2 baseFwd = ForwardXZRelativeToBindBS(rootMat, rootBindMat);
                        const float denom = std::max(1e-4f, 2.0f * dtVel);

                        BSFeatureSample item;
                        item.Entry.ClipIndex = bsSlot;
                        item.Entry.Flags = kPoseEntryFlagLooping | kPoseEntryFlagBlendSpace |
                                           (bsDef.Is2D ? kPoseEntryFlagBlendSpace2D : 0u);
                        item.Entry.SampleTime = t;
                        item.Entry.ClipDuration = dur;
                        item.Entry.CostBias = bsDef.CostBias;
                        item.Entry.ParamX = px;
                        item.Entry.ParamY = py;

                        uint32_t cursor = 0u;
                        for (const auto& ch : schema.Channels) {
                            if (ch.Kind == PoseSearchChannelKind::TrajectoryPosition) {
                                const float targetT = t + ch.TimeOffset;
                                db->EvaluateBlendSpacePose(bsSlot, px, py, targetT, true, rig, poseT);
                                poseT.ComputeGlobalMatricesWithOrder(rig, evalOrder, globT);
                                const glm::vec3 rel = glm::vec3(globT[static_cast<size_t>(rootIdx)][3]) - basePos;
                                const glm::vec2 loc = RotateXZIntoCharFrame(glm::vec2(rel.x, rel.z), baseFwd);
                                item.Raw[cursor++] = loc.x;
                                item.Raw[cursor++] = loc.y;
                            } else if (ch.Kind == PoseSearchChannelKind::TrajectoryFacing) {
                                const float targetT = t + ch.TimeOffset;
                                db->EvaluateBlendSpacePose(bsSlot, px, py, targetT, true, rig, poseT);
                                poseT.ComputeGlobalMatricesWithOrder(rig, evalOrder, globT);
                                const glm::vec2 futFwd = ForwardXZRelativeToBindBS(globT[static_cast<size_t>(rootIdx)], rootBindMat);
                                const glm::vec2 localFwd = RotateXZIntoCharFrame(futFwd, baseFwd);
                                item.Raw[cursor++] = localFwd.x;
                                item.Raw[cursor++] = localFwd.y;
                            } else if (ch.Kind == PoseSearchChannelKind::TrajectoryVelocity) {
                                constexpr float kVelDt = 1.0f / 30.0f;
                                db->EvaluateBlendSpacePose(bsSlot, px, py, t + ch.TimeOffset - kVelDt, true, rig, poseT);
                                poseT.ComputeGlobalMatricesWithOrder(rig, evalOrder, globT);
                                const glm::vec3 p0 = glm::vec3(globT[static_cast<size_t>(rootIdx)][3]);
                                db->EvaluateBlendSpacePose(bsSlot, px, py, t + ch.TimeOffset + kVelDt, true, rig, poseT);
                                poseT.ComputeGlobalMatricesWithOrder(rig, evalOrder, globT);
                                const glm::vec3 p1 = glm::vec3(globT[static_cast<size_t>(rootIdx)][3]);
                                const glm::vec2 velWorldXZ((p1.x - p0.x) / (2.0f * kVelDt), (p1.z - p0.z) / (2.0f * kVelDt));
                                const glm::vec2 localVel = RotateXZIntoCharFrame(velWorldXZ, baseFwd);
                                item.Raw[cursor++] = localVel.x;
                                item.Raw[cursor++] = localVel.y;
                            } else if (ch.Kind == PoseSearchChannelKind::BonePosition) {
                                const int bIdx = FindBoneFallbackBS(rig, ch.BoneName);
                                const glm::vec3 bpWorld = (bIdx >= 0) ? (glm::vec3(globA[static_cast<size_t>(bIdx)][3]) - basePos) : glm::vec3(0.0f);
                                const glm::vec3 bp = RotateVec3ByCharFrameYaw(bpWorld, baseFwd);
                                item.Raw[cursor++] = bp.x;
                                item.Raw[cursor++] = bp.y;
                                item.Raw[cursor++] = bp.z;
                            } else if (ch.Kind == PoseSearchChannelKind::BoneVelocity) {
                                const int bIdx = FindBoneFallbackBS(rig, ch.BoneName);
                                const glm::vec3 bvWorld = (bIdx >= 0)
                                    ? (glm::vec3(globNext[static_cast<size_t>(bIdx)][3]) - glm::vec3(globPrev[static_cast<size_t>(bIdx)][3])) / denom
                                    : glm::vec3(0.0f);
                                const glm::vec3 bv = RotateVec3ByCharFrameYaw(bvWorld, baseFwd);
                                item.Raw[cursor++] = bv.x;
                                item.Raw[cursor++] = bv.y;
                                item.Raw[cursor++] = bv.z;
                            } else if (ch.Kind == PoseSearchChannelKind::BoneHeading) {
                                glm::vec2 h(0.0f, 1.0f);
                                const int bIdx = FindBoneFallbackBS(rig, ch.BoneName);
                                if (bIdx >= 0 && static_cast<size_t>(bIdx) < globA.size()) {
                                    const glm::vec2 worldH = ForwardXZRelativeToBindBS(globA[static_cast<size_t>(bIdx)], bindGlobals[static_cast<size_t>(bIdx)]);
                                    h = RotateXZIntoCharFrame(worldH, baseFwd);
                                }
                                item.Raw[cursor++] = h.x;
                                item.Raw[cursor++] = h.y;
                            } else if (ch.Kind == PoseSearchChannelKind::Phase) {
                                item.Raw[cursor++] = (dur > 1e-4f) ? (t / dur) : 0.0f;
                            } else if (ch.Kind == PoseSearchChannelKind::RelativeActorPosition) {
                                item.Raw[cursor++] = 0.0f; item.Raw[cursor++] = 0.0f; item.Raw[cursor++] = 0.0f;
                            } else if (ch.Kind == PoseSearchChannelKind::RelativeActorHeading) {
                                item.Raw[cursor++] = 0.0f; item.Raw[cursor++] = 1.0f;
                            }
                        }
                        newSamples.push_back(item);
                    }
                }
            }
        }

        // Normalize appended entries into the database feature matrix (preserving existing clip features).
        if (!newSamples.empty()) {
            const size_t totalEntries = existingEntries + newSamples.size();
            db->m_NormalizedFeatures.resize(totalEntries * dim, 0.0f);
            db->m_Entries.reserve(totalEntries);

            if (existingEntries == 0u) {
                std::array<double, kMaxPoseSearchFeatureDim> sum{};
                std::array<double, kMaxPoseSearchFeatureDim> sumSq{};
                for (const auto& ns : newSamples) {
                    for (uint32_t d = 0; d < dim; ++d) {
                        sum[d] += ns.Raw[d];
                        sumSq[d] += static_cast<double>(ns.Raw[d]) * ns.Raw[d];
                    }
                }
                const double invN = 1.0 / static_cast<double>(newSamples.size());
                uint32_t cursor = 0u;
                for (const auto& ch : schema.Channels) {
                    const uint32_t dc = ch.GetDimCount();
                    const float minSd = ch.GetEffectiveMinStdDev();
                    for (uint32_t k = 0; k < dc; ++k) {
                        const uint32_t d = cursor + k;
                        if (schema.NormalizationMode == PoseSearchNormalizationMode::PhysicalUnits) {
                            db->m_FeatureMeans[d] = 0.0f;
                            db->m_FeatureInvStdWeight[d] = ch.Weight;
                        } else {
                            const double mean = sum[d] * invN;
                            const double var = std::max(0.0, sumSq[d] * invN - mean * mean);
                            const float sd = std::max(minSd, static_cast<float>(std::sqrt(var)));
                            db->m_FeatureMeans[d] = static_cast<float>(mean);
                            db->m_FeatureInvStdWeight[d] = ch.Weight / sd;
                        }
                    }
                    cursor += dc;
                }
            }

            for (size_t i = 0; i < newSamples.size(); ++i) {
                db->m_Entries.push_back(newSamples[i].Entry);
                float* dst = db->m_NormalizedFeatures.data() + (existingEntries + i) * dim;
                for (uint32_t d = 0; d < dim; ++d) {
                    dst[d] = (newSamples[i].Raw[d] - db->m_FeatureMeans[d]) * db->m_FeatureInvStdWeight[d];
                }
            }

            db->m_KDNodes.clear();
            if (!db->m_Entries.empty()) {
                db->m_KDNodes.emplace_back();
                db->BuildKDTreeRecursive(0, 0u, static_cast<uint32_t>(db->m_Entries.size()));
            }
            db->UpdateTelemetryAccounting();
        }

        if (def.IndexMode == PoseSearchIndexMode::PCA_PQ) {
            if (!db->BuildPCAPQIndex(outError)) return false;
        }
        outDb = std::move(db);
        return true;
    }

} // namespace Kite
