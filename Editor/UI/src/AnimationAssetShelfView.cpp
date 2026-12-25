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

#include "AnimationStudioInternal.hpp"
#include <Kite/QuantizedAnimationClip.hpp>
#include <algorithm>
#include <cctype>
#include <cstring>
#include <unordered_set>

namespace Kite {
using namespace Kite::AnimationStudioInternal;

namespace {

    std::string LowercaseCopy(std::string_view sv) {
        std::string out(sv);
        std::transform(out.begin(), out.end(), out.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return out;
    }

    bool MatchesSearch(const std::filesystem::path& path, const std::string& filterLower) {
        if (filterLower.empty()) return true;
        const std::string name = LowercaseCopy(StripAssetExtension(PathToUtf8(path.filename())));
        return name.find(filterLower) != std::string::npos;
    }

    std::string_view TrimView(std::string_view sv) {
        while (!sv.empty() && std::isspace(static_cast<unsigned char>(sv.front()))) sv.remove_prefix(1);
        while (!sv.empty() && std::isspace(static_cast<unsigned char>(sv.back()))) sv.remove_suffix(1);
        return sv;
    }

    std::string UnquoteDSLValue(std::string_view raw) {
        raw = TrimView(raw);
        if (raw.size() >= 2 && raw.front() == '"' && raw.back() == '"') {
            std::string out;
            out.reserve(raw.size() - 2);
            for (size_t i = 1; i + 1 < raw.size(); ++i) {
                if (raw[i] == '\\' && i + 2 < raw.size()) {
                    const char next = raw[i + 1];
                    if (next == '"' || next == '\\') {
                        out.push_back(next);
                        ++i;
                        continue;
                    }
                }
                out.push_back(raw[i]);
            }
            return out;
        }
        return std::string(raw);
    }

    bool IsSupportedAnimationHeaderKind(AssetKind kind) noexcept {
        switch (kind) {
            case AssetKind::Skeleton:
            case AssetKind::SkeletalMesh:
            case AssetKind::AnimationClip:
            case AssetKind::AnimatorController:
            case AssetKind::AnimationMontage:
            case AssetKind::AnimationRigGraph:
            case AssetKind::AnimationRetargetProfile:
            case AssetKind::PoseSearchSchema:
            case AssetKind::PoseSearchDatabase:
            case AssetKind::PoseSearchNormalizationSet:
            case AssetKind::ChooserTable:
            case AssetKind::MirrorDataTable:
                return true;
            default:
                return false;
        }
    }

    // Parses only root-level DSL properties (brace depth == 1) and stops at the first child block.
    // Returns false if the buffer ended while still inside root header before seeing any child block.
    bool ParseAnimationHeaderText(std::string_view text, AnimationAssetHeaderInfo& outInfo, bool& outReachedChildOrEnd) {
        outReachedChildOrEnd = false;
        const AssetKind kind = AssetDSL::PeekAssetKind(text);
        if (!IsSupportedAnimationHeaderKind(kind)) {
            outReachedChildOrEnd = true;
            return false;
        }
        outInfo.Kind = kind;

        int braceDepth = 0;
        bool enteredRoot = false;
        bool inString = false;
        bool escape = false;
        bool inBlockComment = false;
        std::string currentLine;
        currentLine.reserve(128);

        auto processLine = [&](std::string_view line) {
            if (braceDepth != 1) return;
            const size_t colon = line.find(':');
            if (colon == std::string_view::npos) return;
            const std::string_view key = TrimView(line.substr(0, colon));
            const std::string val = UnquoteDSLValue(line.substr(colon + 1));
            if (key == "name") {
                outInfo.Name = val;
            } else if (key == "skeletonRef") {
                outInfo.SkeletonRef = val;
            } else if (key == "signature" || key == "compatibilitySignature") {
                outInfo.CompatibilitySignature = val;
            }
        };

        for (size_t i = 0; i < text.size(); ++i) {
            const char c = text[i];
            const char next = (i + 1 < text.size()) ? text[i + 1] : '\0';

            if (inBlockComment) {
                if (c == '*' && next == '/') {
                    inBlockComment = false;
                    ++i;
                }
                continue;
            }
            if (!inString) {
                if (c == '/' && next == '*') {
                    inBlockComment = true;
                    ++i;
                    continue;
                }
                if (c == '#' || (c == '/' && next == '/')) {
                    while (i < text.size() && text[i] != '\n' && text[i] != '\r') ++i;
                    processLine(currentLine);
                    currentLine.clear();
                    continue;
                }
            }
            if (c == '\r' || c == '\n') {
                if (!inString) {
                    processLine(currentLine);
                    currentLine.clear();
                }
                continue;
            }
            if (escape) {
                currentLine.push_back(c);
                escape = false;
                continue;
            }
            if (c == '\\' && inString) {
                currentLine.push_back(c);
                escape = true;
                continue;
            }
            if (c == '"') {
                inString = !inString;
                currentLine.push_back(c);
                continue;
            }
            if (!inString && c == '{') {
                processLine(currentLine);
                currentLine.clear();
                ++braceDepth;
                if (braceDepth == 1) {
                    enteredRoot = true;
                } else if (braceDepth > 1) {
                    outReachedChildOrEnd = true;
                    return true;
                }
                continue;
            }
            if (!inString && c == '}') {
                processLine(currentLine);
                currentLine.clear();
                if (braceDepth > 0) --braceDepth;
                if (enteredRoot && braceDepth == 0) {
                    outReachedChildOrEnd = true;
                    return true;
                }
                continue;
            }
            if (braceDepth == 1) {
                currentLine.push_back(c);
            }
        }
        if (!inString && braceDepth == 1 && !currentLine.empty()) {
            processLine(currentLine);
        }
        return true;
    }

    std::string CanonicalKeyOnce(const std::filesystem::path& p) {
        if (p.empty()) return {};
        std::error_code ec;
        const auto canon = std::filesystem::weakly_canonical(p, ec);
        return NormalizePathKeyFast(ec ? p : canon);
    }

    bool IsPathEqualOrInsideRoot(const std::filesystem::path& candidateCanon,
                                 const std::filesystem::path& rootCanon) {
        if (candidateCanon.empty() || rootCanon.empty()) return false;
        const std::string candKey = NormalizePathKeyFast(candidateCanon);
        const std::string rootKey = NormalizePathKeyFast(rootCanon);
        if (candKey == rootKey) return true;
        std::error_code ec;
        const auto rel = candidateCanon.lexically_relative(rootCanon);
        if (rel.empty() || rel.is_absolute()) return false;
        return *rel.begin() != "..";
    }

    std::vector<std::filesystem::path> BuildDeduplicatedScanRoots(const std::vector<std::filesystem::path>& extraDirs) {
        std::vector<std::filesystem::path> roots;
        std::vector<std::filesystem::path> canonRoots;
        std::error_code ec;

        auto tryAddRoot = [&](const std::filesystem::path& rawDir) {
            if (rawDir.empty() || !std::filesystem::exists(rawDir, ec)) return;
            ec.clear();
            const auto canon = std::filesystem::weakly_canonical(rawDir, ec);
            const std::filesystem::path resolved = ec ? rawDir.lexically_normal() : canon;
            for (const auto& existingCanon : canonRoots) {
                if (IsPathEqualOrInsideRoot(resolved, existingCanon)) return;
            }
            roots.push_back(rawDir);
            canonRoots.push_back(resolved);
        };

        const std::filesystem::path assetsRoot = FileSystem::GetAssetDirectory();
        if (!assetsRoot.empty()) {
            tryAddRoot(assetsRoot);
        }
        for (const auto& dir : extraDirs) {
            tryAddRoot(dir);
        }
        return roots;
    }

    bool MatchesSkeletonRefOrSig(const AnimationAssetHeaderInfo& hdr,
                                 const std::string& assetPathStr,
                                 const std::filesystem::path& skelPath,
                                 const std::string& skelCanonKey,
                                 const std::string& rigSig,
                                 bool allowSigMatch) {
        if (allowSigMatch && !rigSig.empty() && !hdr.CompatibilitySignature.empty() &&
            hdr.CompatibilitySignature == rigSig) {
            return true;
        }
        if (skelCanonKey.empty() || hdr.SkeletonRef.empty()) return false;
        const std::filesystem::path refPath = ResolveRefToAbsolute(hdr.SkeletonRef, assetPathStr);
        if (refPath.empty()) return false;
        const std::string refKey = NormalizePathKeyFast(refPath);
        if (refKey == skelCanonKey) return true;
        if (refKey == NormalizePathKeyFast(skelPath)) return true;
        return CanonicalKeyOnce(refPath) == skelCanonKey;
    }

} // namespace

namespace AnimationStudioInternal {

