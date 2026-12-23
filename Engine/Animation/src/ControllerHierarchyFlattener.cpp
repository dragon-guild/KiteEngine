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

#include "ControllerHierarchyFlattener.hpp"
#include <algorithm>
#include <unordered_set>

namespace Kite::Detail {

namespace {

    std::vector<ConditionGroupDefinition> CombineLegacyAndGroups(const TransitionDefinition& tr) {
        std::vector<ConditionGroupDefinition> groups = tr.ConditionGroups;
        if (!tr.AllConditions.empty()) {
            ConditionGroupDefinition legacy;
            legacy.Conditions = tr.AllConditions;
            groups.push_back(std::move(legacy));
        }
        return groups;
    }

    // Cartesian AND-product of two OR-of-AND ConditionGroup vectors.
    std::vector<ConditionGroupDefinition> MergeConditionGroupsAND(
        const std::vector<ConditionGroupDefinition>& a,
        const std::vector<ConditionGroupDefinition>& b) {
        if (a.empty()) return b;
        if (b.empty()) return a;
        std::vector<ConditionGroupDefinition> out;
        out.reserve(a.size() * b.size());
        for (const auto& ga : a) {
            for (const auto& gb : b) {
                ConditionGroupDefinition merged;
                merged.Conditions.reserve(ga.Conditions.size() + gb.Conditions.size());
                merged.Conditions.insert(merged.Conditions.end(), ga.Conditions.begin(), ga.Conditions.end());
                merged.Conditions.insert(merged.Conditions.end(), gb.Conditions.begin(), gb.Conditions.end());
                out.push_back(std::move(merged));
            }
        }
        return out;
    }

    bool IsEndpointRegularState(const AnimatorControllerDefinition& def, const AnimationId& id) {
        return def.FindState(id) != nullptr;
    }

    bool BuildSubMachineHierarchyPaths(const AnimatorControllerDefinition& def,
                                       std::unordered_map<AnimationId, std::string>& outSubPaths,
                                       std::string* outError) {
        std::unordered_map<AnimationId, const SubStateMachineDefinition*> subMap;
        subMap.reserve(def.SubStateMachines.size());
        for (const auto& sub : def.SubStateMachines) {
            subMap[sub.Id] = &sub;
        }

        for (const auto& sub : def.SubStateMachines) {
            std::vector<std::string> segments;
            std::unordered_set<AnimationId> visited;
            const SubStateMachineDefinition* cur = &sub;
            while (cur) {
                if (!visited.insert(cur->Id).second) {
                    if (outError) *outError = "SubStateMachine hierarchy cycle involving '" + cur->Name + "'";
                    return false;
                }
                segments.push_back(cur->Name.empty() ? cur->Id : cur->Name);
                if (cur->ParentSubMachineId.empty()) break;
                auto it = subMap.find(cur->ParentSubMachineId);
                if (it == subMap.end()) {
                    if (outError) *outError = "SubStateMachine '" + cur->Name + "' references missing parent '" + cur->ParentSubMachineId + "'";
                    return false;
                }
                cur = it->second;
            }
            std::string path = "Root";
            for (auto it = segments.rbegin(); it != segments.rend(); ++it) {
                path += " / " + *it;
            }
            outSubPaths[sub.Id] = std::move(path);
        }
        return true;
    }

    void CollectDescendantRegularStates(const AnimatorControllerDefinition& def,
                                        const AnimationId& subMachineId,
                                        std::unordered_set<AnimationId>& visitedSubs,
                                        std::vector<AnimationId>& outStateIds) {
        if (subMachineId.empty()) {
            for (const auto& s : def.States) {
                outStateIds.push_back(s.Id);
            }
            return;
        }
        if (!visitedSubs.insert(subMachineId).second) return;
        for (const auto& s : def.States) {
            if (s.ParentSubMachineId == subMachineId) {
                outStateIds.push_back(s.Id);
            }
        }
        for (const auto& child : def.SubStateMachines) {
            if (child.ParentSubMachineId == subMachineId) {
                CollectDescendantRegularStates(def, child.Id, visitedSubs, outStateIds);
            }
        }
    }

