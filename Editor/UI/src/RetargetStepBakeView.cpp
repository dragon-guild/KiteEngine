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
#include <Kite/RetargetToolPanel.hpp>

namespace Kite {
using namespace Kite::AnimationStudioInternal;

namespace {

    bool DrawRootBoneComboRT(const char* id, std::string& ioName, const Skeleton* skel) {
        bool changed = false;
        const char* preview = ioName.empty() ? "<none>" : ioName.c_str();
        if (ImGui::BeginCombo(id, preview)) {
            if (skel) {
                for (const auto& b : skel->GetBones()) {
                    if (ImGui::Selectable(b.Name.c_str(), ioName == b.Name)) {
                        ioName = b.Name;
                        changed = true;
                    }
                }
            }
            ImGui::EndCombo();
        }
        return changed;
    }

} // namespace

    bool RetargetToolPanel::UpdateSettings(const std::string& sourceRootBone,
                                           const std::string& targetRootBone,
                                           const glm::quat& basisRotation,
                                           RetargetTransformStrictness strictness,
                                           RetargetRootTranslationPolicy rootPolicy,
                                           float rootTranslationScale,
                                           uint32_t sampleRate,
                                           bool useExplicitRefPoses,
                                           std::string* outError) {
        const bool ok = m_Document.Modify("Update Retarget Settings", [&](AnimationRetargetProfileDefinition& prof) {
            prof.SourceRootBoneName = sourceRootBone;
            prof.TargetRootBoneName = targetRootBone;
            prof.SourceToTargetBasisRotation = basisRotation;
            prof.TransformStrictness = strictness;
            prof.RootTranslationPolicy = rootPolicy;
            prof.RootTranslationScale = rootTranslationScale;
            prof.SampleRate = std::max(1u, sampleRate);
            prof.UseExplicitReferencePoses = useExplicitRefPoses;
            return true;
        }, outError);
        if (ok) RefreshAfterUndoRedo();
        return ok;
    }

    RetargetBakeResult RetargetToolPanel::BakeTargetClip(const std::filesystem::path& outputPath,
                                                         const std::string& outputClipName,
                                                         std::string* outError) {
        if (outError) outError->clear();
        RetargetBakeResult failRes;
        if (!m_SourceSkeleton || !m_TargetSkeleton || !m_SourceClipRuntime) {
            failRes.Errors.push_back("Assign Source Skeleton, Target Skeleton, and Source Clip before baking.");
            if (outError) *outError = failRes.Errors.front();
            m_StatusMessage = failRes.Errors.front();
            m_StatusIsError = true;
            return failRes;
        }
        if (outputPath.empty()) {
            failRes.Errors.push_back("Output clip path cannot be empty.");
            if (outError) *outError = failRes.Errors.front();
            return failRes;
        }

        RetargetBakeOptions opts;
        opts.OutputClipName = !outputClipName.empty()
            ? outputClipName
            : (m_SourceClipDef.Name.empty() ? PathToUtf8(outputPath.stem()) : m_SourceClipDef.Name + "_Retargeted");
        opts.SourceClipRef = ToPreferredAssetRef(m_SourceClipPath);
        opts.SourceSkeletonRef = ToPreferredAssetRef(m_SourceSkeletonPath);
        opts.TargetSkeletonRef = ToPreferredAssetRef(m_TargetSkeletonPath);
        if (!m_Document.GetFilePath().empty()) {
            opts.RetargetProfileRef = ToPreferredAssetRef(PathFromUtf8(m_Document.GetFilePath()));
        }

        const std::filesystem::path absOut = outputPath.is_absolute() ? outputPath : (FileSystem::GetAssetDirectory() / outputPath);
        std::error_code ec;
        if (absOut.has_parent_path()) std::filesystem::create_directories(absOut.parent_path(), ec);
        RetargetBakeResult res = m_Document.BakeAndPublish(
            PathToUtf8(absOut), m_SourceClipDef, m_SourceSkeletonDef, m_TargetSkeletonDef, opts);
        if (!res.Success) {
            const std::string msg = res.Errors.empty() ? "Retarget bake failed." : res.Errors.front();
            if (outError) *outError = msg;
            m_StatusMessage = msg;
            m_StatusIsError = true;
            return res;
        }

        m_LastBakedClipPath = absOut;
        std::snprintf(m_BakeOutputPathBuf, sizeof(m_BakeOutputPathBuf), "%s", PathToUtf8(absOut).c_str());
        AssetManager::GetOrCreateMetadata(absOut);
        if (m_OnPublished) m_OnPublished(absOut);
        m_StatusMessage = "Baked Retarget Clip: " + opts.OutputClipName;
        m_StatusIsError = false;
        return res;
    }

