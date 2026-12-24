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
#include <sstream>

namespace KiteAI::Runtime {
namespace {

constexpr float kTwoPi = 6.28318530718f;
constexpr std::uint32_t kMaxEqsCandidates = 64u;

float Dist3(const float a[3], const float b[3]) {
    const float dx = a[0] - b[0];
    const float dy = a[1] - b[1];
    const float dz = a[2] - b[2];
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

std::string SerializeEQS(const AIEnvironmentQueryData& e) {
    std::ostringstream out;
    out << "ai-eqs-v1 " << static_cast<std::uint32_t>(e.Generator) << ' '
        << e.SearchRadius << ' ' << e.SampleCount << ' ' << e.PreferredDistance << ' '
        << e.WeightDistance << ' ' << e.WeightLineOfSight << ' ' << e.WeightCover << ' '
        << e.WeightNavPathCost << ' ' << e.WeightSplineProximity;
    return out.str();
}

bool DeserializeEQS(const std::string& text, AIEnvironmentQueryData& e) {
    std::istringstream in(text);
    std::string hdr;
    std::uint32_t gen = 0u;
    if (!(in >> hdr) || hdr != "ai-eqs-v1") return false;
    if (!(in >> gen >> e.SearchRadius >> e.SampleCount >> e.PreferredDistance
             >> e.WeightDistance >> e.WeightLineOfSight >> e.WeightCover
             >> e.WeightNavPathCost >> e.WeightSplineProximity)) {
        return false;
    }
    e.Generator = static_cast<EQSGeneratorKind>(std::min<std::uint32_t>(gen, 3u));
    e.SampleCount = std::clamp<std::uint32_t>(e.SampleCount, 4u, kMaxEqsCandidates);
    return true;
}

void* EQSCreate(void*, Kite::SDK::EntityRef entity, const char* bytes, std::uint32_t count) {
    auto d = std::make_unique<AIEnvironmentQueryData>();
    if (count > 0u && bytes) (void)DeserializeEQS(std::string(bytes, count), *d);
    d->SceneId = entity.Scene;
    d->EntityId = entity.Entity;
    if (entity.Scene != 0u && entity.Entity != 0u) {
        SceneEQS[{entity.Scene, entity.Entity}] = d.get();
    }
    return d.release();
}

void EQSDestroy(void*, void* p) {
    auto* d = static_cast<AIEnvironmentQueryData*>(p);
    if (d && d->SceneId != 0u && d->EntityId != 0u) {
        const auto it = SceneEQS.find({d->SceneId, d->EntityId});
        if (it != SceneEQS.end() && it->second == d) SceneEQS.erase(it);
    }
    delete d;
}

bool EQSSerialize(void*, const void* p, Kite::SDK::TextSink sink, void* user) {
    if (!p || !sink) return false;
    const std::string t = SerializeEQS(*static_cast<const AIEnvironmentQueryData*>(p));
    return sink(user, t.data(), static_cast<std::uint32_t>(t.size()));
}

void* EQSClone(void*, const void* p, Kite::SDK::EntityRef dest, const Kite::SDK::EntityRemap*, std::uint32_t) {
    if (!p) return nullptr;
    auto c = std::make_unique<AIEnvironmentQueryData>(*static_cast<const AIEnvironmentQueryData*>(p));
    c->SceneId = dest.Scene;
    c->EntityId = dest.Entity;
    c->LastCandidates.clear();
    c->HasBestPosition = false;
    if (dest.Scene != 0u && dest.Entity != 0u) {
        SceneEQS[{dest.Scene, dest.Entity}] = c.get();
    }
    return c.release();
}

bool IsOccludedFromThreat(std::uint64_t sceneId,
                          std::uint64_t agentEntityUUID,
                          std::uint64_t threatEntityUUID,
                          const float candPos[3],
                          const float threatPos[3]) {
    if (!PhysicsService || !PhysicsService->CastRay) return false;
    const float from[3]{candPos[0], candPos[1] + 1.0f, candPos[2]};
    const float to[3]{threatPos[0], threatPos[1] + 1.0f, threatPos[2]};
    const float dx = to[0] - from[0];
    const float dy = to[1] - from[1];
    const float dz = to[2] - from[2];
    const float dist = std::sqrt(dx * dx + dy * dy + dz * dz);
    if (dist <= 1e-4f) return false;
    const float dir[3]{dx / dist, dy / dist, dz / dist};

    Kite::SDK::PhysicsRayHitPOD hit{};
    hit.StructSize = sizeof(hit);
    hit.Version = Kite::SDK::Version;
    bool hasHit = false;
    const auto st = PhysicsService->CastRay(
        PhysicsService->User, Owner, sceneId,
        from, dir, dist, 0xFFFFFFFFu, true,
        {sceneId, agentEntityUUID}, &hit, &hasHit);
    return st == Kite::SDK::PhysicsStatus::Ok && hasHit &&
           hit.HitEntity.Entity != threatEntityUUID;
}

} // namespace

void EvaluateEQSForAgent(std::uint64_t sceneId, std::uint64_t agentEntityUUID,
                         AgentRuntimeInstance* agent, BlackboardState& bb,
                         const BTNodePOD& node) {
    const auto eIt = SceneEQS.find({sceneId, agentEntityUUID});
    if (eIt == SceneEQS.end() || !eIt->second || !Services || !Services->GetTransform) return;
    AIEnvironmentQueryData& eqs = *eIt->second;

    Kite::SDK::Transform agentXf{};
    if (!Services->GetTransform(Services->User, Owner, {sceneId, agentEntityUUID}, &agentXf)) return;

    float threatPos[3]{agentXf.Position[0], agentXf.Position[1], agentXf.Position[2] - 10.0f};
    std::uint64_t threatEntity = 0u;
    if (const auto pIt = ScenePerceptions.find({sceneId, agentEntityUUID});
        pIt != ScenePerceptions.end() && pIt->second && pIt->second->HasTarget) {
        threatPos[0] = pIt->second->LastKnownPos[0];
        threatPos[1] = pIt->second->LastKnownPos[1];
        threatPos[2] = pIt->second->LastKnownPos[2];
        threatEntity = pIt->second->TargetEntityUUID;
    }

    const std::uint32_t count = std::clamp<std::uint32_t>(eqs.SampleCount, 4u, kMaxEqsCandidates);
    const float radius = std::clamp(eqs.SearchRadius, 2.0f, 100.0f);
    eqs.LastCandidates.clear();
    eqs.LastCandidates.reserve(count);

    // Candidate generation (Ring / Grid / Cover / Spline)
    if (eqs.Generator == EQSGeneratorKind::Grid) {
        const std::uint32_t side = std::max<std::uint32_t>(2u, static_cast<std::uint32_t>(std::sqrt(static_cast<float>(count))));
        for (std::uint32_t z = 0u; z < side && eqs.LastCandidates.size() < count; ++z) {
            for (std::uint32_t x = 0u; x < side && eqs.LastCandidates.size() < count; ++x) {
                const float fx = (static_cast<float>(x) / static_cast<float>(side - 1u)) * 2.0f - 1.0f;
                const float fz = (static_cast<float>(z) / static_cast<float>(side - 1u)) * 2.0f - 1.0f;
                EQSCandidateRecord rec{};
                rec.Position[0] = agentXf.Position[0] + fx * radius;
                rec.Position[1] = agentXf.Position[1];
                rec.Position[2] = agentXf.Position[2] + fz * radius;
                rec.Valid = true;
                eqs.LastCandidates.push_back(rec);
            }
        }
    } else if (eqs.Generator == EQSGeneratorKind::Spline && agent && agent->Data.PatrolSplineUUID != 0u &&
               BusService && BusService->QueryPluginInterface) {
        const auto* curve = static_cast<const Kite::SDK::Contracts::SplineCurveInterfaceV1*>(
            BusService->QueryPluginInterface(
                BusService->User, Owner,
                Kite::SDK::Contracts::kSplineCurveInterfaceV1,
                sizeof(Kite::SDK::Contracts::SplineCurveInterfaceV1)));
        float totalLen = 0.0f;
        if (curve && curve->GetTotalLength(curve->User, sceneId, agent->Data.PatrolSplineUUID, &totalLen) && totalLen > 0.1f) {
            for (std::uint32_t i = 0u; i < count; ++i) {
                const float d = totalLen * (static_cast<float>(i) / static_cast<float>(std::max<std::uint32_t>(1u, count - 1u)));
                Kite::SDK::Contracts::SplineSampleV1 s{};
                if (curve->SampleAtDistance(curve->User, sceneId, agent->Data.PatrolSplineUUID, d, &s) && s.Valid != 0u) {
                    EQSCandidateRecord rec{};
                    rec.Position[0] = s.Position[0];
                    rec.Position[1] = s.Position[1];
                    rec.Position[2] = s.Position[2];
                    rec.Valid = true;
                    eqs.LastCandidates.push_back(rec);
                }
            }
        }
    }
    if (eqs.LastCandidates.empty()) {
        // Ring / Cover fallback ring
        for (std::uint32_t i = 0u; i < count; ++i) {
            const float ang = (static_cast<float>(i) / static_cast<float>(count)) * kTwoPi;
            EQSCandidateRecord rec{};
            rec.Position[0] = agentXf.Position[0] + std::cos(ang) * radius;
            rec.Position[1] = agentXf.Position[1];
            rec.Position[2] = agentXf.Position[2] + std::sin(ang) * radius;
            rec.Valid = true;
            eqs.LastCandidates.push_back(rec);
        }
    }

    // Optional NavMesh projection + weighted scoring
    float bestScore = -1e20f;
    std::size_t bestIdx = 0u;
    const float halfExt[3]{2.0f, 3.0f, 2.0f};
    const float weightSum = std::max(1e-4f,
        eqs.WeightDistance + eqs.WeightLineOfSight + eqs.WeightCover +
        eqs.WeightNavPathCost + eqs.WeightSplineProximity);

    for (std::size_t i = 0u; i < eqs.LastCandidates.size(); ++i) {
        auto& c = eqs.LastCandidates[i];
        if (NavService && NavService->FindNearestPoint) {
            Kite::SDK::NavPointSamplePOD sample{};
            sample.StructSize = sizeof(sample);
            sample.Version = Kite::SDK::Version;
            if (NavService->FindNearestPoint(NavService->User, Owner, sceneId,
                                             agent ? agent->Data.NavAgentTypeId : 0u,
                                             c.Position, nullptr, halfExt, &sample) == Kite::SDK::NavStatus::Ok &&
                sample.Valid != 0u) {
                c.Position[0] = sample.Position[0];
                c.Position[1] = sample.Position[1];
                c.Position[2] = sample.Position[2];
            }
        }

        const float distToThreat = Dist3(c.Position, threatPos);
        const float distFromSelf = Dist3(c.Position, agentXf.Position);
        const float distScore = std::clamp(1.0f - std::abs(distToThreat - eqs.PreferredDistance) / std::max(1.0f, radius * 2.0f), 0.0f, 1.0f);
        const bool occluded = IsOccludedFromThreat(sceneId, agentEntityUUID, threatEntity, c.Position, threatPos);
        const float coverScore = occluded ? 1.0f : 0.0f;
        const float losScore = occluded ? 0.0f : 1.0f;
        const float costScore = std::clamp(1.0f - (distFromSelf / std::max(1.0f, radius * 2.0f)), 0.0f, 1.0f);

        c.Score = (distScore * eqs.WeightDistance +
                   losScore * eqs.WeightLineOfSight +
                   coverScore * eqs.WeightCover +
                   costScore * eqs.WeightNavPathCost) / weightSum;
        if (c.Score > bestScore) {
            bestScore = c.Score;
            bestIdx = i;
        }
    }

    if (!eqs.LastCandidates.empty()) {
        const auto& best = eqs.LastCandidates[bestIdx];
        eqs.BestPosition = {best.Position[0], best.Position[1], best.Position[2]};
        eqs.HasBestPosition = true;
        if (node.OutKeyIndex != kInvalidKeyIndex) {
            bb.SetVec3(node.OutKeyIndex, eqs.BestPosition.data());
        } else if (const auto idx = bb.FindKey("CoverPos"); idx != kInvalidKeyIndex) {
            bb.SetVec3(idx, eqs.BestPosition.data());
        }
    }
    ++eqs.LastEvalTick;
    ++Stats.EQSEvaluations;
}

void RegisterEQSComponent(Kite::SDK::ComponentType& outEQS) {
    outEQS = {};
    outEQS.StructSize = sizeof(outEQS);
    outEQS.TypeId = "kite.ai/AIEnvironmentQuery";
    outEQS.Schema = 1;
    outEQS.Required = false;
    outEQS.Create = &EQSCreate;
    outEQS.Destroy = &EQSDestroy;
    outEQS.Serialize = &EQSSerialize;
    outEQS.Clone = &EQSClone;
}

} // namespace KiteAI::Runtime
