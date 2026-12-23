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

#include <Kite/UIMaterialResolver.hpp>
#include <Kite/AssetDSL.hpp>
#include <Kite/FileSystem.hpp>
#include <Kite/Log.hpp>
#include <Kite/MaterialGraph.hpp>
#include <Kite/MaterialGraphProgram.hpp>
#include <Kite/MaterialInstance.hpp>
#include <Kite/MaterialUIDomain.hpp>
#include <Kite/Path.hpp>

#include <algorithm>
#include <cctype>
#include <cstring>
#include <mutex>
#include <unordered_map>

namespace Kite {
namespace {

    struct PublishedEntry {
        MaterialGraphDocument Document;
        uint64_t Revision = 0ull;
    };

    struct CacheKey {
        std::string Path;
        RHI::RHIShaderFormat Format = RHI::RHIShaderFormat::DXIL;
        bool operator==(const CacheKey&) const = default;
    };

    struct CacheKeyHash {
        size_t operator()(const CacheKey& k) const noexcept {
            const size_t h1 = std::hash<std::string>{}(k.Path);
            const size_t h2 = std::hash<uint32_t>{}(static_cast<uint32_t>(k.Format));
            return h1 ^ (h2 + 0x9e3779b97f4a7c15ull + (h1 << 6) + (h1 >> 2));
        }
    };

    struct CachedEntry {
        uint64_t SourceGeneration = 0ull;
        uint64_t PublishedRevision = 0ull;
        std::filesystem::path ResolvedPath;
        FileSystem::FileStatResult LastStat{};
        bool Valid = false;
        CanvasMaterialProgram Program{};
        std::string Error;
    };

    struct UIResolverState {
        std::mutex Mutex;
        uint64_t NextPublishedRevision = 1ull;
        uint64_t NextProgramRevision = 1ull;
        std::unordered_map<std::string, PublishedEntry> Published;
        std::unordered_map<CacheKey, CachedEntry, CacheKeyHash> Cache;
    };

    UIResolverState& GetState() {
        static UIResolverState state;
        return state;
    }

    std::string ToLowerAscii(std::string_view s) {
        std::string out(s);
        for (char& c : out) {
            c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        }
        return out;
    }

    CanvasMaterialBlendMode MapUIBlendMode(const CompiledMaterialGraphProgram& compiled) {
        const std::string blendLow = ToLowerAscii(compiled.BlendMode);
        if (blendLow == "additive" || blendLow == "add") {
            return CanvasMaterialBlendMode::Additive;
        }
        return CanvasMaterialBlendMode::PremultipliedAlpha;
    }

    std::filesystem::path ResolveAssetOrRawPath(std::string_view pathUtf8) {
        const std::filesystem::path rel = PathFromUtf8(pathUtf8);
        std::filesystem::path resolved = FileSystem::ResolveAssetPath(rel);
        if (!resolved.empty() && FileSystem::Exists(resolved)) {
            return resolved;
        }
        if (FileSystem::Exists(rel)) {
            return rel;
        }
        return {};
    }

    MaterialInstanceLoadedAsset VFSAndDiskLookup(std::string_view assetPath, UUID assetUUID) {
        if (!assetPath.empty()) {
            const std::filesystem::path resolved = ResolveAssetOrRawPath(assetPath);
            if (!resolved.empty()) {
                const std::string sourceText = FileSystem::ReadTextFile(resolved);
                AssetDocument parsed{};
                std::string parseErr;
                if (AssetDSL::ParseSource(sourceText, parsed, &parseErr) && parsed.Root) {
                    MaterialInstanceLoadedAsset loaded{};
                    loaded.CanonicalPath = PathToUtf8(resolved);
                    if (parsed.Kind == AssetKind::Material) {
                        MaterialGraphDiagnostic mgErr{};
                        if (MaterialGraph::Parse(sourceText, loaded.Graph, &mgErr)) {
                            loaded.AssetKind = MaterialInstanceLoadedAsset::Kind::Graph;
                            loaded.IdentityUUID = loaded.Graph.Identity;
                            return loaded;
                        }
                        loaded.AssetKind = MaterialInstanceLoadedAsset::Kind::Invalid;
                        loaded.ErrorMessage = mgErr.Message;
                        return loaded;
                    }
                    if (parsed.Kind == AssetKind::MaterialInstance) {
                        MaterialGraphDiagnostic instErr{};
                        if (MaterialInstanceCodec::Parse(sourceText, loaded.Instance, &instErr)) {
                            loaded.AssetKind = MaterialInstanceLoadedAsset::Kind::Instance;
                            loaded.IdentityUUID = loaded.Instance.Identity;
                            return loaded;
                        }
                        loaded.AssetKind = MaterialInstanceLoadedAsset::Kind::Invalid;
                        loaded.ErrorMessage = instErr.Message;
                        return loaded;
                    }
                }
            }
        }
        return MaterialInstanceResolver::DefaultFileLookup(assetPath, assetUUID);
    }

