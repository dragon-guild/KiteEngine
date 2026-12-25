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

#include <Kite/PluginRuntime.hpp>
#include <Kite/PluginSDK.hpp>
#include <Kite/PluginServices.hpp>
#include <Kite/Scene.hpp>
#include <Kite/Entity.hpp>
#include <Kite/Log.hpp>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <new>
#include <string>
#include <vector>

namespace {

std::atomic<bool> g_TrackAllocs{false};
std::atomic<std::uint64_t> g_AllocCount{0};

} // namespace

void* operator new(std::size_t size) {
    if (g_TrackAllocs.load(std::memory_order_relaxed)) {
        g_AllocCount.fetch_add(1, std::memory_order_relaxed);
    }
    if (void* p = std::malloc(size ? size : 1)) return p;
    throw std::bad_alloc{};
}

void operator delete(void* p) noexcept {
    std::free(p);
}

void operator delete(void* p, std::size_t) noexcept {
    std::free(p);
}

namespace {

using namespace Kite;

void Require(bool cond, const char* msg) {
    if (!cond) {
        std::cerr << "[FAIL] " << msg << "\n";
        std::exit(1);
    }
}

struct BenchComp {
    std::uint64_t Value = 0;
};

const SDK::RuntimeServices* g_Api = nullptr;
std::uint64_t g_PluginAOwner = 0;
std::uint64_t g_PluginASiblingOwner = 0;
std::uint64_t g_PluginBOwner = 0;
SDK::ComponentTypeHandle g_HandleA = SDK::kInvalidComponentTypeHandle;

void* CreateBench(void*, SDK::EntityRef ref, const char*, std::uint32_t) {
    return new BenchComp{ref.Entity};
}
void DestroyBench(void*, void* p) { delete static_cast<BenchComp*>(p); }
bool SerializeBench(void*, const void*, SDK::TextSink sink, void* user) {
    const char* s = "b";
    return sink(user, s, 1u);
}
void* CloneBench(void*, const void* src, SDK::EntityRef, const SDK::EntityRemap*, std::uint32_t) {
    return new BenchComp(*static_cast<const BenchComp*>(src));
}

template<const char* PluginId, const char* ModuleId>
const PluginRuntime::PluginDescriptor* GetDesc() noexcept {
    static const PluginRuntime::PluginDescriptor d{
        sizeof(PluginRuntime::PluginDescriptor),
        PluginRuntime::kPluginAbiVersion,
        PluginId,
        ModuleId,
        KITE_PLUGIN_BUILD_CONFIGURATION,
        KITE_PLUGIN_SDK_FINGERPRINT,
        KITE_PLUGIN_TOOLCHAIN_FINGERPRINT
    };
    return &d;
}

inline constexpr char kPluginA[] = "test.plugin_a";
inline constexpr char kModARuntime[] = "PluginARuntime";
inline constexpr char kModAEditor[] = "PluginAEditor";
inline constexpr char kPluginB[] = "test.plugin_b";
inline constexpr char kModBRuntime[] = "PluginBRuntime";

bool StartPluginA(const PluginRuntime::PluginHostApi* host) noexcept {
    g_Api = static_cast<const SDK::RuntimeServices*>(
        host->get_service(host->user_data, SDK::RuntimeService, sizeof(SDK::RuntimeServices)));
    if (!g_Api) return false;
    g_PluginAOwner = host->owner_id;
    SDK::ComponentType type{};
    type.StructSize = sizeof(type);
    type.TypeId = "test.plugin_a/Bench";
    type.Schema = 1u;
    type.Create = &CreateBench;
    type.Destroy = &DestroyBench;
    type.Serialize = &SerializeBench;
    type.Clone = &CloneBench;
    return g_Api->RegisterComponentEx(g_Api->User, g_PluginAOwner, &type, &g_HandleA);
}
bool StartPluginASibling(const PluginRuntime::PluginHostApi* host) noexcept {
    g_PluginASiblingOwner = host->owner_id;
    return true;
}
bool StartPluginB(const PluginRuntime::PluginHostApi* host) noexcept {
    g_PluginBOwner = host->owner_id;
    return true;
}
void NoopStop() noexcept {}

PluginRuntime::LoadRequest MakeReq(PluginServiceSession& services, const char* pluginId, const char* modId) {
    PluginRuntime::LoadRequest req{};
    req.Expected.PluginId = pluginId;
    req.Expected.ModuleName = modId;
    req.Expected.Product = Plugin::ProductKind::Runtime;
    req.Expected.Configuration = KITE_PLUGIN_BUILD_CONFIGURATION;
    req.Expected.SdkFingerprint = KITE_PLUGIN_SDK_FINGERPRINT;
    req.Expected.ToolchainFingerprint = KITE_PLUGIN_TOOLCHAIN_FINGERPRINT;
    services.Attach(req);
    return req;
}

} // namespace

