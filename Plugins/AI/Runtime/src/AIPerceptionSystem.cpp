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

constexpr float kDegToRad = 0.01745329252f;
constexpr std::uint32_t kMaxLosRaysPerFrame = 32u;

std::uint32_t g_RaysUsedThisFrame = 0u;
std::uint32_t g_FrameCounter = 0u;

void ForwardFromQuatWxyz(const float q[4], float outFwd[3]) {
    // KiteEngine local forward is -Z
    const float qw = q[0], qx = q[1], qy = q[2], qz = q[3];
    outFwd[0] = -2.0f * (qx * qz + qw * qy);
    outFwd[1] = -2.0f * (qy * qz - qw * qx);
    outFwd[2] = -(1.0f - 2.0f * (qx * qx + qy * qy));
    const float len = std::sqrt(outFwd[0] * outFwd[0] + outFwd[1] * outFwd[1] + outFwd[2] * outFwd[2]);
    if (len > 1e-5f) {
        outFwd[0] /= len; outFwd[1] /= len; outFwd[2] /= len;
    } else {
        outFwd[0] = 0.0f; outFwd[1] = 0.0f; outFwd[2] = -1.0f;
    }
}

void SyncPerceptionToBlackboard(AgentRuntimeInstance* agent, const AIPerceptionData& p) {
    if (!agent || !agent->Tree) return;
    if (const auto idx = agent->Blackboard.FindKey("TargetEntity"); idx != kInvalidKeyIndex) {
        agent->Blackboard.SetEntity(idx, p.HasTarget ? p.TargetEntityUUID : 0u);
    }
    if (const auto idx = agent->Blackboard.FindKey("HasLOS"); idx != kInvalidKeyIndex) {
        agent->Blackboard.SetBool(idx, p.HasLineOfSight);
    }
    if (const auto idx = agent->Blackboard.FindKey("AlertLevel"); idx != kInvalidKeyIndex) {
        agent->Blackboard.SetFloat(idx, p.Awareness);
    }
    if (const auto idx = agent->Blackboard.FindKey("LastKnownPos"); idx != kInvalidKeyIndex) {
        agent->Blackboard.SetVec3(idx, p.LastKnownPos.data());
    }
}

std::uint32_t ComputeAlertState(float awareness) noexcept {
    if (awareness >= 0.85f) return static_cast<std::uint32_t>(Kite::SDK::Contracts::AIAlertState::Alerted);
    if (awareness >= 0.25f) return static_cast<std::uint32_t>(Kite::SDK::Contracts::AIAlertState::Suspicious);
    return static_cast<std::uint32_t>(Kite::SDK::Contracts::AIAlertState::Unaware);
}

void PublishPerceptionEvent(std::uint64_t sceneId,
                            const char* topic,
                            std::uint64_t agentEntityUUID,
                            std::uint64_t targetEntityUUID,
                            std::uint32_t stimulusKind,
                            float awareness,
                            const float pos3[3]) {
    if (!BusService || !BusService->PublishPluginEvent || !topic) return;
    Kite::SDK::Contracts::AIPerceptionEventV1 ev{};
    ev.StructSize = sizeof(ev);
    ev.Version = Kite::SDK::Version;
    ev.SceneId = sceneId;
    ev.AgentEntityUUID = agentEntityUUID;
    ev.TargetEntityUUID = targetEntityUUID;
    ev.StimulusKind = stimulusKind;
    ev.Awareness = awareness;
    if (pos3) std::memcpy(ev.Position, pos3, sizeof(ev.Position));
    BusService->PublishPluginEvent(BusService->User, Owner, sceneId, topic, &ev, sizeof(ev));
}

