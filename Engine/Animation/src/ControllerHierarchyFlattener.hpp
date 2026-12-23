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

#pragma once

#include <Kite/AnimationDefinition.hpp>
#include <string>
#include <unordered_map>
#include <vector>

namespace Kite::Detail {

    struct FlattenedTransition {
        TransitionDefinition Transition;
        AnimationId SourceTransitionId;
        AnimationId SourceAliasId;
        std::vector<AnimationId> SourceConduitIds;
    };

    struct FlattenedControllerGraph {
        AnimationId ResolvedEntryStateId;
        std::unordered_map<AnimationId, std::string> StateHierarchyPaths;
        std::vector<FlattenedTransition> Transitions;
    };

    // Deterministically flattens SubStateMachines, StateAliases, and Conduits into
    // flat regular states and direct transitions for zero-overhead PoseVM compilation.
    bool FlattenControllerHierarchy(const AnimatorControllerDefinition& def,
                                    FlattenedControllerGraph& outFlat,
                                    std::string* outError = nullptr);

} // namespace Kite::Detail