    std::string NormalizePathKeyFast(const std::filesystem::path& p) {
        if (p.empty()) return {};
        std::string s = p.lexically_normal().generic_string();
        if (s.size() > 1 && s.back() == '/') {
            // Preserve Windows drive root like "d:/"
            if (!(s.size() == 3 && s[1] == ':')) {
                s.pop_back();
            }
        }
#ifdef _WIN32
        std::transform(s.begin(), s.end(), s.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
#endif
        return s;
    }

    void ScanCompatibleRigAssetsSinglePass(const std::filesystem::path& skelPath,
                                           const std::string& rigSig,
                                           ScannedRigAssets& outAssets,
                                           bool matchAllWhenNoSkeleton) {
        outAssets = {};
        std::vector<std::filesystem::path> extraDirs;
        if (!skelPath.empty() && skelPath.has_parent_path()) {
            extraDirs.push_back(skelPath.parent_path());
        }
        const auto scanRoots = BuildDeduplicatedScanRoots(extraDirs);
        const std::string skelCanonKey = CanonicalKeyOnce(skelPath);
        std::unordered_set<std::string> visitedKeys;

        std::error_code ec;
        for (const auto& root : scanRoots) {
            ec.clear();
            for (std::filesystem::recursive_directory_iterator it(
                     root, std::filesystem::directory_options::skip_permission_denied, ec), end;
                 it != end && !ec; it.increment(ec)) {
                std::error_code fe;
                if (!it->is_regular_file(fe) || fe) continue;
                const auto& p = it->path();
                if (p.extension() != ".kiteasset") continue;
                const std::string pKey = NormalizePathKeyFast(p);
                if (!visitedKeys.insert(pKey).second) continue;

                AnimationAssetHeaderInfo hdr;
                if (!AnimationStudioPanel::PeekAnimationAssetHeader(p, hdr)) continue;
                if (hdr.Kind == AssetKind::Skeleton) {
                    outAssets.AllSkeletons.push_back(p);
                    continue;
                }

                const bool allowAll = matchAllWhenNoSkeleton && skelPath.empty();
                const std::string pStr = PathToUtf8(p);
                const bool isMesh = (hdr.Kind == AssetKind::SkeletalMesh);
                const bool matches = allowAll ||
                    MatchesSkeletonRefOrSig(hdr, pStr, skelPath, skelCanonKey, rigSig, !isMesh);
                if (!matches) continue;

                switch (hdr.Kind) {
                    case AssetKind::SkeletalMesh:       outAssets.Meshes.push_back(p); break;
                    case AssetKind::AnimationClip:      outAssets.Clips.push_back(p); break;
                    case AssetKind::AnimationMontage:   outAssets.Montages.push_back(p); break;
                    case AssetKind::AnimatorController: outAssets.Controllers.push_back(p); break;
                    case AssetKind::AnimationRigGraph:  outAssets.RigGraphs.push_back(p); break;
                    case AssetKind::PoseSearchDatabase: outAssets.PoseDatabases.push_back(p); break;
                    default: break;
                }
            }
        }

        std::sort(outAssets.AllSkeletons.begin(), outAssets.AllSkeletons.end());
        std::sort(outAssets.Meshes.begin(), outAssets.Meshes.end());
        std::sort(outAssets.Clips.begin(), outAssets.Clips.end());
        std::sort(outAssets.Montages.begin(), outAssets.Montages.end());
        std::sort(outAssets.Controllers.begin(), outAssets.Controllers.end());
        std::sort(outAssets.RigGraphs.begin(), outAssets.RigGraphs.end());
        std::sort(outAssets.PoseDatabases.begin(), outAssets.PoseDatabases.end());
    }

    void ScanRetargetRigAssetsSinglePass(const std::filesystem::path& srcSkelPath,
                                         const std::string& srcRigSig,
                                         const std::filesystem::path& tgtSkelPath,
                                         const std::string& tgtRigSig,
                                         std::vector<std::filesystem::path>& outAllSkeletons,
                                         std::vector<std::filesystem::path>& outSrcMeshes,
                                         std::vector<std::filesystem::path>& outSrcClips,
                                         std::vector<std::filesystem::path>& outTgtMeshes) {
        outAllSkeletons.clear();
        outSrcMeshes.clear();
        outSrcClips.clear();
        outTgtMeshes.clear();

        std::vector<std::filesystem::path> extraDirs;
        if (!srcSkelPath.empty() && srcSkelPath.has_parent_path()) extraDirs.push_back(srcSkelPath.parent_path());
        if (!tgtSkelPath.empty() && tgtSkelPath.has_parent_path()) extraDirs.push_back(tgtSkelPath.parent_path());
        const auto scanRoots = BuildDeduplicatedScanRoots(extraDirs);
        const std::string srcCanonKey = CanonicalKeyOnce(srcSkelPath);
        const std::string tgtCanonKey = CanonicalKeyOnce(tgtSkelPath);
        std::unordered_set<std::string> visitedKeys;

        std::error_code ec;
        for (const auto& root : scanRoots) {
            ec.clear();
            for (std::filesystem::recursive_directory_iterator it(
                     root, std::filesystem::directory_options::skip_permission_denied, ec), end;
                 it != end && !ec; it.increment(ec)) {
                std::error_code fe;
                if (!it->is_regular_file(fe) || fe) continue;
                const auto& p = it->path();
                if (p.extension() != ".kiteasset") continue;
                const std::string pKey = NormalizePathKeyFast(p);
                if (!visitedKeys.insert(pKey).second) continue;

                AnimationAssetHeaderInfo hdr;
                if (!AnimationStudioPanel::PeekAnimationAssetHeader(p, hdr)) continue;
                if (hdr.Kind == AssetKind::Skeleton) {
                    outAllSkeletons.push_back(p);
                    continue;
                }
                if (hdr.Kind != AssetKind::SkeletalMesh && hdr.Kind != AssetKind::AnimationClip) {
                    continue;
                }

                const std::string pStr = PathToUtf8(p);
                if (hdr.Kind == AssetKind::SkeletalMesh) {
                    if (!srcCanonKey.empty() && MatchesSkeletonRefOrSig(hdr, pStr, srcSkelPath, srcCanonKey, srcRigSig, false)) {
                        outSrcMeshes.push_back(p);
                    }
                    if (!tgtCanonKey.empty() && MatchesSkeletonRefOrSig(hdr, pStr, tgtSkelPath, tgtCanonKey, tgtRigSig, false)) {
                        outTgtMeshes.push_back(p);
                    }
                } else if (hdr.Kind == AssetKind::AnimationClip) {
                    if ((!srcCanonKey.empty() || !srcRigSig.empty()) &&
                        MatchesSkeletonRefOrSig(hdr, pStr, srcSkelPath, srcCanonKey, srcRigSig, true)) {
                        outSrcClips.push_back(p);
                    }
                }
            }
        }

        std::sort(outAllSkeletons.begin(), outAllSkeletons.end());
        std::sort(outSrcMeshes.begin(), outSrcMeshes.end());
        std::sort(outSrcClips.begin(), outSrcClips.end());
        std::sort(outTgtMeshes.begin(), outTgtMeshes.end());
    }

} // namespace AnimationStudioInternal