bool CheckLineOfSightBudgeted(std::uint64_t sceneId,
                              std::uint64_t agentEntityUUID,
                              std::uint64_t targetEntityUUID,
                              const float eyePos[3],
                              const float targetPos[3]) {
    if (!PhysicsService || !PhysicsService->CastRay) return true;
    if (g_RaysUsedThisFrame >= kMaxLosRaysPerFrame) return false;
    ++g_RaysUsedThisFrame;
    ++Stats.PerceptionRaysCast;

    const float dx = targetPos[0] - eyePos[0];
    const float dy = targetPos[1] - eyePos[1];
    const float dz = targetPos[2] - eyePos[2];
    const float dist = std::sqrt(dx * dx + dy * dy + dz * dz);
    if (dist <= 1e-4f) return true;
    const float dir[3]{dx / dist, dy / dist, dz / dist};

    Kite::SDK::PhysicsRayHitPOD hit{};
    hit.StructSize = sizeof(hit);
    hit.Version = Kite::SDK::Version;
    bool hasHit = false;
    const auto st = PhysicsService->CastRay(
        PhysicsService->User, Owner, sceneId,
        eyePos, dir, dist, 0xFFFFFFFFu, true,
        {sceneId, agentEntityUUID}, &hit, &hasHit);
    if (st != Kite::SDK::PhysicsStatus::Ok || !hasHit) return true;
    return hit.HitEntity.Entity == targetEntityUUID;
}

std::string SerializePerception(const AIPerceptionData& p) {
    std::ostringstream out;
    out << "ai-perception-v1 " << p.SightRange << ' ' << p.PeripheralRange << ' '
        << p.HorizontalFovDeg << ' ' << p.EyeHeightOffset << ' '
        << p.AwarenessBuildRate << ' ' << p.AwarenessDecayRate << ' '
        << p.HearingSensitivity << ' ' << p.ThreatMemoryDurationSec << ' '
        << p.TeamId;
    return out.str();
}

bool DeserializePerception(const std::string& text, AIPerceptionData& p) {
    std::istringstream in(text);
    std::string hdr;
    if (!(in >> hdr) || hdr != "ai-perception-v1") return false;
    return static_cast<bool>(
        in >> p.SightRange >> p.PeripheralRange >> p.HorizontalFovDeg >> p.EyeHeightOffset
           >> p.AwarenessBuildRate >> p.AwarenessDecayRate >> p.HearingSensitivity
           >> p.ThreatMemoryDurationSec >> p.TeamId);
}

std::string SerializeStimulus(const AIStimulusSourceData& s) {
    std::ostringstream out;
    out << "ai-stimulus-v1 " << s.TeamId << ' ' << s.VisibilityScale << ' '
        << s.DefaultNoiseRadius << ' ' << (s.DetectableBySight ? 1u : 0u) << ' '
        << (s.DetectableByHearing ? 1u : 0u);
    return out.str();
}

bool DeserializeStimulus(const std::string& text, AIStimulusSourceData& s) {
    std::istringstream in(text);
    std::string hdr;
    std::uint32_t sight = 1u, hear = 1u;
    if (!(in >> hdr) || hdr != "ai-stimulus-v1") return false;
    if (!(in >> s.TeamId >> s.VisibilityScale >> s.DefaultNoiseRadius >> sight >> hear)) return false;
    s.DetectableBySight = (sight != 0u);
    s.DetectableByHearing = (hear != 0u);
    return true;
}

void* PerceptionCreate(void*, Kite::SDK::EntityRef entity, const char* bytes, std::uint32_t count) {
    auto d = std::make_unique<AIPerceptionData>();
    if (count > 0u && bytes) (void)DeserializePerception(std::string(bytes, count), *d);
    d->SceneId = entity.Scene;
    d->EntityId = entity.Entity;
    if (entity.Scene != 0u && entity.Entity != 0u) {
        ScenePerceptions[{entity.Scene, entity.Entity}] = d.get();
    }
    return d.release();
}

void PerceptionDestroy(void*, void* p) {
    auto* d = static_cast<AIPerceptionData*>(p);
    if (d && d->SceneId != 0u && d->EntityId != 0u) {
        const auto it = ScenePerceptions.find({d->SceneId, d->EntityId});
        if (it != ScenePerceptions.end() && it->second == d) ScenePerceptions.erase(it);
    }
    delete d;
}

