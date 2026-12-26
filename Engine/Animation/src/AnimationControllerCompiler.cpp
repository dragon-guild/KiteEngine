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

#include <Kite/AnimationAssetCodec.hpp>
#include <Kite/AnimationResources.hpp>
#include <Kite/CompiledControllerProgram.hpp>
#include <Kite/FileSystem.hpp>
#include <Kite/Path.hpp>
#include <Kite/JobSystem.hpp>
#include <algorithm>
#include <atomic>
#include <functional>
#include <limits>
#include <cmath>
#include <thread>
#include <unordered_map>
#include <unordered_set>

namespace Kite {
std::shared_ptr<AnimationStateMachine> AnimationAssetCodec::CompileStateMachineFromDefinition(
    const AnimatorControllerDefinition& definition, std::shared_ptr<const Skeleton> rig,
    const std::string& ownerPath, std::string* diagnostic,
    const std::unordered_map<std::string, std::shared_ptr<const AnimationClip>>* inMemoryClips) {
    auto fail = [&](const std::string& text) { if (diagnostic) *diagnostic = text; return std::shared_ptr<AnimationStateMachine>{}; };
    if (diagnostic) diagnostic->clear();
    std::vector<std::string> errors;
    if (!definition.Validate(&errors)) return fail(errors.empty() ? "Invalid controller" : errors.front());
    auto source = definition;
    if (!rig && !definition.SkeletonRef.empty()) {
        rig = LoadAnimationSkeleton(definition.SkeletonRef, ownerPath, diagnostic);
        if (!rig) return nullptr;
    }
    if (!rig || !rig->IsValid() || rig->GetBoneCount() > CompiledControllerProgram::MaxSupportedJoints) {
        return fail("A compatible validated rig is required to compile a controller");
    }
    const auto signature = SkeletonDefinition::ComputeSignature(rig->GetBones());
    if (!definition.CompatibilitySignature.empty() && definition.CompatibilitySignature != signature) {
        return fail("Controller/rig compatibility mismatch");
    }
    source.CompatibilitySignature = signature;

    std::unordered_map<std::string, std::shared_ptr<const AnimationClip>> resolvedClips;
    const auto resolveClip = [&](const std::string& reference) -> std::shared_ptr<const AnimationClip> {
        if (reference.empty()) return nullptr;
        if (auto it = resolvedClips.find(reference); it != resolvedClips.end()) return it->second;

        std::shared_ptr<const AnimationClip> clip;
        if (inMemoryClips) {
            if (auto memIt = inMemoryClips->find(reference); memIt != inMemoryClips->end()) {
                clip = memIt->second;
            }
        }
        if (!clip) {
            clip = LoadAnimationClipResource(reference, rig, ownerPath, diagnostic);
        }
        if (!clip) return nullptr;
        resolvedClips.emplace(reference, clip);
        return clip;
    };

    const uint64_t semanticHash = definition.ComputeSemanticHash();
    std::shared_ptr<const CompiledControllerProgram> program;
    if (!ownerPath.empty()) {
        program = AnimationResourceCache::Get().FindProgram(ownerPath, semanticHash, signature);
    }

    if (program && program->SourceDefinition) {
        source = *program->SourceDefinition;
    } else if (!program) {
        // Preload all referenced clip assets in parallel (KTDC cache hits are near-instant,
        // and cold ASCII .kiteasset parses scale across CPU cores).
        {
            std::vector<std::string> clipsToPreload;
            std::unordered_set<std::string> seenRefs;
            auto enqueueRef = [&](const std::string& ref) {
                if (ref.empty()) return;
                if (inMemoryClips && inMemoryClips->find(ref) != inMemoryClips->end()) return;
                if (seenRefs.insert(ref).second) {
                    clipsToPreload.push_back(ref);
                }
            };
            for (const auto& state : definition.States) {
                if (state.NodeType == AnimationNodeType::Clip) {
                    enqueueRef(state.MotionAssetRef);
                } else {
                    for (const auto& point : state.BlendPoints) {
                        enqueueRef(point.ClipRef);
                    }
                }
            }
            for (const auto& layer : definition.Layers) {
                enqueueRef(layer.ClipRef);
                enqueueRef(layer.ReferencePoseClipRef);
                for (const auto& pt : layer.BlendPoints) {
                    enqueueRef(pt.ClipRef);
                }
            }
            for (const auto& action : definition.Actions) {
                enqueueRef(action.ClipRef);
            }

            if (clipsToPreload.size() >= 2u) {
                std::vector<std::shared_ptr<const AnimationClip>> preloaded(clipsToPreload.size());
                if (JobSystem::IsInitialized() && JobSystem::IsValidSchedulerContext()) {
                    JobSystem::ParallelFor(
                        static_cast<uint32_t>(clipsToPreload.size()),
                        [&](uint32_t idx, uint32_t) {
                            preloaded[idx] = LoadAnimationClipResource(clipsToPreload[idx], rig, ownerPath, nullptr);
                        },
                        1u);
                } else {
                    const size_t hw = std::max<size_t>(1u, std::thread::hardware_concurrency());
                    const size_t workerCount = std::min<size_t>({ clipsToPreload.size(), hw, 8u });
                    std::atomic<size_t> nextIdx{ 0 };
                    std::vector<std::thread> workers;
                    workers.reserve(workerCount);
                    for (size_t w = 0; w < workerCount; ++w) {
                        workers.emplace_back([&]() {
                            for (;;) {
                                const size_t idx = nextIdx.fetch_add(1u, std::memory_order_relaxed);
                                if (idx >= clipsToPreload.size()) break;
                                preloaded[idx] = LoadAnimationClipResource(clipsToPreload[idx], rig, ownerPath, nullptr);
                            }
                        });
                    }
                    for (auto& t : workers) {
                        t.join();
                    }
                }
                for (size_t i = 0; i < clipsToPreload.size(); ++i) {
                    if (preloaded[i]) {
                        resolvedClips.emplace(clipsToPreload[i], std::move(preloaded[i]));
                    }
                }
            }
        }

        ControllerCompileExtras extras;
        for (const auto& state : definition.States) {
            if (state.NodeType == AnimationNodeType::Clip) {
                if (!resolveClip(state.MotionAssetRef)) return nullptr;
            } else if (state.NodeType == AnimationNodeType::MotionMatching) {
                if (!state.MotionAssetRef.empty()) {
                    auto db = LoadPoseSearchDatabaseResource(state.MotionAssetRef, rig, ownerPath, diagnostic);
                    if (db) {
                        extras.PoseSearchDatabases[state.MotionAssetRef] = db;
                        for (const auto& cRef : db->GetClipRefs()) {
                            resolveClip(cRef);
                        }
                    }
                }
                for (const auto& point : state.BlendPoints) {
                    if (!point.ClipRef.empty()) {
                        resolveClip(point.ClipRef);
                    }
                }
            } else {
                if (state.BlendPoints.empty()) return fail("BlendSpace state requires clip samples");
                for (const auto& point : state.BlendPoints) {
                    if (!resolveClip(point.ClipRef)) return nullptr;
                }
            }
        }
        for (const auto& node : definition.PoseGraphNodes) {
            if (node.NodeType == "RuntimeRetarget" && !node.TargetRef.empty()) {
                const std::string resolvedProf = ResolveAnimationReference(node.TargetRef, ownerPath);
                if (!resolvedProf.empty() && FileSystem::Exists(PathFromUtf8(resolvedProf))) {
                    AnimationRetargetProfileDefinition prof;
                    if (AnimationAssetCodec::LoadRetargetProfile(resolvedProf, prof, diagnostic) && prof.AllowRuntimeRetarget) {
                        auto srcRig = LoadAnimationSkeleton(prof.SourceSkeletonRef, resolvedProf, diagnostic);
                        if (srcRig) {
                            auto table = RuntimeRetargetTable::Compile(prof, srcRig, rig, diagnostic);
                            if (table) {
                                extras.RuntimeRetargetTables[node.TargetRef] = table;
                            }
                        }
                    }
                }
            } else if ((node.NodeType == "SelectByChooser" || node.NodeType == "ChooserTable") && !node.TargetRef.empty()) {
                std::unordered_set<std::string> visitedChoosers;
                std::function<void(const std::string&, const std::string&, uint32_t)> preloadChooser =
                    [&](const std::string& chooserRef, const std::string& relOwner, uint32_t depth) {
                        if (chooserRef.empty() || depth > kMaxChooserRecursionDepth) return;
                        const std::string resolvedChooser = ResolveAnimationReference(chooserRef, relOwner);
                        if (resolvedChooser.empty() || !FileSystem::Exists(PathFromUtf8(resolvedChooser))) return;
                        if (!visitedChoosers.insert(resolvedChooser).second) return;

                        auto table = LoadChooserTableResource(chooserRef, relOwner, diagnostic);
                        if (table) {
                            extras.ChooserTables[chooserRef] = table;
                        }

                        ChooserTableDefinition cDef;
                        if (!AnimationAssetCodec::LoadChooserTable(resolvedChooser, cDef, nullptr)) {
                            return;
                        }
                        auto preloadResult = [&](ChooserResultKind rk, const std::string& ref) {
                            if (ref.empty()) return;
                            if (rk == ChooserResultKind::PoseSearchDatabase) {
                                auto db = LoadPoseSearchDatabaseResource(ref, rig, resolvedChooser, diagnostic);
                                if (!db) {
                                    db = LoadPoseSearchDatabaseResource(ref, rig, ownerPath, diagnostic);
                                }
                                if (db) {
                                    extras.PoseSearchDatabases[ref] = db;
                                    for (const auto& cRef : db->GetClipRefs()) {
                                        resolveClip(cRef);
                                    }
                                }
                            } else if (rk == ChooserResultKind::AnimationClip) {
                                resolveClip(ref);
                            } else if (rk == ChooserResultKind::ChooserTable) {
                                preloadChooser(ref, resolvedChooser, depth + 1u);
                            }
                        };
                        for (const auto& row : cDef.Rows) {
                            preloadResult(row.ResultKind, row.ResultAssetRef);
                        }
                        preloadResult(cDef.FallbackResultKind, cDef.FallbackAssetRef);
                    };
                preloadChooser(node.TargetRef, ownerPath, 0u);
            } else if ((node.NodeType == "ExecuteRigGraph" || node.NodeType == "RigGraph") && !node.TargetRef.empty()) {
                auto rigProg = LoadRigGraphResource(node.TargetRef, rig, ownerPath, diagnostic);
                if (!rigProg) return nullptr;
                extras.RigGraphs[node.TargetRef] = std::move(rigProg);
            }
        }
        for (const auto& layer : definition.Layers) {
            if (!layer.ClipRef.empty() && !resolveClip(layer.ClipRef)) return nullptr;
            if (!layer.ReferencePoseClipRef.empty() && !resolveClip(layer.ReferencePoseClipRef)) return nullptr;
            for (const auto& pt : layer.BlendPoints) {
                if (!resolveClip(pt.ClipRef)) return nullptr;
            }
        }
        for (const auto& action : definition.Actions) {
            if (!resolveClip(action.ClipRef)) return nullptr;
        }

        program = CompiledControllerProgram::Compile(source, rig, resolvedClips, diagnostic, &extras);
        if (!program) return nullptr;
        if (!ownerPath.empty()) {
            AnimationResourceCache::Get().StoreProgram(ownerPath, semanticHash, signature, program);
        }
    }

    // Build wrapper state machine preserving API mirror + binding compiled immutable program.
    auto result = std::make_shared<AnimationStateMachine>(definition.Name);
    for (const auto& parameter : definition.Parameters) result->DeclareParameter(parameter);

    std::unordered_map<std::string, std::string> names;
    for (size_t sIdx = 0; sIdx < program->States.size(); ++sIdx) {
        const auto& cs = program->States[sIdx];
        const auto& defState = definition.States[sIdx];
        AnimationState runtime;
        runtime.Id = cs.Id;
        runtime.Name = cs.Name;
        runtime.Type = cs.NodeType;
        runtime.MotionAssetRef = cs.MotionAssetRef;
        runtime.SpeedMultiplier = cs.SpeedMultiplier;
        runtime.Loop = cs.Loop;
        runtime.BlendParameterName = defState.BlendParameterX;
        runtime.BlendParameterY = defState.BlendParameterY;
        runtime.GraphPosition = cs.GraphPosition;
        if (cs.NodeType == AnimationNodeType::Clip && cs.ClipIndex >= 0) {
            runtime.Clip = std::const_pointer_cast<AnimationClip>(program->Clips[static_cast<size_t>(cs.ClipIndex)].Clip);
        } else if (cs.NodeType == AnimationNodeType::BlendSpace1D && cs.Blend1D) {
            runtime.BlendSpace = std::const_pointer_cast<BlendSpace1D>(cs.Blend1D);
            auto sortedPts = defState.BlendPoints;
            std::sort(sortedPts.begin(), sortedPts.end(), [](const BlendClipDefinition& a, const BlendClipDefinition& b) {
                return a.Value < b.Value;
            });
            for (const auto& pt : sortedPts) runtime.BlendMotionRefs.push_back(pt.ClipRef);
        } else if (cs.NodeType == AnimationNodeType::BlendSpace2D && cs.Blend2D) {
            runtime.Blend2D = std::const_pointer_cast<BlendSpace2D>(cs.Blend2D);
            for (const auto& pt : defState.BlendPoints) runtime.BlendMotionRefs.push_back(pt.ClipRef);
        }
        names[cs.Id] = cs.Name;
        result->AddState(runtime);
    }

    if (!program->States.empty() && program->EntryStateIndex >= 0 &&
        static_cast<size_t>(program->EntryStateIndex) < program->States.size()) {
        result->SetEntryState(program->States[static_cast<size_t>(program->EntryStateIndex)].Name);
    } else if (!definition.States.empty()) {
        if (const auto it = names.find(definition.EntryStateId); it != names.end()) {
            result->SetEntryState(it->second);
        }
    }

    if (definition.StateAliases.empty() && definition.Conduits.empty() && definition.SubStateMachines.empty()) {
        for (const auto& transition : definition.Transitions) {
            auto itTo = names.find(transition.ToState);
            if (itTo == names.end()) continue;
            std::string fromName;
            if (!transition.IsAnyState) {
                auto itFrom = names.find(transition.FromState);
                if (itFrom == names.end()) continue;
                fromName = itFrom->second;
            }
            AnimationTransition runtime;
            runtime.Id = transition.Id;
            runtime.IsAnyState = transition.IsAnyState;
            runtime.CanTransitionToSelf = transition.CanTransitionToSelf;
            runtime.AllowInterruption = transition.AllowInterruption;
            runtime.FromState = std::move(fromName);
            runtime.ToState = itTo->second;
            runtime.Duration = transition.CrossfadeSeconds;
            runtime.BlendMode = transition.BlendMode;
            runtime.HasExitTime = transition.HasExitTime;
            runtime.ExitTime = runtime.ExitPhase = transition.ExitPhase;
            runtime.Priority = transition.Priority;
            runtime.PureConditions = transition.AllConditions;
            runtime.ConditionGroups = transition.ConditionGroups;
            result->AddTransition(runtime);
        }
    } else {
        // Mirror flattened transitions from CompiledControllerProgram so Aliases, Conduits,
        // and SubStateMachine endpoints never throw std::out_of_range on the state name map.
        for (const auto& ct : program->Transitions) {
            if (ct.ToStateIndex < 0 || static_cast<size_t>(ct.ToStateIndex) >= program->States.size()) continue;
            if (!ct.IsAnyState && (ct.FromStateIndex < 0 || static_cast<size_t>(ct.FromStateIndex) >= program->States.size())) continue;
            AnimationTransition runtime;
            runtime.Id = ct.Id;
            runtime.IsAnyState = ct.IsAnyState;
            runtime.CanTransitionToSelf = ct.CanTransitionToSelf;
            runtime.AllowInterruption = ct.AllowInterruption;
            runtime.FromState = ct.IsAnyState ? std::string{} : program->States[static_cast<size_t>(ct.FromStateIndex)].Name;
            runtime.ToState = program->States[static_cast<size_t>(ct.ToStateIndex)].Name;
            runtime.Duration = ct.CrossfadeSeconds;
            runtime.BlendMode = ct.BlendMode;
            runtime.HasExitTime = ct.HasExitTime;
            runtime.ExitTime = runtime.ExitPhase = ct.ExitPhase;
            runtime.Priority = ct.Priority;
            for (const auto& cg : ct.ConditionGroups) {
                ConditionGroupDefinition defGroup;
                for (const auto& cc : cg) {
                    ConditionDefinition cond;
                    if (cc.ParameterIndex >= 0 && static_cast<size_t>(cc.ParameterIndex) < program->Parameters.size()) {
                        cond.Parameter = program->Parameters[static_cast<size_t>(cc.ParameterIndex)].Id;
                    }
                    cond.Operator = cc.Operator;
                    cond.Operand = cc.Operand;
                    defGroup.Conditions.push_back(std::move(cond));
                }
                runtime.ConditionGroups.push_back(std::move(defGroup));
            }
            result->AddTransition(runtime);
        }
    }

    result->SetSourceDefinition(std::move(source));
    result->BindCompiledProgram(program);
    return result;
}

AnimatorControllerDefinition AnimationAssetCodec::ExtractDefinitionFromStateMachine(
    const AnimationStateMachine& machine, const Skeleton* rig, std::string* diagnostic) {
    if (diagnostic) diagnostic->clear();
    AnimatorControllerDefinition result;
    if (machine.GetSourceDefinition()) result = *machine.GetSourceDefinition();
    if (result.Id.empty()) result.Id = machine.GetDefinitionId();
    result.Name = machine.GetName().empty() ? "AnimatorController" : machine.GetName();
    result.States.clear(); result.Transitions.clear(); result.Parameters.clear();
    if (!rig) rig = machine.GetCurrentPose().GetSkeletonBinding();
    if (rig) {
        result.CompatibilitySignature = SkeletonDefinition::ComputeSignature(rig->GetBones());
    }
    for (const auto& [id, parameter] : machine.GetDeclaredParameters()) result.Parameters.push_back(parameter);
    std::unordered_map<std::string,std::string> ids;
    for (const auto& [name, state] : machine.GetStates()) {
        StateDefinition data; data.Id = state.Id; data.Name = name; data.NodeType = state.Type;
        data.SpeedMultiplier = state.SpeedMultiplier; data.Loop = state.Loop; data.GraphPosition = state.GraphPosition;
        data.BlendParameterX = state.BlendParameterName; data.BlendParameterY = state.BlendParameterY;
        if (state.Type == AnimationNodeType::Clip) {
            data.MotionAssetRef = state.MotionAssetRef;
        } else if (state.Type == AnimationNodeType::BlendSpace2D && state.Blend2D) {
            for (size_t i = 0; i < state.Blend2D->GetPoints().size(); ++i) {
                const auto& pt = state.Blend2D->GetPoints()[i];
                BlendClipDefinition bc;
                bc.Value = pt.Position.x;
                bc.ClipRef = i < state.BlendMotionRefs.size() ? state.BlendMotionRefs[i] : "";
                bc.Id = pt.Id;
                bc.Position = pt.Position;
                data.BlendPoints.push_back(std::move(bc));
            }
        } else if (state.BlendSpace) {
            for (size_t i = 0; i < state.BlendSpace->GetPoints().size(); ++i) {
                const auto& point = state.BlendSpace->GetPoints()[i];
                data.BlendPoints.push_back({point.Value, i < state.BlendMotionRefs.size() ? state.BlendMotionRefs[i] : ""});
            }
        }
        ids[name] = data.Id; result.States.push_back(std::move(data));
    }
    std::sort(result.States.begin(), result.States.end(), [](const auto& a, const auto& b) { return a.Id < b.Id; });
    if (const auto it = ids.find(machine.GetInitialStateName()); it != ids.end()) result.EntryStateId = it->second;
    for (const auto& transition : machine.GetTransitions()) {
        TransitionDefinition data; data.Id = transition.Id;
        data.IsAnyState = transition.IsAnyState;
        data.CanTransitionToSelf = transition.CanTransitionToSelf;
        data.AllowInterruption = transition.AllowInterruption;
        data.FromState = transition.IsAnyState ? std::string{} : ids[transition.FromState];
        data.ToState = ids[transition.ToState];
        data.CrossfadeSeconds = transition.Duration; data.BlendMode = transition.BlendMode; data.Priority = transition.Priority;
        data.HasExitTime = transition.HasExitTime; data.ExitPhase = transition.ExitPhase < 0.9999f ? transition.ExitPhase : transition.ExitTime;
        data.AllConditions = transition.PureConditions;
        data.ConditionGroups = transition.ConditionGroups;
        for (const auto& rule : transition.Rules) {
            ConditionDefinition condition; condition.Parameter = rule.Parameter; condition.Operator = rule.Operator;
            const auto* parameter = machine.GetParameterDeclaration(rule.Parameter);
            if (!parameter && condition.Operator != ConditionOperator::AlwaysTrue) {
                parameter = result.FindParameterByName(rule.Parameter);
            }
            if (parameter) {
                condition.Parameter = parameter->Id;
                if (parameter->Type == AnimatorParameterType::Int) condition.Operand = rule.IntOperand;
                else if (parameter->Type == AnimatorParameterType::Bool) condition.Operand = rule.BoolOperand;
                else condition.Operand = rule.FloatOperand;
            }
            data.AllConditions.push_back(std::move(condition));
        }
        result.Transitions.push_back(std::move(data));
    }
    std::sort(result.Parameters.begin(), result.Parameters.end(), [](const auto& a, const auto& b) { return a.Id < b.Id; });
    return result;
}
}