    bool AnimationStudioPanel::PeekAnimationAssetHeader(const std::filesystem::path& path, AnimationAssetHeaderInfo& outInfo) {
        outInfo = {};
        if (path.empty()) return false;
        const auto st = FileSystem::StatFile(path);
        if (!st.Exists || st.Size == 0u) return false;

        constexpr uint64_t kFirstPeekBytes = 4096ull;
        constexpr uint64_t kRetryPeekBytes = 16384ull;
        std::vector<uint8_t> head;
        const uint64_t firstRead = std::min<uint64_t>(st.Size, kFirstPeekBytes);
        if (!FileSystem::ReadFileRange(path, 0u, firstRead, head) || head.empty()) {
            return false;
        }

        if (head.size() >= 4u && std::memcmp(head.data(), "KTDC", 4) == 0) {
            outInfo.Kind = AssetKind::AnimationClip;
            const std::vector<uint8_t> rawBytes = FileSystem::ReadBinaryFile(path);
            std::shared_ptr<QuantizedAnimationClip> quantized;
            if (QuantizedAnimationClip::DeserializeFromKTDC(rawBytes, quantized) && quantized) {
                outInfo.Name = quantized->GetName();
                outInfo.CompatibilitySignature = quantized->GetCompatibilitySignature();
            }
            return true;
        }

        bool reachedEndOrChild = false;
        std::string_view sv(reinterpret_cast<const char*>(head.data()), head.size());
        if (!ParseAnimationHeaderText(sv, outInfo, reachedEndOrChild)) {
            return false;
        }
        if (!reachedEndOrChild && st.Size > kFirstPeekBytes) {
            const uint64_t retryRead = std::min<uint64_t>(st.Size, kRetryPeekBytes);
            if (FileSystem::ReadFileRange(path, 0u, retryRead, head) && !head.empty()) {
                outInfo = {};
                sv = std::string_view(reinterpret_cast<const char*>(head.data()), head.size());
                if (!ParseAnimationHeaderText(sv, outInfo, reachedEndOrChild)) {
                    return false;
                }
            }
        }
        if (outInfo.Kind == AssetKind::Skeleton && outInfo.CompatibilitySignature.empty()) {
            SkeletonDefinition skelDef;
            if (AnimationAssetCodec::LoadSkeleton(PathToUtf8(path), skelDef)) {
                outInfo.Name = skelDef.Name;
                outInfo.CompatibilitySignature = skelDef.CompatibilitySignature;
            }
        }
        return true;
    }