bool PerceptionSerialize(void*, const void* p, Kite::SDK::TextSink sink, void* user) {
    if (!p || !sink) return false;
    const std::string t = SerializePerception(*static_cast<const AIPerceptionData*>(p));
    return sink(user, t.data(), static_cast<std::uint32_t>(t.size()));
}

void* PerceptionClone(void*, const void* p, Kite::SDK::EntityRef dest, const Kite::SDK::EntityRemap*, std::uint32_t) {
    if (!p) return nullptr;
    auto c = std::make_unique<AIPerceptionData>(*static_cast<const AIPerceptionData*>(p));
    c->SceneId = dest.Scene;
    c->EntityId = dest.Entity;
    c->HasTarget = false;
    c->HasLineOfSight = false;
    c->Awareness = 0.0f;
    c->MemoryRemainingSec = 0.0f;
    if (dest.Scene != 0u && dest.Entity != 0u) {
        ScenePerceptions[{dest.Scene, dest.Entity}] = c.get();
    }
    return c.release();
}

void* StimulusCreate(void*, Kite::SDK::EntityRef entity, const char* bytes, std::uint32_t count) {
    auto d = std::make_unique<AIStimulusSourceData>();
    if (count > 0u && bytes) (void)DeserializeStimulus(std::string(bytes, count), *d);
    d->SceneId = entity.Scene;
    d->EntityId = entity.Entity;
    if (entity.Scene != 0u && entity.Entity != 0u) {
        SceneStimulusSources[{entity.Scene, entity.Entity}] = d.get();
    }
    return d.release();
}

void StimulusDestroy(void*, void* p) {
    auto* d = static_cast<AIStimulusSourceData*>(p);
    if (d && d->SceneId != 0u && d->EntityId != 0u) {
        const auto it = SceneStimulusSources.find({d->SceneId, d->EntityId});
        if (it != SceneStimulusSources.end() && it->second == d) SceneStimulusSources.erase(it);
    }
    delete d;
}

bool StimulusSerialize(void*, const void* p, Kite::SDK::TextSink sink, void* user) {
    if (!p || !sink) return false;
    const std::string t = SerializeStimulus(*static_cast<const AIStimulusSourceData*>(p));
    return sink(user, t.data(), static_cast<std::uint32_t>(t.size()));
}

void* StimulusClone(void*, const void* p, Kite::SDK::EntityRef dest, const Kite::SDK::EntityRemap*, std::uint32_t) {
    if (!p) return nullptr;
    auto c = std::make_unique<AIStimulusSourceData>(*static_cast<const AIStimulusSourceData*>(p));
    c->SceneId = dest.Scene;
    c->EntityId = dest.Entity;
    if (dest.Scene != 0u && dest.Entity != 0u) {
        SceneStimulusSources[{dest.Scene, dest.Entity}] = c.get();
    }
    return c.release();
}

