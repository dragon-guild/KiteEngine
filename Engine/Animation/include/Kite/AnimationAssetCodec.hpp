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

#pragma once
#include <Kite/Export.hpp>

#include <Kite/AnimationDefinition.hpp>
#include <Kite/AnimationMontage.hpp>
#include <Kite/AnimationResources.hpp>
#include <Kite/RigGraph.hpp>
#include <Kite/PoseSearchDatabase.hpp>
#include <Kite/PoseSearchInteraction.hpp>
#include <Kite/MirrorDataTable.hpp>
#include <Kite/ChooserTable.hpp>
#include <Kite/CryptoHash.hpp>
#include <Kite/SkeletalClusterData.hpp>
#include <Kite/SkeletalMesh.hpp>
#include <Kite/SkeletalMeshLOD.hpp>
#include <Kite/AssetDSL.hpp>
#include <string>
#include <vector>
#include <memory>
#include <span>
#include <unordered_map>

namespace Kite {

    class AnimationClip;
    class AnimationStateMachine;

    class AnimationAssetCodec {
    public:
        // --- Atomic File IO Utilities ---
        KITE_API static bool WriteTextFileAtomically(const std::string& filepath, const std::string& text, std::string* outError = nullptr);
        KITE_API static bool WriteBinaryFileAtomically(const std::string& filepath, const void* data, size_t size, std::string* outError = nullptr);

        // --- Skeleton Codec ---
        KITE_API static bool EncodeSkeleton(const SkeletonDefinition& def, AssetDocument& outDoc);
        KITE_API static bool DecodeSkeleton(const AssetDocument& doc, SkeletonDefinition& outDef, std::string* outError = nullptr);
        KITE_API static bool SaveSkeleton(const std::string& filepath, const SkeletonDefinition& def, std::string* outError = nullptr);
        KITE_API static bool LoadSkeleton(const std::string& filepath, SkeletonDefinition& outDef, std::string* outError = nullptr);

        // --- Skeletal Mesh Codec ---
        KITE_API static bool EncodeSkeletalMesh(const SkeletalMeshDefinition& def, AssetDocument& outDoc);
        KITE_API static bool DecodeSkeletalMesh(const AssetDocument& doc, SkeletalMeshDefinition& outDef, std::string* outError = nullptr);
        KITE_API static bool SaveSkeletalMesh(const std::string& filepath, const SkeletalMeshDefinition& def, std::string* outError = nullptr);
        KITE_API static bool LoadSkeletalMesh(const std::string& filepath, SkeletalMeshDefinition& outDef, std::string* outError = nullptr);

        // --- Animation Clip Codec ---
        KITE_API static bool EncodeChannelsBinary(const std::vector<AnimationChannel>& channels,
                                                  std::vector<uint8_t>& outBytes,
                                                  std::string* outError = nullptr);
        KITE_API static bool DecodeChannelsBinary(std::span<const uint8_t> bytes,
                                                  std::vector<AnimationChannel>& outChannels,
                                                  std::string* outError = nullptr);
        KITE_API static bool EncodeAnimationClip(const AnimationClipDefinition& def, AssetDocument& outDoc);
        KITE_API static bool DecodeAnimationClip(const AssetDocument& doc, AnimationClipDefinition& outDef, std::string* outError = nullptr);
        KITE_API static bool SaveAnimationClip(const std::string& filepath, const AnimationClipDefinition& def, std::string* outError = nullptr);
        KITE_API static bool SaveAnimationClipInline(const std::string& filepath, const AnimationClipDefinition& def, std::string* outError = nullptr);
        KITE_API static bool SaveAnimationClipWithSidecar(const std::string& filepath, const AnimationClipDefinition& def, std::string* outError = nullptr);
        KITE_API static bool LoadAnimationClip(const std::string& filepath, AnimationClipDefinition& outDef, std::string* outError = nullptr);

        // --- Animator Controller Codec ---
        KITE_API static bool EncodeAnimatorController(const AnimatorControllerDefinition& def, AssetDocument& outDoc);
        KITE_API static bool DecodeAnimatorController(const AssetDocument& doc, AnimatorControllerDefinition& outDef, std::string* outError = nullptr);
        KITE_API static bool SaveAnimatorController(const std::string& filepath, const AnimatorControllerDefinition& def, std::string* outError = nullptr);
        KITE_API static bool LoadAnimatorController(const std::string& filepath, AnimatorControllerDefinition& outDef, std::string* outError = nullptr);

        // --- Retarget Profile Codec ---
        KITE_API static bool EncodeRetargetProfile(const AnimationRetargetProfileDefinition& def, AssetDocument& outDoc);
        KITE_API static bool DecodeRetargetProfile(const AssetDocument& doc, AnimationRetargetProfileDefinition& outDef, std::string* outError = nullptr);
        KITE_API static bool SaveRetargetProfile(const std::string& filepath, const AnimationRetargetProfileDefinition& def, std::string* outError = nullptr);
        KITE_API static bool LoadRetargetProfile(const std::string& filepath, AnimationRetargetProfileDefinition& outDef, std::string* outError = nullptr);

