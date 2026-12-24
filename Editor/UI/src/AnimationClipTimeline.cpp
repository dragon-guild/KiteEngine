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
#include <Kite/EditorTheme.hpp>

namespace Kite {
using namespace Kite::AnimationStudioInternal;

    void AnimationStudioPanel::CollapseAllDopeBones() {
        const auto& def = m_ClipDoc.GetDefinition();
        for (const auto& ch : def.Channels) {
            m_CollapsedDopeBones.insert(ch.BoneName);
        }
    }

    void AnimationStudioPanel::ExpandAllDopeBones() {
        m_CollapsedDopeBones.clear();
    }

    void AnimationStudioPanel::CancelKeyDrag() {
        if (m_ClipDragActive) {
            m_SelectedKeys = m_ClipDragAnchorSelection;
        }
        m_ClipDoc.CancelTransaction();
        m_ClipDragActive = false;
        m_ClipDragHasError = false;
        m_ClipDragError.clear();
        m_ClipPreviewRev = 0;
        if (m_Mode == AnimationStudioMode::Clip) UpdateClipPreviewPose(m_PreviewTimeSeconds);
    }

    bool AnimationStudioPanel::BeginCurveKeyDrag(const std::string& curveName, size_t keyIndex, std::string* outError) {
        const auto* curve = FindConstCurve(m_ClipDoc.GetDefinition(), curveName);
        if (!curve || keyIndex >= curve->Keys.size()) {
            if (outError) *outError = "Curve or key index not found for drag.";
            return false;
        }
        if (m_ClipDoc.IsInTransaction()) {
            if (outError) *outError = "Another clip transaction is already active.";
            return false;
        }
        if (!m_ClipDoc.BeginTransaction()) {
            if (outError) *outError = "Failed to begin curve drag transaction.";
            return false;
        }
        m_CurveDragActive = true;
        m_CurveDragName = curveName;
        m_CurveDragKeyIndex = keyIndex;
        m_CurveDragHadChange = false;
        m_CurveDragHasError = false;
        m_CurveDragError.clear();
        m_ActiveCurveName = curveName;
        m_SelectedCurveKeyIndex = static_cast<int>(keyIndex);
        return true;
    }

    bool AnimationStudioPanel::UpdateCurveKeyDrag(float newTime, float newValue, bool forceFreeMove, std::string* outError) {
        if (!m_CurveDragActive || !m_ClipDoc.IsInTransaction()) {
            if (outError) *outError = "No active curve drag transaction.";
            return false;
        }
        auto* cand = m_ClipDoc.GetTransactionCandidate();
        if (!cand) return false;
        auto* curve = FindMutableCurve(*cand, m_CurveDragName);
        if (!curve || m_CurveDragKeyIndex >= curve->Keys.size()) {
            m_CurveDragHasError = true;
            m_CurveDragError = "Curve key missing during drag.";
            if (outError) *outError = m_CurveDragError;
            return false;
        }
        const float dur = std::max(0.0f, cand->Duration);
        const float fps = cand->FrameRate > 0.0f ? cand->FrameRate : 30.0f;
        float t = newTime;
        if (m_TimelineSnap && !forceFreeMove) {
            t = std::round(t * fps) / fps;
        }
        if (t >= -1e-5f && t < 0.0f) t = 0.0f;
        if (t <= dur + 1e-5f && t > dur) t = dur;
        if (!std::isfinite(t) || t < 0.0f || t > dur || !std::isfinite(newValue)) {
            m_CurveDragHasError = true;
            m_CurveDragError = "Curve key time or value out of valid bounds.";
            if (outError) *outError = m_CurveDragError;
            return false;
        }
        if (HasTimeCollision(curve->Keys, t, m_CurveDragKeyIndex)) {
            m_CurveDragHasError = true;
            m_CurveDragError = "Curve key time collides with existing key.";
            if (outError) *outError = m_CurveDragError;
            return false;
        }

        Keyframe<float> updated = curve->Keys[m_CurveDragKeyIndex];
        updated.TimeStamp = t;
        updated.Value = newValue;
        curve->Keys.erase(curve->Keys.begin() + static_cast<ptrdiff_t>(m_CurveDragKeyIndex));
        auto it = std::upper_bound(curve->Keys.begin(), curve->Keys.end(), t, [](float tv, const auto& ex) { return tv < ex.TimeStamp; });
        m_CurveDragKeyIndex = static_cast<size_t>(it - curve->Keys.begin());
        curve->Keys.insert(it, updated);
        m_SelectedCurveKeyIndex = static_cast<int>(m_CurveDragKeyIndex);
        m_CurveDragHasError = false;
        m_CurveDragError.clear();
        m_CurveDragHadChange = true;
        if (m_Mode == AnimationStudioMode::Clip) UpdateClipPreviewPose(m_PreviewTimeSeconds);
        return true;
    }

    bool AnimationStudioPanel::EndCurveKeyDrag(const std::string& label, std::string* outError) {
        if (!m_CurveDragActive || !m_ClipDoc.IsInTransaction()) {
            if (outError) *outError = "No active curve drag transaction.";
            return false;
        }
        if (m_CurveDragHasError) {
            const std::string err = m_CurveDragError;
            CancelCurveKeyDrag();
            if (outError) *outError = err;
            m_StatusBanner = err;
            m_StatusIsError = true;
            return false;
        }
        std::string err;
        const bool ok = m_ClipDoc.CommitTransaction(label, &err);
        if (!ok) {
            m_ClipDoc.CancelTransaction();
            m_CurveDragActive = false;
            if (outError) *outError = err;
            m_StatusBanner = err;
            m_StatusIsError = true;
            if (m_Mode == AnimationStudioMode::Clip) UpdateClipPreviewPose(m_PreviewTimeSeconds);
            return false;
        }
        m_CurveDragActive = false;
        m_ClipPreviewRev = 0;
        if (m_Mode == AnimationStudioMode::Clip) UpdateClipPreviewPose(m_PreviewTimeSeconds);
        m_StatusIsError = false;
        return true;
    }

    void AnimationStudioPanel::CancelCurveKeyDrag() {
        m_ClipDoc.CancelTransaction();
        m_CurveDragActive = false;
        m_CurveDragHasError = false;
        m_CurveDragError.clear();
        m_ClipPreviewRev = 0;
        if (m_Mode == AnimationStudioMode::Clip) UpdateClipPreviewPose(m_PreviewTimeSeconds);
    }

    bool AnimationStudioPanel::ReloadClipDocument(bool discardDirty, std::string* outError) {
        std::string err;
        const LifecycleResult res = m_ClipDoc.Reload(&err);
        if (res == LifecycleResult::Executed) {
            m_SelectedKeys.clear();
            m_SelectedCurveKeyIndex = -1;
            m_ClipPreviewRev = 0;
            if (m_Mode == AnimationStudioMode::Clip) UpdateClipPreviewPose(m_PreviewTimeSeconds);
            m_StatusBanner = "Reloaded Clip: " + m_ClipDoc.GetDefinition().Name;
            m_StatusIsError = false;
            return true;
        }
        if (res == LifecycleResult::PendingConfirmation) {
            if (!discardDirty) {
                err = "Unsaved changes present; confirm discard before reloading.";
                if (outError) *outError = err;
                m_StatusBanner = err;
                m_StatusIsError = true;
                return false;
            }
            const LifecycleResult discardRes = m_ClipDoc.ConfirmDiscardAndProceed(&err);
            if (discardRes == LifecycleResult::Executed) {
                m_SelectedKeys.clear();
                m_SelectedCurveKeyIndex = -1;
                m_ClipPreviewRev = 0;
                if (m_Mode == AnimationStudioMode::Clip) UpdateClipPreviewPose(m_PreviewTimeSeconds);
                m_StatusBanner = "Reloaded Clip: " + m_ClipDoc.GetDefinition().Name;
                m_StatusIsError = false;
                return true;
            }
            m_ClipDoc.CancelPendingAction();
        }
        if (outError) *outError = err.empty() ? "Failed reloading clip from disk." : err;
        m_StatusBanner = outError ? *outError : err;
        m_StatusIsError = true;
        return false;
    }