bool BusReportNoiseStimulus(void*, std::uint64_t sceneId, std::uint64_t sourceEntityUUID,
                            const float* worldPos3, float loudness, std::uint32_t) {
    if (!worldPos3 || loudness <= 0.0f) return false;
    bool heardAny = false;
    for (auto& [key, pPtr] : ScenePerceptions) {
        if (key.SceneId != sceneId || !pPtr || key.EntityId == sourceEntityUUID) continue;
        Kite::SDK::Transform xf{};
        if (!Services || !Services->GetTransform ||
            !Services->GetTransform(Services->User, Owner, {sceneId, key.EntityId}, &xf)) {
            continue;
        }
        const float dx = worldPos3[0] - xf.Position[0];
        const float dy = worldPos3[1] - xf.Position[1];
        const float dz = worldPos3[2] - xf.Position[2];
        const float dist = std::sqrt(dx * dx + dy * dy + dz * dz);
        const float effectiveRange = std::max(0.5f, loudness * pPtr->HearingSensitivity);
        if (dist <= effectiveRange) {
            const float gain = std::clamp(1.0f - (dist / effectiveRange), 0.15f, 1.0f);
            pPtr->Awareness = std::clamp(pPtr->Awareness + gain * 0.65f, 0.0f, 1.0f);
            pPtr->LastKnownPos = {worldPos3[0], worldPos3[1], worldPos3[2]};
            pPtr->MemoryRemainingSec = pPtr->ThreatMemoryDurationSec;
            if (sourceEntityUUID != 0u) {
                pPtr->HasTarget = true;
                pPtr->TargetEntityUUID = sourceEntityUUID;
            }
            const std::uint32_t nextAlert = ComputeAlertState(pPtr->Awareness);
            if (nextAlert > pPtr->LastAlertState && nextAlert >= 1u) {
                PublishPerceptionEvent(sceneId, Kite::SDK::Contracts::kAITargetSpottedTopic,
                                       key.EntityId, sourceEntityUUID, 1u, pPtr->Awareness, worldPos3);
            }
            pPtr->LastAlertState = nextAlert;
            if (const auto aIt = SceneAgents.find(key); aIt != SceneAgents.end()) {
                SyncPerceptionToBlackboard(aIt->second, *pPtr);
            }
            heardAny = true;
        }
    }
    return heardAny;
}

bool BusReportDamageStimulus(void*, std::uint64_t sceneId, std::uint64_t victimEntityUUID,
                             std::uint64_t instigatorEntityUUID, const float* worldPos3, float amount) {
    if (amount <= 0.0f) return false;
    const auto pIt = ScenePerceptions.find({sceneId, victimEntityUUID});
    if (pIt == ScenePerceptions.end() || !pIt->second) return false;
    AIPerceptionData& p = *pIt->second;
    p.Awareness = 1.0f;
    p.HasTarget = (instigatorEntityUUID != 0u);
    p.TargetEntityUUID = instigatorEntityUUID;
    p.MemoryRemainingSec = p.ThreatMemoryDurationSec;
    if (worldPos3) {
        p.LastKnownPos = {worldPos3[0], worldPos3[1], worldPos3[2]};
    }
    p.LastAlertState = static_cast<std::uint32_t>(Kite::SDK::Contracts::AIAlertState::Alerted);
    PublishPerceptionEvent(sceneId, Kite::SDK::Contracts::kAITargetSpottedTopic,
                           victimEntityUUID, instigatorEntityUUID, 2u, p.Awareness, p.LastKnownPos.data());
    if (const auto aIt = SceneAgents.find({sceneId, victimEntityUUID}); aIt != SceneAgents.end()) {
        SyncPerceptionToBlackboard(aIt->second, p);
    }
    return true;
}

bool BusQueryThreatState(void*, std::uint64_t sceneId, std::uint64_t agentEntityUUID,
                         Kite::SDK::Contracts::AIThreatStateV1* outState) {
    if (!outState) return false;
    *outState = {};
    outState->StructSize = sizeof(*outState);
    outState->Version = Kite::SDK::Version;
    const auto pIt = ScenePerceptions.find({sceneId, agentEntityUUID});
    if (pIt == ScenePerceptions.end() || !pIt->second) return false;
    const AIPerceptionData& p = *pIt->second;
    outState->HasTarget = p.HasTarget ? 1u : 0u;
    outState->HasLineOfSight = p.HasLineOfSight ? 1u : 0u;
    outState->AlertState = static_cast<Kite::SDK::Contracts::AIAlertState>(ComputeAlertState(p.Awareness));
    outState->TargetEntityUUID = p.TargetEntityUUID;
    outState->Awareness = p.Awareness;
    std::memcpy(outState->LastKnownPos, p.LastKnownPos.data(), sizeof(outState->LastKnownPos));
    outState->MemoryRemainingSec = p.MemoryRemainingSec;
    return true;
}

