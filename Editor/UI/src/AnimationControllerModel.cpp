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

namespace Kite {
using namespace Kite::AnimationStudioInternal;

    bool AnimationStudioPanel::AddControllerParameter(const ParameterDefinition& param, std::string* outError) {
        ParameterDefinition p = param;
        if (p.Id.empty()) p.Id = GenerateAnimationId();
        std::vector<std::string> errs;
        if (!p.Validate(&errs)) {
            const std::string msg = errs.empty() ? "Invalid parameter definition." : errs.front();
            if (outError) *outError = msg;
            m_StatusBanner = msg;
            m_StatusIsError = true;
            return false;
        }
        if (!m_ControllerDoc.AddParameter(p)) {
            const std::string msg = "Parameter '" + p.Name + "' collides with an existing parameter ID or name.";
            if (outError) *outError = msg;
            m_StatusBanner = msg;
            m_StatusIsError = true;
            return false;
        }
        m_ControllerDoc.SelectParameter(p.Id);
        RefreshControllerAfterUndoRedo();
        m_StatusIsError = false;
        return true;
    }

    bool AnimationStudioPanel::UpdateControllerParameter(const ParameterDefinition& param, std::string* outError) {
        std::vector<std::string> errs;
        if (!param.Validate(&errs)) {
            const std::string msg = errs.empty() ? "Invalid parameter update." : errs.front();
            if (outError) *outError = msg;
            m_StatusBanner = msg;
            m_StatusIsError = true;
            return false;
        }
        if (!m_ControllerDoc.UpdateParameter(param)) {
            const std::string msg = "Failed updating parameter '" + param.Name + "'.";
            if (outError) *outError = msg;
            m_StatusBanner = msg;
            m_StatusIsError = true;
            return false;
        }
        RefreshControllerAfterUndoRedo();
        m_StatusIsError = false;
        return true;
    }

    bool AnimationStudioPanel::RemoveControllerParameter(const AnimationId& paramId, std::string* outError) {
        if (!m_ControllerDoc.RemoveParameter(paramId)) {
            const std::string msg = "Parameter ID '" + paramId + "' not found.";
            if (outError) *outError = msg;
            return false;
        }
        RefreshControllerAfterUndoRedo();
        m_StatusIsError = false;
        return true;
    }

    bool AnimationStudioPanel::AddControllerState(const StateDefinition& state, std::string* outError) {
        StateDefinition s = state;
        if (s.Id.empty()) s.Id = GenerateAnimationId();
        std::vector<std::string> errs;
        if (!s.Validate(&errs)) {
            const std::string msg = errs.empty() ? "Invalid state definition." : errs.front();
            if (outError) *outError = msg;
            m_StatusBanner = msg;
            m_StatusIsError = true;
            return false;
        }
        if (!m_ControllerDoc.AddState(s)) {
            const std::string msg = "State '" + s.Name + "' collides with an existing state ID or name.";
            if (outError) *outError = msg;
            m_StatusBanner = msg;
            m_StatusIsError = true;
            return false;
        }
        m_ControllerDoc.SelectState(s.Id);
        RefreshControllerAfterUndoRedo();
        m_StatusIsError = false;
        return true;
    }

    bool AnimationStudioPanel::UpdateControllerState(const StateDefinition& state, std::string* outError) {
        std::vector<std::string> errs;
        if (!state.Validate(&errs)) {
            const std::string msg = errs.empty() ? "Invalid state update." : errs.front();
            if (outError) *outError = msg;
            m_StatusBanner = msg;
            m_StatusIsError = true;
            return false;
        }
        if (!m_ControllerDoc.UpdateState(state)) {
            const std::string msg = "State '" + state.Id + "' not found.";
            if (outError) *outError = msg;
            return false;
        }
        RefreshControllerAfterUndoRedo();
        m_StatusIsError = false;
        return true;
    }

    bool AnimationStudioPanel::RemoveControllerState(const AnimationId& stateId, std::string* outError) {
        if (!m_ControllerDoc.RemoveState(stateId)) {
            if (outError) *outError = "State ID '" + stateId + "' not found.";
            return false;
        }
        if (m_SoloPreviewStateId == stateId) {
            m_SoloPreviewStateId.clear();
        }
        RefreshControllerAfterUndoRedo();
        m_StatusIsError = false;
        return true;
    }

    bool AnimationStudioPanel::SetControllerEntryState(const AnimationId& stateId, std::string* outError) {
        if (!m_ControllerDoc.SetEntryState(stateId)) {
            if (outError) *outError = "Entry state ID not found in controller.";
            return false;
        }
        RefreshControllerAfterUndoRedo();
        m_StatusIsError = false;
        return true;
    }

    bool AnimationStudioPanel::AddControllerStateAlias(const StateAliasDefinition& alias, std::string* outError) {
        StateAliasDefinition a = alias;
        if (a.Id.empty()) a.Id = GenerateAnimationId();
        std::vector<std::string> errs;
        if (!a.Validate(&errs)) {
            const std::string msg = errs.empty() ? "Invalid state alias definition." : errs.front();
            if (outError) *outError = msg;
            m_StatusBanner = msg;
            m_StatusIsError = true;
            return false;
        }
        if (!m_ControllerDoc.AddStateAlias(a)) {
            const std::string msg = "State alias '" + a.Name + "' collides with an existing ID or invalid state reference.";
            if (outError) *outError = msg;
            m_StatusBanner = msg;
            m_StatusIsError = true;
            return false;
        }
        m_ControllerDoc.SelectStateAlias(a.Id);
        RefreshControllerAfterUndoRedo();
        m_StatusIsError = false;
        return true;
    }

    bool AnimationStudioPanel::UpdateControllerStateAlias(const StateAliasDefinition& alias, std::string* outError) {
        std::vector<std::string> errs;
        if (!alias.Validate(&errs)) {
            const std::string msg = errs.empty() ? "Invalid state alias update." : errs.front();
            if (outError) *outError = msg;
            m_StatusBanner = msg;
            m_StatusIsError = true;
            return false;
        }
        if (!m_ControllerDoc.UpdateStateAlias(alias)) {
            const std::string msg = "State alias '" + alias.Id + "' not found or invalid.";
            if (outError) *outError = msg;
            return false;
        }
        RefreshControllerAfterUndoRedo();
        m_StatusIsError = false;
        return true;
    }

    bool AnimationStudioPanel::RemoveControllerStateAlias(const AnimationId& aliasId, std::string* outError) {
        if (!m_ControllerDoc.RemoveStateAlias(aliasId)) {
            if (outError) *outError = "State alias ID '" + aliasId + "' not found.";
            return false;
        }
        RefreshControllerAfterUndoRedo();
        m_StatusIsError = false;
        return true;
    }

    bool AnimationStudioPanel::AddControllerConduit(const ConduitDefinition& conduit, std::string* outError) {
        ConduitDefinition c = conduit;
        if (c.Id.empty()) c.Id = GenerateAnimationId();
        std::unordered_map<AnimationId, ParameterDefinition> paramMap;
        for (const auto& p : m_ControllerDoc.GetDefinition().Parameters) {
            paramMap[p.Id] = p;
        }
        std::vector<std::string> errs;
        if (!c.Validate(paramMap, &errs)) {
            const std::string msg = errs.empty() ? "Invalid conduit definition." : errs.front();
            if (outError) *outError = msg;
            m_StatusBanner = msg;
            m_StatusIsError = true;
            return false;
        }
        if (!m_ControllerDoc.AddConduit(c)) {
            const std::string msg = "Conduit '" + c.Name + "' collides with an existing ID or failed validation.";
            if (outError) *outError = msg;
            m_StatusBanner = msg;
            m_StatusIsError = true;
            return false;
        }
        m_ControllerDoc.SelectConduit(c.Id);
        RefreshControllerAfterUndoRedo();
        m_StatusIsError = false;
        return true;
    }

    bool AnimationStudioPanel::UpdateControllerConduit(const ConduitDefinition& conduit, std::string* outError) {
        std::unordered_map<AnimationId, ParameterDefinition> paramMap;
        for (const auto& p : m_ControllerDoc.GetDefinition().Parameters) {
            paramMap[p.Id] = p;
        }
        std::vector<std::string> errs;
        if (!conduit.Validate(paramMap, &errs)) {
            const std::string msg = errs.empty() ? "Invalid conduit update." : errs.front();
            if (outError) *outError = msg;
            m_StatusBanner = msg;
            m_StatusIsError = true;
            return false;
        }
        if (!m_ControllerDoc.UpdateConduit(conduit)) {
            const std::string msg = "Conduit '" + conduit.Id + "' not found or invalid.";
            if (outError) *outError = msg;
            return false;
        }
        RefreshControllerAfterUndoRedo();
        m_StatusIsError = false;
        return true;
    }

    bool AnimationStudioPanel::RemoveControllerConduit(const AnimationId& conduitId, std::string* outError) {
        if (!m_ControllerDoc.RemoveConduit(conduitId)) {
            if (outError) *outError = "Conduit ID '" + conduitId + "' not found.";
            return false;
        }
        RefreshControllerAfterUndoRedo();
        m_StatusIsError = false;
        return true;
    }

    bool AnimationStudioPanel::AddControllerSubStateMachine(const SubStateMachineDefinition& sub, std::string* outError) {
        SubStateMachineDefinition s = sub;
        if (s.Id.empty()) s.Id = GenerateAnimationId();
        std::vector<std::string> errs;
        if (!s.Validate(&errs)) {
            const std::string msg = errs.empty() ? "Invalid sub-state machine definition." : errs.front();
            if (outError) *outError = msg;
            m_StatusBanner = msg;
            m_StatusIsError = true;
            return false;
        }
        if (!m_ControllerDoc.AddSubStateMachine(s)) {
            const std::string msg = "Sub-state machine '" + s.Name + "' collides with an existing ID or failed validation.";
            if (outError) *outError = msg;
            m_StatusBanner = msg;
            m_StatusIsError = true;
            return false;
        }
        m_ControllerDoc.SelectSubStateMachine(s.Id);
        RefreshControllerAfterUndoRedo();
        m_StatusIsError = false;
        return true;
    }

    bool AnimationStudioPanel::UpdateControllerSubStateMachine(const SubStateMachineDefinition& sub, std::string* outError) {
        std::vector<std::string> errs;
        if (!sub.Validate(&errs)) {
            const std::string msg = errs.empty() ? "Invalid sub-state machine update." : errs.front();
            if (outError) *outError = msg;
            m_StatusBanner = msg;
            m_StatusIsError = true;
            return false;
        }
        if (!m_ControllerDoc.UpdateSubStateMachine(sub)) {
            const std::string msg = "Sub-state machine '" + sub.Id + "' not found or invalid.";
            if (outError) *outError = msg;
            return false;
        }
        RefreshControllerAfterUndoRedo();
        m_StatusIsError = false;
        return true;
    }

