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
#include <queue>

namespace Kite::PluginServicesDetail {

PluginScene::PluginScene(SceneData& scene, std::shared_ptr<PluginServiceSession::State> state)
    : Scene(scene), State(std::move(state)) {}

PluginScene::~PluginScene() {
    if (State && State->CachedPluginScene == this) {
        State->CachedPluginScene = nullptr;
        State->CachedSceneId = 0ull;
    }
    CallbackScope callback(State->CallbackDepth);
    Buckets.clear();
    BucketsByHandle.clear();
    OrderedBuckets.clear();
    DebugBuckets.clear();
    ProceduralBuckets.clear();
    if (State) UpdateTerrainClipmapTelemetry(*State);
}

std::uint64_t PluginScene::AllocateUniquePluginResourceId() noexcept {
    static std::atomic<std::uint64_t> s_NextId{ 1ull };
    return s_NextId.fetch_add(1ull, std::memory_order_relaxed);
}

SDK::EntityRef PluginScene::Ref(Entity entity) const {
    return {Scene.GetInstanceId(), static_cast<std::uint64_t>(entity.GetUUID())};
}

void PluginScene::EnsureOrderedBuckets() const {
    if (!OrderDirty) return;
    OrderedBuckets.clear();
    std::vector<TypeBucket*> candidates;
    candidates.reserve(Buckets.size());
    std::unordered_map<std::string, std::vector<std::size_t>> pluginToBuckets;
    std::unordered_map<std::string, std::vector<std::string>> pluginDeps;
    for (const auto& [id, bucket] : Buckets) {
        (void)id;
        if (!bucket || !bucket->Type) continue;
        const std::size_t idx = candidates.size();
        candidates.push_back(bucket.get());
        const std::string& pluginId = bucket->Type->PluginId;
        pluginToBuckets[pluginId].push_back(idx);
        if (!pluginDeps.contains(pluginId) && !pluginId.empty()) {
            pluginDeps.emplace(pluginId, Registry::DependenciesFor(State->Registrations, bucket->Type->Owner));
        }
    }
    const std::size_t n = candidates.size();
    std::vector<std::size_t> indegree(n, 0u);
    std::vector<std::vector<std::size_t>> adj(n);
    for (std::size_t dstIdx = 0; dstIdx < n; ++dstIdx) {
        const std::string& dstPlugin = candidates[dstIdx]->Type->PluginId;
        const auto depIt = pluginDeps.find(dstPlugin);
        if (depIt == pluginDeps.end()) continue;
        std::unordered_set<std::string> seenDeps;
        for (const std::string& depPlugin : depIt->second) {
            if (depPlugin == dstPlugin || !seenDeps.insert(depPlugin).second) continue;
            const auto srcIt = pluginToBuckets.find(depPlugin);
            if (srcIt == pluginToBuckets.end()) continue;
            for (const std::size_t srcIdx : srcIt->second) {
                adj[srcIdx].push_back(dstIdx);
                ++indegree[dstIdx];
            }
        }
    }
    auto cmp = [&](std::size_t a, std::size_t b) {
        const NativeType* ta = candidates[a]->Type.get();
        const NativeType* tb = candidates[b]->Type.get();
        return std::tie(ta->ExecutionOrder, ta->PluginId, ta->Owner, ta->Id) >
               std::tie(tb->ExecutionOrder, tb->PluginId, tb->Owner, tb->Id);
    };
    std::priority_queue<std::size_t, std::vector<std::size_t>, decltype(cmp)> ready(cmp);
    for (std::size_t i = 0; i < n; ++i) {
        if (indegree[i] == 0u) ready.push(i);
    }
    OrderedBuckets.reserve(n);
    while (!ready.empty()) {
        const std::size_t u = ready.top();
        ready.pop();
        OrderedBuckets.push_back(candidates[u]);
        for (const std::size_t v : adj[u]) {
            if (--indegree[v] == 0u) ready.push(v);
        }
    }
    if (OrderedBuckets.size() != n) {
        KITE_ERROR("[PluginScene] Dependency cycle detected while ordering component buckets; rejecting cyclic dispatch");
        OrderedBuckets.clear();
        const_cast<PluginScene*>(this)->Faulted = true;
    }
    OrderDirty = false;
}

void PluginScene::SwapSlots(TypeBucket& bucket, std::uint32_t a, std::uint32_t b) {
    if (a == b) return;
    std::swap(bucket.Instances[a], bucket.Instances[b]);
    std::swap(bucket.Entities[a], bucket.Entities[b]);
    std::swap(bucket.Handles[a], bucket.Handles[b]);
    bucket.EntityToSlot[bucket.Handles[a]] = a;
    bucket.EntityToSlot[bucket.Handles[b]] = b;
}

std::uint32_t PluginScene::AddSlot(TypeBucket& bucket, Entity entity, const SDK::EntityRef& ref, void* data) {
    const auto handle = static_cast<entt::entity>(entity);
    const auto slot = static_cast<std::uint32_t>(bucket.Instances.size());
    bucket.Instances.push_back(data);
    bucket.Entities.push_back(ref);
    bucket.Handles.push_back(handle);
    bucket.EntityToSlot.emplace(handle, slot);
    bucket.InsertUuid(ref.Entity, data);
    auto& nc = Scene.GetRegistry().get_or_emplace<NativeComponents>(entity);
    if (std::find(nc.Buckets.begin(), nc.Buckets.end(), &bucket) == nc.Buckets.end()) {
        nc.Buckets.push_back(&bucket);
    }
    return slot;
}

void PluginScene::StartSlot(TypeBucket& bucket, std::uint32_t slot) {
    if (slot < bucket.ActiveCount || !bucket.Type->Active || !State->Access(bucket.Type->Owner)) return;
    const auto activeIndex = static_cast<std::uint32_t>(bucket.ActiveCount);
    SwapSlots(bucket, slot, activeIndex);
    ++bucket.ActiveCount;
    if (bucket.Type->Hooks.Start && !Checked([&] {
            bucket.Type->Hooks.Start(bucket.Type->Hooks.User, bucket.Instances[activeIndex], bucket.Entities[activeIndex]);
            return true;
        })) {
        Faulted = true;
    }
}

bool PluginScene::RemoveSlot(TypeBucket& bucket, entt::entity handle, bool invokeStopAndDestroy) {
    const auto found = bucket.EntityToSlot.find(handle);
    if (found == bucket.EntityToSlot.end()) return false;
    const std::uint32_t slot = found->second;
    void* data = bucket.Instances[slot];
    const SDK::EntityRef ref = bucket.Entities[slot];
    const bool wasStarted = slot < bucket.ActiveCount;
    const std::size_t lastIdx = bucket.Instances.size() - 1;
    if (wasStarted) {
        const std::size_t lastActive = bucket.ActiveCount - 1;
        if (slot != lastActive) {
            SwapSlots(bucket, slot, static_cast<std::uint32_t>(lastActive));
        }
        --bucket.ActiveCount;
        if (lastActive != lastIdx) {
            SwapSlots(bucket, static_cast<std::uint32_t>(lastActive), static_cast<std::uint32_t>(lastIdx));
        }
    } else {
        if (slot != lastIdx) {
            SwapSlots(bucket, slot, static_cast<std::uint32_t>(lastIdx));
        }
    }
    bucket.Instances.pop_back();
    bucket.Entities.pop_back();
    bucket.Handles.pop_back();
    bucket.EntityToSlot.erase(handle);
    bucket.EraseUuid(ref.Entity);
    if (Scene.GetRegistry().valid(handle) && Scene.GetRegistry().all_of<NativeComponents>(handle)) {
        auto& nc = Scene.GetRegistry().get<NativeComponents>(handle);
        std::erase(nc.Buckets, &bucket);
    }
    if (invokeStopAndDestroy) {
        if (wasStarted && bucket.Type->Hooks.Stop) {
            Checked([&] { bucket.Type->Hooks.Stop(bucket.Type->Hooks.User, data, ref); return true; });
        }
        if (data) {
            Checked([&] { bucket.Type->Hooks.Destroy(bucket.Type->Hooks.User, data); return true; });
        }
    }
    return true;
}

void PluginScene::IndexBucketHandle(TypeBucket& bucket) {
    if (!bucket.Type || bucket.Type->Handle == SDK::kInvalidComponentTypeHandle) return;
    const std::size_t h = bucket.Type->Handle;
    if (h >= BucketsByHandle.size()) BucketsByHandle.resize(h + 1u, nullptr);
    BucketsByHandle[h] = &bucket;
}

void PluginScene::UnindexBucketHandle(SDK::ComponentTypeHandle handle) noexcept {
    if (handle != SDK::kInvalidComponentTypeHandle && handle < BucketsByHandle.size()) {
        BucketsByHandle[handle] = nullptr;
    }
}

TypeBucket* PluginScene::GetBucketByHandle(SDK::ComponentTypeHandle handle) const noexcept {
    if (handle == SDK::kInvalidComponentTypeHandle || handle >= BucketsByHandle.size()) return nullptr;
    return BucketsByHandle[handle];
}

std::pair<TypeBucket*, std::uint32_t> PluginScene::FindDataByHandle(Entity entity, SDK::ComponentTypeHandle handle) const {
    if (!entity || !entity.HasComponent<NativeComponents>()) return {nullptr, 0u};
    TypeBucket* bucket = GetBucketByHandle(handle);
    if (!bucket) return {nullptr, 0u};
    const auto sIt = bucket->EntityToSlot.find(static_cast<entt::entity>(entity));
    if (sIt == bucket->EntityToSlot.end()) return {nullptr, 0u};
    return {bucket, sIt->second};
}

std::pair<TypeBucket*, std::uint32_t> PluginScene::FindData(Entity entity, const std::string& id) const {
    if (!entity || !entity.HasComponent<NativeComponents>()) return {nullptr, 0u};
    const auto bIt = Buckets.find(id);
    if (bIt == Buckets.end() || !bIt->second) return {nullptr, 0u};
    const auto sIt = bIt->second->EntityToSlot.find(static_cast<entt::entity>(entity));
    if (sIt == bIt->second->EntityToSlot.end()) return {nullptr, 0u};
    return {bIt->second.get(), sIt->second};
}

bool PluginScene::Set(std::uint64_t owner, Entity entity, const std::string& id, const std::string& text) {
    if (!State->Access(owner) || State->CallbackDepth || !Scene.CanMutate() || !entity) return false;
    const auto found = State->Types.find(id);
    if (found == State->Types.end() || found->second->Owner != owner || !found->second->Active) return false;
    const auto& type = found->second;
    const SDK::EntityRef ref = Ref(entity);
    void* createdData = nullptr;
    {
        CallbackScope callback(State->CallbackDepth);
        if (!Checked([&] {
                createdData = type->Hooks.Create(type->Hooks.User, ref, text.data(), static_cast<std::uint32_t>(text.size()));
                return createdData != nullptr;
            }) ||
            !State->Access(owner) || !type->Active || !entity) {
            if (createdData) {
                Checked([&] { type->Hooks.Destroy(type->Hooks.User, createdData); return true; });
            }
            return false;
        }
        if (type->StoredSchema && type->Hooks.Serialize == nullptr && !text.empty()) {
            DeserializePodSchemaPayload(*type->StoredSchema, createdData, text);
            if (type->Hooks.PostDeserializeValidate) {
                Checked([&] { type->Hooks.PostDeserializeValidate(type->Hooks.User, createdData); return true; });
            }
        }
    }
    TypePins.emplace(id, type);
    auto bIt = Buckets.find(id);
    if (bIt == Buckets.end()) {
        auto bucket = std::make_unique<TypeBucket>();
        bucket->Type = type;
        bIt = Buckets.emplace(id, std::move(bucket)).first;
        IndexBucketHandle(*bIt->second);
        OrderDirty = true;
    }
    TypeBucket& bucket = *bIt->second;
    const auto handle = static_cast<entt::entity>(entity);
    if (bucket.EntityToSlot.contains(handle)) {
        CallbackScope callback(State->CallbackDepth);
        RemoveSlot(bucket, handle, /*invokeStopAndDestroy=*/true);
    }
    const std::uint32_t slot = AddSlot(bucket, entity, ref, createdData);
    if (Running && !Transactions) {
        CallbackScope callback(State->CallbackDepth);
        StartSlot(bucket, slot);
    }
    return true;
}

bool PluginScene::Remove(std::uint64_t owner, Entity entity, const std::string& id) {
    if (!State->Access(owner) || State->CallbackDepth || !Scene.CanMutate()) return false;
    const auto [bucket, slot] = FindData(entity, id);
    (void)slot;
    if (!bucket || bucket->Type->Owner != owner) return false;
    CallbackScope callback(State->CallbackDepth);
    return RemoveSlot(*bucket, static_cast<entt::entity>(entity), /*invokeStopAndDestroy=*/true);
}

void PluginScene::Destroy(Entity entity) {
    if (entity.HasComponent<NativeComponents>()) {
        CallbackScope callback(State->CallbackDepth);
        const auto bucketsCopy = entity.GetComponent<NativeComponents>().Buckets;
        const auto handle = static_cast<entt::entity>(entity);
        for (TypeBucket* bucket : bucketsCopy) {
            if (bucket) RemoveSlot(*bucket, handle, /*invokeStopAndDestroy=*/true);
        }
        if (Scene.GetRegistry().valid(handle) && Scene.GetRegistry().all_of<NativeComponents>(handle)) {
            Scene.GetRegistry().remove<NativeComponents>(entity);
        }
    }
}

void PluginScene::Clear() {
    Running = false;
    DebugBuckets.clear();
    ProceduralBuckets.clear();
    CallbackScope callback(State->CallbackDepth);
    EnsureOrderedBuckets();
    for (auto it = OrderedBuckets.rbegin(); it != OrderedBuckets.rend(); ++it) {
        TypeBucket* bucket = *it;
        while (!bucket->Handles.empty()) {
            RemoveSlot(*bucket, bucket->Handles.back(), /*invokeStopAndDestroy=*/true);
        }
    }
    Buckets.clear();
    BucketsByHandle.clear();
    OrderedBuckets.clear();
    OrderDirty = true;
    Scene.GetRegistry().clear<NativeComponents>();
    Faulted = false;
    if (State) UpdateTerrainClipmapTelemetry(*State);
}

void PluginScene::ClearOwnerProcedural(std::uint64_t owner) {
    ProceduralBuckets.erase(owner);
    if (State) UpdateTerrainClipmapTelemetry(*State);
}

void PluginScene::RollbackOwner(std::uint64_t owner) {
    CallbackScope callback(State->CallbackDepth);
    std::erase_if(Buckets, [&](const auto& item) {
        TypeBucket* bucket = item.second.get();
        if (!bucket || bucket->Type->Owner != owner) return false;
        UnindexBucketHandle(bucket->Type->Handle);
        while (!bucket->Handles.empty()) {
            RemoveSlot(*bucket, bucket->Handles.back(), /*invokeStopAndDestroy=*/true);
        }
        return true;
    });
    OrderDirty = true;
    std::erase_if(TypePins, [&](const auto& item) { return item.second->Owner == owner; });
    DebugBuckets.erase(owner);
    ClearOwnerProcedural(owner);
}

bool PluginScene::CanCopy(Entity entity) const {
    if (!entity.HasComponent<NativeComponents>()) return true;
    for (const TypeBucket* bucket : entity.GetComponent<NativeComponents>().Buckets)
        if (!bucket || !bucket->Type->Active || !State->Access(bucket->Type->Owner)) return false;
    return true;
}

bool PluginScene::Copy(Entity destination, const SceneExtension& extension, Entity source,
                       const std::unordered_map<std::uint64_t, std::uint64_t>& remap) {
    const auto* other = dynamic_cast<const PluginScene*>(&extension);
    if (!other || !CanCopy(source) || !Scene.CanMutate()) return false;
    if (!source.HasComponent<NativeComponents>()) return true;
    std::vector<SDK::EntityRemap> mapping;
    mapping.reserve(remap.size());
    for (const auto& [from, to] : remap) mapping.push_back({from, to});
    const auto sourceBuckets = source.GetComponent<NativeComponents>().Buckets;
    const auto sourceHandle = static_cast<entt::entity>(source);
    const SDK::EntityRef destRef = Ref(destination);
    for (TypeBucket* srcBucket : sourceBuckets) {
        const auto slotIt = srcBucket->EntityToSlot.find(sourceHandle);
        if (slotIt == srcBucket->EntityToSlot.end()) continue;
        void* srcData = srcBucket->Instances[slotIt->second];
        const auto& type = srcBucket->Type;
        void* clonedData = nullptr;
        {
            CallbackScope callback(State->CallbackDepth);
            if (!Checked([&] {
                    if (type->Hooks.Clone) {
                        clonedData = type->Hooks.Clone(type->Hooks.User, srcData, destRef, mapping.data(), static_cast<std::uint32_t>(mapping.size()));
                    } else if (type->StoredSchema) {
                        clonedData = type->Hooks.Create(type->Hooks.User, destRef, nullptr, 0u);
                        if (clonedData) {
                            ClonePodSchemaFields(*type->StoredSchema, srcData, clonedData,
                                                 mapping.data(), static_cast<std::uint32_t>(mapping.size()));
                            if (type->Hooks.PostDeserializeValidate) {
                                type->Hooks.PostDeserializeValidate(type->Hooks.User, clonedData);
                            }
                        }
                    }
                    return clonedData != nullptr;
                }) ||
                !type->Active || !State->Access(type->Owner) || !destination) {
                if (clonedData) {
                    Checked([&] { type->Hooks.Destroy(type->Hooks.User, clonedData); return true; });
                }
                return false;
            }
        }
        TypePins.emplace(type->Id, type);
        auto dstIt = Buckets.find(type->Id);
        if (dstIt == Buckets.end()) {
            auto b = std::make_unique<TypeBucket>();
            b->Type = type;
            dstIt = Buckets.emplace(type->Id, std::move(b)).first;
            IndexBucketHandle(*dstIt->second);
            OrderDirty = true;
        }
        TypeBucket& dstBucket = *dstIt->second;
        const auto destHandle = static_cast<entt::entity>(destination);
        if (dstBucket.EntityToSlot.contains(destHandle)) {
            CallbackScope callback(State->CallbackDepth);
            RemoveSlot(dstBucket, destHandle, /*invokeStopAndDestroy=*/true);
        }
        const std::uint32_t slot = AddSlot(dstBucket, destination, destRef, clonedData);
        if (Running && !Transactions && type->Active && State->Access(type->Owner)) {
            CallbackScope callback(State->CallbackDepth);
            StartSlot(dstBucket, slot);
        }
    }
    return true;
}

bool PluginScene::Serialize(Entity entity, std::ostream& output) const {
    if (!entity.HasComponent<NativeComponents>()) return true;
    auto buckets = entity.GetComponent<NativeComponents>().Buckets;
    std::sort(buckets.begin(), buckets.end(), [](const TypeBucket* a, const TypeBucket* b) {
        return a->Type->Id < b->Type->Id;
    });
    const auto handle = static_cast<entt::entity>(entity);
    CallbackScope callback(State->CallbackDepth);
    for (const TypeBucket* bucket : buckets) {
        if (!bucket->Type->Active || !State->Access(bucket->Type->Owner)) return false;
        const auto slotIt = bucket->EntityToSlot.find(handle);
        if (slotIt == bucket->EntityToSlot.end()) continue;
        void* data = bucket->Instances[slotIt->second];
        ExtensionDocument document{bucket->Type->Id, bucket->Type->Hooks.Schema, bucket->Type->Hooks.Required, bucket->Type->Hooks.ContainsEntityReferences};
        if (bucket->Type->Hooks.Serialize) {
            if (!Checked([&] { return bucket->Type->Hooks.Serialize(bucket->Type->Hooks.User, data,
                [](void* sink, const char* bytes, std::uint32_t count) -> bool {
                    return Checked([&] { if (!bytes && count) return false; if (count) static_cast<std::string*>(sink)->append(bytes, count); return true; });
                }, &document.Payload); })) return false;
        } else if (bucket->Type->StoredSchema) {
            if (!SerializePodSchemaPayload(*bucket->Type->StoredSchema, data, document.Payload)) return false;
        } else {
            return false;
        }
        WriteExtensionDocument(output, document);
    }
    return true;
}

bool PluginScene::Deserialize(Entity entity, const std::string& section, const std::vector<std::string>& lines) {
    ExtensionDocument document;
    if (!ParseExtensionDocument(section, lines, document)) return false;
    const auto type = State->Types.find(document.TypeId);
    if (type == State->Types.end()) return false;
    const auto& hooks = type->second->Hooks;
    if (document.Schema != hooks.Schema || document.Required != hooks.Required || document.EntityReferences != hooks.ContainsEntityReferences) return false;
    return Set(type->second->Owner, entity, document.TypeId, document.Payload);
}

bool PluginScene::Ready(std::vector<std::string>& errors) const {
    bool ready = !Faulted;
    for (const auto& [id, bucket] : Buckets) {
        (void)id;
        if (bucket && !bucket->Instances.empty() && (!bucket->Type->Active || !State->Access(bucket->Type->Owner))) ready = false;
    }
    for (auto entity : Scene.GetRegistry().view<PassiveExtensionComponent>())
        for (const auto& section : Scene.GetRegistry().get<PassiveExtensionComponent>(entity).Sections) {
            ExtensionDocument document;
            if (ParseExtensionDocument(section.SectionName, section.Lines, document) && State->Types.contains(document.TypeId)) ready = false;
        }
    if (!ready) errors.push_back("Native plugin data is inactive, incompatible or faulted");
    return ready;
}

void PluginScene::StartBucketTail(TypeBucket& bucket) {
    if (bucket.ActiveCount >= bucket.Instances.size() || !bucket.Type->Active || !State->Access(bucket.Type->Owner)) return;
    for (std::size_t i = bucket.ActiveCount; i < bucket.Instances.size(); ++i) {
        std::size_t minIdx = i;
        for (std::size_t j = i + 1; j < bucket.Instances.size(); ++j) {
            if (bucket.Entities[j].Entity < bucket.Entities[minIdx].Entity) minIdx = j;
        }
        if (minIdx != i) SwapSlots(bucket, static_cast<std::uint32_t>(i), static_cast<std::uint32_t>(minIdx));
    }
    while (bucket.ActiveCount < bucket.Instances.size()) {
        StartSlot(bucket, static_cast<std::uint32_t>(bucket.ActiveCount));
        if (Faulted) break;
    }
}

void PluginScene::Start() {
    if (Running) return;
    Running = true;
    EnsureOrderedBuckets();
    CallbackScope callback(State->CallbackDepth);
    for (TypeBucket* bucket : OrderedBuckets) {
        StartBucketTail(*bucket);
        if (Faulted) break;
    }
}

void PluginScene::Stop() {
    Running = false;
    DebugBuckets.clear();
    EnsureOrderedBuckets();
    CallbackScope callback(State->CallbackDepth);
    for (auto it = OrderedBuckets.rbegin(); it != OrderedBuckets.rend(); ++it) {
        TypeBucket* bucket = *it;
        while (bucket->ActiveCount > 0) {
            const std::size_t idx = --bucket->ActiveCount;
            if (bucket->Type->Hooks.Stop && !Checked([&] {
                    bucket->Type->Hooks.Stop(bucket->Type->Hooks.User, bucket->Instances[idx], bucket->Entities[idx]);
                    return true;
                })) {
                Faulted = true;
            }
        }
    }
}

void PluginScene::Update(ExtensionPhase phase, float dt) {
    if (!Running || Faulted) return;
    if (phase == ExtensionPhase::Frame) {
        for (auto& [owner, bucket] : DebugBuckets) {
            (void)owner;
            bucket.Lines.clear();
        }
    }
    State->Drain();
    EnsureOrderedBuckets();
    CallbackScope callback(State->CallbackDepth);
    for (TypeBucket* bucket : OrderedBuckets) {
        if (bucket->ActiveCount == 0 || !bucket->Type->Active || !State->Access(bucket->Type->Owner)) continue;
        KITE_PROFILE_SCOPE_DYNAMIC_CAT(bucket->Type->Id.c_str(), "Plugins");
        const auto& hooks = bucket->Type->Hooks;
        void* const* instances = bucket->Instances.data();
        const SDK::EntityRef* entities = bucket->Entities.data();
        const std::size_t count = bucket->ActiveCount;
        if (hooks.UpdateBatch) {
            struct ActiveBatchGuard {
                PluginServiceSession::State::ActiveBatchContext& Slot;
                PluginServiceSession::State::ActiveBatchContext Saved;
                ~ActiveBatchGuard() { Slot = Saved; }
            } batchGuard{State->ActiveBatch, State->ActiveBatch};
            State->ActiveBatch = {this, bucket, entities, static_cast<std::uint32_t>(count)};
            if (!Checked([&] {
                    hooks.UpdateBatch(hooks.User, instances, entities, static_cast<std::uint32_t>(count), static_cast<SDK::Phase>(phase), dt);
                    return true;
                })) {
                Faulted = true;
                return;
            }
        } else if (hooks.Update) {
            for (std::size_t i = 0; i < count; ++i) {
                if (!Checked([&] { hooks.Update(hooks.User, instances[i], entities[i], static_cast<SDK::Phase>(phase), dt); return true; })) {
                    Faulted = true;
                    return;
                }
            }
        }
    }
}

std::uint16_t PluginScene::InternDebugChannel(OwnerDebugBucket& bucket, const char* channel) {
    const std::string_view sv = channel ? std::string_view(channel) : std::string_view{};
    for (std::size_t i = 0; i < bucket.Channels.size(); ++i) {
        if (bucket.Channels[i] == sv) return static_cast<std::uint16_t>(i);
    }
    bucket.Channels.emplace_back(sv);
    return static_cast<std::uint16_t>(bucket.Channels.size() - 1);
}

void PluginScene::ExtractDebug(std::vector<ExtensionDebugLine>& output) const {
    for (const auto& [owner, bucket] : DebugBuckets) {
        if (!State->Access(owner) || !bucket.CodeLease) continue;
        for (const auto& line : bucket.Lines) {
            ExtensionDebugLine out;
            out.CodeLease = bucket.CodeLease;
            out.From = line.From;
            out.To = line.To;
            out.Color = line.Color;
            if (line.ChannelIndex < bucket.Channels.size()) {
                out.Channel = bucket.Channels[line.ChannelIndex];
            }
            out.DepthTest = line.DepthTest;
            output.push_back(std::move(out));
        }
    }
}

void PluginScene::ExtractProceduralMeshes(std::vector<ExtensionProceduralMesh>& output) const {
    for (const auto& [owner, bucket] : ProceduralBuckets) {
        if (!State->Access(owner) || !bucket.CodeLease) continue;
        for (const auto& [proxyId, p] : bucket.Proxies) {
            (void)proxyId;
            ExtensionProceduralMesh out;
            out.OwnerId = owner;
            out.ProxyId = p.ProxyId;
            out.ContentRevision = p.ContentRevision;
            out.CodeLease = bucket.CodeLease;
            out.EntityHandle = p.EntityHandle;
            out.Position = p.Position;
            out.RotationWxyz = p.RotationWxyz;
            out.Scale = p.Scale;
            out.LocalBoundsMin = p.LocalBoundsMin;
            out.LocalBoundsMax = p.LocalBoundsMax;
            out.UseEntityTransform = p.UseEntityTransform;
            out.Visible = p.Visible;
            out.CastsShadows = p.CastsShadows;
            out.MaterialPath = p.MaterialPath;
            out.ScalarOverrides = p.ScalarOverrides;
            out.TextureBindings = p.TextureBindings;
            out.LODs = p.LODs;
            out.LODCount = p.LODCount;
            output.push_back(std::move(out));
        }
    }
}

void PluginScene::ExtractProceduralTextures(std::vector<ExtensionProceduralTexture>& output) const {
    for (const auto& [owner, bucket] : ProceduralBuckets) {
        if (!State->Access(owner) || !bucket.CodeLease) continue;
        for (const auto& [texId, t] : bucket.Textures) {
            (void)texId;
            ExtensionProceduralTexture out;
            out.OwnerId = owner;
            out.TextureId = t.TextureId;
            out.ContentRevision = t.ContentRevision;
            out.LastUpdateSeq = t.LastUpdateSeq;
            out.CodeLease = bucket.CodeLease;
            out.Width = t.Width;
            out.Height = t.Height;
            out.ArrayLayers = t.ArrayLayers;
            out.IsTextureArray = t.IsTextureArray;
            out.FromAssets = t.FromAssets;
            out.Format = t.Format;
            out.SRGB = t.SRGB;
            out.Pixels = t.Pixels;
            out.PendingSubrects = t.RecentSubrects;
            out.AssetPaths = t.AssetPaths;
            output.push_back(std::move(out));
        }
    }
}

void PluginScene::ExtractInstancedBatches(std::vector<ExtensionInstancedBatch>& output) const {
    for (const auto& [owner, bucket] : ProceduralBuckets) {
        if (!State->Access(owner) || !bucket.CodeLease) continue;
        for (const auto& [batchId, b] : bucket.InstancedBatches) {
            (void)batchId;
            ExtensionInstancedBatch out;
            out.OwnerId = owner;
            out.BatchId = b.BatchId;
            out.ContentRevision = b.ContentRevision;
            out.CodeLease = bucket.CodeLease;
            out.BoundsMin = b.BoundsMin;
            out.BoundsMax = b.BoundsMax;
            out.ShadowPolicy = b.ShadowPolicy;
            out.Visible = b.Visible;
            out.EnableNanite = b.EnableNanite;
            out.CullDistance = b.CullDistance;
            out.ScaleToZeroStart = b.ScaleToZeroStart;
            out.DitherTransitionWidth = b.DitherTransitionWidth;
            out.SpeciesId = b.SpeciesId;
            out.MaterialPath = b.MaterialPath;
            out.MeshPaths = b.MeshPaths;
            out.LODDistances = b.LODDistances;
            out.LODCount = b.LODCount;
            out.ImpostorAlbedoPath = b.ImpostorAlbedoPath;
            out.ImpostorNormalPath = b.ImpostorNormalPath;
            out.ImpostorDepthPath = b.ImpostorDepthPath;
            out.InlineLODs = b.InlineLODs;
            out.InlineLODCount = b.InlineLODCount;
            out.Instances = b.Instances;
            out.VisibilityBitmask = b.VisibilityBitmask;
            output.push_back(std::move(out));
        }
    }
}

void PluginScene::ExtractFoliageBendStamps(std::vector<ExtensionFoliageBendStamp>& output) const {
    for (const auto& [owner, bucket] : ProceduralBuckets) {
        if (!State->Access(owner) || !bucket.CodeLease) continue;
        for (const auto& st : bucket.BendStamps) {
            ExtensionFoliageBendStamp out;
            out.OwnerId = owner;
            out.StampId = st.StampId;
            out.CodeLease = bucket.CodeLease;
            out.Position = st.Position;
            out.Radius = st.Radius;
            out.Velocity = st.Velocity;
            out.Strength = st.Strength;
            output.push_back(std::move(out));
        }
    }
}

void PluginScene::ExtractVirtualGeometryTiles(std::vector<ExtensionVirtualGeometryTile>& output) const {
    for (const auto& [owner, bucket] : ProceduralBuckets) {
        if (!State->Access(owner) || !bucket.CodeLease) continue;
        for (const auto& [tileId, t] : bucket.VirtualGeometryTiles) {
            (void)tileId;
            ExtensionVirtualGeometryTile out;
            out.OwnerId = owner;
            out.TileId = t.TileId;
            out.TileX = t.TileX;
            out.TileZ = t.TileZ;
            out.ContentRevision = t.ContentRevision;
            out.CodeLease = bucket.CodeLease;
            out.Mode = t.Mode;
            out.Flags = t.Flags;
            out.WorldOriginD = t.WorldOriginD;
            out.LocalBoundsMin = t.LocalBoundsMin;
            out.LocalBoundsMax = t.LocalBoundsMax;
            out.QuantizeStepShift = t.QuantizeStepShift;
            out.GridWidth = t.GridWidth;
            out.GridDepth = t.GridDepth;
            out.MaterialPath = t.MaterialPath;
            out.CookedVPAGVfsPath = t.CookedVPAGVfsPath;
            out.CookedVPAGBytes = t.CookedVPAGBytes;
            out.CookedCDAGBytes = t.CookedCDAGBytes;
            out.InlineVertices = t.InlineVertices;
            out.InlineIndices = t.InlineIndices;
            out.LockedVertexMask = t.LockedVertexMask;
            out.ScalarOverrides = t.ScalarOverrides;
            out.TextureBindings = t.TextureBindings;
            output.push_back(std::move(out));
        }
    }
}

void PluginScene::ExtractVirtualSplatPages(std::vector<ExtensionVirtualSplatPage>& output) const {
    for (const auto& [owner, bucket] : ProceduralBuckets) {
        if (!State->Access(owner) || !bucket.CodeLease) continue;
        for (const auto& [key, p] : bucket.VirtualSplatPages) {
            (void)key;
            ExtensionVirtualSplatPage out;
            out.OwnerId = owner;
            out.TileX = p.TileX;
            out.TileZ = p.TileZ;
            out.ContentRevision = p.ContentRevision;
            out.PageResolution = p.PageResolution;
            out.Flags = p.Flags;
            out.CodeLease = bucket.CodeLease;
            out.Splat0RGBA = p.Splat0RGBA;
            out.Splat1RGBA = p.Splat1RGBA;
            output.push_back(std::move(out));
        }
    }
}

void PluginScene::ExtractWaterBodies(std::vector<ExtensionWaterBody>& output) const {
    for (const auto& [owner, bucket] : ProceduralBuckets) {
        if (!State->Access(owner) || !bucket.CodeLease) continue;
        for (const auto& [waterId, w] : bucket.WaterBodies) {
            (void)waterId;
            ExtensionWaterBody out;
            out.OwnerId = owner;
            out.WaterId = w.WaterId;
            out.EntityHandle = w.EntityHandle;
            out.MeshProxyId = w.MeshProxyId;
            out.ContentRevision = w.ContentRevision;
            out.CodeLease = bucket.CodeLease;
            out.Kind = w.Kind;
            out.Flags = w.Flags;
            out.WorldOriginD = w.WorldOriginD;
            out.BoundsMin = w.BoundsMin;
            out.BoundsMax = w.BoundsMax;
            out.SwellAmplitude = w.SwellAmplitude;
            out.SwellWavelength = w.SwellWavelength;
            out.SwellSteepness = w.SwellSteepness;
            out.Choppiness = w.Choppiness;
            out.WindCoupling = w.WindCoupling;
            out.WindDirectionDeg = w.WindDirectionDeg;
            out.WaveOctaves = w.WaveOctaves;
            out.ClipmapRadiusMeters = w.ClipmapRadiusMeters;
            out.ClipmapBaseCellMeters = w.ClipmapBaseCellMeters;
            out.ClipmapRingCount = w.ClipmapRingCount;
            out.DepthMeters = w.DepthMeters;
            out.ShorelineWidth = w.ShorelineWidth;
            out.FlowSpeed = w.FlowSpeed;
            out.FluidDensity = w.FluidDensity;
            out.AbsorptionRGB = w.AbsorptionRGB;
            out.ScatterRGB = w.ScatterRGB;
            out.Turbidity = w.Turbidity;
            out.SubsurfaceStrength = w.SubsurfaceStrength;
            out.IndexOfRefraction = w.IndexOfRefraction;
            out.RefractionDistortion = w.RefractionDistortion;
            out.NormalStrength = w.NormalStrength;
            out.Roughness = w.Roughness;
            out.FoamDepthFadeMeters = w.FoamDepthFadeMeters;
            out.FoamCrestThreshold = w.FoamCrestThreshold;
            out.CausticsIntensity = w.CausticsIntensity;
            out.ShorelineWetnessHeight = w.ShorelineWetnessHeight;
            out.MaterialPath = w.MaterialPath;
            output.push_back(std::move(out));
        }
    }
}

void PluginScene::ExtractWaterWakeStamps(std::vector<ExtensionWaterWakeStamp>& output) const {
    for (const auto& [owner, bucket] : ProceduralBuckets) {
        if (!State->Access(owner) || !bucket.CodeLease) continue;
        for (const auto& st : bucket.WaterWakeStamps) {
            ExtensionWaterWakeStamp out;
            out.OwnerId = owner;
            out.StampId = st.StampId;
            out.CodeLease = bucket.CodeLease;
            out.WorldPositionD = st.WorldPositionD;
            out.RadiusMeters = st.RadiusMeters;
            out.VelocityXZ = st.VelocityXZ;
            out.Strength = st.Strength;
            out.TurbidityDeposit = st.TurbidityDeposit;
            out.Flags = st.Flags;
            output.push_back(std::move(out));
        }
    }
}

void PluginScene::ExtractTerrainClipmaps(std::vector<ExtensionTerrainClipmap>& output) const {
    for (const auto& [owner, bucket] : ProceduralBuckets) {
        if (!State->Access(owner) || !bucket.CodeLease) continue;
        for (const auto& [clipId, tc] : bucket.TerrainClipmaps) {
            (void)clipId;
            ExtensionTerrainClipmap out;
            out.OwnerId = owner;
            out.ClipmapId = tc.ClipmapId;
            out.EntityHandle = tc.EntityHandle;
            out.ContentRevision = tc.ContentRevision;
            out.CodeLease = bucket.CodeLease;
            out.Flags = tc.Flags;
            out.ClipmapRings = tc.ClipmapRings;
            out.HeightmapAtlasTexId = tc.HeightmapAtlasTexId;
            out.Splat0AtlasTexId = tc.Splat0AtlasTexId;
            out.Splat1AtlasTexId = tc.Splat1AtlasTexId;
            out.HoleMaskTexId = tc.HoleMaskTexId;
            out.AlbedoArrayTexId = tc.AlbedoArrayTexId;
            out.NormalArrayTexId = tc.NormalArrayTexId;
            out.ORMArrayTexId = tc.ORMArrayTexId;
            out.WorldOriginD = tc.WorldOriginD;
            out.BoundsMin = tc.BoundsMin;
            out.BoundsMax = tc.BoundsMax;
            out.SpacingMeters = tc.SpacingMeters;
            out.BaseCellMeters = tc.BaseCellMeters;
            out.ClipmapRadiusMeters = tc.ClipmapRadiusMeters;
            out.ElevationMeters = tc.ElevationMeters;
            out.MinHeightMeters = tc.MinHeightMeters;
            out.MaxHeightMeters = tc.MaxHeightMeters;
            out.TileVertsPerSide = tc.TileVertsPerSide;
            out.AtlasGridTilesX = tc.AtlasGridTilesX;
            out.AtlasGridTilesZ = tc.AtlasGridTilesZ;
            out.AtlasTexWidth = tc.AtlasTexWidth;
            out.AtlasTexHeight = tc.AtlasTexHeight;
            out.DeformGridMeters = tc.DeformGridMeters;
            out.DeformResolution = tc.DeformResolution;
            out.CollisionDeformThreshold = tc.CollisionDeformThreshold;
            out.RTProxyRadiusMeters = tc.RTProxyRadiusMeters;
            out.LayerCount = tc.LayerCount;
            out.MaterialPath = tc.MaterialPath;
            out.LayerTiling = tc.LayerTiling;
            out.POMHeightScale = tc.POMHeightScale;
            output.push_back(std::move(out));
        }
    }
}

void PluginScene::ExtractTerrainDeformStamps(std::vector<ExtensionTerrainDeformStamp>& output) const {
    for (const auto& [owner, bucket] : ProceduralBuckets) {
        if (!State->Access(owner) || !bucket.CodeLease) continue;
        for (const auto& st : bucket.TerrainDeformStamps) {
            ExtensionTerrainDeformStamp out;
            out.OwnerId = owner;
            out.StampId = st.StampId;
            out.CodeLease = bucket.CodeLease;
            out.WorldPositionD = st.WorldPositionD;
            out.PrevWorldPositionD = st.PrevWorldPositionD;
            out.RadiusMeters = st.RadiusMeters;
            out.DepthDeltaMeters = st.DepthDeltaMeters;
            out.RimHeightMeters = st.RimHeightMeters;
            out.ScorchOrMudFactor = st.ScorchOrMudFactor;
            out.Kind = st.Kind;
            out.Flags = st.Flags;
            output.push_back(std::move(out));
        }
    }
}

void PluginScene::BeginTransaction() { ++Transactions; }

bool PluginScene::EndTransaction(bool commit) {
    if (!Transactions) return false;
    --Transactions;
    if (commit && !Transactions && Running) {
        EnsureOrderedBuckets();
        CallbackScope callback(State->CallbackDepth);
        for (TypeBucket* bucket : OrderedBuckets) {
            StartBucketTail(*bucket);
            if (Faulted) break;
        }
    }
    return !Faulted;
}

} // namespace Kite::PluginServicesDetail
