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
#include <Kite/AnimationAssetCodec.hpp>
#include <Kite/AssetDSL.hpp>
#include <Kite/FileSystem.hpp>
#include <Kite/Path.hpp>
#include <algorithm>
#include <cstdio>

namespace Kite {
using namespace Kite::AnimationStudioInternal;

namespace {
    constexpr size_t kMaxMMUndoDepth = 64u;

    bool IsMotionMatchAssetKind(AssetKind k) noexcept {
        return k == AssetKind::PoseSearchSchema ||
               k == AssetKind::PoseSearchDatabase ||
               k == AssetKind::PoseSearchNormalizationSet ||
               k == AssetKind::ChooserTable ||
               k == AssetKind::MirrorDataTable;
    }
} // namespace

    void AnimationStudioPanel::PushMotionMatchUndoSnapshot() {
        if (!IsMotionMatchAssetKind(m_ActiveMMAssetKind)) return;
        MMDraftSnapshot snap;
        snap.Kind = m_ActiveMMAssetKind;
        switch (m_ActiveMMAssetKind) {
            case AssetKind::PoseSearchSchema: snap.Schema = m_SchemaDraft; break;
            case AssetKind::PoseSearchDatabase: snap.Database = m_PoseDbDraft; break;
            case AssetKind::PoseSearchNormalizationSet: snap.NormSet = m_NormSetDraft; break;
            case AssetKind::ChooserTable: snap.Chooser = m_ChooserDraft; break;
            case AssetKind::MirrorDataTable: snap.Mirror = m_MirrorDraft; break;
            default: return;
        }
        m_MMUndoStack.push_back(std::move(snap));
        if (m_MMUndoStack.size() > kMaxMMUndoDepth) {
            m_MMUndoStack.erase(m_MMUndoStack.begin());
        }
        m_MMRedoStack.clear();
    }

    bool AnimationStudioPanel::UndoMotionMatchAsset() {
        if (m_MMUndoStack.empty()) return false;
        MMDraftSnapshot cur;
        cur.Kind = m_ActiveMMAssetKind;
        switch (m_ActiveMMAssetKind) {
            case AssetKind::PoseSearchSchema: cur.Schema = m_SchemaDraft; break;
            case AssetKind::PoseSearchDatabase: cur.Database = m_PoseDbDraft; break;
            case AssetKind::PoseSearchNormalizationSet: cur.NormSet = m_NormSetDraft; break;
            case AssetKind::ChooserTable: cur.Chooser = m_ChooserDraft; break;
            case AssetKind::MirrorDataTable: cur.Mirror = m_MirrorDraft; break;
            default: return false;
        }
        m_MMRedoStack.push_back(std::move(cur));

        MMDraftSnapshot prev = std::move(m_MMUndoStack.back());
        m_MMUndoStack.pop_back();
        m_ActiveMMAssetKind = prev.Kind;
        switch (prev.Kind) {
            case AssetKind::PoseSearchSchema: m_SchemaDraft = std::move(prev.Schema); break;
            case AssetKind::PoseSearchDatabase: m_PoseDbDraft = std::move(prev.Database); break;
            case AssetKind::PoseSearchNormalizationSet: m_NormSetDraft = std::move(prev.NormSet); break;
            case AssetKind::ChooserTable: m_ChooserDraft = std::move(prev.Chooser); break;
            case AssetKind::MirrorDataTable: m_MirrorDraft = std::move(prev.Mirror); break;
            default: break;
        }
        return true;
    }

    bool AnimationStudioPanel::RedoMotionMatchAsset() {
        if (m_MMRedoStack.empty()) return false;
        MMDraftSnapshot cur;
        cur.Kind = m_ActiveMMAssetKind;
        switch (m_ActiveMMAssetKind) {
            case AssetKind::PoseSearchSchema: cur.Schema = m_SchemaDraft; break;
            case AssetKind::PoseSearchDatabase: cur.Database = m_PoseDbDraft; break;
            case AssetKind::PoseSearchNormalizationSet: cur.NormSet = m_NormSetDraft; break;
            case AssetKind::ChooserTable: cur.Chooser = m_ChooserDraft; break;
            case AssetKind::MirrorDataTable: cur.Mirror = m_MirrorDraft; break;
            default: return false;
        }
        m_MMUndoStack.push_back(std::move(cur));

        MMDraftSnapshot nxt = std::move(m_MMRedoStack.back());
        m_MMRedoStack.pop_back();
        m_ActiveMMAssetKind = nxt.Kind;
        switch (nxt.Kind) {
            case AssetKind::PoseSearchSchema: m_SchemaDraft = std::move(nxt.Schema); break;
            case AssetKind::PoseSearchDatabase: m_PoseDbDraft = std::move(nxt.Database); break;
            case AssetKind::PoseSearchNormalizationSet: m_NormSetDraft = std::move(nxt.NormSet); break;
            case AssetKind::ChooserTable: m_ChooserDraft = std::move(nxt.Chooser); break;
            case AssetKind::MirrorDataTable: m_MirrorDraft = std::move(nxt.Mirror); break;
            default: break;
        }
        return true;
    }