    bool ResolveSubMachineEntry(const AnimatorControllerDefinition& def,
                                const AnimationId& startId,
                                AnimationId& outResolvedId,
                                std::string* outError) {
        std::unordered_set<AnimationId> visited;
        AnimationId cur = startId;
        while (const SubStateMachineDefinition* sub = def.FindSubStateMachine(cur)) {
            if (!visited.insert(cur).second) {
                if (outError) *outError = "SubStateMachine entry cycle involving '" + sub->Name + "'";
                return false;
            }
            if (sub->EntryStateId.empty()) {
                if (outError) *outError = "SubStateMachine '" + sub->Name + "' requires an EntryStateId";
                return false;
            }
            cur = sub->EntryStateId;
        }
        outResolvedId = cur;
        return true;
    }

    bool ResolveConduitTargetPaths(
        const AnimatorControllerDefinition& def,
        const TransitionDefinition& baseOrigin,
        const AnimationId& sourceAliasId,
        const AnimationId& currentTargetId,
        const std::vector<ConditionGroupDefinition>& accumulatedConds,
        std::vector<AnimationId>& conduitStack,
        std::unordered_map<AnimationId, std::vector<const TransitionDefinition*>>& outgoingByNode,
        std::vector<FlattenedTransition>& outTransitions,
        std::string* outError) {

        AnimationId resolvedTarget;
        if (!ResolveSubMachineEntry(def, currentTargetId, resolvedTarget, outError)) {
            return false;
        }

        if (IsEndpointRegularState(def, resolvedTarget)) {
            if (!baseOrigin.IsAnyState && baseOrigin.FromState == resolvedTarget && !baseOrigin.CanTransitionToSelf) {
                return true;
            }
            FlattenedTransition ft;
            ft.Transition = baseOrigin;
            ft.Transition.ToState = resolvedTarget;
            ft.Transition.ConditionGroups = accumulatedConds;
            ft.Transition.AllConditions.clear();
            ft.SourceTransitionId = baseOrigin.Id;
            ft.SourceAliasId = sourceAliasId;
            ft.SourceConduitIds = conduitStack;
            if (!ft.SourceAliasId.empty() || !ft.SourceConduitIds.empty()) {
                ft.Transition.Id = baseOrigin.Id + "__flat_" + std::to_string(outTransitions.size());
            }
            outTransitions.push_back(std::move(ft));
            return true;
        }

        const ConduitDefinition* conduit = def.FindConduit(resolvedTarget);
        if (!conduit) {
            if (outError) *outError = "Transition '" + baseOrigin.Id + "' resolves to invalid target '" + resolvedTarget + "'";
            return false;
        }

        if (std::find(conduitStack.begin(), conduitStack.end(), conduit->Id) != conduitStack.end()) {
            if (outError) *outError = "Conduit cycle detected involving '" + conduit->Name + "'";
            return false;
        }

        conduitStack.push_back(conduit->Id);
        const std::vector<ConditionGroupDefinition> withGate =
            MergeConditionGroupsAND(accumulatedConds, conduit->ConditionGroups);

        auto itOut = outgoingByNode.find(conduit->Id);
        if (itOut != outgoingByNode.end()) {
            for (const TransitionDefinition* nextTr : itOut->second) {
                const std::vector<ConditionGroupDefinition> nextConds =
                    MergeConditionGroupsAND(withGate, CombineLegacyAndGroups(*nextTr));

                TransitionDefinition combinedOrigin = baseOrigin;
                combinedOrigin.CrossfadeSeconds = nextTr->CrossfadeSeconds;
                combinedOrigin.BlendMode = nextTr->BlendMode;
                combinedOrigin.Priority = std::max(baseOrigin.Priority, nextTr->Priority);
                combinedOrigin.AllowInterruption = baseOrigin.AllowInterruption || nextTr->AllowInterruption;
                combinedOrigin.CanTransitionToSelf = baseOrigin.CanTransitionToSelf || nextTr->CanTransitionToSelf;

                if (!ResolveConduitTargetPaths(
                        def, combinedOrigin, sourceAliasId, nextTr->ToState,
                        nextConds, conduitStack, outgoingByNode, outTransitions, outError)) {
                    conduitStack.pop_back();
                    return false;
                }
            }
        }
        conduitStack.pop_back();
        return true;
    }

} // namespace

bool FlattenControllerHierarchy(const AnimatorControllerDefinition& def,
                                FlattenedControllerGraph& outFlat,
                                std::string* outError) {
    outFlat = {};

    // Fast path for flat controllers with no aliases, conduits, or sub-state machines.
    if (def.StateAliases.empty() && def.Conduits.empty() && def.SubStateMachines.empty()) {
        outFlat.ResolvedEntryStateId = def.EntryStateId;
        outFlat.StateHierarchyPaths.reserve(def.States.size());
        for (const auto& s : def.States) {
            outFlat.StateHierarchyPaths[s.Id] = "Root / " + s.Name;
        }
        outFlat.Transitions.reserve(def.Transitions.size());
        for (const auto& t : def.Transitions) {
            FlattenedTransition ft;
            ft.Transition = t;
            ft.SourceTransitionId = t.Id;
            outFlat.Transitions.push_back(std::move(ft));
        }
        return true;
    }

    // 1. Validate SubStateMachine hierarchy and compute HierarchyPath for every regular state.
    std::unordered_map<AnimationId, std::string> subPaths;
    if (!BuildSubMachineHierarchyPaths(def, subPaths, outError)) {
        return false;
    }
    for (const auto& s : def.States) {
        if (s.ParentSubMachineId.empty()) {
            outFlat.StateHierarchyPaths[s.Id] = "Root / " + s.Name;
        } else {
            auto it = subPaths.find(s.ParentSubMachineId);
            if (it == subPaths.end()) {
                if (outError) *outError = "State '" + s.Name + "' references missing SubStateMachine '" + s.ParentSubMachineId + "'";
                return false;
            }
            outFlat.StateHierarchyPaths[s.Id] = it->second + " / " + s.Name;
        }
    }

    // Check conduit cycles even for conduits with no incoming state transition.
    std::unordered_map<AnimationId, std::vector<const TransitionDefinition*>> outgoingByNode;
    for (const auto& t : def.Transitions) {
        if (!t.IsAnyState && !t.FromState.empty()) {
            outgoingByNode[t.FromState].push_back(&t);
        }
    }

    // Resolve controller EntryStateId through nested SubStateMachines (rejecting entry cycles).
    if (!def.EntryStateId.empty()) {
        if (!ResolveSubMachineEntry(def, def.EntryStateId, outFlat.ResolvedEntryStateId, outError)) {
            return false;
        }
        if (def.FindConduit(outFlat.ResolvedEntryStateId) != nullptr) {
            // Pick the first unconditional or outgoing regular state target from the entry conduit, if any.
            std::vector<AnimationId> visited;
            AnimationId entryCur = outFlat.ResolvedEntryStateId;
            while (const ConduitDefinition* c = def.FindConduit(entryCur)) {
                if (std::find(visited.begin(), visited.end(), c->Id) != visited.end()) {
                    if (outError) *outError = "Conduit cycle detected involving '" + c->Name + "'";
                    return false;
                }
                visited.push_back(c->Id);
                auto it = outgoingByNode.find(c->Id);
                if (it == outgoingByNode.end() || it->second.empty()) break;
                if (!ResolveSubMachineEntry(def, it->second.front()->ToState, entryCur, outError)) return false;
            }
            outFlat.ResolvedEntryStateId = entryCur;
        }
    }

    // Explicit DFS cycle check over all conduits.
    if (!def.Conduits.empty()) {
        std::unordered_map<AnimationId, int> color; // 0 = white, 1 = gray, 2 = black
        auto dfsConduit = [&](auto&& self, const AnimationId& cid) -> bool {
            color[cid] = 1;
            auto it = outgoingByNode.find(cid);
            if (it != outgoingByNode.end()) {
                for (const TransitionDefinition* tr : it->second) {
                    AnimationId resolvedNext;
                    if (!ResolveSubMachineEntry(def, tr->ToState, resolvedNext, outError)) return false;
                    if (const ConduitDefinition* nextC = def.FindConduit(resolvedNext)) {
                        const int st = color[nextC->Id];
                        if (st == 1) {
                            if (outError) *outError = "Conduit cycle detected involving '" + nextC->Name + "'";
                            return false;
                        }
                        if (st == 0 && !self(self, nextC->Id)) return false;
                    }
                }
            }
            color[cid] = 2;
            return true;
        };
        for (const auto& c : def.Conduits) {
            if (color[c.Id] == 0 && !dfsConduit(dfsConduit, c.Id)) {
                return false;
            }
        }
    }

    // 2. Expand source endpoints (SubStateMachines, scoped AnyState, StateAliases) & contract Conduits.
    for (const auto& tr : def.Transitions) {
        // Transitions directly exiting a Conduit are expanded through incoming transitions.
        if (!tr.IsAnyState && def.FindConduit(tr.FromState) != nullptr) {
            continue;
        }

        const std::vector<ConditionGroupDefinition> baseConds = CombineLegacyAndGroups(tr);

        if (tr.IsAnyState) {
            if (tr.ScopeSubMachineId.empty()) {
                std::vector<AnimationId> conduitStack;
                if (!ResolveConduitTargetPaths(def, tr, {}, tr.ToState, baseConds, conduitStack,
                                               outgoingByNode, outFlat.Transitions, outError)) {
                    return false;
                }
            } else {
                std::unordered_set<AnimationId> visitedSubs;
                std::vector<AnimationId> scopedStates;
                CollectDescendantRegularStates(def, tr.ScopeSubMachineId, visitedSubs, scopedStates);
                for (const auto& sid : scopedStates) {
                    TransitionDefinition expanded = tr;
                    expanded.IsAnyState = false;
                    expanded.FromState = sid;
                    std::vector<AnimationId> conduitStack;
                    if (!ResolveConduitTargetPaths(def, expanded, {}, tr.ToState, baseConds, conduitStack,
                                                   outgoingByNode, outFlat.Transitions, outError)) {
                        return false;
                    }
                }
            }
            continue;
        }

        if (const StateAliasDefinition* alias = def.FindStateAlias(tr.FromState)) {
            std::vector<AnimationId> members;
            std::unordered_set<AnimationId> dedup;
            auto addMember = [&](const AnimationId& mid) {
                if (IsEndpointRegularState(def, mid)) {
                    if (dedup.insert(mid).second) members.push_back(mid);
                } else if (def.FindSubStateMachine(mid) != nullptr) {
                    std::unordered_set<AnimationId> visitedSubs;
                    std::vector<AnimationId> subStates;
                    CollectDescendantRegularStates(def, mid, visitedSubs, subStates);
                    for (const auto& sid : subStates) {
                        if (dedup.insert(sid).second) members.push_back(sid);
                    }
                }
            };
            if (alias->GlobalAllStates) {
                if (alias->ParentSubMachineId.empty()) {
                    for (const auto& s : def.States) addMember(s.Id);
                } else {
                    std::unordered_set<AnimationId> visitedSubs;
                    std::vector<AnimationId> subStates;
                    CollectDescendantRegularStates(def, alias->ParentSubMachineId, visitedSubs, subStates);
                    for (const auto& sid : subStates) addMember(sid);
                }
            } else {
                for (const auto& mid : alias->MemberStateIds) addMember(mid);
            }
            for (const auto& sid : members) {
                TransitionDefinition expanded = tr;
                expanded.FromState = sid;
                std::vector<AnimationId> conduitStack;
                if (!ResolveConduitTargetPaths(def, expanded, alias->Id, tr.ToState, baseConds, conduitStack,
                                               outgoingByNode, outFlat.Transitions, outError)) {
                    return false;
                }
            }
            continue;
        }

        if (def.FindSubStateMachine(tr.FromState) != nullptr) {
            std::unordered_set<AnimationId> visitedSubs;
            std::vector<AnimationId> subStates;
            CollectDescendantRegularStates(def, tr.FromState, visitedSubs, subStates);
            for (const auto& sid : subStates) {
                TransitionDefinition expanded = tr;
                expanded.FromState = sid;
                std::vector<AnimationId> conduitStack;
                if (!ResolveConduitTargetPaths(def, expanded, {}, tr.ToState, baseConds, conduitStack,
                                               outgoingByNode, outFlat.Transitions, outError)) {
                    return false;
                }
            }
            continue;
        }

        std::vector<AnimationId> conduitStack;
        if (!ResolveConduitTargetPaths(def, tr, {}, tr.ToState, baseConds, conduitStack,
                                       outgoingByNode, outFlat.Transitions, outError)) {
            return false;
        }
    }

    return true;
}

} // namespace Kite::Detail