    bool AnimationStudioPanel::RemoveControllerSubStateMachine(const AnimationId& subId, std::string* outError) {
        AnimationId fallbackParent;
        if (const auto* cur = m_ControllerDoc.GetDefinition().FindSubStateMachine(subId)) {
            fallbackParent = cur->ParentSubMachineId;
        }
        if (!m_ControllerDoc.RemoveSubStateMachine(subId)) {
            if (outError) *outError = "Sub-state machine ID '" + subId + "' not found.";
            return false;
        }
        if (m_ActiveSubMachineId == subId) {
            m_ActiveSubMachineId = fallbackParent;
        }
        RefreshControllerAfterUndoRedo();
        m_StatusIsError = false;
        return true;
    }

    bool AnimationStudioPanel::GroupStatesIntoSubStateMachine(const std::vector<AnimationId>& stateIds,
                                                              const std::string& subName,
                                                              AnimationId* outSubId,
                                                              std::string* outError) {
        auto fail = [&](const std::string& msg) {
            if (outError) *outError = msg;
            m_StatusBanner = msg;
            m_StatusIsError = true;
            return false;
        };
        if (stateIds.empty()) {
            return fail("Select at least one state to group into a Sub-State Machine.");
        }

        std::unordered_set<AnimationId> groupSet;
        std::vector<AnimationId> orderedIds;
        orderedIds.reserve(stateIds.size());
        for (const auto& id : stateIds) {
            if (groupSet.insert(id).second) orderedIds.push_back(id);
        }

        const auto& curDef = m_ControllerDoc.GetDefinition();
        const StateDefinition* firstState = curDef.FindState(orderedIds.front());
        if (!firstState) {
            return fail("Cannot group unknown state ID '" + orderedIds.front() + "'.");
        }
        const AnimationId commonParent = firstState->ParentSubMachineId;
        for (const auto& id : orderedIds) {
            const StateDefinition* s = curDef.FindState(id);
            if (!s) return fail("Cannot group unknown state ID '" + id + "'.");
            if (s->ParentSubMachineId != commonParent) {
                return fail("All grouped states must share the same parent scope.");
            }
        }

        AnimationId createdSubId = GenerateAnimationId();
        std::string err;
        const bool ok = m_ControllerDoc.Modify("Group into Sub-State Machine", [&](AnimatorControllerDefinition& def) {
            glm::vec2 centroid(0.0f);
            size_t count = 0;
            AnimationId entryId = orderedIds.front();
            AnimationId parentEntry;
            if (commonParent.empty()) {
                parentEntry = def.EntryStateId;
            } else if (const auto* parentSub = def.FindSubStateMachine(commonParent)) {
                parentEntry = parentSub->EntryStateId;
            }

            bool containsParentEntry = false;
            for (const auto& s : def.States) {
                if (groupSet.count(s.Id)) {
                    centroid += s.GraphPosition;
                    ++count;
                    if (!parentEntry.empty() && s.Id == parentEntry) {
                        entryId = s.Id;
                        containsParentEntry = true;
                    }
                }
            }
            if (count == 0) return false;
            centroid /= static_cast<float>(count);

            SubStateMachineDefinition sub;
            sub.Id = createdSubId;
            sub.Name = subName.empty() ? ("SubMachine_" + std::to_string(def.SubStateMachines.size() + 1)) : subName;
            sub.ParentSubMachineId = commonParent;
            sub.EntryStateId = entryId;
            sub.GraphPosition = centroid;
            def.SubStateMachines.push_back(std::move(sub));

            for (auto& s : def.States) {
                if (groupSet.count(s.Id)) {
                    s.ParentSubMachineId = createdSubId;
                }
            }

            if (containsParentEntry) {
                if (commonParent.empty()) {
                    def.EntryStateId = createdSubId;
                } else {
                    for (auto& ps : def.SubStateMachines) {
                        if (ps.Id == commonParent) {
                            ps.EntryStateId = createdSubId;
                            break;
                        }
                    }
                }
            }

            // Re-target cross-boundary transitions so the parent scope stays cleanly connected.
            for (auto& tr : def.Transitions) {
                if (tr.IsAnyState) continue;
                const bool fromIn = groupSet.count(tr.FromState) > 0;
                const bool toIn = groupSet.count(tr.ToState) > 0;
                if (fromIn && !toIn) {
                    tr.FromState = createdSubId;
                } else if (!fromIn && toIn) {
                    tr.ToState = createdSubId;
                }
            }

            ++def.LayoutRevision;
            return true;
        }, &err);

        if (!ok) {
            return fail(err.empty() ? "Failed grouping states into Sub-State Machine." : err);
        }
        m_ControllerDoc.SelectSubStateMachine(createdSubId);
        RefreshControllerAfterUndoRedo();
        if (outSubId) *outSubId = createdSubId;
        m_StatusIsError = false;
        return true;
    }

    bool AnimationStudioPanel::MoveStateToSubMachine(const AnimationId& stateId,
                                                     const AnimationId& targetSubMachineId,
                                                     std::string* outError) {
        auto fail = [&](const std::string& msg) {
            if (outError) *outError = msg;
            m_StatusBanner = msg;
            m_StatusIsError = true;
            return false;
        };
        const auto& curDef = m_ControllerDoc.GetDefinition();
        if (!curDef.FindState(stateId)) {
            return fail("State ID '" + stateId + "' not found.");
        }
        if (!targetSubMachineId.empty() && !curDef.FindSubStateMachine(targetSubMachineId)) {
            return fail("Target Sub-State Machine '" + targetSubMachineId + "' not found.");
        }
        std::string err;
        const bool ok = m_ControllerDoc.Modify("Move State Scope", [&](AnimatorControllerDefinition& def) {
            bool found = false;
            for (auto& s : def.States) {
                if (s.Id == stateId) {
                    s.ParentSubMachineId = targetSubMachineId;
                    found = true;
                    break;
                }
            }
            if (!found) return false;
            if (!targetSubMachineId.empty()) {
                for (auto& sub : def.SubStateMachines) {
                    if (sub.Id == targetSubMachineId && sub.EntryStateId.empty()) {
                        sub.EntryStateId = stateId;
                        break;
                    }
                }
            }
            ++def.LayoutRevision;
            return true;
        }, &err);
        if (!ok) {
            return fail(err.empty() ? "Failed moving state to target scope." : err);
        }
        RefreshControllerAfterUndoRedo();
        m_StatusIsError = false;
        return true;
    }

    bool AnimationStudioPanel::EnterSubStateMachine(const AnimationId& subMachineId) {
        if (!subMachineId.empty() && !m_ControllerDoc.GetDefinition().FindSubStateMachine(subMachineId)) {
            return false;
        }
        m_ActiveSubMachineId = subMachineId;
        m_ControllerCanvas.SetSelection({});
        m_ControllerCanvas.FrameAll(BuildControllerCanvasModel(), 60.0f);
        return true;
    }

    bool AnimationStudioPanel::ExitToParentSubStateMachine() {
        if (m_ActiveSubMachineId.empty()) return false;
        const SubStateMachineDefinition* cur = m_ControllerDoc.GetDefinition().FindSubStateMachine(m_ActiveSubMachineId);
        const AnimationId parentId = cur ? cur->ParentSubMachineId : AnimationId{};
        return EnterSubStateMachine(parentId);
    }

    std::vector<std::pair<AnimationId, std::string>> AnimationStudioPanel::GetSubMachineBreadcrumb() const {
        std::vector<std::pair<AnimationId, std::string>> chain;
        const auto& def = m_ControllerDoc.GetDefinition();
        AnimationId cur = m_ActiveSubMachineId;
        std::unordered_set<AnimationId> visited;
        while (!cur.empty() && visited.insert(cur).second) {
            const SubStateMachineDefinition* sub = def.FindSubStateMachine(cur);
            if (!sub) break;
            chain.emplace_back(sub->Id, sub->Name.empty() ? sub->Id : sub->Name);
            cur = sub->ParentSubMachineId;
        }
        std::vector<std::pair<AnimationId, std::string>> result;
        result.reserve(chain.size() + 1);
        result.emplace_back("", "Root");
        for (auto it = chain.rbegin(); it != chain.rend(); ++it) {
            result.push_back(std::move(*it));
        }
        return result;
    }

    bool AnimationStudioPanel::AddControllerTransition(const TransitionDefinition& trans, std::string* outError) {
        TransitionDefinition tr = trans;
        if (tr.Id.empty()) tr.Id = GenerateAnimationId();
        if (!m_ControllerDoc.AddTransition(tr)) {
            const std::string msg = "Invalid or duplicate transition.";
            if (outError) *outError = msg;
            m_StatusBanner = msg;
            m_StatusIsError = true;
            return false;
        }
        m_ControllerDoc.SelectTransition(tr.Id);
        RefreshControllerAfterUndoRedo();
        m_StatusIsError = false;
        return true;
    }

    bool AnimationStudioPanel::UpdateControllerTransition(const TransitionDefinition& trans, std::string* outError) {
        if (!m_ControllerDoc.UpdateTransition(trans)) {
            if (outError) *outError = "Failed updating transition.";
            return false;
        }
        RefreshControllerAfterUndoRedo();
        m_StatusIsError = false;
        return true;
    }

    bool AnimationStudioPanel::RemoveControllerTransition(const AnimationId& transId, std::string* outError) {
        if (!m_ControllerDoc.RemoveTransition(transId)) {
            if (outError) *outError = "Transition ID not found.";
            return false;
        }
        RefreshControllerAfterUndoRedo();
        m_StatusIsError = false;
        return true;
    }

    bool AnimationStudioPanel::AddControllerMask(const AvatarMaskDefinition& mask, std::string* outError) {
        AvatarMaskDefinition m = mask;
        if (m.Id.empty()) m.Id = GenerateAnimationId();
        std::vector<std::string> errs;
        if (!m.Validate(&errs)) {
            const std::string msg = errs.empty() ? "Invalid AvatarMask." : errs.front();
            if (outError) *outError = msg;
            return false;
        }
        if (!m_ControllerDoc.AddMask(m)) {
            if (outError) *outError = "Duplicate AvatarMask ID.";
            return false;
        }
        m_SelectedMaskId = m.Id;
        RefreshControllerAfterUndoRedo();
        m_StatusIsError = false;
        return true;
    }