    bool AnimationStudioPanel::OpenMotionMatchAsset(const std::filesystem::path& path, std::string* outError) {
        if (outError) outError->clear();
        const std::filesystem::path resolved = path.is_absolute() ? path : FileSystem::ResolveAssetPath(path);
        const std::string resolvedStr = PathToUtf8(resolved);
        const AssetKind kind = AssetDSL::PeekAssetKindFromFile(resolvedStr);
        if (!IsMotionMatchAssetKind(kind)) {
            if (outError) *outError = "Not a Motion Matching asset: " + resolvedStr;
            return false;
        }

        std::string err;
        bool ok = false;
        switch (kind) {
            case AssetKind::PoseSearchSchema: {
                PoseSearchSchemaDefinition def;
                ok = AnimationAssetCodec::LoadPoseSearchSchema(resolvedStr, def, &err);
                if (ok) { m_SchemaDraft = std::move(def); m_SchemaDraftPath = resolvedStr; }
                break;
            }
            case AssetKind::PoseSearchDatabase: {
                PoseSearchDatabaseDefinition def;
                ok = AnimationAssetCodec::LoadPoseSearchDatabase(resolvedStr, def, &err);
                if (ok) { m_PoseDbDraft = std::move(def); m_PoseDbDraftPath = resolvedStr; }
                break;
            }
            case AssetKind::PoseSearchNormalizationSet: {
                PoseSearchNormalizationSetDefinition def;
                ok = AnimationAssetCodec::LoadPoseSearchNormalizationSet(resolvedStr, def, &err);
                if (ok) { m_NormSetDraft = std::move(def); m_NormSetDraftPath = resolvedStr; }
                break;
            }
            case AssetKind::ChooserTable: {
                ChooserTableDefinition def;
                ok = AnimationAssetCodec::LoadChooserTable(resolvedStr, def, &err);
                if (ok) { m_ChooserDraft = std::move(def); m_ChooserDraftPath = resolvedStr; }
                break;
            }
            case AssetKind::MirrorDataTable: {
                MirrorDataTableDefinition def;
                ok = AnimationAssetCodec::LoadMirrorDataTable(resolvedStr, def, &err);
                if (ok) { m_MirrorDraft = std::move(def); m_MirrorDraftPath = resolvedStr; }
                break;
            }
            default: break;
        }
        if (!ok) {
            if (outError) *outError = err;
            m_StatusBanner = "Failed to open Motion Matching asset: " + err;
            m_StatusIsError = true;
            return false;
        }
        m_ActiveMMAssetKind = kind;
        m_MMUndoStack.clear();
        m_MMRedoStack.clear();
        SetMode(AnimationStudioMode::Controller);
        m_StatusBanner = "Opened " + resolved.filename().string();
        m_StatusIsError = false;
        return true;
    }