    void AnimationStudioPanel::ClearInPlacePreview() {
        m_InPlacePreviewClipPath.clear();
        m_InPlacePreviewClipName.clear();
        m_InPlacePreviewClipDef = {};
        m_InPlacePreviewClipRuntime.reset();
        m_InPlacePreviewProgram.reset();
        m_InPlacePreviewAnimator.reset();
    }

    bool AnimationStudioPanel::PreviewClipInPlace(const std::filesystem::path& clipPath, std::string* outError) {
        if (outError) outError->clear();
        if (clipPath.empty()) {
            ClearInPlacePreview();
            return true;
        }
        const std::filesystem::path resolved = clipPath.is_absolute() ? clipPath : FileSystem::ResolveAssetPath(clipPath);
        const std::string resolvedStr = PathToUtf8(resolved);
        if (!m_Skeleton) {
            AnimationAssetHeaderInfo hdr;
            if (!PeekAnimationAssetHeader(resolved, hdr)) {
                const std::string err = "Failed reading clip header: " + resolvedStr;
                if (outError) *outError = err;
                m_StatusBanner = err;
                m_StatusIsError = true;
                return false;
            }
            LoadRigFromReference(hdr.SkeletonRef, resolvedStr);
        }
        if (!m_Skeleton) {
            if (outError) *outError = "No skeleton loaded for clip preview.";
            return false;
        }
        std::string err;
        auto runtimeClip = LoadAnimationClipResource(resolvedStr, m_Skeleton, resolvedStr, &err);
        if (!runtimeClip) {
            if (outError) *outError = err.empty() ? "Failed loading clip for preview." : err;
            m_StatusBanner = err.empty() ? "Failed loading clip for preview" : err;
            m_StatusIsError = true;
            return false;
        }
        AnimationClipDefinition defMeta;
        defMeta.Name = runtimeClip->GetName().empty()
            ? StripAssetExtension(PathToUtf8(resolved.filename()))
            : runtimeClip->GetName();
        defMeta.Duration = runtimeClip->GetDuration();
        defMeta.FrameRate = runtimeClip->GetTicksPerSecond() > 0.0f ? runtimeClip->GetTicksPerSecond() : 30.0f;
        defMeta.SkeletonRef = m_SkeletonPath.empty() ? std::string{} : ToPreferredAssetRef(m_SkeletonPath);
        defMeta.CompatibilitySignature = m_RigSignature;

        std::shared_ptr<const CompiledControllerProgram> prog;
        std::shared_ptr<Animator> anim;
        BuildSingleClipPreviewProgramAndAnimator(
            defMeta, m_Skeleton, m_SkeletonDef, m_SkeletonPath, runtimeClip, m_Looping, prog, anim);
        if (!anim) {
            if (outError) *outError = "Failed creating preview animator for clip.";
            return false;
        }

        m_InPlacePreviewClipPath = resolved;
        m_InPlacePreviewClipName = defMeta.Name;
        m_InPlacePreviewClipDef = std::move(defMeta);
        m_InPlacePreviewClipRuntime = std::move(runtimeClip);
        m_InPlacePreviewProgram = std::move(prog);
        m_InPlacePreviewAnimator = std::move(anim);
        m_PreviewTimeSeconds = 0.0f;
        m_Playing = true;

        if (m_PreviewScene && m_PreviewActor && m_PreviewActor.HasComponent<AnimatorComponent>()) {
            auto& ac = m_PreviewActor.GetComponent<AnimatorComponent>();
            ac.AnimatorInstance = m_InPlacePreviewAnimator;
            ac.AnimatorInstance->Reset();
            ac.AnimatorInstance->Update(0.0f);
            ac.HasPresentationHistory = false;
            ++ac.ExecutedPoseEvalCount;
        }
        m_StatusBanner = "Previewing: " + m_InPlacePreviewClipName;
        m_StatusIsError = false;
        return true;
    }