    bool AnimationStudioPanel::UpdateControllerMask(const AvatarMaskDefinition& mask, std::string* outError) {
        std::vector<std::string> errs;
        if (!mask.Validate(&errs)) {
            const std::string msg = errs.empty() ? "Invalid AvatarMask update." : errs.front();
            if (outError) *outError = msg;
            return false;
        }
        if (!m_ControllerDoc.UpdateMask(mask)) {
            if (outError) *outError = "AvatarMask ID not found.";
            return false;
        }
        RefreshControllerAfterUndoRedo();
        m_StatusIsError = false;
        return true;
    }

    bool AnimationStudioPanel::RemoveControllerMask(const AnimationId& maskId, std::string* outError) {
        if (!m_ControllerDoc.RemoveMask(maskId)) {
            if (outError) *outError = "AvatarMask ID not found.";
            return false;
        }
        if (m_SelectedMaskId == maskId) {
            m_SelectedMaskId = m_ControllerDoc.GetDefinition().Masks.empty() ? std::string{} : m_ControllerDoc.GetDefinition().Masks.front().Id;
        }
        RefreshControllerAfterUndoRedo();
        m_StatusIsError = false;
        return true;
    }

    bool AnimationStudioPanel::SetControllerMaskBranchWeight(const AnimationId& maskId,
                                                             const std::string& rootBoneName,
                                                             float weight,
                                                             std::string* outError) {
        const AvatarMaskDefinition* curPtr = m_ControllerDoc.GetDefinition().FindMask(maskId);
        if (!curPtr) {
            if (outError) *outError = "AvatarMask ID not found.";
            return false;
        }
        if (!m_Skeleton) {
            if (outError) *outError = "No active skeleton loaded.";
            return false;
        }
        const int rootIdx = m_Skeleton->FindBoneIndex(rootBoneName);
        if (rootIdx < 0) {
            if (outError) *outError = "Root bone not found in skeleton.";
            return false;
        }
        const float clamped = std::clamp(weight, 0.0f, 1.0f);
        const auto& bones = m_Skeleton->GetBones();
        std::vector<int> stack;
        std::vector<uint8_t> visited(bones.size(), 0);
        stack.push_back(rootIdx);

        AvatarMaskDefinition updated = *curPtr;
        auto setWeight = [&](const std::string& bName, float w) {
            auto it = std::find_if(updated.BoneWeights.begin(), updated.BoneWeights.end(),
                                   [&](const AvatarMaskWeight& bw) { return bw.BoneName == bName; });
            if (it != updated.BoneWeights.end()) {
                it->Weight = w;
            } else {
                updated.BoneWeights.push_back({ bName, w });
            }
        };

        while (!stack.empty()) {
            const int cur = stack.back();
            stack.pop_back();
            if (cur < 0 || static_cast<size_t>(cur) >= bones.size() || visited[static_cast<size_t>(cur)]) continue;
            visited[static_cast<size_t>(cur)] = 1;
            setWeight(bones[static_cast<size_t>(cur)].Name, clamped);
            for (int ch : bones[static_cast<size_t>(cur)].Children) {
                if (ch >= 0 && static_cast<size_t>(ch) < bones.size() && !visited[static_cast<size_t>(ch)]) {
                    stack.push_back(ch);
                }
            }
            for (size_t i = 0; i < bones.size(); ++i) {
                if (bones[i].ParentID == cur && !visited[i]) {
                    stack.push_back(static_cast<int>(i));
                }
            }
        }
        return UpdateControllerMask(updated, outError);
    }

    bool AnimationStudioPanel::SetControllerMaskAllWeights(const AnimationId& maskId,
                                                         float weight,
                                                         std::string* outError) {
        const AvatarMaskDefinition* curPtr = m_ControllerDoc.GetDefinition().FindMask(maskId);
        if (!curPtr) {
            if (outError) *outError = "AvatarMask ID not found.";
            return false;
        }
        const float clamped = std::clamp(weight, 0.0f, 1.0f);
        AvatarMaskDefinition updated = *curPtr;
        updated.DefaultIncluded = (clamped > 0.5f);
        if (m_Skeleton) {
            updated.BoneWeights.clear();
            updated.BoneWeights.reserve(m_Skeleton->GetBoneCount());
            for (const auto& bone : m_Skeleton->GetBones()) {
                updated.BoneWeights.push_back({ bone.Name, clamped });
            }
        } else {
            for (auto& bw : updated.BoneWeights) {
                bw.Weight = clamped;
            }
        }
        return UpdateControllerMask(updated, outError);
    }

    bool AnimationStudioPanel::InvertControllerMaskWeights(const AnimationId& maskId,
                                                         std::string* outError) {
        const AvatarMaskDefinition* curPtr = m_ControllerDoc.GetDefinition().FindMask(maskId);
        if (!curPtr) {
            if (outError) *outError = "AvatarMask ID not found.";
            return false;
        }
        AvatarMaskDefinition updated = *curPtr;
        if (m_Skeleton) {
            for (const auto& bone : m_Skeleton->GetBones()) {
                auto it = std::find_if(updated.BoneWeights.begin(), updated.BoneWeights.end(),
                                       [&](const AvatarMaskWeight& bw) { return bw.BoneName == bone.Name; });
                if (it != updated.BoneWeights.end()) {
                    it->Weight = (it->Weight > 0.5f) ? 0.0f : 1.0f;
                } else {
                    updated.BoneWeights.push_back({ bone.Name, updated.DefaultIncluded ? 0.0f : 1.0f });
                }
            }
        } else {
            for (auto& bw : updated.BoneWeights) {
                bw.Weight = (bw.Weight > 0.5f) ? 0.0f : 1.0f;
            }
        }
        updated.DefaultIncluded = !updated.DefaultIncluded;
        return UpdateControllerMask(updated, outError);
    }

    bool AnimationStudioPanel::AddControllerLayer(const AnimationLayerDefinition& layer, std::string* outError) {
        AnimationLayerDefinition l = layer;
        if (l.Id.empty()) l.Id = GenerateAnimationId();
        if (!m_ControllerDoc.AddLayer(l)) {
            const std::string msg = "Invalid or duplicate AnimationLayer.";
            if (outError) *outError = msg;
            m_StatusBanner = msg;
            m_StatusIsError = true;
            return false;
        }
        m_SelectedLayerId = l.Id;
        RefreshControllerAfterUndoRedo();
        m_StatusIsError = false;
        return true;
    }

    bool AnimationStudioPanel::UpdateControllerLayer(const AnimationLayerDefinition& layer, std::string* outError) {
        if (!m_ControllerDoc.UpdateLayer(layer)) {
            if (outError) *outError = "Failed updating layer (check WeightParameter / MaskId).";
            return false;
        }
        RefreshControllerAfterUndoRedo();
        m_StatusIsError = false;
        return true;
    }

    bool AnimationStudioPanel::RemoveControllerLayer(const AnimationId& layerId, std::string* outError) {
        if (!m_ControllerDoc.RemoveLayer(layerId)) {
            if (outError) *outError = "Layer ID not found.";
            return false;
        }
        if (m_SelectedLayerId == layerId) {
            m_SelectedLayerId = m_ControllerDoc.GetDefinition().Layers.empty() ? std::string{} : m_ControllerDoc.GetDefinition().Layers.front().Id;
        }
        RefreshControllerAfterUndoRedo();
        m_StatusIsError = false;
        return true;
    }

    bool AnimationStudioPanel::ReorderControllerLayers(size_t fromIndex, size_t toIndex, std::string* outError) {
        if (!m_ControllerDoc.ReorderLayers(fromIndex, toIndex)) {
            if (outError) *outError = "Invalid layer reorder indices.";
            return false;
        }
        RefreshControllerAfterUndoRedo();
        m_StatusIsError = false;
        return true;
    }

    bool AnimationStudioPanel::AddControllerAction(const OneShotActionDefinition& action, std::string* outError) {
        OneShotActionDefinition a = action;
        if (a.Id.empty()) a.Id = GenerateAnimationId();
        if (!m_ControllerDoc.AddAction(a)) {
            const std::string msg = "Duplicate or invalid OneShot Action.";
            if (outError) *outError = msg;
            m_StatusBanner = msg;
            m_StatusIsError = true;
            return false;
        }
        m_SelectedActionId = a.Id;
        RefreshControllerAfterUndoRedo();
        m_StatusIsError = false;
        return true;
    }

    bool AnimationStudioPanel::UpdateControllerAction(const OneShotActionDefinition& action, std::string* outError) {
        if (!m_ControllerDoc.UpdateAction(action)) {
            if (outError) *outError = "Failed updating OneShot Action.";
            return false;
        }
        RefreshControllerAfterUndoRedo();
        m_StatusIsError = false;
        return true;
    }

    bool AnimationStudioPanel::RemoveControllerAction(const AnimationId& actionId, std::string* outError) {
        if (!m_ControllerDoc.RemoveAction(actionId)) {
            if (outError) *outError = "OneShot Action ID not found.";
            return false;
        }
        if (m_SelectedActionId == actionId) {
            m_SelectedActionId = m_ControllerDoc.GetDefinition().Actions.empty() ? std::string{} : m_ControllerDoc.GetDefinition().Actions.front().Id;
        }
        RefreshControllerAfterUndoRedo();
        m_StatusIsError = false;
        return true;
    }

    bool AnimationStudioPanel::MoveControllerStateGraphPositions(const std::vector<std::pair<AnimationId, glm::vec2>>& positions, std::string* outError) {
        if (positions.empty()) return true;
        std::string err;
        const bool ok = m_ControllerDoc.Modify("Move FSM States", [&](AnimatorControllerDefinition& def) {
            bool anyChanged = false;
            for (const auto& [nodeId, pos] : positions) {
                if (!std::isfinite(pos.x) || !std::isfinite(pos.y)) return false;
                bool matched = false;
                for (auto& st : def.States) {
                    if (st.Id == nodeId) {
                        if (st.GraphPosition.x != pos.x || st.GraphPosition.y != pos.y) {
                            st.GraphPosition = pos;
                            anyChanged = true;
                        }
                        matched = true;
                        break;
                    }
                }
                if (matched) continue;
                for (auto& al : def.StateAliases) {
                    if (al.Id == nodeId) {
                        if (al.GraphPosition.x != pos.x || al.GraphPosition.y != pos.y) {
                            al.GraphPosition = pos;
                            anyChanged = true;
                        }
                        matched = true;
                        break;
                    }
                }
                if (matched) continue;
                for (auto& cd : def.Conduits) {
                    if (cd.Id == nodeId) {
                        if (cd.GraphPosition.x != pos.x || cd.GraphPosition.y != pos.y) {
                            cd.GraphPosition = pos;
                            anyChanged = true;
                        }
                        matched = true;
                        break;
                    }
                }
                if (matched) continue;
                for (auto& sub : def.SubStateMachines) {
                    if (sub.Id == nodeId) {
                        if (sub.GraphPosition.x != pos.x || sub.GraphPosition.y != pos.y) {
                            sub.GraphPosition = pos;
                            anyChanged = true;
                        }
                        break;
                    }
                }
            }
            if (anyChanged) {
                ++def.LayoutRevision;
            }
            return true;
        }, &err);
        if (!ok) {
            if (outError) *outError = err;
            return false;
        }
        m_ControllerCompiledRev = m_ControllerDoc.GetCurrentRevision();
        return true;
    }

