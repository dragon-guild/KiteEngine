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

#include "PluginServicesInternal.hpp"
#include <Kite/ScenePluginContractBridge.hpp>
#include <Kite/WorldQueryRegistry.hpp>

namespace Kite {
using namespace Kite::PluginServicesDetail;

bool ValidatePluginAssetDocument(const std::filesystem::path& path, std::string& error) {
    try {
        std::vector<std::string> errors;
        if (PrefabSerializer::IsPrefabFile(path)) {
            Scene preview;
            if (!PrefabSerializer::Deserialize(path, &preview) || !preview.ExtensionsReady(errors)) {
                error = errors.empty() ? "Prefab plugin data could not be instantiated" : errors.front(); return false;
            }
            return true;
        }
        SceneData preview;
        if (!SceneDataDocument::Deserialize(FileSystem::ReadTextFile(path), preview) || !preview.ExtensionsReady(errors)) {
            error = errors.empty() ? "Scene plugin data could not be read" : errors.front(); return false;
        }
        return true;
    } catch (const std::exception& exception) { error = exception.what(); return false; }
}

void PluginServiceSession::State::StopOwner(std::uint64_t owner) {
    const auto found = Owners.find(owner);
    const bool initialized = found != Owners.end() && found->second->Initialized;
    if (found != Owners.end()) { found->second->Active = false; found->second->Completions.Invalidate(); }
    for (auto& [id, type] : Types) {
        if (type && type->Owner == owner) {
            type->Active = false;
            if (type->Handle != SDK::kInvalidComponentTypeHandle && type->Handle < TypesByHandle.size()) {
                TypesByHandle[type->Handle].reset();
            }
        }
    }
    for (;;) {
        const auto it = std::find_if(Jobs.begin(), Jobs.end(), [&](const auto& entry) { return entry.second->Owner == owner; });
        if (it == Jobs.end()) break;
        auto job = std::move(it->second); Jobs.erase(it); job->Handle.Cancel(); job->Handle.Wait();
    }
    if (!initialized) {
        const auto scenes = Scenes;
        for (const auto& weak : scenes) {
            if (auto locked = weak.lock(); locked && locked->GetExtensionTypeTag() == kPluginSceneExtensionTag) {
                static_cast<PluginScene*>(locked.get())->RollbackOwner(owner);
            }
        }
    }
    for (auto it = OwnerTeardownHooks.rbegin(); it != OwnerTeardownHooks.rend(); ++it) {
        if (*it) {
            Checked([&] { (*it)(*this, owner); return true; });
        }
    }
    {
        std::unique_lock<std::shared_mutex> lock(OwnersMutex);
        Owners.erase(owner);
    }
}
namespace {
Entity Find(SDK::EntityRef ref) {
    auto* scene = SceneData::FindInstance(ref.Scene); return scene ? scene->GetEntityByUUID(UUID(ref.Entity)) : Entity{};
}
PluginScene* Pool(Entity entity) {
    return entity ? FastPluginScene(entity.GetSceneData()) : nullptr;
}
void ClearOwnerMemoryGauges(PluginServiceSession::State& state, std::uint64_t owner) {
    if (const auto mgIt = state.OwnerMemoryGauges.find(owner); mgIt != state.OwnerMemoryGauges.end()) {
        auto& telemetry = MemoryTelemetryRegistry::Get();
        for (const auto& [name, domainId] : mgIt->second) {
            (void)name;
            telemetry.SetGauge(domainId, 0ull);
        }
        state.OwnerMemoryGauges.erase(mgIt);
    }
}
bool OwnsType(PluginServiceSession::State& state, std::uint64_t caller, std::uint64_t typeOwner) {
    if (caller == typeOwner) return true;
    const std::uint64_t callerGroup = state.GroupIdForOwner(caller);
    const std::uint64_t ownerGroup = state.GroupIdForOwner(typeOwner);
    if (callerGroup != 0ull && ownerGroup != 0ull) return callerGroup == ownerGroup;
    const auto callerId = Registry::PluginIdFor(state.Registrations, caller);
    return !callerId.empty() && callerId == Registry::PluginIdFor(state.Registrations, typeOwner);
}
bool OwnsTypeFast(const PluginServiceSession::State& state, std::uint64_t caller, const NativeType& type) noexcept {
    if (caller == type.Owner) return true;
    const std::uint64_t callerGroup = state.GroupIdForOwner(caller);
    if (callerGroup != 0ull) return callerGroup == type.PluginGroupId;
    return Checked([&] {
        const auto callerId = Registry::PluginIdFor(state.Registrations, caller);
        return !callerId.empty() && callerId == type.PluginId;
    });
}
NativeType* ResolveLiveTypeByHandle(const PluginServiceSession::State& state,
                                    std::uint64_t owner,
                                    SDK::ComponentTypeHandle handle) noexcept {
    if (handle == SDK::kInvalidComponentTypeHandle || handle >= state.TypesByHandle.size()) return nullptr;
    NativeType* type = state.TypesByHandle[handle].get();
    if (!type || !type->Active || !OwnsTypeFast(state, owner, *type)) return nullptr;
    return type;
}
bool HasDependencyCycleWith(const PluginServiceSession::State& state,
                            const std::string& newPlugin,
                            const std::vector<std::string>& newDeps) {
    if (newPlugin.empty() || newDeps.empty()) return false;
    std::unordered_map<std::string, std::vector<std::string>> adj;
    for (const auto& [id, type] : state.Types) {
        (void)id;
        if (!type || !type->Active || type->PluginId.empty()) continue;
        auto& edges = adj[type->PluginId];
        if (edges.empty()) {
            edges = Registry::DependenciesFor(state.Registrations, type->Owner);
        }
    }
    adj[newPlugin] = newDeps;
    std::vector<std::string> stack = newDeps;
    std::unordered_set<std::string> visited;
    while (!stack.empty()) {
        std::string cur = std::move(stack.back());
        stack.pop_back();
        if (cur == newPlugin) return true;
        if (!visited.insert(cur).second) continue;
        const auto it = adj.find(cur);
        if (it == adj.end()) continue;
        for (const auto& next : it->second) {
            if (next == newPlugin) return true;
            if (!visited.contains(next)) stack.push_back(next);
        }
    }
    return false;
}
bool RegisterType(PluginServiceSession::State& state, std::uint64_t owner, const SDK::ComponentType* hooks,
                  SDK::ComponentTypeHandle* outHandle = nullptr) {
    if (outHandle) *outHandle = SDK::kInvalidComponentTypeHandle;
    if (!hooks ||
        (hooks->StructSize != SDK::kComponentTypeV1Size &&
         hooks->StructSize != SDK::kComponentTypeV1BatchSize &&
         hooks->StructSize != SDK::kComponentTypeV2Size) ||
        !hooks->TypeId || !hooks->Schema || (hooks->User && !hooks->DestroyUser) ||
        !hooks->Create || !hooks->Destroy || state.CallbackDepth) return false;
    const bool hasSchema = (hooks->StructSize >= SDK::kComponentTypeV2Size && hooks->PropertySchema != nullptr);
    if (hasSchema && !SDK::ValidateComponentSchemaLayout(hooks->PropertySchema)) {
        KITE_ERROR("[PluginServices] Rejecting component '{}' due to invalid POD PropertySchema layout", hooks->TypeId);
        return false;
    }
    if (!hasSchema && (!hooks->Serialize || !hooks->Clone)) return false;
    const std::string id = hooks->TypeId;
    const auto plugin = Registry::PluginIdFor(state.Registrations, owner);
    if (plugin.empty() || !id.starts_with(plugin + "/") || id.size() <= plugin.size() + 1 || state.Types.contains(id)) return false;
    const auto deps = Registry::DependenciesFor(state.Registrations, owner);
    if (HasDependencyCycleWith(state, plugin, deps)) {
        KITE_ERROR("[PluginServices] Rejecting component '{}' because plugin '{}' introduces a dependency cycle", id, plugin);
        return false;
    }
    const auto context = state.EnsureOwner(owner); if (!context) return false;
    auto type = std::make_shared<NativeType>(); type->Code = context->Code; type->Id = id; type->PluginId = plugin;
    type->PluginGroupId = context->PluginGroupId;
    type->Hooks = {};
    std::memcpy(&type->Hooks, hooks, hooks->StructSize);
    type->Hooks.TypeId = type->Id.c_str(); type->Owner = owner;
    type->ExecutionOrder = type->Hooks.ExecutionOrder;
    const SDK::ComponentTypeHandle handle = static_cast<SDK::ComponentTypeHandle>(state.TypesByHandle.size());
    type->Handle = handle;
    struct Token { std::weak_ptr<PluginServiceSession::State> State; std::shared_ptr<NativeType> Type; };
    auto token = std::make_unique<Token>(Token{state.weak_from_this(), type});
    state.Types.emplace(id, type);
    state.TypesByHandle.push_back(type);
    bool registered = false;
    try { registered = Registry::RegisterFor(state.Registrations, owner, ("kite.native.type/" + id).c_str(), token.get(), [](void* value) {
        std::unique_ptr<Token> token(static_cast<Token*>(value)); token->Type->Active = false;
        UnregisterSchemaForNativeType(*token->Type);
        if (auto state = token->State.lock()) {
            const auto found = state->Types.find(token->Type->Id);
            if (found != state->Types.end() && found->second == token->Type) state->Types.erase(found);
            const auto h = token->Type->Handle;
            if (h != SDK::kInvalidComponentTypeHandle && h < state->TypesByHandle.size() &&
                state->TypesByHandle[h] == token->Type) {
                state->TypesByHandle[h].reset();
            }
        }
    }); } catch (...) { state.Types.erase(id); state.TypesByHandle.pop_back(); throw; }
    if (!registered) { state.Types.erase(id); state.TypesByHandle.pop_back(); return false; }
    if (hasSchema && !RegisterSchemaForNativeType(state, type)) {
        type->Active = false;
        state.Types.erase(id);
        state.TypesByHandle.pop_back();
        return false;
    }
    type->OwnsUser = true; token.release();
    if (outHandle) *outHandle = handle;
    return true;
}

bool SubmitDebugLinesImpl(void* user,
                          std::uint64_t owner,
                          std::uint64_t sceneId,
                          const char* channel,
                          const SDK::DebugLineDesc* lines,
                          std::uint32_t count) {
    return Checked([&] {
        auto* state = Access(user, owner);
        if (!state || sceneId == 0u) return false;
        PluginScene* pool = nullptr;
        if (state->ActiveBatch.Scene && state->ActiveBatch.Scene->Scene.GetInstanceId() == sceneId) {
            pool = state->ActiveBatch.Scene;
        } else {
            pool = FindPluginScene(*state, sceneId);
        }
        if (!pool) return false;
        if (count == 0u) return true;
        if (!lines) return false;
        auto& bucket = pool->DebugBuckets[owner];
        if (!bucket.CodeLease) {
            bucket.CodeLease = Registry::LeaseFor(state->Registrations, owner);
            if (!bucket.CodeLease) return false;
        }
        constexpr std::size_t kMaxOwnerDebugLines = 65536u;
        if (bucket.Lines.size() >= kMaxOwnerDebugLines) return false;
        const std::uint16_t channelIndex = pool->InternDebugChannel(bucket, channel);
        const std::size_t avail = kMaxOwnerDebugLines - bucket.Lines.size();
        const std::size_t toAppend = std::min<std::size_t>(avail, count);
        for (std::size_t i = 0; i < toAppend; ++i) {
            const SDK::DebugLineDesc& src = lines[i];
            for (std::size_t k = 0; k < 3; ++k) {
                if (!std::isfinite(src.From[k]) || !std::isfinite(src.To[k])) return false;
            }
            for (std::size_t k = 0; k < 4; ++k) {
                if (!std::isfinite(src.Color[k])) return false;
            }
        }
        for (std::size_t i = 0; i < toAppend; ++i) {
            const SDK::DebugLineDesc& src = lines[i];
            StoredDebugLine dst{};
            for (std::size_t k = 0; k < 3; ++k) {
                dst.From[k] = src.From[k];
                dst.To[k] = src.To[k];
            }
            for (std::size_t k = 0; k < 4; ++k) {
                dst.Color[k] = std::clamp(src.Color[k], 0.0f, 1.0f);
            }
            dst.ChannelIndex = channelIndex;
            dst.DepthTest = src.DepthTest != 0u;
            bucket.Lines.push_back(dst);
        }
        return true;
    });
}
}

PluginServiceSession::PluginServiceSession(Registry& registry) : m_State(std::make_shared<State>()) { m_State->Registrations = registry.GetState(); }
PluginServiceSession::~PluginServiceSession() { Stop(); }
bool PluginServiceSession::Bind(std::string& error) {
    error.clear();
    if (m_State->Alive || m_State->Thread != std::this_thread::get_id()) { error = "Native services require one owner-thread session"; return false; }
    SDK::RuntimeServices api{};
    api.StructSize = sizeof(api); api.Version = SDK::Version; api.SdkFingerprint = KITE_PLUGIN_SDK_FINGERPRINT; api.User = m_State.get();
    api.Address = [](void* user, std::uint64_t owner, SDK::ServiceAddress service, std::uint64_t sceneId) -> const void* {
        auto* state = Access(user, owner); if (!state) return nullptr;
        auto* scene = SceneData::FindInstance(sceneId);
        switch (service) {
        case SDK::ServiceAddress::Project: return Project::GetActive().get();
        case SDK::ServiceAddress::Jobs: return JobSystem::GetScheduler();
        case SDK::ServiceAddress::Physics: return scene && scene->GetRuntimeScene() ? scene->GetRuntimeScene()->GetPhysicsScene() : nullptr;
        case SDK::ServiceAddress::Renderer: return scene ? FastPluginScene(scene) : nullptr;
        case SDK::ServiceAddress::Components: return scene ? &scene->GetRegistry() : nullptr;
        } return nullptr;
    };
    api.RegisterComponent = [](void* user, std::uint64_t owner, const SDK::ComponentType* type) -> bool {
        return Checked([&] { auto* state = Access(user, owner); return state && RegisterType(*state, owner, type); });
    };
    api.GetTransform = [](void* user, std::uint64_t owner, SDK::EntityRef ref, SDK::Transform* output) -> bool {
        return Checked([&] { if (!Access(user, owner) || !output) return false; auto entity = Find(ref); if (!entity || !entity.HasComponent<TransformComponent>()) return false;
            const auto& value = entity.GetComponent<TransformComponent>();
            *output = {{value.Translation.x, value.Translation.y, value.Translation.z}, {value.Rotation.w, value.Rotation.x, value.Rotation.y, value.Rotation.z}, {value.Scale.x, value.Scale.y, value.Scale.z}}; return true; });
    };
    api.SetTransform = [](void* user, std::uint64_t owner, SDK::EntityRef ref, const SDK::Transform* input) -> bool {
        return Checked([&] { if (!Access(user, owner) || !input) return false; auto entity = Find(ref); if (!entity || !entity.HasComponent<TransformComponent>()) return false;
            for (float v : input->Position) if (!std::isfinite(v)) return false;
            for (float v : input->Rotation) if (!std::isfinite(v)) return false;
            for (float v : input->Scale) if (!std::isfinite(v)) return false;
            return entity.GetSceneData()->SetLocalTransform(entity,
                {input->Position[0], input->Position[1], input->Position[2]},
                {input->Rotation[0], input->Rotation[1], input->Rotation[2], input->Rotation[3]},
                {input->Scale[0], input->Scale[1], input->Scale[2]}); });
    };
    api.GetLinearVelocity = [](void* user, std::uint64_t owner, SDK::EntityRef ref, float* output) -> bool {
        return Checked([&] { if (!Access(user, owner) || !output) return false; auto entity = Find(ref);
            auto* scene = entity.GetScene(); auto* physics = scene ? scene->GetPhysicsScene() : nullptr;
            if (!physics || !entity.HasComponent<RigidBody3D>()) return false;
            const auto body = entity.GetComponent<RigidBody3D>().RuntimeBodyID; if (!physics->IsBodyValid(body)) return false;
            const auto velocity = physics->GetLinearVelocity(body); output[0] = velocity.x; output[1] = velocity.y; output[2] = velocity.z; return true; });
    };
    api.SetLinearVelocity = [](void* user, std::uint64_t owner, SDK::EntityRef ref, const float* input) -> bool {
        return Checked([&] { if (!Access(user, owner) || !input || !std::isfinite(input[0]) || !std::isfinite(input[1]) || !std::isfinite(input[2])) return false; auto entity = Find(ref);
            auto* scene = entity.GetScene(); auto* physics = scene ? scene->GetPhysicsScene() : nullptr;
            if (!physics || !entity.HasComponent<RigidBody3D>()) return false;
            const auto body = entity.GetComponent<RigidBody3D>().RuntimeBodyID; if (!physics->IsBodyValid(body)) return false;
            physics->SetLinearVelocity(body, {input[0], input[1], input[2]}); return true; });
    };
    api.SetComponent = [](void* user, std::uint64_t owner, SDK::EntityRef ref, const char* id, const char* payload, std::uint32_t bytes) -> bool {
        return Checked([&] { auto* state = Access(user, owner); if (!state || !id || (!payload && bytes)) return false; auto entity = Find(ref); auto pool = Pool(entity);
            const auto type = state->Types.find(id);
            return pool && type != state->Types.end() && OwnsType(*state, owner, type->second->Owner) &&
                pool->Set(type->second->Owner, entity, id, bytes ? std::string(payload, bytes) : std::string{}); });
    };
    api.GetComponent = [](void* user, std::uint64_t owner, SDK::EntityRef ref, const char* id) -> void* {
        try { auto* state = Access(user, owner); if (!state || !id) return nullptr; auto entity = Find(ref); auto pool = Pool(entity); const auto [bucket, slot] = pool ? pool->FindData(entity, id) : std::pair<TypeBucket*, std::uint32_t>{nullptr, 0u};
            return bucket && OwnsType(*state, owner, bucket->Type->Owner) && bucket->Type->Active ? bucket->Instances[slot] : nullptr; } catch (...) { return nullptr; }
    };
    api.RemoveComponent = [](void* user, std::uint64_t owner, SDK::EntityRef ref, const char* id) -> bool {
        return Checked([&] { auto* state = Access(user, owner); if (!state || !id) return false; auto entity = Find(ref); auto pool = Pool(entity);
            const auto [bucket, slot] = pool ? pool->FindData(entity, id) : std::pair<TypeBucket*, std::uint32_t>{nullptr, 0u};
            (void)slot;
            return bucket && OwnsType(*state, owner, bucket->Type->Owner) && pool->Remove(bucket->Type->Owner, entity, id); });
    };
    api.SubmitJob = [](void* user, std::uint64_t owner, std::uint64_t scene, void (*work)(void*), void (*complete)(void*), void* data, void (*destroy)(void*)) -> bool {
        return Checked([&] { auto* state = Access(user, owner); if (!state || !work || !destroy || !SceneData::FindInstance(scene) || !JobSystem::IsInitialized()) return false;
            if (!state->AcceptJobs) return false;
            auto context = state->EnsureOwner(owner); if (!context) return false;
            auto job = std::make_unique<PluginJob>(); job->Code = context->Code; job->Owner = owner; job->Scene = scene; job->Data = data; job->Complete = complete;
            auto* pending = job.get();
            const auto id = state->NextJob++; state->Jobs.emplace(id, std::move(job));
            try { pending->Handle = JobSystem::Dispatch([pending, work] { pending->Succeeded = Checked([&] { work(pending->Data); return true; }); }); }
            catch (...) { state->Jobs.erase(id); throw; }
            if (!pending->Handle.IsValid()) { state->Jobs.erase(id); return false; }
            pending->Destroy = destroy; return true; });
    };
    api.DebugLine = [](void* user, std::uint64_t owner, std::uint64_t sceneId, const float* from, const float* to, const float* color) -> bool {
        if (!from || !to || !color) return false;
        SDK::DebugLineDesc desc{};
        std::memcpy(desc.From, from, sizeof(desc.From));
        std::memcpy(desc.To, to, sizeof(desc.To));
        std::memcpy(desc.Color, color, sizeof(desc.Color));
        desc.DepthTest = 1u;
        return SubmitDebugLinesImpl(user, owner, sceneId, "", &desc, 1u);
    };
    api.Log = [](void* user, std::uint64_t owner, const char* text) { Checked([&] { if (Access(user, owner) && text) KITE_INFO("[Plugin {0}] {1}", owner, text); return true; }); };
    api.BatchGetTransforms = [](void* user, std::uint64_t owner, const SDK::EntityRef* entities, SDK::Transform* outTransforms, std::uint32_t count) -> std::uint32_t {
        std::uint32_t readCount = 0u;
        Checked([&] {
            auto* state = Access(user, owner);
            if (!state || (!entities && count) || (!outTransforms && count)) return false;
            if (state->ActiveBatch.Scene && state->ActiveBatch.Bucket &&
                state->ActiveBatch.Entities == entities && count <= state->ActiveBatch.Count) {
                const SceneData& scene = state->ActiveBatch.Scene->Scene;
                const entt::entity* handles = state->ActiveBatch.Bucket->Handles.data();
                const auto* pool = scene.GetRegistry().storage<TransformComponent>();
                for (std::uint32_t i = 0; i < count; ++i) {
                    const entt::entity handle = handles[i];
                    if (pool && pool->contains(handle)) {
                        const auto& value = pool->get(handle);
                        outTransforms[i] = {
                            {value.Translation.x, value.Translation.y, value.Translation.z},
                            {value.Rotation.w, value.Rotation.x, value.Rotation.y, value.Rotation.z},
                            {value.Scale.x, value.Scale.y, value.Scale.z}
                        };
                        ++readCount;
                    } else {
                        outTransforms[i] = {{0.f, 0.f, 0.f}, {1.f, 0.f, 0.f, 0.f}, {1.f, 1.f, 1.f}};
                    }
                }
                return true;
            }
            std::uint64_t cachedSceneId = 0u;
            const SceneData* cachedScene = nullptr;
            decltype(cachedScene->GetRegistry().storage<TransformComponent>()) cachedPool = nullptr;
            for (std::uint32_t i = 0; i < count; ++i) {
                outTransforms[i] = {{0.f, 0.f, 0.f}, {1.f, 0.f, 0.f, 0.f}, {1.f, 1.f, 1.f}};
                const SDK::EntityRef& ref = entities[i];
                if (ref.Scene == 0u || ref.Entity == 0u) continue;
                if (ref.Scene != cachedSceneId) {
                    cachedSceneId = ref.Scene;
                    cachedScene = SceneData::FindInstance(ref.Scene);
                    cachedPool = cachedScene ? cachedScene->GetRegistry().storage<TransformComponent>() : nullptr;
                }
                if (!cachedScene || !cachedPool) continue;
                const entt::entity handle = cachedScene->FindEntityHandleByUUID(UUID(ref.Entity));
                if (handle == entt::null || !cachedPool->contains(handle)) continue;
                const auto& value = cachedPool->get(handle);
                outTransforms[i] = {
                    {value.Translation.x, value.Translation.y, value.Translation.z},
                    {value.Rotation.w, value.Rotation.x, value.Rotation.y, value.Rotation.z},
                    {value.Scale.x, value.Scale.y, value.Scale.z}
                };
                ++readCount;
            }
            return true;
        });
        return readCount;
    };
    api.BatchSetTransforms = [](void* user, std::uint64_t owner, const SDK::EntityRef* entities, const SDK::Transform* transforms, std::uint32_t count) -> std::uint32_t {
        std::uint32_t writtenCount = 0u;
        Checked([&] {
            auto* state = Access(user, owner);
            if (!state || (!entities && count) || (!transforms && count)) return false;
            if (state->ActiveBatch.Scene && state->ActiveBatch.Bucket &&
                state->ActiveBatch.Entities == entities && count <= state->ActiveBatch.Count) {
                SceneData& scene = state->ActiveBatch.Scene->Scene;
                if (!scene.IsOwnerThread()) return false;
                auto& pool = scene.GetRegistry().storage<TransformComponent>();
                const entt::entity* handles = state->ActiveBatch.Bucket->Handles.data();
                bool anyModified = false;
                for (std::uint32_t i = 0; i < count; ++i) {
                    const SDK::Transform& input = transforms[i];
                    if (!std::isfinite(input.Position[0]) || !std::isfinite(input.Position[1]) || !std::isfinite(input.Position[2]) ||
                        !std::isfinite(input.Rotation[0]) || !std::isfinite(input.Rotation[1]) || !std::isfinite(input.Rotation[2]) || !std::isfinite(input.Rotation[3]) ||
                        !std::isfinite(input.Scale[0]) || !std::isfinite(input.Scale[1]) || !std::isfinite(input.Scale[2])) {
                        continue;
                    }
                    const entt::entity handle = handles[i];
                    if (!pool.contains(handle)) continue;
                    auto& tr = pool.get(handle);
                    const glm::vec3 pos{input.Position[0], input.Position[1], input.Position[2]};
                    const glm::quat rot{input.Rotation[0], input.Rotation[1], input.Rotation[2], input.Rotation[3]};
                    const glm::vec3 scl{input.Scale[0], input.Scale[1], input.Scale[2]};
                    if (tr.Translation != pos || tr.Rotation != rot || tr.Scale != scl) {
                        tr.Translation = pos;
                        tr.Rotation = rot;
                        tr.Scale = scl;
                        anyModified = true;
                    }
                    ++writtenCount;
                }
                if (anyModified) {
                    scene.MarkTransformsDirtyBatch(handles, count);
                }
                return true;
            }
            std::uint64_t cachedSceneId = 0u;
            SceneData* cachedScene = nullptr;
            for (std::uint32_t i = 0; i < count; ++i) {
                const SDK::EntityRef& ref = entities[i];
                const SDK::Transform& input = transforms[i];
                if (ref.Scene == 0u || ref.Entity == 0u) continue;
                bool finite = true;
                for (float v : input.Position) if (!std::isfinite(v)) { finite = false; break; }
                if (finite) for (float v : input.Rotation) if (!std::isfinite(v)) { finite = false; break; }
                if (finite) for (float v : input.Scale) if (!std::isfinite(v)) { finite = false; break; }
                if (!finite) continue;
                if (ref.Scene != cachedSceneId) {
                    cachedSceneId = ref.Scene;
                    cachedScene = SceneData::FindInstance(ref.Scene);
                }
                if (!cachedScene) continue;
                Entity entity = cachedScene->GetEntityByUUID(UUID(ref.Entity));
                if (!entity || !entity.HasComponent<TransformComponent>()) continue;
                if (cachedScene->SetLocalTransform(entity,
                        {input.Position[0], input.Position[1], input.Position[2]},
                        {input.Rotation[0], input.Rotation[1], input.Rotation[2], input.Rotation[3]},
                        {input.Scale[0], input.Scale[1], input.Scale[2]})) {
                    ++writtenCount;
                }
            }
            return true;
        });
        return writtenCount;
    };
    api.BatchGetLinearVelocities = [](void* user, std::uint64_t owner, const SDK::EntityRef* entities, float* outVelocities3, std::uint32_t count) -> std::uint32_t {
        std::uint32_t readCount = 0u;
        Checked([&] {
            auto* state = Access(user, owner);
            if (!state || (!entities && count) || (!outVelocities3 && count)) return false;
            if (state->ActiveBatch.Scene && state->ActiveBatch.Bucket &&
                state->ActiveBatch.Entities == entities && count <= state->ActiveBatch.Count) {
                const SceneData& scene = state->ActiveBatch.Scene->Scene;
                const Scene* runtimeScene = scene.GetRuntimeScene();
                PhysicsScene* physics = runtimeScene ? const_cast<Scene*>(runtimeScene)->GetPhysicsScene() : nullptr;
                const auto* rbPool = physics ? scene.GetRegistry().storage<RigidBody3D>() : nullptr;
                const entt::entity* handles = state->ActiveBatch.Bucket->Handles.data();
                for (std::uint32_t i = 0; i < count; ++i) {
                    float* dst = outVelocities3 + static_cast<std::size_t>(i) * 3u;
                    dst[0] = 0.0f; dst[1] = 0.0f; dst[2] = 0.0f;
                    const entt::entity handle = handles[i];
                    if (!rbPool || !rbPool->contains(handle)) continue;
                    const auto body = rbPool->get(handle).RuntimeBodyID;
                    if (!physics->IsBodyValid(body)) continue;
                    const glm::vec3 vel = physics->GetLinearVelocity(body);
                    dst[0] = vel.x; dst[1] = vel.y; dst[2] = vel.z;
                    ++readCount;
                }
                return true;
            }
            std::uint64_t cachedSceneId = 0u;
            const SceneData* cachedScene = nullptr;
            PhysicsScene* cachedPhysics = nullptr;
            decltype(cachedScene->GetRegistry().storage<RigidBody3D>()) cachedRbPool = nullptr;
            for (std::uint32_t i = 0; i < count; ++i) {
                float* dst = outVelocities3 + static_cast<std::size_t>(i) * 3u;
                dst[0] = 0.0f; dst[1] = 0.0f; dst[2] = 0.0f;
                const SDK::EntityRef& ref = entities[i];
                if (ref.Scene == 0u || ref.Entity == 0u) continue;
                if (ref.Scene != cachedSceneId) {
                    cachedSceneId = ref.Scene;
                    cachedScene = SceneData::FindInstance(ref.Scene);
                    const Scene* runtimeScene = cachedScene ? cachedScene->GetRuntimeScene() : nullptr;
                    cachedPhysics = runtimeScene ? const_cast<Scene*>(runtimeScene)->GetPhysicsScene() : nullptr;
                    cachedRbPool = (cachedScene && cachedPhysics) ? cachedScene->GetRegistry().storage<RigidBody3D>() : nullptr;
                }
                if (!cachedScene || !cachedPhysics || !cachedRbPool) continue;
                const entt::entity handle = cachedScene->FindEntityHandleByUUID(UUID(ref.Entity));
                if (handle == entt::null || !cachedRbPool->contains(handle)) continue;
                const auto body = cachedRbPool->get(handle).RuntimeBodyID;
                if (!cachedPhysics->IsBodyValid(body)) continue;
                const glm::vec3 vel = cachedPhysics->GetLinearVelocity(body);
                dst[0] = vel.x; dst[1] = vel.y; dst[2] = vel.z;
                ++readCount;
            }
            return true;
        });
        return readCount;
    };
    api.SubmitDebugLines = SubmitDebugLinesImpl;
    api.SubmitParallelFor = [](void* user, std::uint64_t owner, std::uint64_t sceneId,
                               std::uint32_t itemCount, std::uint32_t minRange,
                               void (*rangeWork)(std::uint32_t, std::uint32_t, std::uint32_t, void*),
                               void* userData) -> bool {
        return Checked([&] {
            auto* state = Access(user, owner);
            if (!state || !rangeWork || !SceneData::FindInstance(sceneId) || !JobSystem::IsInitialized()) return false;
            if (state->Thread != std::this_thread::get_id() || JobSystem::GetActiveTaskDepth() != 0) return false;
            if (!state->AcceptJobs) return false;
            auto context = state->EnsureOwner(owner);
            if (!context || !context->Code) return false;
            auto codePin = context->Code;
            const std::uint32_t grain = (minRange > 0u) ? minRange : 1u;
            struct ParallelForThunkCtx {
                void (*Work)(std::uint32_t, std::uint32_t, std::uint32_t, void*) = nullptr;
                void* UserData = nullptr;
            } thunk{ rangeWork, userData };
            JobSystem::ParallelForRangeCallback(
                itemCount,
                grain,
                [](u32 start, u32 end, u32 threadIndex, void* ctxPtr) {
                    const auto* c = static_cast<const ParallelForThunkCtx*>(ctxPtr);
                    Checked([&] {
                        c->Work(start, end, threadIndex, c->UserData);
                        return true;
                    });
                },
                &thunk);
            return true;
        });
    };
    api.RegisterComponentEx = [](void* user, std::uint64_t owner, const SDK::ComponentType* type,
                                 SDK::ComponentTypeHandle* outHandle) -> bool {
        return Checked([&] {
            auto* state = Access(user, owner);
            return state && RegisterType(*state, owner, type, outHandle);
        });
    };
    api.ResolveComponentType = [](void* user, std::uint64_t owner, const char* typeId,
                                  SDK::ComponentTypeHandle* outHandle) -> bool {
        if (outHandle) *outHandle = SDK::kInvalidComponentTypeHandle;
        return Checked([&] {
            auto* state = Access(user, owner);
            if (!state || !typeId || typeId[0] == '\0' || !outHandle) return false;
            const auto it = state->Types.find(typeId);
            if (it == state->Types.end() || !it->second || !it->second->Active) return false;
            if (!OwnsType(*state, owner, it->second->Owner)) return false;
            state->EnsureOwner(owner);
            *outHandle = it->second->Handle;
            return *outHandle != SDK::kInvalidComponentTypeHandle;
        });
    };
    api.GetComponentByHandle = [](void* user, std::uint64_t owner, SDK::EntityRef ref,
                                  SDK::ComponentTypeHandle handle) noexcept -> void* {
        auto* state = static_cast<PluginServiceSession::State*>(user);
        if (!state || !state->Alive.load(std::memory_order_relaxed) ||
            state->Thread != std::this_thread::get_id() || JobSystem::GetActiveTaskDepth() != 0) {
            return nullptr;
        }
        if (handle == SDK::kInvalidComponentTypeHandle || handle >= state->TypesByHandle.size()) return nullptr;
        NativeType* type = state->TypesByHandle[handle].get();
        if (!type || !type->Active) return nullptr;
        if (owner != type->Owner && (!state->Access(owner) || !OwnsTypeFast(*state, owner, *type))) return nullptr;
        PluginScene* pool = nullptr;
        if (state->CachedPluginScene && state->CachedSceneId == ref.Scene) {
            pool = state->CachedPluginScene;
        } else if (state->ActiveBatch.Scene && state->ActiveBatch.Scene->Scene.GetInstanceId() == ref.Scene) {
            pool = state->ActiveBatch.Scene;
        } else {
            pool = FindPluginScene(*state, ref.Scene);
            if (pool) {
                state->CachedSceneId = ref.Scene;
                state->CachedPluginScene = pool;
            }
        }
        if (!pool) return nullptr;
        TypeBucket* bucket = pool->GetBucketByHandle(handle);
        return bucket ? bucket->FindByUuid(ref.Entity) : nullptr;
    };
    api.HasComponentByHandle = [](void* user, std::uint64_t owner, SDK::EntityRef ref,
                                  SDK::ComponentTypeHandle handle) -> bool {
        return KiteRuntimeHost_GetV1()->GetComponentByHandle(user, owner, ref, handle) != nullptr;
    };
    api.RemoveComponentByHandle = [](void* user, std::uint64_t owner, SDK::EntityRef ref,
                                     SDK::ComponentTypeHandle handle) -> bool {
        return Checked([&] {
            auto* state = Access(user, owner);
            if (!state) return false;
            NativeType* type = ResolveLiveTypeByHandle(*state, owner, handle);
            if (!type) return false;
            PluginScene* pool = FindPluginScene(*state, ref.Scene);
            if (!pool) return false;
            Entity entity = pool->Scene.GetEntityByUUID(UUID(ref.Entity));
            return entity && pool->Remove(type->Owner, entity, type->Id);
        });
    };
    api.GetComponentBucketView = [](void* user, std::uint64_t owner, std::uint64_t sceneId,
                                    SDK::ComponentTypeHandle handle, SDK::ComponentBucketViewPOD* outView) -> bool {
        if (!outView) return false;
        *outView = {};
        auto* state = Access(user, owner);
        if (!state) return false;
        NativeType* type = ResolveLiveTypeByHandle(*state, owner, handle);
        if (!type || !type->Code) return false;
        PluginScene* pool = (state->ActiveBatch.Scene && state->ActiveBatch.Scene->Scene.GetInstanceId() == sceneId)
            ? state->ActiveBatch.Scene
            : FindPluginScene(*state, sceneId);
        if (!pool) return false;
        TypeBucket* bucket = pool->GetBucketByHandle(handle);
        if (!bucket) return true;
        outView->Instances = bucket->Instances.data();
        outView->Entities = bucket->Entities.data();
        outView->ActiveCount = static_cast<std::uint32_t>(bucket->ActiveCount);
        outView->TotalCount = static_cast<std::uint32_t>(bucket->Instances.size());
        return true;
    };
    m_State->SimScaleService = {};
    m_State->SimScaleService.StructSize = sizeof(SDK::SimulationScaleService);
    m_State->SimScaleService.Version = SDK::Version;
    m_State->SimScaleService.SdkFingerprint = KITE_PLUGIN_SDK_FINGERPRINT;
    m_State->SimScaleService.User = m_State.get();
    m_State->SimScaleService.QueryEntity = [](void* user, std::uint64_t owner, SDK::EntityRef ref, SDK::SimulationScaleQueryResult* out) -> SDK::SimulationScaleStatus {
        if (!out) return SDK::SimulationScaleStatus::InvalidArgument;
        if ((out->Version != 0 && out->Version != SDK::Version) ||
            (out->StructSize != 0 && out->StructSize < sizeof(SDK::SimulationScaleQueryResult))) {
            out->Status = SDK::SimulationScaleStatus::UnsupportedVersion;
            return SDK::SimulationScaleStatus::UnsupportedVersion;
        }
        *out = {};
        out->StructSize = sizeof(*out);
        out->Version = SDK::Version;
        auto* state = static_cast<PluginServiceSession::State*>(user);
        if (!state) {
            out->Status = SDK::SimulationScaleStatus::InactiveScope;
            return SDK::SimulationScaleStatus::InactiveScope;
        }
        if (state->Thread != std::this_thread::get_id() || JobSystem::GetActiveTaskDepth() != 0) {
            out->Status = SDK::SimulationScaleStatus::WrongThread;
            return SDK::SimulationScaleStatus::WrongThread;
        }
        if (!state->Alive || !Registry::OwnerIsActive(state->Registrations, owner)) {
            out->Status = SDK::SimulationScaleStatus::InactiveScope;
            return SDK::SimulationScaleStatus::InactiveScope;
        }
        SceneData* sceneData = SceneData::FindInstance(ref.Scene);
        Scene* runtimeScene = sceneData ? sceneData->GetRuntimeScene() : nullptr;
        if (!sceneData || !runtimeScene) {
            out->Status = SDK::SimulationScaleStatus::SceneMismatchOrReloaded;
            return SDK::SimulationScaleStatus::SceneMismatchOrReloaded;
        }
        Entity entity = ref.Entity ? sceneData->GetEntityByUUID(UUID(ref.Entity)) : Entity{};
        if (!entity) {
            out->Status = SDK::SimulationScaleStatus::StaleEntity;
            return SDK::SimulationScaleStatus::StaleEntity;
        }
        const SimulationDecision decision = runtimeScene->GetSimulationDecision(entity);
        auto mapTier = [](SimulationTier tier) -> SDK::SimulationTier {
            switch (tier) {
            case SimulationTier::Full: return SDK::SimulationTier::Full;
            case SimulationTier::Near: return SDK::SimulationTier::Near;
            case SimulationTier::Far: return SDK::SimulationTier::Far;
            case SimulationTier::Dormant: return SDK::SimulationTier::Dormant;
            }
            return SDK::SimulationTier::Full;
        };
        auto mapReason = [](SimulationTierReason reason) -> SDK::SimulationTierReason {
            switch (reason) {
            case SimulationTierReason::NoPolicy: return SDK::SimulationTierReason::NoPolicy;
            case SimulationTierReason::OptedOut: return SDK::SimulationTierReason::OptedOut;
            case SimulationTierReason::AuthoredPin: return SDK::SimulationTierReason::AuthoredPin;
            case SimulationTierReason::ProtectedWork: return SDK::SimulationTierReason::ProtectedWork;
            case SimulationTierReason::NoObserver: return SDK::SimulationTierReason::NoObserver;
            case SimulationTierReason::AuthoredOverride: return SDK::SimulationTierReason::AuthoredOverride;
            case SimulationTierReason::Distance: return SDK::SimulationTierReason::Distance;
            case SimulationTierReason::Inactive: return SDK::SimulationTierReason::Inactive;
            case SimulationTierReason::ExplicitWake: return SDK::SimulationTierReason::ExplicitWake;
            }
            return SDK::SimulationTierReason::NoPolicy;
        };
        out->Tier = mapTier(decision.Tier);
        out->Reason = mapReason(decision.Reason);
        if (decision.Reason == SimulationTierReason::Inactive) {
            out->ActivityState = SDK::SimulationActivityState::Inactive;
        } else if (decision.Tier == SimulationTier::Dormant) {
            out->ActivityState = SDK::SimulationActivityState::Dormant;
        } else if (decision.IntervalTicks > 1) {
            out->ActivityState = SDK::SimulationActivityState::Throttled;
        } else {
            out->ActivityState = SDK::SimulationActivityState::Active;
        }
        out->IntervalTicks = decision.IntervalTicks;
        out->MaxDeferralTicks = decision.MaxDeferralTicks;
        out->Priority = decision.Priority;
        out->CommittedTick = runtimeScene->GetLastCommittedTickId();
        out->SinceTick = decision.SinceTick;
        out->Status = SDK::SimulationScaleStatus::Ok;
        return SDK::SimulationScaleStatus::Ok;
    };
    m_State->SimScaleService.GetPrimaryObserverPosition = [](void* user, std::uint64_t owner, std::uint64_t sceneId,
                                                             float* outPos3, std::uint8_t* outHasObserver) -> SDK::SimulationScaleStatus {
        if (!outPos3 || !outHasObserver) return SDK::SimulationScaleStatus::InvalidArgument;
        outPos3[0] = outPos3[1] = outPos3[2] = 0.0f;
        *outHasObserver = 0u;
        auto* state = static_cast<PluginServiceSession::State*>(user);
        if (!state || !state->Alive || !Registry::OwnerIsActive(state->Registrations, owner)) {
            return SDK::SimulationScaleStatus::InactiveScope;
        }
        if (state->Thread != std::this_thread::get_id() || JobSystem::GetActiveTaskDepth() != 0) {
            return SDK::SimulationScaleStatus::WrongThread;
        }
        SceneData* sceneData = SceneData::FindInstance(sceneId);
        Scene* runtimeScene = sceneData ? sceneData->GetRuntimeScene() : nullptr;
        if (!sceneData || !runtimeScene) {
            return SDK::SimulationScaleStatus::SceneMismatchOrReloaded;
        }
        if (const auto* sig = runtimeScene->GetSignificance()) {
            const auto& observers = sig->GetObserverPositions();
            if (!observers.empty()) {
                outPos3[0] = observers[0].x;
                outPos3[1] = observers[0].y;
                outPos3[2] = observers[0].z;
                *outHasObserver = 1u;
                return SDK::SimulationScaleStatus::Ok;
            }
        }
        Entity camEnt = runtimeScene->GetPrimaryCameraEntity();
        if (camEnt && camEnt.HasComponent<TransformComponent>()) {
            const glm::vec3 p = camEnt.GetComponent<TransformComponent>().Translation;
            outPos3[0] = p.x;
            outPos3[1] = p.y;
            outPos3[2] = p.z;
            *outHasObserver = 1u;
        }
        if (*outHasObserver == 0u) {
            const AnimationPresentationCameraHint& camHint = runtimeScene->GetAnimationPresentationCameraHint();
            if (camHint.Valid &&
                std::isfinite(camHint.Position.x) &&
                std::isfinite(camHint.Position.y) &&
                std::isfinite(camHint.Position.z)) {
                outPos3[0] = camHint.Position.x;
                outPos3[1] = camHint.Position.y;
                outPos3[2] = camHint.Position.z;
                *outHasObserver = 1u;
            }
        }
        return SDK::SimulationScaleStatus::Ok;
    };
    m_State->SimScaleService.SetStreamingResidencyBounds = [](void* user, std::uint64_t owner, std::uint64_t sceneId,
                                                                const float* center3, float activeRadius,
                                                                float dormantRadius) -> SDK::SimulationScaleStatus {
        if (!center3 || !std::isfinite(center3[0]) || !std::isfinite(center3[1]) || !std::isfinite(center3[2]) ||
            !std::isfinite(activeRadius) || !std::isfinite(dormantRadius) ||
            activeRadius <= 0.0f || dormantRadius < activeRadius) {
            return SDK::SimulationScaleStatus::InvalidArgument;
        }
        auto* state = static_cast<PluginServiceSession::State*>(user);
        if (!state || !state->Alive || !Registry::OwnerIsActive(state->Registrations, owner)) {
            return SDK::SimulationScaleStatus::InactiveScope;
        }
        if (state->Thread != std::this_thread::get_id() || JobSystem::GetActiveTaskDepth() != 0) {
            return SDK::SimulationScaleStatus::WrongThread;
        }
        SceneData* sceneData = SceneData::FindInstance(sceneId);
        Scene* runtimeScene = sceneData ? sceneData->GetRuntimeScene() : nullptr;
        if (!sceneData || !runtimeScene) {
            return SDK::SimulationScaleStatus::SceneMismatchOrReloaded;
        }
        auto* sig = runtimeScene->GetSignificance();
        if (!sig) {
            return SDK::SimulationScaleStatus::SceneMismatchOrReloaded;
        }
        SimulationScaleSettings s = sig->GetSettings();
        const float nearR = std::max(4.0f, activeRadius);
        const float fullR = std::max(s.EnterHysteresis + 1.0f, std::min(nearR * 0.35f, nearR - 1.0f));
        const float farR = std::max(nearR + 1.0f, dormantRadius);
        s.DistanceThresholds = { fullR, nearR, farR };
        runtimeScene->SetSimulationScaleSettings(s);
        return SDK::SimulationScaleStatus::Ok;
    };
    m_State->SimScaleService.ReportMemoryDomainGauge = [](void* user, std::uint64_t owner, const char* domainName,
                                                            std::uint64_t currentBytes) -> SDK::SimulationScaleStatus {
        if (!domainName || domainName[0] == '\0') {
            return SDK::SimulationScaleStatus::InvalidArgument;
        }
        auto* state = static_cast<PluginServiceSession::State*>(user);
        if (!state || !state->Alive || !Registry::OwnerIsActive(state->Registrations, owner)) {
            return SDK::SimulationScaleStatus::InactiveScope;
        }
        if (state->Thread != std::this_thread::get_id() || JobSystem::GetActiveTaskDepth() != 0) {
            return SDK::SimulationScaleStatus::WrongThread;
        }
        auto& ownerMap = state->OwnerMemoryGauges[owner];
        auto& telemetry = MemoryTelemetryRegistry::Get();
        auto it = ownerMap.find(domainName);
        if (it == ownerMap.end()) {
            const std::uint32_t domainId = telemetry.RegisterCustomDomain(domainName, MemoryDomainKind::PhysicalBacking);
            it = ownerMap.emplace(std::string(domainName), domainId).first;
        }
        telemetry.SetGauge(it->second, currentBytes);
        return SDK::SimulationScaleStatus::Ok;
    };
    m_State->RegisterOwnerTeardownHook(&ClearOwnerMemoryGauges);
    InitPluginSchemaBridge(*m_State);
    InitPhysicsBaseService(*m_State);
    InitNavigationBaseService(*m_State);
    InitEnvironmentBaseService(*m_State);
    InitProceduralGeometryService(*m_State);
    InitAssetIOService(*m_State);
    InitPhysicsServiceExtensions(*m_State);
    InitNavigationServiceExtensions(*m_State);
    InitEnvironmentServiceExtensions(*m_State);
    InitPluginBusService(*m_State);
    InitWorldQueryService(*m_State);
    InitEditorViewportToolService(*m_State);
    InitEditorPanelService(*m_State);
    InitNetworkTransportService(*m_State);
    if (!KiteRuntimeHost_BindV1(&api)) { error = "Could not bind the canonical Runtime host"; return false; }
    m_State->Alive = true;
    if (!SceneExtensionRegistry::Register(ExtensionKeyString(), [state = m_State](SceneData& scene) {
        std::erase_if(state->Scenes, [](const auto& scene) { return scene.expired(); });
        auto extension = std::make_shared<PluginScene>(scene, state); state->Scenes.push_back(extension); return extension;
    })) {
        m_State->Alive = false;
        m_State->CachedSceneId = 0ull;
        m_State->CachedPluginScene = nullptr;
        KiteRuntimeHost_UnbindV1(m_State.get()); error = "Could not attach native services to existing scenes"; return false;
    }
    return true;
}
void PluginServiceSession::Attach(PluginRuntime::LoadRequest& request) const {
    request.ServiceUser = m_State.get(); request.ServiceLifetime = m_State;
    request.OwnerInitialized = [](void* user, std::uint64_t owner, bool succeeded) {
        auto* state = static_cast<State*>(user);
        const auto found = state->Owners.find(owner); if (found != state->Owners.end()) found->second->Initialized = succeeded;
    };
    request.GetService = [](void* user, std::uint64_t owner, std::uint32_t service, std::uint32_t size) -> const void* {
        auto* state = Access(user, owner); if (!state) return nullptr;
        if (service == SDK::RuntimeService && size <= sizeof(SDK::RuntimeServices)) return KiteRuntimeHost_GetV1();
        if (service == SDK::EditorService && state->EditorServices && size <= sizeof(SDK::EditorServices)) return state->EditorServices;
        if (service == SDK::SimulationScaleServiceId && size <= sizeof(SDK::SimulationScaleService)) return &state->SimScaleService;
        if (service == SDK::PhysicsServiceId && size <= sizeof(SDK::PhysicsService)) return &state->PhysicsApi;
        if (service == SDK::NavigationServiceId && size <= sizeof(SDK::NavigationService)) return &state->NavApi;
        if (service == SDK::EnvironmentServiceId && size <= sizeof(SDK::EnvironmentService)) return &state->EnvironmentApi;
        if (service == SDK::ProceduralGeometryServiceId && size <= sizeof(SDK::ProceduralGeometryService)) return &state->ProceduralApi;
        if (service == SDK::AssetIOServiceId && size <= sizeof(SDK::AssetIOService)) return &state->AssetIOApi;
        if (service == SDK::PluginBusServiceId && size <= sizeof(SDK::PluginBusService)) return &state->PluginBusApi;
        if (service == SDK::WorldQueryServiceId && size <= sizeof(SDK::WorldQueryService)) return &state->WorldQueryApi;
        if (service == SDK::EditorViewportToolServiceId && size <= sizeof(SDK::EditorViewportToolService)) return &state->ViewportToolApi;
        if (service == SDK::EditorPanelServiceId && size <= sizeof(SDK::EditorPanelService)) return &state->EditorPanelApi;
        if (service == SDK::NetworkTransportServiceId && size <= sizeof(SDK::NetworkTransportService)) return &state->NetworkTransportApi;
        return nullptr;
    };
}
void PluginServiceSession::Drain() { m_State->Drain(); }
void PluginServiceSession::Quiesce() {
    if (!m_State || m_State->Thread != std::this_thread::get_id()) return;
    m_State->AcceptJobs = false;
    for (auto& [id, owner] : m_State->Owners) owner->Completions.Invalidate();
    while (!m_State->Jobs.empty()) {
        auto job = std::move(m_State->Jobs.begin()->second);
        m_State->Jobs.erase(m_State->Jobs.begin());
        job->Handle.Cancel(); job->Handle.Wait();
    }
}
void PluginServiceSession::ResumeJobs() {
    if (!m_State || !m_State->Alive || m_State->Thread != std::this_thread::get_id() || m_State->AcceptJobs) return;
    for (auto& [id, owner] : m_State->Owners) owner->Completions.Reset();
    m_State->AcceptJobs = true;
}
void PluginServiceSession::RehydrateScenes() {
    if (!m_State->Alive || m_State->Thread != std::this_thread::get_id()) return;
    const auto scenes = m_State->Scenes;
    for (const auto& weak : scenes) {
        const auto scene = std::dynamic_pointer_cast<PluginScene>(weak.lock());
        if (!scene || !scene->Scene.CanMutate()) continue;
        std::vector<entt::entity> entities;
        for (auto entity : scene->Scene.GetRegistry().view<PassiveExtensionComponent>()) entities.push_back(entity);
        for (auto id : entities) {
            Entity entity{id, &scene->Scene}; if (!entity || !entity.HasComponent<PassiveExtensionComponent>()) continue;
            const auto sections = entity.GetComponent<PassiveExtensionComponent>().Sections;
            std::vector<UnknownComponentSection> retained;
            for (const auto& section : sections) if (!scene->Deserialize(entity, section.SectionName, section.Lines)) retained.push_back(section);
            if (retained.empty()) entity.RemoveComponent<PassiveExtensionComponent>();
            else entity.GetComponent<PassiveExtensionComponent>().Sections = std::move(retained);
        }
    }
}
void PluginServiceSession::Stop() {
    if (!m_State || !m_State->Alive || m_State->Thread != std::this_thread::get_id()) return;
    m_State->Alive = false;
    m_State->CachedSceneId = 0ull;
    m_State->CachedPluginScene = nullptr;
    m_State->EditorServices = nullptr; m_State->EditorLifetime.reset();
    m_State->SimScaleService = {};
    m_State->PhysicsApi = {};
    m_State->NavApi = {};
    m_State->EnvironmentApi = {};
    m_State->ProceduralApi = {};
    m_State->AssetIOApi = {};
    m_State->PluginBusApi = {};
    m_State->WorldQueryApi = {};
    m_State->ViewportToolApi = {};
    m_State->ViewportToolHost = {};
    m_State->ViewportToolHostLifetime.reset();
    m_State->EditorPanelApi = {};
    m_State->EditorPanelHost = {};
    m_State->EditorPanelHostLifetime.reset();
    m_State->EditorPanels.clear();
    m_State->EntityTemplates.clear();
    m_State->EntityTemplateCleanupOwners.clear();
    m_State->ActiveViewportModePanelId.clear();
    m_State->ViewportModeSuspendedForPlay = false;
    m_State->ActivePanelDrawingOwner = 0;
    m_State->SceneTransactionHistories.clear();
    m_State->SceneViewportOverlayLines.clear();
    ClearPluginBusHostBridge(*m_State);
    SceneExtensionRegistry::Unregister(ExtensionKeyString());
    while (!m_State->Owners.empty()) m_State->StopOwner(m_State->Owners.begin()->first);
    for (auto& [id, type] : m_State->Types) type->Active = false;
    KiteRuntimeHost_UnbindV1(m_State.get());
    PluginRuntime::NativePlugin::CollectRetiredModules();
}
const SDK::RuntimeServices& PluginServiceSession::Services() const { return *KiteRuntimeHost_GetV1(); }
void PluginServiceSession::SetEditorServices(const SDK::EditorServices* services, std::shared_ptr<void> lifetime) {
    if (m_State->Thread != std::this_thread::get_id()) return;
    m_State->EditorServices = services; m_State->EditorLifetime = std::move(lifetime);
}
void PluginServiceSession::PublishHostEvent(std::uint64_t sceneId,
                                            const char* topic,
                                            const void* payloadBytes,
                                            std::uint32_t byteSize) {
    if (!m_State || !m_State->Alive || m_State->Thread != std::this_thread::get_id() ||
        !topic || topic[0] == '\0') {
        return;
    }
    std::vector<PluginBusSubscriptionEntry> dispatchList;
    for (const auto& sub : m_State->PluginBusSubscriptions) {
        if (sub.Topic == topic) {
            dispatchList.push_back(sub);
        }
    }
    for (const auto& sub : dispatchList) {
        if (!m_State->Access(sub.Owner) || !sub.CodeLease || !sub.Callback) continue;
        Checked([&] {
            sub.Callback(sub.SubscriberUser, sceneId, topic, payloadBytes, byteSize);
            return true;
        });
    }
    ScenePluginContractBridge::DispatchPluginEvent(sceneId, topic, payloadBytes, byteSize);
}
}