    bool AnimationStudioPanel::RenameCompatibleAsset(const std::filesystem::path& assetPath,
                                                     const std::string& newStemName,
                                                     std::string* outError) {
        auto fail = [&](const std::string& msg) {
            if (outError) *outError = msg;
            m_StatusBanner = msg;
            m_StatusIsError = true;
            return false;
        };
        if (assetPath.empty() || !std::filesystem::exists(assetPath)) {
            return fail("Asset file does not exist.");
        }
        if (newStemName.empty() || newStemName.find_first_of("/\\:*?\"<>|") != std::string::npos) {
            return fail("Invalid asset name.");
        }
        const std::filesystem::path ext = assetPath.extension().empty()
            ? std::filesystem::path(".kiteasset")
            : assetPath.extension();
        const std::filesystem::path targetPath = assetPath.parent_path() / (newStemName + PathToUtf8(ext));
        if (PathsReferToSameFile(assetPath, targetPath)) {
            return true;
        }
        std::error_code ec;
        if (std::filesystem::exists(targetPath, ec)) {
            return fail("An asset with that name already exists.");
        }
        std::filesystem::rename(assetPath, targetPath, ec);
        if (ec) {
            return fail("Failed renaming asset: " + ec.message());
        }
        const std::filesystem::path oldMeta = PathFromUtf8(PathToUtf8(assetPath) + ".meta");
        const std::filesystem::path newMeta = PathFromUtf8(PathToUtf8(targetPath) + ".meta");
        std::error_code metaEc;
        if (std::filesystem::exists(oldMeta, metaEc)) {
            std::filesystem::rename(oldMeta, newMeta, metaEc);
        }

        if (PathsReferToSameFile(m_MontagePath, assetPath)) {
            m_MontagePath = targetPath;
        }
        if (PathsReferToSameFile(m_InPlacePreviewClipPath, assetPath)) {
            m_InPlacePreviewClipPath = targetPath;
        }
        if (!m_ClipDoc.GetFilePath().empty() && PathsReferToSameFile(PathFromUtf8(m_ClipDoc.GetFilePath()), assetPath)) {
            if (!m_ClipDoc.IsDirty()) {
                m_ClipDoc.OpenClip(PathToUtf8(targetPath));
            }
        }
        if (!m_ControllerDoc.GetFilePath().empty() && PathsReferToSameFile(PathFromUtf8(m_ControllerDoc.GetFilePath()), assetPath)) {
            if (!m_ControllerDoc.IsDirty()) {
                m_ControllerDoc.OpenController(PathToUtf8(targetPath));
            }
        }
        if (PathsReferToSameFile(m_PreviewMeshPath, assetPath)) {
            m_PreviewMeshPath = targetPath;
        }

        RefreshCompatibleAssets();
        if (m_OnPublished) m_OnPublished(targetPath);
        m_StatusBanner = "Renamed to: " + PathToUtf8(targetPath.filename());
        m_StatusIsError = false;
        return true;
    }