    bool AnimationStudioPanel::AutoLayoutControllerStates(std::string* outError) {
        const auto& def = m_ControllerDoc.GetDefinition();
        const AnimationId activeScope = (!m_ActiveSubMachineId.empty() && def.FindSubStateMachine(m_ActiveSubMachineId))
            ? m_ActiveSubMachineId
            : AnimationId{};
        const AnimationId scopeEntryId = activeScope.empty()
            ? def.EntryStateId
            : def.FindSubStateMachine(activeScope)->EntryStateId;

        std::vector<AnimationId> scopedNodeIds;
        for (const auto& s : def.States) {
            if (s.ParentSubMachineId == activeScope) scopedNodeIds.push_back(s.Id);
        }
        for (const auto& al : def.StateAliases) {
            if (al.ParentSubMachineId == activeScope) scopedNodeIds.push_back(al.Id);
        }
        for (const auto& cd : def.Conduits) {
            if (cd.ParentSubMachineId == activeScope) scopedNodeIds.push_back(cd.Id);
        }
        for (const auto& sub : def.SubStateMachines) {
            if (sub.ParentSubMachineId == activeScope) scopedNodeIds.push_back(sub.Id);
        }
        if (scopedNodeIds.empty()) return true;

        std::unordered_map<AnimationId, size_t> idToIdx;
        idToIdx.reserve(scopedNodeIds.size());
        for (size_t i = 0; i < scopedNodeIds.size(); ++i) {
            idToIdx[scopedNodeIds[i]] = i;
        }

        auto getParentScope = [&](const AnimationId& id) -> AnimationId {
            if (const auto* s = def.FindState(id)) return s->ParentSubMachineId;
            if (const auto* al = def.FindStateAlias(id)) return al->ParentSubMachineId;
            if (const auto* cd = def.FindConduit(id)) return cd->ParentSubMachineId;
            if (const auto* sub = def.FindSubStateMachine(id)) return sub->ParentSubMachineId;
            return {};
        };

        auto projectToScopedIdx = [&](const AnimationId& id) -> int {
            AnimationId cur = id;
            std::unordered_set<AnimationId> visited;
            while (!cur.empty() && visited.insert(cur).second) {
                if (auto it = idToIdx.find(cur); it != idToIdx.end()) {
                    return static_cast<int>(it->second);
                }
                cur = getParentScope(cur);
            }
            return -1;
        };

        std::vector<std::vector<size_t>> adj(scopedNodeIds.size());
        for (const auto& tr : def.Transitions) {
            if (tr.IsAnyState) continue;
            const int fIdx = projectToScopedIdx(tr.FromState);
            const int tIdx = projectToScopedIdx(tr.ToState);
            if (fIdx >= 0 && tIdx >= 0 && fIdx != tIdx) {
                adj[static_cast<size_t>(fIdx)].push_back(static_cast<size_t>(tIdx));
            }
        }

        size_t startIdx = 0;
        if (!scopeEntryId.empty()) {
            if (auto it = idToIdx.find(scopeEntryId); it != idToIdx.end()) {
                startIdx = it->second;
            }
        }

        std::vector<int> layer(scopedNodeIds.size(), -1);
        std::vector<size_t> queue;
        queue.push_back(startIdx);
        layer[startIdx] = 0;
        int maxLayer = 0;
        for (size_t qHead = 0; qHead < queue.size(); ++qHead) {
            const size_t u = queue[qHead];
            for (size_t v : adj[u]) {
                if (layer[v] < 0) {
                    layer[v] = layer[u] + 1;
                    maxLayer = std::max(maxLayer, layer[v]);
                    queue.push_back(v);
                }
            }
        }

        const int unvisitedLayer = maxLayer + 1;
        bool hasUnvisited = false;
        for (size_t i = 0; i < scopedNodeIds.size(); ++i) {
            if (layer[i] < 0) {
                layer[i] = unvisitedLayer;
                hasUnvisited = true;
            }
        }
        const int numCols = hasUnvisited ? (unvisitedLayer + 1) : (maxLayer + 1);
        std::vector<std::vector<size_t>> cols(static_cast<size_t>(std::max(1, numCols)));
        for (size_t i = 0; i < scopedNodeIds.size(); ++i) {
            cols[static_cast<size_t>(layer[i])].push_back(i);
        }

        std::vector<std::pair<AnimationId, glm::vec2>> updates;
        updates.reserve(scopedNodeIds.size());
        constexpr float kColSpacing = 320.0f;
        constexpr float kRowSpacing = 170.0f;
        constexpr float kCenterY = 220.0f;
        for (size_t c = 0; c < cols.size(); ++c) {
            const auto& colNodes = cols[c];
            const float x = 80.0f + static_cast<float>(c) * kColSpacing;
            const float totalH = (colNodes.size() > 1)
                ? static_cast<float>(colNodes.size() - 1) * kRowSpacing
                : 0.0f;
            const float startY = kCenterY - totalH * 0.5f;
            for (size_t r = 0; r < colNodes.size(); ++r) {
                const size_t si = colNodes[r];
                updates.emplace_back(scopedNodeIds[si], glm::vec2(x, startY + static_cast<float>(r) * kRowSpacing));
            }
        }

        const bool ok = MoveControllerStateGraphPositions(updates, outError);
        if (ok) {
            m_ControllerCanvas.FrameAll(BuildControllerCanvasModel(), 60.0f);
        }
        return ok;
    }

    bool AnimationStudioPanel::SetSoloPreviewState(const AnimationId& stateId) {
        if (m_ControllerDoc.GetDefinition().FindState(stateId) == nullptr) {
            return false;
        }
        m_SoloPreviewStateId = stateId;
        m_Playing = true;
        m_ControllerCompiledRev = 0;
        RecompileControllerForPreview();
        return true;
    }

    void AnimationStudioPanel::ClearSoloPreviewState() {
        if (m_SoloPreviewStateId.empty()) return;
        m_SoloPreviewStateId.clear();
        m_ControllerCompiledRev = 0;
        RecompileControllerForPreview();
    }

    bool AnimationStudioPanel::OpenStateClipInClipMode(const AnimationId& stateId, std::string* outError) {
        auto fail = [&](const std::string& msg) {
            if (outError) *outError = msg;
            m_StatusBanner = msg;
            m_StatusIsError = true;
            return false;
        };
        const auto& ctrlDef = m_ControllerDoc.GetDefinition();
        const StateDefinition* st = ctrlDef.FindState(stateId);
        if (!st) st = ctrlDef.FindStateByName(stateId);
        if (!st) return fail("State not found in controller.");

        std::string clipRef = st->MotionAssetRef;
        if (clipRef.empty() && !st->BlendPoints.empty()) {
            clipRef = st->BlendPoints.front().ClipRef;
        }
        if (clipRef.empty()) return fail("State '" + st->Name + "' has no AnimationClip assigned.");

        const std::string ownerPath = !m_ControllerDoc.GetFilePath().empty()
            ? m_ControllerDoc.GetFilePath()
            : PathToUtf8(m_SkeletonPath);
        const std::filesystem::path resolvedClip = ResolveRefToAbsolute(clipRef, ownerPath);
        if (resolvedClip.empty() || !FileSystem::Exists(resolvedClip)) {
            return fail("Cannot resolve clip asset '" + clipRef + "'.");
        }

        if (m_ClipDoc.IsDirty() && !PathsReferToSameFile(PathFromUtf8(m_ClipDoc.GetFilePath()), resolvedClip)) {
            return fail("Clip document has unsaved edits; save or discard Clip changes first.");
        }

        // Preserve preview camera orientation/zoom/pan and socket preview state seamlessly across Mode jump.
        const float savedYaw = m_CameraYaw;
        const float savedPitch = m_CameraPitch;
        const float savedZoom = m_CameraZoom;
        const glm::vec3 savedPan = m_CameraPanOffset;
        const glm::vec3 savedCenter = m_PreviewFocusCenter;
        const float savedRadius = m_PreviewFocusRadius;
        const bool savedCamReset = m_PreviewCameraReset;
        const bool savedSockEnabled = m_TestSocketEnabled;
        const std::string savedSockBone = m_TestSocketBoneName;
        const glm::vec3 savedSockOffset = m_TestSocketOffset;
        const glm::vec3 savedSockRot = m_TestSocketRotEuler;
        const glm::vec3 savedSockScale = m_TestSocketScale;

        const bool opened = OpenAsset(resolvedClip, outError);

        m_CameraYaw = savedYaw;
        m_CameraPitch = savedPitch;
        m_CameraZoom = savedZoom;
        m_CameraPanOffset = savedPan;
        m_PreviewFocusCenter = savedCenter;
        m_PreviewFocusRadius = savedRadius;
        m_PreviewCameraReset = savedCamReset;
        m_TestSocketEnabled = savedSockEnabled;
        m_TestSocketBoneName = savedSockBone;
        m_TestSocketOffset = savedSockOffset;
        m_TestSocketRotEuler = savedSockRot;
        m_TestSocketScale = savedSockScale;
        SyncPreviewSocketProp();

        if (opened && m_OnOpenClip) {
            m_OnOpenClip(resolvedClip);
        }
        return opened;
    }

    bool AnimationStudioPanel::ReloadControllerDocument(bool discardDirty, std::string* outError) {
        std::string err;
        const LifecycleResult res = m_ControllerDoc.Reload(&err);
        if (res == LifecycleResult::Executed) {
            RefreshControllerAfterUndoRedo();
            m_StatusBanner = "Reloaded Controller: " + m_ControllerDoc.GetDefinition().Name;
            m_StatusIsError = false;
            return true;
        }
        if (res == LifecycleResult::PendingConfirmation) {
            if (!discardDirty) {
                err = "Unsaved controller changes present; confirm discard before reloading.";
                if (outError) *outError = err;
                m_StatusBanner = err;
                m_StatusIsError = true;
                return false;
            }
            if (m_ControllerDoc.ConfirmDiscardAndProceed(&err) == LifecycleResult::Executed) {
                RefreshControllerAfterUndoRedo();
                m_StatusBanner = "Reloaded Controller: " + m_ControllerDoc.GetDefinition().Name;
                m_StatusIsError = false;
                return true;
            }
            m_ControllerDoc.CancelPendingAction();
        }
        if (outError) *outError = err.empty() ? "Failed reloading controller from disk." : err;
        m_StatusBanner = outError ? *outError : err;
        m_StatusIsError = true;
        return false;
    }