    void AnimationStudioPanel::RenderClipSelectedKeyInspector() {
        if (!EditorWidgets::BeginComponentCardSvg("ClipSelectionCard", "Selected Keyframe", EditorIconId::Animation, true)) {
            return;
        }
        if (m_SelectedKeys.empty()) {
            EditorWidgets::DrawEmptyState(EditorIconId::Select, "No Keyframe Selected",
                                          "Click a diamond key, curve point, event, or marker in the timeline.");
            EditorWidgets::EndComponentCard();
            return;
        }
        if (m_SelectedKeys.size() > 1) {
            char selBuf[32];
            std::snprintf(selBuf, sizeof(selBuf), "%zu keys", m_SelectedKeys.size());
            DrawStudioMetricPill("Selected", selBuf, &EditorTheme::AccentPrimary);
            ImGui::Spacing();
            ImGui::TextDisabled("Multi-key selection active. Drag in Dope Sheet, Copy (Ctrl+C), or Delete.");
            EditorWidgets::EndComponentCard();
            return;
        }

        const ClipKeyRef ref = m_SelectedKeys.front();
        const auto& def = m_ClipDoc.GetDefinition();

        if (ref.TrackKind == ClipTrackKind::Position || ref.TrackKind == ClipTrackKind::Scale) {
            const auto* ch = FindConstChannel(def, ref.TrackName);
            if (!ch) { EditorWidgets::EndComponentCard(); return; }
            const auto& vec = (ref.TrackKind == ClipTrackKind::Position) ? ch->Positions : ch->Scales;
            if (ref.KeyIndex >= vec.size()) { EditorWidgets::EndComponentCard(); return; }
            if (EditorWidgets::BeginPropertyGrid("##SelKeyVec3Grid", 0.32f)) {
                EditorWidgets::PropertyRow("Track");
                ImGui::TextColored(EditorTheme::TextPrimary, "%s (%s)", ref.TrackName.c_str(),
                                   ref.TrackKind == ClipTrackKind::Position ? "Pos" : "Scale");
                EditorWidgets::PropertyRow("Time");
                ImGui::TextColored(EditorTheme::TextSecondary, "%.3f s", vec[ref.KeyIndex].TimeStamp);
                EditorWidgets::PropertyRow("Value");
                glm::vec3 val = vec[ref.KeyIndex].Value;
                if (EditorWidgets::DrawVec3Control("##SelVec3", glm::value_ptr(val),
                                                   ref.TrackKind == ClipTrackKind::Scale ? 1.0f : 0.0f, 0.01f)) {
                    EditSelectedVec3Key(val);
                }
                EditorWidgets::EndPropertyGrid();
            }
        } else if (ref.TrackKind == ClipTrackKind::Rotation) {
            const auto* ch = FindConstChannel(def, ref.TrackName);
            if (!ch || ref.KeyIndex >= ch->Rotations.size()) { EditorWidgets::EndComponentCard(); return; }
            if (EditorWidgets::BeginPropertyGrid("##SelKeyRotGrid", 0.32f)) {
                EditorWidgets::PropertyRow("Track");
                ImGui::TextColored(EditorTheme::TextPrimary, "%s (Rot)", ref.TrackName.c_str());
                EditorWidgets::PropertyRow("Time");
                ImGui::TextColored(EditorTheme::TextSecondary, "%.3f s", ch->Rotations[ref.KeyIndex].TimeStamp);
                EditorWidgets::PropertyRow("Euler (deg)");
                glm::vec3 eulerDeg = glm::degrees(glm::eulerAngles(ch->Rotations[ref.KeyIndex].Value));
                if (EditorWidgets::DrawVec3Control("##SelRot", glm::value_ptr(eulerDeg), 0.0f, 0.5f)) {
                    EditSelectedQuatKey(glm::quat(glm::radians(eulerDeg)));
                }
                EditorWidgets::EndPropertyGrid();
            }
        } else if (ref.TrackKind == ClipTrackKind::FloatCurve) {
            const auto* c = FindConstCurve(def, ref.TrackName);
            if (!c || ref.KeyIndex >= c->Keys.size()) { EditorWidgets::EndComponentCard(); return; }
            const auto& k = c->Keys[ref.KeyIndex];
            float t = k.TimeStamp;
            float v = k.Value;
            float inT = k.InTangent.x;
            float outT = k.OutTangent.x;
            bool edit = false;
            if (EditorWidgets::BeginPropertyGrid("##SelKeyCurveGrid", 0.34f)) {
                EditorWidgets::PropertyRow("Curve");
                ImGui::TextColored(EditorTheme::TextPrimary, "%s", c->Name.c_str());
                EditorWidgets::PropertyRow("Time");
                edit |= ImGui::DragFloat("##SelCurveT", &t, 0.01f, 0.0f, std::max(0.001f, def.Duration), "%.3f s");
                EditorWidgets::PropertyRow("Value");
                edit |= ImGui::DragFloat("##SelCurveV", &v, 0.01f);
                if (c->Interpolation == AnimationInterpolation::CubicSpline) {
                    EditorWidgets::PropertyRow("In Tangent");
                    edit |= ImGui::DragFloat("##SelCurveIT", &inT, 0.05f);
                    EditorWidgets::PropertyRow("Out Tangent");
                    edit |= ImGui::DragFloat("##SelCurveOT", &outT, 0.05f);
                }
                EditorWidgets::EndPropertyGrid();
            }
            if (edit) {
                EditFloatCurveKey(c->Name, ref.KeyIndex, t, v, inT, outT);
            }
        } else if (ref.TrackKind == ClipTrackKind::Event) {
            if (ref.KeyIndex >= def.Events.size()) { EditorWidgets::EndComponentCard(); return; }
            AnimationEventDefinition ev = def.Events[ref.KeyIndex];
            char nameBuf[128]{}; std::snprintf(nameBuf, sizeof(nameBuf), "%s", ev.Name.c_str());
            char strBuf[128]{};  std::snprintf(strBuf, sizeof(strBuf), "%s", ev.StringParam.c_str());
            char jointBuf[128]{};std::snprintf(jointBuf, sizeof(jointBuf), "%s", ev.JointRef.c_str());
            bool changed = false;
            if (EditorWidgets::BeginPropertyGrid("##SelKeyEventGrid", 0.34f)) {
                EditorWidgets::PropertyRow("Event Name");
                const bool evNameEnter = ImGui::InputText("##SelEvName", nameBuf, sizeof(nameBuf), ImGuiInputTextFlags_EnterReturnsTrue);
                if (evNameEnter || ImGui::IsItemDeactivatedAfterEdit()) { ev.Name = nameBuf; changed = true; }
                EditorWidgets::PropertyRow("Time");
                changed |= ImGui::DragFloat("##SelEvTime", &ev.Time, 0.01f, 0.0f, std::max(0.001f, def.Duration), "%.3f s");
                EditorWidgets::PropertyRow("String Param");
                const bool evStrEnter = ImGui::InputText("##SelEvStr", strBuf, sizeof(strBuf), ImGuiInputTextFlags_EnterReturnsTrue);
                if (evStrEnter || ImGui::IsItemDeactivatedAfterEdit()) { ev.StringParam = strBuf; changed = true; }
                EditorWidgets::PropertyRow("Float Param");
                changed |= ImGui::DragFloat("##SelEvFlt", &ev.FloatParam, 0.05f);
                EditorWidgets::PropertyRow("Int Param");
                changed |= ImGui::InputInt("##SelEvInt", &ev.IntParam);
                EditorWidgets::PropertyRow("Joint Ref");
                const bool evJntEnter = ImGui::InputText("##SelEvJnt", jointBuf, sizeof(jointBuf), ImGuiInputTextFlags_EnterReturnsTrue);
                if (evJntEnter || ImGui::IsItemDeactivatedAfterEdit()) { ev.JointRef = jointBuf; changed = true; }
                EditorWidgets::EndPropertyGrid();
            }
            if (changed) {
                ev.Time = std::clamp(ev.Time, 0.0f, std::max(0.0f, def.Duration));
                m_ClipDoc.UpdateEvent(ev);
                m_ClipPreviewRev = 0;
            }
        } else if (ref.TrackKind == ClipTrackKind::SyncMarker) {
            if (ref.KeyIndex >= def.SyncMarkers.size()) { EditorWidgets::EndComponentCard(); return; }
            SyncMarkerDefinition mk = def.SyncMarkers[ref.KeyIndex];
            char nameBuf[128]{}; std::snprintf(nameBuf, sizeof(nameBuf), "%s", mk.Name.c_str());
            bool changed = false;
            if (EditorWidgets::BeginPropertyGrid("##SelKeyMkGrid", 0.34f)) {
                EditorWidgets::PropertyRow("Marker Name");
                const bool mkNameEnter = ImGui::InputText("##SelMkName", nameBuf, sizeof(nameBuf), ImGuiInputTextFlags_EnterReturnsTrue);
                if (mkNameEnter || ImGui::IsItemDeactivatedAfterEdit()) { mk.Name = nameBuf; changed = true; }
                EditorWidgets::PropertyRow("Time");
                changed |= ImGui::DragFloat("##SelMkTime", &mk.Time, 0.01f, 0.0f, std::max(0.001f, def.Duration), "%.3f s");
                EditorWidgets::EndPropertyGrid();
            }
            if (changed) {
                mk.Time = std::clamp(mk.Time, 0.0f, std::max(0.0f, def.Duration));
                m_ClipDoc.UpdateSyncMarker(mk);
                m_ClipPreviewRev = 0;
            }
        } else if (ref.TrackKind == ClipTrackKind::MotionWarp) {
            if (ref.KeyIndex >= def.MotionWarpWindows.size()) { EditorWidgets::EndComponentCard(); return; }
            MotionWarpWindowDefinition mw = def.MotionWarpWindows[ref.KeyIndex];
            char winBuf[128]{}; std::snprintf(winBuf, sizeof(winBuf), "%s", mw.WindowName.c_str());
            char tgtBuf[128]{}; std::snprintf(tgtBuf, sizeof(tgtBuf), "%s", mw.WarpTargetName.c_str());
            bool changed = false;
            if (EditorWidgets::BeginPropertyGrid("##SelKeyMWGrid", 0.36f)) {
                EditorWidgets::PropertyRow("Window Name");
                const bool mwNameEnter = ImGui::InputText("##SelMWName", winBuf, sizeof(winBuf), ImGuiInputTextFlags_EnterReturnsTrue);
                if (mwNameEnter || ImGui::IsItemDeactivatedAfterEdit()) { mw.WindowName = winBuf; changed = true; }
                EditorWidgets::PropertyRow("Warp Target");
                const bool mwTgtEnter = ImGui::InputText("##SelMWTgt", tgtBuf, sizeof(tgtBuf), ImGuiInputTextFlags_EnterReturnsTrue);
                if (mwTgtEnter || ImGui::IsItemDeactivatedAfterEdit()) { mw.WarpTargetName = tgtBuf; changed = true; }
                EditorWidgets::PropertyRow("Start");
                changed |= ImGui::DragFloat("##SelMWStart", &mw.StartTime, 0.01f, 0.0f, std::max(0.001f, def.Duration), "%.3f s");
                EditorWidgets::PropertyRow("End");
                changed |= ImGui::DragFloat("##SelMWEnd", &mw.EndTime, 0.01f, 0.0f, std::max(0.001f, def.Duration), "%.3f s");
                EditorWidgets::PropertyRow("Translation");
                changed |= ImGui::Checkbox("##SelMWTr", &mw.WarpTranslation);
                EditorWidgets::PropertyRow("Rotation");
                changed |= ImGui::Checkbox("##SelMWRo", &mw.WarpRotation);
                EditorWidgets::PropertyRow("Max Speed");
                changed |= ImGui::DragFloat("##SelMWSpd", &mw.MaxTranslationSpeed, 0.1f, 0.0f, 100.0f);
                EditorWidgets::PropertyRow("Weight");
                changed |= ImGui::DragFloat("##SelMWW", &mw.WarpWeight, 0.02f, 0.0f, 1.0f);
                EditorWidgets::EndPropertyGrid();
            }
            if (changed) {
                mw.StartTime = std::clamp(mw.StartTime, 0.0f, std::max(0.0f, def.Duration));
                mw.EndTime = std::clamp(mw.EndTime, mw.StartTime + 1e-3f, std::max(1e-3f, def.Duration));
                m_ClipDoc.Modify("Edit MotionWarp Window", [&](AnimationClipDefinition& d) {
                    if (ref.KeyIndex >= d.MotionWarpWindows.size()) return false;
                    d.MotionWarpWindows[ref.KeyIndex] = mw;
                    return true;
                });
                m_ClipPreviewRev = 0;
            }
        } else if (ref.TrackKind == ClipTrackKind::PoseSearchWindow) {
            if (ref.KeyIndex >= def.PoseSearchWindows.size()) { EditorWidgets::EndComponentCard(); return; }
            PoseSearchWindowDefinition pw = def.PoseSearchWindows[ref.KeyIndex];
            char tagBuf[128]{}; std::snprintf(tagBuf, sizeof(tagBuf), "%s", pw.Tag.c_str());
            bool changed = false;
            static const char* kWinKinds[] = { "BlockTransition", "ModifyCost", "BranchIn" };
            if (EditorWidgets::BeginPropertyGrid("##SelKeyPSWGrid", 0.36f)) {
                EditorWidgets::PropertyRow("Kind");
                int k = static_cast<int>(pw.Kind);
                if (ImGui::Combo("##SelPSWKind", &k, kWinKinds, 3)) {
                    pw.Kind = static_cast<PoseSearchWindowKind>(k);
                    changed = true;
                }
                EditorWidgets::PropertyRow("Start");
                changed |= ImGui::DragFloat("##SelPSWStart", &pw.StartTime, 0.01f, 0.0f, std::max(0.001f, def.Duration), "%.3f s");
                EditorWidgets::PropertyRow("End");
                changed |= ImGui::DragFloat("##SelPSWEnd", &pw.EndTime, 0.01f, 0.0f, std::max(0.001f, def.Duration), "%.3f s");
                EditorWidgets::PropertyRow("Cost Bias");
                changed |= ImGui::DragFloat("##SelPSWBias", &pw.CostBias, 0.02f, -10.0f, 10.0f, "%.2f");
                EditorWidgets::PropertyRow("Tag");
                const bool tEnter = ImGui::InputText("##SelPSWTag", tagBuf, sizeof(tagBuf), ImGuiInputTextFlags_EnterReturnsTrue);
                if (tEnter || ImGui::IsItemDeactivatedAfterEdit()) { pw.Tag = tagBuf; changed = true; }
                EditorWidgets::EndPropertyGrid();
            }
            if (changed) {
                pw.StartTime = std::clamp(pw.StartTime, 0.0f, std::max(0.0f, def.Duration));
                pw.EndTime = std::clamp(pw.EndTime, pw.StartTime + 1e-3f, std::max(1e-3f, def.Duration));
                m_ClipDoc.Modify("Edit PoseSearchWindow", [&](AnimationClipDefinition& d) {
                    if (ref.KeyIndex >= d.PoseSearchWindows.size()) return false;
                    d.PoseSearchWindows[ref.KeyIndex] = pw;
                    return true;
                });
                m_ClipPreviewRev = 0;
            }
        }
        EditorWidgets::EndComponentCard();
    }