    void PopulateMaterialParameters(const CompiledMaterialGraphProgram& compiled,
                                    const std::unordered_map<std::string, MaterialValue>& scalarOverrides,
                                    CanvasMaterialProgram& outProgram) {
        const RHI::RHIShaderConstantBuffer* cb = compiled.Reflection.FindConstantBuffer("MaterialParameters");
        if (!cb || cb->Size == 0u) {
            outProgram.UsesMaterialParametersCB = false;
            outProgram.MaterialParametersBytes = 0u;
            return;
        }
        outProgram.UsesMaterialParametersCB = true;
        outProgram.MaterialParametersBytes = std::min<uint32_t>(
            (cb->Size + 15u) & ~15u, kMaxUIMaterialParamBytes);
        outProgram.DefaultParamBuffer.assign(outProgram.MaterialParametersBytes, 0u);

        // Map HLSL symbol (mg_pN) -> logical parameter descriptor
        std::unordered_map<std::string, const MaterialHLSLParameter*> symbolToParam;
        symbolToParam.reserve(compiled.Graph.Parameters.size());
        for (const auto& p : compiled.Graph.Parameters) {
            symbolToParam.emplace(p.Symbol, &p);
        }

        for (const auto& var : cb->Variables) {
            const auto symIt = symbolToParam.find(var.Name);
            if (symIt == symbolToParam.end() || !symIt->second) continue;
            const MaterialHLSLParameter& hp = *symIt->second;

            MaterialValue effectiveVal = hp.Default;
            if (const auto ovIt = scalarOverrides.find(hp.Name); ovIt != scalarOverrides.end()) {
                effectiveVal = ovIt->second;
            }

            const uint32_t comps = std::clamp<uint32_t>(
                static_cast<uint32_t>(effectiveVal.Components.size()), 1u, 4u);
            CanvasMaterialParamField field{};
            field.Name = hp.Name;
            field.ByteOffset = var.Offset;
            field.ByteSize = std::min<uint32_t>(var.Size > 0u ? var.Size : comps * 4u, comps * 4u);
            field.ComponentCount = comps;
            for (uint32_t i = 0u; i < comps && i < 4u; ++i) {
                field.DefaultValue[i] = effectiveVal.Components[i];
            }
            if (field.ByteOffset + field.ByteSize <= outProgram.DefaultParamBuffer.size()) {
                std::memcpy(outProgram.DefaultParamBuffer.data() + field.ByteOffset,
                            field.DefaultValue.data(),
                            field.ByteSize);
            }
            outProgram.ParamFields.push_back(std::move(field));
        }
    }

    void PopulateTextureSlots(const CompiledMaterialGraphProgram& compiled,
                              const std::map<std::string, std::string>& textureOverrides,
                              CanvasMaterialProgram& outProgram) {
        outProgram.Textures.reserve(compiled.Graph.Textures.size());
        for (const auto& tex : compiled.Graph.Textures) {
            CanvasMaterialTextureSlot slot{};
            slot.Binding = tex.Binding;
            slot.ParameterName = tex.ParameterName;
            slot.Path = tex.Path;
            if (!tex.ParameterName.empty()) {
                if (const auto ovIt = textureOverrides.find(tex.ParameterName);
                    ovIt != textureOverrides.end() && !ovIt->second.empty()) {
                    slot.Path = ovIt->second;
                }
            }
            slot.IsSRGB = (ToLowerAscii(tex.ColorSpace) != "linear");
            slot.SamplerPolicy = tex.Sampler;
            outProgram.Textures.push_back(std::move(slot));
        }
    }