    bool AnimationStudioPanel::DeleteCompatibleAsset(const std::filesystem::path& assetPath,
                                                     std::string* outError) {
        auto fail = [&](const std::string& msg) {
            if (outError) *outError = msg;
            m_StatusBanner = msg;
            m_StatusIsError = true;
            return false;
        };
        if (assetPath.empty() || !std::filesystem::exists(assetPath)) {
            return fail("Asset file does not exist.");
        }
        if (!m_SkeletonPath.empty() && PathsReferToSameFile(m_SkeletonPath, assetPath)) {
            return fail("Cannot delete the active Skeleton asset.");
        }
        if (!m_PreviewMeshPath.empty() && PathsReferToSameFile(m_PreviewMeshPath, assetPath)) {
            return fail("Cannot delete the active preview SkeletalMesh.");
        }

        std::error_code ec;
        if (!std::filesystem::remove(assetPath, ec) || ec) {
            return fail("Failed deleting asset: " + ec.message());
        }
        const std::filesystem::path metaPath = PathFromUtf8(PathToUtf8(assetPath) + ".meta");
        std::error_code metaEc;
        if (std::filesystem::exists(metaPath, metaEc)) {
            std::filesystem::remove(metaPath, metaEc);
        }

        if (PathsReferToSameFile(m_InPlacePreviewClipPath, assetPath)) {
            ClearInPlacePreview();
        }
        if (PathsReferToSameFile(m_MontagePath, assetPath)) {
            m_MontagePath.clear();
            m_HasExplicitMontageDoc = false;
            m_MontageDirty = false;
            m_MontageUndoStack.clear();
            m_MontageRedoStack.clear();
            ClearMontagePreviewCache();
            if (m_Mode == AnimationStudioMode::Montage) {
                SetMode(AnimationStudioMode::Clip);
            }
        }
        if (!m_ClipDoc.GetFilePath().empty() && PathsReferToSameFile(PathFromUtf8(m_ClipDoc.GetFilePath()), assetPath)) {
            m_ClipDoc.NewClip("NewClip");
            m_HasExplicitClipDoc = false;
            m_ClipPreviewRev = 0;
        }
        if (!m_ControllerDoc.GetFilePath().empty() && PathsReferToSameFile(PathFromUtf8(m_ControllerDoc.GetFilePath()), assetPath)) {
            m_ControllerDoc.NewController("NewController");
            m_HasExplicitControllerDoc = false;
            m_ControllerCompiledRev = 0;
        }

        RefreshCompatibleAssets();
        if (m_OnPublished) m_OnPublished(assetPath);
        m_StatusBanner = "Deleted: " + PathToUtf8(assetPath.filename());
        m_StatusIsError = false;
        return true;
    }

