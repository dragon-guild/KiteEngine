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

#include <Kite/AnimationResources.hpp>
#include <Kite/AnimationAssetCodec.hpp>
#include <Kite/AnimationMontage.hpp>
#include <Kite/CompiledControllerProgram.hpp>
#include <Kite/FileSystem.hpp>
#include <Kite/Path.hpp>
#include <Kite/PoseSearchDatabase.hpp>
#include <Kite/PoseSearchInteraction.hpp>
#include <Kite/QuantizedAnimationClip.hpp>
#include <Kite/RigGraph.hpp>
#include <Kite/SkeletalMeshLOD.hpp>
#include <algorithm>
#include <cctype>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <mutex>
#include <sstream>
#include <thread>
#include <unordered_map>

namespace Kite {
namespace {
bool IsExternalAssetRef(const std::string& ref) {
    return !ref.empty() && !ref.starts_with("inline:") && !ref.starts_with("procedural://");
}

std::string NormalizeExtensionLower(const std::string& path) {
    std::string ext = PathToUtf8(PathFromUtf8(path).extension());
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return ext;
}

bool IsNativeKiteAssetPath(const std::string& path) {
    return NormalizeExtensionLower(path) == ".kiteasset";
}

uint64_t MixRevisionHash(uint64_t h, uint64_t v) {
    h ^= v + 0x9e3779b97f4a7c15ULL + (h << 6) + (h >> 2);
    return h;
}

uint64_t ComputePersistentFileRevision(const std::string& resolvedPath) {
    if (resolvedPath.empty()) return 0;
    const auto st = FileSystem::StatFile(PathFromUtf8(resolvedPath));
    if (!st.Exists) return 0;
    uint64_t h = 14695981039346656037ULL;
    h = MixRevisionHash(h, st.Size);
    h = MixRevisionHash(h, static_cast<uint64_t>(st.LastWriteTicks));
    h = MixRevisionHash(h, st.WriteRevision);
    return h == 0 ? 1 : h;
}

bool FileHasKTDCMagic(const std::string& resolvedPath) {
    std::error_code ec;
    std::ifstream in(std::filesystem::u8path(resolvedPath), std::ios::binary);
    if (!in.is_open()) return false;
    char magic[4] = {};
    in.read(magic, 4);
    return in.gcount() == 4 && std::memcmp(magic, "KTDC", 4) == 0;
}

std::string NormalizePathKey(std::string s) {
    std::replace(s.begin(), s.end(), '\\', '/');
#ifdef _WIN32
    std::transform(s.begin(), s.end(), s.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
#endif
    return s;
}

uint64_t HashStringFNV1a(const std::string& s) {
    uint64_t h = 14695981039346656037ULL;
    for (unsigned char c : s) {
        h ^= static_cast<uint64_t>(c);
        h *= 1099511628211ULL;
    }
    return h;
}

std::filesystem::path ResolveClipDiskCachePath(const std::string& resolvedPath,
                                               uint64_t persistentRev,
                                               const std::string& rigSignature) {
    if (resolvedPath.empty() || persistentRev == 0) return {};
    const std::filesystem::path& assetDirRaw = FileSystem::GetAssetDirectory();
    if (assetDirRaw.empty()) return {};

    std::error_code ec;
    std::filesystem::path assetDir = std::filesystem::weakly_canonical(assetDirRaw, ec);
    if (ec) { ec.clear(); assetDir = std::filesystem::absolute(assetDirRaw, ec).lexically_normal(); }
    if (ec || !assetDir.has_parent_path()) return {};

    std::filesystem::path filePath = std::filesystem::weakly_canonical(std::filesystem::u8path(resolvedPath), ec);
    if (ec) { ec.clear(); filePath = std::filesystem::absolute(std::filesystem::u8path(resolvedPath), ec).lexically_normal(); }
    if (ec) return {};

    std::string dirKey = NormalizePathKey(PathToUtf8(assetDir));
    if (!dirKey.empty() && dirKey.back() != '/') dirKey.push_back('/');
    const std::string fileKey = NormalizePathKey(PathToUtf8(filePath));
    if (fileKey.size() <= dirKey.size() || fileKey.compare(0, dirKey.size(), dirKey) != 0) {
        return {};
    }

    const std::string relKey = fileKey.substr(dirKey.size());
    const uint64_t pathHash = HashStringFNV1a(relKey);
    std::ostringstream oss;
    oss << std::hex << std::setfill('0')
        << std::setw(16) << pathHash << '_'
        << std::setw(16) << persistentRev << '_'
        << (rigSignature.empty() ? "nosig" : rigSignature)
        << ".ktdc";
    return assetDir.parent_path() / "Intermediate" / "AnimCache" / oss.str();
}

void WriteBytesAtomicBestEffort(const std::filesystem::path& targetPath, const std::vector<uint8_t>& bytes) {
    if (targetPath.empty() || bytes.empty()) return;
    std::error_code ec;
    std::filesystem::create_directories(targetPath.parent_path(), ec);
    if (ec) return;

    const size_t tidHash = std::hash<std::thread::id>{}(std::this_thread::get_id());
    std::filesystem::path tmpPath = targetPath;
    tmpPath += ".tmp." + std::to_string(tidHash);
    {
        std::ofstream out(tmpPath, std::ios::binary | std::ios::trunc);
        if (!out.is_open()) return;
        out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        if (!out.good()) {
            out.close();
            std::filesystem::remove(tmpPath, ec);
            return;
        }
    }
    std::filesystem::rename(tmpPath, targetPath, ec);
    if (ec) {
        std::filesystem::remove(tmpPath, ec);
    }
}

uint64_t ComputeFileRevisionTag(const std::string& resolvedPath) {
    if (resolvedPath.empty()) return 0;
    const auto st = FileSystem::StatFile(PathFromUtf8(resolvedPath));
    if (!st.Exists) return 0;
    uint64_t h = 14695981039346656037ULL;
    h = MixRevisionHash(h, FileSystem::GetSourceGeneration());
    h = MixRevisionHash(h, st.Size);
    h = MixRevisionHash(h, static_cast<uint64_t>(st.LastWriteTicks));
    h = MixRevisionHash(h, st.WriteRevision);
    return h == 0 ? 1 : h;
}

struct ResourceKey2 {
    std::string PathKey;
    uint64_t Revision = 0;

    bool operator==(const ResourceKey2& other) const {
        return Revision == other.Revision && PathKey == other.PathKey;
    }
};

struct ResourceKey2Hash {
    size_t operator()(const ResourceKey2& k) const {
        return std::hash<std::string>{}(k.PathKey) ^ (k.Revision * 1099511628211ULL);
    }
};

struct ResourceKey3 {
    std::string AssetKey;
    uint64_t Revision = 0;
    std::string RigSignature;

    bool operator==(const ResourceKey3& other) const {
        return Revision == other.Revision && AssetKey == other.AssetKey && RigSignature == other.RigSignature;
    }
};

struct ResourceKey3Hash {
    size_t operator()(const ResourceKey3& k) const {
        const size_t h1 = std::hash<std::string>{}(k.AssetKey);
        const size_t h2 = std::hash<uint64_t>{}(k.Revision);
        const size_t h3 = std::hash<std::string>{}(k.RigSignature);
        return h1 ^ (h2 * 1099511628211ULL) ^ (h3 * 14695981039346656037ULL);
    }
};

struct AnimationResourceStorage {
    std::mutex Mutex;
    std::unordered_map<ResourceKey2, std::weak_ptr<const Skeleton>, ResourceKey2Hash> Skeletons;
    std::unordered_map<ResourceKey3, std::weak_ptr<const AnimationClip>, ResourceKey3Hash> Clips;
    std::unordered_map<ResourceKey2, std::weak_ptr<const SkeletalMesh>, ResourceKey2Hash> Meshes;
    std::unordered_map<ResourceKey3, std::weak_ptr<const CompiledControllerProgram>, ResourceKey3Hash> Programs;
    std::unordered_map<ResourceKey3, std::weak_ptr<const CompiledControllerProgram>, ResourceKey3Hash> ProgramsByFile;
    std::unordered_map<ResourceKey3, std::weak_ptr<const CompiledMontage>, ResourceKey3Hash> Montages;
    std::unordered_map<ResourceKey3, std::weak_ptr<const PoseSearchDatabase>, ResourceKey3Hash> PoseDatabases;
    std::unordered_map<ResourceKey3, std::shared_ptr<const PoseSearchNormalizationSet>, ResourceKey3Hash> PoseNormSets;
    std::unordered_map<ResourceKey2, std::shared_ptr<const PoseSearchInteractionDatabase>, ResourceKey2Hash> PoseInteractionDbs;
    std::unordered_map<ResourceKey2, std::weak_ptr<const ChooserTable>, ResourceKey2Hash> ChooserTables;
    std::unordered_map<ResourceKey3, std::weak_ptr<const RigGraphProgram>, ResourceKey3Hash> RigGraphs;
};

AnimationResourceStorage& GetResourceStorage() {
    static AnimationResourceStorage s_Storage;
    return s_Storage;
}

template <typename MapT>
size_t CountAndPruneMap(MapT& entries) {
    size_t liveCount = 0;
    for (auto it = entries.begin(); it != entries.end();) {
        if (it->second.expired()) {
            it = entries.erase(it);
        } else {
            ++liveCount;
            ++it;
        }
    }
    return liveCount;
}
} // namespace

AnimationResourceCache& AnimationResourceCache::Get() {
    static AnimationResourceCache s_Instance;
    return s_Instance;
}

std::shared_ptr<const Skeleton> AnimationResourceCache::FindSkeleton(const std::string& pathKey, uint64_t revision) const {
    if (pathKey.empty() || revision == 0) return nullptr;
    const std::string normKey = NormalizePathKey(pathKey);
    auto& storage = GetResourceStorage();
    std::lock_guard<std::mutex> lock(storage.Mutex);
    auto it = storage.Skeletons.find({ normKey, revision });
    if (it == storage.Skeletons.end()) return nullptr;
    auto locked = it->second.lock();
    if (!locked) { storage.Skeletons.erase(it); return nullptr; }
    return locked;
}

void AnimationResourceCache::StoreSkeleton(const std::string& pathKey, uint64_t revision, const std::shared_ptr<const Skeleton>& skeleton) {
    if (pathKey.empty() || revision == 0 || !skeleton) return;
    const std::string normKey = NormalizePathKey(pathKey);
    auto& storage = GetResourceStorage();
    std::lock_guard<std::mutex> lock(storage.Mutex);
    storage.Skeletons[{ normKey, revision }] = skeleton;
}

std::shared_ptr<const AnimationClip> AnimationResourceCache::FindClip(const std::string& pathKey,
                                                                      uint64_t revision,
                                                                      const std::string& rigSignature) const {
    if (pathKey.empty() || revision == 0) return nullptr;
    const std::string normKey = NormalizePathKey(pathKey);
    auto& storage = GetResourceStorage();
    std::lock_guard<std::mutex> lock(storage.Mutex);
    auto it = storage.Clips.find({ normKey, revision, rigSignature });
    if (it == storage.Clips.end()) return nullptr;
    auto locked = it->second.lock();
    if (!locked) { storage.Clips.erase(it); return nullptr; }
    return locked;
}

void AnimationResourceCache::StoreClip(const std::string& pathKey,
                                       uint64_t revision,
                                       const std::string& rigSignature,
                                       const std::shared_ptr<const AnimationClip>& clip) {
    if (pathKey.empty() || revision == 0 || !clip) return;
    const std::string normKey = NormalizePathKey(pathKey);
    auto& storage = GetResourceStorage();
    std::lock_guard<std::mutex> lock(storage.Mutex);
    storage.Clips[{ normKey, revision, rigSignature }] = clip;
}

std::shared_ptr<const SkeletalMesh> AnimationResourceCache::FindMesh(const std::string& pathKey, uint64_t revision) const {
    if (pathKey.empty() || revision == 0) return nullptr;
    const std::string normKey = NormalizePathKey(pathKey);
    auto& storage = GetResourceStorage();
    std::lock_guard<std::mutex> lock(storage.Mutex);
    auto it = storage.Meshes.find({ normKey, revision });
    if (it == storage.Meshes.end()) return nullptr;
    auto locked = it->second.lock();
    if (!locked) { storage.Meshes.erase(it); return nullptr; }
    return locked;
}

void AnimationResourceCache::StoreMesh(const std::string& pathKey, uint64_t revision, const std::shared_ptr<const SkeletalMesh>& mesh) {
    if (pathKey.empty() || revision == 0 || !mesh) return;
    const std::string normKey = NormalizePathKey(pathKey);
    auto& storage = GetResourceStorage();
    std::lock_guard<std::mutex> lock(storage.Mutex);
    storage.Meshes[{ normKey, revision }] = mesh;
}

std::shared_ptr<const CompiledControllerProgram> AnimationResourceCache::FindProgram(const std::string& assetKey,
                                                                                     uint64_t semanticRevision,
                                                                                     const std::string& rigSignature) const {
    if (assetKey.empty()) return nullptr;
    const std::string normKey = NormalizePathKey(assetKey);
    auto& storage = GetResourceStorage();
    std::lock_guard<std::mutex> lock(storage.Mutex);
    auto it = storage.Programs.find({ normKey, semanticRevision, rigSignature });
    if (it == storage.Programs.end()) return nullptr;
    auto locked = it->second.lock();
    if (!locked) { storage.Programs.erase(it); return nullptr; }
    return locked;
}

void AnimationResourceCache::StoreProgram(const std::string& assetKey,
                                          uint64_t semanticRevision,
                                          const std::string& rigSignature,
                                          const std::shared_ptr<const CompiledControllerProgram>& program) {
    if (assetKey.empty() || !program) return;
    const std::string normKey = NormalizePathKey(assetKey);
    auto& storage = GetResourceStorage();
    std::lock_guard<std::mutex> lock(storage.Mutex);
    storage.Programs[{ normKey, semanticRevision, rigSignature }] = program;
}

std::shared_ptr<const CompiledControllerProgram> AnimationResourceCache::FindProgramByFileRevision(
    const std::string& pathKey, uint64_t fileRevision, const std::string& rigSignature) const {
    if (pathKey.empty() || fileRevision == 0) return nullptr;
    const std::string normKey = NormalizePathKey(pathKey);
    auto& storage = GetResourceStorage();
    std::lock_guard<std::mutex> lock(storage.Mutex);
    auto it = storage.ProgramsByFile.find({ normKey, fileRevision, rigSignature });
    if (it == storage.ProgramsByFile.end()) return nullptr;
    auto locked = it->second.lock();
    if (!locked) { storage.ProgramsByFile.erase(it); return nullptr; }
    return locked;
}

void AnimationResourceCache::StoreProgramByFileRevision(
    const std::string& pathKey,
    uint64_t fileRevision,
    const std::string& rigSignature,
    const std::shared_ptr<const CompiledControllerProgram>& program) {
    if (pathKey.empty() || fileRevision == 0 || !program) return;
    const std::string normKey = NormalizePathKey(pathKey);
    auto& storage = GetResourceStorage();
    std::lock_guard<std::mutex> lock(storage.Mutex);
    storage.ProgramsByFile[{ normKey, fileRevision, rigSignature }] = program;
}

std::shared_ptr<const CompiledMontage> AnimationResourceCache::FindMontage(
    const std::string& pathKey, uint64_t revision, const std::string& rigSignature) const {
    if (pathKey.empty() || revision == 0) return nullptr;
    const std::string normKey = NormalizePathKey(pathKey);
    auto& storage = GetResourceStorage();
    std::lock_guard<std::mutex> lock(storage.Mutex);
    auto it = storage.Montages.find({ normKey, revision, rigSignature });
    if (it == storage.Montages.end()) return nullptr;
    auto locked = it->second.lock();
    if (!locked) { storage.Montages.erase(it); return nullptr; }
    return locked;
}

void AnimationResourceCache::StoreMontage(
    const std::string& pathKey,
    uint64_t revision,
    const std::string& rigSignature,
    const std::shared_ptr<const CompiledMontage>& montage) {
    if (pathKey.empty() || revision == 0 || !montage) return;
    const std::string normKey = NormalizePathKey(pathKey);
    auto& storage = GetResourceStorage();
    std::lock_guard<std::mutex> lock(storage.Mutex);
    storage.Montages[{ normKey, revision, rigSignature }] = montage;
}

std::shared_ptr<const PoseSearchDatabase> AnimationResourceCache::FindPoseDatabase(
    const std::string& pathKey, uint64_t revision, const std::string& rigSignature) const {
    if (pathKey.empty() || revision == 0) return nullptr;
    const std::string normKey = NormalizePathKey(pathKey);
    auto& storage = GetResourceStorage();
    std::lock_guard<std::mutex> lock(storage.Mutex);
    auto it = storage.PoseDatabases.find({ normKey, revision, rigSignature });
    if (it == storage.PoseDatabases.end()) return nullptr;
    auto locked = it->second.lock();
    if (!locked) { storage.PoseDatabases.erase(it); return nullptr; }
    return locked;
}

void AnimationResourceCache::StorePoseDatabase(const std::string& pathKey,
                                               uint64_t revision,
                                               const std::string& rigSignature,
                                               const std::shared_ptr<const PoseSearchDatabase>& db) {
    if (pathKey.empty() || revision == 0 || !db) return;
    const std::string normKey = NormalizePathKey(pathKey);
    auto& storage = GetResourceStorage();
    std::lock_guard<std::mutex> lock(storage.Mutex);
    storage.PoseDatabases[{ normKey, revision, rigSignature }] = db;
}

std::shared_ptr<const ChooserTable> AnimationResourceCache::FindChooserTable(
    const std::string& pathKey, uint64_t revision) const {
    if (pathKey.empty() || revision == 0) return nullptr;
    const std::string normKey = NormalizePathKey(pathKey);
    auto& storage = GetResourceStorage();
    std::lock_guard<std::mutex> lock(storage.Mutex);
    auto it = storage.ChooserTables.find({ normKey, revision });
    if (it == storage.ChooserTables.end()) return nullptr;
    auto locked = it->second.lock();
    if (!locked) { storage.ChooserTables.erase(it); return nullptr; }
    return locked;
}

void AnimationResourceCache::StoreChooserTable(const std::string& pathKey,
                                               uint64_t revision,
                                               const std::shared_ptr<const ChooserTable>& table) {
    if (pathKey.empty() || revision == 0 || !table) return;
    const std::string normKey = NormalizePathKey(pathKey);
    auto& storage = GetResourceStorage();
    std::lock_guard<std::mutex> lock(storage.Mutex);
    storage.ChooserTables[{ normKey, revision }] = table;
}

std::shared_ptr<const RigGraphProgram> AnimationResourceCache::FindRigGraph(
    const std::string& pathKey, uint64_t revision, const std::string& rigSignature) const {
    if (pathKey.empty() || revision == 0) return nullptr;
    const std::string normKey = NormalizePathKey(pathKey);
    auto& storage = GetResourceStorage();
    std::lock_guard<std::mutex> lock(storage.Mutex);
    auto it = storage.RigGraphs.find({ normKey, revision, rigSignature });
    if (it == storage.RigGraphs.end()) return nullptr;
    auto locked = it->second.lock();
    if (!locked) { storage.RigGraphs.erase(it); return nullptr; }
    return locked;
}

void AnimationResourceCache::StoreRigGraph(const std::string& pathKey,
                                           uint64_t revision,
                                           const std::string& rigSignature,
                                           const std::shared_ptr<const RigGraphProgram>& program) {
    if (pathKey.empty() || revision == 0 || !program) return;
    const std::string normKey = NormalizePathKey(pathKey);
    auto& storage = GetResourceStorage();
    std::lock_guard<std::mutex> lock(storage.Mutex);
    storage.RigGraphs[{ normKey, revision, rigSignature }] = program;
}

void AnimationResourceCache::Clear() {
    auto& storage = GetResourceStorage();
    std::lock_guard<std::mutex> lock(storage.Mutex);
    storage.Skeletons.clear();
    storage.Clips.clear();
    storage.Meshes.clear();
    storage.Programs.clear();
    storage.ProgramsByFile.clear();
    storage.Montages.clear();
    storage.PoseDatabases.clear();
    storage.PoseNormSets.clear();
    storage.PoseInteractionDbs.clear();
    storage.ChooserTables.clear();
    storage.RigGraphs.clear();
}

size_t AnimationResourceCache::GetCachedCount() const {
    auto& storage = GetResourceStorage();
    std::lock_guard<std::mutex> lock(storage.Mutex);
    return CountAndPruneMap(storage.Skeletons) +
           CountAndPruneMap(storage.Clips) +
           CountAndPruneMap(storage.Meshes) +
           CountAndPruneMap(storage.Programs) +
           CountAndPruneMap(storage.ProgramsByFile) +
           CountAndPruneMap(storage.Montages) +
           CountAndPruneMap(storage.PoseDatabases) +
           CountAndPruneMap(storage.ChooserTables) +
           CountAndPruneMap(storage.RigGraphs);
}

void EnumerateSkeletalMeshDependencies(const SkeletalMeshDefinition& def, std::vector<AnimationDependencyEdge>& outEdges) {
    outEdges.clear();
    if (IsExternalAssetRef(def.SkeletonRef)) {
        outEdges.push_back({ "skeletonRef", def.SkeletonRef, AnimationDependencyKind::Skeleton, true });
    }
    if (IsExternalAssetRef(def.GeometryRef)) {
        outEdges.push_back({ "geometryRef", def.GeometryRef, AnimationDependencyKind::SkeletalGeometry, true });
    }
    for (size_t i = 0; i < def.MaterialSlots.size(); ++i) {
        const auto& slot = def.MaterialSlots[i];
        if (IsExternalAssetRef(slot.DefaultMaterialRef)) {
            outEdges.push_back({
                "materialSlots[" + slot.Id + "].defaultMaterialRef",
                slot.DefaultMaterialRef,
                AnimationDependencyKind::Material,
                true
            });
        }
    }
    if (IsExternalAssetRef(def.SourceImportPath)) {
        outEdges.push_back({ "sourceImportPath", def.SourceImportPath, AnimationDependencyKind::SourceImport, false });
    }
}

void EnumerateAnimationClipDependencies(const AnimationClipDefinition& def, std::vector<AnimationDependencyEdge>& outEdges) {
    outEdges.clear();
    if (IsExternalAssetRef(def.SkeletonRef)) {
        outEdges.push_back({ "skeletonRef", def.SkeletonRef, AnimationDependencyKind::Skeleton, true });
    }
    if (def.RetargetProvenance.has_value()) {
        const auto& prov = *def.RetargetProvenance;
        if (IsExternalAssetRef(prov.RetargetProfileRef)) {
            outEdges.push_back({ "retargetProvenance.retargetProfileRef", prov.RetargetProfileRef, AnimationDependencyKind::RetargetProfile, false });
        }
        if (IsExternalAssetRef(prov.SourceClipRef)) {
            outEdges.push_back({ "retargetProvenance.sourceClipRef", prov.SourceClipRef, AnimationDependencyKind::AnimationClip, false });
        }
        if (IsExternalAssetRef(prov.SourceSkeletonRef)) {
            outEdges.push_back({ "retargetProvenance.sourceSkeletonRef", prov.SourceSkeletonRef, AnimationDependencyKind::Skeleton, false });
        }
    }
}

void EnumerateRetargetProfileDependencies(const AnimationRetargetProfileDefinition& def, std::vector<AnimationDependencyEdge>& outEdges) {
    outEdges.clear();
    if (IsExternalAssetRef(def.SourceSkeletonRef)) {
        outEdges.push_back({ "sourceSkeletonRef", def.SourceSkeletonRef, AnimationDependencyKind::Skeleton, def.AllowRuntimeRetarget });
    }
    if (IsExternalAssetRef(def.TargetSkeletonRef)) {
        outEdges.push_back({ "targetSkeletonRef", def.TargetSkeletonRef, AnimationDependencyKind::Skeleton, def.AllowRuntimeRetarget });
    }
}

void EnumerateAnimatorControllerDependencies(const AnimatorControllerDefinition& def, std::vector<AnimationDependencyEdge>& outEdges) {
    outEdges.clear();
    if (IsExternalAssetRef(def.SkeletonRef)) {
        outEdges.push_back({ "skeletonRef", def.SkeletonRef, AnimationDependencyKind::Skeleton, true });
    }
    for (size_t i = 0; i < def.States.size(); ++i) {
        const auto& state = def.States[i];
        if (state.NodeType == AnimationNodeType::Clip) {
            if (IsExternalAssetRef(state.MotionAssetRef)) {
                outEdges.push_back({ "states[" + state.Id + "].motionAssetRef", state.MotionAssetRef, AnimationDependencyKind::AnimationClip, true });
            }
        } else if (state.NodeType == AnimationNodeType::MotionMatching) {
            if (IsExternalAssetRef(state.MotionAssetRef)) {
                outEdges.push_back({ "states[" + state.Id + "].motionAssetRef", state.MotionAssetRef, AnimationDependencyKind::PoseSearchDatabase, true });
            }
            for (size_t p = 0; p < state.BlendPoints.size(); ++p) {
                if (IsExternalAssetRef(state.BlendPoints[p].ClipRef)) {
                    outEdges.push_back({
                        "states[" + state.Id + "].blendPoints[" + std::to_string(p) + "].clipRef",
                        state.BlendPoints[p].ClipRef,
                        AnimationDependencyKind::AnimationClip,
                        true
                    });
                }
            }
        } else {
            for (size_t p = 0; p < state.BlendPoints.size(); ++p) {
                if (IsExternalAssetRef(state.BlendPoints[p].ClipRef)) {
                    outEdges.push_back({
                        "states[" + state.Id + "].blendPoints[" + std::to_string(p) + "].clipRef",
                        state.BlendPoints[p].ClipRef,
                        AnimationDependencyKind::AnimationClip,
                        true
                    });
                }
            }
        }
    }
    for (const auto& layer : def.Layers) {
        if (IsExternalAssetRef(layer.ClipRef)) {
            outEdges.push_back({ "layers[" + layer.Id + "].clipRef", layer.ClipRef, AnimationDependencyKind::AnimationClip, true });
        }
        if (IsExternalAssetRef(layer.ReferencePoseClipRef)) {
            outEdges.push_back({ "layers[" + layer.Id + "].referencePoseClipRef", layer.ReferencePoseClipRef, AnimationDependencyKind::AnimationClip, true });
        }
    }
    for (const auto& action : def.Actions) {
        if (IsExternalAssetRef(action.ClipRef)) {
            outEdges.push_back({ "actions[" + action.Id + "].clipRef", action.ClipRef, AnimationDependencyKind::AnimationClip, true });
        }
    }
    for (const auto& pgNode : def.PoseGraphNodes) {
        if ((pgNode.NodeType == "SelectByChooser" || pgNode.NodeType == "ChooserTable") &&
            IsExternalAssetRef(pgNode.TargetRef)) {
            outEdges.push_back({ "poseGraphNodes[" + pgNode.Id + "].targetRef",
                                 pgNode.TargetRef, AnimationDependencyKind::ChooserTable, true });
        }
    }
}

std::string ResolveAnimationReference(const std::string& reference, const std::string& owner) {
    if (reference.empty() || reference.starts_with("inline:") || reference.starts_with("procedural://")) return {};
    const std::filesystem::path path = PathFromUtf8(reference);
    // Child dependencies are relative to their owning asset, then to the project asset root.
    if (path.is_relative() && !owner.empty()) {
        const auto relative = (PathFromUtf8(owner).parent_path() / path).lexically_normal();
        if (FileSystem::Exists(relative)) return PathToUtf8(relative);
    }
    if (FileSystem::Exists(path)) return PathToUtf8(path.lexically_normal());
    return PathToUtf8(FileSystem::ResolveAssetPath(path).lexically_normal());
}

std::shared_ptr<Skeleton> BuildAnimationSkeleton(const SkeletonDefinition& definition, std::string* diagnostic) {
    std::vector<std::string> errors;
    if (!definition.Validate(&errors) || definition.Bones.size() > Skeleton::MaxSupportedJoints) {
        if (diagnostic) *diagnostic = errors.empty() ? "Rig exceeds the 1024-joint limit" : errors.front();
        return nullptr;
    }
    auto rig = std::make_shared<Skeleton>(definition.Name);
    for (const auto& bone : definition.Bones) rig->AddBone(bone);
    if (!rig->RebuildDerivedData(&errors)) { if (diagnostic) *diagnostic = errors.front(); return nullptr; }
    return rig;
}

std::shared_ptr<const Skeleton> LoadAnimationSkeleton(const std::string& reference,
                                                      const std::string& owner,
                                                      std::string* diagnostic) {
    if (diagnostic) diagnostic->clear();
    const std::string resolved = ResolveAnimationReference(reference, owner);
    if (resolved.empty() || !FileSystem::Exists(PathFromUtf8(resolved))) {
        if (diagnostic) *diagnostic = "Missing native skeleton asset: " + reference;
        return nullptr;
    }
    if (!IsNativeKiteAssetPath(resolved)) {
        if (diagnostic) *diagnostic = "Unsupported legacy skeleton format (expected .kiteasset): " + resolved;
        return nullptr;
    }
    const uint64_t revision = ComputeFileRevisionTag(resolved);
    if (auto cached = AnimationResourceCache::Get().FindSkeleton(resolved, revision)) {
        return cached;
    }
    SkeletonDefinition skeletonDef;
    if (!AnimationAssetCodec::LoadSkeleton(resolved, skeletonDef, diagnostic)) return nullptr;
    std::shared_ptr<const Skeleton> rig = BuildAnimationSkeleton(skeletonDef, diagnostic);
    if (!rig) return nullptr;
    AnimationResourceCache::Get().StoreSkeleton(resolved, revision, rig);
    return rig;
}

std::shared_ptr<const AnimationClip> LoadAnimationClipResource(const std::string& reference,
                                                               const std::shared_ptr<const Skeleton>& rig,
                                                               const std::string& owner,
                                                               std::string* diagnostic) {
    if (diagnostic) diagnostic->clear();
    if (!rig || !rig->IsValid()) {
        if (diagnostic) *diagnostic = "Clip load requires a validated target skeleton";
        return nullptr;
    }
    const std::string resolved = ResolveAnimationReference(reference, owner);
    if (resolved.empty() || !FileSystem::Exists(PathFromUtf8(resolved))) {
        if (diagnostic) *diagnostic = "Missing clip resource: " + reference;
        return nullptr;
    }
    if (!IsNativeKiteAssetPath(resolved)) {
        if (diagnostic) *diagnostic = "Unsupported legacy clip format (expected .kiteasset): " + resolved;
        return nullptr;
    }
    const std::string signature = SkeletonDefinition::ComputeSignature(rig->GetBones());
    auto peekSidecarRef = [](const std::string& clipPath) -> std::string {
        const auto st = FileSystem::StatFile(PathFromUtf8(clipPath));
        if (!st.Exists || st.Size == 0u) return {};
        const uint64_t peekBytes = std::min<uint64_t>(st.Size, 2048ull);
        std::vector<uint8_t> head;
        if (!FileSystem::ReadFileRange(clipPath, 0u, peekBytes, head) || head.empty()) return {};
        const std::string_view sv(reinterpret_cast<const char*>(head.data()), head.size());
        const size_t keyPos = sv.find("channelDataRef:");
        if (keyPos == std::string_view::npos) return {};
        const size_t q1 = sv.find('"', keyPos + 15u);
        if (q1 == std::string_view::npos) return {};
        const size_t q2 = sv.find('"', q1 + 1u);
        if (q2 == std::string_view::npos || q2 <= q1 + 1u) return {};
        return std::string(sv.substr(q1 + 1u, q2 - q1 - 1u));
    };
    uint64_t revision = ComputeFileRevisionTag(resolved);
    uint64_t persistentRev = ComputePersistentFileRevision(resolved);
    const std::string sidecarRef = peekSidecarRef(resolved);
    if (!sidecarRef.empty()) {
        const std::filesystem::path ownerDir = PathFromUtf8(resolved).parent_path();
        const std::filesystem::path refPath = PathFromUtf8(sidecarRef);
        std::string sidecarPath = PathToUtf8((ownerDir / refPath).lexically_normal());
        if (!FileSystem::Exists(PathFromUtf8(sidecarPath))) {
            const std::string resolvedRef = ResolveAnimationReference(sidecarRef, resolved);
            if (!resolvedRef.empty() && FileSystem::Exists(PathFromUtf8(resolvedRef))) {
                sidecarPath = resolvedRef;
            } else {
                const std::string sibCand = PathToUtf8((ownerDir / refPath.filename()).lexically_normal());
                if (FileSystem::Exists(PathFromUtf8(sibCand))) {
                    sidecarPath = sibCand;
                }
            }
        }
        if (!sidecarPath.empty() && FileSystem::Exists(PathFromUtf8(sidecarPath))) {
            revision = MixRevisionHash(revision, ComputeFileRevisionTag(sidecarPath));
            persistentRev = MixRevisionHash(persistentRev, ComputePersistentFileRevision(sidecarPath));
        }
    }
    if (auto cached = AnimationResourceCache::Get().FindClip(resolved, revision, signature)) {
        return cached;
    }

    if (FileHasKTDCMagic(resolved)) {
        const std::vector<uint8_t> rawBytes = FileSystem::ReadBinaryFile(PathFromUtf8(resolved));
        std::shared_ptr<QuantizedAnimationClip> quantized;
        if (!QuantizedAnimationClip::DeserializeFromKTDC(rawBytes, quantized, diagnostic) || !quantized) {
            return nullptr;
        }
        const std::string& compatSig = quantized->GetCompatibilitySignature();
        if (!compatSig.empty() && compatSig != signature) {
            if (diagnostic) *diagnostic = "Clip/rig compatibility mismatch: " + reference;
            return nullptr;
        }
        std::vector<std::string> errors;
        if (!quantized->Validate(rig.get(), &errors)) {
            if (diagnostic) *diagnostic = errors.empty() ? "Invalid quantized clip binding" : errors.front();
            return nullptr;
        }
        auto clip = std::make_shared<AnimationClip>();
        clip->AttachQuantizedBacking(std::move(quantized));
        std::shared_ptr<const AnimationClip> immutableClip = clip;
        AnimationResourceCache::Get().StoreClip(resolved, revision, signature, immutableClip);
        return immutableClip;
    }

    const std::filesystem::path diskCachePath = ResolveClipDiskCachePath(resolved, persistentRev, signature);
    if (!diskCachePath.empty()) {
        std::error_code ec;
        if (std::filesystem::exists(diskCachePath, ec) && !ec) {
            const std::vector<uint8_t> cachedBytes = FileSystem::ReadBinaryFile(diskCachePath);
            std::shared_ptr<QuantizedAnimationClip> quantized;
            if (!cachedBytes.empty() &&
                QuantizedAnimationClip::DeserializeFromKTDC(cachedBytes, quantized, nullptr) &&
                quantized) {
                const std::string& compatSig = quantized->GetCompatibilitySignature();
                if ((compatSig.empty() || compatSig == signature) && quantized->Validate(rig.get(), nullptr)) {
                    auto clip = std::make_shared<AnimationClip>();
                    clip->AttachQuantizedBacking(std::move(quantized));
                    std::shared_ptr<const AnimationClip> immutableClip = clip;
                    AnimationResourceCache::Get().StoreClip(resolved, revision, signature, immutableClip);
                    return immutableClip;
                }
            }
        }
    }

    AnimationClipDefinition data;
    if (!AnimationAssetCodec::LoadAnimationClip(resolved, data, diagnostic)) return nullptr;
    if (!data.CompatibilitySignature.empty() && data.CompatibilitySignature != signature) {
        if (diagnostic) *diagnostic = "Clip/rig compatibility mismatch: " + reference;
        return nullptr;
    }
    if (data.CompatibilitySignature.empty() && !data.SkeletonRef.empty()) {
        auto declaredRig = LoadAnimationSkeleton(data.SkeletonRef, resolved, diagnostic);
        if (!declaredRig || SkeletonDefinition::ComputeSignature(declaredRig->GetBones()) != signature) {
            if (diagnostic) *diagnostic = "Unverified clip skeleton: " + reference;
            return nullptr;
        }
    }
    auto clip = std::make_shared<AnimationClip>(data.Name, data.Duration, data.FrameRate);
    clip->SetEvents(data.Events);
    clip->SetSyncMarkers(data.SyncMarkers);
    clip->SetMotionWarpWindows(data.MotionWarpWindows);
    clip->SetPoseSearchWindows(data.PoseSearchWindows);
    clip->SetRootMotion(data.RootMotion);
    clip->SetCurves(data.Curves);
    std::vector<std::string> errors;
    if (!clip->ReplaceChannels(data.Channels, rig.get(), &errors)) {
        if (diagnostic) *diagnostic = errors.empty() ? "Invalid clip binding" : errors.front();
        return nullptr;
    }

    if (clip->GetChannelCount() > 0) {
        auto quantized = std::make_shared<QuantizedAnimationClip>();
        if (QuantizedAnimationClip::CompressFromClip(*clip, signature, *quantized, nullptr, nullptr) &&
            quantized->Validate(rig.get(), nullptr)) {
            if (!diskCachePath.empty()) {
                std::vector<uint8_t> ktdcBytes;
                if (quantized->SerializeToKTDC(SHA256Digest{}, ktdcBytes, nullptr)) {
                    WriteBytesAtomicBestEffort(diskCachePath, ktdcBytes);
                }
            }
            clip->AttachQuantizedBacking(std::move(quantized));
        }
    }

    std::shared_ptr<const AnimationClip> immutableClip = clip;
    AnimationResourceCache::Get().StoreClip(resolved, revision, signature, immutableClip);
    return immutableClip;
}

std::shared_ptr<const SkeletalMesh> LoadAnimationMesh(const std::string& reference,
                                                      const std::string& owner,
                                                      std::string* diagnostic) {
    if (diagnostic) diagnostic->clear();
    if (reference.empty() || reference.starts_with("procedural://") || reference.starts_with("inline:")) {
        if (diagnostic) *diagnostic = "Unsupported legacy or synthetic skeletal mesh URI (expected .kiteasset): " + reference;
        return nullptr;
    }
    const std::string path = ResolveAnimationReference(reference, owner);
    if (path.empty() || !FileSystem::Exists(PathFromUtf8(path))) {
        if (diagnostic) *diagnostic = "Missing skeletal mesh: " + reference;
        return nullptr;
    }
    if (!IsNativeKiteAssetPath(path)) {
        if (diagnostic) *diagnostic = "Unsupported legacy or raw skeletal mesh format (expected .kiteasset): " + path;
        return nullptr;
    }
    SkeletalMeshDefinition definition;
    if (!AnimationAssetCodec::LoadSkeletalMesh(path, definition, diagnostic)) return nullptr;
    const std::string skelPath = ResolveAnimationReference(definition.SkeletonRef, path);
    const std::string geomPath = ResolveAnimationReference(definition.GeometryRef, path);
    uint64_t combinedRevision = ComputeFileRevisionTag(path);
    combinedRevision = MixRevisionHash(combinedRevision, ComputeFileRevisionTag(skelPath));
    combinedRevision = MixRevisionHash(combinedRevision, ComputeFileRevisionTag(geomPath));
    if (auto cached = AnimationResourceCache::Get().FindMesh(path, combinedRevision)) {
        return cached;
    }

    auto rig = LoadAnimationSkeleton(definition.SkeletonRef, path, diagnostic);
    if (!rig) return nullptr;
    if (geomPath.empty() || !FileSystem::Exists(PathFromUtf8(geomPath))) {
        if (diagnostic) *diagnostic = "Missing skeletal geometry binary: " + definition.GeometryRef;
        return nullptr;
    }
    SkeletalMeshData geometry;
    const auto bytes = FileSystem::ReadBinaryFile(PathFromUtf8(geomPath));
    const std::string rigSig = SkeletonDefinition::ComputeSignature(rig->GetBones());
    if (!AnimationAssetCodec::DecodeGeometry(bytes, geometry, nullptr, diagnostic, rigSig)) return nullptr;
    if (!definition.MaterialSlots.empty()) geometry.MaterialSlots = definition.MaterialSlots;
    if (geometry.LODChain && !geometry.LODChain->Levels.empty()) {
        geometry.SkeletonRef = rig;
        std::string lodValErr;
        if (!SkeletalMeshLODBuilder::ValidateChainAgainstBase(geometry, *geometry.LODChain, &lodValErr)) {
            geometry.LODChain = std::make_shared<SkeletalMeshLODChain>(
                SkeletalMeshLODBuilder::BuildLOD0FallbackChain(geometry));
            geometry.LODDiagnostic = "SKELETAL_LODS_FALLBACK_TO_LOD0: " + lodValErr;
        }
        geometry.SkeletonRef.reset();
    }

    auto published = SkeletalMesh::CreateWithPublishedRig(std::move(geometry), std::move(rig), diagnostic);
    if (!published) return nullptr;
    AnimationResourceCache::Get().StoreMesh(path, combinedRevision, published);
    return published;
}

std::shared_ptr<Animator> LoadAnimationAnimator(const std::string& reference,
                                                std::shared_ptr<const Skeleton> rig,
                                                const std::string& owner,
                                                std::string* diagnostic) {
    if (diagnostic) diagnostic->clear();
    if (reference.empty() || reference.starts_with("procedural://") || reference.starts_with("inline:")) {
        if (diagnostic) *diagnostic = "Missing or unsupported controller reference (expected .kiteasset): " + reference;
        return nullptr;
    }
    const std::string path = ResolveAnimationReference(reference, owner);
    if (path.empty() || !FileSystem::Exists(PathFromUtf8(path))) {
        if (diagnostic) *diagnostic = "Missing animator controller asset: " + reference;
        return nullptr;
    }
    if (!IsNativeKiteAssetPath(path)) {
        if (diagnostic) *diagnostic = "Unsupported legacy animator controller format (expected .kiteasset): " + path;
        return nullptr;
    }
    AnimatorControllerDefinition definition;
    if (!AnimationAssetCodec::LoadAnimatorController(path, definition, diagnostic)) return nullptr;
    auto machine = AnimationAssetCodec::CompileStateMachineFromDefinition(definition, rig, path, diagnostic);
    if (!machine) return nullptr;
    if (!rig) rig = machine->GetResourceRig();
    if (!rig) return nullptr;
    auto animator = std::make_shared<Animator>(rig);
    animator->SetStateMachine(machine);
    animator->Update(0.0f);
    return animator;
}

std::shared_ptr<const CompiledControllerProgram> LoadCompiledControllerProgram(
    const std::string& reference,
    std::shared_ptr<const Skeleton> rig,
    const std::string& ownerPath,
    std::string* diagnostic) {
    if (diagnostic) diagnostic->clear();
    if (reference.empty() || reference.starts_with("procedural://") || reference.starts_with("inline:")) {
        if (diagnostic) *diagnostic = "Missing or unsupported controller reference (expected .kiteasset): " + reference;
        return nullptr;
    }
    const std::string path = ResolveAnimationReference(reference, ownerPath);
    if (path.empty() || !FileSystem::Exists(PathFromUtf8(path))) {
        if (diagnostic) *diagnostic = "Missing animator controller asset: " + reference;
        return nullptr;
    }
    if (!IsNativeKiteAssetPath(path)) {
        if (diagnostic) *diagnostic = "Unsupported legacy animator controller format (expected .kiteasset): " + path;
        return nullptr;
    }
    const uint64_t fileRev = ComputeFileRevisionTag(path);
    if (rig && rig->IsValid()) {
        const std::string sig = SkeletonDefinition::ComputeSignature(rig->GetBones());
        if (auto cached = AnimationResourceCache::Get().FindProgramByFileRevision(path, fileRev, sig)) {
            return cached;
        }
    }
    AnimatorControllerDefinition definition;
    if (!AnimationAssetCodec::LoadAnimatorController(path, definition, diagnostic)) return nullptr;
    if (!rig && !definition.SkeletonRef.empty()) {
        rig = LoadAnimationSkeleton(definition.SkeletonRef, path, diagnostic);
    }
    if (!rig || !rig->IsValid()) {
        if (diagnostic && diagnostic->empty()) *diagnostic = "Missing valid skeleton for controller: " + reference;
        return nullptr;
    }
    const std::string sig = SkeletonDefinition::ComputeSignature(rig->GetBones());
    if (auto cached = AnimationResourceCache::Get().FindProgramByFileRevision(path, fileRev, sig)) {
        return cached;
    }
    auto machine = AnimationAssetCodec::CompileStateMachineFromDefinition(definition, rig, path, diagnostic);
    if (!machine) return nullptr;
    auto program = machine->GetCompiledProgram();
    if (!program) return nullptr;
    AnimationResourceCache::Get().StoreProgramByFileRevision(path, fileRev, sig, program);
    return program;
}

std::shared_ptr<const CompiledMontage> LoadAnimationMontageResource(
    const std::string& reference,
    std::shared_ptr<const Skeleton> rig,
    const std::string& ownerPath,
    std::string* diagnostic) {
    if (diagnostic) diagnostic->clear();
    if (reference.empty() || reference.starts_with("procedural://") || reference.starts_with("inline:")) {
        if (diagnostic) *diagnostic = "Missing or unsupported montage reference (expected .kiteasset): " + reference;
        return nullptr;
    }
    const std::string path = ResolveAnimationReference(reference, ownerPath);
    if (path.empty() || !FileSystem::Exists(PathFromUtf8(path))) {
        if (diagnostic) *diagnostic = "Missing animation montage asset: " + reference;
        return nullptr;
    }
    if (!IsNativeKiteAssetPath(path)) {
        if (diagnostic) *diagnostic = "Unsupported animation montage format (expected .kiteasset): " + path;
        return nullptr;
    }
    const uint64_t fileRev = ComputeFileRevisionTag(path);
    if (rig && rig->IsValid()) {
        const std::string sig = SkeletonDefinition::ComputeSignature(rig->GetBones());
        if (auto cached = AnimationResourceCache::Get().FindMontage(path, fileRev, sig)) {
            return cached;
        }
    }
    AnimationMontageDefinition def;
    if (!AnimationAssetCodec::LoadAnimationMontage(path, def, diagnostic)) return nullptr;
    if (!rig && !def.SkeletonRef.empty()) {
        rig = LoadAnimationSkeleton(def.SkeletonRef, path, diagnostic);
    }
    if (!rig || !rig->IsValid()) {
        if (diagnostic && diagnostic->empty()) *diagnostic = "Missing valid skeleton for montage: " + reference;
        return nullptr;
    }
    const std::string sig = SkeletonDefinition::ComputeSignature(rig->GetBones());
    if (auto cached = AnimationResourceCache::Get().FindMontage(path, fileRev, sig)) {
        return cached;
    }
    auto clip = LoadAnimationClipResource(def.ClipRef, rig, path, diagnostic);
    if (!clip) return nullptr;
    std::shared_ptr<CompiledMontage> compiled;
    if (!CompiledMontage::BuildFromDefinition(def, *rig, clip, compiled, diagnostic) || !compiled) {
        return nullptr;
    }
    std::shared_ptr<const CompiledMontage> immutable = compiled;
    AnimationResourceCache::Get().StoreMontage(path, fileRev, sig, immutable);
    return immutable;
}

static std::shared_ptr<const PoseSearchDatabase> LoadPoseSearchDatabaseResourceImpl(
    const std::string& reference,
    const std::shared_ptr<const Skeleton>& rig,
    const std::string& owner,
    std::string* diagnostic,
    bool applyNormalizationSet) {
    if (diagnostic) diagnostic->clear();
    if (!rig || !rig->IsValid()) {
        if (diagnostic) *diagnostic = "PoseSearchDatabase load requires a validated target skeleton";
        return nullptr;
    }
    const std::string resolved = ResolveAnimationReference(reference, owner);
    if (resolved.empty() || !FileSystem::Exists(PathFromUtf8(resolved))) {
        if (diagnostic) *diagnostic = "Missing PoseSearchDatabase resource: " + reference;
        return nullptr;
    }
    if (!IsNativeKiteAssetPath(resolved)) {
        if (diagnostic) *diagnostic = "Unsupported PoseSearchDatabase format (expected .kiteasset): " + resolved;
        return nullptr;
    }

    const std::string signature = SkeletonDefinition::ComputeSignature(rig->GetBones());
    const uint64_t revision = ComputeFileRevisionTag(resolved);
    if (applyNormalizationSet) {
        if (auto cached = AnimationResourceCache::Get().FindPoseDatabase(resolved, revision, signature)) {
            return cached;
        }
    }

    const std::vector<uint8_t> rawBytes = FileSystem::ReadBinaryFile(PathFromUtf8(resolved));
    if (rawBytes.size() >= 4u && std::memcmp(rawBytes.data(), "KTDC", 4) == 0) {
        std::shared_ptr<PoseSearchDatabase> db;
        if (!PoseSearchDatabase::DeserializeFromKTDC(rawBytes, db, diagnostic) || !db) {
            return nullptr;
        }
        const std::string& compatSig = db->GetCompatibilitySignature();
        if (!compatSig.empty() && compatSig != signature) {
            if (diagnostic) *diagnostic = "PoseSearchDatabase/rig compatibility mismatch: " + reference;
            return nullptr;
        }
        std::shared_ptr<const PoseSearchDatabase> immutableDb = db;
        if (applyNormalizationSet) {
            AnimationResourceCache::Get().StorePoseDatabase(resolved, revision, signature, immutableDb);
        }
        return immutableDb;
    }

    PoseSearchDatabaseDefinition def;
    if (!AnimationAssetCodec::LoadPoseSearchDatabase(resolved, def, diagnostic)) {
        return nullptr;
    }
    if (!def.CompatibilitySignature.empty() && def.CompatibilitySignature != signature) {
        if (diagnostic) *diagnostic = "PoseSearchDatabase/rig compatibility mismatch: " + reference;
        return nullptr;
    }

    PoseSearchSchemaDefinition customSchema;
    bool hasCustomSchema = false;
    if (!def.SchemaRef.empty()) {
        const std::string schemaPath = ResolveAnimationReference(def.SchemaRef, resolved);
        if (schemaPath.empty() || !FileSystem::Exists(PathFromUtf8(schemaPath))) {
            if (diagnostic) *diagnostic = "Missing PoseSearchSchema resource: " + def.SchemaRef;
            return nullptr;
        }
        const std::vector<uint8_t> schemaBytes = FileSystem::ReadBinaryFile(PathFromUtf8(schemaPath));
        if (schemaBytes.size() >= 4u && std::memcmp(schemaBytes.data(), "KTDC", 4) == 0) {
            if (!PoseSearchSchemaDefinition::DeserializeFromKTDC(schemaBytes, customSchema, diagnostic)) {
                return nullptr;
            }
        } else {
            if (!AnimationAssetCodec::LoadPoseSearchSchema(schemaPath, customSchema, diagnostic)) {
                return nullptr;
            }
        }
        hasCustomSchema = true;
    }

    std::vector<std::shared_ptr<const AnimationClip>> clips;
    clips.reserve(def.ClipRefs.size());
    for (const auto& clipRef : def.ClipRefs) {
        auto clip = LoadAnimationClipResource(clipRef, rig, resolved, diagnostic);
        if (!clip) return nullptr;
        clips.push_back(std::move(clip));
    }

    std::shared_ptr<MirrorDataTable> mirrorTable;
    if (!def.MirrorDataTableRef.empty()) {
        const std::string mirPath = ResolveAnimationReference(def.MirrorDataTableRef, resolved);
        if (mirPath.empty() || !FileSystem::Exists(PathFromUtf8(mirPath))) {
            if (diagnostic) *diagnostic = "Missing MirrorDataTable resource: " + def.MirrorDataTableRef;
            return nullptr;
        }
        MirrorDataTableDefinition mirDef;
        if (!AnimationAssetCodec::LoadMirrorDataTable(mirPath, mirDef, diagnostic)) {
            return nullptr;
        }
        mirrorTable = MirrorDataTable::Compile(mirDef, *rig, diagnostic);
        if (!mirrorTable) return nullptr;
    }

    std::shared_ptr<PoseSearchDatabase> builtDb;
    const PoseSearchSchemaDefinition activeSchema = hasCustomSchema
        ? customSchema
        : PoseSearchSchemaDefinition::CreateLegacyM38Schema(
              def.PelvisBoneName, def.LeftFootBoneName, def.RightFootBoneName,
              def.TrajectoryWeight, def.PoseWeight, def.VelocityWeight);
    bool builtOk = false;
    if (!def.BlendSpaces.empty()) {
        std::vector<std::vector<std::shared_ptr<const AnimationClip>>> bsPointClips;
        bsPointClips.reserve(def.BlendSpaces.size());
        for (const auto& bs : def.BlendSpaces) {
            std::vector<std::shared_ptr<const AnimationClip>> ptClips;
            ptClips.reserve(bs.Points.size());
            for (const auto& pt : bs.Points) {
                auto clip = LoadAnimationClipResource(pt.ClipRef, rig, resolved, diagnostic);
                if (!clip) return nullptr;
                ptClips.push_back(std::move(clip));
            }
            bsPointClips.push_back(std::move(ptClips));
        }
        builtOk = PoseSearchDatabase::BuildFromClipsAndBlendSpacesWithSchema(
            def, activeSchema, *rig, clips, bsPointClips, builtDb, diagnostic, mirrorTable.get());
    } else {
        builtOk = PoseSearchDatabase::BuildFromClipsWithSchema(
            def, activeSchema, *rig, clips, builtDb, diagnostic, mirrorTable.get());
    }
    if (!builtOk || !builtDb) {
        return nullptr;
    }
    if (mirrorTable) {
        builtDb->SetRuntimeMirrorTable(mirrorTable);
    }
    if (applyNormalizationSet && !def.NormalizationSetRef.empty()) {
        std::string normDiag;
        auto normSet = LoadPoseSearchNormalizationSetResource(def.NormalizationSetRef, rig, resolved, &normDiag);
        if (normSet && normSet->HasValidStats()) {
            builtDb->ReNormalizeWithSharedStats(normSet->GetStats(), &normDiag);
        } else if (diagnostic && !normDiag.empty()) {
            *diagnostic = normDiag;
        }
    }
    std::shared_ptr<const PoseSearchDatabase> immutableDb = builtDb;
    if (applyNormalizationSet) {
        AnimationResourceCache::Get().StorePoseDatabase(resolved, revision, signature, immutableDb);
    }
    return immutableDb;
}

std::shared_ptr<const PoseSearchDatabase> LoadPoseSearchDatabaseResource(
    const std::string& reference,
    const std::shared_ptr<const Skeleton>& rig,
    const std::string& owner,
    std::string* diagnostic) {
    return LoadPoseSearchDatabaseResourceImpl(reference, rig, owner, diagnostic, true);
}

std::shared_ptr<const PoseSearchNormalizationSet> LoadPoseSearchNormalizationSetResource(
    const std::string& reference,
    const std::shared_ptr<const Skeleton>& rig,
    const std::string& owner,
    std::string* diagnostic) {
    if (diagnostic) diagnostic->clear();
    if (!rig || !rig->IsValid()) {
        if (diagnostic) *diagnostic = "PoseSearchNormalizationSet load requires a validated skeleton";
        return nullptr;
    }
    const std::string resolved = ResolveAnimationReference(reference, owner);
    if (resolved.empty() || !FileSystem::Exists(PathFromUtf8(resolved))) {
        if (diagnostic) *diagnostic = "Missing PoseSearchNormalizationSet resource: " + reference;
        return nullptr;
    }
    const std::string signature = SkeletonDefinition::ComputeSignature(rig->GetBones());
    const uint64_t revision = ComputeFileRevisionTag(resolved);
    const std::string normKey = NormalizePathKey(resolved);
    {
        auto& storage = GetResourceStorage();
        std::lock_guard<std::mutex> lock(storage.Mutex);
        const ResourceKey3 key{ normKey, revision, signature };
        if (auto it = storage.PoseNormSets.find(key); it != storage.PoseNormSets.end() && it->second) {
            return it->second;
        }
    }

    const std::vector<uint8_t> rawBytes = FileSystem::ReadBinaryFile(PathFromUtf8(resolved));
    if (rawBytes.size() >= 4u && std::memcmp(rawBytes.data(), "KTDC", 4) == 0) {
        std::shared_ptr<PoseSearchNormalizationSet> normSet;
        if (!PoseSearchNormalizationSet::DeserializeFromKTDC(rawBytes, normSet, diagnostic) || !normSet) {
            return nullptr;
        }
        std::shared_ptr<const PoseSearchNormalizationSet> immutable = normSet;
        auto& storage = GetResourceStorage();
        std::lock_guard<std::mutex> lock(storage.Mutex);
        storage.PoseNormSets[{ normKey, revision, signature }] = immutable;
        return immutable;
    }

    PoseSearchNormalizationSetDefinition def;
    if (!AnimationAssetCodec::LoadPoseSearchNormalizationSet(resolved, def, diagnostic)) {
        return nullptr;
    }
    if (!def.CompatibilitySignature.empty() && def.CompatibilitySignature != signature) {
        if (diagnostic) *diagnostic = "PoseSearchNormalizationSet/rig compatibility mismatch: " + reference;
        return nullptr;
    }

    std::vector<std::shared_ptr<const PoseSearchDatabase>> memberDbs;
    memberDbs.reserve(def.DatabaseRefs.size());
    for (const auto& dbRef : def.DatabaseRefs) {
        std::string dbDiag;
        auto db = LoadPoseSearchDatabaseResourceImpl(dbRef, rig, resolved, &dbDiag, false);
        if (!db) {
            db = LoadPoseSearchDatabaseResourceImpl(dbRef, rig, owner, &dbDiag, false);
        }
        if (db && !db->IsEmpty()) {
            memberDbs.push_back(std::move(db));
        }
    }
    PoseSearchNormalizationStats stats{};
    if (!PoseSearchNormalizationSet::ComputeSharedStats(memberDbs, stats, diagnostic)) {
        return nullptr;
    }
    std::shared_ptr<const PoseSearchNormalizationSet> immutable = PoseSearchNormalizationSet::Create(def, stats);
    {
        auto& storage = GetResourceStorage();
        std::lock_guard<std::mutex> lock(storage.Mutex);
        storage.PoseNormSets[{ normKey, revision, signature }] = immutable;
    }
    return immutable;
}

std::shared_ptr<const ChooserTable> LoadChooserTableResource(
    const std::string& reference,
    const std::string& owner,
    std::string* diagnostic) {
    if (diagnostic) diagnostic->clear();
    const std::string resolved = ResolveAnimationReference(reference, owner);
    if (resolved.empty() || !FileSystem::Exists(PathFromUtf8(resolved))) {
        if (diagnostic) *diagnostic = "Missing ChooserTable resource: " + reference;
        return nullptr;
    }
    if (!IsNativeKiteAssetPath(resolved)) {
        if (diagnostic) *diagnostic = "Unsupported ChooserTable format (expected .kiteasset): " + resolved;
        return nullptr;
    }
    const uint64_t revision = ComputeFileRevisionTag(resolved);
    if (auto cached = AnimationResourceCache::Get().FindChooserTable(resolved, revision)) {
        return cached;
    }
    const std::vector<uint8_t> rawBytes = FileSystem::ReadBinaryFile(PathFromUtf8(resolved));
    if (rawBytes.size() >= 4u && std::memcmp(rawBytes.data(), "KTDC", 4) == 0) {
        std::shared_ptr<ChooserTable> table;
        if (!ChooserTable::DeserializeFromKTDC(rawBytes, table, diagnostic) || !table) {
            return nullptr;
        }
        std::shared_ptr<const ChooserTable> immutable = table;
        AnimationResourceCache::Get().StoreChooserTable(resolved, revision, immutable);
        return immutable;
    }
    ChooserTableDefinition def;
    if (!AnimationAssetCodec::LoadChooserTable(resolved, def, diagnostic)) {
        return nullptr;
    }
    auto table = ChooserTable::Compile(def, diagnostic);
    if (!table) return nullptr;
    std::shared_ptr<const ChooserTable> immutable = table;
    AnimationResourceCache::Get().StoreChooserTable(resolved, revision, immutable);
    return immutable;
}

std::shared_ptr<const PoseSearchInteractionDatabase> LoadPoseSearchInteractionDatabaseResource(
    const std::string& reference,
    const std::string& owner,
    std::string* diagnostic) {
    if (diagnostic) diagnostic->clear();
    const std::string resolved = ResolveAnimationReference(reference, owner);
    if (resolved.empty() || !FileSystem::Exists(PathFromUtf8(resolved))) {
        if (diagnostic) *diagnostic = "Missing PoseSearchInteractionDatabase resource: " + reference;
        return nullptr;
    }
    if (!IsNativeKiteAssetPath(resolved)) {
        if (diagnostic) *diagnostic = "Unsupported PoseSearchInteractionDatabase format (expected .kiteasset): " + resolved;
        return nullptr;
    }

    const uint64_t revision = ComputeFileRevisionTag(resolved);
    const std::string normKey = NormalizePathKey(resolved);
    {
        auto& storage = GetResourceStorage();
        std::lock_guard<std::mutex> lock(storage.Mutex);
        const ResourceKey2 key{ normKey, revision };
        if (auto it = storage.PoseInteractionDbs.find(key); it != storage.PoseInteractionDbs.end() && it->second) {
            return it->second;
        }
    }

    const std::vector<uint8_t> rawBytes = FileSystem::ReadBinaryFile(PathFromUtf8(resolved));
    if (rawBytes.size() >= 4u && std::memcmp(rawBytes.data(), "KTDC", 4) == 0) {
        std::shared_ptr<PoseSearchInteractionDatabase> db;
        if (!PoseSearchInteractionDatabase::DeserializeFromKTDC(rawBytes, db, diagnostic) || !db) {
            return nullptr;
        }
        std::shared_ptr<const PoseSearchInteractionDatabase> immutable = db;
        auto& storage = GetResourceStorage();
        std::lock_guard<std::mutex> lock(storage.Mutex);
        storage.PoseInteractionDbs[{ normKey, revision }] = immutable;
        return immutable;
    }

    PoseSearchInteractionDatabaseDefinition def;
    if (!AnimationAssetCodec::LoadPoseSearchInteractionDatabase(resolved, def, diagnostic)) {
        return nullptr;
    }
    std::shared_ptr<const Skeleton> resolvedRigA;
    std::shared_ptr<const Skeleton> resolvedRigB;
    if (!def.SkeletonARef.empty()) {
        resolvedRigA = LoadAnimationSkeleton(def.SkeletonARef, resolved, diagnostic);
    }
    if (!def.SkeletonBRef.empty()) {
        resolvedRigB = LoadAnimationSkeleton(def.SkeletonBRef, resolved, diagnostic);
    }
    if (!resolvedRigA || !resolvedRigA->IsValid() || !resolvedRigB || !resolvedRigB->IsValid()) {
        if (diagnostic && diagnostic->empty()) {
            *diagnostic = "PoseSearchInteractionDatabase requires valid skeletons for ActorA and ActorB";
        }
        return nullptr;
    }

    PoseSearchSchemaDefinition schemaDef;
    const PoseSearchSchemaDefinition* optionalSchema = nullptr;
    if (!def.SchemaRef.empty()) {
        const std::string schemaPath = ResolveAnimationReference(def.SchemaRef, resolved);
        if (!schemaPath.empty() && AnimationAssetCodec::LoadPoseSearchSchema(schemaPath, schemaDef, nullptr)) {
            optionalSchema = &schemaDef;
        }
    }

    std::vector<PoseSearchInteractionPairDef> pairs = def.Pairs;
    for (auto& pair : pairs) {
        pair.ActorAClip = LoadAnimationClipResource(pair.ActorAClipRef, resolvedRigA, resolved, diagnostic);
        if (!pair.ActorAClip) return nullptr;
        pair.ActorBClip = LoadAnimationClipResource(pair.ActorBClipRef, resolvedRigB, resolved, diagnostic);
        if (!pair.ActorBClip) return nullptr;
    }

    auto db = std::make_shared<PoseSearchInteractionDatabase>();
    db->SetMetadata(def);
    if (!db->BuildFromPairs(*resolvedRigA, *resolvedRigB, pairs, diagnostic, optionalSchema)) {
        return nullptr;
    }
    std::shared_ptr<const PoseSearchInteractionDatabase> immutable = db;
    {
        auto& storage = GetResourceStorage();
        std::lock_guard<std::mutex> lock(storage.Mutex);
        storage.PoseInteractionDbs[{ normKey, revision }] = immutable;
    }
    return immutable;
}

std::shared_ptr<const RigGraphProgram> LoadRigGraphResource(
    const std::string& reference,
    const std::shared_ptr<const Skeleton>& rig,
    const std::string& owner,
    std::string* diagnostic) {
    if (diagnostic) diagnostic->clear();
    if (!rig || !rig->IsValid()) {
        if (diagnostic) *diagnostic = "RigGraph load requires a validated target skeleton";
        return nullptr;
    }
    const std::string resolved = ResolveAnimationReference(reference, owner);
    if (resolved.empty() || !FileSystem::Exists(PathFromUtf8(resolved))) {
        if (diagnostic) *diagnostic = "Missing AnimationRigGraph resource: " + reference;
        return nullptr;
    }
    if (!IsNativeKiteAssetPath(resolved)) {
        if (diagnostic) *diagnostic = "Unsupported AnimationRigGraph format (expected .kiteasset): " + resolved;
        return nullptr;
    }

    const std::string signature = SkeletonDefinition::ComputeSignature(rig->GetBones());
    const uint64_t revision = ComputeFileRevisionTag(resolved);
    if (auto cached = AnimationResourceCache::Get().FindRigGraph(resolved, revision, signature)) {
        return cached;
    }

    const std::vector<uint8_t> rawBytes = FileSystem::ReadBinaryFile(PathFromUtf8(resolved));
    if (rawBytes.size() >= 4u && std::memcmp(rawBytes.data(), "KTDC", 4) == 0) {
        std::shared_ptr<RigGraphProgram> prog;
        if (!RigGraphProgram::DeserializeFromKTDC(rawBytes, prog, diagnostic) || !prog) {
            return nullptr;
        }
        if (!prog->CompatibilitySignature.empty() && prog->CompatibilitySignature != signature) {
            if (diagnostic) *diagnostic = "AnimationRigGraph/rig compatibility mismatch: " + reference;
            return nullptr;
        }
        std::shared_ptr<const RigGraphProgram> immutable = prog;
        AnimationResourceCache::Get().StoreRigGraph(resolved, revision, signature, immutable);
        return immutable;
    }

    RigGraphDefinition def;
    if (!AnimationAssetCodec::LoadRigGraph(resolved, def, diagnostic)) {
        return nullptr;
    }
    if (!def.CompatibilitySignature.empty() && def.CompatibilitySignature != signature) {
        if (diagnostic) *diagnostic = "AnimationRigGraph/rig compatibility mismatch: " + reference;
        return nullptr;
    }
    std::shared_ptr<RigGraphProgram> prog;
    if (!RigGraphProgram::Compile(def, *rig, prog, diagnostic) || !prog) {
        return nullptr;
    }
    std::shared_ptr<const RigGraphProgram> immutable = prog;
    AnimationResourceCache::Get().StoreRigGraph(resolved, revision, signature, immutable);
    return immutable;
}
}