    bool ResolveUIMaterialInternal(std::string_view materialPath,
                                   RHI::RHIShaderFormat format,
                                   CanvasMaterialProgram& outProgram,
                                   std::string& outError) {
        outProgram = {};
        outError.clear();
        if (materialPath.empty()) {
            outError = "UI_MAT_EMPTY_PATH: empty UI material path";
            return false;
        }

        const std::string pathKey(materialPath);
        const uint64_t srcGen = (FileSystem::GetSourceGeneration() * 1315423911ull) ^ FileSystem::GetContentRevision();

        bool hasPublished = false;
        PublishedEntry publishedCopy{};
        {
            std::lock_guard<std::mutex> lock(GetState().Mutex);
            if (const auto pubIt = GetState().Published.find(pathKey); pubIt != GetState().Published.end()) {
                hasPublished = true;
                publishedCopy = pubIt->second;
            }
            if (const auto cacheIt = GetState().Cache.find({ pathKey, format }); cacheIt != GetState().Cache.end()) {
                const auto& cached = cacheIt->second;
                bool unchanged = false;
                if (hasPublished) {
                    unchanged = (cached.PublishedRevision == publishedCopy.Revision && publishedCopy.Revision != 0ull);
                } else {
                    unchanged = (cached.PublishedRevision == 0ull && cached.SourceGeneration == srcGen);
                    if (unchanged && cached.LastStat.Exists && !cached.ResolvedPath.empty()) {
                        const auto cur = FileSystem::StatFile(cached.ResolvedPath);
                        const auto& prev = cached.LastStat;
                        unchanged = cur.Exists == prev.Exists && cur.IsRegularFile == prev.IsRegularFile &&
                                    cur.Size == prev.Size && cur.LastWriteTicks == prev.LastWriteTicks &&
                                    cur.WriteRevision == prev.WriteRevision;
                    }
                }
                if (unchanged) {
                    if (!cached.Valid) {
                        outError = cached.Error;
                        return false;
                    }
                    outProgram = cached.Program;
                    return true;
                }
            }
        }

        CachedEntry candidate{};
        candidate.SourceGeneration = srcGen;
        candidate.PublishedRevision = hasPublished ? publishedCopy.Revision : 0ull;

        MaterialGraphDocument graphDoc{};
        std::unordered_map<std::string, MaterialValue> scalarOverrides;
        std::map<std::string, std::string> textureOverrides;

        if (hasPublished) {
            graphDoc = std::move(publishedCopy.Document);
        } else {
            const std::filesystem::path resolved = ResolveAssetOrRawPath(materialPath);
            candidate.ResolvedPath = resolved;
            candidate.LastStat = (!resolved.empty()) ? FileSystem::StatFile(resolved) : FileSystem::FileStatResult{};
            if (resolved.empty()) {
                candidate.Valid = false;
                candidate.Error = "UI_MAT_MISSING: UI material not found: " + pathKey;
                outError = candidate.Error;
                std::lock_guard<std::mutex> lock(GetState().Mutex);
                GetState().Cache.insert_or_assign({ pathKey, format }, std::move(candidate));
                return false;
            }

            const std::string sourceText = FileSystem::ReadTextFile(resolved);
            AssetDocument parsedAsset{};
            std::string parseErr;
            if (!AssetDSL::ParseSource(sourceText, parsedAsset, &parseErr) || !parsedAsset.Root) {
                candidate.Valid = false;
                candidate.Error = "UI_MAT_PARSE_FAILED: " + pathKey + ": " + parseErr;
                outError = candidate.Error;
                std::lock_guard<std::mutex> lock(GetState().Mutex);
                GetState().Cache.insert_or_assign({ pathKey, format }, std::move(candidate));
                return false;
            }

            if (parsedAsset.Kind == AssetKind::MaterialInstance) {
                MaterialInstanceDocument instDoc{};
                MaterialGraphDiagnostic instErr{};
                ResolvedMaterialInstance resolvedInst{};
                if (!MaterialInstanceCodec::Parse(sourceText, instDoc, &instErr) ||
                    !MaterialInstanceResolver::Resolve(instDoc, pathKey, VFSAndDiskLookup, resolvedInst, &instErr)) {
                    candidate.Valid = false;
                    candidate.Error = "UI_INST_RESOLVE_FAILED: " + pathKey + ": " + instErr.Message;
                    outError = candidate.Error;
                    std::lock_guard<std::mutex> lock(GetState().Mutex);
                    GetState().Cache.insert_or_assign({ pathKey, format }, std::move(candidate));
                    return false;
                }
                graphDoc = std::move(resolvedInst.EffectiveMasterGraph);
                for (const auto& [k, v] : resolvedInst.EffectiveScalarOverrides) {
                    scalarOverrides[k] = v;
                }
                textureOverrides = std::move(resolvedInst.EffectiveTextureOverrides);
            } else if (parsedAsset.Kind == AssetKind::Material) {
                MaterialGraphDiagnostic mgErr{};
                if (!MaterialGraph::Parse(sourceText, graphDoc, &mgErr)) {
                    candidate.Valid = false;
                    candidate.Error = "UI_MAT_GRAPH_INVALID: " + pathKey + ": " + mgErr.Message;
                    outError = candidate.Error;
                    std::lock_guard<std::mutex> lock(GetState().Mutex);
                    GetState().Cache.insert_or_assign({ pathKey, format }, std::move(candidate));
                    return false;
                }
            } else {
                candidate.Valid = false;
                candidate.Error = "M020_UI_WRONG_KIND: asset '" + pathKey + "' is not a Material/MaterialInstance";
                outError = candidate.Error;
                std::lock_guard<std::mutex> lock(GetState().Mutex);
                GetState().Cache.insert_or_assign({ pathKey, format }, std::move(candidate));
                return false;
            }
        }

        if (graphDoc.Domain != "UI") {
            candidate.Valid = false;
            candidate.Error = "M020_UI_WRONG_DOMAIN: material '" + pathKey + "' has Domain='" + graphDoc.Domain + "' (expected 'UI')";
            outError = candidate.Error;
            std::lock_guard<std::mutex> lock(GetState().Mutex);
            GetState().Cache.insert_or_assign({ pathKey, format }, std::move(candidate));
            return false;
        }

        CompiledMaterialGraphProgram compiled{};
        MaterialGraphDiagnostic compErr{};
        if (!MaterialGraphProgram::Compile(graphDoc, format, compiled, &compErr) ||
            !compiled.Vertex.IsValid() || !compiled.Fragment.IsValid()) {
            candidate.Valid = false;
            candidate.Error = "UI_MAT_COMPILE_FAILED: " + pathKey + ": " + compErr.Message;
            outError = candidate.Error;
            std::lock_guard<std::mutex> lock(GetState().Mutex);
            GetState().Cache.insert_or_assign({ pathKey, format }, std::move(candidate));
            return false;
        }

        CanvasMaterialProgram prog{};
        prog.Valid = true;
        prog.ShaderKey = compiled.ShaderKey;
        prog.Vertex = std::move(compiled.Vertex);
        prog.Fragment = std::move(compiled.Fragment);
        prog.Reflection = compiled.Reflection;
        prog.BlendMode = MapUIBlendMode(compiled);
        PopulateMaterialParameters(compiled, scalarOverrides, prog);
        PopulateTextureSlots(compiled, textureOverrides, prog);

        {
            std::lock_guard<std::mutex> lock(GetState().Mutex);
            prog.Revision = GetState().NextProgramRevision++;
            candidate.Valid = true;
            candidate.Program = prog;
            GetState().Cache.insert_or_assign({ pathKey, format }, std::move(candidate));
        }

        outProgram = std::move(prog);
        return true;
    }

