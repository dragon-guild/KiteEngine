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

#include <Kite/AssetLinter.hpp>
#include <Kite/AnimationAssetCodec.hpp>
#include <Kite/AnimationResources.hpp>
#include <Kite/AssetDSL.hpp>
#include <Kite/ChooserTable.hpp>
#include <Kite/MirrorDataTable.hpp>
#include <Kite/Path.hpp>
#include <Kite/PoseSearchDatabase.hpp>
#include <Kite/PoseSearchInteraction.hpp>
#include <Kite/PoseSearchNormalizationSet.hpp>
#include <Kite/PoseSearchSchema.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <functional>
#include <unordered_map>
#include <unordered_set>

namespace Kite::Detail {
namespace {

    std::string LowerAsciiMM(std::string_view sv) {
        std::string out(sv);
        std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c) {
            return static_cast<char>(std::tolower(c));
        });
        return out;
    }

    std::string NormKeyMM(std::string_view raw) {
        std::string s(raw);
        std::replace(s.begin(), s.end(), '\\', '/');
        while (s.starts_with("./")) s.erase(0, 2);
        return LowerAsciiMM(s);
    }

    const CookSnapshotFile* ResolveSnapshotFileMM(const CookSnapshot& snapshot,
                                                  const std::string& rawRef,
                                                  const std::filesystem::path& ownerDirRel) {
        if (rawRef.empty()) return nullptr;
        const std::string directKey = NormKeyMM(rawRef);
        if (auto it = snapshot.FileIndexByKey.find(directKey); it != snapshot.FileIndexByKey.end()) {
            return &snapshot.Files[it->second];
        }
        const std::string relStr = PathToUtf8((ownerDirRel / PathFromUtf8(rawRef)).lexically_normal());
        if (auto it = snapshot.FileIndexByKey.find(NormKeyMM(relStr)); it != snapshot.FileIndexByKey.end()) {
            return &snapshot.Files[it->second];
        }
        return nullptr;
    }

    void EmitDiag(std::vector<CookGraphDiagnostic>& out,
                  CookGraphDiagnosticSeverity sev,
                  const char* code,
                  const std::string& relPath,
                  const std::string& field,
                  const std::string& target,
                  const std::string& msg) {
        out.push_back(CookGraphDiagnostic{ sev, code, relPath, field, target, msg, { relPath } });
    }

} // namespace

    void LintMotionMatchingAndChooserAssets(const CookSnapshot& snapshot,
                                            std::vector<CookGraphDiagnostic>& outDiagnostics) {
        std::unordered_map<std::string, std::shared_ptr<const Skeleton>> skelCache;
        auto loadSkel = [&](const CookSnapshotFile* f) -> std::shared_ptr<const Skeleton> {
            if (!f) return nullptr;
            const std::string key = NormKeyMM(f->RelativePath);
            if (auto it = skelCache.find(key); it != skelCache.end()) return it->second;
            SkeletonDefinition def;
            std::shared_ptr<const Skeleton> rig;
            if (AnimationAssetCodec::LoadSkeleton(PathToUtf8(f->AbsolutePath), def)) {
                rig = BuildAnimationSkeleton(def);
            }
            skelCache[key] = rig;
            return rig;
        };

        std::unordered_map<std::string, std::vector<std::string>> chooserEdges;

        for (const auto& file : snapshot.Files) {
            const std::string extLower = LowerAsciiMM(PathToUtf8(PathFromUtf8(file.RelativePath).extension()));
            if (extLower != ".kiteasset") continue;
            const std::filesystem::path dirRel = PathFromUtf8(file.RelativePath).parent_path();
            const AssetKind kind = AssetDSL::PeekAssetKindFromFile(file.AbsolutePath);

            // A015: PoseSearchSchema
            if (kind == AssetKind::PoseSearchSchema) {
                PoseSearchSchemaDefinition def;
                std::string err;
                if (!AnimationAssetCodec::LoadPoseSearchSchema(PathToUtf8(file.AbsolutePath), def, &err)) {
                    EmitDiag(outDiagnostics, CookGraphDiagnosticSeverity::Error, "A015",
                             file.RelativePath, "PoseSearchSchema", file.RelativePath,
                             err.empty() ? "Invalid PoseSearchSchema asset" : err);
                    continue;
                }
                std::vector<std::string> errs;
                if (!def.Validate(&errs)) {
                    EmitDiag(outDiagnostics, CookGraphDiagnosticSeverity::Error, "A015",
                             file.RelativePath, "PoseSearchSchema", file.RelativePath,
                             errs.empty() ? "PoseSearchSchema validation failed" : errs.front());
                }
                if (def.ComputeTotalFeatureDim() > kMaxPoseSearchFeatureDim) {
                    EmitDiag(outDiagnostics, CookGraphDiagnosticSeverity::Error, "A015",
                             file.RelativePath, "PoseSearchSchema.Channels", def.Name,
                             "Total feature dimension exceeds kMaxPoseSearchFeatureDim (64)");
                }
                for (size_t i = 0; i < def.Channels.size(); ++i) {
                    if (!std::isfinite(def.Channels[i].Weight) || def.Channels[i].Weight <= 0.0f) {
                        EmitDiag(outDiagnostics, CookGraphDiagnosticSeverity::Error, "A015",
                                 file.RelativePath, "PoseSearchSchema.Channels[" + std::to_string(i) + "].weight",
                                 def.Name, "Channel weight must be finite and > 0");
                    }
                }
                if (!def.SkeletonRef.empty()) {
                    const auto rig = loadSkel(ResolveSnapshotFileMM(snapshot, def.SkeletonRef, dirRel));
                    if (!rig) {
                        EmitDiag(outDiagnostics, CookGraphDiagnosticSeverity::Error, "A015",
                                 file.RelativePath, "PoseSearchSchema.skeletonRef", def.SkeletonRef,
                                 "PoseSearchSchema references missing/invalid skeleton");
                    } else {
                        for (size_t i = 0; i < def.Channels.size(); ++i) {
                            const auto& bn = def.Channels[i].BoneName;
                            if (!bn.empty() && rig->FindBoneIndex(bn) < 0) {
                                EmitDiag(outDiagnostics, CookGraphDiagnosticSeverity::Error, "A015",
                                         file.RelativePath, "PoseSearchSchema.Channels[" + std::to_string(i) + "].bone",
                                         bn, "Schema bone '" + bn + "' not found on skeleton");
                            }
                        }
                    }
                }
            }
            // A016: PoseSearchDatabase (SchemaRef, MirrorDataTableRef, PoseSearchWindow ranges)
            else if (kind == AssetKind::PoseSearchDatabase) {
                PoseSearchDatabaseDefinition dbDef;
                std::string err;
                if (!AnimationAssetCodec::LoadPoseSearchDatabase(PathToUtf8(file.AbsolutePath), dbDef, &err)) {
                    continue; // A003 reports malformed DB
                }
                const auto rig = !dbDef.SkeletonRef.empty()
                    ? loadSkel(ResolveSnapshotFileMM(snapshot, dbDef.SkeletonRef, dirRel))
                    : nullptr;
                const std::string rigSig = rig ? SkeletonDefinition::ComputeSignature(rig->GetBones()) : std::string{};

                if (!dbDef.SchemaRef.empty()) {
                    const CookSnapshotFile* sf = ResolveSnapshotFileMM(snapshot, dbDef.SchemaRef, dirRel);
                    PoseSearchSchemaDefinition sDef;
                    if (!sf || !AnimationAssetCodec::LoadPoseSearchSchema(PathToUtf8(sf->AbsolutePath), sDef, &err)) {
                        EmitDiag(outDiagnostics, CookGraphDiagnosticSeverity::Error, "A016",
                                 file.RelativePath, "PoseSearchDatabase.schemaRef", dbDef.SchemaRef,
                                 "Missing or invalid PoseSearchSchema referenced by database");
                    } else if (!rigSig.empty() && !sDef.CompatibilitySignature.empty() && sDef.CompatibilitySignature != rigSig) {
                        EmitDiag(outDiagnostics, CookGraphDiagnosticSeverity::Error, "A016",
                                 file.RelativePath, "PoseSearchDatabase.schemaRef", dbDef.SchemaRef,
                                 "Referenced PoseSearchSchema CompatibilitySignature mismatches skeleton");
                    }
                }
                if (!dbDef.MirrorDataTableRef.empty()) {
                    const CookSnapshotFile* mf = ResolveSnapshotFileMM(snapshot, dbDef.MirrorDataTableRef, dirRel);
                    MirrorDataTableDefinition mDef;
                    if (!mf || !AnimationAssetCodec::LoadMirrorDataTable(PathToUtf8(mf->AbsolutePath), mDef, &err)) {
                        EmitDiag(outDiagnostics, CookGraphDiagnosticSeverity::Error, "A016",
                                 file.RelativePath, "PoseSearchDatabase.mirrorDataTableRef", dbDef.MirrorDataTableRef,
                                 "Missing or invalid MirrorDataTable referenced by database");
                    } else if (!rigSig.empty() && !mDef.CompatibilitySignature.empty() && mDef.CompatibilitySignature != rigSig) {
                        EmitDiag(outDiagnostics, CookGraphDiagnosticSeverity::Error, "A016",
                                 file.RelativePath, "PoseSearchDatabase.mirrorDataTableRef", dbDef.MirrorDataTableRef,
                                 "Referenced MirrorDataTable CompatibilitySignature mismatches skeleton");
                    }
                }
                // A020: BlendSpace entries inside PoseSearchDatabase
                for (size_t bi = 0; bi < dbDef.BlendSpaces.size(); ++bi) {
                    const auto& bs = dbDef.BlendSpaces[bi];
                    const std::string bsField = "PoseSearchDatabase.BlendSpaces[" + std::to_string(bi) + "]";
                    if (bs.Points.empty()) {
                        EmitDiag(outDiagnostics, CookGraphDiagnosticSeverity::Error, "A020",
                                 file.RelativePath, bsField + ".Points", bs.Name,
                                 "BlendSpace in PoseSearchDatabase has no sample points");
                    }
                    if (!std::isfinite(bs.MinX) || !std::isfinite(bs.MaxX) || bs.MinX > bs.MaxX) {
                        EmitDiag(outDiagnostics, CookGraphDiagnosticSeverity::Error, "A020",
                                 file.RelativePath, bsField + ".boundsX", bs.Name,
                                 "BlendSpace MinX/MaxX bounds are invalid");
                    }
                    if (bs.GridSamplesX == 0u) {
                        EmitDiag(outDiagnostics, CookGraphDiagnosticSeverity::Error, "A020",
                                 file.RelativePath, bsField + ".gridSamplesX", bs.Name,
                                 "BlendSpace GridSamplesX must be >= 1");
                    }
                    if (bs.Is2D) {
                        if (!std::isfinite(bs.MinY) || !std::isfinite(bs.MaxY) || bs.MinY > bs.MaxY) {
                            EmitDiag(outDiagnostics, CookGraphDiagnosticSeverity::Error, "A020",
                                     file.RelativePath, bsField + ".boundsY", bs.Name,
                                     "BlendSpace2D MinY/MaxY bounds are invalid");
                        }
                        if (bs.GridSamplesY == 0u) {
                            EmitDiag(outDiagnostics, CookGraphDiagnosticSeverity::Error, "A020",
                                     file.RelativePath, bsField + ".gridSamplesY", bs.Name,
                                     "BlendSpace2D GridSamplesY must be >= 1");
                        }
                    }
                    for (size_t pi = 0; pi < bs.Points.size(); ++pi) {
                        const auto& pt = bs.Points[pi];
                        const std::string ptField = bsField + ".Points[" + std::to_string(pi) + "].clipRef";
                        const CookSnapshotFile* pf = ResolveSnapshotFileMM(snapshot, pt.ClipRef, dirRel);
                        if (!pf) {
                            EmitDiag(outDiagnostics, CookGraphDiagnosticSeverity::Error, "A020",
                                     file.RelativePath, ptField, pt.ClipRef,
                                     "BlendSpace point clip '" + pt.ClipRef + "' not found");
                            continue;
                        }
                        AnimationClipDefinition pDef;
                        if (AnimationAssetCodec::LoadAnimationClip(PathToUtf8(pf->AbsolutePath), pDef, nullptr)) {
                            if (!rigSig.empty() && !pDef.CompatibilitySignature.empty() && pDef.CompatibilitySignature != rigSig) {
                                EmitDiag(outDiagnostics, CookGraphDiagnosticSeverity::Error, "A020",
                                         file.RelativePath, ptField, pt.ClipRef,
                                         "BlendSpace point clip signature mismatches database skeleton");
                            }
                        }
                    }
                }
                for (const auto& cRef : dbDef.ClipRefs) {
                    const CookSnapshotFile* cf = ResolveSnapshotFileMM(snapshot, cRef, dirRel);
                    if (!cf) continue;
                    AnimationClipDefinition cDef;
                    if (!AnimationAssetCodec::LoadAnimationClip(PathToUtf8(cf->AbsolutePath), cDef, nullptr)) continue;
                    const float dur = std::max(0.0f, cDef.Duration);
                    for (size_t wi = 0; wi < cDef.PoseSearchWindows.size(); ++wi) {
                        const auto& w = cDef.PoseSearchWindows[wi];
                        if (w.StartTime < 0.0f || w.EndTime <= w.StartTime || (dur > 0.0f && w.EndTime > dur + 1e-4f)) {
                            EmitDiag(outDiagnostics, CookGraphDiagnosticSeverity::Warning, "A016",
                                     cf->RelativePath, "AnimationClip.PoseSearchWindows[" + std::to_string(wi) + "]",
                                     w.Tag, "PoseSearchWindow range exceeds clip duration");
                        }
                        if (w.Kind == PoseSearchWindowKind::BranchIn &&
                            w.Tag.find_first_not_of(" \t\r\n") == std::string::npos &&
                            !w.Tag.empty()) {
                            EmitDiag(outDiagnostics, CookGraphDiagnosticSeverity::Warning, "A020",
                                     cf->RelativePath, "AnimationClip.PoseSearchWindows[" + std::to_string(wi) + "].tag",
                                     w.Id, "BranchIn PoseSearchWindow tag contains only whitespace");
                        }
                    }
                }
            }
            // A017: ChooserTable
            else if (kind == AssetKind::ChooserTable) {
                ChooserTableDefinition cDef;
                std::string err;
                if (!AnimationAssetCodec::LoadChooserTable(PathToUtf8(file.AbsolutePath), cDef, &err)) {
                    EmitDiag(outDiagnostics, CookGraphDiagnosticSeverity::Error, "A017",
                             file.RelativePath, "ChooserTable", file.RelativePath,
                             err.empty() ? "Invalid ChooserTable asset" : err);
                    continue;
                }
                std::vector<std::string> errs;
                if (!cDef.Validate(&errs)) {
                    EmitDiag(outDiagnostics, CookGraphDiagnosticSeverity::Error, "A017",
                             file.RelativePath, "ChooserTable", file.RelativePath,
                             errs.empty() ? "ChooserTable validation failed" : errs.front());
                }
                const std::string selfKey = NormKeyMM(file.RelativePath);
                auto& edges = chooserEdges[selfKey];
                auto checkTarget = [&](ChooserResultKind rk, const std::string& ref, const std::string& field) {
                    if (rk == ChooserResultKind::None || ref.empty()) return;
                    const CookSnapshotFile* tf = ResolveSnapshotFileMM(snapshot, ref, dirRel);
                    if (!tf) {
                        EmitDiag(outDiagnostics, CookGraphDiagnosticSeverity::Error, "A017",
                                 file.RelativePath, field, ref,
                                 "ChooserTable references missing asset '" + ref + "'");
                    } else if (rk == ChooserResultKind::ChooserTable) {
                        edges.push_back(NormKeyMM(tf->RelativePath));
                    }
                };
                for (size_t ri = 0; ri < cDef.Rows.size(); ++ri) {
                    checkTarget(cDef.Rows[ri].ResultKind, cDef.Rows[ri].ResultAssetRef,
                                "ChooserTable.rows[" + std::to_string(ri) + "].resultAssetRef");
                }
                checkTarget(cDef.FallbackResultKind, cDef.FallbackAssetRef, "ChooserTable.fallbackAssetRef");
            }
            // A019: PoseSearchNormalizationSet
            else if (kind == AssetKind::PoseSearchNormalizationSet) {
                PoseSearchNormalizationSetDefinition nDef;
                std::string err;
                if (!AnimationAssetCodec::LoadPoseSearchNormalizationSet(PathToUtf8(file.AbsolutePath), nDef, &err)) {
                    EmitDiag(outDiagnostics, CookGraphDiagnosticSeverity::Error, "A019",
                             file.RelativePath, "PoseSearchNormalizationSet", file.RelativePath,
                             err.empty() ? "Invalid PoseSearchNormalizationSet asset" : err);
                    continue;
                }
                std::vector<std::string> errs;
                if (!nDef.Validate(&errs)) {
                    EmitDiag(outDiagnostics, CookGraphDiagnosticSeverity::Error, "A019",
                             file.RelativePath, "PoseSearchNormalizationSet", nDef.Name,
                             errs.empty() ? "PoseSearchNormalizationSet validation failed" : errs.front());
                }
                const auto rig = !nDef.SkeletonRef.empty()
                    ? loadSkel(ResolveSnapshotFileMM(snapshot, nDef.SkeletonRef, dirRel))
                    : nullptr;
                const std::string rigSig = rig ? SkeletonDefinition::ComputeSignature(rig->GetBones()) : std::string{};
                if (!rig) {
                    EmitDiag(outDiagnostics, CookGraphDiagnosticSeverity::Error, "A019",
                             file.RelativePath, "PoseSearchNormalizationSet.skeletonRef", nDef.SkeletonRef,
                             "PoseSearchNormalizationSet references missing or invalid skeleton");
                } else if (!nDef.CompatibilitySignature.empty() && nDef.CompatibilitySignature != rigSig) {
                    EmitDiag(outDiagnostics, CookGraphDiagnosticSeverity::Error, "A019",
                             file.RelativePath, "PoseSearchNormalizationSet.compatibilitySignature", nDef.CompatibilitySignature,
                             "PoseSearchNormalizationSet CompatibilitySignature mismatches skeleton");
                }
                if (!nDef.SchemaRef.empty()) {
                    const CookSnapshotFile* sf = ResolveSnapshotFileMM(snapshot, nDef.SchemaRef, dirRel);
                    PoseSearchSchemaDefinition sDef;
                    if (!sf || !AnimationAssetCodec::LoadPoseSearchSchema(PathToUtf8(sf->AbsolutePath), sDef, &err)) {
                        EmitDiag(outDiagnostics, CookGraphDiagnosticSeverity::Error, "A019",
                                 file.RelativePath, "PoseSearchNormalizationSet.schemaRef", nDef.SchemaRef,
                                 "Missing or invalid PoseSearchSchema referenced by normalization set");
                    } else if (!rigSig.empty() && !sDef.CompatibilitySignature.empty() && sDef.CompatibilitySignature != rigSig) {
                        EmitDiag(outDiagnostics, CookGraphDiagnosticSeverity::Error, "A019",
                                 file.RelativePath, "PoseSearchNormalizationSet.schemaRef", nDef.SchemaRef,
                                 "Referenced PoseSearchSchema CompatibilitySignature mismatches skeleton");
                    }
                }
                std::unordered_set<std::string> seenDbs;
                std::string refSchemaKey;
                for (size_t di = 0; di < nDef.DatabaseRefs.size(); ++di) {
                    const auto& dRef = nDef.DatabaseRefs[di];
                    const std::string field = "PoseSearchNormalizationSet.databases[" + std::to_string(di) + "].ref";
                    const CookSnapshotFile* df = ResolveSnapshotFileMM(snapshot, dRef, dirRel);
                    if (!df) {
                        EmitDiag(outDiagnostics, CookGraphDiagnosticSeverity::Error, "A019",
                                 file.RelativePath, field, dRef,
                                 "Member PoseSearchDatabase '" + dRef + "' not found");
                        continue;
                    }
                    const std::string normKey = NormKeyMM(df->RelativePath);
                    if (!seenDbs.insert(normKey).second) {
                        EmitDiag(outDiagnostics, CookGraphDiagnosticSeverity::Warning, "A019",
                                 file.RelativePath, field, dRef,
                                 "Duplicate member PoseSearchDatabase reference in normalization set");
                        continue;
                    }
                    PoseSearchDatabaseDefinition mDb;
                    if (!AnimationAssetCodec::LoadPoseSearchDatabase(PathToUtf8(df->AbsolutePath), mDb, &err)) {
                        EmitDiag(outDiagnostics, CookGraphDiagnosticSeverity::Error, "A019",
                                 file.RelativePath, field, dRef,
                                 "Failed loading member PoseSearchDatabase '" + dRef + "'");
                        continue;
                    }
                    if (!rigSig.empty() && !mDb.CompatibilitySignature.empty() && mDb.CompatibilitySignature != rigSig) {
                        EmitDiag(outDiagnostics, CookGraphDiagnosticSeverity::Error, "A019",
                                 file.RelativePath, field, dRef,
                                 "Member PoseSearchDatabase CompatibilitySignature mismatches normalization set skeleton");
                    }
                    const std::string curSchemaKey = NormKeyMM(mDb.SchemaRef);
                    if (di == 0u) refSchemaKey = curSchemaKey;
                    else if (curSchemaKey != refSchemaKey) {
                        EmitDiag(outDiagnostics, CookGraphDiagnosticSeverity::Error, "A019",
                                 file.RelativePath, field, mDb.SchemaRef,
                                 "Member PoseSearchDatabase schema mismatches first member database schema");
                    }
                }
            }
            // A021: PoseSearchInteractionDatabase
            else if (kind == AssetKind::PoseSearchInteractionDatabase) {
                PoseSearchInteractionDatabaseDefinition iDef;
                std::string err;
                if (!AnimationAssetCodec::LoadPoseSearchInteractionDatabase(PathToUtf8(file.AbsolutePath), iDef, &err)) {
                    EmitDiag(outDiagnostics, CookGraphDiagnosticSeverity::Error, "A021",
                             file.RelativePath, "PoseSearchInteractionDatabase", file.RelativePath,
                             err.empty() ? "Invalid PoseSearchInteractionDatabase asset" : err);
                    continue;
                }
                std::vector<std::string> errs;
                if (!iDef.Validate(&errs)) {
                    EmitDiag(outDiagnostics, CookGraphDiagnosticSeverity::Error, "A021",
                             file.RelativePath, "PoseSearchInteractionDatabase", iDef.Name,
                             errs.empty() ? "PoseSearchInteractionDatabase validation failed" : errs.front());
                }
                const auto rigA = !iDef.SkeletonARef.empty()
                    ? loadSkel(ResolveSnapshotFileMM(snapshot, iDef.SkeletonARef, dirRel))
                    : nullptr;
                const auto rigB = !iDef.SkeletonBRef.empty()
                    ? loadSkel(ResolveSnapshotFileMM(snapshot, iDef.SkeletonBRef, dirRel))
                    : nullptr;
                const std::string sigA = rigA ? SkeletonDefinition::ComputeSignature(rigA->GetBones()) : std::string{};
                const std::string sigB = rigB ? SkeletonDefinition::ComputeSignature(rigB->GetBones()) : std::string{};
                if (!rigA) {
                    EmitDiag(outDiagnostics, CookGraphDiagnosticSeverity::Error, "A021",
                             file.RelativePath, "PoseSearchInteractionDatabase.skeletonARef", iDef.SkeletonARef,
                             "PoseSearchInteractionDatabase references missing or invalid ActorA skeleton");
                } else if (!iDef.CompatibilitySignatureA.empty() && iDef.CompatibilitySignatureA != sigA) {
                    EmitDiag(outDiagnostics, CookGraphDiagnosticSeverity::Error, "A021",
                             file.RelativePath, "PoseSearchInteractionDatabase.compatibilitySignatureA", iDef.CompatibilitySignatureA,
                             "ActorA CompatibilitySignature mismatches skeletonARef");
                }
                if (!rigB) {
                    EmitDiag(outDiagnostics, CookGraphDiagnosticSeverity::Error, "A021",
                             file.RelativePath, "PoseSearchInteractionDatabase.skeletonBRef", iDef.SkeletonBRef,
                             "PoseSearchInteractionDatabase references missing or invalid ActorB skeleton");
                } else if (!iDef.CompatibilitySignatureB.empty() && iDef.CompatibilitySignatureB != sigB) {
                    EmitDiag(outDiagnostics, CookGraphDiagnosticSeverity::Error, "A021",
                             file.RelativePath, "PoseSearchInteractionDatabase.compatibilitySignatureB", iDef.CompatibilitySignatureB,
                             "ActorB CompatibilitySignature mismatches skeletonBRef");
                }
                for (size_t pi = 0; pi < iDef.Pairs.size(); ++pi) {
                    const auto& pair = iDef.Pairs[pi];
                    const std::string pf = "PoseSearchInteractionDatabase.Pairs[" + std::to_string(pi) + "]";
                    const CookSnapshotFile* cfA = ResolveSnapshotFileMM(snapshot, pair.ActorAClipRef, dirRel);
                    if (!cfA) {
                        EmitDiag(outDiagnostics, CookGraphDiagnosticSeverity::Error, "A021",
                                 file.RelativePath, pf + ".actorAClipRef", pair.ActorAClipRef,
                                 "Interaction pair ActorA clip not found");
                    } else {
                        AnimationClipDefinition cDef;
                        if (AnimationAssetCodec::LoadAnimationClip(PathToUtf8(cfA->AbsolutePath), cDef, nullptr) &&
                            !sigA.empty() && !cDef.CompatibilitySignature.empty() && cDef.CompatibilitySignature != sigA) {
                            EmitDiag(outDiagnostics, CookGraphDiagnosticSeverity::Error, "A021",
                                     file.RelativePath, pf + ".actorAClipRef", pair.ActorAClipRef,
                                     "ActorA clip CompatibilitySignature mismatches skeletonARef");
                        }
                    }
                    const CookSnapshotFile* cfB = ResolveSnapshotFileMM(snapshot, pair.ActorBClipRef, dirRel);
                    if (!cfB) {
                        EmitDiag(outDiagnostics, CookGraphDiagnosticSeverity::Error, "A021",
                                 file.RelativePath, pf + ".actorBClipRef", pair.ActorBClipRef,
                                 "Interaction pair ActorB clip not found");
                    } else {
                        AnimationClipDefinition cDef;
                        if (AnimationAssetCodec::LoadAnimationClip(PathToUtf8(cfB->AbsolutePath), cDef, nullptr) &&
                            !sigB.empty() && !cDef.CompatibilitySignature.empty() && cDef.CompatibilitySignature != sigB) {
                            EmitDiag(outDiagnostics, CookGraphDiagnosticSeverity::Error, "A021",
                                     file.RelativePath, pf + ".actorBClipRef", pair.ActorBClipRef,
                                     "ActorB clip CompatibilitySignature mismatches skeletonBRef");
                        }
                    }
                }
            }
            // A018: MirrorDataTable
            else if (kind == AssetKind::MirrorDataTable) {
                MirrorDataTableDefinition mDef;
                std::string err;
                if (!AnimationAssetCodec::LoadMirrorDataTable(PathToUtf8(file.AbsolutePath), mDef, &err)) {
                    EmitDiag(outDiagnostics, CookGraphDiagnosticSeverity::Error, "A018",
                             file.RelativePath, "MirrorDataTable", file.RelativePath,
                             err.empty() ? "Invalid MirrorDataTable asset" : err);
                    continue;
                }
                std::vector<std::string> errs;
                if (!mDef.Validate(&errs)) {
                    EmitDiag(outDiagnostics, CookGraphDiagnosticSeverity::Error, "A018",
                             file.RelativePath, "MirrorDataTable", file.RelativePath,
                             errs.empty() ? "MirrorDataTable validation failed" : errs.front());
                }
                const auto rig = !mDef.SkeletonRef.empty()
                    ? loadSkel(ResolveSnapshotFileMM(snapshot, mDef.SkeletonRef, dirRel))
                    : nullptr;
                if (!rig) {
                    EmitDiag(outDiagnostics, CookGraphDiagnosticSeverity::Error, "A018",
                             file.RelativePath, "MirrorDataTable.skeletonRef", mDef.SkeletonRef,
                             "MirrorDataTable references missing or invalid skeleton");
                } else {
                    const std::string rigSig = SkeletonDefinition::ComputeSignature(rig->GetBones());
                    if (!mDef.CompatibilitySignature.empty() && mDef.CompatibilitySignature != rigSig) {
                        EmitDiag(outDiagnostics, CookGraphDiagnosticSeverity::Error, "A018",
                                 file.RelativePath, "MirrorDataTable.compatibilitySignature", mDef.CompatibilitySignature,
                                 "MirrorDataTable CompatibilitySignature mismatches skeleton");
                    }
                    for (size_t pi = 0; pi < mDef.BonePairs.size(); ++pi) {
                        const auto& p = mDef.BonePairs[pi];
                        if (rig->FindBoneIndex(p.LeftBone) < 0 || rig->FindBoneIndex(p.RightBone) < 0) {
                            EmitDiag(outDiagnostics, CookGraphDiagnosticSeverity::Error, "A018",
                                     file.RelativePath, "MirrorDataTable.pairs[" + std::to_string(pi) + "]",
                                     p.LeftBone + "<->" + p.RightBone,
                                     "MirrorDataTable pair references unknown bone on skeleton");
                        }
                    }
                }
            }
        }

        // A017 DFS cycle detection across nested ChooserTable edges.
        std::unordered_map<std::string, uint8_t> color; // 0=unvisited, 1=visiting, 2=done
        std::function<bool(const std::string&)> hasCycle = [&](const std::string& node) -> bool {
            color[node] = 1u;
            if (auto it = chooserEdges.find(node); it != chooserEdges.end()) {
                for (const auto& nxt : it->second) {
                    const uint8_t c = color[nxt];
                    if (c == 1u) return true;
                    if (c == 0u && hasCycle(nxt)) return true;
                }
            }
            color[node] = 2u;
            return false;
        };
        for (const auto& [node, _] : chooserEdges) {
            if (color[node] == 0u && hasCycle(node)) {
                EmitDiag(outDiagnostics, CookGraphDiagnosticSeverity::Error, "A017",
                         node, "ChooserTable.nested", node,
                         "Cyclic nested ChooserTable reference detected");
            }
        }
    }

} // namespace Kite::Detail