    void AnimationStudioPanel::RenderClipDopeSheet(float width, float height) {
        ImGui::PushStyleColor(ImGuiCol_ChildBg, EditorTheme::BgInput);
        ImGui::PushStyleVar(ImGuiStyleVar_ChildBorderSize, 0.0f);
        ImGui::BeginChild("##AnimClipDopeSheet", ImVec2(width, height), false);
        const AnimationClipDefinition* txCand = m_ClipDoc.IsInTransaction()
            ? const_cast<AnimationEditorDocument&>(m_ClipDoc).GetTransactionCandidate()
            : nullptr;
        const AnimationClipDefinition& def = txCand ? *txCand : m_ClipDoc.GetDefinition();
        const float duration = std::max(0.001f, def.Duration);
        const float labelColW = 192.0f;
        const float timelineVisW = std::max(120.0f, ImGui::GetContentRegionAvail().x - labelColW - 6.0f);
        const float trackW = timelineVisW * std::max(0.25f, m_TimelineZoom);
        const float rowH = 22.0f;
        const float rulerH = 24.0f;

        auto allRows = BuildDopeSheetRows(def);
        std::string filterLow = m_TimelineSearchBuf;
        std::transform(filterLow.begin(), filterLow.end(), filterLow.begin(),
            [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        auto isBoneKind = [](ClipTrackKind k) {
            return k == ClipTrackKind::Position || k == ClipTrackKind::Rotation || k == ClipTrackKind::Scale;
        };
        std::vector<DopeSheetRow> rows;
        rows.reserve(allRows.size());
        std::unordered_set<std::string> emittedCollapsedBones;
        for (auto& r : allRows) {
            const bool isPinned = (m_PinnedTracks.count(r.TrackName) > 0);
            if (!isPinned) {
                if (!m_IsolatedTrack.empty() && r.TrackName != m_IsolatedTrack) {
                    continue;
                }
                if (isBoneKind(r.Kind) && !m_TimelineShowBones) continue;
                if (r.Kind == ClipTrackKind::FloatCurve && !m_TimelineShowCurves) continue;
                if (r.Kind == ClipTrackKind::Event && !m_TimelineShowEvents) continue;
                if (r.Kind == ClipTrackKind::SyncMarker && !m_TimelineShowMarkers) continue;
                if (r.Kind == ClipTrackKind::MotionWarp && !m_TimelineShowMotionWarp) continue;
            }
            if (!filterLow.empty() && !isPinned &&
                r.Kind != ClipTrackKind::Event &&
                r.Kind != ClipTrackKind::SyncMarker &&
                r.Kind != ClipTrackKind::MotionWarp &&
                r.Kind != ClipTrackKind::PoseSearchWindow) {
                std::string low = r.Label;
                std::transform(low.begin(), low.end(), low.begin(),
                    [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
                if (low.find(filterLow) == std::string::npos) {
                    continue;
                }
            }
            if (isBoneKind(r.Kind) && m_CollapsedDopeBones.count(r.TrackName) > 0) {
                if (emittedCollapsedBones.insert(r.TrackName).second) {
                    rows.push_back(std::move(r));
                }
                continue;
            }
            rows.push_back(std::move(r));
        }
        std::stable_partition(rows.begin(), rows.end(), [this, &isBoneKind](const DopeSheetRow& r) {
            return isBoneKind(r.Kind) && m_PinnedTracks.count(r.TrackName) > 0;
        });
        const float contentH = rulerH + static_cast<float>(rows.size()) * rowH;

        ImGui::BeginChild("##DopeSheetScroll", ImVec2(0.0f, 0.0f), false, ImGuiWindowFlags_HorizontalScrollbar);
        const ImVec2 origin = ImGui::GetCursorScreenPos();
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const ImVec2 canvasSize(labelColW + trackW, std::max(contentH, ImGui::GetContentRegionAvail().y));
        ImFont* smallFont = ImGuiLayer::GetSmallFont() ? ImGuiLayer::GetSmallFont() : ImGui::GetFont();
        const float smallSz = ImGui::GetFontSize() * 0.88f;

        // Matte Graphite Time Ruler
        const ImVec2 rulerMin(origin.x + labelColW, origin.y);
        const ImVec2 rulerMax(origin.x + labelColW + trackW, origin.y + rulerH);
        dl->AddRectFilled(origin, ImVec2(origin.x + labelColW, origin.y + rulerH), EditorTheme::ToU32(EditorTheme::BgElevated));
        dl->AddText(smallFont, smallSz, ImVec2(origin.x + 10.0f, origin.y + (rulerH - smallSz) * 0.5f),
                    EditorTheme::ToU32(EditorTheme::TextSecondary), "TRACK");
        dl->AddRectFilled(rulerMin, rulerMax, EditorTheme::ToU32(EditorTheme::BgPanel));
        dl->AddLine(ImVec2(origin.x, rulerMax.y), ImVec2(rulerMax.x, rulerMax.y),
                    EditorTheme::ToU32(EditorTheme::BorderStrong), 1.0f);
        dl->AddLine(ImVec2(rulerMin.x, origin.y), ImVec2(rulerMin.x, origin.y + canvasSize.y),
                    EditorTheme::ToU32(EditorTheme::BorderSubtle), 1.0f);

        // Adaptive nice-interval major & minor ruler ticks
        const float pxPerSec = trackW / duration;
        static constexpr float kNiceSteps[] = { 0.05f, 0.1f, 0.2f, 0.25f, 0.5f, 1.0f, 2.0f, 5.0f, 10.0f };
        float majorStep = 1.0f;
        for (float s : kNiceSteps) {
            if (s * pxPerSec >= 64.0f) { majorStep = s; break; }
        }
        const float minorStep = majorStep * 0.25f;
        for (float t = 0.0f; t <= duration + 1e-4f; t += minorStep) {
            const float x = rulerMin.x + (t / duration) * trackW;
            const float rem = std::fmod(t + 1e-4f, majorStep);
            const bool isMajor = (rem < 0.002f || (majorStep - rem) < 0.002f);
            if (isMajor) {
                dl->AddLine(ImVec2(x, rulerMax.y - 8.0f), ImVec2(x, rulerMax.y),
                            EditorTheme::ToU32(EditorTheme::TextMuted, 0.9f), 1.0f);
                dl->AddLine(ImVec2(x, rulerMax.y), ImVec2(x, origin.y + canvasSize.y),
                            EditorTheme::ToU32(EditorTheme::BorderSubtle, 0.55f), 1.0f);
                char tbuf[24];
                std::snprintf(tbuf, sizeof(tbuf), majorStep < 1.0f ? "%.2fs" : "%.1fs", t);
                dl->AddText(smallFont, smallSz, ImVec2(x + 4.0f, rulerMin.y + 4.0f),
                            EditorTheme::ToU32(EditorTheme::TextMuted), tbuf);
            } else {
                dl->AddLine(ImVec2(x, rulerMax.y - 4.0f), ImVec2(x, rulerMax.y),
                            EditorTheme::ToU32(EditorTheme::BorderStrong, 0.8f), 1.0f);
            }
        }

        // Draw rows & keyframes (with O(1) lookup maps, vertical/horizontal scroll culling, and dense-key decimation)
        std::unordered_map<std::string_view, const AnimationChannel*> channelMap;
        channelMap.reserve(def.Channels.size());
        for (const auto& ch : def.Channels) {
            channelMap.emplace(ch.BoneName, &ch);
        }
        std::unordered_map<std::string_view, const AnimationFloatCurve*> curveMap;
        curveMap.reserve(def.Curves.size() * 2u);
        for (const auto& cv : def.Curves) {
            if (!cv.Name.empty()) curveMap.emplace(cv.Name, &cv);
            if (!cv.Id.empty()) curveMap.emplace(cv.Id, &cv);
        }

        const ImVec2 scrollWinPos = ImGui::GetWindowPos();
        const ImVec2 scrollWinSize = ImGui::GetWindowSize();
        const float visMinY = scrollWinPos.y - rowH;
        const float visMaxY = scrollWinPos.y + scrollWinSize.y + rowH;
        const float visMinX = scrollWinPos.x + labelColW - 10.0f;
        const float visMaxX = scrollWinPos.x + scrollWinSize.x + 10.0f;
        const bool anyMouseLeftClick = (!m_ClipDragActive && ImGui::IsMouseClicked(ImGuiMouseButton_Left));
        const bool hasSelectedKeys = !m_SelectedKeys.empty();
        const ImU32 bgVoidOutline = EditorTheme::ToU32(EditorTheme::BgVoid, 0.94f);
        const ImU32 bgVoidSummaryOutline = EditorTheme::ToU32(EditorTheme::BgVoid, 0.78f);
        const ImU32 selKeyColor = EditorTheme::ToU32(EditorTheme::AccentPrimaryHover);
        const ImU32 summaryColor = EditorTheme::ToU32(EditorTheme::AccentPrimary, 0.72f);

        bool clickedAnyKey = false;
        const ImGuiIO& io = ImGui::GetIO();
        std::unordered_set<std::string> seenBoneHeaders;
        for (size_t r = 0; r < rows.size(); ++r) {
            const float ry0 = origin.y + rulerH + static_cast<float>(r) * rowH;
            const float ry1 = ry0 + rowH;
            const float cy = 0.5f * (ry0 + ry1);
            const bool isBoneRow = isBoneKind(rows[r].Kind);
            const bool isBoneCollapsed = isBoneRow && (m_CollapsedDopeBones.count(rows[r].TrackName) > 0);
            const bool isBoneHeader = isBoneRow && seenBoneHeaders.insert(rows[r].TrackName).second;
            const bool isBoneChild = isBoneRow && !isBoneHeader;
            const bool isRevealed = (!m_RevealedBoneTrack.empty() && rows[r].TrackName == m_RevealedBoneTrack);
            if (m_ScrollToSelectedTrack && isRevealed && isBoneHeader) {
                ImGui::SetCursorScreenPos(ImVec2(origin.x, ry0));
                ImGui::SetScrollHereY(0.35f);
                m_ScrollToSelectedTrack = false;
            }
            if (ry1 < visMinY || ry0 > visMaxY) {
                continue;
            }

            const ImU32 labelBg = isRevealed
                ? EditorTheme::ToU32(EditorTheme::AccentPrimaryDim)
                : ((r & 1) ? EditorTheme::ToU32(EditorTheme::BgPanel) : EditorTheme::ToU32(EditorTheme::BgHeader));
            const ImU32 trackBg = isRevealed
                ? EditorTheme::ToU32(EditorTheme::AccentPrimaryDim)
                : ((r & 1) ? EditorTheme::ToU32(EditorTheme::BgInput) : EditorTheme::ToU32(EditorTheme::BgCardThumb));
            dl->AddRectFilled(ImVec2(origin.x, ry0), ImVec2(origin.x + labelColW, ry1), labelBg);
            dl->AddRectFilled(ImVec2(rulerMin.x, ry0), ImVec2(rulerMax.x, ry1), trackBg);
            dl->AddLine(ImVec2(origin.x, ry1), ImVec2(origin.x + labelColW + trackW, ry1),
                        EditorTheme::ToU32(EditorTheme::BorderSubtle, isBoneChild ? 0.32f : 0.55f));

            // 3px semantic left accent strip on label column
            ImU32 stripCol = EditorTheme::ToU32(EditorTheme::TextMuted, 0.78f);
            const char* typeTag = nullptr;
            const char* subLabel = nullptr;
            switch (rows[r].Kind) {
                case ClipTrackKind::Event:      stripCol = EditorTheme::ToU32(EditorTheme::AccentPrimary); break;
                case ClipTrackKind::SyncMarker: stripCol = EditorTheme::ToU32(EditorTheme::PlayGreen); break;
                case ClipTrackKind::MotionWarp: stripCol = EditorTheme::ToU32(EditorTheme::CompileCyan); break;
                case ClipTrackKind::PoseSearchWindow: stripCol = EditorTheme::ToU32(EditorTheme::WarningAmber); break;
                case ClipTrackKind::FloatCurve: stripCol = EditorTheme::ToU32(EditorTheme::InfoBlue); typeTag = "C"; break;
                case ClipTrackKind::Position:   stripCol = EditorTheme::ToU32(EditorTheme::AxisX, 0.85f); typeTag = "P"; subLabel = "Position"; break;
                case ClipTrackKind::Rotation:   stripCol = EditorTheme::ToU32(EditorTheme::AxisY, 0.85f); typeTag = "R"; subLabel = "Rotation"; break;
                case ClipTrackKind::Scale:      stripCol = EditorTheme::ToU32(EditorTheme::AxisZ, 0.85f); typeTag = "S"; subLabel = "Scale"; break;
            }
            dl->AddRectFilled(ImVec2(origin.x, ry0 + 2.0f), ImVec2(origin.x + 3.0f, ry1 - 2.0f),
                              isBoneCollapsed ? EditorTheme::ToU32(EditorTheme::AccentPrimary, 0.65f) : stripCol, 1.0f);

            if (isBoneHeader) {
                const char* chev = isBoneCollapsed ? KITE_ICON_CHEVRON_RIGHT : KITE_ICON_CHEVRON_DOWN;
                const ImVec2 chevSz = smallFont->CalcTextSizeA(smallSz, FLT_MAX, -1.0f, chev);
                dl->AddText(smallFont, smallSz,
                            ImVec2(origin.x + 7.0f, ry0 + (rowH - chevSz.y) * 0.5f),
                            EditorTheme::ToU32(EditorTheme::TextMuted), chev);
                dl->AddText(ImVec2(origin.x + 22.0f, ry0 + (rowH - ImGui::GetFontSize()) * 0.5f),
                            EditorTheme::ToU32(isRevealed ? EditorTheme::AccentPrimaryHover : EditorTheme::TextPrimary),
                            rows[r].TrackName.c_str());
            } else if (isBoneChild) {
                dl->AddLine(ImVec2(origin.x + 12.0f, ry0), ImVec2(origin.x + 12.0f, ry1),
                            EditorTheme::ToU32(EditorTheme::BorderStrong, 0.55f), 1.0f);
                dl->AddLine(ImVec2(origin.x + 12.0f, cy), ImVec2(origin.x + 20.0f, cy),
                            EditorTheme::ToU32(EditorTheme::BorderStrong, 0.55f), 1.0f);
                dl->AddText(smallFont, smallSz, ImVec2(origin.x + 24.0f, ry0 + (rowH - smallSz) * 0.5f),
                            EditorTheme::ToU32(isRevealed ? EditorTheme::TextPrimary : EditorTheme::TextSecondary),
                            subLabel ? subLabel : rows[r].TrackName.c_str());
            } else {
                dl->AddText(ImVec2(origin.x + 10.0f, ry0 + (rowH - ImGui::GetFontSize()) * 0.5f),
                            EditorTheme::ToU32(isRevealed ? EditorTheme::AccentPrimaryHover : EditorTheme::TextPrimary),
                            rows[r].TrackName.c_str());
            }

            const bool isRowPinned = (m_PinnedTracks.count(rows[r].TrackName) > 0);
            const bool isRowMuted = (m_MutedTracks.count(rows[r].TrackName) > 0);
            const bool isRowLocked = (m_LockedTracks.count(rows[r].TrackName) > 0);

            if (isBoneCollapsed) {
                const ImVec2 bMin(origin.x + labelColW - 34.0f, ry0 + 4.0f);
                const ImVec2 bMax(origin.x + labelColW - 6.0f, ry1 - 4.0f);
                dl->AddRectFilled(bMin, bMax, EditorTheme::ToU32(EditorTheme::BgInput), 3.0f);
                const char* badge = "PRS";
                const ImVec2 ts = smallFont->CalcTextSizeA(smallSz * 0.85f, FLT_MAX, -1.0f, badge);
                dl->AddText(smallFont, smallSz * 0.85f,
                            ImVec2((bMin.x + bMax.x - ts.x) * 0.5f, (bMin.y + bMax.y - ts.y) * 0.5f),
                            EditorTheme::ToU32(EditorTheme::TextMuted), badge);
            } else if (typeTag) {
                const ImVec2 bMin(origin.x + labelColW - 22.0f, ry0 + 4.0f);
                const ImVec2 bMax(origin.x + labelColW - 6.0f, ry1 - 4.0f);
                dl->AddRectFilled(bMin, bMax, EditorTheme::ToU32(EditorTheme::BgInput), 3.0f);
                const ImVec2 ts = smallFont->CalcTextSizeA(smallSz * 0.9f, FLT_MAX, -1.0f, typeTag);
                dl->AddText(smallFont, smallSz * 0.9f,
                            ImVec2((bMin.x + bMax.x - ts.x) * 0.5f, (bMin.y + bMax.y - ts.y) * 0.5f),
                            stripCol, typeTag);
            }

            if ((isBoneHeader || !isBoneRow) && (isRowPinned || isRowMuted || isRowLocked)) {
                float badgeRightX = origin.x + labelColW - (isBoneCollapsed ? 38.0f : (typeTag ? 26.0f : 6.0f));
                auto drawMiniFlag = [&](const char* ch, const ImVec4& col) {
                    const ImVec2 bMax(badgeRightX, ry1 - 4.0f);
                    const ImVec2 bMin(badgeRightX - 13.0f, ry0 + 4.0f);
                    dl->AddRectFilled(bMin, bMax, EditorTheme::ToU32(col, 0.22f), 2.0f);
                    const ImVec2 ts = smallFont->CalcTextSizeA(smallSz * 0.82f, FLT_MAX, -1.0f, ch);
                    dl->AddText(smallFont, smallSz * 0.82f,
                                ImVec2((bMin.x + bMax.x - ts.x) * 0.5f, (bMin.y + bMax.y - ts.y) * 0.5f),
                                EditorTheme::ToU32(col), ch);
                    badgeRightX -= 15.0f;
                };
                if (isRowLocked) drawMiniFlag("L", EditorTheme::WarningAmber);
                if (isRowMuted)  drawMiniFlag("M", EditorTheme::StopRed);
                if (isRowPinned) drawMiniFlag("P", EditorTheme::AccentPrimary);
            }

            if (ImGui::IsMouseClicked(ImGuiMouseButton_Right) &&
                io.MousePos.y >= ry0 && io.MousePos.y < ry1 &&
                io.MousePos.x >= origin.x && io.MousePos.x < origin.x + labelColW) {
                m_ContextMenuTrackName = rows[r].TrackName;
                ImGui::OpenPopup("##DopeTrackCtx");
            }

            if (isBoneHeader && ImGui::IsMouseClicked(ImGuiMouseButton_Left) &&
                io.MousePos.y >= ry0 && io.MousePos.y < ry1 &&
                io.MousePos.x >= origin.x && io.MousePos.x < origin.x + labelColW) {
                if (io.MousePos.x < origin.x + 22.0f) {
                    if (isBoneCollapsed) m_CollapsedDopeBones.erase(rows[r].TrackName);
                    else m_CollapsedDopeBones.insert(rows[r].TrackName);
                } else {
                    m_SelectedBoneName = rows[r].TrackName;
                    m_RevealedBoneTrack = rows[r].TrackName;
                }
            }

            const bool rowClickedLeft = anyMouseLeftClick && (io.MousePos.y >= ry0 && io.MousePos.y < ry1);
            float lastDrawnX = -1e9f;
            auto drawKeyAt = [&](size_t keyIdx, float t, ImU32 baseCol) {
                const float kx = rulerMin.x + std::clamp(t / duration, 0.0f, 1.0f) * trackW;
                if (kx < visMinX || kx > visMaxX) return;

                const bool sel = hasSelectedKeys &&
                    std::find(m_SelectedKeys.begin(), m_SelectedKeys.end(),
                              ClipKeyRef{ rows[r].Kind, rows[r].TrackName, keyIdx }) != m_SelectedKeys.end();

                if (sel || rowClickedLeft || std::abs(kx - lastDrawnX) >= 3.5f) {
                    const float half = sel ? 5.2f : 4.2f;
                    ImU32 col = sel ? selKeyColor : baseCol;
                    if (isRowMuted) {
                        const ImVec4 mutedV = ImGui::ColorConvertU32ToFloat4(col);
                        col = EditorTheme::ToU32(EditorTheme::WithAlpha(mutedV, mutedV.w * 0.38f));
                    }
                    dl->AddQuadFilled(ImVec2(kx, cy - half), ImVec2(kx + half, cy), ImVec2(kx, cy + half), ImVec2(kx - half, cy), col);
                    dl->AddQuad(ImVec2(kx, cy - half), ImVec2(kx + half, cy), ImVec2(kx, cy + half), ImVec2(kx - half, cy), bgVoidOutline);
                    lastDrawnX = kx;
                }

                if (rowClickedLeft) {
                    const float dx = io.MousePos.x - kx;
                    const float dy = io.MousePos.y - cy;
                    if (dx * dx + dy * dy <= 49.0f) {
                        const ClipKeyRef ref{ rows[r].Kind, rows[r].TrackName, keyIdx };
                        clickedAnyKey = true;
                        if (io.KeyShift && !m_SelectedKeys.empty()) {
                            float tPrev = t;
                            TryGetClipKeyTime(def, m_SelectedKeys.back(), tPrev);
                            SelectKeyRange(rows[r].Kind, rows[r].TrackName, tPrev, t, io.KeyCtrl);
                        } else {
                            if (!sel) SelectKey(ref, io.KeyCtrl);
                            if (!isRowLocked) {
                                m_DopeKeyDragging = true;
                                m_DopeKeyDragStartMouseX = io.MousePos.x;
                                m_DopeKeyDragLastDelta = 0.0f;
                            }
                        }
                    }
                }
            };

            switch (rows[r].Kind) {
                case ClipTrackKind::Event:
                    for (size_t i = 0; i < def.Events.size(); ++i) drawKeyAt(i, def.Events[i].Time, EditorTheme::ToU32(EditorTheme::AccentPrimary));
                    break;
                case ClipTrackKind::SyncMarker:
                    for (size_t i = 0; i < def.SyncMarkers.size(); ++i) drawKeyAt(i, def.SyncMarkers[i].Time, EditorTheme::ToU32(EditorTheme::PlayGreen));
                    break;
                case ClipTrackKind::MotionWarp:
                    for (size_t i = 0; i < def.MotionWarpWindows.size(); ++i) {
                        const auto& mw = def.MotionWarpWindows[i];
                        const float x0 = rulerMin.x + std::clamp(mw.StartTime / duration, 0.0f, 1.0f) * trackW;
                        const float x1 = std::max(x0 + 6.0f, rulerMin.x + std::clamp(mw.EndTime / duration, 0.0f, 1.0f) * trackW);
                        if (x1 < visMinX || x0 > visMaxX) continue;
                        const ClipKeyRef ref{ ClipTrackKind::MotionWarp, "MotionWarp", i };
                        const bool sel = hasSelectedKeys && std::find(m_SelectedKeys.begin(), m_SelectedKeys.end(), ref) != m_SelectedKeys.end();
                        const ImU32 barCol = sel ? EditorTheme::ToU32(EditorTheme::AccentPrimary, 0.88f) : EditorTheme::ToU32(EditorTheme::CompileCyan, 0.72f);
                        dl->AddRectFilled(ImVec2(x0, ry0 + 3.0f), ImVec2(x1, ry1 - 3.0f), barCol, 3.0f);
                        dl->AddRect(ImVec2(x0, ry0 + 3.0f), ImVec2(x1, ry1 - 3.0f), EditorTheme::ToU32(EditorTheme::BgVoid, 0.86f), 3.0f);
                        dl->AddText(smallFont, smallSz, ImVec2(x0 + 4.0f, ry0 + 4.0f), EditorTheme::ToU32(EditorTheme::BgVoid, 0.96f), mw.WindowName.c_str());
                        if (rowClickedLeft && io.MousePos.x >= x0 && io.MousePos.x <= x1) {
                            clickedAnyKey = true;
                            SelectKey(ref, io.KeyCtrl);
                        }
                    }
                    break;
                case ClipTrackKind::PoseSearchWindow:
                    for (size_t i = 0; i < def.PoseSearchWindows.size(); ++i) {
                        const auto& pw = def.PoseSearchWindows[i];
                        const float x0 = rulerMin.x + std::clamp(pw.StartTime / duration, 0.0f, 1.0f) * trackW;
                        const float x1 = std::max(x0 + 6.0f, rulerMin.x + std::clamp(pw.EndTime / duration, 0.0f, 1.0f) * trackW);
                        if (x1 < visMinX || x0 > visMaxX) continue;
                        const ClipKeyRef ref{ ClipTrackKind::PoseSearchWindow, "PoseSearchWindow", i };
                        const bool sel = hasSelectedKeys && std::find(m_SelectedKeys.begin(), m_SelectedKeys.end(), ref) != m_SelectedKeys.end();
                        const ImVec4 baseCol = (pw.Kind == PoseSearchWindowKind::BlockTransition)
                            ? EditorTheme::ErrorRed
                            : (pw.Kind == PoseSearchWindowKind::BranchIn ? EditorTheme::PlayGreen : EditorTheme::WarningAmber);
                        const ImU32 barCol = sel ? EditorTheme::ToU32(EditorTheme::AccentPrimary, 0.90f) : EditorTheme::ToU32(baseCol, 0.72f);
                        dl->AddRectFilled(ImVec2(x0, ry0 + 3.0f), ImVec2(x1, ry1 - 3.0f), barCol, 3.0f);
                        dl->AddRect(ImVec2(x0, ry0 + 3.0f), ImVec2(x1, ry1 - 3.0f), EditorTheme::ToU32(EditorTheme::BgVoid, 0.86f), 3.0f);
                        const char* lbl = !pw.Tag.empty() ? pw.Tag.c_str()
                            : (pw.Kind == PoseSearchWindowKind::BlockTransition ? "Block" : (pw.Kind == PoseSearchWindowKind::BranchIn ? "BranchIn" : "Cost"));
                        dl->AddText(smallFont, smallSz, ImVec2(x0 + 4.0f, ry0 + 4.0f), EditorTheme::ToU32(EditorTheme::BgVoid, 0.96f), lbl);
                        if (rowClickedLeft && io.MousePos.x >= x0 && io.MousePos.x <= x1) {
                            clickedAnyKey = true;
                            SelectKey(ref, io.KeyCtrl);
                        }
                    }
                    break;
                case ClipTrackKind::FloatCurve:
                    if (const auto it = curveMap.find(rows[r].TrackName); it != curveMap.end()) {
                        const auto* c = it->second;
                        const ImU32 col = EditorTheme::ToU32(EditorTheme::InfoBlue);
                        for (size_t i = 0; i < c->Keys.size(); ++i) drawKeyAt(i, c->Keys[i].TimeStamp, col);
                    }
                    break;
                case ClipTrackKind::Position:
                    if (const auto it = channelMap.find(rows[r].TrackName); it != channelMap.end()) {
                        const auto* ch = it->second;
                        if (isBoneCollapsed) {
                            float lastSummaryX = -1e9f;
                            auto drawSummaryDiamond = [&](float t) {
                                const float kx = rulerMin.x + std::clamp(t / duration, 0.0f, 1.0f) * trackW;
                                if (kx < visMinX || kx > visMaxX || std::abs(kx - lastSummaryX) < 3.5f) return;
                                const float half = 3.6f;
                                dl->AddQuadFilled(ImVec2(kx, cy - half), ImVec2(kx + half, cy), ImVec2(kx, cy + half), ImVec2(kx - half, cy), summaryColor);
                                dl->AddQuad(ImVec2(kx, cy - half), ImVec2(kx + half, cy), ImVec2(kx, cy + half), ImVec2(kx - half, cy), bgVoidSummaryOutline);
                                lastSummaryX = kx;
                            };
                            for (const auto& k : ch->Positions) drawSummaryDiamond(k.TimeStamp);
                            for (const auto& k : ch->Rotations) drawSummaryDiamond(k.TimeStamp);
                            for (const auto& k : ch->Scales) drawSummaryDiamond(k.TimeStamp);
                        } else {
                            const ImU32 col = EditorTheme::ToU32(EditorTheme::AxisX);
                            for (size_t i = 0; i < ch->Positions.size(); ++i) drawKeyAt(i, ch->Positions[i].TimeStamp, col);
                        }
                    }
                    break;
                case ClipTrackKind::Rotation:
                    if (const auto it = channelMap.find(rows[r].TrackName); it != channelMap.end()) {
                        const auto* ch = it->second;
                        const ImU32 col = EditorTheme::ToU32(EditorTheme::AxisY);
                        for (size_t i = 0; i < ch->Rotations.size(); ++i) drawKeyAt(i, ch->Rotations[i].TimeStamp, col);
                    }
                    break;
                case ClipTrackKind::Scale:
                    if (const auto it = channelMap.find(rows[r].TrackName); it != channelMap.end()) {
                        const auto* ch = it->second;
                        const ImU32 col = EditorTheme::ToU32(EditorTheme::AxisZ);
                        for (size_t i = 0; i < ch->Scales.size(); ++i) drawKeyAt(i, ch->Scales[i].TimeStamp, col);
                    }
                    break;
            }
        }

        // Playhead needle with crisp Warm Amber pentagon cap
        const float playheadX = rulerMin.x + std::clamp(m_PreviewTimeSeconds / duration, 0.0f, 1.0f) * trackW;
        const ImU32 phCol = EditorTheme::ToU32(EditorTheme::AccentPrimary);
        const ImVec2 cap[5] = {
            ImVec2(playheadX - 5.5f, rulerMin.y + 4.0f),
            ImVec2(playheadX + 5.5f, rulerMin.y + 4.0f),
            ImVec2(playheadX + 5.5f, rulerMax.y - 7.0f),
            ImVec2(playheadX,        rulerMax.y),
            ImVec2(playheadX - 5.5f, rulerMax.y - 7.0f)
        };
        dl->AddConvexPolyFilled(cap, 5, phCol);
        dl->AddLine(ImVec2(playheadX, rulerMax.y), ImVec2(playheadX, origin.y + canvasSize.y), phCol, 1.6f);

        // Interactive canvas capture for ruler scrub, box selection, key drag & double-click insert
        ImGui::SetCursorScreenPos(origin);
        ImGui::InvisibleButton("##DopeSheetInteractiveCanvas", canvasSize);
        const bool canvasHovered = ImGui::IsItemHovered();

        if (canvasHovered && io.MousePos.x >= rulerMin.x && io.MousePos.y <= rulerMax.y && ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
            const float scrubT = std::clamp(((io.MousePos.x - rulerMin.x) / std::max(1.0f, trackW)) * duration, 0.0f, duration);
            m_Playing = false;
            SetPreviewTimeSeconds(SnapTimeIfEnabled(scrubT));
        }

        if (m_DopeKeyDragging && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 2.0f)) {
            if (!m_ClipDragActive) BeginKeyDrag();
            if (m_ClipDragActive) {
                const float rawDelta = ((io.MousePos.x - m_DopeKeyDragStartMouseX) / std::max(1.0f, trackW)) * duration;
                if (std::abs(rawDelta - m_DopeKeyDragLastDelta) > 1e-6f) {
                    UpdateKeyDrag(rawDelta, io.KeyShift);
                    m_DopeKeyDragLastDelta = rawDelta;
                }
            }
        }
        if (m_DopeKeyDragging && ImGui::IsMouseReleased(ImGuiMouseButton_Left)) {
            if (m_ClipDragActive) EndKeyDrag("Move Keyframes");
            m_DopeKeyDragging = false;
        }

        if (canvasHovered && !clickedAnyKey && !m_DopeKeyDragging && io.MousePos.x >= rulerMin.x && io.MousePos.y > rulerMax.y) {
            if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
                m_DopeBoxSelecting = true;
                m_DopeBoxAnchorScreen = io.MousePos;
            }
            if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
                const int rowIdx = static_cast<int>((io.MousePos.y - rulerMax.y) / rowH);
                if (rowIdx >= 0 && rowIdx < static_cast<int>(rows.size())) {
                    const float tClick = SnapTimeIfEnabled(std::clamp(((io.MousePos.x - rulerMin.x) / std::max(1.0f, trackW)) * duration, 0.0f, duration));
                    const auto& row = rows[rowIdx];
                    if (m_LockedTracks.count(row.TrackName) > 0) {
                        // Locked track: block double-click insertion
                    } else if (isBoneKind(row.Kind) && m_CollapsedDopeBones.count(row.TrackName) > 0) {
                        m_CollapsedDopeBones.erase(row.TrackName);
                    } else if (row.Kind == ClipTrackKind::FloatCurve) {
                        const auto* c = FindConstCurve(def, row.TrackName);
                        InsertFloatCurveKey(row.TrackName, tClick, c ? c->Evaluate(tClick) : 0.0f);
                    } else if (row.Kind == ClipTrackKind::Event) {
                        AnimationEventDefinition ev;
                        ev.Id = GenerateAnimationId();
                        ev.Name = m_NewEventNameBuf[0] ? m_NewEventNameBuf : "Event";
                        ev.Time = tClick;
                        InsertEvent(ev);
                    } else if (row.Kind == ClipTrackKind::SyncMarker) {
                        SyncMarkerDefinition mk;
                        mk.Id = GenerateAnimationId();
                        mk.Name = m_NewMarkerNameBuf[0] ? m_NewMarkerNameBuf : "Sync";
                        mk.Time = tClick;
                        InsertSyncMarker(mk);
                    } else if (row.Kind == ClipTrackKind::MotionWarp) {
                        MotionWarpWindowDefinition mw;
                        mw.Id = GenerateAnimationId();
                        mw.WindowName = "WarpWindow";
                        mw.WarpTargetName = "Target";
                        mw.StartTime = tClick;
                        mw.EndTime = std::min(duration, tClick + 0.25f);
                        AddClipMotionWarpWindow(mw);
                    } else if (row.Kind == ClipTrackKind::PoseSearchWindow) {
                        PoseSearchWindowDefinition pw;
                        pw.Id = GenerateAnimationId();
                        pw.Kind = PoseSearchWindowKind::BlockTransition;
                        pw.StartTime = tClick;
                        pw.EndTime = std::min(duration, tClick + 0.25f);
                        AddClipPoseSearchWindow(pw);
                    } else if (row.Kind == ClipTrackKind::Position) {
                        InsertPositionKey(row.TrackName, tClick, glm::vec3(0.0f));
                    } else if (row.Kind == ClipTrackKind::Rotation) {
                        InsertRotationKey(row.TrackName, tClick, glm::quat(1.0f, 0.0f, 0.0f, 0.0f));
                    } else if (row.Kind == ClipTrackKind::Scale) {
                        InsertScaleKey(row.TrackName, tClick, glm::vec3(1.0f));
                    }
                }
            }
        }

        if (m_DopeBoxSelecting) {
            const ImVec2 bMin(std::min(m_DopeBoxAnchorScreen.x, io.MousePos.x), std::min(m_DopeBoxAnchorScreen.y, io.MousePos.y));
            const ImVec2 bMax(std::max(m_DopeBoxAnchorScreen.x, io.MousePos.x), std::max(m_DopeBoxAnchorScreen.y, io.MousePos.y));
            dl->AddRectFilled(bMin, bMax, EditorTheme::ToU32(EditorTheme::AccentPrimary, 0.16f));
            dl->AddRect(bMin, bMax, EditorTheme::ToU32(EditorTheme::AccentPrimary, 0.85f));
            if (ImGui::IsMouseReleased(ImGuiMouseButton_Left)) {
                const float t0 = std::clamp(((bMin.x - rulerMin.x) / std::max(1.0f, trackW)) * duration, 0.0f, duration);
                const float t1 = std::clamp(((bMax.x - rulerMin.x) / std::max(1.0f, trackW)) * duration, 0.0f, duration);
                const int r0 = static_cast<int>(std::floor((bMin.y - rulerMax.y) / rowH));
                const int r1 = static_cast<int>(std::floor((bMax.y - rulerMax.y) / rowH));
                SelectKeysInBox(t0, t1, r0, r1, io.KeyCtrl);
                m_DopeBoxSelecting = false;
            }
        }

        if (ImGui::BeginPopup("##DopeTrackCtx")) {
            if (!m_ContextMenuTrackName.empty()) {
                ImGui::TextDisabled("%s", m_ContextMenuTrackName.c_str());
                ImGui::Separator();
                const bool pinned = IsTrackPinned(m_ContextMenuTrackName);
                const bool muted = IsTrackMuted(m_ContextMenuTrackName);
                const bool locked = IsTrackLocked(m_ContextMenuTrackName);
                const bool isolated = (m_IsolatedTrack == m_ContextMenuTrackName);
                if (ImGui::MenuItem(pinned ? "Unpin Track" : "Pin Track")) {
                    ToggleTrackPinned(m_ContextMenuTrackName);
                }
                if (ImGui::MenuItem(muted ? "Unmute Track" : "Mute Track")) {
                    ToggleTrackMuted(m_ContextMenuTrackName);
                }
                if (ImGui::MenuItem(locked ? "Unlock Track" : "Lock Track")) {
                    ToggleTrackLocked(m_ContextMenuTrackName);
                }
                ImGui::Separator();
                if (isolated) {
                    if (ImGui::MenuItem("Clear Isolation")) {
                        ClearIsolatedTrack();
                    }
                } else {
                    if (ImGui::MenuItem("Isolate Track")) {
                        SetIsolatedTrack(m_ContextMenuTrackName);
                    }
                }
            }
            ImGui::EndPopup();
        }

        ImGui::EndChild();
        ImGui::EndChild();
        ImGui::PopStyleVar();
        ImGui::PopStyleColor();
    }

    void AnimationStudioPanel::RenderClipFloatCurveEditor(float height) {
        ImGui::PushStyleColor(ImGuiCol_ChildBg, EditorTheme::BgInput);
        ImGui::PushStyleVar(ImGuiStyleVar_ChildBorderSize, 0.0f);
        ImGui::BeginChild("##AnimClipFloatCurves", ImVec2(0.0f, height), false);
        AnimationClipDefinition* txCand = m_ClipDoc.IsInTransaction() ? m_ClipDoc.GetTransactionCandidate() : nullptr;
        AnimationClipDefinition& activeDef = txCand ? *txCand : const_cast<AnimationClipDefinition&>(m_ClipDoc.GetDefinition());

        ImGui::SetCursorPos(ImVec2(8.0f, 6.0f));
        if (m_ActiveCurveName.empty() && !activeDef.Curves.empty()) {
            m_ActiveCurveName = activeDef.Curves.front().Name;
        }
        ImGui::SetNextItemWidth(136.0f);
        if (ImGui::BeginCombo("##ActiveCurveSelect", m_ActiveCurveName.empty() ? "No Curve" : m_ActiveCurveName.c_str())) {
            for (const auto& c : activeDef.Curves) {
                const bool sel = (c.Name == m_ActiveCurveName);
                if (ImGui::Selectable(c.Name.c_str(), sel)) {
                    m_ActiveCurveName = c.Name;
                    m_SelectedCurveKeyIndex = -1;
                }
            }
            ImGui::EndCombo();
        }
        ImGui::SameLine(0.0f, 4.0f);
        ImGui::SetNextItemWidth(104.0f);
        ImGui::InputTextWithHint("##NewCurveName", "Curve name...", m_NewCurveNameBuf, sizeof(m_NewCurveNameBuf));
        ImGui::SameLine(0.0f, 4.0f);
        if (EditorWidgets::AccentButton(KITE_ICON_PLUS " Curve", EditorTheme::AccentPrimary, ImVec2(72.0f, ImGui::GetFrameHeight()))) {
            AddFloatCurve(m_NewCurveNameBuf[0] ? m_NewCurveNameBuf : "CustomCurve", AnimationInterpolation::Linear);
        }

        AnimationFloatCurve* liveCurve = m_ActiveCurveName.empty() ? nullptr : FindMutableCurve(activeDef, m_ActiveCurveName);
        if (!liveCurve) {
            EditorWidgets::DrawEmptyState(EditorIconId::Animation, "No Float Curves",
                                          "Add a float curve above to author blend weights or custom attributes.");
            ImGui::EndChild();
            ImGui::PopStyleVar();
            ImGui::PopStyleColor();
            return;
        }

        ImGui::SameLine(0.0f, 6.0f);
        ImGui::SetNextItemWidth(96.0f);
        if (ImGui::BeginCombo("##CurveInterp", InterpolationLabel(liveCurve->Interpolation))) {
            for (auto m : { AnimationInterpolation::Step, AnimationInterpolation::Linear, AnimationInterpolation::CubicSpline, AnimationInterpolation::StepNext }) {
                if (ImGui::Selectable(InterpolationLabel(m), liveCurve->Interpolation == m)) {
                    SetFloatCurveInterpolation(liveCurve->Name, m);
                }
            }
            ImGui::EndCombo();
        }
        ImGui::SameLine(0.0f, 8.0f);
        ImGui::TextColored(EditorTheme::TextSecondary, "%.3f @ %.2fs",
                           liveCurve->Evaluate(m_PreviewTimeSeconds), m_PreviewTimeSeconds);

        AnimationFloatCurve scratchCurve = *liveCurve;
        AnimationFloatCurve& curveToDraw = m_CurveDragActive ? *liveCurve : scratchCurve;
        const float canvasH = std::max(70.0f, ImGui::GetContentRegionAvail().y - 6.0f);
        const int prevSelectedCurveKey = m_SelectedCurveKeyIndex;
        const AnimationCurveEditResult res = CurveEditorWidget::DrawAnimationFloatCurve(
            liveCurve->Name.c_str(),
            curveToDraw,
            activeDef.Duration,
            m_PreviewTimeSeconds,
            canvasH,
            m_TimelineSnap,
            activeDef.FrameRate,
            &m_SelectedCurveKeyIndex);

        if (!res.Diagnostic.empty()) {
            m_StatusBanner = res.Diagnostic;
            m_StatusIsError = true;
        }
        if ((res.SelectedKeyIndex != prevSelectedCurveKey || res.DragStarted || res.Dragging || res.DragFinished) &&
            res.SelectedKeyIndex >= 0 && res.SelectedKeyIndex < static_cast<int>(curveToDraw.Keys.size())) {
            SelectKey({ ClipTrackKind::FloatCurve, liveCurve->Name, static_cast<size_t>(res.SelectedKeyIndex) }, false);
        }
        if (res.DragStarted && !m_ClipDoc.IsInTransaction()) {
            AnimationFloatCurve draggedState = curveToDraw;
            if (m_ClipDoc.BeginTransaction()) {
                m_CurveDragActive = true;
                m_CurveDragName = liveCurve->Name;
                if (auto* cand = m_ClipDoc.GetTransactionCandidate()) {
                    if (auto* txC = FindMutableCurve(*cand, m_CurveDragName)) *txC = draggedState;
                }
                UpdateClipPreviewPose(m_PreviewTimeSeconds);
            }
        } else if (res.Dragging && m_CurveDragActive && m_ClipDoc.IsInTransaction()) {
            if (auto* cand = m_ClipDoc.GetTransactionCandidate()) {
                if (auto* txC = FindMutableCurve(*cand, m_CurveDragName)) *txC = curveToDraw;
            }
            UpdateClipPreviewPose(m_PreviewTimeSeconds);
        }
        if (res.DragFinished) {
            if (m_CurveDragActive && m_ClipDoc.IsInTransaction()) {
                if (auto* cand = m_ClipDoc.GetTransactionCandidate()) {
                    if (auto* txC = FindMutableCurve(*cand, m_CurveDragName)) *txC = curveToDraw;
                }
                EndCurveKeyDrag("Edit Float Curve Key");
            } else if (!m_ClipDoc.IsInTransaction()) {
                m_ClipDoc.Modify("Insert Float Curve Key", [&](AnimationClipDefinition& d) {
                    if (auto* c = FindMutableCurve(d, liveCurve->Name)) { *c = curveToDraw; return true; }
                    return false;
                });
                m_ClipPreviewRev = 0;
                UpdateClipPreviewPose(m_PreviewTimeSeconds);
            }
        }

        ImGui::EndChild();
        ImGui::PopStyleVar();
        ImGui::PopStyleColor();
    }

    void AnimationStudioPanel::RenderClipMode(float height) {
        const float paneW = ImGui::GetContentRegionAvail().x;
        const ImVec2 panePos = ImGui::GetCursorScreenPos();
        constexpr float kHeaderH = 34.0f;
        ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0, 0, 0, 0));
        ImGui::BeginChild("##AnimClipInspector", ImVec2(paneW, height), false);
        ImDrawList* dl = ImGui::GetWindowDrawList();
        DrawStudioPaneShell(dl, panePos, ImVec2(panePos.x + paneW, panePos.y + height), kHeaderH);