    bool AnimationStudioPanel::SaveActiveMotionMatchAsset(std::string* outError) {
        if (outError) outError->clear();
        std::string err;
        bool ok = false;
        switch (m_ActiveMMAssetKind) {
            case AssetKind::PoseSearchSchema:
                ok = !m_SchemaDraftPath.empty() && AnimationAssetCodec::SavePoseSearchSchema(m_SchemaDraftPath, m_SchemaDraft, &err);
                break;
            case AssetKind::PoseSearchDatabase:
                ok = !m_PoseDbDraftPath.empty() && AnimationAssetCodec::SavePoseSearchDatabase(m_PoseDbDraftPath, m_PoseDbDraft, &err);
                break;
            case AssetKind::PoseSearchNormalizationSet:
                ok = !m_NormSetDraftPath.empty() && AnimationAssetCodec::SavePoseSearchNormalizationSet(m_NormSetDraftPath, m_NormSetDraft, &err);
                break;
            case AssetKind::ChooserTable:
                ok = !m_ChooserDraftPath.empty() && AnimationAssetCodec::SaveChooserTable(m_ChooserDraftPath, m_ChooserDraft, &err);
                break;
            case AssetKind::MirrorDataTable:
                ok = !m_MirrorDraftPath.empty() && AnimationAssetCodec::SaveMirrorDataTable(m_MirrorDraftPath, m_MirrorDraft, &err);
                break;
            default:
                err = "No Motion Matching asset is currently open";
                break;
        }
        if (!ok) {
            if (outError) *outError = err;
            m_StatusBanner = "Save failed: " + err;
            m_StatusIsError = true;
        } else {
            m_StatusBanner = "Saved Motion Matching asset";
            m_StatusIsError = false;
        }
        return ok;
    }

    std::vector<std::string> AnimationStudioPanel::ValidateActiveMotionMatchAsset() const {
        std::vector<std::string> diags;
        switch (m_ActiveMMAssetKind) {
            case AssetKind::PoseSearchSchema:
                m_SchemaDraft.Validate(&diags);
                break;
            case AssetKind::PoseSearchDatabase: {
                m_PoseDbDraft.Validate(&diags);
                if (m_PoseDbDraft.ClipRefs.empty() && m_PoseDbDraft.BlendSpaces.empty()) {
                    diags.push_back("[A016] PoseSearchDatabase has no ClipRefs or BlendSpaces");
                }
                for (size_t i = 0; i < m_PoseDbDraft.BlendSpaces.size(); ++i) {
                    const auto& bs = m_PoseDbDraft.BlendSpaces[i];
                    if (bs.Points.empty() || bs.GridSamplesX == 0u) {
                        diags.push_back("[A020] BlendSpace[" + std::to_string(i) + "] requires non-empty Points and GridSamplesX > 0");
                    }
                }
                break;
            }
            case AssetKind::PoseSearchNormalizationSet: {
                m_NormSetDraft.Validate(&diags);
                if (m_NormSetDraft.DatabaseRefs.empty()) {
                    diags.push_back("[A019] PoseSearchNormalizationSet has zero member databases");
                }
                break;
            }
            case AssetKind::ChooserTable: {
                m_ChooserDraft.Validate(&diags);
                if (m_ChooserDraft.Rows.empty() && m_ChooserDraft.FallbackAssetRef.empty()) {
                    diags.push_back("[A017] ChooserTable has no rows and no fallback asset");
                }
                break;
            }
            case AssetKind::MirrorDataTable: {
                m_MirrorDraft.Validate(&diags);
                if (m_Skeleton && m_Skeleton->IsValid()) {
                    for (const auto& pair : m_MirrorDraft.BonePairs) {
                        if (m_Skeleton->FindBoneIndex(pair.LeftBone) < 0 ||
                            m_Skeleton->FindBoneIndex(pair.RightBone) < 0) {
                            diags.push_back("[A018] Unknown bone pair: " + pair.LeftBone + " <-> " + pair.RightBone);
                        }
                    }
                }
                break;
            }
            default:
                break;
        }
        return diags;
    }