        // --- Pose Search Schema & Database Codecs ---
        KITE_API static bool EncodePoseSearchSchema(const PoseSearchSchemaDefinition& def, AssetDocument& outDoc);
        KITE_API static bool DecodePoseSearchSchema(const AssetDocument& doc, PoseSearchSchemaDefinition& outDef, std::string* outError = nullptr);
        KITE_API static bool SavePoseSearchSchema(const std::string& filepath, const PoseSearchSchemaDefinition& def, std::string* outError = nullptr);
        KITE_API static bool LoadPoseSearchSchema(const std::string& filepath, PoseSearchSchemaDefinition& outDef, std::string* outError = nullptr);

        KITE_API static bool EncodePoseSearchNormalizationSet(const PoseSearchNormalizationSetDefinition& def, AssetDocument& outDoc);
        KITE_API static bool DecodePoseSearchNormalizationSet(const AssetDocument& doc, PoseSearchNormalizationSetDefinition& outDef, std::string* outError = nullptr);
        KITE_API static bool SavePoseSearchNormalizationSet(const std::string& filepath, const PoseSearchNormalizationSetDefinition& def, std::string* outError = nullptr);
        KITE_API static bool LoadPoseSearchNormalizationSet(const std::string& filepath, PoseSearchNormalizationSetDefinition& outDef, std::string* outError = nullptr);

        KITE_API static bool EncodePoseSearchDatabase(const PoseSearchDatabaseDefinition& def, AssetDocument& outDoc);
        KITE_API static bool DecodePoseSearchDatabase(const AssetDocument& doc, PoseSearchDatabaseDefinition& outDef, std::string* outError = nullptr);
        KITE_API static bool SavePoseSearchDatabase(const std::string& filepath, const PoseSearchDatabaseDefinition& def, std::string* outError = nullptr);
        KITE_API static bool LoadPoseSearchDatabase(const std::string& filepath, PoseSearchDatabaseDefinition& outDef, std::string* outError = nullptr);

        KITE_API static bool EncodePoseSearchInteractionDatabase(const PoseSearchInteractionDatabaseDefinition& def, AssetDocument& outDoc);
        KITE_API static bool DecodePoseSearchInteractionDatabase(const AssetDocument& doc, PoseSearchInteractionDatabaseDefinition& outDef, std::string* outError = nullptr);
        KITE_API static bool SavePoseSearchInteractionDatabase(const std::string& filepath, const PoseSearchInteractionDatabaseDefinition& def, std::string* outError = nullptr);
        KITE_API static bool LoadPoseSearchInteractionDatabase(const std::string& filepath, PoseSearchInteractionDatabaseDefinition& outDef, std::string* outError = nullptr);

        // --- Mirror Data Table Codec ---
        KITE_API static bool EncodeMirrorDataTable(const MirrorDataTableDefinition& def, AssetDocument& outDoc);
        KITE_API static bool DecodeMirrorDataTable(const AssetDocument& doc, MirrorDataTableDefinition& outDef, std::string* outError = nullptr);
        KITE_API static bool SaveMirrorDataTable(const std::string& filepath, const MirrorDataTableDefinition& def, std::string* outError = nullptr);
        KITE_API static bool LoadMirrorDataTable(const std::string& filepath, MirrorDataTableDefinition& outDef, std::string* outError = nullptr);

        // --- Chooser Table Codec ---
        KITE_API static bool EncodeChooserTable(const ChooserTableDefinition& def, AssetDocument& outDoc);
        KITE_API static bool DecodeChooserTable(const AssetDocument& doc, ChooserTableDefinition& outDef, std::string* outError = nullptr);
        KITE_API static bool SaveChooserTable(const std::string& filepath, const ChooserTableDefinition& def, std::string* outError = nullptr);
        KITE_API static bool LoadChooserTable(const std::string& filepath, ChooserTableDefinition& outDef, std::string* outError = nullptr);

        // --- Animation Montage Codec ---
        KITE_API static bool EncodeAnimationMontage(const AnimationMontageDefinition& def, AssetDocument& outDoc);
        KITE_API static bool DecodeAnimationMontage(const AssetDocument& doc, AnimationMontageDefinition& outDef, std::string* outError = nullptr);
        KITE_API static bool SaveAnimationMontage(const std::string& filepath, const AnimationMontageDefinition& def, std::string* outError = nullptr);
        KITE_API static bool LoadAnimationMontage(const std::string& filepath, AnimationMontageDefinition& outDef, std::string* outError = nullptr);

        // --- Animation RigGraph Codec ---
        KITE_API static bool EncodeRigGraph(const RigGraphDefinition& def, AssetDocument& outDoc);
        KITE_API static bool DecodeRigGraph(const AssetDocument& doc, RigGraphDefinition& outDef, std::string* outError = nullptr);
        KITE_API static bool SaveRigGraph(const std::string& filepath, const RigGraphDefinition& def, std::string* outError = nullptr);
        KITE_API static bool LoadRigGraph(const std::string& filepath, RigGraphDefinition& outDef, std::string* outError = nullptr);