    std::vector<RetargetBatchClipResult> RetargetToolPanel::BatchBakeClips(
        const std::vector<std::filesystem::path>& sourceClips,
        const std::filesystem::path& outputDir,
        const std::string& nameSuffix) {
        m_LastBatchResults.clear();
        std::error_code ec;
        if (!outputDir.empty()) std::filesystem::create_directories(outputDir, ec);

        for (const auto& clipPath : sourceClips) {
            RetargetBatchClipResult item;
            item.SourceClipPath = clipPath;
            AnimationClipDefinition srcDef;
            std::string err;
            if (!AnimationAssetCodec::LoadAnimationClip(PathToUtf8(clipPath), srcDef, &err)) {
                item.Success = false;
                item.Message = err.empty() ? "Failed loading source clip" : err;
                m_LastBatchResults.push_back(std::move(item));
                continue;
            }
            const std::string outName = (srcDef.Name.empty() ? PathToUtf8(clipPath.stem()) : srcDef.Name) + nameSuffix;
            const std::filesystem::path outPath = outputDir / (outName + ".kiteasset");
            item.OutputClipPath = outPath;

            RetargetBakeOptions opts;
            opts.OutputClipName = outName;
            opts.SourceClipRef = ToPreferredAssetRef(clipPath);
            opts.SourceSkeletonRef = ToPreferredAssetRef(m_SourceSkeletonPath);
            opts.TargetSkeletonRef = ToPreferredAssetRef(m_TargetSkeletonPath);
            if (!m_Document.GetFilePath().empty()) {
                opts.RetargetProfileRef = ToPreferredAssetRef(PathFromUtf8(m_Document.GetFilePath()));
            }
            const RetargetBakeResult res = m_Document.BakeAndPublish(
                PathToUtf8(outPath), srcDef, m_SourceSkeletonDef, m_TargetSkeletonDef, opts);
            item.Success = res.Success;
            item.Message = res.Success ? "Baked OK" : (res.Errors.empty() ? "Bake failed" : res.Errors.front());
            if (res.Success) {
                AssetManager::GetOrCreateMetadata(outPath);
                m_LastBakedClipPath = outPath;
                if (m_OnPublished) m_OnPublished(outPath);
            }
            m_LastBatchResults.push_back(std::move(item));
        }

        size_t okCount = 0;
        for (const auto& r : m_LastBatchResults) {
            if (r.Success) ++okCount;
        }
        m_StatusMessage = "Batch bake finished: " + std::to_string(okCount) + "/" +
                          std::to_string(m_LastBatchResults.size()) + " clips succeeded.";
        m_StatusIsError = (okCount != m_LastBatchResults.size());
        return m_LastBatchResults;
    }

    bool RetargetToolPanel::OpenBakedClipInAnimationStudio(std::string* outError) {
        if (m_LastBakedClipPath.empty() || !FileSystem::Exists(m_LastBakedClipPath)) {
            const std::string msg = "No baked clip available to open.";
            if (outError) *outError = msg;
            m_StatusMessage = msg;
            m_StatusIsError = true;
            return false;
        }
        if (m_OnOpenClipInAnimationStudio) {
            m_OnOpenClipInAnimationStudio(m_LastBakedClipPath);
            return true;
        }
        return false;
    }