Kite::SDK::Contracts::AIPerceptionInterfaceV1 g_PerceptionBusVTable{
    sizeof(Kite::SDK::Contracts::AIPerceptionInterfaceV1),
    Kite::SDK::Version,
    nullptr,
    &BusReportNoiseStimulus,
    &BusReportDamageStimulus,
    &BusQueryThreatState
};

} // namespace

void ResetPerceptionFrameBudget() noexcept {
    g_RaysUsedThisFrame = 0u;
    ++g_FrameCounter;
}

void UpdatePerceptionForAgent(std::uint64_t sceneId, std::uint64_t agentEntityUUID,
                              AgentRuntimeInstance* agent, float dt) {
    const auto pIt = ScenePerceptions.find({sceneId, agentEntityUUID});
    if (pIt == ScenePerceptions.end() || !pIt->second || !Services || !Services->GetTransform) return;
    AIPerceptionData& p = *pIt->second;

    if (g_RaysUsedThisFrame >= kMaxLosRaysPerFrame) {
        g_RaysUsedThisFrame = 0u; // reset per logical cycle if called directly in unit tests
    }

    Kite::SDK::Transform agentXf{};
    if (!Services->GetTransform(Services->User, Owner, {sceneId, agentEntityUUID}, &agentXf)) return;
    const float eyePos[3]{agentXf.Position[0], agentXf.Position[1] + p.EyeHeightOffset, agentXf.Position[2]};
    float fwd[3]{};
    ForwardFromQuatWxyz(agentXf.Rotation, fwd);
    const float halfFovCos = std::cos(std::clamp(p.HorizontalFovDeg * 0.5f, 5.0f, 179.0f) * kDegToRad);

    bool sawAny = false;
    std::uint64_t bestTarget = 0u;
    float bestDist = 1e20f;
    float bestPos[3]{};

    for (const auto& [sKey, sPtr] : SceneStimulusSources) {
        if (sKey.SceneId != sceneId || !sPtr || sKey.EntityId == agentEntityUUID) continue;
        if (!sPtr->DetectableBySight || sPtr->TeamId == p.TeamId) continue;

        Kite::SDK::Transform tXf{};
        if (!Services->GetTransform(Services->User, Owner, {sceneId, sKey.EntityId}, &tXf)) continue;
        const float targetPos[3]{tXf.Position[0], tXf.Position[1] + 1.0f, tXf.Position[2]};
        const float dx = targetPos[0] - eyePos[0];
        const float dy = targetPos[1] - eyePos[1];
        const float dz = targetPos[2] - eyePos[2];
        const float dist = std::sqrt(dx * dx + dy * dy + dz * dz);
        const float maxSight = p.SightRange * std::max(0.1f, sPtr->VisibilityScale);
        if (dist > maxSight || dist >= bestDist) continue;

        const bool inPeripheral = (dist <= p.PeripheralRange * std::max(0.1f, sPtr->VisibilityScale));
        if (!inPeripheral && dist > 1e-4f) {
            const float dot = (dx * fwd[0] + dy * fwd[1] + dz * fwd[2]) / dist;
            if (dot < halfFovCos) continue;
        }
        if (!CheckLineOfSightBudgeted(sceneId, agentEntityUUID, sKey.EntityId, eyePos, targetPos)) {
            continue;
        }
        sawAny = true;
        bestDist = dist;
        bestTarget = sKey.EntityId;
        std::memcpy(bestPos, targetPos, sizeof(bestPos));
    }

    const bool hadTarget = p.HasTarget;
    if (sawAny) {
        p.HasLineOfSight = true;
        p.HasTarget = true;
        p.TargetEntityUUID = bestTarget;
        p.LastKnownPos = {bestPos[0], bestPos[1], bestPos[2]};
        p.MemoryRemainingSec = p.ThreatMemoryDurationSec;
        p.Awareness = std::clamp(p.Awareness + p.AwarenessBuildRate * std::max(0.0f, dt), 0.0f, 1.0f);
        const std::uint32_t nextAlert = ComputeAlertState(p.Awareness);
        if (!hadTarget || (nextAlert > p.LastAlertState && nextAlert >= 1u)) {
            PublishPerceptionEvent(sceneId, Kite::SDK::Contracts::kAITargetSpottedTopic,
                                   agentEntityUUID, bestTarget, 0u, p.Awareness, bestPos);
        }
        p.LastAlertState = nextAlert;
    } else {
        p.HasLineOfSight = false;
        p.Awareness = std::clamp(p.Awareness - p.AwarenessDecayRate * std::max(0.0f, dt), 0.0f, 1.0f);
        if (p.MemoryRemainingSec > 0.0f) {
            p.MemoryRemainingSec = std::max(0.0f, p.MemoryRemainingSec - std::max(0.0f, dt));
            if (p.MemoryRemainingSec <= 0.0f && p.HasTarget) {
                const std::uint64_t lostId = p.TargetEntityUUID;
                p.HasTarget = false;
                p.TargetEntityUUID = 0u;
                p.LastAlertState = 0u;
                PublishPerceptionEvent(sceneId, Kite::SDK::Contracts::kAITargetLostTopic,
                                       agentEntityUUID, lostId, 0u, p.Awareness, p.LastKnownPos.data());
            }
        }
    }

    SyncPerceptionToBlackboard(agent, p);
}