    void AnimationStudioPanel::RenderAssetShelfPane(float width, float height) {
        const ImVec2 panePos = ImGui::GetCursorScreenPos();
        constexpr float kHeaderH = 34.0f;
        constexpr float kFooterH = 74.0f;

        ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0, 0, 0, 0));
        ImGui::BeginChild("##AnimCharacterAssetShelf", ImVec2(width, height), false,
                          ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
        ImDrawList* dl = ImGui::GetWindowDrawList();
        DrawStudioPaneShell(dl, panePos, ImVec2(panePos.x + width, panePos.y + height), kHeaderH);

        ImFont* boldFont = ImGuiLayer::GetBoldFont() ? ImGuiLayer::GetBoldFont() : ImGui::GetFont();
        const float fontSize = ImGui::GetFontSize();
        const char* hdr = "Character Assets";
        const ImVec2 hSz = boldFont->CalcTextSizeA(fontSize, FLT_MAX, -1.0f, hdr);
        dl->AddText(boldFont, fontSize, ImVec2(panePos.x + 10.0f, panePos.y + (kHeaderH - hSz.y) * 0.5f),
                    EditorTheme::ToU32(EditorTheme::TextPrimary), hdr);

        ImGui::SetCursorPos(ImVec2(width - 30.0f, (kHeaderH - 22.0f) * 0.5f));
        if (EditorWidgets::HudIconButton("##ShelfRefreshBtn", KITE_ICON_REFRESH, false,
                                         "Rescan compatible rig assets", {}, ImVec2(22.0f, 22.0f))) {
            RefreshCompatibleAssets();
        }

        // Search box
        ImGui::SetCursorPos(ImVec2(8.0f, kHeaderH + 8.0f));
        EditorWidgets::SearchInput("##AnimShelfSearch", m_AssetShelfSearchBuf, sizeof(m_AssetShelfSearchBuf),
                                   "Filter assets...", std::max(64.0f, width - 16.0f));
        const std::string filterLower = LowercaseCopy(m_AssetShelfSearchBuf);

        // Scrollable asset groups
        const float scrollTop = kHeaderH + 38.0f;
        const float scrollH = std::max(40.0f, height - scrollTop - kFooterH - 6.0f);
        ImGui::SetCursorPos(ImVec2(6.0f, scrollTop));
        ImGui::BeginChild("##AnimShelfScroll", ImVec2(std::max(48.0f, width - 12.0f), scrollH), false);

        if (!m_Skeleton) {
            ImGui::Spacing();
            ImGui::TextWrapped("Open a Skeleton or SkeletalMesh to browse compatible assets.");
        } else {
            // Precompute normalized comparison keys once per frame (zero filesystem syscalls per row).
            const std::string activeMeshKey = NormalizePathKeyFast(m_PreviewMeshPath);
            const std::string previewClipKey = NormalizePathKeyFast(m_InPlacePreviewClipPath);
            const std::string editClipKey = (m_HasExplicitClipDoc && !m_ClipDoc.GetFilePath().empty())
                ? NormalizePathKeyFast(PathFromUtf8(m_ClipDoc.GetFilePath())) : std::string{};
            const std::string activeMontageKey = m_HasExplicitMontageDoc
                ? NormalizePathKeyFast(m_MontagePath) : std::string{};
            const std::string activeCtrlKey = (m_HasExplicitControllerDoc && !m_ControllerDoc.GetFilePath().empty())
                ? NormalizePathKeyFast(PathFromUtf8(m_ControllerDoc.GetFilePath())) : std::string{};

            // --- Meshes ---
            if (ImGui::CollapsingHeader(("Meshes (" + std::to_string(m_CompatibleMeshPaths.size()) + ")").c_str(),
                                        ImGuiTreeNodeFlags_DefaultOpen)) {
                if (m_CompatibleMeshPaths.empty()) {
                    ImGui::TextDisabled("  (none found)");
                }
                for (const auto& p : m_CompatibleMeshPaths) {
                    if (!MatchesSearch(p, filterLower)) continue;
                    const std::string label = StripAssetExtension(PathToUtf8(p.filename()));
                    const bool active = !activeMeshKey.empty() && NormalizePathKeyFast(p) == activeMeshKey;
                    if (ImGui::Selectable((std::string(KITE_ICON_BOX " ") + label + "##mesh_" + label).c_str(), active)) {
                        SetPreviewMeshPath(p);
                    }
                }
            }

            auto drawShelfItemContextMenu = [&](const std::filesystem::path& itemPath, const std::string& stemLabel) {
                if (!ImGui::BeginPopupContextItem()) return;
                ImGui::TextColored(EditorTheme::TextSecondary, "%s", stemLabel.c_str());
                ImGui::Separator();
                if (ImGui::MenuItem("Open / Edit")) {
                    ClearInPlacePreview();
                    OpenAsset(itemPath);
                }
                if (ImGui::MenuItem("Rename...")) {
                    m_ShelfModalAssetPath = itemPath;
                    std::snprintf(m_ShelfRenameBuf, sizeof(m_ShelfRenameBuf), "%s", stemLabel.c_str());
                    m_RequestOpenShelfRename = true;
                }
                if (ImGui::MenuItem("Delete...")) {
                    m_ShelfModalAssetPath = itemPath;
                    m_RequestOpenShelfDelete = true;
                }
                ImGui::EndPopup();
            };

            // --- Clips ---
            {
                const std::string hdrLabel = "Clips (" + std::to_string(m_CompatibleClipPaths.size()) + ")###ShelfClips";
                const bool open = ImGui::CollapsingHeader(hdrLabel.c_str(), ImGuiTreeNodeFlags_DefaultOpen | ImGuiTreeNodeFlags_AllowOverlap);
                ImGui::SameLine(std::max(90.0f, ImGui::GetContentRegionMax().x - 22.0f));
                if (ImGui::SmallButton("+##NewClipShelf")) {
                    ClearInPlacePreview();
                    NewClipDocument("NewClip");
                }
                if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("New Animation Clip");
                if (open) {
                    if (m_CompatibleClipPaths.empty()) {
                        ImGui::TextDisabled("  (no clips)");
                    }
                    for (const auto& p : m_CompatibleClipPaths) {
                        if (!MatchesSearch(p, filterLower)) continue;
                        const std::string label = StripAssetExtension(PathToUtf8(p.filename()));
                        const std::string pKey = NormalizePathKeyFast(p);
                        const bool isPreviewed = !previewClipKey.empty() && pKey == previewClipKey;
                        const bool isEditing = !editClipKey.empty() && pKey == editClipKey;
                        const std::string itemLbl = (isPreviewed ? (std::string(KITE_ICON_PLAY " ") + label) : (std::string(KITE_ICON_FILM " ") + label))
                                                    + "##clip_" + PathToUtf8(p);
                        if (ImGui::Selectable(itemLbl.c_str(), isEditing || isPreviewed, ImGuiSelectableFlags_AllowDoubleClick)) {
                            if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
                                ClearInPlacePreview();
                                OpenAsset(p);
                            } else {
                                PreviewClipInPlace(p);
                            }
                        }
                        drawShelfItemContextMenu(p, label);
                        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) {
                            ImGui::SetTooltip("%s\nClick: Preview  |  Double-click: Edit  |  Right-click: Manage", label.c_str());
                        }
                        if (ImGui::BeginDragDropSource(ImGuiDragDropFlags_SourceAllowNullID)) {
                            const std::string payloadPath = PathToUtf8(p);
                            ImGui::SetDragDropPayload("ANIM_SHELF_CLIP_PATH", payloadPath.c_str(), payloadPath.size() + 1);
                            ImGui::TextUnformatted(label.c_str());
                            ImGui::EndDragDropSource();
                        }
                    }
                }
            }

            // --- Montages ---
            {
                const std::string hdrLabel = "Montages (" + std::to_string(m_CompatibleMontagePaths.size()) + ")###ShelfMontages";
                const bool open = ImGui::CollapsingHeader(hdrLabel.c_str(), ImGuiTreeNodeFlags_DefaultOpen | ImGuiTreeNodeFlags_AllowOverlap);
                ImGui::SameLine(std::max(90.0f, ImGui::GetContentRegionMax().x - 22.0f));
                if (ImGui::SmallButton("+##NewMontageShelf")) {
                    ClearInPlacePreview();
                    NewMontageDocument("NewMontage");
                    SetMode(AnimationStudioMode::Montage);
                }
                if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("New Animation Montage");
                if (open) {
                    if (m_CompatibleMontagePaths.empty()) {
                        ImGui::TextDisabled("  (no montages)");
                    }
                    for (const auto& p : m_CompatibleMontagePaths) {
                        if (!MatchesSearch(p, filterLower)) continue;
                        const std::string label = StripAssetExtension(PathToUtf8(p.filename()));
                        const bool active = !activeMontageKey.empty() && NormalizePathKeyFast(p) == activeMontageKey;
                        if (ImGui::Selectable((std::string(KITE_ICON_LIST " ") + label + "##mnt_" + PathToUtf8(p)).c_str(), active)) {
                            ClearInPlacePreview();
                            OpenAsset(p);
                        }
                        drawShelfItemContextMenu(p, label);
                    }
                }
            }