    void RetargetToolPanel::RenderStepBakeView(float width, float height) {
        const ImVec2 panePos = ImGui::GetCursorScreenPos();
        constexpr float kHeaderH = 30.0f;
        ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0, 0, 0, 0));
        ImGui::BeginChild("##RTStep3BakePane", ImVec2(width, height), false);
        DrawStudioPaneShell(ImGui::GetWindowDrawList(), panePos, ImVec2(panePos.x + width, panePos.y + height), kHeaderH);

        ImFont* boldFont = ImGuiLayer::GetBoldFont() ? ImGuiLayer::GetBoldFont() : ImGui::GetFont();
        ImGui::GetWindowDrawList()->AddText(
            boldFont, ImGui::GetFontSize(), ImVec2(panePos.x + 10.0f, panePos.y + 7.0f),
            EditorTheme::ToU32(EditorTheme::TextPrimary), "Step 3 — Preview & Bake");

        ImGui::SetCursorPos(ImVec2(10.0f, kHeaderH + 8.0f));
        ImGui::BeginChild("##RTStep3Scroll", ImVec2(std::max(40.0f, width - 20.0f), std::max(40.0f, height - kHeaderH - 16.0f)), false);

        const auto& def = m_Document.GetDefinition();

        // Retarget Settings Card
        if (EditorWidgets::BeginComponentCardSvg("RTSettingsCard", "Retarget Settings", EditorIconId::Settings, true)) {
            std::string srcRoot = def.SourceRootBoneName;
            std::string tgtRoot = def.TargetRootBoneName;
            int strictIdx = static_cast<int>(def.TransformStrictness);
            int rootPolicyIdx = static_cast<int>(def.RootTranslationPolicy);
            float rootScale = def.RootTranslationScale;
            int sampleRate = static_cast<int>(def.SampleRate);
            bool dirty = false;

            if (EditorWidgets::BeginPropertyGrid("##RTSettingsGrid", 0.42f)) {
                EditorWidgets::PropertyRow("Source Root");
                dirty |= DrawRootBoneComboRT("##RTSrcRoot", srcRoot, m_SourceSkeleton.get());
                EditorWidgets::PropertyRow("Target Root");
                dirty |= DrawRootBoneComboRT("##RTTgtRoot", tgtRoot, m_TargetSkeleton.get());

                static const char* kRootPolicies[] = { "InPlace", "TransferScaled", "TransferProportional" };
                EditorWidgets::PropertyRow("Root Policy");
                dirty |= ImGui::Combo("##RTRootPol", &rootPolicyIdx, kRootPolicies, 3);

                EditorWidgets::PropertyRow("Root Scale");
                dirty |= ImGui::DragFloat("##RTRootScale", &rootScale, 0.02f, 0.0f, 10.0f, "%.2f");

                static const char* kStrictness[] = { "StrictRotationOnly", "PreserveTargetOffsets" };
                EditorWidgets::PropertyRow("Strictness");
                dirty |= ImGui::Combo("##RTStrict", &strictIdx, kStrictness, 2);

                EditorWidgets::PropertyRow("Sample Rate");
                dirty |= ImGui::DragInt("##RTSampleRate", &sampleRate, 1, 1, 240);
                EditorWidgets::EndPropertyGrid();
            }
            if (dirty) {
                UpdateSettings(srcRoot, tgtRoot, def.SourceToTargetBasisRotation,
                               static_cast<RetargetTransformStrictness>(strictIdx),
                               static_cast<RetargetRootTranslationPolicy>(rootPolicyIdx),
                               rootScale, static_cast<uint32_t>(std::max(1, sampleRate)),
                               def.UseExplicitReferencePoses);
            }
            if (ImGui::SmallButton("Re-Evaluate Preview##RTReeval")) {
                EvaluateRetargetPreview();
                UpdatePreviewPoses(m_PreviewTimeSeconds, m_SourcePreviewTimeSeconds);
            }
            EditorWidgets::EndComponentCard();
        }

        ImGui::Spacing();

        // Diagnostics Checklist Card
        const auto& errs = GetBakeErrors();
        const auto& diags = GetBakeDiagnostics();
        if (EditorWidgets::BeginComponentCardSvg("RTDiagCard", "Diagnostics", EditorIconId::Sparkles, !errs.empty())) {
            if (errs.empty() && diags.empty()) {
                ImGui::TextColored(EditorTheme::PlayGreen, "Ready to bake (no errors or warnings).");
            }
            for (const auto& e : errs) ImGui::TextColored(EditorTheme::ErrorRed, "[ERR] %s", e.c_str());
            for (const auto& d : diags) ImGui::TextColored(EditorTheme::WarningAmber, "[INFO] %s", d.c_str());
            EditorWidgets::EndComponentCard();
        }

        ImGui::Spacing();

        // Single Clip Bake Card
        if (EditorWidgets::BeginComponentCardSvg("RTSingleBakeCard", "Single Clip Bake", EditorIconId::Save, true)) {
            ImGui::TextUnformatted("Output Clip Name");
            ImGui::SetNextItemWidth(-1.0f);
            ImGui::InputText("##RTBakeName", m_BakeOutputNameBuf, sizeof(m_BakeOutputNameBuf));
            ImGui::TextUnformatted("Output Path");
            ImGui::SetNextItemWidth(-1.0f);
            ImGui::InputTextWithHint("##RTBakePath", "Optional .kiteasset path...", m_BakeOutputPathBuf, sizeof(m_BakeOutputPathBuf));
            ImGui::Spacing();

            if (EditorWidgets::AccentButton("Bake Target Clip##RTBakeSingle", EditorTheme::AccentPrimary, ImVec2(-1.0f, 28.0f))) {
                std::filesystem::path outPath;
                if (m_BakeOutputPathBuf[0] != '\0') {
                    outPath = PathFromUtf8(m_BakeOutputPathBuf);
                } else {
                    const std::string name = m_BakeOutputNameBuf[0] != '\0'
                        ? std::string(m_BakeOutputNameBuf)
                        : (m_SourceClipDef.Name.empty() ? "RetargetedClip" : m_SourceClipDef.Name + "_Retargeted");
                    const std::filesystem::path dir = !m_TargetSkeletonPath.empty()
                        ? m_TargetSkeletonPath.parent_path()
                        : FileSystem::GetAssetDirectory();
                    outPath = dir / (name + ".kiteasset");
                }
                BakeTargetClip(outPath, m_BakeOutputNameBuf);
            }
            ImGui::BeginDisabled(m_LastBakedClipPath.empty());
            if (ImGui::Button("Open Baked Clip in Animation Studio##RTOpenAnim", ImVec2(-1.0f, 26.0f))) {
                OpenBakedClipInAnimationStudio();
            }
            ImGui::EndDisabled();
            EditorWidgets::EndComponentCard();
        }

        ImGui::Spacing();

        // Batch Bake Multiple Clips Card
        if (EditorWidgets::BeginComponentCardSvg("RTBatchBakeCard", "Batch Bake Multiple Clips", EditorIconId::Animation, true)) {
            if (ImGui::SmallButton("Select All##RTBatch")) {
                for (const auto& p : m_CompatibleSourceClipPaths) m_BatchSelectedClips.insert(PathToUtf8(p));
            }
            ImGui::SameLine(0.0f, 6.0f);
            if (ImGui::SmallButton("Select None##RTBatch")) {
                m_BatchSelectedClips.clear();
            }
            if (m_CompatibleSourceClipPaths.empty()) {
                ImGui::TextDisabled("No compatible source clips discovered.");
            } else {
                for (const auto& cp : m_CompatibleSourceClipPaths) {
                    const std::string key = PathToUtf8(cp);
                    bool checked = m_BatchSelectedClips.count(key) > 0;
                    if (ImGui::Checkbox(PathToUtf8(cp.filename()).c_str(), &checked)) {
                        if (checked) m_BatchSelectedClips.insert(key);
                        else m_BatchSelectedClips.erase(key);
                    }
                }
            }
            ImGui::TextUnformatted("Output Directory");
            ImGui::SetNextItemWidth(-1.0f);
            ImGui::InputText("##RTBatchDir", m_BatchOutputDirBuf, sizeof(m_BatchOutputDirBuf));
            ImGui::TextUnformatted("Filename Suffix");
            ImGui::SetNextItemWidth(-1.0f);
            ImGui::InputText("##RTBatchSuf", m_BatchSuffixBuf, sizeof(m_BatchSuffixBuf));

            std::vector<std::filesystem::path> selectedList;
            for (const auto& cp : m_CompatibleSourceClipPaths) {
                if (m_BatchSelectedClips.count(PathToUtf8(cp)) > 0) selectedList.push_back(cp);
            }
            char btnLabel[64];
            std::snprintf(btnLabel, sizeof(btnLabel), "Batch Bake Selected (%zu)##RTBatchGo", selectedList.size());
            ImGui::BeginDisabled(selectedList.empty() || !m_SourceSkeleton || !m_TargetSkeleton);
            if (EditorWidgets::AccentButton(btnLabel, EditorTheme::AccentPrimary, ImVec2(-1.0f, 28.0f))) {
                const std::filesystem::path outDir = (m_BatchOutputDirBuf[0] != '\0')
                    ? PathFromUtf8(m_BatchOutputDirBuf)
                    : (!m_TargetSkeletonPath.empty() ? m_TargetSkeletonPath.parent_path() : FileSystem::GetAssetDirectory());
                BatchBakeClips(selectedList, outDir, m_BatchSuffixBuf);
            }
            ImGui::EndDisabled();

            if (!m_LastBatchResults.empty()) {
                ImGui::Spacing();
                ImGui::Separator();
                for (size_t i = 0; i < m_LastBatchResults.size(); ++i) {
                    const auto& r = m_LastBatchResults[i];
                    ImGui::PushID(static_cast<int>(i));
                    ImGui::TextColored(r.Success ? EditorTheme::PlayGreen : EditorTheme::ErrorRed,
                                       "%s %s", r.Success ? "[OK]" : "[FAIL]",
                                       PathToUtf8(r.SourceClipPath.filename()).c_str());
                    if (r.Success) {
                        ImGui::SameLine(0.0f, 8.0f);
                        if (ImGui::SmallButton("Open")) {
                            m_LastBakedClipPath = r.OutputClipPath;
                            OpenBakedClipInAnimationStudio();
                        }
                    } else if (!r.Message.empty()) {
                        ImGui::TextDisabled("  %s", r.Message.c_str());
                    }
                    ImGui::PopID();
                }
            }
            EditorWidgets::EndComponentCard();
        }

        ImGui::EndChild();
        ImGui::EndChild();
        ImGui::PopStyleColor();
    }

} // namespace Kite
