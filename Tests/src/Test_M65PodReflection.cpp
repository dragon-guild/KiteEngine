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

#include <Kite/BitStream.hpp>
#include <Kite/ComponentCodec.hpp>
#include <Kite/DataComponents.hpp>
#include <Kite/Entity.hpp>
#include <Kite/ExtensionDocument.hpp>
#include <Kite/Log.hpp>
#include <Kite/PluginRuntime.hpp>
#include <Kite/PluginSDK.hpp>
#include <Kite/PluginServices.hpp>
#include <Kite/PrefabComposer.hpp>
#include <Kite/PrefabSerializer.hpp>
#include <Kite/PropertyReflection.hpp>
#include <Kite/Scene.hpp>
#include <Kite/SceneComponentCodec.hpp>
#include <Kite/SceneReplicationManager.hpp>
#include <Kite/SceneSerializer.hpp>
#include <Kite/SceneTransactionHistory.hpp>

#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <iostream>
#include <string>

namespace {

using namespace Kite;

void Require(bool cond, const char* msg) {
    if (!cond) {
        std::cerr << "[FAIL] " << msg << "\n";
        std::exit(1);
    }
}

bool Near(float a, float b, float eps = 1e-4f) {
    return std::fabs(a - b) <= eps;
}

bool NearD(double a, double b, double eps = 1e-6) {
    return std::fabs(a - b) <= eps;
}

enum class SampleMode : std::int32_t {
    Idle = -5,
    Cruise = 10,
    Boost = 42
};

struct AllKindsPod {
    bool Flag = true;
    std::int32_t I32 = -12;
    std::int64_t I64 = -9000000000ll;
    std::uint32_t U32 = 77u;
    std::uint64_t U64 = 123456789012ull;
    float F32 = 3.5f;
    double F64 = 123.456789;
    float V2[2] = {1.0f, 2.0f};
    float V3[3] = {1.0f, 2.0f, 3.0f};
    float V4[4] = {1.0f, 2.0f, 3.0f, 4.0f};
    float Q[4] = {1.0f, 0.0f, 0.0f, 0.0f}; // w, x, y, z
    float C3[3] = {0.2f, 0.4f, 0.6f};
    float C4[4] = {0.1f, 0.3f, 0.5f, 1.0f};
    SampleMode Mode = SampleMode::Cruise;
    std::uint32_t Mask = 0x5Au;
    std::uint64_t TargetEntity = 0ull;
    char Asset[64] = "assets/default.kiteasset";
    char Label[32] = "hello";
};

static const SDK::EnumEntryPOD kSampleModeEntries[] = {
    {"Idle", static_cast<std::int64_t>(SampleMode::Idle)},
    {"Cruise", static_cast<std::int64_t>(SampleMode::Cruise)},
    {"Boost", static_cast<std::int64_t>(SampleMode::Boost)},
};

static SDK::PropertyFieldDescPOD MakeEnumField() {
    auto f = KITE_SDK_FIELD(AllKindsPod, Mode, "Mode", SDK::PropertyKind::Enum,
                            SDK::PropertyFlagBits::Default | SDK::PropertyFlagBits::Replicated);
    f.EnumEntries = kSampleModeEntries;
    f.EnumEntryCount = 3u;
    return f;
}

static const SDK::PropertyFieldDescPOD kAllKindsFields[] = {
    KITE_SDK_FIELD(AllKindsPod, Flag, "Flag", SDK::PropertyKind::Bool,
                   SDK::PropertyFlagBits::Default | SDK::PropertyFlagBits::Replicated),
    KITE_SDK_FIELD(AllKindsPod, I32, "I32", SDK::PropertyKind::Int32, SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(AllKindsPod, I64, "I64", SDK::PropertyKind::Int64, SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(AllKindsPod, U32, "U32", SDK::PropertyKind::UInt32, SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(AllKindsPod, U64, "U64", SDK::PropertyKind::UInt64, SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD_EX(AllKindsPod, F32, "F32", "Power", "Tuning", SDK::PropertyKind::Float,
                      SDK::PropertyFlagBits::Default | SDK::PropertyFlagBits::Replicated, 0.0f, 100.0f, 0.5f, true),
    KITE_SDK_FIELD(AllKindsPod, F64, "F64", SDK::PropertyKind::Double, SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(AllKindsPod, V2, "V2", SDK::PropertyKind::Vec2, SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(AllKindsPod, V3, "V3", SDK::PropertyKind::Vec3, SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(AllKindsPod, V4, "V4", SDK::PropertyKind::Vec4, SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(AllKindsPod, Q, "Q", SDK::PropertyKind::QuatWxyz, SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(AllKindsPod, C3, "C3", SDK::PropertyKind::Color3, SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(AllKindsPod, C4, "C4", SDK::PropertyKind::Color4, SDK::PropertyFlagBits::Default),
    MakeEnumField(),
    KITE_SDK_FIELD(AllKindsPod, Mask, "Mask", SDK::PropertyKind::Bitmask, SDK::PropertyFlagBits::Default),
    KITE_SDK_FIELD(AllKindsPod, TargetEntity, "TargetEntity", SDK::PropertyKind::EntityUUID,
                   SDK::PropertyFlagBits::Default | SDK::PropertyFlagBits::EntityRef),
    KITE_SDK_FIELD(AllKindsPod, Asset, "Asset", SDK::PropertyKind::AssetPath,
                   SDK::PropertyFlagBits::Default | SDK::PropertyFlagBits::AssetRef),
    KITE_SDK_FIELD(AllKindsPod, Label, "Label", SDK::PropertyKind::FixedUtf8,
                   SDK::PropertyFlagBits::Default | SDK::PropertyFlagBits::Replicated),
};

static const SDK::ComponentSchemaDescPOD kAllKindsSchema{
    sizeof(SDK::ComponentSchemaDescPOD),
    1u,
    static_cast<std::uint32_t>(sizeof(AllKindsPod)),
    static_cast<std::uint32_t>(sizeof(kAllKindsFields) / sizeof(kAllKindsFields[0])),
    kAllKindsFields
};

struct LegacyV1Pod {
    int Value = 42;
};

const SDK::RuntimeServices* g_Api = nullptr;
std::uint64_t g_Owner = 0u;
SDK::ComponentTypeHandle g_AllKindsHandle = SDK::kInvalidComponentTypeHandle;
int g_ValidateCalls = 0;

void* CreateAllKinds(void*, SDK::EntityRef, const char*, std::uint32_t) {
    return new AllKindsPod{};
}
void DestroyAllKinds(void*, void* p) {
    delete static_cast<AllKindsPod*>(p);
}
void ValidateAllKinds(void*, void* p) {
    auto* pod = static_cast<AllKindsPod*>(p);
    if (!pod) return;
    if (pod->F32 < 0.0f) pod->F32 = 0.0f;
    if (pod->F32 > 100.0f) pod->F32 = 100.0f;
    ++g_ValidateCalls;
}

void* CreateLegacy(void*, SDK::EntityRef, const char* bytes, std::uint32_t sz) {
    auto* p = new LegacyV1Pod{};
    if (bytes && sz > 0u) {
        p->Value = std::atoi(std::string(bytes, sz).c_str());
    }
    return p;
}
void DestroyLegacy(void*, void* p) { delete static_cast<LegacyV1Pod*>(p); }
bool SerializeLegacy(void*, const void* p, SDK::TextSink sink, void* user) {
    const std::string s = std::to_string(static_cast<const LegacyV1Pod*>(p)->Value);
    return sink(user, s.data(), static_cast<std::uint32_t>(s.size()));
}
void* CloneLegacy(void*, const void* src, SDK::EntityRef, const SDK::EntityRemap*, std::uint32_t) {
    return new LegacyV1Pod(*static_cast<const LegacyV1Pod*>(src));
}

inline constexpr char kPluginId[] = "test.pod";
inline constexpr char kModId[] = "TestPodRuntime";
inline constexpr const char* kAllKindsTypeId = "test.pod/AllKinds";
inline constexpr const char* kLegacyTypeId = "test.pod/LegacyV1";

const PluginRuntime::PluginDescriptor* GetDesc() noexcept {
    static const PluginRuntime::PluginDescriptor d{
        sizeof(PluginRuntime::PluginDescriptor),
        PluginRuntime::kPluginAbiVersion,
        kPluginId,
        kModId,
        KITE_PLUGIN_BUILD_CONFIGURATION,
        KITE_PLUGIN_SDK_FINGERPRINT,
        KITE_PLUGIN_TOOLCHAIN_FINGERPRINT
    };
    return &d;
}

bool StartPlugin(const PluginRuntime::PluginHostApi* host) noexcept {
    g_Api = static_cast<const SDK::RuntimeServices*>(
        host->get_service(host->user_data, SDK::RuntimeService, sizeof(SDK::RuntimeServices)));
    if (!g_Api) return false;
    g_Owner = host->owner_id;

    // Invalid schema checks MUST be rejected cleanly.
    {
        SDK::PropertyFieldDescPOD overlapFields[2] = {
            KITE_SDK_FIELD(AllKindsPod, I32, "A", SDK::PropertyKind::Int32, SDK::PropertyFlagBits::Default),
            KITE_SDK_FIELD(AllKindsPod, I32, "B", SDK::PropertyKind::Int32, SDK::PropertyFlagBits::Default),
        };
        SDK::ComponentSchemaDescPOD overlapSchema{sizeof(SDK::ComponentSchemaDescPOD), 1u, sizeof(AllKindsPod), 2u, overlapFields};
        SDK::ComponentType bad{};
        bad.StructSize = SDK::kComponentTypeV2Size;
        bad.TypeId = "test.pod/BadOverlap";
        bad.Schema = 1u;
        bad.Create = &CreateAllKinds;
        bad.Destroy = &DestroyAllKinds;
        bad.PropertySchema = &overlapSchema;
        if (g_Api->RegisterComponent(g_Api->User, g_Owner, &bad)) return false;
    }
    {
        SDK::PropertyFieldDescPOD badOffset = KITE_SDK_FIELD(AllKindsPod, I32, "A", SDK::PropertyKind::Int32, SDK::PropertyFlagBits::Default);
        badOffset.ByteOffset = static_cast<std::uint32_t>(sizeof(AllKindsPod));
        SDK::ComponentSchemaDescPOD badSchema{sizeof(SDK::ComponentSchemaDescPOD), 1u, sizeof(AllKindsPod), 1u, &badOffset};
        SDK::ComponentType bad{};
        bad.StructSize = SDK::kComponentTypeV2Size;
        bad.TypeId = "test.pod/BadOob";
        bad.Schema = 1u;
        bad.Create = &CreateAllKinds;
        bad.Destroy = &DestroyAllKinds;
        bad.PropertySchema = &badSchema;
        if (g_Api->RegisterComponent(g_Api->User, g_Owner, &bad)) return false;
    }
    {
        SDK::PropertyFieldDescPOD badAlign = KITE_SDK_FIELD(AllKindsPod, I32, "A", SDK::PropertyKind::Int32, SDK::PropertyFlagBits::Default);
        badAlign.ByteOffset = 1u;
        SDK::ComponentSchemaDescPOD badSchema{sizeof(SDK::ComponentSchemaDescPOD), 1u, sizeof(AllKindsPod), 1u, &badAlign};
        SDK::ComponentType bad{};
        bad.StructSize = SDK::kComponentTypeV2Size;
        bad.TypeId = "test.pod/BadAlign";
        bad.Schema = 1u;
        bad.Create = &CreateAllKinds;
        bad.Destroy = &DestroyAllKinds;
        bad.PropertySchema = &badSchema;
        if (g_Api->RegisterComponent(g_Api->User, g_Owner, &bad)) return false;
    }
    {
        SDK::PropertyFieldDescPOD nullName = KITE_SDK_FIELD(AllKindsPod, I32, nullptr, SDK::PropertyKind::Int32, SDK::PropertyFlagBits::Default);
        SDK::ComponentSchemaDescPOD badSchema{sizeof(SDK::ComponentSchemaDescPOD), 1u, sizeof(AllKindsPod), 1u, &nullName};
        SDK::ComponentType bad{};
        bad.StructSize = SDK::kComponentTypeV2Size;
        bad.TypeId = "test.pod/BadNullName";
        bad.Schema = 1u;
        bad.Create = &CreateAllKinds;
        bad.Destroy = &DestroyAllKinds;
        bad.PropertySchema = &badSchema;
        if (g_Api->RegisterComponent(g_Api->User, g_Owner, &bad)) return false;
    }

    // Valid schema-backed v2 registration (auto Serialize + auto Clone + PostDeserializeValidate).
    SDK::ComponentType t{};
    t.StructSize = SDK::kComponentTypeV2Size;
    t.TypeId = kAllKindsTypeId;
    t.Schema = 1u;
    t.Required = true;
    t.ContainsEntityReferences = true;
    t.Create = &CreateAllKinds;
    t.Destroy = &DestroyAllKinds;
    t.PropertySchema = &kAllKindsSchema;
    t.PostDeserializeValidate = &ValidateAllKinds;
    if (!g_Api->RegisterComponentEx(g_Api->User, g_Owner, &t, &g_AllKindsHandle)) return false;

    // Legacy v1 registration (PropertySchema == nullptr) must remain unaffected.
    SDK::ComponentType legacy{};
    legacy.StructSize = SDK::kComponentTypeV1Size;
    legacy.TypeId = kLegacyTypeId;
    legacy.Schema = 1u;
    legacy.Create = &CreateLegacy;
    legacy.Destroy = &DestroyLegacy;
    legacy.Serialize = &SerializeLegacy;
    legacy.Clone = &CloneLegacy;
    return g_Api->RegisterComponent(g_Api->User, g_Owner, &legacy);
}

void StopPlugin() noexcept {}

PluginRuntime::LoadRequest MakeReq(PluginServiceSession& services) {
    PluginRuntime::LoadRequest req{};
    req.Expected.PluginId = kPluginId;
    req.Expected.ModuleName = kModId;
    req.Expected.Product = Plugin::ProductKind::Runtime;
    req.Expected.Configuration = KITE_PLUGIN_BUILD_CONFIGURATION;
    req.Expected.SdkFingerprint = KITE_PLUGIN_SDK_FINGERPRINT;
    req.Expected.ToolchainFingerprint = KITE_PLUGIN_TOOLCHAIN_FINGERPRINT;
    services.Attach(req);
    return req;
}

std::size_t CountOccurrences(const std::string& haystack, const std::string& needle) {
    std::size_t count = 0u, pos = 0u;
    while ((pos = haystack.find(needle, pos)) != std::string::npos) {
        ++count;
        pos += needle.size();
    }
    return count;
}

} // namespace

int main() {
    Log::Init();
    std::string err;

    PluginRuntime::RegistrationRegistry registry;
    PluginServiceSession services(registry);
    Require(services.Bind(err), ("Bind failed: " + err).c_str());

    PluginRuntime::NativePlugin plugin;
    Require(plugin.LoadStatic(MakeReq(services), {&GetDesc, &StartPlugin, &StopPlugin}, registry, err),
            ("LoadStatic failed: " + err).c_str());

    const TypeDescriptor* desc = ReflectionRegistry::Get().FindType(kAllKindsTypeId);
    Require(desc != nullptr, "Host TypeDescriptor was not synthesized");
    Require(desc->Properties.size() == 18u, "Expected 18 reflected POD properties");
    Require(ComponentCodecRegistry::Get().FindCodec(kAllKindsTypeId) != nullptr,
            "Host IComponentCodec was not synthesized");
    Require(ReflectionRegistry::Get().FindType(kLegacyTypeId) == nullptr,
            "Legacy v1 component without PropertySchema should not synthesize TypeDescriptor");

    // 1. All 18 PropertyKind round-trip + single-copy .kitescene serialization + v1 parity.
    std::string serializedScene;
    std::uint64_t entityAUuid = 0u;
    std::uint64_t entityBUuid = 0u;
    {
        Scene scene;
        const std::uint64_t sceneId = scene.GetInstanceId();
        Entity entA = scene.CreateEntity("EntityA");
        Entity entB = scene.CreateEntity("EntityB");
        entityAUuid = static_cast<std::uint64_t>(entA.GetUUID());
        entityBUuid = static_cast<std::uint64_t>(entB.GetUUID());

        SDK::EntityRef refA{sceneId, entityAUuid};
        Require(g_Api->SetComponent(g_Api->User, g_Owner, refA, kAllKindsTypeId, "", 0u), "SetComponent AllKinds failed");
        Require(g_Api->SetComponent(g_Api->User, g_Owner, refA, kLegacyTypeId, "123", 3u), "SetComponent LegacyV1 failed");

        auto* pod = static_cast<AllKindsPod*>(g_Api->GetComponentByHandle(g_Api->User, g_Owner, refA, g_AllKindsHandle));
        Require(pod != nullptr, "GetComponentByHandle returned null");
        pod->Flag = false;
        pod->I32 = -42;
        pod->I64 = -77777777777ll;
        pod->U32 = 909u;
        pod->U64 = 987654321098ull;
        pod->F32 = 62.5f;
        pod->F64 = -987.654321;
        pod->V2[0] = 4.0f; pod->V2[1] = 5.0f;
        pod->V3[0] = 6.0f; pod->V3[1] = 7.0f; pod->V3[2] = 8.0f;
        pod->V4[0] = 9.0f; pod->V4[1] = 10.0f; pod->V4[2] = 11.0f; pod->V4[3] = 12.0f;
        pod->Q[0] = 0.70710678f; pod->Q[1] = 0.0f; pod->Q[2] = 0.70710678f; pod->Q[3] = 0.0f;
        pod->C3[0] = 0.9f; pod->C3[1] = 0.2f; pod->C3[2] = 0.1f;
        pod->C4[0] = 0.4f; pod->C4[1] = 0.5f; pod->C4[2] = 0.6f; pod->C4[3] = 0.7f;
        pod->Mode = SampleMode::Idle; // negative enum entry (-5)
        pod->Mask = 0xCAFEu;
        pod->TargetEntity = entityBUuid;
        std::strncpy(pod->Asset, "textures/paint \"red\".kiteasset", sizeof(pod->Asset) - 1);
        std::strncpy(pod->Label, "custom_label", sizeof(pod->Label) - 1);

        SceneSerializer serializer(&scene);
        serializedScene = serializer.SerializeToString();
        Require(!serializedScene.empty(), "SceneSerializer::SerializeToString failed");
        // Single-copy check: KitePlugin_<hex("test.pod/AllKinds")> must appear EXACTLY once.
        Require(CountOccurrences(serializedScene, "KitePlugin_746573742e706f642f416c6c4b696e6473:") == 1u,
                "Schema-reflected component must serialize exactly once in .kitescene");
        Require(CountOccurrences(serializedScene, "test.pod/AllKinds:") == 0u,
                "Schema-reflected component must not emit duplicate YAML section");
    }

    // Deserialize into a fresh scene and assert every single field matches.
    {
        Scene scene2;
        SceneSerializer serializer(&scene2);
        Require(serializer.DeserializeFromString(serializedScene), "DeserializeFromString failed");
        Entity entA = scene2.GetEntityByUUID(UUID(entityAUuid));
        Require(static_cast<bool>(entA), "Deserialized EntityA missing");
        SDK::EntityRef refA{scene2.GetInstanceId(), entityAUuid};
        auto* pod = static_cast<AllKindsPod*>(g_Api->GetComponentByHandle(g_Api->User, g_Owner, refA, g_AllKindsHandle));
        Require(pod != nullptr, "Deserialized AllKinds missing");
        Require(!pod->Flag, "Bool mismatch");
        Require(pod->I32 == -42 && pod->I64 == -77777777777ll, "Signed int mismatch");
        Require(pod->U32 == 909u && pod->U64 == 987654321098ull, "Unsigned int mismatch");
        Require(Near(pod->F32, 62.5f) && NearD(pod->F64, -987.654321), "Float/Double mismatch");
        Require(Near(pod->V2[0], 4.0f) && Near(pod->V2[1], 5.0f), "Vec2 mismatch");
        Require(Near(pod->V3[0], 6.0f) && Near(pod->V3[1], 7.0f) && Near(pod->V3[2], 8.0f), "Vec3 mismatch");
        Require(Near(pod->V4[3], 12.0f), "Vec4 mismatch");
        Require(Near(pod->Q[0], 0.70710678f) && Near(pod->Q[2], 0.70710678f), "QuatWxyz mismatch");
        Require(Near(pod->C3[0], 0.9f) && Near(pod->C4[3], 0.7f), "Color3/4 mismatch");
        Require(pod->Mode == SampleMode::Idle, "Signed non-contiguous Enum mismatch");
        Require(pod->Mask == 0xCAFEu, "Bitmask mismatch");
        Require(pod->TargetEntity == entityBUuid, "EntityUUID mismatch");
        Require(std::string(pod->Asset) == "textures/paint \"red\".kiteasset", "AssetPath quoted string mismatch");
        Require(std::string(pod->Label) == "custom_label", "FixedUtf8 mismatch");

        auto* leg = static_cast<LegacyV1Pod*>(g_Api->GetComponent(g_Api->User, g_Owner, refA, kLegacyTypeId));
        Require(leg && leg->Value == 123, "Legacy v1 parity round-trip mismatch");

        // 2. Unknown-key tolerance, missing-key default fallback, and PostDeserializeValidate clamping.
        const std::string partialPayload = "F32: 999.0\nUnknownFutureKey: 12345\n";
        const int prevValidates = g_ValidateCalls;
        Require(g_Api->SetComponent(g_Api->User, g_Owner, refA, kAllKindsTypeId,
                                    partialPayload.data(), static_cast<std::uint32_t>(partialPayload.size())),
                "Partial payload with unknown key failed");
        pod = static_cast<AllKindsPod*>(g_Api->GetComponentByHandle(g_Api->User, g_Owner, refA, g_AllKindsHandle));
        Require(pod && Near(pod->F32, 100.0f), "PostDeserializeValidate did not clamp F32 to 100.0");
        Require(pod->I32 == -12 && std::string(pod->Label) == "hello", "Missing keys did not preserve defaults");
        Require(g_ValidateCalls > prevValidates, "PostDeserializeValidate was not invoked");

        // 3. Auto Clone EntityUUID remapping.
        Entity entC = scene2.CreateEntity("EntityC");
        Entity entD = scene2.CreateEntity("EntityD");
        pod->TargetEntity = entityBUuid;
        std::unordered_map<std::uint64_t, std::uint64_t> remap{{entityBUuid, static_cast<std::uint64_t>(entD.GetUUID())}};
        const int beforeCloneValidate = g_ValidateCalls;
        Require(scene2.CopyExtensions(entC, entA, remap), "Auto Clone CopyExtensions failed");
        SDK::EntityRef refC{scene2.GetInstanceId(), static_cast<std::uint64_t>(entC.GetUUID())};
        auto* cloned = static_cast<AllKindsPod*>(g_Api->GetComponentByHandle(g_Api->User, g_Owner, refC, g_AllKindsHandle));
        Require(cloned && cloned->TargetEntity == static_cast<std::uint64_t>(entD.GetUUID()),
                "Auto Clone did not remap EntityUUID field");
        Require(g_ValidateCalls > beforeCloneValidate, "Auto Clone did not invoke PostDeserializeValidate");

        // 4. SceneTransactionHistory Undo/Redo & coalescing.
        SceneTransactionHistory history;
        Require(history.BeginEntityTransaction(scene2, entA, "Edit F32", "pod.f32"), "BeginEntityTransaction failed");
        pod->F32 = 25.0f;
        Require(history.CommitTransaction(scene2, nullptr, nullptr, true), "CommitTransaction 1 failed");
        Require(history.BeginEntityTransaction(scene2, entA, "Edit F32", "pod.f32"), "BeginEntityTransaction 2 failed");
        pod->F32 = 40.0f;
        Require(history.CommitTransaction(scene2, nullptr, nullptr, true), "CommitTransaction 2 (coalesce) failed");
        Require(history.GetUndoCount() == 1u, "Coalesced transactions should collapse into 1 undo entry");
        Require(history.Undo(scene2), "Undo failed");
        pod = static_cast<AllKindsPod*>(g_Api->GetComponentByHandle(g_Api->User, g_Owner, refA, g_AllKindsHandle));
        Require(pod && Near(pod->F32, 100.0f), "Undo did not restore F32=100.0");
        Require(history.Redo(scene2), "Redo failed");
        pod = static_cast<AllKindsPod*>(g_Api->GetComponentByHandle(g_Api->User, g_Owner, refA, g_AllKindsHandle));
        Require(pod && Near(pod->F32, 40.0f), "Redo did not restore F32=40.0");

        // 5. Prefab capture, variant PropertyOverride, ComputeInstanceDelta, RevertProperty.
        const auto tmpDir = std::filesystem::temp_directory_path() / "kite_m65_pod_reflection";
        std::filesystem::create_directories(tmpDir);
        const auto basePrefabPath = tmpDir / "BasePod.kiteasset";
        Require(PrefabSerializer::Serialize(basePrefabPath, entA), "PrefabSerializer::Serialize failed");

        PrefabDocument baseDoc = PrefabSerializer::LoadPrefabDocument(basePrefabPath);
        Require(baseDoc.IsValid, "Loaded base prefab invalid");
        const auto itComp = baseDoc.RootNode.Components.find(kAllKindsTypeId);
        Require(itComp != baseDoc.RootNode.Components.end(), "Base prefab missing schema component property tree");
        // Verify no duplicate ExtensionDocument stored in PassiveSections.
        for (const auto& sec : baseDoc.RootNode.PassiveSections) {
            ExtensionDocument extDoc;
            Require(!(ParseExtensionDocument(sec.SectionName, sec.Lines, extDoc) && extDoc.TypeId == kAllKindsTypeId),
                    "Schema-reflected component must not be duplicated in Prefab PassiveSections");
        }

        PrefabDocument variantDoc;
        variantDoc.SchemaVersion = 1;
        variantDoc.IsValid = true;
        variantDoc.Name = "VariantPod";
        variantDoc.SourcePath = tmpDir / "VariantPod.kiteasset";
        variantDoc.BasePrefabUUID = baseDoc.RootNode.NodeUUID;
        variantDoc.BasePrefabRef = basePrefabPath.generic_string();
        PrefabPropertyOverride ov;
        ov.TargetNodeUUID = baseDoc.RootNode.NodeUUID;
        ov.ComponentName = kAllKindsTypeId;
        ov.PropertyPath = "F32";
        ov.Value = PropertyValue::FromFloat(73.5f);
        variantDoc.PropertyOverrides.push_back(ov);
        Require(PrefabSerializer::SavePrefabDocument(variantDoc.SourcePath, variantDoc),
                "SavePrefabDocument variant failed");

        std::string instErr;
        Entity inst = PrefabSerializer::InstantiateDocument(variantDoc, &scene2, nullptr, glm::vec3(0.0f), nullptr, false, true, &instErr);
        Require(static_cast<bool>(inst), ("InstantiateDocument variant failed: " + instErr).c_str());
        SDK::EntityRef refInst{scene2.GetInstanceId(), static_cast<std::uint64_t>(inst.GetUUID())};
        auto* instPod = static_cast<AllKindsPod*>(g_Api->GetComponentByHandle(g_Api->User, g_Owner, refInst, g_AllKindsHandle));
        Require(instPod && Near(instPod->F32, 73.5f), "Prefab variant PropertyOverride did not apply");

        instPod->F32 = 88.0f;
        PrefabInstanceComponent delta;
        Require(PrefabComposer::ComputeInstanceDelta(inst, delta), "ComputeInstanceDelta failed");
        Require(!delta.PropertyOverrides.empty(), "ComputeInstanceDelta should report F32 override");

        Require(PrefabComposer::RevertProperty(inst, kAllKindsTypeId, "F32"), "RevertProperty failed");
        instPod = static_cast<AllKindsPod*>(g_Api->GetComponentByHandle(g_Api->User, g_Owner, refInst, g_AllKindsHandle));
        Require(instPod && Near(instPod->F32, 73.5f), "RevertProperty did not restore variant F32=73.5");

        std::error_code ec;
        std::filesystem::remove_all(tmpDir, ec);
    }

    // 6. M63 ReflectedComponentDelta generic bitmask sync.
    {
        Scene serverScene, clientScene;
        Entity sEnt = serverScene.CreateEntity("RepServer");
        Entity cEnt = clientScene.CreateEntity("RepClient");
        auto& sId = sEnt.AddComponent<NetworkIdentityComponent>();
        auto& cId = cEnt.AddComponent<NetworkIdentityComponent>();
        sId.NetId = 777u;
        cId.NetId = 777u;

        SceneReplicationManager serverRep, clientRep;
        serverRep.EnsureNetId(serverScene, static_cast<entt::entity>(sEnt));
        clientRep.EnsureNetId(clientScene, static_cast<entt::entity>(cEnt));

        SDK::EntityRef sRef{serverScene.GetInstanceId(), static_cast<std::uint64_t>(sEnt.GetUUID())};
        Require(g_Api->SetComponent(g_Api->User, g_Owner, sRef, kAllKindsTypeId, "", 0u), "Server SetComponent failed");
        auto* sPod = static_cast<AllKindsPod*>(g_Api->GetComponentByHandle(g_Api->User, g_Owner, sRef, g_AllKindsHandle));
        sPod->F32 = 55.0f;
        sPod->I32 = 999; // NOT replicated
        sPod->Mode = SampleMode::Boost;
        std::strncpy(sPod->Label, "synced", sizeof(sPod->Label) - 1);

        auto pkt1 = serverRep.BuildReflectedComponentDeltaPacket(serverScene, 777u, *desc, 1u, true, 2u);
        Require(!pkt1.empty(), "Initial ReflectedComponentDelta packet empty");
        Require(clientRep.HandlePacket(clientScene, 1u, pkt1.data(), pkt1.size(), 1u, 0.016),
                "Client HandlePacket(ReflectedComponentDelta) failed");

        SDK::EntityRef cRef{clientScene.GetInstanceId(), static_cast<std::uint64_t>(cEnt.GetUUID())};
        auto* cPod = static_cast<AllKindsPod*>(g_Api->GetComponentByHandle(g_Api->User, g_Owner, cRef, g_AllKindsHandle));
        Require(cPod != nullptr, "Client component not emplaced on replication");
        Require(Near(cPod->F32, 55.0f) && cPod->Mode == SampleMode::Boost && std::string(cPod->Label) == "synced",
                "Replicated fields mismatch on client");
        Require(cPod->I32 == -12, "Non-replicated field must NOT be overwritten on client");

        // Simulate ack so server baseline advances; unchanged delta must emit 0 bytes.
        BitWriter ack(24u);
        ack.WriteUInt8(static_cast<std::uint8_t>(ReplicationPacketKind::SnapshotAck));
        ack.WriteUInt64(777u);
        ack.WriteUInt32(1u);
        Require(serverRep.HandlePacket(serverScene, 2u, ack.GetBuffer().data(), ack.GetByteCount(), 2u, 0.032),
                "Server HandlePacket(SnapshotAck) failed");
        Require(serverRep.BuildReflectedComponentDeltaPacket(serverScene, 777u, *desc, 2u, false, 2u).empty(),
                "Unchanged reflected component should emit 0 bytes");

        // Mutate only F32 beyond range; verify PostDeserializeValidate clamps on client.
        sPod->F32 = 250.0f;
        auto pkt2 = serverRep.BuildReflectedComponentDeltaPacket(serverScene, 777u, *desc, 3u, false, 2u);
        Require(!pkt2.empty() && pkt2.size() < pkt1.size(), "Delta packet should be smaller than full packet");
        Require(clientRep.HandlePacket(clientScene, 1u, pkt2.data(), pkt2.size(), 3u, 0.048),
                "Client HandlePacket(delta 2) failed");
        cPod = static_cast<AllKindsPod*>(g_Api->GetComponentByHandle(g_Api->User, g_Owner, cRef, g_AllKindsHandle));
        Require(cPod && Near(cPod->F32, 100.0f), "Client PostDeserializeValidate did not clamp replicated F32");
    }

    // 7. StopOwner teardown cleans up ReflectionRegistry & ComponentCodecRegistry cleanly.
    plugin.Stop();
    Require(ReflectionRegistry::Get().FindType(kAllKindsTypeId) == nullptr,
            "ReflectionRegistry entry leaked after plugin.Stop()");
    Require(ComponentCodecRegistry::Get().FindCodec(kAllKindsTypeId) == nullptr,
            "ComponentCodecRegistry entry leaked after plugin.Stop()");

    services.Stop();
    std::cout << "[PASS] KiteM65PodReflectionTests\n";
    return 0;
}