        const auto& def = m_ClipDoc.GetDefinition();
        ImFont* boldFont = ImGuiLayer::GetBoldFont() ? ImGuiLayer::GetBoldFont() : ImGui::GetFont();
        const float fontSize = ImGui::GetFontSize();
        const std::string hdrTitle = def.Name.empty() ? "Clip Inspector" : def.Name;
        const ImVec2 hSz = boldFont->CalcTextSizeA(fontSize, FLT_MAX, -1.0f, hdrTitle.c_str());
        dl->AddText(boldFont, fontSize, ImVec2(panePos.x + 12.0f, panePos.y + (kHeaderH - hSz.y) * 0.5f),
                    EditorTheme::ToU32(EditorTheme::TextPrimary), hdrTitle.c_str());

        ImGui::SetCursorPos(ImVec2(paneW - 34.0f, (kHeaderH - 24.0f) * 0.5f));
        if (EditorWidgets::HudIconButton("##ClipReloadBtn", KITE_ICON_REFRESH, false, "Reload Clip from Disk", {}, ImVec2(24.0f, 24.0f))) {
            ReloadClipDocument(false);
        }

        ImGui::SetCursorPos(ImVec2(10.0f, kHeaderH + 8.0f));
        ImGui::BeginChild("##AnimClipBodyScroll", ImVec2(std::max(64.0f, paneW - 20.0f), std::max(64.0f, height - kHeaderH - 12.0f)), false);

