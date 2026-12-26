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
#include <Kite/Animator.hpp>
#include <Kite/SkeletalMesh.hpp>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace Kite {
    class CompiledControllerProgram;
    class CompiledMontage;
    class PoseSearchDatabase;
    class PoseSearchNormalizationSet;
    class PoseSearchInteractionDatabase;
    class ChooserTable;
    class RigGraphProgram;

    enum class AnimationDependencyKind : uint32_t {
        Skeleton = 0,
        SkeletalGeometry = 1,
        AnimationClip = 2,
        AnimatorController = 3,
        SkeletalMesh = 4,
        Material = 5,
        AvatarMask = 6,
        RetargetProfile = 7,
        SourceImport = 8,
        PoseSearchDatabase = 9,
        AnimationMontage = 10,
        AnimationRigGraph = 11,
        PoseSearchSchema = 12,
        MirrorDataTable = 13,
        ChooserTable = 14,
        PoseSearchNormalizationSet = 15,
        PoseSearchInteractionDatabase = 16
    };

    struct AnimationDependencyEdge {
        std::string OwnerField;
        std::string TargetReference;
        AnimationDependencyKind TargetKind = AnimationDependencyKind::Skeleton;
        bool RequiredForRuntime = true;
    };

    /// Unified thread-safe weak-pointer flyweight cache for immutable animation runtime resources.
    class AnimationResourceCache {
    public:
        KITE_API static AnimationResourceCache& Get();

        std::shared_ptr<const Skeleton> FindSkeleton(const std::string& pathKey, uint64_t revision) const;
        void StoreSkeleton(const std::string& pathKey, uint64_t revision, const std::shared_ptr<const Skeleton>& skeleton);

        std::shared_ptr<const AnimationClip> FindClip(const std::string& pathKey,
                                                      uint64_t revision,
                                                      const std::string& rigSignature) const;
        void StoreClip(const std::string& pathKey,
                       uint64_t revision,
                       const std::string& rigSignature,
                       const std::shared_ptr<const AnimationClip>& clip);

        std::shared_ptr<const SkeletalMesh> FindMesh(const std::string& pathKey, uint64_t revision) const;
        void StoreMesh(const std::string& pathKey, uint64_t revision, const std::shared_ptr<const SkeletalMesh>& mesh);

        std::shared_ptr<const CompiledControllerProgram> FindProgram(const std::string& assetKey,
                                                                     uint64_t semanticRevision,
                                                                     const std::string& rigSignature) const;
        void StoreProgram(const std::string& assetKey,
                          uint64_t semanticRevision,
                          const std::string& rigSignature,
                          const std::shared_ptr<const CompiledControllerProgram>& program);

        KITE_API std::shared_ptr<const CompiledControllerProgram> FindProgramByFileRevision(
            const std::string& pathKey,
            uint64_t fileRevision,
            const std::string& rigSignature) const;
        KITE_API void StoreProgramByFileRevision(
            const std::string& pathKey,
            uint64_t fileRevision,
            const std::string& rigSignature,
            const std::shared_ptr<const CompiledControllerProgram>& program);

        KITE_API std::shared_ptr<const CompiledMontage> FindMontage(
            const std::string& pathKey,
            uint64_t revision,
            const std::string& rigSignature) const;
        KITE_API void StoreMontage(
            const std::string& pathKey,
            uint64_t revision,
            const std::string& rigSignature,
            const std::shared_ptr<const CompiledMontage>& montage);

        std::shared_ptr<const PoseSearchDatabase> FindPoseDatabase(const std::string& pathKey,
                                                                   uint64_t revision,
                                                                   const std::string& rigSignature) const;
        void StorePoseDatabase(const std::string& pathKey,
                               uint64_t revision,
                               const std::string& rigSignature,
                               const std::shared_ptr<const PoseSearchDatabase>& db);

        KITE_API std::shared_ptr<const ChooserTable> FindChooserTable(const std::string& pathKey,
                                                                      uint64_t revision) const;
        KITE_API void StoreChooserTable(const std::string& pathKey,
                                        uint64_t revision,
                                        const std::shared_ptr<const ChooserTable>& table);

        KITE_API std::shared_ptr<const RigGraphProgram> FindRigGraph(const std::string& pathKey,
                                                                     uint64_t revision,
                                                                     const std::string& rigSignature) const;
        KITE_API void StoreRigGraph(const std::string& pathKey,
                                    uint64_t revision,
                                    const std::string& rigSignature,
                                    const std::shared_ptr<const RigGraphProgram>& program);

        KITE_API void Clear();
        size_t GetCachedCount() const;
    };

    void EnumerateSkeletalMeshDependencies(const SkeletalMeshDefinition& def, std::vector<AnimationDependencyEdge>& outEdges);
    void EnumerateAnimationClipDependencies(const AnimationClipDefinition& def, std::vector<AnimationDependencyEdge>& outEdges);
    void EnumerateAnimatorControllerDependencies(const AnimatorControllerDefinition& def, std::vector<AnimationDependencyEdge>& outEdges);
    void EnumerateRetargetProfileDependencies(const AnimationRetargetProfileDefinition& def, std::vector<AnimationDependencyEdge>& outEdges);

    // Reads through FileSystem so cooked resources also work in mounted packages.
    KITE_API std::string ResolveAnimationReference(const std::string& reference, const std::string& ownerPath = "");
    KITE_API std::shared_ptr<Skeleton> BuildAnimationSkeleton(const SkeletonDefinition& definition, std::string* diagnostic = nullptr);
    KITE_API std::shared_ptr<const Skeleton> LoadAnimationSkeleton(const std::string& reference,
                                                                   const std::string& ownerPath = "",
                                                                   std::string* diagnostic = nullptr);
    KITE_API std::shared_ptr<const AnimationClip> LoadAnimationClipResource(const std::string& reference,
                                                                   const std::shared_ptr<const Skeleton>& rig,
                                                                   const std::string& ownerPath = "",
                                                                   std::string* diagnostic = nullptr);
    std::shared_ptr<const SkeletalMesh> LoadAnimationMesh(const std::string& reference,
                                                          const std::string& ownerPath = "",
                                                          std::string* diagnostic = nullptr);
    std::shared_ptr<Animator> LoadAnimationAnimator(const std::string& reference,
                                                    std::shared_ptr<const Skeleton> rig,
                                                    const std::string& ownerPath = "",
                                                    std::string* diagnostic = nullptr);
    KITE_API std::shared_ptr<const CompiledControllerProgram> LoadCompiledControllerProgram(
        const std::string& reference,
        std::shared_ptr<const Skeleton> rig = nullptr,
        const std::string& ownerPath = "",
        std::string* diagnostic = nullptr);
    KITE_API std::shared_ptr<const CompiledMontage> LoadAnimationMontageResource(
        const std::string& reference,
        std::shared_ptr<const Skeleton> rig = nullptr,
        const std::string& ownerPath = "",
        std::string* diagnostic = nullptr);
    KITE_API std::shared_ptr<const PoseSearchDatabase> LoadPoseSearchDatabaseResource(
        const std::string& reference,
        const std::shared_ptr<const Skeleton>& rig,
        const std::string& ownerPath = "",
        std::string* diagnostic = nullptr);
    KITE_API std::shared_ptr<const PoseSearchNormalizationSet> LoadPoseSearchNormalizationSetResource(
        const std::string& reference,
        const std::shared_ptr<const Skeleton>& rig,
        const std::string& ownerPath = "",
        std::string* diagnostic = nullptr);
    KITE_API std::shared_ptr<const PoseSearchInteractionDatabase> LoadPoseSearchInteractionDatabaseResource(
        const std::string& reference,
        const std::string& ownerPath = "",
        std::string* diagnostic = nullptr);
    KITE_API std::shared_ptr<const ChooserTable> LoadChooserTableResource(
        const std::string& reference,
        const std::string& ownerPath = "",
        std::string* diagnostic = nullptr);
    KITE_API std::shared_ptr<const RigGraphProgram> LoadRigGraphResource(
        const std::string& reference,
        const std::shared_ptr<const Skeleton>& rig,
        const std::string& ownerPath = "",
        std::string* diagnostic = nullptr);
}