int main() {
    Log::Init();
    std::string err;

    PluginRuntime::RegistrationRegistry registry;
    PluginServiceSession services(registry);
    Require(services.Bind(err), ("Bind failed: " + err).c_str());

    PluginRuntime::NativePlugin pluginA, pluginASibling, pluginB;
    Require(pluginA.LoadStatic(MakeReq(services, kPluginA, kModARuntime),
                               {&GetDesc<kPluginA, kModARuntime>, &StartPluginA, &NoopStop}, registry, err),
            ("Load A failed: " + err).c_str());
    Require(pluginASibling.LoadStatic(MakeReq(services, kPluginA, kModAEditor),
                                      {&GetDesc<kPluginA, kModAEditor>, &StartPluginASibling, &NoopStop}, registry, err),
            ("Load A sibling failed: " + err).c_str());
    Require(pluginB.LoadStatic(MakeReq(services, kPluginB, kModBRuntime),
                               {&GetDesc<kPluginB, kModBRuntime>, &StartPluginB, &NoopStop}, registry, err),
            ("Load B failed: " + err).c_str());

    Require(g_HandleA != SDK::kInvalidComponentTypeHandle, "RegisterComponentEx returned invalid handle");

    // Sibling module of same plugin can resolve & access handle.
    SDK::ComponentTypeHandle siblingHandle = SDK::kInvalidComponentTypeHandle;
    Require(g_Api->ResolveComponentType(g_Api->User, g_PluginASiblingOwner, "test.plugin_a/Bench", &siblingHandle),
            "Sibling module failed to resolve handle");
    Require(siblingHandle == g_HandleA, "Sibling resolved handle mismatch");

    // Foreign plugin MUST be rejected on both Resolve and Get/Has/Remove/BucketView.
    SDK::ComponentTypeHandle foreignHandle = SDK::kInvalidComponentTypeHandle;
    Require(!g_Api->ResolveComponentType(g_Api->User, g_PluginBOwner, "test.plugin_a/Bench", &foreignHandle),
            "Foreign plugin should NOT resolve handle");
    Require(foreignHandle == SDK::kInvalidComponentTypeHandle, "Foreign handle should remain invalid");

    {
        Scene scene;
        const std::uint64_t sceneId = scene.GetInstanceId();
        constexpr std::size_t kEntityCount = 64;
        std::vector<SDK::EntityRef> refs;
        refs.reserve(kEntityCount);
        for (std::size_t i = 0; i < kEntityCount; ++i) {
            Entity e = scene.CreateEntity("Bench_" + std::to_string(i));
            SDK::EntityRef ref{sceneId, static_cast<std::uint64_t>(e.GetUUID())};
            Require(g_Api->SetComponent(g_Api->User, g_PluginAOwner, ref, "test.plugin_a/Bench", "", 0u),
                    "SetComponent failed");
            refs.push_back(ref);
        }

        // CRUD & isolation checks.
        Require(g_Api->HasComponentByHandle(g_Api->User, g_PluginAOwner, refs[0], g_HandleA), "Owner HasComponentByHandle failed");
        Require(g_Api->HasComponentByHandle(g_Api->User, g_PluginASiblingOwner, refs[0], g_HandleA), "Sibling HasComponentByHandle failed");
        Require(!g_Api->HasComponentByHandle(g_Api->User, g_PluginBOwner, refs[0], g_HandleA), "Foreign HasComponentByHandle should fail");
        Require(g_Api->GetComponentByHandle(g_Api->User, g_PluginBOwner, refs[0], g_HandleA) == nullptr, "Foreign GetComponentByHandle should return null");
        Require(!g_Api->RemoveComponentByHandle(g_Api->User, g_PluginBOwner, refs[0], g_HandleA), "Foreign RemoveComponentByHandle should fail");

        auto* comp0 = static_cast<BenchComp*>(g_Api->GetComponentByHandle(g_Api->User, g_PluginASiblingOwner, refs[0], g_HandleA));
        Require(comp0 && comp0->Value == refs[0].Entity, "Sibling GetComponentByHandle value mismatch");

        Require(scene.StartExtensions(), "StartExtensions failed");

        SDK::ComponentBucketViewPOD view{};
        Require(g_Api->GetComponentBucketView(g_Api->User, g_PluginAOwner, sceneId, g_HandleA, &view),
                "GetComponentBucketView failed");
        Require(view.ActiveCount == kEntityCount && view.TotalCount == kEntityCount && view.Instances && view.Entities,
                "BucketView counts/pointers mismatch");
        SDK::ComponentBucketViewPOD foreignView{};
        Require(!g_Api->GetComponentBucketView(g_Api->User, g_PluginBOwner, sceneId, g_HandleA, &foreignView),
                "Foreign GetComponentBucketView should fail");

        // Zero steady-state heap allocation check + timing comparison.
#if defined(NDEBUG)
        constexpr int kIterations = 2000;
#else
        constexpr int kIterations = 200;
#endif
        g_AllocCount.store(0, std::memory_order_relaxed);
        g_TrackAllocs.store(true, std::memory_order_relaxed);
        volatile std::uint64_t sinkHandle = 0;
        const auto tHandleStart = std::chrono::steady_clock::now();
        for (int it = 0; it < kIterations; ++it) {
            for (const auto& ref : refs) {
                if (auto* c = static_cast<BenchComp*>(g_Api->GetComponentByHandle(g_Api->User, g_PluginAOwner, ref, g_HandleA))) {
                    sinkHandle += c->Value;
                }
            }
        }
        const auto tHandleEnd = std::chrono::steady_clock::now();
        g_TrackAllocs.store(false, std::memory_order_relaxed);
        const std::uint64_t handleAllocs = g_AllocCount.load(std::memory_order_relaxed);

        volatile std::uint64_t sinkString = 0;
        const auto tStringStart = std::chrono::steady_clock::now();
        for (int it = 0; it < kIterations; ++it) {
            for (const auto& ref : refs) {
                if (auto* c = static_cast<BenchComp*>(g_Api->GetComponent(g_Api->User, g_PluginAOwner, ref, "test.plugin_a/Bench"))) {
                    sinkString += c->Value;
                }
            }
        }
        const auto tStringEnd = std::chrono::steady_clock::now();

        const double handleMs = std::chrono::duration<double, std::milli>(tHandleEnd - tHandleStart).count();
        const double stringMs = std::chrono::duration<double, std::milli>(tStringEnd - tStringStart).count();
        const double speedup = handleMs > 0.0 ? (stringMs / handleMs) : 999.0;
        std::cout << "[BENCH] lookups=" << (kIterations * kEntityCount)
                  << " handle=" << handleMs << "ms string=" << stringMs
                  << "ms speedup=" << speedup << "x handleAllocs=" << handleAllocs << "\n";
        Require(sinkHandle == sinkString, "Benchmark checksum mismatch");
        Require(handleAllocs == 0u, "GetComponentByHandle must perform 0 heap allocations");
#if defined(NDEBUG)
        Require(speedup >= 10.0, "Expected >= 10x handle lookup speedup in Release");
#else
        Require(speedup >= 2.0, "Expected measurable handle lookup speedup in Debug");
#endif

        // Remove by handle.
        Require(g_Api->RemoveComponentByHandle(g_Api->User, g_PluginAOwner, refs[0], g_HandleA),
                "RemoveComponentByHandle failed");
        Require(!g_Api->HasComponentByHandle(g_Api->User, g_PluginAOwner, refs[0], g_HandleA),
                "Component still present after RemoveComponentByHandle");
        scene.StopExtensions();

        // Stale-handle safety after plugin unload.
        pluginA.Stop();
        Require(!g_Api->HasComponentByHandle(g_Api->User, g_PluginASiblingOwner, refs[1], g_HandleA),
                "Stale handle should return false after owner stop");
        Require(g_Api->GetComponentByHandle(g_Api->User, g_PluginASiblingOwner, refs[1], g_HandleA) == nullptr,
                "Stale handle should return nullptr after owner stop");
        SDK::ComponentBucketViewPOD staleView{};
        Require(!g_Api->GetComponentBucketView(g_Api->User, g_PluginASiblingOwner, sceneId, g_HandleA, &staleView),
                "Stale BucketView should fail after owner stop");
    }

    pluginB.Stop();
    pluginASibling.Stop();
    services.Stop();
    std::cout << "[PASS] KiteM65HandleLookupBenchmarkTests\n";
    return 0;
}