        if (EditorWidgets::BeginComponentCardSvg("ClipPropertiesCard", "Clip Properties", EditorIconId::Animation, true)) {
            char chBuf[16], cvBuf[16], evBuf[16], mkBuf[16];
            std::snprintf(chBuf, sizeof(chBuf), "%zu", def.Channels.size());
            std::snprintf(cvBuf, sizeof(cvBuf), "%zu", def.Curves.size());
            std::snprintf(evBuf, sizeof(evBuf), "%zu", def.Events.size());
            std::snprintf(mkBuf, sizeof(mkBuf), "%zu", def.SyncMarkers.size());
            DrawStudioMetricPill("Channels", chBuf); ImGui::SameLine(0.0f, 4.0f);
            DrawStudioMetricPill("Curves", cvBuf); ImGui::SameLine(0.0f, 4.0f);
            DrawStudioMetricPill("Events", evBuf); ImGui::SameLine(0.0f, 4.0f);
            DrawStudioMetricPill("Markers", mkBuf);
            ImGui::Spacing();

            if (EditorWidgets::BeginPropertyGrid("##ClipPropsGrid", 0.36f)) {
                EditorWidgets::PropertyRow("Duration");
                float dur = def.Duration;
                if (ImGui::DragFloat("##ClipDur", &dur, 0.05f, 0.01f, 3600.0f, "%.3f s")) {
                    m_ClipDoc.Modify("Set Clip Duration", [&](AnimationClipDefinition& d) {
                        if (!std::isfinite(dur) || dur <= 0.0f) return false;
                        d.Duration = dur;
                        return true;
                    });
                    m_ClipPreviewRev = 0;
                    UpdateClipPreviewPose(m_PreviewTimeSeconds);
                }

                EditorWidgets::PropertyRow("Frame Rate");
                float fps = def.FrameRate;
                if (ImGui::DragFloat("##ClipFps", &fps, 1.0f, 1.0f, 240.0f, "%.1f fps")) {
                    m_ClipDoc.Modify("Set Clip FPS", [&](AnimationClipDefinition& d) {
                        if (!std::isfinite(fps) || fps <= 0.0f) return false;
                        d.FrameRate = fps;
                        return true;
                    });
                }

                if (m_ClipTrimSyncedId != def.Id ||
                    m_ClipTrimSyncedRev != m_ClipDoc.GetCurrentRevision() ||
                    m_ClipTrimEnd > def.Duration + 1e-4f) {
                    m_ClipTrimStart = 0.0f;
                    m_ClipTrimEnd = def.Duration;
                    m_ClipTrimSyncedId = def.Id;
                    m_ClipTrimSyncedRev = m_ClipDoc.GetCurrentRevision();
                }
                EditorWidgets::PropertyRow("Trim Range");
                ImGui::SetNextItemWidth(54.0f);
                ImGui::DragFloat("##ClipTrimS", &m_ClipTrimStart, 0.01f, 0.0f, std::max(0.0f, m_ClipTrimEnd - 0.01f), "%.2f");
                ImGui::SameLine(0.0f, 2.0f);
                if (ImGui::SmallButton("[##TrimSetS")) {
                    m_ClipTrimStart = std::clamp(m_PreviewTimeSeconds, 0.0f, std::max(0.0f, m_ClipTrimEnd - 0.01f));
                }
                if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("Set Trim Start = Playhead");
                ImGui::SameLine(0.0f, 4.0f);
                ImGui::SetNextItemWidth(54.0f);
                ImGui::DragFloat("##ClipTrimE", &m_ClipTrimEnd, 0.01f, std::min(def.Duration, m_ClipTrimStart + 0.01f), def.Duration, "%.2f");
                ImGui::SameLine(0.0f, 2.0f);
                if (ImGui::SmallButton("]##TrimSetE")) {
                    m_ClipTrimEnd = std::clamp(m_PreviewTimeSeconds, std::min(def.Duration, m_ClipTrimStart + 0.01f), def.Duration);
                }
                if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("Set Trim End = Playhead");
                ImGui::SameLine(0.0f, 6.0f);
                if (ImGui::SmallButton("Trim##DoClipTrim")) {
                    TrimClipRange(m_ClipTrimStart, m_ClipTrimEnd);
                }
                if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("Crop clip to [Start, End] (Undoable)");

                if (m_Skeleton) {
                    EditorWidgets::PropertyRow("Add Bone Key");
                    if (ImGui::BeginCombo("##ClipAddBoneKey",
                                          m_SelectedBoneName.empty() ? "Choose bone..." : m_SelectedBoneName.c_str())) {
                        for (const auto& b : m_Skeleton->GetBones()) {
                            if (ImGui::Selectable(b.Name.c_str(), b.Name == m_SelectedBoneName)) {
                                m_SelectedBoneName = b.Name;
                                m_RevealedBoneTrack = b.Name;
                                BoneTransform bind;
                                b.GetBindTransform(bind);
                                InsertPositionKey(b.Name, SnapTimeIfEnabled(m_PreviewTimeSeconds), bind.Translation);
                            }
                        }
                        ImGui::EndCombo();
                    }
                }
                EditorWidgets::EndPropertyGrid();
            }

            if (!m_SelectedBoneName.empty()) {
                if (const auto* ch = FindConstChannel(def, m_SelectedBoneName)) {
                    ImGui::Spacing();
                    ImGui::TextColored(EditorTheme::TextSecondary, "Interpolation  ·  %s", ch->BoneName.c_str());
                    if (EditorWidgets::BeginPropertyGrid("##ClipInterpGrid", 0.36f)) {
                        auto drawInterpRow = [&](const char* rowLbl, const char* comboId, ClipTrackKind tk, AnimationInterpolation cur) {
                            EditorWidgets::PropertyRow(rowLbl);
                            if (ImGui::BeginCombo(comboId, InterpolationLabel(cur))) {
                                for (auto m : { AnimationInterpolation::Step, AnimationInterpolation::Linear, AnimationInterpolation::CubicSpline, AnimationInterpolation::StepNext }) {
                                    if (ImGui::Selectable(InterpolationLabel(m), cur == m)) {
                                        SetTrackInterpolation(ch->BoneName, tk, m);
                                    }
                                }
                                ImGui::EndCombo();
                            }
                        };
                        drawInterpRow("Position", "##TrkPosInterp", ClipTrackKind::Position, ch->PositionsInterpolation);
                        drawInterpRow("Rotation", "##TrkRotInterp", ClipTrackKind::Rotation, ch->RotationsInterpolation);
                        drawInterpRow("Scale", "##TrkSclInterp", ClipTrackKind::Scale, ch->ScalesInterpolation);
                        EditorWidgets::EndPropertyGrid();
                    }
                }
            }
            EditorWidgets::EndComponentCard();
        }

