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

#include <KiteAI/BehaviorTreeVM.hpp>
#include <algorithm>
#include <cmath>
#include <cstring>

namespace KiteAI {

void BlackboardState::InitFromTree(const CompiledBehaviorTree& tree) {
    Tree = &tree;
    Slots.resize(tree.BlackboardKeys.size());
    ResetDefaults();
}

void BlackboardState::ResetDefaults() noexcept {
    if (!Tree) return;
    for (std::size_t i = 0u; i < Tree->BlackboardKeys.size() && i < Slots.size(); ++i) {
        const auto& k = Tree->BlackboardKeys[i];
        auto& s = Slots[i];
        s.Type = k.Type;
        s.BoolVal = k.DefaultBool;
        s.IntVal = k.DefaultInt;
        s.FloatVal = k.DefaultFloat;
        s.Vec3Val[0] = k.DefaultVec3[0];
        s.Vec3Val[1] = k.DefaultVec3[1];
        s.Vec3Val[2] = k.DefaultVec3[2];
        s.EntityVal = k.DefaultEntity;
        s.StringValOffset = k.DefaultStringOffset;
    }
}

std::uint32_t BlackboardState::FindKey(const char* name) const noexcept {
    return Tree ? Tree->FindKeyIndex(name) : kInvalidKeyIndex;
}

bool BlackboardState::GetBool(std::uint32_t idx, bool fallback) const noexcept {
    if (idx >= Slots.size()) return fallback;
    const auto& s = Slots[idx];
    if (s.Type == BBKeyType::Bool) return s.BoolVal;
    if (s.Type == BBKeyType::Int) return s.IntVal != 0;
    if (s.Type == BBKeyType::Float) return s.FloatVal > 0.5f;
    if (s.Type == BBKeyType::Entity) return s.EntityVal != 0u;
    return fallback;
}

void BlackboardState::SetBool(std::uint32_t idx, bool v) noexcept {
    if (idx < Slots.size()) Slots[idx].BoolVal = v;
}

std::int32_t BlackboardState::GetInt(std::uint32_t idx, std::int32_t fallback) const noexcept {
    return (idx < Slots.size()) ? Slots[idx].IntVal : fallback;
}

void BlackboardState::SetInt(std::uint32_t idx, std::int32_t v) noexcept {
    if (idx < Slots.size()) Slots[idx].IntVal = v;
}

float BlackboardState::GetFloat(std::uint32_t idx, float fallback) const noexcept {
    return (idx < Slots.size()) ? Slots[idx].FloatVal : fallback;
}

void BlackboardState::SetFloat(std::uint32_t idx, float v) noexcept {
    if (idx < Slots.size()) Slots[idx].FloatVal = v;
}

bool BlackboardState::GetVec3(std::uint32_t idx, float out3[3]) const noexcept {
    if (idx >= Slots.size() || !out3) return false;
    out3[0] = Slots[idx].Vec3Val[0];
    out3[1] = Slots[idx].Vec3Val[1];
    out3[2] = Slots[idx].Vec3Val[2];
    return true;
}

void BlackboardState::SetVec3(std::uint32_t idx, const float v3[3]) noexcept {
    if (idx < Slots.size() && v3) {
        Slots[idx].Vec3Val[0] = v3[0];
        Slots[idx].Vec3Val[1] = v3[1];
        Slots[idx].Vec3Val[2] = v3[2];
    }
}

std::uint64_t BlackboardState::GetEntity(std::uint32_t idx, std::uint64_t fallback) const noexcept {
    return (idx < Slots.size()) ? Slots[idx].EntityVal : fallback;
}

void BlackboardState::SetEntity(std::uint32_t idx, std::uint64_t v) noexcept {
    if (idx < Slots.size()) Slots[idx].EntityVal = v;
}

void BehaviorTreeVM::Bind(const CompiledBehaviorTree* tree, BlackboardState* blackboard) {
    m_Tree = tree;
    m_Blackboard = blackboard;
    m_NodeStates.clear();
    if (tree) {
        m_NodeStates.resize(tree->Nodes.size());
    }
    m_ActivePathDepth = 0u;
}

void BehaviorTreeVM::Reset() noexcept {
    for (auto& st : m_NodeStates) {
        st = {};
    }
    m_ActivePathDepth = 0u;
}

void BehaviorTreeVM::PushActiveNode(std::uint32_t depth, std::uint32_t nodeIdx) noexcept {
    if (depth < kMaxActivePathDepth) {
        m_ActivePathIndices[depth] = nodeIdx;
        m_ActivePathDepth = depth + 1u;
    }
}

bool BehaviorTreeVM::EvaluateCondition(const BTNodePOD& node) const noexcept {
    if (!m_Blackboard || node.KeyIndex == kInvalidKeyIndex || node.KeyIndex >= m_Blackboard->Slots.size()) {
        return false;
    }
    const auto& slot = m_Blackboard->Slots[node.KeyIndex];
    const auto op = static_cast<BBCompareOp>(node.OpOrPolicy);
    switch (op) {
        case BBCompareOp::IsTrue: return m_Blackboard->GetBool(node.KeyIndex);
        case BBCompareOp::IsFalse: return !m_Blackboard->GetBool(node.KeyIndex);
        case BBCompareOp::EntityValid: return slot.EntityVal != 0u;
        case BBCompareOp::Equals:
            if (slot.Type == BBKeyType::Bool) return slot.BoolVal == (node.IntParam0 != 0);
            if (slot.Type == BBKeyType::Int) return slot.IntVal == node.IntParam0;
            if (slot.Type == BBKeyType::Float) return std::abs(slot.FloatVal - node.FloatParam0) < 1e-4f;
            if (slot.Type == BBKeyType::Entity) return slot.EntityVal == static_cast<std::uint64_t>(node.IntParam0);
            return false;
        case BBCompareOp::NotEquals:
            if (slot.Type == BBKeyType::Int) return slot.IntVal != node.IntParam0;
            if (slot.Type == BBKeyType::Float) return std::abs(slot.FloatVal - node.FloatParam0) >= 1e-4f;
            return !m_Blackboard->GetBool(node.KeyIndex);
        case BBCompareOp::GreaterThan:
            return (slot.Type == BBKeyType::Int) ? (static_cast<float>(slot.IntVal) > node.FloatParam0)
                                                 : (slot.FloatVal > node.FloatParam0);
        case BBCompareOp::LessThan:
            return (slot.Type == BBKeyType::Int) ? (static_cast<float>(slot.IntVal) < node.FloatParam0)
                                                 : (slot.FloatVal < node.FloatParam0);
        default: return false;
    }
}

void BehaviorTreeVM::TickNodeServices(const BTNodePOD& node, float dt,
                                      const BTExecutionCallbacks& callbacks) noexcept {
    if (!m_Tree || !m_Blackboard) return;
    for (std::uint32_t s = 0u; s < node.ServiceCount; ++s) {
        const std::uint32_t svcIdx = m_Tree->ServiceIndices[node.FirstService + s];
        if (svcIdx >= m_Tree->Nodes.size()) continue;
        const auto& svc = m_Tree->Nodes[svcIdx];
        auto& st = m_NodeStates[svcIdx];
        st.Timer -= dt;
        if (st.Timer <= 0.0f) {
            st.Timer = (svc.FloatParam0 > 0.0f) ? svc.FloatParam0 : 0.1f;
            if (svc.Kind == BTNodeKind::UpdatePerception && callbacks.OnUpdatePerception) {
                callbacks.OnUpdatePerception(callbacks.User, svc, dt);
            } else if (svc.Kind == BTNodeKind::RunEQS && callbacks.OnRunEQS) {
                callbacks.OnRunEQS(callbacks.User, svc, *m_Blackboard);
            }
        }
    }
}

BTStatus BehaviorTreeVM::Tick(float dt, const BTExecutionCallbacks& callbacks) noexcept {
    if (!m_Tree || !m_Blackboard || !m_Tree->IsValid()) return BTStatus::Failure;
    for (auto& st : m_NodeStates) {
        if (st.CooldownRemaining > 0.0f) {
            st.CooldownRemaining = std::max(0.0f, st.CooldownRemaining - dt);
        }
    }
    m_ActivePathDepth = 0u;
    return TickNode(m_Tree->RootNodeIndex, dt, callbacks, 0u);
}

BTStatus BehaviorTreeVM::TickNode(std::uint32_t nodeIdx, float dt,
                                  const BTExecutionCallbacks& callbacks,
                                  std::uint32_t depth) noexcept {
    if (!m_Tree || nodeIdx >= m_Tree->Nodes.size() || depth >= kMaxActivePathDepth) {
        return BTStatus::Failure;
    }
    const auto& node = m_Tree->Nodes[nodeIdx];
    auto& st = m_NodeStates[nodeIdx];
    PushActiveNode(depth, nodeIdx);
    TickNodeServices(node, dt, callbacks);

    switch (node.Kind) {
        case BTNodeKind::Selector: {
            for (std::uint32_t c = 0u; c < node.ChildCount; ++c) {
                const std::uint32_t childIdx = m_Tree->ChildIndices[node.FirstChild + c];
                const BTStatus res = TickNode(childIdx, dt, callbacks, depth + 1u);
                if (res != BTStatus::Failure) {
                    st.ActiveChildOffset = c;
                    st.WasRunning = (res == BTStatus::Running) ? 1u : 0u;
                    return res;
                }
            }
            st.WasRunning = 0u;
            return BTStatus::Failure;
        }
        case BTNodeKind::Sequence: {
            for (std::uint32_t c = 0u; c < node.ChildCount; ++c) {
                const std::uint32_t childIdx = m_Tree->ChildIndices[node.FirstChild + c];
                const BTStatus res = TickNode(childIdx, dt, callbacks, depth + 1u);
                if (res != BTStatus::Success) {
                    st.ActiveChildOffset = c;
                    st.WasRunning = (res == BTStatus::Running) ? 1u : 0u;
                    return res;
                }
            }
            st.WasRunning = 0u;
            return BTStatus::Success;
        }
        case BTNodeKind::Parallel: {
            const bool requireOne = (node.OpOrPolicy == static_cast<std::uint8_t>(ParallelPolicy::RequireOne));
            std::uint32_t succ = 0u, fail = 0u, run = 0u;
            for (std::uint32_t c = 0u; c < node.ChildCount; ++c) {
                const std::uint32_t childIdx = m_Tree->ChildIndices[node.FirstChild + c];
                const BTStatus res = TickNode(childIdx, dt, callbacks, depth + 1u);
                if (res == BTStatus::Success) ++succ;
                else if (res == BTStatus::Failure) ++fail;
                else ++run;
            }
            if (requireOne) {
                if (succ > 0u) return BTStatus::Success;
                if (run > 0u) return BTStatus::Running;
                return BTStatus::Failure;
            }
            if (fail > 0u) return BTStatus::Failure;
            if (run > 0u) return BTStatus::Running;
            return BTStatus::Success;
        }
        case BTNodeKind::BlackboardCondition: {
            if (!EvaluateCondition(node)) return BTStatus::Failure;
            if (node.ChildCount == 0u) return BTStatus::Success;
            return TickNode(m_Tree->ChildIndices[node.FirstChild], dt, callbacks, depth + 1u);
        }
        case BTNodeKind::Cooldown: {
            if (st.CooldownRemaining > 0.0f) return BTStatus::Failure;
            if (node.ChildCount == 0u) return BTStatus::Success;
            const BTStatus res = TickNode(m_Tree->ChildIndices[node.FirstChild], dt, callbacks, depth + 1u);
            if (res != BTStatus::Running) {
                st.CooldownRemaining = std::max(0.0f, node.FloatParam0);
            }
            return res;
        }
        case BTNodeKind::Inverter: {
            if (node.ChildCount == 0u) return BTStatus::Failure;
            const BTStatus res = TickNode(m_Tree->ChildIndices[node.FirstChild], dt, callbacks, depth + 1u);
            if (res == BTStatus::Success) return BTStatus::Failure;
            if (res == BTStatus::Failure) return BTStatus::Success;
            return BTStatus::Running;
        }
        case BTNodeKind::TimeLimit: {
            if (node.ChildCount == 0u) return BTStatus::Failure;
            st.Timer += dt;
            if (node.FloatParam0 > 0.0f && st.Timer >= node.FloatParam0) {
                st.Timer = 0.0f;
                return BTStatus::Failure;
            }
            const BTStatus res = TickNode(m_Tree->ChildIndices[node.FirstChild], dt, callbacks, depth + 1u);
            if (res != BTStatus::Running) st.Timer = 0.0f;
            return res;
        }
        case BTNodeKind::Loop: {
            if (node.ChildCount == 0u) return BTStatus::Success;
            const std::int32_t maxLoops = node.IntParam0;
            const BTStatus res = TickNode(m_Tree->ChildIndices[node.FirstChild], dt, callbacks, depth + 1u);
            if (res == BTStatus::Running) return BTStatus::Running;
            if (res == BTStatus::Failure) { st.LoopCounter = 0; return BTStatus::Failure; }
            ++st.LoopCounter;
            if (maxLoops > 0 && st.LoopCounter >= maxLoops) {
                st.LoopCounter = 0;
                return BTStatus::Success;
            }
            return BTStatus::Running;
        }
        case BTNodeKind::Wait: {
            st.Timer += dt;
            if (st.Timer >= node.FloatParam0) {
                st.Timer = 0.0f;
                return BTStatus::Success;
            }
            return BTStatus::Running;
        }
        case BTNodeKind::SetBlackboard: {
            if (m_Blackboard && node.KeyIndex != kInvalidKeyIndex && node.KeyIndex < m_Blackboard->Slots.size()) {
                auto& slot = m_Blackboard->Slots[node.KeyIndex];
                if (slot.Type == BBKeyType::Bool) slot.BoolVal = (node.IntParam0 != 0);
                else if (slot.Type == BBKeyType::Int) slot.IntVal = node.IntParam0;
                else if (slot.Type == BBKeyType::Float) slot.FloatVal = node.FloatParam0;
            }
            return BTStatus::Success;
        }
        case BTNodeKind::MoveTo: {
            if (!callbacks.OnMoveTo) return BTStatus::Failure;
            st.Timer += dt;
            const BTStatus res = callbacks.OnMoveTo(callbacks.User, node, *m_Blackboard, dt, st.Timer);
            if (res != BTStatus::Running) st.Timer = 0.0f;
            return res;
        }
        case BTNodeKind::FollowSplinePatrol: {
            if (!callbacks.OnFollowSplinePatrol) return BTStatus::Failure;
            return callbacks.OnFollowSplinePatrol(callbacks.User, node, *m_Blackboard, dt);
        }
        case BTNodeKind::FaceTarget: {
            if (!callbacks.OnFaceTarget) return BTStatus::Failure;
            return callbacks.OnFaceTarget(callbacks.User, node, *m_Blackboard, dt);
        }
        case BTNodeKind::Investigate: {
            if (!callbacks.OnInvestigate) return BTStatus::Failure;
            st.Timer += dt;
            const BTStatus res = callbacks.OnInvestigate(callbacks.User, node, *m_Blackboard, dt, st.Timer);
            if (res != BTStatus::Running) st.Timer = 0.0f;
            return res;
        }
        case BTNodeKind::EmitAction: {
            if (!callbacks.OnEmitAction) return BTStatus::Success;
            return callbacks.OnEmitAction(callbacks.User, node, m_Tree->Str(node.ParamStringOffset), *m_Blackboard);
        }
        default:
            return BTStatus::Failure;
    }
}

std::uint32_t BehaviorTreeVM::FormatActivePath(char* outBuf, std::uint32_t bufBytes) const noexcept {
    if (!m_Tree || m_ActivePathDepth == 0u) {
        if (outBuf && bufBytes > 0u) outBuf[0] = '\0';
        return 0u;
    }
    std::uint32_t total = 0u;
    auto append = [&](const char* s) {
        if (!s) return;
        const std::size_t n = std::strlen(s);
        if (outBuf && bufBytes > 0u && total + 1u < bufBytes) {
            const std::uint32_t copyN = static_cast<std::uint32_t>(std::min<std::size_t>(n, bufBytes - 1u - total));
            std::memcpy(outBuf + total, s, copyN);
        }
        total += static_cast<std::uint32_t>(n);
    };
    for (std::uint32_t i = 0u; i < m_ActivePathDepth; ++i) {
        if (i > 0u) append(" / ");
        const std::uint32_t ni = m_ActivePathIndices[i];
        append((ni < m_Tree->Nodes.size()) ? m_Tree->Str(m_Tree->Nodes[ni].NameOffset) : "?");
    }
    if (outBuf && bufBytes > 0u) {
        outBuf[std::min(total, bufBytes - 1u)] = '\0';
    }
    return total;
}

} // namespace KiteAI
