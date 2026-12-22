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