        // Root Motion Card
        if (EditorWidgets::BeginComponentCardSvg("ClipRootMotionCard", "Root Motion", EditorIconId::Move,
                                                 def.RootMotion.Mode != RootMotionMode::None)) {
            RootMotionConfig rm = def.RootMotion;
            bool rmChanged = false;
            static constexpr const char* kRMModeLabels[] = { "None", "RootBone", "LocomotionBone" };
            if (EditorWidgets::BeginPropertyGrid("##ClipRMGrid", 0.36f)) {
                EditorWidgets::PropertyRow("Mode");
                int modeIdx = std::clamp(static_cast<int>(rm.Mode), 0, 2);
                if (ImGui::Combo("##ClipRMMode", &modeIdx, kRMModeLabels, 3)) {
                    rm.Mode = static_cast<RootMotionMode>(modeIdx);
                    rmChanged = true;
                }
                if (rm.Mode == RootMotionMode::LocomotionBone) {
                    EditorWidgets::PropertyRow("Bone");
                    if (m_Skeleton && m_Skeleton->GetBoneCount() > 0) {
                        const char* curBone = rm.LocomotionBone.empty() ? "Select bone..." : rm.LocomotionBone.c_str();
                        if (ImGui::BeginCombo("##ClipRMBone", curBone)) {
                            for (const auto& b : m_Skeleton->GetBones()) {
                                const bool sel = (rm.LocomotionBone == b.Name);
                                if (ImGui::Selectable(b.Name.c_str(), sel)) {
                                    rm.LocomotionBone = b.Name;
                                    rmChanged = true;
                                }
                            }
                            ImGui::EndCombo();
                        }
                    } else {
                        char boneBuf[128]{};
                        std::snprintf(boneBuf, sizeof(boneBuf), "%s", rm.LocomotionBone.c_str());
                        if (ImGui::InputText("##ClipRMBoneTxt", boneBuf, sizeof(boneBuf))) {
                            rm.LocomotionBone = boneBuf;
                            rmChanged = true;
                        }
                    }
                }
                if (rm.Mode != RootMotionMode::None) {
                    EditorWidgets::PropertyRow("Extract X");
                    rmChanged |= ImGui::Checkbox("##ClipRMX", &rm.ExtractTranslationX);
                    EditorWidgets::PropertyRow("Extract Z");
                    rmChanged |= ImGui::Checkbox("##ClipRMZ", &rm.ExtractTranslationZ);
                    EditorWidgets::PropertyRow("Extract Yaw");
                    rmChanged |= ImGui::Checkbox("##ClipRMYaw", &rm.ExtractYaw);
                }
                EditorWidgets::EndPropertyGrid();
            }
            if (rmChanged) {
                SetClipRootMotionConfig(rm);
            }
            EditorWidgets::EndComponentCard();
        }

        RenderClipSelectedKeyInspector();
        ImGui::EndChild();
        ImGui::EndChild();
        ImGui::PopStyleColor();
    }


} // namespace Kite
