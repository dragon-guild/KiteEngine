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

#include "AIRuntimeInternal.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <sstream>

namespace KiteAI::Runtime {
namespace {

std::unordered_map<std::string, std::shared_ptr<CompiledBehaviorTree>> g_BTCache;

bool ReadVfsBytes(const std::string& path, std::vector<std::uint8_t>& outBytes) {
    outBytes.clear();
    if (!AssetIOService || !AssetIOService->ReadVfsBinary || path.empty()) return false;
    auto sink = [](void* u, const void* bytes, std::uint64_t n) -> bool {
        auto* v = static_cast<std::vector<std::uint8_t>*>(u);
        const auto* b = static_cast<const std::uint8_t*>(bytes);
        v->insert(v->end(), b, b + static_cast<std::size_t>(n));
        return true;
    };
    return AssetIOService->ReadVfsBinary(AssetIOService->User, Owner, path.c_str(), sink, &outBytes) ==
           Kite::SDK::AssetIOStatus::Ok;
}

float Dist3(const float a[3], const float b[3]) {
    const float dx = a[0] - b[0];
    const float dy = a[1] - b[1];
    const float dz = a[2] - b[2];
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

bool GetEntityPos(std::uint64_t sceneId, std::uint64_t entityId, float outPos3[3]) {
    if (!Services || !Services->GetTransform || sceneId == 0u || entityId == 0u) return false;
    Kite::SDK::Transform xf{};
    if (!Services->GetTransform(Services->User, Owner, {sceneId, entityId}, &xf)) return false;
    outPos3[0] = xf.Position[0];
    outPos3[1] = xf.Position[1];
    outPos3[2] = xf.Position[2];
    return true;
}

bool SetEntityPos(std::uint64_t sceneId, std::uint64_t entityId, const float pos3[3]) {
    if (!Services || !Services->GetTransform || !Services->SetTransform || sceneId == 0u || entityId == 0u) return false;
    Kite::SDK::Transform xf{};
    if (!Services->GetTransform(Services->User, Owner, {sceneId, entityId}, &xf)) return false;
    xf.Position[0] = pos3[0];
    xf.Position[1] = pos3[1];
    xf.Position[2] = pos3[2];
    return Services->SetTransform(Services->User, Owner, {sceneId, entityId}, &xf);
}

const Kite::SDK::Contracts::SplineCurveInterfaceV1* QuerySplineCurve() {
    if (!BusService || !BusService->QueryPluginInterface) return nullptr;
    return static_cast<const Kite::SDK::Contracts::SplineCurveInterfaceV1*>(
        BusService->QueryPluginInterface(
            BusService->User, Owner,
            Kite::SDK::Contracts::kSplineCurveInterfaceV1,
            sizeof(Kite::SDK::Contracts::SplineCurveInterfaceV1)));
}

const Kite::SDK::Contracts::SplineNetworkInterfaceV1* QuerySplineNetwork() {
    if (!BusService || !BusService->QueryPluginInterface) return nullptr;
    return static_cast<const Kite::SDK::Contracts::SplineNetworkInterfaceV1*>(
        BusService->QueryPluginInterface(
            BusService->User, Owner,
            Kite::SDK::Contracts::kSplineNetworkInterfaceV1,
            sizeof(Kite::SDK::Contracts::SplineNetworkInterfaceV1)));
}

BTStatus MoveEntityToward(AgentRuntimeInstance& agent, const float target3[3], float acceptRadius, float speedMps, float dt) {
    const std::uint64_t sceneId = agent.Data.SceneId;
    const std::uint64_t entityId = agent.Data.EntityId;
    float curPos[3]{0.0f, 0.0f, 0.0f};
    if (!GetEntityPos(sceneId, entityId, curPos)) return BTStatus::Failure;

    const float dist = Dist3(curPos, target3);
    if (dist <= std::max(0.1f, acceptRadius)) {
        if (NavService && NavService->StopAgent) {
            (void)NavService->StopAgent(NavService->User, Owner, {sceneId, entityId});
        }
        agent.HasMoveGoal = false;
        return BTStatus::Success;
    }

    agent.HasMoveGoal = true;
    agent.MoveGoal = {target3[0], target3[1], target3[2]};

    if (NavService && NavService->SetAgentDestination && NavService->GetAgentState) {
        Kite::SDK::NavAgentStatePOD st{};
        st.StructSize = sizeof(st);
        st.Version = Kite::SDK::Version;
        if (NavService->GetAgentState(NavService->User, Owner, {sceneId, entityId}, &st) == Kite::SDK::NavStatus::Ok &&
            st.Active != 0u) {
            (void)NavService->SetAgentDestination(NavService->User, Owner, {sceneId, entityId}, target3);
            if (st.DistanceToTarget <= std::max(0.1f, acceptRadius) && st.HasTarget != 0u) {
                return BTStatus::Success;
            }
            return BTStatus::Running;
        }
    }

    // Fallback steering when no DetourCrowd agent is attached to this entity
    const float step = std::max(0.1f, speedMps) * std::max(0.0f, dt);
    const float t = (dist > 1e-4f) ? std::min(1.0f, step / dist) : 1.0f;
    const float nextPos[3]{
        curPos[0] + (target3[0] - curPos[0]) * t,
        curPos[1] + (target3[1] - curPos[1]) * t,
        curPos[2] + (target3[2] - curPos[2]) * t
    };
    (void)SetEntityPos(sceneId, entityId, nextPos);
    return (Dist3(nextPos, target3) <= std::max(0.1f, acceptRadius)) ? BTStatus::Success : BTStatus::Running;
}

BTStatus ExecuteFollowSplinePatrol(AgentRuntimeInstance& agent, const BTNodePOD& node, float dt) {
    const auto* curve = QuerySplineCurve();
    if (!curve) return BTStatus::Failure;
    if (agent.Patrol.CurrentSplineUUID == 0u) {
        agent.Patrol.CurrentSplineUUID = agent.Data.PatrolSplineUUID;
    }
    if (agent.Patrol.CurrentSplineUUID == 0u) return BTStatus::Failure;

    float totalLen = 0.0f;
    if (!curve->GetTotalLength(curve->User, agent.Data.SceneId, agent.Patrol.CurrentSplineUUID, &totalLen) ||
        totalLen <= 0.05f) {
        return BTStatus::Failure;
    }

    if (agent.Patrol.DwellRemainingSec > 0.0f) {
        agent.Patrol.DwellRemainingSec = std::max(0.0f, agent.Patrol.DwellRemainingSec - dt);
        return BTStatus::Running;
    }

    float baseSpeed = (node.FloatParam1 > 0.0f) ? node.FloatParam1 : 4.0f;
    const auto* net = QuerySplineNetwork();
    if (net && net->GetKnotPatrolMeta) {
        Kite::SDK::Contracts::SplineWaypointMetaV1 meta{};
        if (net->GetKnotPatrolMeta(net->User, agent.Data.SceneId, agent.Patrol.CurrentSplineUUID, 0u, &meta) &&
            meta.Valid != 0u) {
            if (meta.SpeedHintMps > 0.0f) baseSpeed = meta.SpeedHintMps;
            if (agent.Patrol.LastKnotIndex != 0u && agent.Patrol.Distance <= 0.25f && meta.DwellTimeSec > 0.0f) {
                agent.Patrol.LastKnotIndex = 0u;
                agent.Patrol.DwellRemainingSec = meta.DwellTimeSec;
                return BTStatus::Running;
            }
        }
    }

    const float speed = baseSpeed * std::max(0.1f, agent.Data.SpeedScale);
    agent.Patrol.Distance += agent.Patrol.Direction * speed * dt;

    if (agent.Patrol.Distance >= totalLen || agent.Patrol.Distance <= 0.0f) {
        const std::uint8_t atEnd = (agent.Patrol.Distance >= totalLen) ? 1u : 0u;
        const bool useNetwork = (node.OpOrPolicy != 0u) ||
                                (agent.Data.PatrolMode >= AIPatrolMode::NetworkRoundRobin);
        if (useNetwork && net && net->GetNextPatrolSegment) {
            auto branch = Kite::SDK::Contracts::SplineNetworkBranchMode::RoundRobin;
            if (agent.Data.PatrolMode == AIPatrolMode::NetworkRandom) {
                branch = Kite::SDK::Contracts::SplineNetworkBranchMode::Random;
            } else if (agent.Data.PatrolMode == AIPatrolMode::NetworkClosestHeading) {
                branch = Kite::SDK::Contracts::SplineNetworkBranchMode::ClosestHeading;
            }
            std::uint64_t nextSpline = 0u, viaJ = 0u;
            std::uint8_t nextAtEnd = 0u;
            if (net->GetNextPatrolSegment(net->User, agent.Data.SceneId, agent.Patrol.CurrentSplineUUID,
                                          atEnd, branch, agent.Patrol.BranchCounter++,
                                          &nextSpline, &nextAtEnd, &viaJ) &&
                nextSpline != 0u) {
                agent.Patrol.CurrentSplineUUID = nextSpline;
                agent.Patrol.LastKnotIndex = UINT32_MAX;
                float nextLen = 0.0f;
                (void)curve->GetTotalLength(curve->User, agent.Data.SceneId, nextSpline, &nextLen);
                agent.Patrol.Direction = (nextAtEnd == 0u) ? 1.0f : -1.0f;
                agent.Patrol.Distance = (nextAtEnd == 0u) ? 0.0f : nextLen;
                ++Stats.PatrolTransitions;
            } else if (agent.Data.PatrolMode == AIPatrolMode::PingPong) {
                agent.Patrol.Direction = -agent.Patrol.Direction;
                agent.Patrol.Distance = std::clamp(agent.Patrol.Distance, 0.0f, totalLen);
            } else {
                agent.Patrol.Distance = (atEnd != 0u) ? 0.0f : totalLen;
            }
        } else if (agent.Data.PatrolMode == AIPatrolMode::PingPong) {
            agent.Patrol.Direction = -agent.Patrol.Direction;
            agent.Patrol.Distance = std::clamp(agent.Patrol.Distance, 0.0f, totalLen);
        } else {
            agent.Patrol.Distance = (atEnd != 0u) ? 0.0f : totalLen;
        }
    }

    Kite::SDK::Contracts::SplineSampleV1 sample{};
    if (!curve->SampleAtDistance(curve->User, agent.Data.SceneId, agent.Patrol.CurrentSplineUUID,
                                 std::clamp(agent.Patrol.Distance, 0.0f, totalLen), &sample) ||
        sample.Valid == 0u) {
        return BTStatus::Failure;
    }
    (void)SetEntityPos(agent.Data.SceneId, agent.Data.EntityId, sample.Position);
    agent.HasMoveGoal = true;
    agent.MoveGoal = {sample.Position[0], sample.Position[1], sample.Position[2]};
    return BTStatus::Running;
}

std::string SerializeAgent(const AIAgentData& d) {
    std::ostringstream out;
    out << "ai-agent-v1 "
        << d.NavAgentTypeId << ' '
        << d.PatrolSplineUUID << ' '
        << static_cast<std::uint32_t>(d.PatrolMode) << ' '
        << d.SpeedScale << ' '
        << (d.Enabled ? 1u : 0u) << ' '
        << (d.BehaviorTreeAssetPath.empty() ? "-" : d.BehaviorTreeAssetPath);
    return out.str();
}

bool DeserializeAgent(const std::string& text, AIAgentData& d) {
    std::istringstream in(text);
    std::string hdr, btPath;
    std::uint32_t mode = 0u, en = 1u;
    if (!(in >> hdr) || hdr != "ai-agent-v1") return false;
    if (!(in >> d.NavAgentTypeId >> d.PatrolSplineUUID >> mode >> d.SpeedScale >> en >> btPath)) return false;
    d.PatrolMode = static_cast<AIPatrolMode>(std::min<std::uint32_t>(mode, 4u));
    d.Enabled = (en != 0u);
    d.BehaviorTreeAssetPath = (btPath == "-") ? "" : btPath;
    return true;
}

AgentRuntimeInstance* FindAgent(std::uint64_t sceneId, std::uint64_t entityId) {
    const auto it = SceneAgents.find({sceneId, entityId});
    return (it != SceneAgents.end()) ? it->second : nullptr;
}

bool BusGetBBFloat(void*, std::uint64_t s, std::uint64_t e, const char* key, float* outVal) {
    auto* a = FindAgent(s, e);
    if (!a || !outVal) return false;
    const std::uint32_t idx = a->Blackboard.FindKey(key);
    if (idx == kInvalidKeyIndex) return false;
    *outVal = a->Blackboard.GetFloat(idx);
    return true;
}
bool BusSetBBFloat(void*, std::uint64_t s, std::uint64_t e, const char* key, float val) {
    auto* a = FindAgent(s, e);
    if (!a) return false;
    const std::uint32_t idx = a->Blackboard.FindKey(key);
    if (idx == kInvalidKeyIndex) return false;
    a->Blackboard.SetFloat(idx, val);
    return true;
}
bool BusGetBBBool(void*, std::uint64_t s, std::uint64_t e, const char* key, bool* outVal) {
    auto* a = FindAgent(s, e);
    if (!a || !outVal) return false;
    const std::uint32_t idx = a->Blackboard.FindKey(key);
    if (idx == kInvalidKeyIndex) return false;
    *outVal = a->Blackboard.GetBool(idx);
    return true;
}
bool BusSetBBBool(void*, std::uint64_t s, std::uint64_t e, const char* key, bool val) {
    auto* a = FindAgent(s, e);
    if (!a) return false;
    const std::uint32_t idx = a->Blackboard.FindKey(key);
    if (idx == kInvalidKeyIndex) return false;
    a->Blackboard.SetBool(idx, val);
    return true;
}
bool BusGetBBVec3(void*, std::uint64_t s, std::uint64_t e, const char* key, float* out3) {
    auto* a = FindAgent(s, e);
    if (!a || !out3) return false;
    const std::uint32_t idx = a->Blackboard.FindKey(key);
    return (idx != kInvalidKeyIndex) && a->Blackboard.GetVec3(idx, out3);
}
bool BusSetBBVec3(void*, std::uint64_t s, std::uint64_t e, const char* key, const float* v3) {
    auto* a = FindAgent(s, e);
    if (!a || !v3) return false;
    const std::uint32_t idx = a->Blackboard.FindKey(key);
    if (idx == kInvalidKeyIndex) return false;
    a->Blackboard.SetVec3(idx, v3);
    return true;
}
bool BusGetBBEntity(void*, std::uint64_t s, std::uint64_t e, const char* key, std::uint64_t* outEnt) {
    auto* a = FindAgent(s, e);
    if (!a || !outEnt) return false;
    const std::uint32_t idx = a->Blackboard.FindKey(key);
    if (idx == kInvalidKeyIndex) return false;
    *outEnt = a->Blackboard.GetEntity(idx);
    return true;
}
bool BusSetBBEntity(void*, std::uint64_t s, std::uint64_t e, const char* key, std::uint64_t ent) {
    auto* a = FindAgent(s, e);
    if (!a) return false;
    const std::uint32_t idx = a->Blackboard.FindKey(key);
    if (idx == kInvalidKeyIndex) return false;
    a->Blackboard.SetEntity(idx, ent);
    return true;
}
bool BusRequestGoalMove(void*, std::uint64_t s, std::uint64_t e, const float* pos3) {
    auto* a = FindAgent(s, e);
    if (!a || !pos3) return false;
    a->HasMoveGoal = true;
    a->MoveGoal = {pos3[0], pos3[1], pos3[2]};
    if (NavService && NavService->SetAgentDestination) {
        (void)NavService->SetAgentDestination(NavService->User, Owner, {s, e}, pos3);
    }
    return true;
}
bool BusPauseBT(void*, std::uint64_t s, std::uint64_t e, bool paused) {
    auto* a = FindAgent(s, e);
    if (!a) return false;
    a->Data.Paused = paused;
    return true;
}
std::uint32_t BusGetActivePath(void*, std::uint64_t s, std::uint64_t e, char* outBuf, std::uint32_t cap) {
    auto* a = FindAgent(s, e);
    return a ? a->VM.FormatActivePath(outBuf, cap) : 0u;
}

Kite::SDK::Contracts::AIAgentInterfaceV1 g_AgentBusVTable{
    sizeof(Kite::SDK::Contracts::AIAgentInterfaceV1),
    Kite::SDK::Version,
    nullptr,
    &BusGetBBFloat,
    &BusSetBBFloat,
    &BusGetBBBool,
    &BusSetBBBool,
    &BusGetBBVec3,
    &BusSetBBVec3,
    &BusGetBBEntity,
    &BusSetBBEntity,
    &BusRequestGoalMove,
    &BusPauseBT,
    &BusGetActivePath
};

void* AgentCreate(void*, Kite::SDK::EntityRef entity, const char* bytes, std::uint32_t count) {
    auto inst = std::make_unique<AgentRuntimeInstance>();
    if (count > 0u && bytes) {
        (void)DeserializeAgent(std::string(bytes, count), inst->Data);
    }
    inst->Data.SceneId = entity.Scene;
    inst->Data.EntityId = entity.Entity;
    if (!inst->Data.BehaviorTreeAssetPath.empty()) {
        inst->Tree = LoadOrGetCachedBehaviorTree(inst->Data.BehaviorTreeAssetPath);
        if (inst->Tree) {
            inst->Blackboard.InitFromTree(*inst->Tree);
            inst->VM.Bind(inst->Tree.get(), &inst->Blackboard);
        }
    }
    if (entity.Scene != 0u && entity.Entity != 0u) {
        SceneAgents[{entity.Scene, entity.Entity}] = inst.get();
    }
    return inst.release();
}

void AgentDestroy(void*, void* p) {
    auto* inst = static_cast<AgentRuntimeInstance*>(p);
    if (inst && inst->Data.SceneId != 0u && inst->Data.EntityId != 0u) {
        const auto it = SceneAgents.find({inst->Data.SceneId, inst->Data.EntityId});
        if (it != SceneAgents.end() && it->second == inst) SceneAgents.erase(it);
    }
    delete inst;
}

bool AgentSerialize(void*, const void* p, Kite::SDK::TextSink sink, void* user) {
    if (!p || !sink) return false;
    const std::string text = SerializeAgent(static_cast<const AgentRuntimeInstance*>(p)->Data);
    return sink(user, text.data(), static_cast<std::uint32_t>(text.size()));
}

void* AgentClone(void*, const void* p, Kite::SDK::EntityRef dest,
                 const Kite::SDK::EntityRemap* remaps, std::uint32_t remapCount) {
    if (!p) return nullptr;
    const auto* src = static_cast<const AgentRuntimeInstance*>(p);
    auto copy = std::make_unique<AgentRuntimeInstance>();
    copy->Data = src->Data;
    copy->Data.SceneId = dest.Scene;
    copy->Data.EntityId = dest.Entity;
    copy->Data.Running = false;
    for (std::uint32_t i = 0u; i < remapCount; ++i) {
        if (copy->Data.PatrolSplineUUID != 0u &&
            copy->Data.PatrolSplineUUID == remaps[i].Source) {
            copy->Data.PatrolSplineUUID = remaps[i].Destination;
            break;
        }
    }
    copy->Tree = src->Tree;
    if (copy->Tree) {
        copy->Blackboard.InitFromTree(*copy->Tree);
        copy->VM.Bind(copy->Tree.get(), &copy->Blackboard);
    }
    if (dest.Scene != 0u && dest.Entity != 0u) {
        SceneAgents[{dest.Scene, dest.Entity}] = copy.get();
    }
    return copy.release();
}

void AgentStart(void*, void* p, Kite::SDK::EntityRef) {
    if (auto* inst = static_cast<AgentRuntimeInstance*>(p)) {
        inst->Data.Running = true;
        inst->Patrol.CurrentSplineUUID = inst->Data.PatrolSplineUUID;
    }
}

void AgentStop(void*, void* p, Kite::SDK::EntityRef entity) {
    if (auto* inst = static_cast<AgentRuntimeInstance*>(p)) {
        inst->Data.Running = false;
        if (NavService && NavService->StopAgent) {
            (void)NavService->StopAgent(NavService->User, Owner, entity);
        }
    }
}

void AgentUpdate(void*, void* p, Kite::SDK::EntityRef, Kite::SDK::Phase phase, float dt) {
    if (phase != Kite::SDK::Phase::FixedControls || !p) return;
    TickAgent(*static_cast<AgentRuntimeInstance*>(p), dt);
}

void AgentUpdateBatch(void*, void* const* instances, const Kite::SDK::EntityRef*,
                      std::uint32_t count, Kite::SDK::Phase phase, float dt) {
    if (phase != Kite::SDK::Phase::FixedControls || !instances) return;
    for (std::uint32_t i = 0u; i < count; ++i) {
        if (instances[i]) TickAgent(*static_cast<AgentRuntimeInstance*>(instances[i]), dt);
    }
}

} // namespace

std::shared_ptr<CompiledBehaviorTree> LoadOrGetCachedBehaviorTree(const std::string& path) {
    if (path.empty()) return nullptr;
    if (const auto it = g_BTCache.find(path); it != g_BTCache.end()) return it->second;

    std::vector<std::uint8_t> bytes;
    if (!ReadVfsBytes(path, bytes) || bytes.empty()) return nullptr;

    auto tree = std::make_shared<CompiledBehaviorTree>();
    std::string err;
    bool ok = false;
    if (bytes.size() >= 4u) {
        std::uint32_t magic = 0u;
        std::memcpy(&magic, bytes.data(), sizeof(magic));
        if (magic == kBhtrMagic) {
            ok = DeserializeBehaviorTreeBinary(bytes.data(), bytes.size(), *tree, err);
        }
    }
    if (!ok) {
        const std::string_view sv(reinterpret_cast<const char*>(bytes.data()), bytes.size());
        ok = ParseBehaviorTreeAssetText(sv, *tree, err);
    }
    if (!ok) return nullptr;
    g_BTCache.emplace(path, tree);
    return tree;
}

void ClearBehaviorTreeCache() {
    g_BTCache.clear();
}

void TickAgent(AgentRuntimeInstance& agent, float dt) {
    if (!agent.Data.Running || !agent.Data.Enabled || agent.Data.Paused || !agent.Tree) return;

    // M22 Dormancy & Significance Tiering
    std::uint32_t interval = 1u;
    if (SimScaleService && SimScaleService->QueryEntity) {
        Kite::SDK::SimulationScaleQueryResult q{};
        q.StructSize = sizeof(q);
        q.Version = Kite::SDK::Version;
        if (SimScaleService->QueryEntity(SimScaleService->User, Owner,
                                         {agent.Data.SceneId, agent.Data.EntityId}, &q) ==
            Kite::SDK::SimulationScaleStatus::Ok) {
            if (q.Tier == Kite::SDK::SimulationTier::Dormant ||
                q.ActivityState == Kite::SDK::SimulationActivityState::Dormant ||
                q.ActivityState == Kite::SDK::SimulationActivityState::Inactive) {
                if (!agent.SuspendedDormant && NavService && NavService->StopAgent) {
                    (void)NavService->StopAgent(NavService->User, Owner, {agent.Data.SceneId, agent.Data.EntityId});
                }
                agent.SuspendedDormant = true;
                ++Stats.DormantSkips;
                return;
            }
            agent.SuspendedDormant = false;
            if (q.Tier == Kite::SDK::SimulationTier::Near) interval = 2u;
            else if (q.Tier == Kite::SDK::SimulationTier::Far) interval = 4u;
            if (q.IntervalTicks > interval) interval = q.IntervalTicks;
        }
    }
    agent.LastIntervalTicks = interval;
    agent.AccumulatedDt += dt;
    if ((agent.TickCounter++ % interval) != 0u) {
        ++Stats.StaggeredSkips;
        return;
    }
    const float effectiveDt = agent.AccumulatedDt;
    agent.AccumulatedDt = 0.0f;

    BTExecutionCallbacks cb{};
    cb.User = &agent;
    cb.OnUpdatePerception = [](void* u, const BTNodePOD&, float stepDt) {
        auto* a = static_cast<AgentRuntimeInstance*>(u);
        UpdatePerceptionForAgent(a->Data.SceneId, a->Data.EntityId, a, stepDt);
    };
    cb.OnRunEQS = [](void* u, const BTNodePOD& node, BlackboardState& bb) {
        auto* a = static_cast<AgentRuntimeInstance*>(u);
        EvaluateEQSForAgent(a->Data.SceneId, a->Data.EntityId, a, bb, node);
    };
    cb.OnMoveTo = [](void* u, const BTNodePOD& node, BlackboardState& bb, float stepDt, float) -> BTStatus {
        auto* a = static_cast<AgentRuntimeInstance*>(u);
        float target[3]{};
        if (node.KeyIndex != kInvalidKeyIndex && bb.GetVec3(node.KeyIndex, target)) {
            return MoveEntityToward(*a, target, node.FloatParam0 > 0.0f ? node.FloatParam0 : 0.75f, 4.5f, stepDt);
        }
        if (a->HasMoveGoal) {
            return MoveEntityToward(*a, a->MoveGoal.data(), 0.75f, 4.5f, stepDt);
        }
        return BTStatus::Failure;
    };
    cb.OnFollowSplinePatrol = [](void* u, const BTNodePOD& node, BlackboardState&, float stepDt) -> BTStatus {
        return ExecuteFollowSplinePatrol(*static_cast<AgentRuntimeInstance*>(u), node, stepDt);
    };
    cb.OnFaceTarget = [](void*, const BTNodePOD&, BlackboardState&, float) -> BTStatus {
        return BTStatus::Success;
    };
    cb.OnInvestigate = [](void* u, const BTNodePOD& node, BlackboardState& bb, float stepDt, float elapsed) -> BTStatus {
        auto* a = static_cast<AgentRuntimeInstance*>(u);
        float target[3]{};
        if (node.KeyIndex == kInvalidKeyIndex || !bb.GetVec3(node.KeyIndex, target)) return BTStatus::Failure;
        const BTStatus mv = MoveEntityToward(*a, target, 1.0f, 3.5f, stepDt);
        if (mv == BTStatus::Success || (node.FloatParam1 > 0.0f && elapsed >= node.FloatParam1)) {
            return BTStatus::Success;
        }
        return BTStatus::Running;
    };
    cb.OnEmitAction = [](void* u, const BTNodePOD&, const char* actionName, BlackboardState& bb) -> BTStatus {
        auto* a = static_cast<AgentRuntimeInstance*>(u);
        float pos[3]{0.0f, 0.0f, 0.0f};
        (void)GetEntityPos(a->Data.SceneId, a->Data.EntityId, pos);
        const std::uint32_t tIdx = bb.FindKey("TargetEntity");
        const std::uint64_t tgt = (tIdx != kInvalidKeyIndex) ? bb.GetEntity(tIdx) : 0u;
        EmitAIActionEvent(a->Data.SceneId, a->Data.EntityId, actionName, tgt, pos);
        a->LastActionEmitted = actionName ? actionName : "";
        return BTStatus::Success;
    };

    (void)agent.VM.Tick(effectiveDt, cb);
    ++agent.TotalVmTicks;
    ++Stats.AgentTicks;
}

void RegisterAgentComponent(Kite::SDK::ComponentType& outAgent) {
    outAgent = {};
    outAgent.StructSize = sizeof(outAgent);
    outAgent.TypeId = "kite.ai/AIAgent";
    outAgent.Schema = 1;
    outAgent.Required = false;
    outAgent.ContainsEntityReferences = true;
    outAgent.Create = &AgentCreate;
    outAgent.Destroy = &AgentDestroy;
    outAgent.Serialize = &AgentSerialize;
    outAgent.Clone = &AgentClone;
    outAgent.Start = &AgentStart;
    outAgent.Stop = &AgentStop;
    outAgent.Update = &AgentUpdate;
    outAgent.UpdateBatch = &AgentUpdateBatch;
}

void RegisterAIInterfaces() {
    if (BusService && BusService->RegisterPluginInterface) {
        BusService->RegisterPluginInterface(
            BusService->User, Owner,
            Kite::SDK::Contracts::kAIAgentInterfaceV1,
            &g_AgentBusVTable, sizeof(g_AgentBusVTable));
    }
}

void UnregisterAIInterfaces() {
    if (BusService && BusService->UnregisterPluginInterface && Owner != 0u) {
        BusService->UnregisterPluginInterface(BusService->User, Owner,
                                              Kite::SDK::Contracts::kAIAgentInterfaceV1);
    }
}

} // namespace KiteAI::Runtime