void EmitAIActionEvent(std::uint64_t sceneId, std::uint64_t agentEntityUUID,
                       const char* actionName, std::uint64_t targetEntityUUID,
                       const float pos3[3]) {
    if (!BusService || !BusService->PublishPluginEvent || !actionName) return;
    Kite::SDK::Contracts::AIActionEventV1 ev{};
    ev.StructSize = sizeof(ev);
    ev.Version = Kite::SDK::Version;
    ev.SceneId = sceneId;
    ev.AgentEntityUUID = agentEntityUUID;
    ev.TargetEntityUUID = targetEntityUUID;
    std::strncpy(ev.ActionName, actionName, sizeof(ev.ActionName) - 1u);
    if (pos3) std::memcpy(ev.Position, pos3, sizeof(ev.Position));
    BusService->PublishPluginEvent(BusService->User, Owner, sceneId,
                                   Kite::SDK::Contracts::kAIActionTriggeredTopic, &ev, sizeof(ev));
}

void RegisterPerceptionComponent(Kite::SDK::ComponentType& outPerception,
                                 Kite::SDK::ComponentType& outStimulus) {
    outPerception = {};
    outPerception.StructSize = sizeof(outPerception);
    outPerception.TypeId = "kite.ai/AIPerception";
    outPerception.Schema = 1;
    outPerception.Required = false;
    outPerception.Create = &PerceptionCreate;
    outPerception.Destroy = &PerceptionDestroy;
    outPerception.Serialize = &PerceptionSerialize;
    outPerception.Clone = &PerceptionClone;

    outStimulus = {};
    outStimulus.StructSize = sizeof(outStimulus);
    outStimulus.TypeId = "kite.ai/AIStimulusSource";
    outStimulus.Schema = 1;
    outStimulus.Required = false;
    outStimulus.Create = &StimulusCreate;
    outStimulus.Destroy = &StimulusDestroy;
    outStimulus.Serialize = &StimulusSerialize;
    outStimulus.Clone = &StimulusClone;
}

void RegisterPerceptionInterface() {
    if (BusService && BusService->RegisterPluginInterface) {
        BusService->RegisterPluginInterface(
            BusService->User, Owner,
            Kite::SDK::Contracts::kAIPerceptionInterfaceV1,
            &g_PerceptionBusVTable, sizeof(g_PerceptionBusVTable));
    }
}

void UnregisterPerceptionInterface() {
    if (BusService && BusService->UnregisterPluginInterface && Owner != 0u) {
        BusService->UnregisterPluginInterface(BusService->User, Owner,
                                              Kite::SDK::Contracts::kAIPerceptionInterfaceV1);
    }
}

} // namespace KiteAI::Runtime
