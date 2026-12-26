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

#include <Kite/AnimationAssetCodec.hpp>
#include <Kite/AnimationStateMachine.hpp>
#include <Kite/Compression.hpp>
#include <Kite/FileSystem.hpp>
#include <Kite/Path.hpp>
#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <cstring>
#include <limits>
#include <iomanip>
#include <locale>
#include <unordered_set>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace Kite {

    namespace {
        void SetNumericText(AssetBlock& block,const std::string& key,std::string text) {
            for (auto& property : block.Properties) if (property.Key==key) { property.RawValue=std::move(text); return; }
            block.Properties.push_back({key,std::move(text)});
        }
        void SetPreciseNumber(AssetBlock& block,const std::string& key,float value) {
            std::ostringstream stream; stream.imbue(std::locale::classic());
            stream << std::setprecision(std::numeric_limits<float>::max_digits10) << value;
            SetNumericText(block,key,stream.str());
        }
        template<glm::length_t N,glm::qualifier Q>
        void SetPreciseNumber(AssetBlock& block,const std::string& key,const glm::vec<N,float,Q>& value) {
            std::ostringstream stream; stream.imbue(std::locale::classic());
            stream << std::setprecision(std::numeric_limits<float>::max_digits10) << '[';
            for (glm::length_t i=0;i<N;++i) { if (i) stream << ", "; stream << value[i]; }
            stream << ']'; SetNumericText(block,key,stream.str());
        }
    }

    // -------------------------------------------------------------------------
    // Atomic File IO Utilities (forwarded to Core FileSystem)
    // -------------------------------------------------------------------------

    bool AnimationAssetCodec::WriteTextFileAtomically(const std::string& filepath, const std::string& text, std::string* outError) {
        return FileSystem::WriteTextFileAtomically(PathFromUtf8(filepath), text, outError);
    }

    bool AnimationAssetCodec::WriteBinaryFileAtomically(const std::string& filepath, const void* data, size_t size, std::string* outError) {
        return FileSystem::WriteBinaryFileAtomically(filepath, data, size, outError);
    }

    // -------------------------------------------------------------------------
    // Skeleton Codec
    // -------------------------------------------------------------------------

    bool AnimationAssetCodec::EncodeSkeleton(const SkeletonDefinition& def, AssetDocument& outDoc) {
        if (!def.Validate()) return false;
        outDoc.Kind = AssetKind::Skeleton;
        auto root = std::make_shared<AssetBlock>();
        root->Type = "Skeleton";
        root->SetString("id", def.Id);
        root->SetString("name", def.Name);
        root->SetUInt("version", def.SchemaVersion);
        root->SetString("signature", def.CompatibilitySignature.empty() ? SkeletonDefinition::ComputeSignature(def.Bones) : def.CompatibilitySignature);

        for (const auto& bone : def.Bones) {
            auto bBlock = std::make_shared<AssetBlock>();
            bBlock->Type = "Bone";
            bBlock->SetString("name", bone.Name);
            bBlock->SetInt("parentId", bone.ParentID);

            BoneTransform bt;
            if (bone.HasExplicitBindTRS) {
                bt.Translation = bone.BindTranslation;
                bt.Rotation = bone.BindRotation;
                bt.Scale = bone.BindScale;
            } else {
                bone.GetBindTransform(bt);
            }
            bBlock->SetBool("explicitBindTRS", bone.HasExplicitBindTRS);
            SetPreciseNumber(*bBlock, "translation", bt.Translation);
            SetPreciseNumber(*bBlock, "rotation", glm::vec4(bt.Rotation.x, bt.Rotation.y, bt.Rotation.z, bt.Rotation.w));
            SetPreciseNumber(*bBlock, "scale", bt.Scale);
            for (int column = 0; column < 4; ++column) {
                SetPreciseNumber(*bBlock, "local" + std::to_string(column), bone.LocalTransform[column]);
                SetPreciseNumber(*bBlock, "inverseBind" + std::to_string(column), bone.InverseBindMatrix[column]);
            }

            root->Children.push_back(bBlock);
        }

        outDoc.Root = root;
        return true;
    }

    bool AnimationAssetCodec::DecodeSkeleton(const AssetDocument& doc, SkeletonDefinition& outDef, std::string* outError) {
        SkeletonDefinition candidate;
        if (!doc.Root || doc.Root->Type != "Skeleton") {
            if (outError) *outError = "Document root is not of type Skeleton";
            return false;
        }

        candidate.Id = doc.Root->GetString("id");
        candidate.Name = doc.Root->GetString("name");
        candidate.SchemaVersion = doc.Root->GetUInt("version", 1);
        candidate.CompatibilitySignature = doc.Root->GetString("signature");
        candidate.Bones.clear();

        for (const auto& child : doc.Root->Children) {
            if (child->Type == "Bone") {
                Bone b;
                b.Name = child->GetString("name");
                b.ParentID = child->GetInt("parentId", -1);
                glm::vec3 t = child->GetVec3("translation", glm::vec3(0.0f));
                glm::vec4 r = child->GetVec4("rotation", glm::vec4(0.0f, 0.0f, 0.0f, 1.0f));
                glm::vec3 s = child->GetVec3("scale", glm::vec3(1.0f));
                BoneTransform bt(t, glm::quat(r.w, r.x, r.y, r.z), s);
                b.HasExplicitBindTRS = child->GetBool("explicitBindTRS", false);
                b.BindTranslation = t; b.BindRotation = bt.Rotation; b.BindScale = s;
                b.LocalTransform = bt.ToMatrix();
                for (int column = 0; column < 4; ++column) {
                    const auto key = "inverseBind" + std::to_string(column);
                    if (!child->HasProperty(key)) {
                        if (outError) *outError = "Skeleton asset lacks inverse binds; reimport the source rig.";
                        return false;
                    }
                    b.InverseBindMatrix[column] = child->GetVec4(key);
                    if (child->HasProperty("local" + std::to_string(column)))
                        b.LocalTransform[column] = child->GetVec4("local" + std::to_string(column));
                }
                candidate.Bones.push_back(b);
            }
        }

        if (candidate.CompatibilitySignature.empty()) {
            candidate.CompatibilitySignature = SkeletonDefinition::ComputeSignature(candidate.Bones);
        }

        std::vector<std::string> errors;
        if (!candidate.Validate(&errors)) {
            if (outError) *outError = errors.empty() ? "Invalid animation asset" : errors.front();
            return false;
        }
        outDef = std::move(candidate);
        return true;
    }

    bool AnimationAssetCodec::SaveSkeleton(const std::string& filepath, const SkeletonDefinition& def, std::string* outError) {
        AssetDocument doc;
        if (!EncodeSkeleton(def, doc)) {
            if (outError) *outError = "Failed to encode skeleton";
            return false;
        }
        std::string text = AssetDSL::SerializeDocument(doc);
        return FileSystem::WriteIdentifiedTextFile(PathFromUtf8(filepath), text, outError);
    }

    bool AnimationAssetCodec::LoadSkeleton(const std::string& filepath, SkeletonDefinition& outDef, std::string* outError) {
        std::string content = FileSystem::ReadTextFile(PathFromUtf8(filepath));
        if (content.empty() && !FileSystem::Exists(PathFromUtf8(filepath))) {
            if (outError) *outError = "Skeleton file not found: " + filepath;
            return false;
        }
        AssetDocument doc;
        if (!AssetDSL::ParseSource(content, doc, outError)) {
            return false;
        }
        return DecodeSkeleton(doc, outDef, outError);
    }

    // -------------------------------------------------------------------------
    // Skeletal Mesh Codec
    // -------------------------------------------------------------------------

    bool AnimationAssetCodec::EncodeSkeletalMesh(const SkeletalMeshDefinition& def, AssetDocument& outDoc) {
        if (!def.Validate()) return false;
        outDoc.Kind = AssetKind::SkeletalMesh;
        auto root = std::make_shared<AssetBlock>();
        root->Type = "SkeletalMesh";
        root->SetString("id", def.Id);
        root->SetString("name", def.Name);
        root->SetUInt("version", def.SchemaVersion);
        root->SetString("skeletonRef", def.SkeletonRef);
        root->SetString("geometryRef", def.GeometryRef);
        root->SetString("sourceImportPath", def.SourceImportPath);
        for (const auto& slot : def.MaterialSlots) {
            auto slotBlock = std::make_shared<AssetBlock>();
            slotBlock->Type = "MaterialSlot";
            slotBlock->SetString("id", slot.Id);
            slotBlock->SetString("name", slot.Name);
            if (!slot.DefaultMaterialRef.empty()) {
                slotBlock->SetString("defaultMaterialRef", slot.DefaultMaterialRef);
            }
            root->Children.push_back(slotBlock);
        }

        outDoc.Root = root;
        return true;
    }

    bool AnimationAssetCodec::DecodeSkeletalMesh(const AssetDocument& doc, SkeletalMeshDefinition& outDef, std::string* outError) {
        SkeletalMeshDefinition candidate;
        if (!doc.Root || doc.Root->Type != "SkeletalMesh") {
            if (outError) *outError = "Document root is not of type SkeletalMesh";
            return false;
        }

        candidate.Id = doc.Root->GetString("id");
        candidate.Name = doc.Root->GetString("name");
        candidate.SchemaVersion = doc.Root->GetUInt("version", 1);
        candidate.SkeletonRef = doc.Root->GetString("skeletonRef");
        candidate.GeometryRef = doc.Root->GetString("geometryRef");
        candidate.SourceImportPath = doc.Root->GetString("sourceImportPath");

        if (doc.Root->HasProperty("materialSlots")) {
            if (outError) *outError = "Legacy string-array materialSlots is not supported; use MaterialSlot blocks";
            return false;
        }

        candidate.MaterialSlots.clear();
        for (const auto& child : doc.Root->Children) {
            if (child->Type == "MaterialSlot") {
                SkeletalMaterialSlot slot;
                slot.Id = child->GetString("id");
                slot.Name = child->GetString("name");
                slot.DefaultMaterialRef = child->GetString("defaultMaterialRef");
                candidate.MaterialSlots.push_back(std::move(slot));
            }
        }

        std::vector<std::string> errors;
        if (!candidate.Validate(&errors)) {
            if (outError) *outError = errors.empty() ? "Invalid animation asset" : errors.front();
            return false;
        }
        outDef = std::move(candidate);
        return true;
    }

    bool AnimationAssetCodec::SaveSkeletalMesh(const std::string& filepath, const SkeletalMeshDefinition& def, std::string* outError) {
        AssetDocument doc;
        if (!EncodeSkeletalMesh(def, doc)) {
            if (outError) *outError = "Failed to encode skeletal mesh";
            return false;
        }
        std::string text = AssetDSL::SerializeDocument(doc);
        return FileSystem::WriteIdentifiedTextFile(PathFromUtf8(filepath), text, outError);
    }

    bool AnimationAssetCodec::LoadSkeletalMesh(const std::string& filepath, SkeletalMeshDefinition& outDef, std::string* outError) {
        std::string content = FileSystem::ReadTextFile(PathFromUtf8(filepath));
        if (content.empty() && !FileSystem::Exists(PathFromUtf8(filepath))) {
            if (outError) *outError = "Skeletal mesh file not found: " + filepath;
            return false;
        }
        AssetDocument doc;
        if (!AssetDSL::ParseSource(content, doc, outError)) {
            return false;
        }
        return DecodeSkeletalMesh(doc, outDef, outError);
    }

    // -------------------------------------------------------------------------
    // Animation Clip Codec
    // -------------------------------------------------------------------------

    static std::string RootMotionModeToString(RootMotionMode mode) {
        switch (mode) {
            case RootMotionMode::None: return "None";
            case RootMotionMode::RootBone: return "RootBone";
            case RootMotionMode::LocomotionBone: return "LocomotionBone";
            default: return "Unknown";
        }
    }

    static RootMotionMode StringToRootMotionMode(const std::string& str) {
        if (str == "None") return RootMotionMode::None;
        if (str == "RootBone") return RootMotionMode::RootBone;
        if (str == "LocomotionBone") return RootMotionMode::LocomotionBone;
        return RootMotionMode(255);
    }

    namespace {
        constexpr char kAnimBinMagic[4] = { 'K', 'A', 'B', 'N' };
        constexpr uint32_t kAnimBinVersion = 1u;
        constexpr uint32_t kAnimBinFlagLZ4 = 1u;
        constexpr uint32_t kAnimBinMaxPayloadBytes = 256u * 1024u * 1024u;
        constexpr uint8_t kChanFlagPosTangents = 1u << 0;
        constexpr uint8_t kChanFlagRotTangents = 1u << 1;
        constexpr uint8_t kChanFlagScaleTangents = 1u << 2;

        template <typename T>
        void AppendPod(std::vector<uint8_t>& buf, const T& val) {
            const uint8_t* ptr = reinterpret_cast<const uint8_t*>(&val);
            buf.insert(buf.end(), ptr, ptr + sizeof(T));
        }

        template <typename T>
        bool ReadPod(std::span<const uint8_t> src, size_t& offset, T& outVal) {
            if (offset > src.size() || src.size() - offset < sizeof(T)) return false;
            std::memcpy(&outVal, src.data() + offset, sizeof(T));
            offset += sizeof(T);
            return true;
        }

        template <typename K>
        bool KeysNeedTangents(AnimationInterpolation interp, const std::vector<K>& keys) {
            if (interp == AnimationInterpolation::CubicSpline) return true;
            for (const auto& k : keys) {
                if (k.InTangent.x != 0.0f || k.InTangent.y != 0.0f || k.InTangent.z != 0.0f || k.InTangent.w != 0.0f ||
                    k.OutTangent.x != 0.0f || k.OutTangent.y != 0.0f || k.OutTangent.z != 0.0f || k.OutTangent.w != 0.0f) {
                    return true;
                }
            }
            return false;
        }

        bool IsPathInsideDirectory(const std::filesystem::path& filePath, const std::filesystem::path& dirPath) {
            if (filePath.empty() || dirPath.empty()) return false;
            std::error_code ec;
            auto absFile = std::filesystem::weakly_canonical(filePath, ec);
            if (ec) { ec.clear(); absFile = std::filesystem::absolute(filePath, ec).lexically_normal(); }
            auto absDir = std::filesystem::weakly_canonical(dirPath, ec);
            if (ec) { ec.clear(); absDir = std::filesystem::absolute(dirPath, ec).lexically_normal(); }
            std::string f = PathToUtf8(absFile);
            std::string d = PathToUtf8(absDir);
            if (!d.empty() && d.back() != '/') d.push_back('/');
#ifdef _WIN32
            std::transform(f.begin(), f.end(), f.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            std::transform(d.begin(), d.end(), d.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
#endif
            return f.size() > d.size() && f.compare(0, d.size(), d) == 0;
        }

        std::string ComputeDefaultChannelDataRef(const std::string& clipFilepath) {
            std::filesystem::path binPath = PathFromUtf8(clipFilepath);
            binPath.replace_extension(".animbin");
            return PathToUtf8(binPath.filename());
        }

        std::string ResolveChannelSidecarPathForRead(const std::string& channelDataRef, const std::string& ownerClipFilepath) {
            if (channelDataRef.empty()) return {};
            const std::filesystem::path ownerDir = PathFromUtf8(ownerClipFilepath).parent_path();
            const std::filesystem::path refPath = PathFromUtf8(channelDataRef);
            const std::filesystem::path relCand = (ownerDir / refPath).lexically_normal();
            if (FileSystem::Exists(relCand)) {
                return PathToUtf8(relCand);
            }
            const std::string resolved = ResolveAnimationReference(channelDataRef, ownerClipFilepath);
            if (!resolved.empty() && FileSystem::Exists(PathFromUtf8(resolved))) {
                return resolved;
            }
            if (channelDataRef.find('/') != std::string::npos || channelDataRef.find('\\') != std::string::npos) {
                const std::filesystem::path sibCand = (ownerDir / refPath.filename()).lexically_normal();
                if (FileSystem::Exists(sibCand)) {
                    return PathToUtf8(sibCand);
                }
            }
            return resolved;
        }

        std::string ResolveChannelSidecarPathForWrite(const std::string& channelDataRef, const std::string& ownerClipFilepath) {
            const std::filesystem::path ownerPath = PathFromUtf8(ownerClipFilepath);
            if (channelDataRef.empty()) {
                std::filesystem::path p = ownerPath;
                p.replace_extension(".animbin");
                return PathToUtf8(p);
            }
            const std::filesystem::path refPath = PathFromUtf8(channelDataRef);
            if (refPath.is_absolute()) {
                return PathToUtf8(refPath.lexically_normal());
            }
            const std::filesystem::path& assetDir = FileSystem::GetAssetDirectory();
            if (!assetDir.empty() &&
                (channelDataRef.find('/') != std::string::npos || channelDataRef.find('\\') != std::string::npos) &&
                IsPathInsideDirectory(ownerPath, assetDir)) {
                return PathToUtf8((assetDir / refPath).lexically_normal());
            }
            return PathToUtf8((ownerPath.parent_path() / refPath).lexically_normal());
        }
    } // namespace

    bool AnimationAssetCodec::EncodeChannelsBinary(const std::vector<AnimationChannel>& channels,
                                                   std::vector<uint8_t>& outBytes,
                                                   std::string* outError) {
        outBytes.clear();
        if (outError) outError->clear();

        std::vector<uint8_t> payload;
        const uint32_t chanCount = static_cast<uint32_t>(channels.size());
        AppendPod(payload, chanCount);

        for (const auto& ch : channels) {
            if (ch.BoneName.size() > 65535u) {
                if (outError) *outError = "Bone name exceeds maximum length in .animbin";
                return false;
            }
            const uint32_t nameLen = static_cast<uint32_t>(ch.BoneName.size());
            AppendPod(payload, nameLen);
            payload.insert(payload.end(), ch.BoneName.begin(), ch.BoneName.end());
            const int32_t boneIdx = ch.BoneIndex;
            AppendPod(payload, boneIdx);

            const bool posTan = KeysNeedTangents(ch.PositionsInterpolation, ch.Positions);
            const bool rotTan = KeysNeedTangents(ch.RotationsInterpolation, ch.Rotations);
            const bool scaleTan = KeysNeedTangents(ch.ScalesInterpolation, ch.Scales);
            const uint8_t posInterp = static_cast<uint8_t>(ch.PositionsInterpolation);
            const uint8_t rotInterp = static_cast<uint8_t>(ch.RotationsInterpolation);
            const uint8_t scaleInterp = static_cast<uint8_t>(ch.ScalesInterpolation);
            uint8_t chFlags = 0u;
            if (posTan) chFlags |= kChanFlagPosTangents;
            if (rotTan) chFlags |= kChanFlagRotTangents;
            if (scaleTan) chFlags |= kChanFlagScaleTangents;
            AppendPod(payload, posInterp);
            AppendPod(payload, rotInterp);
            AppendPod(payload, scaleInterp);
            AppendPod(payload, chFlags);

            const uint32_t posCount = static_cast<uint32_t>(ch.Positions.size());
            const uint32_t rotCount = static_cast<uint32_t>(ch.Rotations.size());
            const uint32_t scaleCount = static_cast<uint32_t>(ch.Scales.size());
            AppendPod(payload, posCount);
            AppendPod(payload, rotCount);
            AppendPod(payload, scaleCount);

            for (const auto& k : ch.Positions) {
                AppendPod(payload, k.TimeStamp);
                AppendPod(payload, k.Value.x);
                AppendPod(payload, k.Value.y);
                AppendPod(payload, k.Value.z);
                if (posTan) {
                    AppendPod(payload, k.InTangent.x);
                    AppendPod(payload, k.InTangent.y);
                    AppendPod(payload, k.InTangent.z);
                    AppendPod(payload, k.InTangent.w);
                    AppendPod(payload, k.OutTangent.x);
                    AppendPod(payload, k.OutTangent.y);
                    AppendPod(payload, k.OutTangent.z);
                    AppendPod(payload, k.OutTangent.w);
                }
            }
            for (const auto& k : ch.Rotations) {
                AppendPod(payload, k.TimeStamp);
                AppendPod(payload, k.Value.x);
                AppendPod(payload, k.Value.y);
                AppendPod(payload, k.Value.z);
                AppendPod(payload, k.Value.w);
                if (rotTan) {
                    AppendPod(payload, k.InTangent.x);
                    AppendPod(payload, k.InTangent.y);
                    AppendPod(payload, k.InTangent.z);
                    AppendPod(payload, k.InTangent.w);
                    AppendPod(payload, k.OutTangent.x);
                    AppendPod(payload, k.OutTangent.y);
                    AppendPod(payload, k.OutTangent.z);
                    AppendPod(payload, k.OutTangent.w);
                }
            }
            for (const auto& k : ch.Scales) {
                AppendPod(payload, k.TimeStamp);
                AppendPod(payload, k.Value.x);
                AppendPod(payload, k.Value.y);
                AppendPod(payload, k.Value.z);
                if (scaleTan) {
                    AppendPod(payload, k.InTangent.x);
                    AppendPod(payload, k.InTangent.y);
                    AppendPod(payload, k.InTangent.z);
                    AppendPod(payload, k.InTangent.w);
                    AppendPod(payload, k.OutTangent.x);
                    AppendPod(payload, k.OutTangent.y);
                    AppendPod(payload, k.OutTangent.z);
                    AppendPod(payload, k.OutTangent.w);
                }
            }
        }

        if (payload.size() > kAnimBinMaxPayloadBytes) {
            if (outError) *outError = "Animation channel payload exceeds 256 MB limit";
            return false;
        }

        const uint32_t uncompressedSize = static_cast<uint32_t>(payload.size());
        uint32_t flags = 0u;
        std::vector<uint8_t> compressed;
        const bool useLz4 = !payload.empty() &&
            CompressLZ4(std::span<const uint8_t>(payload.data(), payload.size()), compressed, false, 9, nullptr) &&
            compressed.size() < payload.size();
        const std::vector<uint8_t>& body = useLz4 ? compressed : payload;
        if (useLz4) flags |= kAnimBinFlagLZ4;

        outBytes.reserve(16u + body.size());
        outBytes.insert(outBytes.end(), kAnimBinMagic, kAnimBinMagic + 4);
        AppendPod(outBytes, kAnimBinVersion);
        AppendPod(outBytes, flags);
        AppendPod(outBytes, uncompressedSize);
        outBytes.insert(outBytes.end(), body.begin(), body.end());
        return true;
    }

    bool AnimationAssetCodec::DecodeChannelsBinary(std::span<const uint8_t> bytes,
                                                   std::vector<AnimationChannel>& outChannels,
                                                   std::string* outError) {
        outChannels.clear();
        if (outError) outError->clear();

        if (bytes.size() < 16u || std::memcmp(bytes.data(), kAnimBinMagic, 4) != 0) {
            if (outError) *outError = "Invalid .animbin header magic (expected KABN)";
            return false;
        }
        size_t hdrOff = 4u;
        uint32_t version = 0u;
        uint32_t flags = 0u;
        uint32_t uncompressedSize = 0u;
        if (!ReadPod(bytes, hdrOff, version) || !ReadPod(bytes, hdrOff, flags) || !ReadPod(bytes, hdrOff, uncompressedSize)) {
            if (outError) *outError = "Truncated .animbin header";
            return false;
        }
        if (version != kAnimBinVersion) {
            if (outError) *outError = "Unsupported .animbin version: " + std::to_string(version);
            return false;
        }
        if (uncompressedSize > kAnimBinMaxPayloadBytes) {
            if (outError) *outError = "Corrupt .animbin uncompressed payload size";
            return false;
        }

        const std::span<const uint8_t> body = bytes.subspan(16u);
        std::vector<uint8_t> decompressed;
        std::span<const uint8_t> payload;
        if ((flags & kAnimBinFlagLZ4) != 0u) {
            if (!DecompressLZ4(body, uncompressedSize, decompressed, outError)) {
                if (outError && outError->empty()) *outError = "LZ4 decompression failed on .animbin";
                return false;
            }
            payload = std::span<const uint8_t>(decompressed.data(), decompressed.size());
        } else {
            if (body.size() < uncompressedSize) {
                if (outError) *outError = "Truncated uncompressed .animbin payload";
                return false;
            }
            payload = body.subspan(0u, uncompressedSize);
        }

        size_t off = 0u;
        uint32_t chanCount = 0u;
        if (!ReadPod(payload, off, chanCount) || chanCount > 65536u) {
            if (outError) *outError = "Invalid channel count in .animbin";
            return false;
        }

        std::vector<AnimationChannel> result;
        result.reserve(chanCount);
        for (uint32_t c = 0u; c < chanCount; ++c) {
            uint32_t nameLen = 0u;
            if (!ReadPod(payload, off, nameLen) || nameLen > 65535u || off > payload.size() || payload.size() - off < nameLen) {
                if (outError) *outError = "Corrupt bone name in .animbin";
                return false;
            }
            AnimationChannel ch;
            ch.BoneName.assign(reinterpret_cast<const char*>(payload.data() + off), nameLen);
            off += nameLen;

            int32_t boneIdx = -1;
            uint8_t posInterp = 1u, rotInterp = 1u, scaleInterp = 1u, chFlags = 0u;
            uint32_t posCount = 0u, rotCount = 0u, scaleCount = 0u;
            if (!ReadPod(payload, off, boneIdx) ||
                !ReadPod(payload, off, posInterp) ||
                !ReadPod(payload, off, rotInterp) ||
                !ReadPod(payload, off, scaleInterp) ||
                !ReadPod(payload, off, chFlags) ||
                !ReadPod(payload, off, posCount) ||
                !ReadPod(payload, off, rotCount) ||
                !ReadPod(payload, off, scaleCount)) {
                if (outError) *outError = "Truncated channel header in .animbin";
                return false;
            }
            ch.BoneIndex = boneIdx;
            ch.PositionsInterpolation = static_cast<AnimationInterpolation>(posInterp);
            ch.RotationsInterpolation = static_cast<AnimationInterpolation>(rotInterp);
            ch.ScalesInterpolation = static_cast<AnimationInterpolation>(scaleInterp);

            const bool posTan = (chFlags & kChanFlagPosTangents) != 0u;
            const bool rotTan = (chFlags & kChanFlagRotTangents) != 0u;
            const bool scaleTan = (chFlags & kChanFlagScaleTangents) != 0u;

            const size_t posKeyBytes = sizeof(float) * (posTan ? 12u : 4u);
            const size_t rotKeyBytes = sizeof(float) * (rotTan ? 13u : 5u);
            const size_t scaleKeyBytes = sizeof(float) * (scaleTan ? 12u : 4u);
            const size_t rem = payload.size() - off;
            if (static_cast<uint64_t>(posCount) * posKeyBytes +
                static_cast<uint64_t>(rotCount) * rotKeyBytes +
                static_cast<uint64_t>(scaleCount) * scaleKeyBytes > rem) {
                if (outError) *outError = "Truncated keyframe stream in .animbin";
                return false;
            }

            ch.Positions.resize(posCount);
            for (uint32_t i = 0u; i < posCount; ++i) {
                auto& k = ch.Positions[i];
                ReadPod(payload, off, k.TimeStamp);
                ReadPod(payload, off, k.Value.x);
                ReadPod(payload, off, k.Value.y);
                ReadPod(payload, off, k.Value.z);
                if (posTan) {
                    ReadPod(payload, off, k.InTangent.x);
                    ReadPod(payload, off, k.InTangent.y);
                    ReadPod(payload, off, k.InTangent.z);
                    ReadPod(payload, off, k.InTangent.w);
                    ReadPod(payload, off, k.OutTangent.x);
                    ReadPod(payload, off, k.OutTangent.y);
                    ReadPod(payload, off, k.OutTangent.z);
                    ReadPod(payload, off, k.OutTangent.w);
                }
            }
            ch.Rotations.resize(rotCount);
            for (uint32_t i = 0u; i < rotCount; ++i) {
                auto& k = ch.Rotations[i];
                ReadPod(payload, off, k.TimeStamp);
                ReadPod(payload, off, k.Value.x);
                ReadPod(payload, off, k.Value.y);
                ReadPod(payload, off, k.Value.z);
                ReadPod(payload, off, k.Value.w);
                if (rotTan) {
                    ReadPod(payload, off, k.InTangent.x);
                    ReadPod(payload, off, k.InTangent.y);
                    ReadPod(payload, off, k.InTangent.z);
                    ReadPod(payload, off, k.InTangent.w);
                    ReadPod(payload, off, k.OutTangent.x);
                    ReadPod(payload, off, k.OutTangent.y);
                    ReadPod(payload, off, k.OutTangent.z);
                    ReadPod(payload, off, k.OutTangent.w);
                }
            }
            ch.Scales.resize(scaleCount);
            for (uint32_t i = 0u; i < scaleCount; ++i) {
                auto& k = ch.Scales[i];
                ReadPod(payload, off, k.TimeStamp);
                ReadPod(payload, off, k.Value.x);
                ReadPod(payload, off, k.Value.y);
                ReadPod(payload, off, k.Value.z);
                if (scaleTan) {
                    ReadPod(payload, off, k.InTangent.x);
                    ReadPod(payload, off, k.InTangent.y);
                    ReadPod(payload, off, k.InTangent.z);
                    ReadPod(payload, off, k.InTangent.w);
                    ReadPod(payload, off, k.OutTangent.x);
                    ReadPod(payload, off, k.OutTangent.y);
                    ReadPod(payload, off, k.OutTangent.z);
                    ReadPod(payload, off, k.OutTangent.w);
                }
            }

            result.push_back(std::move(ch));
        }

        outChannels = std::move(result);
        return true;
    }

    bool AnimationAssetCodec::EncodeAnimationClip(const AnimationClipDefinition& def, AssetDocument& outDoc) {
        if (!def.Validate()) return false;
        outDoc.Kind = AssetKind::AnimationClip;
        auto root = std::make_shared<AssetBlock>();
        root->Type = "AnimationClip";
        root->SetString("id", def.Id);
        root->SetString("name", def.Name);
        root->SetUInt("version", def.SchemaVersion);
        root->SetString("skeletonRef", def.SkeletonRef);
        root->SetString("signature", def.CompatibilitySignature);
        if (!def.ChannelDataRef.empty()) {
            root->SetString("channelDataRef", def.ChannelDataRef);
        }
        SetPreciseNumber(*root, "duration", def.Duration);
        SetPreciseNumber(*root, "frameRate", def.FrameRate);

        if (def.ChannelDataRef.empty()) {
            for (const auto& ch : def.Channels) {
            auto chBlock = std::make_shared<AssetBlock>();
            chBlock->Type = "Channel";
            chBlock->SetString("boneName", ch.BoneName);
            chBlock->SetInt("boneIndex", ch.BoneIndex);
            chBlock->SetUInt("positionInterpolation", uint32_t(ch.PositionsInterpolation));
            chBlock->SetUInt("rotationInterpolation", uint32_t(ch.RotationsInterpolation));
            chBlock->SetUInt("scaleInterpolation", uint32_t(ch.ScalesInterpolation));

            for (const auto& k : ch.Positions) {
                auto kBlock = std::make_shared<AssetBlock>();
                kBlock->Type = "PosKey";
                SetPreciseNumber(*kBlock, "time", k.TimeStamp);
                SetPreciseNumber(*kBlock, "inTangent", k.InTangent);
                SetPreciseNumber(*kBlock, "outTangent", k.OutTangent);
                SetPreciseNumber(*kBlock, "val", k.Value);
                chBlock->Children.push_back(kBlock);
            }
            for (const auto& k : ch.Rotations) {
                auto kBlock = std::make_shared<AssetBlock>();
                kBlock->Type = "RotKey";
                SetPreciseNumber(*kBlock, "time", k.TimeStamp);
                SetPreciseNumber(*kBlock, "inTangent", k.InTangent);
                SetPreciseNumber(*kBlock, "outTangent", k.OutTangent);
                SetPreciseNumber(*kBlock, "val", glm::vec4(k.Value.x, k.Value.y, k.Value.z, k.Value.w));
                chBlock->Children.push_back(kBlock);
            }
            for (const auto& k : ch.Scales) {
                auto kBlock = std::make_shared<AssetBlock>();
                kBlock->Type = "ScaleKey";
                SetPreciseNumber(*kBlock, "time", k.TimeStamp);
                SetPreciseNumber(*kBlock, "inTangent", k.InTangent);
                SetPreciseNumber(*kBlock, "outTangent", k.OutTangent);
                SetPreciseNumber(*kBlock, "val", k.Value);
                chBlock->Children.push_back(kBlock);
            }

            root->Children.push_back(chBlock);
        }
        }

        for (const auto& ev : def.Events) {
            auto evBlock = std::make_shared<AssetBlock>();
            evBlock->Type = "Event";
            evBlock->SetString("id", ev.Id);
            evBlock->SetString("name", ev.Name);
            SetPreciseNumber(*evBlock, "time", ev.Time);
            if (!ev.StringParam.empty()) evBlock->SetString("stringParam", ev.StringParam);
            if (ev.FloatParam != 0.0f) SetPreciseNumber(*evBlock, "floatParam", ev.FloatParam);
            if (ev.IntParam != 0) evBlock->SetInt("intParam", ev.IntParam);
            if (!ev.JointRef.empty()) evBlock->SetString("jointRef", ev.JointRef);
            root->Children.push_back(evBlock);
        }

        for (const auto& marker : def.SyncMarkers) {
            auto markerBlock = std::make_shared<AssetBlock>();
            markerBlock->Type = "SyncMarker";
            markerBlock->SetString("id", marker.Id);
            markerBlock->SetString("name", marker.Name);
            SetPreciseNumber(*markerBlock, "time", marker.Time);
            root->Children.push_back(markerBlock);
        }

        for (const auto& win : def.MotionWarpWindows) {
            auto winBlock = std::make_shared<AssetBlock>();
            winBlock->Type = "MotionWarpWindow";
            winBlock->SetString("id", win.Id);
            winBlock->SetString("windowName", win.WindowName);
            winBlock->SetString("warpTargetName", win.WarpTargetName);
            SetPreciseNumber(*winBlock, "startTime", win.StartTime);
            SetPreciseNumber(*winBlock, "endTime", win.EndTime);
            winBlock->SetBool("warpTranslation", win.WarpTranslation);
            winBlock->SetBool("warpRotation", win.WarpRotation);
            if (win.WarpVertical) winBlock->SetBool("warpVertical", true);
            if (win.MaxTranslationSpeed > 0.0f) SetPreciseNumber(*winBlock, "maxTranslationSpeed", win.MaxTranslationSpeed);
            if (win.MaxYawRateRadians > 0.0f) SetPreciseNumber(*winBlock, "maxYawRateRadians", win.MaxYawRateRadians);
            if (win.WarpWeight < 0.9999f) SetPreciseNumber(*winBlock, "warpWeight", win.WarpWeight);
            root->Children.push_back(winBlock);
        }

        for (const auto& psw : def.PoseSearchWindows) {
            auto pswBlock = std::make_shared<AssetBlock>();
            pswBlock->Type = "PoseSearchWindow";
            if (!psw.Id.empty()) pswBlock->SetString("id", psw.Id);
            const char* kindStr = "BlockTransition";
            if (psw.Kind == PoseSearchWindowKind::ModifyCost) kindStr = "ModifyCost";
            else if (psw.Kind == PoseSearchWindowKind::BranchIn) kindStr = "BranchIn";
            else if (psw.Kind == PoseSearchWindowKind::Event) kindStr = "Event";
            pswBlock->SetString("kind", kindStr);
            SetPreciseNumber(*pswBlock, "startTime", psw.StartTime);
            SetPreciseNumber(*pswBlock, "endTime", psw.EndTime);
            if (std::abs(psw.CostBias) > 1e-6f) SetPreciseNumber(*pswBlock, "costBias", psw.CostBias);
            if (!psw.Tag.empty()) pswBlock->SetString("tag", psw.Tag);
            root->Children.push_back(pswBlock);
        }

        if (def.RootMotion.Mode != RootMotionMode::None ||
            !def.RootMotion.LocomotionBone.empty() ||
            def.RootMotion.ExtractTranslationX ||
            def.RootMotion.ExtractTranslationY ||
            def.RootMotion.ExtractTranslationZ ||
            def.RootMotion.ExtractYaw) {
            auto rmBlock = std::make_shared<AssetBlock>();
            rmBlock->Type = "RootMotion";
            rmBlock->SetString("mode", RootMotionModeToString(def.RootMotion.Mode));
            if (!def.RootMotion.LocomotionBone.empty()) {
                rmBlock->SetString("locomotionBone", def.RootMotion.LocomotionBone);
            }
            rmBlock->SetBool("extractTranslationX", def.RootMotion.ExtractTranslationX);
            if (def.RootMotion.ExtractTranslationY) {
                rmBlock->SetBool("extractTranslationY", true);
            }
            rmBlock->SetBool("extractTranslationZ", def.RootMotion.ExtractTranslationZ);
            rmBlock->SetBool("extractYaw", def.RootMotion.ExtractYaw);
            root->Children.push_back(rmBlock);
        }

        for (const auto& curve : def.Curves) {
            auto curveBlock = std::make_shared<AssetBlock>();
            curveBlock->Type = "FloatCurve";
            if (!curve.Id.empty()) curveBlock->SetString("id", curve.Id);
            curveBlock->SetString("name", curve.Name);
            curveBlock->SetUInt("interpolation", uint32_t(curve.Interpolation));
            for (const auto& k : curve.Keys) {
                auto kBlock = std::make_shared<AssetBlock>();
                kBlock->Type = "FloatKey";
                SetPreciseNumber(*kBlock, "time", k.TimeStamp);
                SetPreciseNumber(*kBlock, "val", k.Value);
                SetPreciseNumber(*kBlock, "inTangent", k.InTangent);
                SetPreciseNumber(*kBlock, "outTangent", k.OutTangent);
                curveBlock->Children.push_back(kBlock);
            }
            root->Children.push_back(curveBlock);
        }

        if (def.RetargetProvenance.has_value()) {
            const auto& prov = *def.RetargetProvenance;
            auto provBlock = std::make_shared<AssetBlock>();
            provBlock->Type = "RetargetProvenance";
            if (!prov.SourceClipRef.empty()) provBlock->SetString("sourceClipRef", prov.SourceClipRef);
            if (!prov.SourceClipId.empty()) provBlock->SetString("sourceClipId", prov.SourceClipId);
            if (!prov.SourceSkeletonRef.empty()) provBlock->SetString("sourceSkeletonRef", prov.SourceSkeletonRef);
            if (!prov.SourceRigSignature.empty()) provBlock->SetString("sourceRigSignature", prov.SourceRigSignature);
            if (!prov.RetargetProfileRef.empty()) provBlock->SetString("retargetProfileRef", prov.RetargetProfileRef);
            if (!prov.RetargetProfileId.empty()) provBlock->SetString("retargetProfileId", prov.RetargetProfileId);
            provBlock->SetUInt("bakeSampleRate", prov.BakeSampleRate);
            provBlock->SetUInt("revision", prov.Revision);
            if (!prov.BakedSignature.empty()) provBlock->SetString("bakedSignature", prov.BakedSignature);
            root->Children.push_back(provBlock);
        }

        outDoc.Root = root;
        return true;
    }

    bool AnimationAssetCodec::DecodeAnimationClip(const AssetDocument& doc, AnimationClipDefinition& outDef, std::string* outError) {
        AnimationClipDefinition candidate;
        if (!doc.Root || doc.Root->Type != "AnimationClip") {
            if (outError) *outError = "Document root is not of type AnimationClip";
            return false;
        }

        candidate.Id = doc.Root->GetString("id");
        candidate.Name = doc.Root->GetString("name");
        candidate.SchemaVersion = doc.Root->GetUInt("version", 1);
        candidate.SkeletonRef = doc.Root->GetString("skeletonRef");
        candidate.CompatibilitySignature = doc.Root->GetString("signature");
        candidate.ChannelDataRef = doc.Root->GetString("channelDataRef");
        candidate.Duration = doc.Root->GetFloat("duration", 0.0f);
        candidate.FrameRate = doc.Root->GetFloat("frameRate", 30.0f);

        candidate.Channels.clear();
        candidate.Events.clear();
        candidate.SyncMarkers.clear();
        candidate.MotionWarpWindows.clear();
        candidate.PoseSearchWindows.clear();
        candidate.RootMotion = RootMotionConfig{};

        for (const auto& child : doc.Root->Children) {
            if (child->Type == "Channel") {
                AnimationChannel ch;
                ch.BoneName = child->GetString("boneName");
                ch.BoneIndex = child->GetInt("boneIndex", -1);
                ch.PositionsInterpolation = AnimationInterpolation(child->GetUInt("positionInterpolation", 1));
                ch.RotationsInterpolation = AnimationInterpolation(child->GetUInt("rotationInterpolation", 1));
                ch.ScalesInterpolation = AnimationInterpolation(child->GetUInt("scaleInterpolation", 1));

                for (const auto& kChild : child->Children) {
                    if (kChild->Type == "PosKey") {
                        Keyframe<glm::vec3> k;
                        k.TimeStamp = kChild->GetFloat("time");
                        k.InTangent = kChild->GetVec4("inTangent", glm::vec4(0));
                        k.OutTangent = kChild->GetVec4("outTangent", glm::vec4(0));
                        k.Value = kChild->GetVec3("val");
                        ch.Positions.push_back(k);
                    } else if (kChild->Type == "RotKey") {
                        Keyframe<glm::quat> k;
                        k.TimeStamp = kChild->GetFloat("time");
                        k.InTangent = kChild->GetVec4("inTangent", glm::vec4(0));
                        k.OutTangent = kChild->GetVec4("outTangent", glm::vec4(0));
                        glm::vec4 r = kChild->GetVec4("val");
                        k.Value = glm::quat(r.w, r.x, r.y, r.z);
                        ch.Rotations.push_back(k);
                    } else if (kChild->Type == "ScaleKey") {
                        Keyframe<glm::vec3> k;
                        k.TimeStamp = kChild->GetFloat("time");
                        k.InTangent = kChild->GetVec4("inTangent", glm::vec4(0));
                        k.OutTangent = kChild->GetVec4("outTangent", glm::vec4(0));
                        k.Value = kChild->GetVec3("val", glm::vec3(1.0f));
                        ch.Scales.push_back(k);
                    }
                }
                candidate.Channels.push_back(ch);
            } else if (child->Type == "Event") {
                AnimationEventDefinition ev;
                ev.Id = child->GetString("id");
                ev.Name = child->GetString("name");
                ev.Time = child->GetFloat("time");
                ev.StringParam = child->GetString("stringParam");
                ev.FloatParam = child->GetFloat("floatParam");
                ev.IntParam = child->GetInt("intParam");
                ev.JointRef = child->GetString("jointRef");
                candidate.Events.push_back(ev);
            } else if (child->Type == "SyncMarker") {
                SyncMarkerDefinition marker;
                marker.Id = child->GetString("id");
                marker.Name = child->GetString("name");
                marker.Time = child->GetFloat("time");
                candidate.SyncMarkers.push_back(marker);
            } else if (child->Type == "MotionWarpWindow") {
                MotionWarpWindowDefinition win;
                win.Id = child->GetString("id");
                win.WindowName = child->GetString("windowName");
                win.WarpTargetName = child->GetString("warpTargetName");
                win.StartTime = child->GetFloat("startTime", 0.0f);
                win.EndTime = child->GetFloat("endTime", 0.0f);
                win.WarpTranslation = child->GetBool("warpTranslation", true);
                win.WarpRotation = child->GetBool("warpRotation", true);
                win.WarpVertical = child->GetBool("warpVertical", false);
                win.MaxTranslationSpeed = child->GetFloat("maxTranslationSpeed", 0.0f);
                win.MaxYawRateRadians = child->GetFloat("maxYawRateRadians", 0.0f);
                win.WarpWeight = child->GetFloat("warpWeight", 1.0f);
                candidate.MotionWarpWindows.push_back(std::move(win));
            } else if (child->Type == "PoseSearchWindow") {
                PoseSearchWindowDefinition psw;
                psw.Id = child->GetString("id");
                const std::string kindStr = child->GetString("kind", "BlockTransition");
                if (kindStr == "ModifyCost") psw.Kind = PoseSearchWindowKind::ModifyCost;
                else if (kindStr == "BranchIn") psw.Kind = PoseSearchWindowKind::BranchIn;
                else if (kindStr == "Event") psw.Kind = PoseSearchWindowKind::Event;
                else psw.Kind = PoseSearchWindowKind::BlockTransition;
                psw.StartTime = child->GetFloat("startTime", 0.0f);
                psw.EndTime = child->GetFloat("endTime", 0.0f);
                psw.CostBias = child->GetFloat("costBias", 0.0f);
                psw.Tag = child->GetString("tag");
                candidate.PoseSearchWindows.push_back(std::move(psw));
            } else if (child->Type == "RootMotion") {
                candidate.RootMotion.Mode = StringToRootMotionMode(child->GetString("mode", "None"));
                candidate.RootMotion.LocomotionBone = child->GetString("locomotionBone");
                candidate.RootMotion.ExtractTranslationX = child->GetBool("extractTranslationX", false);
                candidate.RootMotion.ExtractTranslationY = child->GetBool("extractTranslationY", false);
                candidate.RootMotion.ExtractTranslationZ = child->GetBool("extractTranslationZ", false);
                candidate.RootMotion.ExtractYaw = child->GetBool("extractYaw", false);
            } else if (child->Type == "FloatCurve") {
                AnimationFloatCurve curve;
                curve.Id = child->GetString("id");
                curve.Name = child->GetString("name");
                curve.Interpolation = AnimationInterpolation(child->GetUInt("interpolation", 1));
                for (const auto& kChild : child->Children) {
                    if (kChild->Type == "FloatKey") {
                        Keyframe<float> k;
                        k.TimeStamp = kChild->GetFloat("time");
                        k.Value = kChild->GetFloat("val");
                        k.InTangent = kChild->GetVec4("inTangent", glm::vec4(0));
                        k.OutTangent = kChild->GetVec4("outTangent", glm::vec4(0));
                        curve.Keys.push_back(k);
                    }
                }
                candidate.Curves.push_back(std::move(curve));
            } else if (child->Type == "RetargetProvenance") {
                AnimationRetargetProvenance prov;
                prov.SourceClipRef = child->GetString("sourceClipRef");
                prov.SourceClipId = child->GetString("sourceClipId");
                prov.SourceSkeletonRef = child->GetString("sourceSkeletonRef");
                prov.SourceRigSignature = child->GetString("sourceRigSignature");
                prov.RetargetProfileRef = child->GetString("retargetProfileRef");
                prov.RetargetProfileId = child->GetString("retargetProfileId");
                prov.BakeSampleRate = child->GetUInt("bakeSampleRate", 30);
                prov.Revision = child->GetUInt("revision", 1);
                prov.BakedSignature = child->GetString("bakedSignature");
                candidate.RetargetProvenance = std::move(prov);
            }
        }

        std::vector<std::string> errors;
        if (!candidate.Validate(&errors)) {
            if (outError) *outError = errors.empty() ? "Invalid animation asset" : errors.front();
            return false;
        }
        outDef = std::move(candidate);
        return true;
    }

    bool AnimationAssetCodec::SaveAnimationClip(const std::string& filepath, const AnimationClipDefinition& def, std::string* outError) {
        if (!def.ChannelDataRef.empty()) {
            std::vector<uint8_t> binBytes;
            if (!EncodeChannelsBinary(def.Channels, binBytes, outError)) {
                if (outError && outError->empty()) *outError = "Failed to encode animation clip binary sidecar";
                return false;
            }
            const std::string sidecarPath = ResolveChannelSidecarPathForWrite(def.ChannelDataRef, filepath);
            if (!WriteBinaryFileAtomically(sidecarPath, binBytes.data(), binBytes.size(), outError)) {
                return false;
            }
        }
        AssetDocument doc;
        if (!EncodeAnimationClip(def, doc)) {
            if (outError) *outError = "Failed to encode animation clip";
            return false;
        }
        std::string text = AssetDSL::SerializeDocument(doc);
        return FileSystem::WriteIdentifiedTextFile(PathFromUtf8(filepath), text, outError);
    }

    bool AnimationAssetCodec::SaveAnimationClipInline(const std::string& filepath, const AnimationClipDefinition& def, std::string* outError) {
        AnimationClipDefinition copy = def;
        copy.ChannelDataRef.clear();
        return SaveAnimationClip(filepath, copy, outError);
    }

    bool AnimationAssetCodec::SaveAnimationClipWithSidecar(const std::string& filepath, const AnimationClipDefinition& def, std::string* outError) {
        AnimationClipDefinition copy = def;
        if (copy.ChannelDataRef.empty()) {
            copy.ChannelDataRef = ComputeDefaultChannelDataRef(filepath);
        }
        return SaveAnimationClip(filepath, copy, outError);
    }

    bool AnimationAssetCodec::LoadAnimationClip(const std::string& filepath, AnimationClipDefinition& outDef, std::string* outError) {
        std::string content = FileSystem::ReadTextFile(PathFromUtf8(filepath));
        if (content.empty() && !FileSystem::Exists(PathFromUtf8(filepath))) {
            if (outError) *outError = "Animation clip file not found: " + filepath;
            return false;
        }
        AssetDocument doc;
        if (!AssetDSL::ParseSource(content, doc, outError)) {
            return false;
        }
        if (!DecodeAnimationClip(doc, outDef, outError)) {
            return false;
        }
        if (!outDef.ChannelDataRef.empty()) {
            auto inlineOverrides = std::move(outDef.Channels);
            outDef.Channels.clear();
            const std::string sidecarPath = ResolveChannelSidecarPathForRead(outDef.ChannelDataRef, filepath);
            if (sidecarPath.empty() || !FileSystem::Exists(PathFromUtf8(sidecarPath))) {
                if (outError) *outError = "Missing animation channel sidecar (.animbin): " + outDef.ChannelDataRef;
                return false;
            }
            const std::vector<uint8_t> binBytes = FileSystem::ReadBinaryFile(PathFromUtf8(sidecarPath));
            if (binBytes.empty() || !DecodeChannelsBinary(binBytes, outDef.Channels, outError)) {
                if (outError && outError->empty()) {
                    *outError = "Failed to decode animation channel sidecar: " + sidecarPath;
                }
                return false;
            }
            for (auto& ov : inlineOverrides) {
                bool replaced = false;
                for (auto& ch : outDef.Channels) {
                    if (ch.BoneName == ov.BoneName) {
                        ch = std::move(ov);
                        replaced = true;
                        break;
                    }
                }
                if (!replaced) {
                    outDef.Channels.push_back(std::move(ov));
                }
            }
            std::vector<std::string> errors;
            if (!outDef.Validate(&errors)) {
                if (outError) *outError = errors.empty() ? "Invalid animation asset after loading .animbin" : errors.front();
                return false;
            }
        }
        return true;
    }

    // -------------------------------------------------------------------------
    // Animator Controller Codec
    // -------------------------------------------------------------------------

    static std::string ParamTypeToString(AnimatorParameterType type) {
        switch (type) {
            case AnimatorParameterType::Float: return "Float";
            case AnimatorParameterType::Int: return "Int";
            case AnimatorParameterType::Bool: return "Bool";
            case AnimatorParameterType::Trigger: return "Trigger";
            default: return "Float";
        }
    }

    static AnimatorParameterType StringToParamType(std::string_view str) {
        if (str == "Float") return AnimatorParameterType::Float;
        if (str == "Int") return AnimatorParameterType::Int;
        if (str == "Bool") return AnimatorParameterType::Bool;
        if (str == "Trigger") return AnimatorParameterType::Trigger;
        return AnimatorParameterType(255);
    }

    static std::string OperatorToString(ConditionOperator op) {
        switch (op) {
            case ConditionOperator::AlwaysTrue: return "AlwaysTrue";
            case ConditionOperator::Greater: return "Greater";
            case ConditionOperator::Less: return "Less";
            case ConditionOperator::GreaterOrEqual: return "GreaterOrEqual";
            case ConditionOperator::LessOrEqual: return "LessOrEqual";
            case ConditionOperator::Equal: return "Equal";
            case ConditionOperator::NotEqual: return "NotEqual";
            case ConditionOperator::IsTrue: return "IsTrue";
            case ConditionOperator::IsFalse: return "IsFalse";
            case ConditionOperator::Triggered: return "Triggered";
            default: return "AlwaysTrue";
        }
    }

    static ConditionOperator StringToOperator(std::string_view str) {
        if (str == "AlwaysTrue") return ConditionOperator::AlwaysTrue;
        if (str == "Greater") return ConditionOperator::Greater;
        if (str == "Less") return ConditionOperator::Less;
        if (str == "GreaterOrEqual") return ConditionOperator::GreaterOrEqual;
        if (str == "LessOrEqual") return ConditionOperator::LessOrEqual;
        if (str == "Equal") return ConditionOperator::Equal;
        if (str == "NotEqual") return ConditionOperator::NotEqual;
        if (str == "IsTrue") return ConditionOperator::IsTrue;
        if (str == "IsFalse") return ConditionOperator::IsFalse;
        if (str == "Triggered") return ConditionOperator::Triggered;
        return ConditionOperator(255);
    }

    static std::string NodeTypeToString(AnimationNodeType type) {
        switch (type) {
            case AnimationNodeType::Clip: return "Clip";
            case AnimationNodeType::BlendSpace1D: return "BlendSpace1D";
            case AnimationNodeType::BlendSpace2D: return "BlendSpace2D";
            case AnimationNodeType::MotionMatching: return "MotionMatching";
            default: return "Clip";
        }
    }

    static AnimationNodeType StringToNodeType(std::string_view str) {
        if (str == "Clip") return AnimationNodeType::Clip;
        if (str == "BlendSpace1D") return AnimationNodeType::BlendSpace1D;
        if (str == "BlendSpace2D") return AnimationNodeType::BlendSpace2D;
        if (str == "MotionMatching") return AnimationNodeType::MotionMatching;
        return AnimationNodeType(255);
    }

    static std::string DistanceMatchModeToString(DistanceMatchMode mode) {
        switch (mode) {
            case DistanceMatchMode::None: return "None";
            case DistanceMatchMode::ToTarget: return "ToTarget";
            case DistanceMatchMode::AdvanceByDistance: return "AdvanceByDistance";
            default: return "None";
        }
    }

    static DistanceMatchMode StringToDistanceMatchMode(std::string_view str) {
        if (str.empty() || str == "None") return DistanceMatchMode::None;
        if (str == "ToTarget") return DistanceMatchMode::ToTarget;
        if (str == "AdvanceByDistance") return DistanceMatchMode::AdvanceByDistance;
        return DistanceMatchMode(255);
    }

    static std::string LayerModeToString(AnimationLayerMode mode) {
        switch (mode) {
            case AnimationLayerMode::Override: return "Override";
            case AnimationLayerMode::Additive: return "Additive";
            default: return "Override";
        }
    }

    static AnimationLayerMode StringToLayerMode(std::string_view str) {
        if (str == "Additive") return AnimationLayerMode::Additive;
        return AnimationLayerMode::Override;
    }

    static std::shared_ptr<AssetBlock> EncodeConditionBlock(const ConditionDefinition& c) {
        auto cBlock = std::make_shared<AssetBlock>();
        cBlock->Type = "Condition";
        cBlock->SetString("parameter", c.Parameter);
        cBlock->SetString("operator", OperatorToString(c.Operator));
        if (c.Operand.index() == 0) {
            cBlock->SetString("operandType", "Float");
            SetPreciseNumber(*cBlock, "operand", std::get<float>(c.Operand));
        } else if (c.Operand.index() == 1) {
            cBlock->SetString("operandType", "Int");
            cBlock->SetInt("operand", std::get<int32_t>(c.Operand));
        } else if (c.Operand.index() == 2) {
            cBlock->SetString("operandType", "Bool");
            cBlock->SetBool("operand", std::get<bool>(c.Operand));
        }
        return cBlock;
    }

    static ConditionDefinition DecodeConditionBlock(const std::shared_ptr<AssetBlock>& cChild) {
        ConditionDefinition c;
        c.Parameter = cChild->GetString("parameter");
        c.Operator = StringToOperator(cChild->GetString("operator"));
        if (cChild->HasProperty("operand")) {
            const auto* prop = cChild->GetProperty("operand");
            if (cChild->GetString("operandType") == "Bool" || prop->RawValue == "true" || prop->RawValue == "false") {
                c.Operand = prop->AsBool();
            } else if (cChild->GetString("operandType") == "Float" || prop->RawValue.find('.') != std::string::npos) {
                c.Operand = prop->AsFloat();
            } else {
                c.Operand = prop->AsInt();
            }
        }
        return c;
    }

    bool AnimationAssetCodec::EncodeAnimatorController(const AnimatorControllerDefinition& def, AssetDocument& outDoc) {
        if (!def.Validate()) return false;
        outDoc.Kind = AssetKind::AnimatorController;
        auto root = std::make_shared<AssetBlock>();
        root->Type = "AnimatorController";
        root->SetString("id", def.Id);
        root->SetString("name", def.Name);
        root->SetUInt("version", def.SchemaVersion);
        root->SetString("skeletonRef", def.SkeletonRef);
        root->SetString("signature", def.CompatibilitySignature);
        root->SetString("entryStateId", def.EntryStateId);
        if (!def.ImplementsInterfaceName.empty()) root->SetString("implementsInterface", def.ImplementsInterfaceName);
        if (def.LayoutRevision != 1) root->SetUInt("layoutRevision", static_cast<uint32_t>(def.LayoutRevision));

        // Parameters
        for (const auto& p : def.Parameters) {
            auto pBlock = std::make_shared<AssetBlock>();
            pBlock->Type = "Parameter";
            pBlock->SetString("id", p.Id);
            pBlock->SetString("name", p.Name);
            pBlock->SetString("type", ParamTypeToString(p.Type));
            if (p.Type == AnimatorParameterType::Float && p.Default.index() == 0) {
                SetPreciseNumber(*pBlock, "default", std::get<float>(p.Default));
            } else if (p.Type == AnimatorParameterType::Int && p.Default.index() == 1) {
                pBlock->SetInt("default", std::get<int32_t>(p.Default));
            } else if (p.Type == AnimatorParameterType::Bool && p.Default.index() == 2) {
                pBlock->SetBool("default", std::get<bool>(p.Default));
            }
            if (p.DampingSeconds > 0.0f) SetPreciseNumber(*pBlock, "dampingSeconds", p.DampingSeconds);
            root->Children.push_back(pBlock);
        }

        // States
        for (const auto& s : def.States) {
            auto sBlock = std::make_shared<AssetBlock>();
            sBlock->Type = "State";
            sBlock->SetString("id", s.Id);
            sBlock->SetString("name", s.Name);
            sBlock->SetString("nodeType", NodeTypeToString(s.NodeType));
            sBlock->SetString("motionRef", s.MotionAssetRef);
            SetPreciseNumber(*sBlock, "speedMultiplier", s.SpeedMultiplier);
            sBlock->SetBool("loop", s.Loop);
            if (s.StartTime > 0.0f) SetPreciseNumber(*sBlock, "startTime", s.StartTime);
            if (!s.BlendParameterX.empty()) sBlock->SetString("blendParameterX", s.BlendParameterX);
            if (!s.BlendParameterY.empty()) sBlock->SetString("blendParameterY", s.BlendParameterY);
            if (!s.SyncGroupName.empty()) sBlock->SetString("syncGroupName", s.SyncGroupName);
            if (s.SyncRole != SyncGroupRole::AutoHighestWeight) sBlock->SetUInt("syncRole", static_cast<uint32_t>(s.SyncRole));
            if (s.DistanceMatchingMode != DistanceMatchMode::None) {
                sBlock->SetString("distanceMatchMode", DistanceMatchModeToString(s.DistanceMatchingMode));
                sBlock->SetString("distanceMatchParameter", s.DistanceMatchParameter);
                if (s.DistanceMatchCurveName != "Distance") {
                    sBlock->SetString("distanceMatchCurveName", s.DistanceMatchCurveName);
                }
                if (std::abs(s.DistanceMatchMinPlayRate - 0.25f) > 1e-5f) {
                    SetPreciseNumber(*sBlock, "distanceMatchMinPlayRate", s.DistanceMatchMinPlayRate);
                }
                if (std::abs(s.DistanceMatchMaxPlayRate - 3.0f) > 1e-5f) {
                    SetPreciseNumber(*sBlock, "distanceMatchMaxPlayRate", s.DistanceMatchMaxPlayRate);
                }
            }
            if (!s.ParentSubMachineId.empty()) sBlock->SetString("parentSubMachineId", s.ParentSubMachineId);
            SetPreciseNumber(*sBlock, "graphPosition", s.GraphPosition);
            for (const auto& point : s.BlendPoints) {
                auto block = std::make_shared<AssetBlock>(); block->Type = "BlendPoint";
                if (!point.Id.empty()) block->SetString("id", point.Id);
                SetPreciseNumber(*block, "value", point.Value);
                if (s.NodeType == AnimationNodeType::BlendSpace2D || point.Position != glm::vec2(0.0f)) {
                    SetPreciseNumber(*block, "position", point.Position);
                }
                block->SetString("clip", point.ClipRef);
                if (point.SyncRole != SyncGroupRole::AutoHighestWeight) {
                    block->SetUInt("syncRole", static_cast<uint32_t>(point.SyncRole));
                }
                sBlock->Children.push_back(block);
            }
            root->Children.push_back(sBlock);
        }

        // StateAliases
        for (const auto& a : def.StateAliases) {
            auto aBlock = std::make_shared<AssetBlock>();
            aBlock->Type = "StateAlias";
            aBlock->SetString("id", a.Id);
            aBlock->SetString("name", a.Name);
            if (a.GlobalAllStates) aBlock->SetBool("globalAllStates", true);
            if (!a.ParentSubMachineId.empty()) aBlock->SetString("parentSubMachineId", a.ParentSubMachineId);
            SetPreciseNumber(*aBlock, "graphPosition", a.GraphPosition);
            for (const auto& mid : a.MemberStateIds) {
                auto mBlock = std::make_shared<AssetBlock>();
                mBlock->Type = "Member";
                mBlock->SetString("stateId", mid);
                aBlock->Children.push_back(mBlock);
            }
            root->Children.push_back(aBlock);
        }

        // Conduits
        for (const auto& c : def.Conduits) {
            auto cBlock = std::make_shared<AssetBlock>();
            cBlock->Type = "Conduit";
            cBlock->SetString("id", c.Id);
            cBlock->SetString("name", c.Name);
            if (!c.ParentSubMachineId.empty()) cBlock->SetString("parentSubMachineId", c.ParentSubMachineId);
            SetPreciseNumber(*cBlock, "graphPosition", c.GraphPosition);
            for (const auto& group : c.ConditionGroups) {
                auto gBlock = std::make_shared<AssetBlock>();
                gBlock->Type = "ConditionGroup";
                for (const auto& cond : group.Conditions) {
                    gBlock->Children.push_back(EncodeConditionBlock(cond));
                }
                cBlock->Children.push_back(gBlock);
            }
            root->Children.push_back(cBlock);
        }

        // SubStateMachines
        for (const auto& sub : def.SubStateMachines) {
            auto smBlock = std::make_shared<AssetBlock>();
            smBlock->Type = "SubStateMachine";
            smBlock->SetString("id", sub.Id);
            smBlock->SetString("name", sub.Name);
            if (!sub.ParentSubMachineId.empty()) smBlock->SetString("parentSubMachineId", sub.ParentSubMachineId);
            if (!sub.EntryStateId.empty()) smBlock->SetString("entryStateId", sub.EntryStateId);
            SetPreciseNumber(*smBlock, "graphPosition", sub.GraphPosition);
            root->Children.push_back(smBlock);
        }

        // Transitions
        for (const auto& t : def.Transitions) {
            auto tBlock = std::make_shared<AssetBlock>();
            tBlock->Type = "Transition";
            tBlock->SetString("id", t.Id);
            if (!t.FromState.empty()) tBlock->SetString("fromState", t.FromState);
            tBlock->SetString("toState", t.ToState);
            SetPreciseNumber(*tBlock, "crossfadeSeconds", t.CrossfadeSeconds);
            if (t.BlendMode == TransitionBlendMode::Inertialize) {
                tBlock->SetString("blendMode", "Inertialize");
            }
            tBlock->SetBool("hasExitTime", t.HasExitTime);
            SetPreciseNumber(*tBlock, "exitPhase", t.ExitPhase);
            tBlock->SetInt("priority", t.Priority);
            if (t.IsAnyState) tBlock->SetBool("isAnyState", true);
            if (t.CanTransitionToSelf) tBlock->SetBool("canTransitionToSelf", true);
            if (t.AllowInterruption) tBlock->SetBool("allowInterruption", true);
            if (!t.ScopeSubMachineId.empty()) tBlock->SetString("scopeSubMachineId", t.ScopeSubMachineId);
            if (t.IsFromExit) tBlock->SetBool("isFromExit", true);

            for (const auto& c : t.AllConditions) {
                tBlock->Children.push_back(EncodeConditionBlock(c));
            }
            for (const auto& group : t.ConditionGroups) {
                auto gBlock = std::make_shared<AssetBlock>();
                gBlock->Type = "ConditionGroup";
                for (const auto& c : group.Conditions) {
                    gBlock->Children.push_back(EncodeConditionBlock(c));
                }
                tBlock->Children.push_back(gBlock);
            }
            root->Children.push_back(tBlock);
        }

        // AvatarMasks
        for (const auto& m : def.Masks) {
            auto mBlock = std::make_shared<AssetBlock>();
            mBlock->Type = "AvatarMask";
            mBlock->SetString("id", m.Id);
            mBlock->SetString("name", m.Name);
            mBlock->SetBool("defaultIncluded", m.DefaultIncluded);
            for (const auto& bw : m.BoneWeights) {
                auto bBlock = std::make_shared<AssetBlock>();
                bBlock->Type = "MaskBone";
                bBlock->SetString("bone", bw.BoneName);
                SetPreciseNumber(*bBlock, "weight", bw.Weight);
                mBlock->Children.push_back(bBlock);
            }
            root->Children.push_back(mBlock);
        }

        // Layers
        for (const auto& l : def.Layers) {
            auto lBlock = std::make_shared<AssetBlock>();
            lBlock->Type = "Layer";
            lBlock->SetString("id", l.Id);
            lBlock->SetString("name", l.Name);
            lBlock->SetString("mode", LayerModeToString(l.Mode));
            SetPreciseNumber(*lBlock, "defaultWeight", l.DefaultWeight);
            if (!l.WeightParameter.empty()) lBlock->SetString("weightParameter", l.WeightParameter);
            if (!l.MaskId.empty()) lBlock->SetString("maskId", l.MaskId);
            if (!l.ClipRef.empty()) lBlock->SetString("clipRef", l.ClipRef);
            if (!l.ReferencePoseClipRef.empty()) lBlock->SetString("referencePoseClipRef", l.ReferencePoseClipRef);
            if (!l.BlendParameterX.empty()) lBlock->SetString("blendParameterX", l.BlendParameterX);
            if (!l.BlendParameterY.empty()) lBlock->SetString("blendParameterY", l.BlendParameterY);
            SetPreciseNumber(*lBlock, "speedMultiplier", l.SpeedMultiplier);
            lBlock->SetBool("loop", l.Loop);
            if (l.EmitGameplayEvents) lBlock->SetBool("emitGameplayEvents", true);
            if (l.MaxLOD != 255) lBlock->SetUInt("maxLOD", l.MaxLOD);
            for (const auto& point : l.BlendPoints) {
                auto block = std::make_shared<AssetBlock>();
                block->Type = "BlendPoint";
                if (!point.Id.empty()) block->SetString("id", point.Id);
                SetPreciseNumber(*block, "position", point.Position);
                block->SetString("clip", point.ClipRef);
                lBlock->Children.push_back(block);
            }
            root->Children.push_back(lBlock);
        }

        // One-shot Actions
        for (const auto& a : def.Actions) {
            auto aBlock = std::make_shared<AssetBlock>();
            aBlock->Type = "Action";
            aBlock->SetString("id", a.Id);
            aBlock->SetString("name", a.Name);
            aBlock->SetString("clipRef", a.ClipRef);
            if (!a.LayerId.empty()) aBlock->SetString("layerId", a.LayerId);
            if (!a.MaskId.empty()) aBlock->SetString("maskId", a.MaskId);
            aBlock->SetInt("priority", a.Priority);
            SetPreciseNumber(*aBlock, "fadeInSeconds", a.FadeInSeconds);
            SetPreciseNumber(*aBlock, "fadeOutSeconds", a.FadeOutSeconds);
            if (a.FadeMode == TransitionBlendMode::Inertialize) aBlock->SetString("fadeMode", "Inertialize");
            SetPreciseNumber(*aBlock, "speedMultiplier", a.SpeedMultiplier);
            aBlock->SetBool("emitGameplayEvents", a.EmitGameplayEvents);
            root->Children.push_back(aBlock);
        }

        for (const auto& n : def.PoseGraphNodes) {
            auto nBlock = std::make_shared<AssetBlock>();
            nBlock->Type = "PoseGraphNode";
            nBlock->SetString("id", n.Id);
            nBlock->SetString("name", n.Name);
            nBlock->SetString("nodeType", n.NodeType);
            if (!n.TargetRef.empty()) nBlock->SetString("targetRef", n.TargetRef);
            SetPreciseNumber(*nBlock, "graphPosition", n.GraphPosition);
            if (n.MaxLOD != 255) nBlock->SetUInt("maxLOD", n.MaxLOD);
            if (!n.ParameterName.empty()) nBlock->SetString("parameterName", n.ParameterName);
            if (!n.CacheName.empty()) nBlock->SetString("cacheName", n.CacheName);
            if (n.BlendTimeSeconds > 0.0f) SetPreciseNumber(*nBlock, "blendTimeSeconds", n.BlendTimeSeconds);
            if (!n.CaseRefs.empty()) {
                nBlock->SetUInt("caseRefCount", static_cast<uint32_t>(n.CaseRefs.size()));
                for (size_t ci = 0; ci < n.CaseRefs.size(); ++ci) {
                    nBlock->SetString("caseRef_" + std::to_string(ci), n.CaseRefs[ci]);
                }
            }
            root->Children.push_back(nBlock);
        }

        for (const auto& l : def.PoseGraphLinks) {
            auto lBlock = std::make_shared<AssetBlock>();
            lBlock->Type = "PoseGraphLink";
            lBlock->SetString("id", l.Id);
            lBlock->SetString("fromNodeId", l.FromNodeId);
            lBlock->SetString("toNodeId", l.ToNodeId);
            if (!l.InputPin.empty()) lBlock->SetString("inputPin", l.InputPin);
            root->Children.push_back(lBlock);
        }

        for (const auto& iface : def.LayerInterfaces) {
            auto iBlock = std::make_shared<AssetBlock>();
            iBlock->Type = "LayerInterface";
            iBlock->SetString("id", iface.Id);
            iBlock->SetString("interfaceName", iface.InterfaceName);
            for (const auto& slot : iface.Slots) {
                auto sBlock = std::make_shared<AssetBlock>();
                sBlock->Type = "Slot";
                sBlock->SetString("id", slot.Id);
                sBlock->SetString("slotName", slot.SlotName);
                if (!slot.InterfaceName.empty()) sBlock->SetString("interfaceName", slot.InterfaceName);
                if (slot.MaxLOD != 255) sBlock->SetUInt("maxLOD", slot.MaxLOD);
                if (!slot.ExpectedParameters.empty()) {
                    sBlock->SetUInt("expectedParamCount", static_cast<uint32_t>(slot.ExpectedParameters.size()));
                    for (size_t pi = 0; pi < slot.ExpectedParameters.size(); ++pi) {
                        sBlock->SetString("expectedParam_" + std::to_string(pi), slot.ExpectedParameters[pi]);
                    }
                }
                iBlock->Children.push_back(sBlock);
            }
            root->Children.push_back(iBlock);
        }

        outDoc.Root = root;
        return true;
    }

    bool AnimationAssetCodec::DecodeAnimatorController(const AssetDocument& doc, AnimatorControllerDefinition& outDef, std::string* outError) {
        AnimatorControllerDefinition candidate;
        if (!doc.Root || doc.Root->Type != "AnimatorController") {
            if (outError) *outError = "Document root is not of type AnimatorController";
            return false;
        }

        candidate.Id = doc.Root->GetString("id");
        candidate.Name = doc.Root->GetString("name");
        candidate.SchemaVersion = doc.Root->GetUInt("version", 1);
        candidate.SkeletonRef = doc.Root->GetString("skeletonRef");
        candidate.CompatibilitySignature = doc.Root->GetString("signature");
        candidate.EntryStateId = doc.Root->GetString("entryStateId");
        candidate.ImplementsInterfaceName = doc.Root->GetString("implementsInterface");
        candidate.LayoutRevision = doc.Root->GetUInt("layoutRevision", 1);

        candidate.Parameters.clear();
        candidate.States.clear();
        candidate.StateAliases.clear();
        candidate.Conduits.clear();
        candidate.SubStateMachines.clear();
        candidate.Transitions.clear();
        candidate.Masks.clear();
        candidate.Layers.clear();
        candidate.Actions.clear();
        candidate.PoseGraphNodes.clear();
        candidate.PoseGraphLinks.clear();
        candidate.LayerInterfaces.clear();

        for (const auto& child : doc.Root->Children) {
            if (child->Type == "Parameter") {
                ParameterDefinition p;
                p.Id = child->GetString("id");
                p.Name = child->GetString("name");
                p.Type = StringToParamType(child->GetString("type"));
                if (p.Type == AnimatorParameterType::Float) {
                    p.Default = child->GetFloat("default", 0.0f);
                } else if (p.Type == AnimatorParameterType::Int) {
                    p.Default = child->GetInt("default", 0);
                } else if (p.Type == AnimatorParameterType::Bool) {
                    p.Default = child->GetBool("default", false);
                } else {
                    p.Default = false;
                }
                p.DampingSeconds = child->GetFloat("dampingSeconds", 0.0f);
                candidate.Parameters.push_back(p);
            } else if (child->Type == "State") {
                StateDefinition s;
                s.Id = child->GetString("id");
                s.Name = child->GetString("name");
                s.NodeType = StringToNodeType(child->GetString("nodeType"));
                s.MotionAssetRef = child->GetString("motionRef");
                s.SpeedMultiplier = child->GetFloat("speedMultiplier", 1.0f);
                s.Loop = child->GetBool("loop", true);
                s.StartTime = std::max(0.0f, child->GetFloat("startTime", 0.0f));
                s.BlendParameterX = child->GetString("blendParameterX");
                s.BlendParameterY = child->GetString("blendParameterY");
                s.SyncGroupName = child->GetString("syncGroupName");
                s.SyncRole = static_cast<SyncGroupRole>(std::min<uint32_t>(2u, child->GetUInt("syncRole", 0u)));
                s.DistanceMatchingMode = StringToDistanceMatchMode(child->GetString("distanceMatchMode", "None"));
                s.DistanceMatchParameter = child->GetString("distanceMatchParameter");
                s.DistanceMatchCurveName = child->GetString("distanceMatchCurveName", "Distance");
                s.DistanceMatchMinPlayRate = child->GetFloat("distanceMatchMinPlayRate", 0.25f);
                s.DistanceMatchMaxPlayRate = child->GetFloat("distanceMatchMaxPlayRate", 3.0f);
                s.ParentSubMachineId = child->GetString("parentSubMachineId");
                s.GraphPosition = child->GetVec2("graphPosition", glm::vec2(0.0f));
                for (const auto& point : child->Children) {
                    if (point->Type == "BlendPoint") {
                        BlendClipDefinition bp;
                        bp.Value = point->GetFloat("value", 0.0f);
                        bp.ClipRef = point->GetString("clip");
                        bp.Id = point->GetString("id");
                        bp.Position = point->GetVec2("position", glm::vec2(bp.Value, 0.0f));
                        bp.SyncRole = static_cast<SyncGroupRole>(std::min<uint32_t>(2u, point->GetUInt("syncRole", 0u)));
                        s.BlendPoints.push_back(std::move(bp));
                    }
                }
                candidate.States.push_back(s);
            } else if (child->Type == "StateAlias") {
                StateAliasDefinition a;
                a.Id = child->GetString("id");
                a.Name = child->GetString("name");
                a.GlobalAllStates = child->GetBool("globalAllStates", false);
                a.ParentSubMachineId = child->GetString("parentSubMachineId");
                a.GraphPosition = child->GetVec2("graphPosition", glm::vec2(0.0f));
                for (const auto& mc : child->Children) {
                    if (mc->Type == "Member") {
                        const std::string sid = mc->GetString("stateId");
                        if (!sid.empty()) a.MemberStateIds.push_back(sid);
                    }
                }
                candidate.StateAliases.push_back(std::move(a));
            } else if (child->Type == "Conduit") {
                ConduitDefinition c;
                c.Id = child->GetString("id");
                c.Name = child->GetString("name");
                c.ParentSubMachineId = child->GetString("parentSubMachineId");
                c.GraphPosition = child->GetVec2("graphPosition", glm::vec2(0.0f));
                for (const auto& cChild : child->Children) {
                    if (cChild->Type == "ConditionGroup") {
                        ConditionGroupDefinition g;
                        for (const auto& gc : cChild->Children) {
                            if (gc->Type == "Condition") {
                                g.Conditions.push_back(DecodeConditionBlock(gc));
                            }
                        }
                        c.ConditionGroups.push_back(std::move(g));
                    }
                }
                candidate.Conduits.push_back(std::move(c));
            } else if (child->Type == "SubStateMachine") {
                SubStateMachineDefinition sub;
                sub.Id = child->GetString("id");
                sub.Name = child->GetString("name");
                sub.ParentSubMachineId = child->GetString("parentSubMachineId");
                sub.EntryStateId = child->GetString("entryStateId");
                sub.GraphPosition = child->GetVec2("graphPosition", glm::vec2(0.0f));
                candidate.SubStateMachines.push_back(std::move(sub));
            } else if (child->Type == "Transition") {
                TransitionDefinition t;
                t.Id = child->GetString("id");
                t.FromState = child->GetString("fromState");
                t.ToState = child->GetString("toState");
                t.CrossfadeSeconds = child->GetFloat("crossfadeSeconds", 0.2f);
                const std::string blendModeStr = child->GetString("blendMode", "Crossfade");
                t.BlendMode = (blendModeStr == "Inertialize") ? TransitionBlendMode::Inertialize : TransitionBlendMode::Crossfade;
                t.HasExitTime = child->GetBool("hasExitTime", false);
                t.ExitPhase = child->GetFloat("exitPhase", 1.0f);
                t.Priority = child->GetInt("priority", 0);
                t.IsAnyState = child->GetBool("isAnyState", false);
                t.CanTransitionToSelf = child->GetBool("canTransitionToSelf", false);
                t.AllowInterruption = child->GetBool("allowInterruption", false);
                t.ScopeSubMachineId = child->GetString("scopeSubMachineId");
                t.IsFromExit = child->GetBool("isFromExit", false);

                for (const auto& cChild : child->Children) {
                    if (cChild->Type == "Condition") {
                        t.AllConditions.push_back(DecodeConditionBlock(cChild));
                    } else if (cChild->Type == "ConditionGroup") {
                        ConditionGroupDefinition g;
                        for (const auto& gc : cChild->Children) {
                            if (gc->Type == "Condition") {
                                g.Conditions.push_back(DecodeConditionBlock(gc));
                            }
                        }
                        t.ConditionGroups.push_back(std::move(g));
                    }
                }
                candidate.Transitions.push_back(t);
            } else if (child->Type == "AvatarMask") {
                AvatarMaskDefinition m;
                m.Id = child->GetString("id");
                m.Name = child->GetString("name");
                m.DefaultIncluded = child->GetBool("defaultIncluded", false);
                for (const auto& bChild : child->Children) {
                    if (bChild->Type == "MaskBone") {
                        m.BoneWeights.push_back({ bChild->GetString("bone"), bChild->GetFloat("weight", 1.0f) });
                    }
                }
                candidate.Masks.push_back(std::move(m));
            } else if (child->Type == "Layer") {
                AnimationLayerDefinition l;
                l.Id = child->GetString("id");
                l.Name = child->GetString("name");
                l.Mode = StringToLayerMode(child->GetString("mode", "Override"));
                l.DefaultWeight = child->GetFloat("defaultWeight", 1.0f);
                l.WeightParameter = child->GetString("weightParameter");
                l.MaskId = child->GetString("maskId");
                l.ClipRef = child->GetString("clipRef");
                l.ReferencePoseClipRef = child->GetString("referencePoseClipRef");
                l.BlendParameterX = child->GetString("blendParameterX");
                l.BlendParameterY = child->GetString("blendParameterY");
                l.SpeedMultiplier = child->GetFloat("speedMultiplier", 1.0f);
                l.Loop = child->GetBool("loop", true);
                l.EmitGameplayEvents = child->GetBool("emitGameplayEvents", false);
                l.MaxLOD = static_cast<uint8_t>(std::min<uint32_t>(255u, child->GetUInt("maxLOD", 255u)));
                for (const auto& point : child->Children) {
                    if (point->Type == "BlendPoint") {
                        BlendClipDefinition bp;
                        bp.Id = point->GetString("id");
                        bp.Position = point->GetVec2("position", glm::vec2(0.0f));
                        bp.Value = point->GetFloat("value", bp.Position.x);
                        bp.ClipRef = point->GetString("clip");
                        l.BlendPoints.push_back(std::move(bp));
                    }
                }
                candidate.Layers.push_back(std::move(l));
            } else if (child->Type == "Action") {
                OneShotActionDefinition a;
                a.Id = child->GetString("id");
                a.Name = child->GetString("name");
                a.ClipRef = child->GetString("clipRef");
                a.LayerId = child->GetString("layerId");
                a.MaskId = child->GetString("maskId");
                a.Priority = child->GetInt("priority", 0);
                a.FadeInSeconds = child->GetFloat("fadeInSeconds", 0.1f);
                a.FadeOutSeconds = child->GetFloat("fadeOutSeconds", 0.15f);
                a.FadeMode = (child->GetString("fadeMode") == "Inertialize")
                    ? TransitionBlendMode::Inertialize
                    : TransitionBlendMode::Crossfade;
                a.SpeedMultiplier = child->GetFloat("speedMultiplier", 1.0f);
                a.EmitGameplayEvents = child->GetBool("emitGameplayEvents", true);
                candidate.Actions.push_back(std::move(a));
            } else if (child->Type == "PoseGraphNode") {
                PoseGraphNodeDefinition n;
                n.Id = child->GetString("id");
                n.Name = child->GetString("name");
                n.NodeType = child->GetString("nodeType");
                n.TargetRef = child->GetString("targetRef");
                n.GraphPosition = child->GetVec2("graphPosition", glm::vec2(0.0f));
                n.MaxLOD = static_cast<uint8_t>(std::min<uint32_t>(255u, child->GetUInt("maxLOD", 255u)));
                n.ParameterName = child->GetString("parameterName");
                n.CacheName = child->GetString("cacheName");
                n.BlendTimeSeconds = child->GetFloat("blendTimeSeconds", 0.0f);
                const uint32_t caseCount = std::min<uint32_t>(64u, child->GetUInt("caseRefCount", 0u));
                if (caseCount > 0u) {
                    n.CaseRefs.reserve(caseCount);
                    for (uint32_t ci = 0; ci < caseCount; ++ci) {
                        n.CaseRefs.push_back(child->GetString("caseRef_" + std::to_string(ci)));
                    }
                }
                candidate.PoseGraphNodes.push_back(std::move(n));
            } else if (child->Type == "PoseGraphLink") {
                PoseGraphLinkDefinition l;
                l.Id = child->GetString("id");
                l.FromNodeId = child->GetString("fromNodeId");
                l.ToNodeId = child->GetString("toNodeId");
                l.InputPin = child->GetString("inputPin");
                candidate.PoseGraphLinks.push_back(std::move(l));
            } else if (child->Type == "LayerInterface") {
                AnimLayerInterfaceDefinition iface;
                iface.Id = child->GetString("id");
                iface.InterfaceName = child->GetString("interfaceName");
                for (const auto& sc : child->Children) {
                    if (sc->Type != "Slot") continue;
                    AnimLayerSlotDefinition slot;
                    slot.Id = sc->GetString("id");
                    slot.SlotName = sc->GetString("slotName");
                    slot.InterfaceName = sc->GetString("interfaceName");
                    slot.MaxLOD = static_cast<uint8_t>(std::min<uint32_t>(255u, sc->GetUInt("maxLOD", 255u)));
                    const uint32_t epCount = std::min<uint32_t>(64u, sc->GetUInt("expectedParamCount", 0u));
                    if (epCount > 0u) {
                        slot.ExpectedParameters.reserve(epCount);
                        for (uint32_t pi = 0; pi < epCount; ++pi) {
                            slot.ExpectedParameters.push_back(sc->GetString("expectedParam_" + std::to_string(pi)));
                        }
                    }
                    iface.Slots.push_back(std::move(slot));
                }
                candidate.LayerInterfaces.push_back(std::move(iface));
            }
        }

        std::vector<std::string> errors;
        if (!candidate.Validate(&errors)) {
            if (outError) *outError = errors.empty() ? "Invalid animation asset" : errors.front();
            return false;
        }
        outDef = std::move(candidate);
        return true;
    }

    bool AnimationAssetCodec::SaveAnimatorController(const std::string& filepath, const AnimatorControllerDefinition& def, std::string* outError) {
        AssetDocument doc;
        if (!EncodeAnimatorController(def, doc)) {
            if (outError) *outError = "Failed to encode animator controller";
            return false;
        }
        std::string text = AssetDSL::SerializeDocument(doc);
        return FileSystem::WriteIdentifiedTextFile(PathFromUtf8(filepath), text, outError);
    }

    bool AnimationAssetCodec::LoadAnimatorController(const std::string& filepath, AnimatorControllerDefinition& outDef, std::string* outError) {
        std::string content = FileSystem::ReadTextFile(PathFromUtf8(filepath));
        if (content.empty() && !FileSystem::Exists(PathFromUtf8(filepath))) {
            if (outError) *outError = "Animator controller file not found: " + filepath;
            return false;
        }
        AssetDocument doc;
        if (!AssetDSL::ParseSource(content, doc, outError)) {
            return false;
        }
        return DecodeAnimatorController(doc, outDef, outError);
    }

    // -------------------------------------------------------------------------
    // Retarget Profile Codec
    // -------------------------------------------------------------------------

    static std::string TransformStrictnessToString(RetargetTransformStrictness mode) {
        switch (mode) {
            case RetargetTransformStrictness::StrictRotationOnly: return "StrictRotationOnly";
            case RetargetTransformStrictness::PreserveTargetOffsets: return "PreserveTargetOffsets";
            default: return "Unknown";
        }
    }

    static RetargetTransformStrictness StringToTransformStrictness(const std::string& str) {
        if (str == "StrictRotationOnly") return RetargetTransformStrictness::StrictRotationOnly;
        if (str == "PreserveTargetOffsets") return RetargetTransformStrictness::PreserveTargetOffsets;
        return RetargetTransformStrictness(255);
    }

    static std::string RootTranslationPolicyToString(RetargetRootTranslationPolicy policy) {
        switch (policy) {
            case RetargetRootTranslationPolicy::InPlace: return "InPlace";
            case RetargetRootTranslationPolicy::TransferScaled: return "TransferScaled";
            case RetargetRootTranslationPolicy::TransferProportional: return "TransferProportional";
            default: return "Unknown";
        }
    }

    static RetargetRootTranslationPolicy StringToRootTranslationPolicy(const std::string& str) {
        if (str == "InPlace") return RetargetRootTranslationPolicy::InPlace;
        if (str == "TransferScaled") return RetargetRootTranslationPolicy::TransferScaled;
        if (str == "TransferProportional") return RetargetRootTranslationPolicy::TransferProportional;
        return RetargetRootTranslationPolicy(255);
    }

    static std::string ChainRoleToString(RetargetChainRole role) {
        switch (role) {
            case RetargetChainRole::None: return "None";
            case RetargetChainRole::Root: return "Root";
            case RetargetChainRole::Spine: return "Spine";
            case RetargetChainRole::Head: return "Head";
            case RetargetChainRole::ArmLeft: return "ArmLeft";
            case RetargetChainRole::ArmRight: return "ArmRight";
            case RetargetChainRole::LegLeft: return "LegLeft";
            case RetargetChainRole::LegRight: return "LegRight";
            case RetargetChainRole::Auxiliary: return "Auxiliary";
            default: return "None";
        }
    }

    static RetargetChainRole StringToChainRole(const std::string& str) {
        if (str == "Root") return RetargetChainRole::Root;
        if (str == "Spine") return RetargetChainRole::Spine;
        if (str == "Head") return RetargetChainRole::Head;
        if (str == "ArmLeft") return RetargetChainRole::ArmLeft;
        if (str == "ArmRight") return RetargetChainRole::ArmRight;
        if (str == "LegLeft") return RetargetChainRole::LegLeft;
        if (str == "LegRight") return RetargetChainRole::LegRight;
        if (str == "Auxiliary") return RetargetChainRole::Auxiliary;
        return RetargetChainRole::None;
    }

    bool AnimationAssetCodec::EncodeRetargetProfile(const AnimationRetargetProfileDefinition& def, AssetDocument& outDoc) {
        if (!def.Validate()) return false;
        outDoc.Kind = AssetKind::AnimationRetargetProfile;
        auto root = std::make_shared<AssetBlock>();
        root->Type = "AnimationRetargetProfile";
        root->SetUInt("version", def.SchemaVersion);
        root->SetString("id", def.Id);
        root->SetString("name", def.Name);
        root->SetString("sourceSkeletonRef", def.SourceSkeletonRef);
        if (!def.SourceRigSignature.empty()) root->SetString("sourceRigSignature", def.SourceRigSignature);
        root->SetString("targetSkeletonRef", def.TargetSkeletonRef);
        if (!def.TargetRigSignature.empty()) root->SetString("targetRigSignature", def.TargetRigSignature);
        if (!def.SourceRootBoneName.empty()) root->SetString("sourceRootBone", def.SourceRootBoneName);
        if (!def.TargetRootBoneName.empty()) root->SetString("targetRootBone", def.TargetRootBoneName);
        SetPreciseNumber(*root, "basisRotation",
                         glm::vec4(def.SourceToTargetBasisRotation.x,
                                   def.SourceToTargetBasisRotation.y,
                                   def.SourceToTargetBasisRotation.z,
                                   def.SourceToTargetBasisRotation.w));
        root->SetString("transformStrictness", TransformStrictnessToString(def.TransformStrictness));
        root->SetString("rootTranslationPolicy", RootTranslationPolicyToString(def.RootTranslationPolicy));
        SetPreciseNumber(*root, "rootTranslationScale", def.RootTranslationScale);
        root->SetBool("useExplicitReferencePoses", def.UseExplicitReferencePoses);
        root->SetUInt("sampleRate", def.SampleRate);
        if (def.AllowRuntimeRetarget) root->SetBool("allowRuntimeRetarget", true);

        auto writeRefPose = [&](const char* blockType, const std::vector<RetargetReferencePoseEntry>& entries) {
            for (const auto& e : entries) {
                auto blk = std::make_shared<AssetBlock>();
                blk->Type = blockType;
                blk->SetString("boneName", e.BoneName);
                SetPreciseNumber(*blk, "translation", e.LocalTransform.Translation);
                SetPreciseNumber(*blk, "rotation",
                                 glm::vec4(e.LocalTransform.Rotation.x,
                                           e.LocalTransform.Rotation.y,
                                           e.LocalTransform.Rotation.z,
                                           e.LocalTransform.Rotation.w));
                SetPreciseNumber(*blk, "scale", e.LocalTransform.Scale);
                root->Children.push_back(blk);
            }
        };
        writeRefPose("SourceRefPose", def.SourceReferencePose);
        writeRefPose("TargetRefPose", def.TargetReferencePose);

        for (const auto& m : def.JointMappings) {
            auto blk = std::make_shared<AssetBlock>();
            blk->Type = "JointMapping";
            if (!m.MappingId.empty()) blk->SetString("id", m.MappingId);
            blk->SetString("sourceBone", m.SourceBoneName);
            if (!m.SourceBoneId.empty()) blk->SetString("sourceBoneId", m.SourceBoneId);
            blk->SetString("targetBone", m.TargetBoneName);
            if (!m.TargetBoneId.empty()) blk->SetString("targetBoneId", m.TargetBoneId);
            blk->SetString("chainRole", ChainRoleToString(m.ChainRole));
            blk->SetBool("required", m.Required);
            root->Children.push_back(blk);
        }

        outDoc.Root = root;
        return true;
    }

    bool AnimationAssetCodec::DecodeRetargetProfile(const AssetDocument& doc, AnimationRetargetProfileDefinition& outDef, std::string* outError) {
        if (!doc.Root || doc.Root->Type != "AnimationRetargetProfile") {
            if (outError) *outError = "Document root is not of type AnimationRetargetProfile";
            return false;
        }
        AnimationRetargetProfileDefinition candidate;
        candidate.SchemaVersion = doc.Root->GetUInt("version", 1);
        candidate.Id = doc.Root->GetString("id");
        candidate.Name = doc.Root->GetString("name");
        candidate.SourceSkeletonRef = doc.Root->GetString("sourceSkeletonRef");
        candidate.SourceRigSignature = doc.Root->GetString("sourceRigSignature");
        candidate.TargetSkeletonRef = doc.Root->GetString("targetSkeletonRef");
        candidate.TargetRigSignature = doc.Root->GetString("targetRigSignature");
        candidate.SourceRootBoneName = doc.Root->GetString("sourceRootBone");
        candidate.TargetRootBoneName = doc.Root->GetString("targetRootBone");
        const glm::vec4 bVec = doc.Root->GetVec4("basisRotation", glm::vec4(0.0f, 0.0f, 0.0f, 1.0f));
        candidate.SourceToTargetBasisRotation = glm::quat(bVec.w, bVec.x, bVec.y, bVec.z);
        candidate.TransformStrictness = StringToTransformStrictness(doc.Root->GetString("transformStrictness", "PreserveTargetOffsets"));
        candidate.RootTranslationPolicy = StringToRootTranslationPolicy(doc.Root->GetString("rootTranslationPolicy", "TransferProportional"));
        candidate.RootTranslationScale = doc.Root->GetFloat("rootTranslationScale", 1.0f);
        candidate.UseExplicitReferencePoses = doc.Root->GetBool("useExplicitReferencePoses", false);
        candidate.SampleRate = doc.Root->GetUInt("sampleRate", 30);
        candidate.AllowRuntimeRetarget = doc.Root->GetBool("allowRuntimeRetarget", false);

        for (const auto& child : doc.Root->Children) {
            if (child->Type == "SourceRefPose" || child->Type == "TargetRefPose") {
                RetargetReferencePoseEntry entry;
                entry.BoneName = child->GetString("boneName");
                entry.LocalTransform.Translation = child->GetVec3("translation", glm::vec3(0.0f));
                const glm::vec4 rVec = child->GetVec4("rotation", glm::vec4(0.0f, 0.0f, 0.0f, 1.0f));
                entry.LocalTransform.Rotation = glm::quat(rVec.w, rVec.x, rVec.y, rVec.z);
                entry.LocalTransform.Scale = child->GetVec3("scale", glm::vec3(1.0f));
                if (child->Type == "SourceRefPose") candidate.SourceReferencePose.push_back(std::move(entry));
                else candidate.TargetReferencePose.push_back(std::move(entry));
            } else if (child->Type == "JointMapping") {
                RetargetJointMapping m;
                m.MappingId = child->GetString("id");
                m.SourceBoneName = child->GetString("sourceBone");
                m.SourceBoneId = child->GetString("sourceBoneId");
                m.TargetBoneName = child->GetString("targetBone");
                m.TargetBoneId = child->GetString("targetBoneId");
                m.ChainRole = StringToChainRole(child->GetString("chainRole", "None"));
                m.Required = child->GetBool("required", true);
                candidate.JointMappings.push_back(std::move(m));
            }
        }

        std::vector<std::string> errors;
        if (!candidate.Validate(&errors)) {
            if (outError) *outError = errors.empty() ? "Invalid retarget profile" : errors.front();
            return false;
        }
        if (static_cast<uint32_t>(candidate.TransformStrictness) > 1 ||
            static_cast<uint32_t>(candidate.RootTranslationPolicy) > 2) {
            if (outError) *outError = "Unsupported transform strictness or root translation policy in retarget profile";
            return false;
        }

        outDef = std::move(candidate);
        return true;
    }

    bool AnimationAssetCodec::SaveRetargetProfile(const std::string& filepath, const AnimationRetargetProfileDefinition& def, std::string* outError) {
        AssetDocument doc;
        if (!EncodeRetargetProfile(def, doc)) {
            if (outError) *outError = "Failed to encode retarget profile";
            return false;
        }
        const std::string text = AssetDSL::SerializeDocument(doc);
        return FileSystem::WriteIdentifiedTextFile(PathFromUtf8(filepath), text, outError);
    }

    bool AnimationAssetCodec::LoadRetargetProfile(const std::string& filepath, AnimationRetargetProfileDefinition& outDef, std::string* outError) {
        const std::string content = FileSystem::ReadTextFile(PathFromUtf8(filepath));
        if (content.empty() && !FileSystem::Exists(PathFromUtf8(filepath))) {
            if (outError) *outError = "Retarget profile file not found: " + filepath;
            return false;
        }
        AssetDocument doc;
        if (!AssetDSL::ParseSource(content, doc, outError)) {
            return false;
        }
        return DecodeRetargetProfile(doc, outDef, outError);
    }

    // -------------------------------------------------------------------------
    // Binary Cooked Geometry Baking & Loading
    // -------------------------------------------------------------------------

    // -------------------------------------------------------------------------
    // State Machine Compilation & Extraction
    // -------------------------------------------------------------------------

    std::string AnimationAssetCodec::EncodeControllerToText(const AnimatorControllerDefinition& def) {
        AssetDocument doc;
        if (!EncodeAnimatorController(def, doc)) return "";
        return AssetDSL::SerializeDocument(doc);
    }

    bool AnimationAssetCodec::DecodeControllerFromText(const std::string& text, AnimatorControllerDefinition& outDef, std::string* outError) {
        if (text.empty()) {
            if (outError) *outError = "Empty controller text";
            return false;
        }
        AssetDocument doc;
        if (!AssetDSL::ParseSource(text, doc, outError)) return false;
        return DecodeAnimatorController(doc, outDef, outError);
    }

    namespace {

        void AppendUniqueAnimEdge(std::vector<AnimationDependencyEdge>& outDeps,
                                  std::unordered_set<std::string>& seenKeys,
                                  const AnimationDependencyEdge& edge) {
            if (edge.TargetReference.empty()) return;
            const std::string key = std::to_string(static_cast<uint32_t>(edge.TargetKind)) + ":" +
                                    (edge.RequiredForRuntime ? "1:" : "0:") +
                                    edge.TargetReference;
            if (seenKeys.insert(key).second) {
                outDeps.push_back(edge);
            }
        }

        std::vector<AnimationDependencyEdge> DeduplicateAnimEdges(const std::vector<AnimationDependencyEdge>& raw) {
            std::vector<AnimationDependencyEdge> out;
            std::unordered_set<std::string> seen;
            for (const auto& e : raw) {
                AppendUniqueAnimEdge(out, seen, e);
            }
            return out;
        }

        bool LooksLikeAssetFilePath(const std::string& ref) {
            return !ref.empty() &&
                   (ref.find('/') != std::string::npos ||
                    ref.find('\\') != std::string::npos ||
                    ref.find('.') != std::string::npos);
        }

    } // namespace

    std::vector<AnimationDependencyEdge> AnimationAssetCodec::EnumerateAnimationDependencies(const SkeletonDefinition&) {
        return {};
    }

    std::vector<AnimationDependencyEdge> AnimationAssetCodec::EnumerateAnimationDependencies(const SkeletalMeshDefinition& def) {
        std::vector<AnimationDependencyEdge> raw;
        EnumerateSkeletalMeshDependencies(def, raw);
        return DeduplicateAnimEdges(raw);
    }

    std::vector<AnimationDependencyEdge> AnimationAssetCodec::EnumerateAnimationDependencies(const AnimationClipDefinition& def) {
        std::vector<AnimationDependencyEdge> raw;
        EnumerateAnimationClipDependencies(def, raw);
        return DeduplicateAnimEdges(raw);
    }

    std::vector<AnimationDependencyEdge> AnimationAssetCodec::EnumerateAnimationDependencies(const AnimatorControllerDefinition& def) {
        std::vector<AnimationDependencyEdge> raw;
        EnumerateAnimatorControllerDependencies(def, raw);
        for (size_t i = 0; i < def.PoseGraphNodes.size(); ++i) {
            const auto& node = def.PoseGraphNodes[i];
            if (LooksLikeAssetFilePath(node.TargetRef)) {
                AnimationDependencyKind kind = AnimationDependencyKind::AnimationClip;
                if (node.NodeType == "RuntimeRetarget") {
                    kind = AnimationDependencyKind::RetargetProfile;
                } else if (node.NodeType == "ExecuteRigGraph" || node.NodeType == "RigGraph") {
                    kind = AnimationDependencyKind::AnimationRigGraph;
                } else if (node.NodeType == "InvokeLinkedLayer") {
                    kind = AnimationDependencyKind::AnimatorController;
                } else if (node.NodeType == "EvaluateSlot" || node.NodeType == "Montage") {
                    kind = AnimationDependencyKind::AnimationMontage;
                }
                raw.push_back(AnimationDependencyEdge{
                    "poseGraphNodes[" + node.Id + "].targetRef",
                    node.TargetRef,
                    kind,
                    true
                });
            }
        }
        return DeduplicateAnimEdges(raw);
    }

    std::vector<AnimationDependencyEdge> AnimationAssetCodec::EnumerateAnimationDependencies(const AnimationRetargetProfileDefinition& def) {
        std::vector<AnimationDependencyEdge> raw;
        EnumerateRetargetProfileDependencies(def, raw);
        return DeduplicateAnimEdges(raw);
    }

    bool AnimationAssetCodec::EnumerateAnimationDependenciesFromFile(const std::filesystem::path& filepath,
                                                                     std::vector<AnimationDependencyEdge>& outDeps,
                                                                     std::string* outError) {
        outDeps.clear();
        const std::string pathStr = PathToUtf8(filepath);
        const AssetKind kind = AssetDSL::PeekAssetKindFromFile(pathStr);
        switch (kind) {
            case AssetKind::Skeleton: {
                SkeletonDefinition def;
                if (!LoadSkeleton(pathStr, def, outError)) return false;
                outDeps = EnumerateAnimationDependencies(def);
                return true;
            }
            case AssetKind::SkeletalMesh: {
                SkeletalMeshDefinition def;
                if (!LoadSkeletalMesh(pathStr, def, outError)) return false;
                outDeps = EnumerateAnimationDependencies(def);
                return true;
            }
            case AssetKind::AnimationClip: {
                AnimationClipDefinition def;
                if (!LoadAnimationClip(pathStr, def, outError)) return false;
                outDeps = EnumerateAnimationDependencies(def);
                return true;
            }
            case AssetKind::AnimatorController: {
                AnimatorControllerDefinition def;
                if (!LoadAnimatorController(pathStr, def, outError)) return false;
                outDeps = EnumerateAnimationDependencies(def);
                return true;
            }
            case AssetKind::AnimationRetargetProfile: {
                AnimationRetargetProfileDefinition def;
                if (!LoadRetargetProfile(pathStr, def, outError)) return false;
                outDeps = EnumerateAnimationDependencies(def);
                return true;
            }
            case AssetKind::PoseSearchDatabase: {
                PoseSearchDatabaseDefinition def;
                if (!LoadPoseSearchDatabase(pathStr, def, outError)) return false;
                outDeps = EnumerateAnimationDependencies(def);
                return true;
            }
            case AssetKind::PoseSearchSchema: {
                PoseSearchSchemaDefinition def;
                if (!LoadPoseSearchSchema(pathStr, def, outError)) return false;
                outDeps = EnumerateAnimationDependencies(def);
                return true;
            }
            case AssetKind::PoseSearchNormalizationSet: {
                PoseSearchNormalizationSetDefinition def;
                if (!LoadPoseSearchNormalizationSet(pathStr, def, outError)) return false;
                outDeps = EnumerateAnimationDependencies(def);
                return true;
            }
            case AssetKind::PoseSearchInteractionDatabase: {
                PoseSearchInteractionDatabaseDefinition def;
                if (!LoadPoseSearchInteractionDatabase(pathStr, def, outError)) return false;
                outDeps = EnumerateAnimationDependencies(def);
                return true;
            }
            case AssetKind::MirrorDataTable: {
                MirrorDataTableDefinition def;
                if (!LoadMirrorDataTable(pathStr, def, outError)) return false;
                outDeps = EnumerateAnimationDependencies(def);
                return true;
            }
            case AssetKind::ChooserTable: {
                ChooserTableDefinition def;
                if (!LoadChooserTable(pathStr, def, outError)) return false;
                outDeps = EnumerateAnimationDependencies(def);
                return true;
            }
            case AssetKind::AnimationMontage: {
                AnimationMontageDefinition def;
                if (!LoadAnimationMontage(pathStr, def, outError)) return false;
                outDeps = EnumerateAnimationDependencies(def);
                return true;
            }
            case AssetKind::AnimationRigGraph: {
                RigGraphDefinition def;
                if (!LoadRigGraph(pathStr, def, outError)) return false;
                outDeps = EnumerateAnimationDependencies(def);
                return true;
            }
            default:
                if (outError) *outError = "File is not a recognized animation asset: " + pathStr;
                return false;
        }
    }

}

