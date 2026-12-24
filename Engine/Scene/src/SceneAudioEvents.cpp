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

#include <Kite/SceneAudioBridge.hpp>

#include <Kite/AnimationComponents.hpp>
#include <Kite/AudioEngine.hpp>
#include <Kite/Components.hpp>
#include <Kite/Entity.hpp>
#include <Kite/PhysicsMaterial.hpp>
#include <Kite/PhysicsScene.hpp>
#include <Kite/SceneData.hpp>
#include <Kite/ScenePhysicsQueries.hpp>
#include <Kite/SoundCue.hpp>
#include <Kite/SurfaceAudioTable.hpp>
#include <Kite/WorldQueryRegistry.hpp>

#include <algorithm>
#include <cctype>
#include <string>
#include <string_view>
#include <unordered_map>

namespace Kite {
    namespace {

        bool StartsWithNoCase(std::string_view text, std::string_view prefix) noexcept {
            if (text.size() < prefix.size()) return false;
            for (size_t i = 0; i < prefix.size(); ++i) {
                if (std::tolower(static_cast<unsigned char>(text[i])) !=
                    std::tolower(static_cast<unsigned char>(prefix[i]))) {
                    return false;
                }
            }
            return true;
        }

        bool EqNoCase(std::string_view a, std::string_view b) noexcept {
            if (a.size() != b.size()) return false;
            for (size_t i = 0; i < a.size(); ++i) {
                if (std::tolower(static_cast<unsigned char>(a[i])) !=
                    std::tolower(static_cast<unsigned char>(b[i]))) {
                    return false;
                }
            }
            return true;
        }

        bool ClassifyAudioEvent(std::string_view rawName, std::string& outCategory, bool& outNeedsGroundSurface) {
            outNeedsGroundSurface = false;
            if (rawName.empty()) return false;
            if (EqNoCase(rawName, "Footstep") || EqNoCase(rawName, "Step")) {
                outCategory = "Footstep";
                outNeedsGroundSurface = true;
                return true;
            }
            if (EqNoCase(rawName, "Land") || EqNoCase(rawName, "Landing")) {
                outCategory = "Land";
                outNeedsGroundSurface = true;
                return true;
            }
            if (EqNoCase(rawName, "WeaponFire") || EqNoCase(rawName, "Fire") || EqNoCase(rawName, "Gunshot")) {
                outCategory = "WeaponFire";
                return true;
            }
            if (EqNoCase(rawName, "Reload")) {
                outCategory = "Reload";
                return true;
            }
            if (StartsWithNoCase(rawName, "SFX:")) {
                outCategory = std::string(rawName.substr(4));
                return !outCategory.empty();
            }
            if (StartsWithNoCase(rawName, "Audio:")) {
                outCategory = std::string(rawName.substr(6));
                return !outCategory.empty();
            }
            return false;
        }

        uint32_t SampleGroundSurfaceTagId(SceneData& scene,
                                          entt::entity entityID,
                                          const glm::vec3& worldPos,
                                          PhysicsScene* physicsScene) {
            if (physicsScene) {
                std::vector<PhysicsBodyHandle> ignored;
                ScenePhysicsQueries::CollectHierarchyBodies(scene, entityID, ignored, true, true);
                SceneQueryFilter filter;
                filter.TriggerMode = SceneQueryTriggerMode::Ignore;
                filter.IgnoreBodies = ignored;
                SceneHitResult hit{};
                if (ScenePhysicsQueries::Raycast(
                        scene, physicsScene, worldPos + glm::vec3(0.0f, 0.5f, 0.0f),
                        glm::vec3(0.0f, -1.0f, 0.0f), 2.5f, hit, filter)) {
                    return hit.SurfaceTagId;
                }
            }
            const auto& origin = scene.GetWorldOriginFrame().OriginD;
            const TerrainSurfaceSample ts = WorldQueryRegistry::SampleTerrainSurfaceD(
                scene.GetInstanceId(),
                origin.x + static_cast<double>(worldPos.x),
                origin.z + static_cast<double>(worldPos.z));
            return ts.Valid ? ts.SurfaceTagId : 0u;
        }

    } // namespace

    u32 SceneAudioBridge::ProcessAnimationAudioEvents(SceneData& scene, PhysicsScene* physicsScene) {
        const auto table = GetSurfaceAudioTable(scene);
        if (!table) return 0u;

        auto& registry = scene.GetRegistry();
        u32 triggered = 0u;
        auto view = registry.view<AnimationEventBufferComponent>();
        for (auto entityID : view) {
            const auto& buf = view.get<AnimationEventBufferComponent>(entityID);
            if (buf.Events.empty()) continue;

            const glm::vec3 worldPos = registry.all_of<TransformComponent>(entityID)
                ? glm::vec3(scene.GetWorldTransform(entityID)[3])
                : glm::vec3(0.0f);
            const uint64_t senderUuid = registry.all_of<IDComponent>(entityID)
                ? static_cast<uint64_t>(registry.get<IDComponent>(entityID).ID)
                : 0ull;

            for (const auto& evt : buf.Events) {
                std::string category;
                bool needsGround = false;
                if (!ClassifyAudioEvent(evt.EventName, category, needsGround)) continue;

                uint32_t tagId = 0u;
                std::string surfaceName = "Default";
                if (!evt.StringParam.empty()) {
                    surfaceName = evt.StringParam;
                    tagId = SurfaceAudioTable::ComputeSurfaceTagId(surfaceName);
                } else if (needsGround) {
                    tagId = SampleGroundSurfaceTagId(scene, entityID, worldPos, physicsScene);
                    const std::string resolved = SurfaceTagRegistry::Get().Resolve(tagId);
                    if (!resolved.empty()) surfaceName = resolved;
                }

                const SurfaceAudioEntry* entry = table->Resolve(category, surfaceName);
                if (!entry) entry = table->ResolveByTagId(category, tagId);
                if (!entry || entry->SoundCuePath.empty()) continue;

                std::unordered_map<std::string, std::string> sw{ { "Surface", surfaceName } };
                SoundCueEvalResult eval{};
                const float volScale = (evt.FloatParam > 0.0f ? evt.FloatParam : 1.0f) * entry->VolumeScale;
                const VoiceHandle vh = AudioEngine::PlaySoundCuePath(
                    entry->SoundCuePath, true, worldPos, volScale, 1.0f, &sw, &eval);

                const float noiseR = (entry->NoiseRadius > 0.0f) ? entry->NoiseRadius : eval.NoiseRadius;
                const float noiseL = (entry->NoiseLoudness > 0.0f)
                    ? entry->NoiseLoudness
                    : (eval.NoiseLoudness > 0.0f ? eval.NoiseLoudness : 1.0f);
                if (noiseR > 0.0f) {
                    WorldQueryRegistry::ReportAINoiseStimulus(
                        scene.GetInstanceId(), senderUuid, worldPos, noiseR, noiseL);
                }
                if (vh != kInvalidVoiceHandle || !eval.Layers.empty() || noiseR > 0.0f) {
                    ++triggered;
                }
            }
        }
        return triggered;
    }

} // namespace Kite