    struct AutoRegisterUIMaterialResolver {
        AutoRegisterUIMaterialResolver() {
            UIMaterialResolver::RegisterDefaultResolver();
        }
    };

    AutoRegisterUIMaterialResolver s_AutoRegisterUIResolver;

} // namespace

    void UIMaterialResolver::RegisterDefaultResolver() {
        CanvasMaterialResolver::SetProgramResolver(&ResolveUIMaterialInternal);
    }

    void UIMaterialResolver::SetPublishedMaterialGraph(std::string_view materialPath,
                                                       MaterialGraphDocument document) {
        if (materialPath.empty()) return;
        std::lock_guard<std::mutex> lock(GetState().Mutex);
        auto& state = GetState();
        const uint64_t rev = state.NextPublishedRevision++;
        state.Published[std::string(materialPath)] = PublishedEntry{ std::move(document), rev };
        for (auto it = state.Cache.begin(); it != state.Cache.end(); ) {
            if (it->first.Path == materialPath) {
                it = state.Cache.erase(it);
            } else {
                ++it;
            }
        }
    }

    void UIMaterialResolver::ClearPublishedMaterialGraph(std::string_view materialPath) {
        if (materialPath.empty()) return;
        std::lock_guard<std::mutex> lock(GetState().Mutex);
        auto& state = GetState();
        state.Published.erase(std::string(materialPath));
        for (auto it = state.Cache.begin(); it != state.Cache.end(); ) {
            if (it->first.Path == materialPath) {
                it = state.Cache.erase(it);
            } else {
                ++it;
            }
        }
    }

    void UIMaterialResolver::ClearAllCaches() {
        std::lock_guard<std::mutex> lock(GetState().Mutex);
        GetState().Published.clear();
        GetState().Cache.clear();
    }

} // namespace Kite
