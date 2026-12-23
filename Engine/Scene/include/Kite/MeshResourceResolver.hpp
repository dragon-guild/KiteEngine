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
#include <Kite/BuiltinMesh.hpp>
#include <entt/entity/fwd.hpp>
#include <glm/glm.hpp>
#include <cstdint>
#include <memory>
#include <string>

namespace Kite {
    class Scene;
    struct MeshInstance3D;
    struct KiteMeshSource;
    struct CollisionShape3D;

    uint64_t MeshSourceRevision(const KiteMeshSource& source);

    // Pure-CPU mesh identity/URI canonicalization (never initializes or touches GPU/RHI devices).
    bool CanonicalizeMeshAssetIdentity(MeshInstance3D& mesh);

    // Pure-CPU KiteMeshSource loader for physics colliders, cooker bounds, and mesh auto-fit.
    KITE_API std::shared_ptr<const KiteMeshSource> ResolveMeshSourceCPU(MeshInstance3D& mesh);

    // Compute local AABB half-extents / radius / half-height from bounds or KiteMeshSource into CollisionShape3D.
    bool FitColliderToBounds(const glm::vec3& boundsMin, const glm::vec3& boundsMax, CollisionShape3D& outShape);
    KITE_API bool FitColliderToMeshSource(const KiteMeshSource& source, CollisionShape3D& outShape);
    KITE_API bool EntityHasMeshSourceInHierarchy(const Scene& scene, entt::entity entity);
    KITE_API bool FitColliderToEntityMeshBounds(Scene& scene, entt::entity entity, CollisionShape3D& outShape);
}