    void AnimationStudioPanel::SetPreviewControllerParameterFloat(const std::string& name, float value) {
        if (!std::isfinite(value)) return;
        m_PreviewFloatCache[name] = value;
        if (m_PreviewControllerAnimator) {
            m_PreviewControllerAnimator->SetFloat(name, value);
        }
    }

    void AnimationStudioPanel::SetPreviewControllerParameterInt(const std::string& name, int32_t value) {
        m_PreviewIntCache[name] = value;
        if (m_PreviewControllerAnimator) {
            m_PreviewControllerAnimator->SetInt(name, value);
        }
    }

    void AnimationStudioPanel::SetPreviewControllerParameterBool(const std::string& name, bool value) {
        m_PreviewBoolCache[name] = value;
        if (m_PreviewControllerAnimator) {
            m_PreviewControllerAnimator->SetBool(name, value);
        }
    }

    void AnimationStudioPanel::TriggerPreviewControllerParameter(const std::string& name) {
        if (m_PreviewControllerAnimator) {
            m_PreviewControllerAnimator->SetTrigger(name);
        }
    }

    bool AnimationStudioPanel::BuildAndSavePoseSearchDatabase(const PoseSearchDatabaseDefinition& def,
                                                              const std::filesystem::path& outputPath,
                                                              std::string* outError) {
        auto fail = [&](const std::string& msg) {
            if (outError) *outError = msg;
            m_StatusBanner = msg;
            m_StatusIsError = true;
            return false;
        };
        if (!m_Skeleton) {
            return fail("No active skeleton loaded for PoseSearchDatabase build.");
        }
        if (outputPath.empty()) {
            return fail("Output path for PoseSearchDatabase cannot be empty.");
        }

        PoseSearchDatabaseDefinition finalDef = def;
        if (finalDef.Id.empty()) finalDef.Id = GenerateAnimationId();
        if (finalDef.Name.empty()) finalDef.Name = StripAssetExtension(PathToUtf8(outputPath.filename()));
        if (finalDef.SkeletonRef.empty() && !m_SkeletonPath.empty()) {
            finalDef.SkeletonRef = ToPreferredAssetRef(m_SkeletonPath);
        }
        if (finalDef.CompatibilitySignature.empty()) {
            finalDef.CompatibilitySignature = m_RigSignature;
        }

        std::vector<std::string> errs;
        if (!finalDef.Validate(&errs)) {
            return fail(errs.empty() ? "Invalid PoseSearchDatabase definition." : errs.front());
        }

        const std::string ownerPath = !m_ControllerDoc.GetFilePath().empty()
            ? m_ControllerDoc.GetFilePath()
            : PathToUtf8(m_SkeletonPath);

        std::vector<std::shared_ptr<const AnimationClip>> runtimeClips;
        runtimeClips.reserve(finalDef.ClipRefs.size());
        for (const auto& clipRef : finalDef.ClipRefs) {
            const std::filesystem::path clipAbs = ResolveRefToAbsolute(clipRef, ownerPath);
            if (clipAbs.empty() || !FileSystem::Exists(clipAbs)) {
                return fail("Cannot resolve clip asset for PoseSearchDatabase: " + clipRef);
            }
            AnimationClipDefinition clipDef;
            std::string loadErr;
            if (!AnimationAssetCodec::LoadAnimationClip(PathToUtf8(clipAbs), clipDef, &loadErr)) {
                return fail(loadErr.empty() ? ("Failed loading clip: " + clipRef) : loadErr);
            }
            auto clip = BuildRuntimeClipFromDef(clipDef, m_Skeleton);
            if (!clip) {
                return fail("Failed building runtime clip: " + clipRef);
            }
            runtimeClips.push_back(std::move(clip));
        }

        std::shared_ptr<PoseSearchDatabase> builtDb;
        std::string buildErr;
        if (!PoseSearchDatabase::BuildFromClips(finalDef, *m_Skeleton, runtimeClips, builtDb, &buildErr) || !builtDb) {
            return fail(buildErr.empty() ? "Failed building PoseSearchDatabase KD-tree." : buildErr);
        }

        std::error_code ec;
        if (outputPath.has_parent_path()) {
            std::filesystem::create_directories(outputPath.parent_path(), ec);
        }
        std::string saveErr;
        if (!AnimationAssetCodec::SavePoseSearchDatabase(PathToUtf8(outputPath), finalDef, &saveErr)) {
            return fail(saveErr.empty() ? "Failed saving PoseSearchDatabase asset." : saveErr);
        }

        NotifyPublished(outputPath);
        m_StatusBanner = "Saved PoseSearchDatabase: " + finalDef.Name;
        m_StatusIsError = false;
        return true;
    }

    void AnimationStudioPanel::ResetControllerPreviewParametersToDefaults() {
        m_PreviewFloatCache.clear();
        m_PreviewIntCache.clear();
        m_PreviewBoolCache.clear();
        m_PreviewRecentEvents.clear();
        if (!m_PreviewControllerAnimator) return;
        m_PreviewControllerAnimator->Reset();
        for (const auto& p : m_ControllerDoc.GetDefinition().Parameters) {
            if (p.Type == AnimatorParameterType::Float) {
                const float v = std::holds_alternative<float>(p.Default) ? std::get<float>(p.Default) : 0.0f;
                m_PreviewControllerAnimator->SetFloat(p.Name, v);
            } else if (p.Type == AnimatorParameterType::Int) {
                const int32_t v = std::holds_alternative<int32_t>(p.Default) ? std::get<int32_t>(p.Default) : 0;
                m_PreviewControllerAnimator->SetInt(p.Name, v);
            } else if (p.Type == AnimatorParameterType::Bool) {
                const bool v = std::holds_alternative<bool>(p.Default) ? std::get<bool>(p.Default) : false;
                m_PreviewControllerAnimator->SetBool(p.Name, v);
            }
        }
        m_PreviewControllerAnimator->Update(0.0f);
        if (auto& sm = m_PreviewControllerAnimator->GetStateMachine()) {
            sm->ClearCommittedEvents();
        }
        SyncPreviewSocketProp();
    }

    ActionCommandResult AnimationStudioPanel::TriggerPreviewControllerAction(const std::string& name) {
        if (!m_PreviewControllerAnimator) {
            return {};
        }
        const ActionCommandResult res = m_PreviewControllerAnimator->TriggerAction(name);
        SyncPreviewSocketProp();
        return res;
    }

    void AnimationStudioPanel::StepControllerPreview(float dt) {
        if (m_ControllerCompiledRev != m_ControllerDoc.GetCurrentRevision()) {
            RecompileControllerForPreview();
        }
        if (!m_PreviewControllerAnimator) return;
        m_PreviewControllerAnimator->Update(std::max(0.0f, dt));
        for (const auto& ev : m_PreviewControllerAnimator->GetCommittedEvents()) {
            m_PreviewRecentEvents.push_back(ev.EventName + (ev.FromAction ? " [Action]" : ""));
            if (m_PreviewRecentEvents.size() > 16) {
                m_PreviewRecentEvents.erase(m_PreviewRecentEvents.begin());
            }
        }
        if (auto& sm = m_PreviewControllerAnimator->GetStateMachine()) {
            sm->ClearCommittedEvents();
        }
        if (m_PreviewScene && m_PreviewActor && m_PreviewActor.HasComponent<AnimatorComponent>()) {
            auto& ac = m_PreviewActor.GetComponent<AnimatorComponent>();
            ac.AllowSceneEventDispatch = false;
            ac.ApplyRootMotion = false;
            ac.HasPresentationHistory = false;
            ac.AnimatorInstance = m_PreviewControllerAnimator;
            ++ac.ExecutedPoseEvalCount;
        }
        SyncPreviewSocketProp();
    }

    ControllerLiveTelemetry AnimationStudioPanel::GetControllerTelemetry() const {
        ControllerLiveTelemetry t;
        t.HasValidProgram = (m_LastValidProgram != nullptr);
        if (m_LastValidProgram) {
            t.TotalOps = static_cast<uint32_t>(m_LastValidProgram->Ops.size());
            t.RequiredRegisters = m_LastValidProgram->RequiredPoseRegisters;
        }
        if (m_PreviewControllerAnimator && m_PreviewControllerAnimator->GetStateMachine()) {
            const auto& sm = *m_PreviewControllerAnimator->GetStateMachine();
            const auto& ist = sm.GetInstanceState();
            t.ActiveStateName = sm.GetCurrentStateName();
            t.NormalizedPhase = static_cast<float>(ist.GetCurrentNormalizedPhase());
            t.IsTransitioning = sm.IsTransitioning();
            t.TransitionProgress = sm.GetTransitionProgress();
            t.IsInertializing = ist.IsInertializing();
            t.InertializeProgress = ist.GetInertializeProgress();
            t.ExecutedOps = ist.GetLastActiveOpCount();
            t.PrunedOps = ist.GetLastPrunedOpCount();
            if (m_LastValidProgram) {
                const int32_t curIdx = ist.GetCurrentStateIndex();
                if (curIdx >= 0 && static_cast<size_t>(curIdx) < m_LastValidProgram->States.size()) {
                    t.ActiveHierarchyPath = m_LastValidProgram->States[static_cast<size_t>(curIdx)].HierarchyPath;
                }
                if (t.ActiveHierarchyPath.empty() && !t.ActiveStateName.empty()) {
                    t.ActiveHierarchyPath = "Root / " + t.ActiveStateName;
                }
                const int32_t tgtIdx = ist.GetTargetStateIndex();
                if (t.IsTransitioning && tgtIdx >= 0) {
                    for (const auto& ct : m_LastValidProgram->Transitions) {
                        if ((ct.FromStateIndex == curIdx || ct.IsAnyState) && ct.ToStateIndex == tgtIdx) {
                            t.ActiveTransitionSourceId = ct.SourceTransitionId;
                            t.ActiveTransitionAliasId = ct.SourceAliasId;
                            t.ActiveTransitionConduitIds = ct.SourceConduitIds;
                            break;
                        }
                    }
                }
                const auto& curveVals = ist.GetCurveValues();
                for (size_t c = 0; c < m_LastValidProgram->CurveNames.size() && c < curveVals.size(); ++c) {
                    t.CurveValues.emplace_back(m_LastValidProgram->CurveNames[c], curveVals[c]);
                }
            }
        }
        t.RecentEventCount = m_PreviewRecentEvents.size();
        return t;
    }