        // --- State Machine Compilation & Extraction ---
        KITE_API static std::shared_ptr<AnimationStateMachine> CompileStateMachineFromDefinition(const AnimatorControllerDefinition& def,
            std::shared_ptr<const Skeleton> skeleton = nullptr, const std::string& ownerPath = "", std::string* diagnostic = nullptr,
            const std::unordered_map<std::string, std::shared_ptr<const AnimationClip>>* inMemoryClips = nullptr);
        KITE_API static AnimatorControllerDefinition ExtractDefinitionFromStateMachine(const AnimationStateMachine& sm,
            const Skeleton* skeleton = nullptr, std::string* diagnostic = nullptr);
        KITE_API static std::string EncodeControllerToText(const AnimatorControllerDefinition& def);
        KITE_API static bool DecodeControllerFromText(const std::string& text, AnimatorControllerDefinition& outDef, std::string* outError = nullptr);

        KITE_API static bool EncodeGeometry(const SkeletalMeshData& data, const std::string& signature,
                                   std::vector<uint8_t>& bytes, std::string* diagnostic = nullptr);
        KITE_API static bool EncodeGeometryWithLODs(const SkeletalMeshData& data,
                                           const std::string& signature,
                                           const SHA256Digest& productKey,
                                           const SkeletalMeshLODProfile& lodProfile,
                                           bool generateLODs,
                                           std::vector<uint8_t>& outBytes,
                                           std::string* diagnostic = nullptr,
                                           SkeletalMeshLODChain* outChain = nullptr,
                                           bool generateClusters = false,
                                           SkeletalClusterData* outClusters = nullptr);
        KITE_API static bool DecodeGeometry(std::span<const uint8_t> bytes, SkeletalMeshData& data,
                                   std::string* signature = nullptr, std::string* diagnostic = nullptr,
                                   const std::string& expectedSignature = "");

        // --- Binary Cooked Geometry Baking & Loading ---
        KITE_API static bool BakeSkeletalMeshGeometry(const std::string& binaryPath, const SkeletalMeshData& data, const std::string& skeletonSignature, std::string* outError = nullptr);
        KITE_API static bool BakeSkeletalMeshGeometryWithLODs(const std::string& binaryPath,
                                                     const SkeletalMeshData& data,
                                                     const std::string& skeletonSignature,
                                                     const SHA256Digest& productKey,
                                                     const SkeletalMeshLODProfile& lodProfile,
                                                     bool generateLODs = true,
                                                     std::string* outError = nullptr,
                                                     SkeletalMeshLODChain* outChain = nullptr,
                                                     bool generateClusters = false,
                                                     SkeletalClusterData* outClusters = nullptr);
        KITE_API static bool LoadSkeletalMeshGeometry(const std::string& binaryPath, SkeletalMeshData& outData, std::string* outSignature = nullptr, std::string* outError = nullptr);

        // --- Dependency Graph Enumeration (M21-A1.3) ---
        KITE_API static std::vector<AnimationDependencyEdge> EnumerateAnimationDependencies(const SkeletonDefinition& def);
        KITE_API static std::vector<AnimationDependencyEdge> EnumerateAnimationDependencies(const SkeletalMeshDefinition& def);
        KITE_API static std::vector<AnimationDependencyEdge> EnumerateAnimationDependencies(const AnimationClipDefinition& def);
        KITE_API static std::vector<AnimationDependencyEdge> EnumerateAnimationDependencies(const AnimatorControllerDefinition& def);
        KITE_API static std::vector<AnimationDependencyEdge> EnumerateAnimationDependencies(const AnimationRetargetProfileDefinition& def);
        KITE_API static std::vector<AnimationDependencyEdge> EnumerateAnimationDependencies(const PoseSearchSchemaDefinition& def);
        KITE_API static std::vector<AnimationDependencyEdge> EnumerateAnimationDependencies(const PoseSearchNormalizationSetDefinition& def);
        KITE_API static std::vector<AnimationDependencyEdge> EnumerateAnimationDependencies(const MirrorDataTableDefinition& def);
        KITE_API static std::vector<AnimationDependencyEdge> EnumerateAnimationDependencies(const ChooserTableDefinition& def);
        KITE_API static std::vector<AnimationDependencyEdge> EnumerateAnimationDependencies(const PoseSearchDatabaseDefinition& def);
        KITE_API static std::vector<AnimationDependencyEdge> EnumerateAnimationDependencies(const PoseSearchInteractionDatabaseDefinition& def);
        KITE_API static std::vector<AnimationDependencyEdge> EnumerateAnimationDependencies(const AnimationMontageDefinition& def);
        KITE_API static std::vector<AnimationDependencyEdge> EnumerateAnimationDependencies(const RigGraphDefinition& def);
        KITE_API static bool EnumerateAnimationDependenciesFromFile(const std::filesystem::path& filepath,
                                                           std::vector<AnimationDependencyEdge>& outDeps,
                                                           std::string* outError = nullptr);
    };

}