    void AnimationStudioPanel::RenderActiveMotionMatchAssetEditor() {
        if (!IsMotionMatchAssetKind(m_ActiveMMAssetKind)) return;
        if (!EditorWidgets::BeginComponentCardSvg("MMAssetEditorCard", "Motion Matching Asset Editor", EditorIconId::Grid, true)) {
            return;
        }
        if (ImGui::SmallButton("Undo##MMUndo") && !m_MMUndoStack.empty()) UndoMotionMatchAsset();
        ImGui::SameLine(0.0f, 4.0f);
        if (ImGui::SmallButton("Redo##MMRedo") && !m_MMRedoStack.empty()) RedoMotionMatchAsset();
        ImGui::SameLine(0.0f, 8.0f);
        if (ImGui::SmallButton("Save Asset##MMSaveActive")) SaveActiveMotionMatchAsset();

        const auto diags = ValidateActiveMotionMatchAsset();
        if (diags.empty()) {
            ImGui::SameLine(0.0f, 10.0f);
            ImGui::TextColored(EditorTheme::PlayGreen, "Lint: 0 issues");
        } else {
            for (const auto& d : diags) {
                ImGui::TextColored(EditorTheme::ErrorRed, "%s", d.c_str());
            }
        }

        if (m_ActiveMMAssetKind == AssetKind::PoseSearchDatabase) {
            auto editStr = [&](const char* label, std::string& val) {
                char buf[256]{};
                std::snprintf(buf, sizeof(buf), "%s", val.c_str());
                if (ImGui::InputText(label, buf, sizeof(buf))) {
                    PushMotionMatchUndoSnapshot();
                    val = buf;
                }
            };
            editStr("Schema Ref##PSDBSch", m_PoseDbDraft.SchemaRef);
            editStr("NormalizationSet Ref##PSDBNorm", m_PoseDbDraft.NormalizationSetRef);
            editStr("MirrorDataTable Ref##PSDBMir", m_PoseDbDraft.MirrorDataTableRef);
            int idxMode = static_cast<int>(m_PoseDbDraft.IndexMode);
            static const char* kIdxModes[] = { "KDTree", "PCA_PQ" };
            if (ImGui::Combo("Index Mode##PSDBIdx", &idxMode, kIdxModes, 2)) {
                PushMotionMatchUndoSnapshot();
                m_PoseDbDraft.IndexMode = static_cast<PoseSearchIndexMode>(idxMode);
            }
            float contBias = m_PoseDbDraft.ContinuingPoseBias;
            if (ImGui::DragFloat("Continuing Bias##PSDBCont", &contBias, 0.01f, -5.0f, 5.0f, "%.2f")) {
                PushMotionMatchUndoSnapshot();
                m_PoseDbDraft.ContinuingPoseBias = contBias;
            }
            ImGui::TextColored(EditorTheme::TextSecondary, "Clips: %zu  |  BlendSpaces: %zu",
                               m_PoseDbDraft.ClipRefs.size(), m_PoseDbDraft.BlendSpaces.size());
        } else if (m_ActiveMMAssetKind == AssetKind::PoseSearchNormalizationSet) {
            auto editStr = [&](const char* label, std::string& val) {
                char buf[256]{};
                std::snprintf(buf, sizeof(buf), "%s", val.c_str());
                if (ImGui::InputText(label, buf, sizeof(buf))) {
                    PushMotionMatchUndoSnapshot();
                    val = buf;
                }
            };
            editStr("Skeleton Ref##PSNSSkel", m_NormSetDraft.SkeletonRef);
            editStr("Schema Ref##PSNSSch", m_NormSetDraft.SchemaRef);
            int delIdx = -1;
            for (size_t i = 0; i < m_NormSetDraft.DatabaseRefs.size(); ++i) {
                ImGui::PushID(static_cast<int>(i));
                char buf[256]{};
                std::snprintf(buf, sizeof(buf), "%s", m_NormSetDraft.DatabaseRefs[i].c_str());
                ImGui::SetNextItemWidth(-28.0f);
                if (ImGui::InputText("##DBRef", buf, sizeof(buf))) {
                    PushMotionMatchUndoSnapshot();
                    m_NormSetDraft.DatabaseRefs[i] = buf;
                }
                ImGui::SameLine(0.0f, 4.0f);
                if (ImGui::SmallButton("x##DelDB")) delIdx = static_cast<int>(i);
                ImGui::PopID();
            }
            if (delIdx >= 0) {
                PushMotionMatchUndoSnapshot();
                m_NormSetDraft.DatabaseRefs.erase(m_NormSetDraft.DatabaseRefs.begin() + delIdx);
            }
            if (ImGui::SmallButton("+ Database Ref##PSNSAddDB")) {
                PushMotionMatchUndoSnapshot();
                m_NormSetDraft.DatabaseRefs.emplace_back();
            }
        } else if (m_ActiveMMAssetKind == AssetKind::PoseSearchSchema) {
            RenderPoseSearchSchemaSection();
        } else if (m_ActiveMMAssetKind == AssetKind::ChooserTable) {
            RenderChooserTableSection();
        } else if (m_ActiveMMAssetKind == AssetKind::MirrorDataTable) {
            RenderMirrorDataTableSection();
        }
        EditorWidgets::EndComponentCard();
    }

} // namespace Kite