    namespace {
        std::string TrimFloatString(float v) {
            char buf[32];
            std::snprintf(buf, sizeof(buf), "%.2f", v);
            std::string s(buf);
            while (s.find('.') != std::string::npos && !s.empty() && s.back() == '0') {
                s.pop_back();
            }
            if (!s.empty() && s.back() == '.') s.pop_back();
            if (s == "-0") s = "0";
            return s;
        }

        std::string FormatSingleCondition(const AnimatorControllerDefinition& def, const ConditionDefinition& c) {
            const ParameterDefinition* pDef = def.FindParameter(c.Parameter);
            if (!pDef) pDef = def.FindParameterByName(c.Parameter);
            const std::string pName = pDef ? pDef->Name : (c.Parameter.empty() ? "?" : c.Parameter);
            switch (c.Operator) {
                case ConditionOperator::AlwaysTrue: return "Always";
                case ConditionOperator::IsTrue:     return pName;
                case ConditionOperator::IsFalse:    return "!" + pName;
                case ConditionOperator::Triggered:  return pName + "!";
                default: break;
            }
            std::string valStr;
            if (std::holds_alternative<float>(c.Operand)) {
                valStr = TrimFloatString(std::get<float>(c.Operand));
            } else if (std::holds_alternative<int32_t>(c.Operand)) {
                valStr = std::to_string(std::get<int32_t>(c.Operand));
            } else if (std::holds_alternative<bool>(c.Operand)) {
                valStr = std::get<bool>(c.Operand) ? "true" : "false";
            } else {
                valStr = "?";
            }
            return pName + " " + ConditionOpLabel(c.Operator) + " " + valStr;
        }

        std::string FormatExitTimeLabel(const TransitionDefinition& tr) {
            if (!tr.HasExitTime) return {};
            const int pct = static_cast<int>(std::lround(std::clamp(tr.ExitPhase, 0.0f, 1.0f) * 100.0f));
            return (pct >= 99) ? "Exit" : ("Exit " + std::to_string(pct) + "%");
        }
        std::string FormatConditionGroupsSummary(const AnimatorControllerDefinition& def,
                                                 const std::vector<ConditionGroupDefinition>& groups,
                                                 size_t maxChars = 0) {
            std::string result;
            for (const auto& grp : groups) {
                if (grp.Conditions.empty()) continue;
                std::string grpStr;
                for (const auto& c : grp.Conditions) {
                    if (!grpStr.empty()) grpStr += " & ";
                    grpStr += FormatSingleCondition(def, c);
                }
                if (!result.empty()) result += " | ";
                result += grpStr;
            }
            if (result.empty()) {
                result = "Always";
            }
            if (maxChars > 3 && result.size() > maxChars) {
                result = result.substr(0, maxChars - 3) + "...";
            }
            return result;
        }
    } // namespace

    std::string AnimationStudioPanel::FormatTransitionConditionSummary(const AnimatorControllerDefinition& def,
                                                                       const TransitionDefinition& tr,
                                                                       size_t maxChars) {
        std::string result;
        auto appendGroup = [&](const std::vector<ConditionDefinition>& conds) {
            if (conds.empty()) return;
            std::string grpStr;
            for (const auto& c : conds) {
                if (!grpStr.empty()) grpStr += " & ";
                grpStr += FormatSingleCondition(def, c);
            }
            if (!result.empty()) result += " | ";
            result += grpStr;
        };

        if (!tr.ConditionGroups.empty()) {
            for (const auto& grp : tr.ConditionGroups) {
                appendGroup(grp.Conditions);
            }
        } else if (!tr.AllConditions.empty()) {
            appendGroup(tr.AllConditions);
        }

        if (tr.HasExitTime) {
            const std::string exitStr = FormatExitTimeLabel(tr);
            if (!result.empty()) result += " & ";
            result += exitStr;
        }
        if (result.empty()) {
            result = "Immediate";
        }
        if (maxChars > 3 && result.size() > maxChars) {
            result = result.substr(0, maxChars - 3) + "...";
        }
        return result;
    }

    std::string AnimationStudioPanel::FormatTransitionTooltip(const AnimatorControllerDefinition& def,
                                                              const TransitionDefinition& tr) {
        const std::string fromName = tr.IsAnyState ? "Any State" : ResolveControllerNodeName(def, tr.FromState);
        const std::string toName = ResolveControllerNodeName(def, tr.ToState);

        char hdrBuf[256];
        std::snprintf(hdrBuf, sizeof(hdrBuf), "%s -> %s  [%s %.2fs]",
                      fromName.c_str(), toName.c_str(),
                      tr.BlendMode == TransitionBlendMode::Inertialize ? "Inertial" : "Fade",
                      tr.CrossfadeSeconds);
        std::string tip(hdrBuf);
        if (tr.HasExitTime) {
            tip += "  ·  " + FormatExitTimeLabel(tr);
        }
        if (tr.Priority != 0) {
            tip += "  ·  Priority " + std::to_string(tr.Priority);
        }

        if (tr.ConditionGroups.size() > 1) {
            tip += "\nConditions (OR of AND):";
            for (size_t gi = 0; gi < tr.ConditionGroups.size(); ++gi) {
                if (tr.ConditionGroups[gi].Conditions.empty()) continue;
                std::string grpStr;
                for (const auto& c : tr.ConditionGroups[gi].Conditions) {
                    if (!grpStr.empty()) grpStr += " & ";
                    grpStr += FormatSingleCondition(def, c);
                }
                tip += "\n  ";
                if (gi > 0) tip += "OR ";
                tip += grpStr;
            }
        } else {
            tip += "\n" + FormatTransitionConditionSummary(def, tr, 0);
        }
        return tip;
    }

    void AnimationStudioPanel::ShowAnyStateInActiveScope(glm::vec2 graphPos) {
        const auto& def = m_ControllerDoc.GetDefinition();
        const AnimationId activeScope = (!m_ActiveSubMachineId.empty() && def.FindSubStateMachine(m_ActiveSubMachineId))
            ? m_ActiveSubMachineId
            : AnimationId{};
        m_VisibleAnyStateScopes.insert(activeScope);
        m_AnyStateGraphPosByScope[activeScope] = graphPos;
    }

    void AnimationStudioPanel::HideAnyStateInActiveScope() {
        const auto& def = m_ControllerDoc.GetDefinition();
        const AnimationId activeScope = (!m_ActiveSubMachineId.empty() && def.FindSubStateMachine(m_ActiveSubMachineId))
            ? m_ActiveSubMachineId
            : AnimationId{};
        m_VisibleAnyStateScopes.erase(activeScope);
    }

    void AnimationStudioPanel::SetAnyStatePositionInActiveScope(glm::vec2 graphPos) {
        const auto& def = m_ControllerDoc.GetDefinition();
        const AnimationId activeScope = (!m_ActiveSubMachineId.empty() && def.FindSubStateMachine(m_ActiveSubMachineId))
            ? m_ActiveSubMachineId
            : AnimationId{};
        m_AnyStateGraphPosByScope[activeScope] = graphPos;
    }