            // --- Controllers ---
            {
                const std::string hdrLabel = "Controllers (" + std::to_string(m_CompatibleControllerPaths.size()) + ")###ShelfCtrls";
                const bool open = ImGui::CollapsingHeader(hdrLabel.c_str(), ImGuiTreeNodeFlags_DefaultOpen | ImGuiTreeNodeFlags_AllowOverlap);
                ImGui::SameLine(std::max(90.0f, ImGui::GetContentRegionMax().x - 22.0f));
                if (ImGui::SmallButton("+##NewCtrlShelf")) {
                    ClearInPlacePreview();
                    NewControllerDocument("NewController");
                }
                if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("New Animator Controller");
                if (open) {
                    if (m_CompatibleControllerPaths.empty()) {
                        ImGui::TextDisabled("  (no controllers)");
                    }
                    for (const auto& p : m_CompatibleControllerPaths) {
                        if (!MatchesSearch(p, filterLower)) continue;
                        const std::string label = StripAssetExtension(PathToUtf8(p.filename()));
                        const bool active = !activeCtrlKey.empty() && NormalizePathKeyFast(p) == activeCtrlKey;
                        if (ImGui::Selectable((std::string(KITE_ICON_ACTIVITY " ") + label + "##ctrl_" + PathToUtf8(p)).c_str(), active)) {
                            ClearInPlacePreview();
                            OpenAsset(p);
                        }
                        drawShelfItemContextMenu(p, label);
                    }
                }
            }
        }

        ImGui::EndChild();

        // Bottom pinned Related Tools footer
        const float footerY = height - kFooterH;
        dl->AddLine(ImVec2(panePos.x + 1.0f, panePos.y + footerY),
                    ImVec2(panePos.x + width - 1.0f, panePos.y + footerY),
                    EditorTheme::ToU32(EditorTheme::BorderSubtle), 1.0f);
        ImGui::SetCursorPos(ImVec2(10.0f, footerY + 6.0f));
        ImGui::TextColored(EditorTheme::TextMuted, "Related Tools");

        const float btnW = std::max(48.0f, width - 20.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 4.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.0f);
        ImGui::PushStyleColor(ImGuiCol_Button, EditorTheme::BgElevated);
        ImGui::PushStyleColor(ImGuiCol_Border, EditorTheme::BorderSubtle);

        ImGui::SetCursorPos(ImVec2(10.0f, footerY + 24.0f));
        if (ImGui::Button("Control Rig Studio", ImVec2(btnW, 21.0f))) {
            if (m_OnOpenControlRig) m_OnOpenControlRig(m_SkeletonPath);
        }
        ImGui::SetCursorPos(ImVec2(10.0f, footerY + 48.0f));
        if (ImGui::Button("Retarget Tool", ImVec2(btnW, 21.0f))) {
            if (m_OnOpenRetarget) m_OnOpenRetarget(m_SkeletonPath);
        }

        ImGui::PopStyleColor(2);
        ImGui::PopStyleVar(2);

        if (m_RequestOpenShelfRename) {
            ImGui::OpenPopup("##AnimShelfRenameModal");
            m_RequestOpenShelfRename = false;
        }
        if (ImGui::BeginPopupModal("##AnimShelfRenameModal", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
            ImGui::Text("Rename Asset");
            ImGui::Spacing();
            const bool enterPressed = ImGui::InputText("##ShelfRenameInput", m_ShelfRenameBuf, sizeof(m_ShelfRenameBuf),
                                                       ImGuiInputTextFlags_EnterReturnsTrue);
            ImGui::Spacing();
            if (ImGui::Button("Rename", ImVec2(90.0f, 0.0f)) || enterPressed) {
                RenameCompatibleAsset(m_ShelfModalAssetPath, m_ShelfRenameBuf);
                ImGui::CloseCurrentPopup();
            }
            ImGui::SameLine();
            if (ImGui::Button("Cancel", ImVec2(90.0f, 0.0f))) {
                ImGui::CloseCurrentPopup();
            }
            ImGui::EndPopup();
        }

        if (m_RequestOpenShelfDelete) {
            ImGui::OpenPopup("##AnimShelfDeleteModal");
            m_RequestOpenShelfDelete = false;
        }
        if (ImGui::BeginPopupModal("##AnimShelfDeleteModal", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
            ImGui::Text("Delete '%s' from disk?", PathToUtf8(m_ShelfModalAssetPath.filename()).c_str());
            ImGui::TextColored(EditorTheme::WarningAmber, "This action cannot be undone.");
            ImGui::Spacing();
            ImGui::PushStyleColor(ImGuiCol_Button, EditorTheme::StopRed);
            if (ImGui::Button("Delete", ImVec2(90.0f, 0.0f))) {
                DeleteCompatibleAsset(m_ShelfModalAssetPath);
                ImGui::CloseCurrentPopup();
            }
            ImGui::PopStyleColor();
            ImGui::SameLine();
            if (ImGui::Button("Cancel", ImVec2(90.0f, 0.0f))) {
                ImGui::CloseCurrentPopup();
            }
            ImGui::EndPopup();
        }

        ImGui::EndChild();
        ImGui::PopStyleColor();
    }

} // namespace Kite