    NodeCanvasModel AnimationStudioPanel::BuildControllerCanvasModel() const {
        NodeCanvasModel model;
        model.StateMachineEdgeRouting = true;
        model.FocusDimUnrelatedWires = true;
        model.ShowWireLabelsOnlyWhenFocused = !m_ControllerShowAllWireLabels;
        const auto& def = m_ControllerDoc.GetDefinition();
        const auto& sel = m_ControllerDoc.GetSelection();

        const SubStateMachineDefinition* activeSub = m_ActiveSubMachineId.empty()
            ? nullptr
            : def.FindSubStateMachine(m_ActiveSubMachineId);
        const AnimationId activeScope = activeSub ? activeSub->Id : AnimationId{};
        const AnimationId scopeEntryId = activeSub ? activeSub->EntryStateId : def.EntryStateId;

        const auto* sm = (m_PreviewControllerAnimator && m_PreviewControllerAnimator->GetStateMachine())
            ? m_PreviewControllerAnimator->GetStateMachine().get()
            : nullptr;
        const AnimatorInstanceState* ist = sm ? &sm->GetInstanceState() : nullptr;

        // Node ID 1 reserved for AnyState (on-demand: shown only when used by a transition or explicitly created)
        bool hasScopedAnyStateTransitions = false;
        for (const auto& tr : def.Transitions) {
            if (tr.IsAnyState && tr.ScopeSubMachineId == activeScope) {
                hasScopedAnyStateTransitions = true;
                break;
            }
        }
        if (hasScopedAnyStateTransitions || m_VisibleAnyStateScopes.count(activeScope) > 0) {
            glm::vec2 anyPos{ -260.0f, -80.0f };
            if (auto it = m_AnyStateGraphPosByScope.find(activeScope); it != m_AnyStateGraphPosByScope.end()) {
                anyPos = it->second;
            }
            NodeCanvasNode anyNode;
            anyNode.ID = kCanvasNodeAnyState;
            anyNode.Title = "Any State";
            anyNode.Subtitle = activeScope.empty() ? "Global Transitions" : "Scoped Transitions";
            anyNode.Position = { anyPos.x, anyPos.y };
            anyNode.MinWidth = 152.0f;
            anyNode.HeaderColor = IM_COL32(78, 54, 88, 255);
            anyNode.Outputs.push_back({ "Out", "Transition", IM_COL32(198, 168, 214, 255), false, "" });
            model.Nodes.push_back(std::move(anyNode));
        }

        std::unordered_map<AnimationId, uint64_t> nodeIdByAnimId;
        nodeIdByAnimId.reserve(def.States.size() + def.StateAliases.size() + def.Conduits.size() + def.SubStateMachines.size());

        const int32_t activeIdx = ist ? ist->GetCurrentStateIndex() : -1;
        const int32_t targetIdx = ist ? ist->GetTargetStateIndex() : -1;
        const float activePhase = ist ? static_cast<float>(ist->GetCurrentNormalizedPhase()) : 0.0f;

        std::string activeHierarchyPath;
        if (m_LastValidProgram && activeIdx >= 0 && static_cast<size_t>(activeIdx) < m_LastValidProgram->States.size()) {
            activeHierarchyPath = m_LastValidProgram->States[static_cast<size_t>(activeIdx)].HierarchyPath;
        }

        auto isSubMachineDescendantActive = [&](const AnimationId& subId, const std::string& subName) -> bool {
            if (!activeHierarchyPath.empty() && !subName.empty()) {
                const std::string token = " / " + subName + " / ";
                if (activeHierarchyPath.find(token) != std::string::npos) return true;
            }
            if (!m_LastValidProgram || activeIdx < 0 || static_cast<size_t>(activeIdx) >= m_LastValidProgram->States.size()) {
                return false;
            }
            const AnimationId& activeStateId = m_LastValidProgram->States[static_cast<size_t>(activeIdx)].Id;
            const StateDefinition* stDef = def.FindState(activeStateId);
            if (!stDef) return false;
            AnimationId cur = stDef->ParentSubMachineId;
            std::unordered_set<AnimationId> visited;
            while (!cur.empty() && visited.insert(cur).second) {
                if (cur == subId) return true;
                const auto* ps = def.FindSubStateMachine(cur);
                cur = ps ? ps->ParentSubMachineId : AnimationId{};
            }
            return false;
        };

        auto truncateLabel = [](std::string s, size_t maxChars) -> std::string {
            if (maxChars > 3 && s.size() > maxChars) {
                return s.substr(0, maxChars - 3) + "...";
            }
            return s;
        };

        auto getParentScope = [&](const AnimationId& id) -> AnimationId {
            if (const auto* s = def.FindState(id)) return s->ParentSubMachineId;
            if (const auto* al = def.FindStateAlias(id)) return al->ParentSubMachineId;
            if (const auto* cd = def.FindConduit(id)) return cd->ParentSubMachineId;
            if (const auto* sub = def.FindSubStateMachine(id)) return sub->ParentSubMachineId;
            return {};
        };

        auto projectToActiveScope = [&](const AnimationId& id) -> uint64_t {
            if (auto it = nodeIdByAnimId.find(id); it != nodeIdByAnimId.end()) {
                return it->second;
            }
            AnimationId cur = getParentScope(id);
            std::unordered_set<AnimationId> visited;
            while (!cur.empty() && visited.insert(cur).second) {
                if (auto it = nodeIdByAnimId.find(cur); it != nodeIdByAnimId.end()) {
                    return it->second;
                }
                cur = getParentScope(cur);
            }
            return 0;
        };

        for (size_t i = 0; i < def.States.size(); ++i) {
            const auto& st = def.States[i];
            if (st.ParentSubMachineId != activeScope) continue;
            const uint64_t nid = EncodeCanvasStateId(i);
            nodeIdByAnimId[st.Id] = nid;

            NodeCanvasNode node;
            node.ID = nid;
            const bool isEntry = (!scopeEntryId.empty() && scopeEntryId == st.Id);
            node.Title = isEntry ? (st.Name + " [Entry]") : st.Name;
            if (st.NodeType == AnimationNodeType::Clip && !st.MotionAssetRef.empty()) {
                node.Subtitle = truncateLabel("Clip · " + PathToUtf8(PathFromUtf8(st.MotionAssetRef).stem()), 26);
            } else {
                node.Subtitle = StateNodeTypeLabel(st.NodeType);
            }
            node.Position = { st.GraphPosition.x, st.GraphPosition.y };
            node.MinWidth = 188.0f;

            if (isEntry) {
                node.HeaderColor = IM_COL32(46, 86, 62, 255);
            } else if (st.NodeType == AnimationNodeType::BlendSpace1D) {
                node.HeaderColor = IM_COL32(52, 74, 96, 255);
            } else if (st.NodeType == AnimationNodeType::BlendSpace2D) {
                node.HeaderColor = IM_COL32(44, 82, 92, 255);
            } else if (st.NodeType == AnimationNodeType::MotionMatching) {
                node.HeaderColor = IM_COL32(74, 58, 98, 255);
            } else {
                node.HeaderColor = IM_COL32(54, 68, 86, 255);
            }

            node.Selected = (sel.Kind == ControllerSelectionKind::State && sel.SelectedId == st.Id);
            node.HasError = std::find(m_ControllerErrorNodeIds.begin(), m_ControllerErrorNodeIds.end(), st.Id) != m_ControllerErrorNodeIds.end();
            if (node.HasError && !m_ControllerErrors.empty()) {
                node.DiagnosticText = m_ControllerErrors.front().substr(0, std::min<size_t>(42, m_ControllerErrors.front().size()));
            }

            int32_t progStateIdx = -1;
            if (m_LastValidProgram) {
                progStateIdx = m_LastValidProgram->FindStateIndex(st.Id);
                if (progStateIdx < 0) progStateIdx = m_LastValidProgram->FindStateIndex(st.Name);
            }
            node.IsActive = (progStateIdx >= 0 && (progStateIdx == activeIdx || (ist && ist->IsTransitioning() && progStateIdx == targetIdx)));
            if (node.IsActive && progStateIdx == activeIdx) {
                node.NormalizedPhase = activePhase;
            }

            node.Inputs.push_back({ "In", "Transition", IM_COL32(196, 210, 232, 255), false, StateNodeTypeLabel(st.NodeType) });
            node.Outputs.push_back({ "Out", "Transition", IM_COL32(196, 210, 232, 255), false, st.MotionAssetRef.empty() ? "" : PathToUtf8(PathFromUtf8(st.MotionAssetRef).stem()) });
            model.Nodes.push_back(std::move(node));
        }

        const bool isFading = (sm && sm->IsTransitioning());
        const float fadeProg = isFading ? sm->GetTransitionProgress() : 0.0f;

        AnimationId activeTrSourceId;
        AnimationId activeTrAliasId;
        std::vector<AnimationId> activeTrConduitIds;
        if (isFading && m_LastValidProgram && targetIdx >= 0) {
            for (const auto& ct : m_LastValidProgram->Transitions) {
                if ((ct.FromStateIndex == activeIdx || ct.IsAnyState) && ct.ToStateIndex == targetIdx) {
                    activeTrSourceId = ct.SourceTransitionId;
                    activeTrAliasId = ct.SourceAliasId;
                    activeTrConduitIds = ct.SourceConduitIds;
                    break;
                }
            }
        }

        // State Alias fan-out source nodes in active scope
        for (size_t i = 0; i < def.StateAliases.size(); ++i) {
            const auto& alias = def.StateAliases[i];
            if (alias.ParentSubMachineId != activeScope) continue;
            const uint64_t nid = EncodeCanvasAliasId(i);
            nodeIdByAnimId[alias.Id] = nid;

            NodeCanvasNode node;
            node.ID = nid;
            node.Title = alias.Name;
            if (alias.GlobalAllStates) {
                node.Subtitle = "Alias · All States";
            } else if (alias.MemberStateIds.empty()) {
                node.Subtitle = "Alias · (no members)";
            } else {
                std::string memberList;
                const size_t shown = std::min<size_t>(2, alias.MemberStateIds.size());
                for (size_t mi = 0; mi < shown; ++mi) {
                    if (mi > 0) memberList += ", ";
                    memberList += ResolveControllerNodeName(def, alias.MemberStateIds[mi]);
                }
                if (alias.MemberStateIds.size() > 2) {
                    memberList += " +" + std::to_string(alias.MemberStateIds.size() - 2);
                }
                node.Subtitle = truncateLabel("Alias · " + memberList, 30);
            }
            node.Position = { alias.GraphPosition.x, alias.GraphPosition.y };
            node.MinWidth = 208.0f;
            node.HeaderColor = IM_COL32(96, 52, 110, 255);
            node.Selected = (sel.Kind == ControllerSelectionKind::StateAlias && sel.SelectedId == alias.Id);
            node.IsActive = (!activeTrAliasId.empty() && alias.Id == activeTrAliasId);
            node.HasError = std::find(m_ControllerErrorNodeIds.begin(), m_ControllerErrorNodeIds.end(), alias.Id) != m_ControllerErrorNodeIds.end();
            node.Outputs.push_back({ "Out", "Transition", IM_COL32(214, 174, 228, 255), false, alias.GlobalAllStates ? "All States" : "" });
            model.Nodes.push_back(std::move(node));
        }

        // Conduit shared gate nodes in active scope
        for (size_t i = 0; i < def.Conduits.size(); ++i) {
            const auto& conduit = def.Conduits[i];
            if (conduit.ParentSubMachineId != activeScope) continue;
            const uint64_t nid = EncodeCanvasConduitId(i);
            nodeIdByAnimId[conduit.Id] = nid;

            NodeCanvasNode node;
            node.ID = nid;
            const bool isEntry = (!scopeEntryId.empty() && scopeEntryId == conduit.Id);
            node.Title = isEntry ? (conduit.Name + " [Entry]") : conduit.Name;
            node.Subtitle = "Gate · " + FormatConditionGroupsSummary(def, conduit.ConditionGroups, 24);
            node.Position = { conduit.GraphPosition.x, conduit.GraphPosition.y };
            node.MinWidth = 208.0f;
            node.HeaderColor = isEntry ? IM_COL32(46, 102, 86, 255) : IM_COL32(46, 92, 96, 255);
            node.Selected = (sel.Kind == ControllerSelectionKind::Conduit && sel.SelectedId == conduit.Id);
            node.IsActive = (std::find(activeTrConduitIds.begin(), activeTrConduitIds.end(), conduit.Id) != activeTrConduitIds.end());
            node.HasError = std::find(m_ControllerErrorNodeIds.begin(), m_ControllerErrorNodeIds.end(), conduit.Id) != m_ControllerErrorNodeIds.end();
            node.Inputs.push_back({ "In", "Transition", IM_COL32(168, 214, 218, 255), false, "Gate" });
            node.Outputs.push_back({ "Out", "Transition", IM_COL32(168, 214, 218, 255), false, FormatConditionGroupsSummary(def, conduit.ConditionGroups, 20) });
            model.Nodes.push_back(std::move(node));
        }

        // Sub-State Machine container nodes in active scope
        for (size_t i = 0; i < def.SubStateMachines.size(); ++i) {
            const auto& sub = def.SubStateMachines[i];
            if (sub.ParentSubMachineId != activeScope) continue;
            const uint64_t nid = EncodeCanvasSubMachineId(i);
            nodeIdByAnimId[sub.Id] = nid;

            size_t childStateCount = 0;
            size_t childSubCount = 0;
            for (const auto& s : def.States) if (s.ParentSubMachineId == sub.Id) ++childStateCount;
            for (const auto& cs : def.SubStateMachines) if (cs.ParentSubMachineId == sub.Id) ++childSubCount;

            NodeCanvasNode node;
            node.ID = nid;
            const bool isEntry = (!scopeEntryId.empty() && scopeEntryId == sub.Id);
            node.Title = isEntry ? (sub.Name + " [Entry]") : sub.Name;
            if (childSubCount > 0) {
                node.Subtitle = "Sub-FSM · " + std::to_string(childStateCount) + " states · " + std::to_string(childSubCount) + " sub · 2x Click";
            } else {
                node.Subtitle = "Sub-FSM · " + std::to_string(childStateCount) + " states · 2x Click";
            }
            node.Position = { sub.GraphPosition.x, sub.GraphPosition.y };
            node.MinWidth = 216.0f;
            node.HeaderColor = isEntry ? IM_COL32(66, 98, 52, 255) : IM_COL32(108, 76, 44, 255);
            node.Selected = (sel.Kind == ControllerSelectionKind::SubStateMachine && sel.SelectedId == sub.Id);
            node.IsActive = isSubMachineDescendantActive(sub.Id, sub.Name);
            node.HasError = std::find(m_ControllerErrorNodeIds.begin(), m_ControllerErrorNodeIds.end(), sub.Id) != m_ControllerErrorNodeIds.end();
            node.Inputs.push_back({ "In", "Transition", IM_COL32(226, 198, 162, 255), false, "Sub-FSM" });
            node.Outputs.push_back({ "Out", "Transition", IM_COL32(226, 198, 162, 255), false, "2x Click" });
            model.Nodes.push_back(std::move(node));
        }

        bool hasExternalIncoming = false;
        bool hasExternalOutgoing = false;

        for (size_t ti = 0; ti < def.Transitions.size(); ++ti) {
            const auto& tr = def.Transitions[ti];
            if (tr.IsAnyState && tr.ScopeSubMachineId != activeScope) continue;
            uint64_t fromNode = tr.IsAnyState
                ? kCanvasNodeAnyState
                : projectToActiveScope(tr.FromState);
            uint64_t toNode = projectToActiveScope(tr.ToState);
            const bool fromExact = tr.IsAnyState || (nodeIdByAnimId.count(tr.FromState) > 0);
            const bool toExact = (nodeIdByAnimId.count(tr.ToState) > 0);

            std::string wireLabel = FormatTransitionConditionSummary(def, tr, 26);
            if (fromNode != 0 && toNode != 0) {
                if (fromNode == toNode && !tr.IsAnyState && tr.FromState != tr.ToState) {
                    continue; // Internal transition inside the same child Sub-FSM
                }
                if (!fromExact && toExact) {
                    wireLabel = ResolveControllerNodeName(def, tr.FromState) + " -> " + wireLabel;
                } else if (fromExact && !toExact) {
                    wireLabel = "-> " + ResolveControllerNodeName(def, tr.ToState) + ": " + wireLabel;
                } else if (!fromExact && !toExact) {
                    wireLabel = ResolveControllerNodeName(def, tr.FromState) + " -> " +
                                ResolveControllerNodeName(def, tr.ToState) + ": " + wireLabel;
                }
            } else if (!activeScope.empty() && fromNode == 0 && toNode != 0) {
                fromNode = kCanvasNodeSubEntry;
                hasExternalIncoming = true;
                wireLabel = ResolveControllerNodeName(def, tr.FromState) + " -> " + wireLabel;
            } else if (!activeScope.empty() && fromNode != 0 && toNode == 0) {
                toNode = kCanvasNodeSubExit;
                hasExternalOutgoing = true;
                wireLabel = "-> " + ResolveControllerNodeName(def, tr.ToState) + ": " + wireLabel;
            } else {
                continue;
            }

            NodeCanvasWire w;
            w.WireID = static_cast<uint64_t>(1 + ti);
            w.FromNodeID = fromNode;
            w.FromPin = "Out";
            w.ToNodeID = toNode;
            w.ToPin = "In";
            w.Directed = true;
            w.Selected = (sel.Kind == ControllerSelectionKind::Transition && sel.SelectedId == tr.Id);
            w.Color = (tr.BlendMode == TransitionBlendMode::Inertialize)
                ? IM_COL32(216, 154, 60, 225)
                : IM_COL32(168, 174, 184, 215);

            w.Label = truncateLabel(std::move(wireLabel), 36);
            w.Tooltip = FormatTransitionTooltip(def, tr);

            if (isFading && !activeTrSourceId.empty() && tr.Id == activeTrSourceId) {
                w.FadeHighlight = fadeProg;
            } else if (isFading && sm && !tr.IsAnyState) {
                const auto* fromSt = def.FindState(tr.FromState);
                if (fromSt && sm->GetCurrentStateName() == fromSt->Name &&
                    m_LastValidProgram && targetIdx >= 0 && static_cast<size_t>(targetIdx) < m_LastValidProgram->States.size() &&
                    m_LastValidProgram->States[targetIdx].Id == tr.ToState) {
                    w.FadeHighlight = fadeProg;
                }
            }
            model.Wires.push_back(std::move(w));
        }

        // Unity-style portal nodes when viewing inside a Sub-State Machine
        if (!activeScope.empty() && activeSub) {
            bool hasScopedBounds = false;
            float minX = 0.0f;
            float maxX = 0.0f;
            float minY = 0.0f;
            float maxY = 0.0f;
            for (const auto& n : model.Nodes) {
                if (n.ID == kCanvasNodeAnyState) continue;
                if (!hasScopedBounds) {
                    minX = maxX = n.Position[0];
                    minY = maxY = n.Position[1];
                    hasScopedBounds = true;
                } else {
                    minX = std::min(minX, n.Position[0]);
                    maxX = std::max(maxX, n.Position[0]);
                    minY = std::min(minY, n.Position[1]);
                    maxY = std::max(maxY, n.Position[1]);
                }
            }
            if (!hasScopedBounds) {
                minX = 80.0f;
                maxX = 400.0f;
                minY = maxY = 160.0f;
            }
            const float centerY = (minY + maxY) * 0.5f;

            std::string parentScopeName = "Root";
            if (!activeSub->ParentSubMachineId.empty()) {
                if (const auto* parentSub = def.FindSubStateMachine(activeSub->ParentSubMachineId)) {
                    parentScopeName = parentSub->Name.empty() ? parentSub->Id : parentSub->Name;
                }
            }

            if (hasExternalIncoming) {
                glm::vec2 inPos{ minX - 280.0f, centerY };
                if (auto it = m_SubEntryGraphPosByScope.find(activeScope); it != m_SubEntryGraphPosByScope.end()) {
                    inPos = it->second;
                }
                NodeCanvasNode inPortal;
                inPortal.ID = kCanvasNodeSubEntry;
                inPortal.Title = "External In";
                inPortal.Subtitle = "From " + parentScopeName;
                inPortal.Position = { inPos.x, inPos.y };
                inPortal.MinWidth = 188.0f;
                inPortal.HeaderColor = IM_COL32(58, 86, 108, 255);
                inPortal.Outputs.push_back({ "Out", "Transition", IM_COL32(180, 212, 236, 255), false, "In" });
                model.Nodes.push_back(std::move(inPortal));
            }

            if (hasExternalOutgoing || m_VisibleSubExitScopes.count(activeScope) > 0) {
                glm::vec2 exitPos{ maxX + 320.0f, centerY };
                if (auto it = m_SubExitGraphPosByScope.find(activeScope); it != m_SubExitGraphPosByScope.end()) {
                    exitPos = it->second;
                }
                NodeCanvasNode exitPortal;
                exitPortal.ID = kCanvasNodeSubExit;
                exitPortal.Title = "(Up) " + parentScopeName;
                exitPortal.Subtitle = "Exit to Parent · 2x Click";
                exitPortal.Position = { exitPos.x, exitPos.y };
                exitPortal.MinWidth = 196.0f;
                exitPortal.HeaderColor = IM_COL32(84, 72, 58, 255);
                exitPortal.Inputs.push_back({ "In", "Transition", IM_COL32(220, 200, 174, 255), false, "Exit" });
                model.Nodes.push_back(std::move(exitPortal));
            }
        }

        // Dashed non-interactive membership guide wires from member states -> StateAlias
        for (size_t i = 0; i < def.StateAliases.size(); ++i) {
            const auto& alias = def.StateAliases[i];
            if (alias.ParentSubMachineId != activeScope || alias.GlobalAllStates) continue;
            auto itAlias = nodeIdByAnimId.find(alias.Id);
            if (itAlias == nodeIdByAnimId.end()) continue;
            const uint64_t aliasNid = itAlias->second;
            for (const auto& mid : alias.MemberStateIds) {
                const uint64_t fromNid = projectToActiveScope(mid);
                if (fromNid == 0 || fromNid == aliasNid) continue;
                NodeCanvasWire gw;
                gw.WireID = 0;
                gw.FromNodeID = fromNid;
                gw.FromPin = "Out";
                gw.ToNodeID = aliasNid;
                gw.ToPin = "In";
                gw.Directed = true;
                gw.Dashed = true;
                gw.NonInteractive = true;
                gw.Color = IM_COL32(182, 128, 214, 155);
                model.Wires.push_back(std::move(gw));
            }
        }

        // Mark Connected flags after portal nodes are appended so portal sockets also render filled.
        (void)hasExternalOutgoing;
        for (const auto& w : model.Wires) {
            if (w.NonInteractive) continue;
            for (auto& n : model.Nodes) {
                if (n.ID == w.FromNodeID && !n.Outputs.empty()) n.Outputs.front().Connected = true;
                if (n.ID == w.ToNodeID && !n.Inputs.empty()) n.Inputs.front().Connected = true;
            }
        }

        model.Catalog = {
            { "Clip", "Animation Clip State", "States", "clip state motion", std::nullopt },
            { "BlendSpace1D", "1D BlendSpace State", "States", "blend 1d locomotion", std::nullopt },
            { "BlendSpace2D", "2D BlendSpace State", "States", "blend 2d delaunay strafe", std::nullopt },
            { "MotionMatching", "Motion Matching State", "States", "motion matching pose search database", std::nullopt },
            { "AnyState", "Any State", "Flow", "any state global scoped interrupt death hit", std::nullopt },
            { "StateAlias", "State Alias", "Flow", "alias fan out global source group", std::nullopt },
            { "Conduit", "Conduit Gate", "Flow", "conduit gate shared condition router", std::nullopt },
            { "SubStateMachine", "Sub-State Machine", "Hierarchy", "sub state machine folder group hierarchy", std::nullopt }
        };
        if (!activeScope.empty()) {
            model.Catalog.push_back({ "ExitPortal", "(Up) Exit Portal", "Hierarchy", "exit up parent return portal", std::nullopt });
        }
        model.OpenCreateMenuOnWireDrop = true;
        return model;
    }


} // namespace Kite
