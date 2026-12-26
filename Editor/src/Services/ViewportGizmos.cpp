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

#include "EditorServicePreamble.hpp"
#include <Kite/SceneAnimationSystem.hpp>

void EditorLayer::AppendCameraAndRigGizmos(std::vector<Kite::RenderDebugLine>& outLines, float viewportAspect) const {
    if (!m_Scene) return;
    auto& reg = m_Scene->GetRegistry();
    const auto selected = m_SceneHierarchyPanel.GetSelectedEntity();
    const entt::entity selectedHandle = selected ? static_cast<entt::entity>(selected) : entt::null;

    auto safeAxis = [](const glm::vec3& col, const glm::vec3& fb) {
        const float len = glm::length(col);
        return (std::isfinite(len) && len > 1e-5f) ? (col / len) : fb;
    };
    auto emitLine = [&](const glm::vec3& a, const glm::vec3& b, const glm::vec4& col) {
        outLines.push_back(Kite::RenderDebugLine{nullptr, a, b, col});
    };

    auto camView = reg.view<Kite::TransformComponent, Kite::CameraComponent>();
    for (auto ent : camView) {
        if (ent == m_PilotedCameraEntity) continue;
        if (!Kite::IsEntityVisible(reg, ent, false)) continue;

        const auto& cam = camView.get<Kite::CameraComponent>(ent);
        const glm::mat4 worldMat = m_Scene->GetWorldTransform(ent);
        const glm::vec3 pos = glm::vec3(worldMat[3]);
        const glm::vec3 right = safeAxis(glm::vec3(worldMat[0]), {1, 0, 0});
        const glm::vec3 up = safeAxis(glm::vec3(worldMat[1]), {0, 1, 0});
        const glm::vec3 forward = -safeAxis(glm::vec3(worldMat[2]), {0, 0, 1});

        const bool isSelected = (ent == selectedHandle);
        const glm::vec4 col = isSelected
            ? glm::vec4(0.24f, 0.64f, 1.0f, 1.0f)
            : (cam.Primary ? glm::vec4(0.76f, 0.84f, 0.96f, 0.85f) : glm::vec4(0.52f, 0.57f, 0.64f, 0.60f));

        // 1. Stylized Camera Housing & Lens Icon (around entity origin)
        const glm::vec3 bw = right * 0.16f;
        const glm::vec3 bh = up * 0.14f;
        const glm::vec3 bd = forward * 0.34f;
        const glm::vec3 b000 = pos - bw - bh - bd, b100 = pos + bw - bh - bd;
        const glm::vec3 b010 = pos - bw + bh - bd, b110 = pos + bw + bh - bd;
        const glm::vec3 b001 = pos - bw - bh,      b101 = pos + bw - bh;
        const glm::vec3 b011 = pos - bw + bh,      b111 = pos + bw + bh;
        emitLine(b000, b100, col); emitLine(b100, b110, col); emitLine(b110, b010, col); emitLine(b010, b000, col);
        emitLine(b001, b101, col); emitLine(b101, b111, col); emitLine(b111, b011, col); emitLine(b011, b001, col);
        emitLine(b000, b001, col); emitLine(b100, b101, col); emitLine(b110, b111, col); emitLine(b010, b011, col);

        // Dual top film reels (classic camera icon silhouette)
        for (float reelZ : { -0.25f, -0.09f }) {
            const glm::vec3 rc = pos + forward * reelZ + up * 0.21f;
            constexpr int kReelSegs = 12;
            for (int s = 0; s < kReelSegs; ++s) {
                const float a0 = (6.2831853f * s) / kReelSegs;
                const float a1 = (6.2831853f * (s + 1)) / kReelSegs;
                const glm::vec3 p0 = rc + (forward * std::cos(a0) + up * std::sin(a0)) * 0.075f;
                const glm::vec3 p1 = rc + (forward * std::cos(a1) + up * std::sin(a1)) * 0.075f;
                emitLine(p0, p1, col);
            }
        }

        // Matte box lens hood along +forward
        const glm::vec3 lw = right * 0.14f, lh = up * 0.11f, ld = forward * 0.16f;
        const glm::vec3 l0 = pos + ld - lw - lh, l1 = pos + ld + lw - lh;
        const glm::vec3 l2 = pos + ld + lw + lh, l3 = pos + ld - lw + lh;
        emitLine(b001, l0, col); emitLine(b101, l1, col); emitLine(b111, l2, col); emitLine(b011, l3, col);
        emitLine(l0, l1, col);   emitLine(l1, l2, col);   emitLine(l2, l3, col);   emitLine(l3, l0, col);

        // 2. Frustum Wireframe (Perspective pyramid or Orthographic box + Up orientation triangle)
        const float aspect = cam.ResolveAspectRatio(viewportAspect);
        const float nDist = std::clamp(cam.NearClip, 0.15f, 5.0f);
        const float fDist = isSelected ? std::clamp(cam.FarClip, nDist + 0.5f, 18.0f) : std::clamp(cam.FarClip, nDist + 0.5f, 4.0f);
        float nh = 0.0f, nw = 0.0f, fh = 0.0f, fw = 0.0f;
        if (cam.Projection == Kite::CameraProjectionType::Orthographic) {
            nh = fh = cam.OrthoSize * 0.5f;
            nw = fw = nh * aspect;
        } else {
            const float tanHalf = std::tan(glm::radians(std::clamp(cam.FOV, 10.0f, 150.0f) * 0.5f));
            nh = nDist * tanHalf;
            nw = nh * aspect;
            fh = fDist * tanHalf;
            fw = fh * aspect;
        }
        const glm::vec3 nc = pos + forward * nDist;
        const glm::vec3 fc = pos + forward * fDist;
        const glm::vec3 n[4] = {
            nc - right * nw - up * nh, nc + right * nw - up * nh,
            nc + right * nw + up * nh, nc - right * nw + up * nh
        };
        const glm::vec3 f[4] = {
            fc - right * fw - up * fh, fc + right * fw - up * fh,
            fc + right * fw + up * fh, fc - right * fw + up * fh
        };
        for (int i = 0; i < 4; ++i) {
            const int j = (i + 1) & 3;
            emitLine(n[i], n[j], col);
            emitLine(f[i], f[j], col);
            emitLine(n[i], f[i], col);
        }
        // Up-indicator triangle on near plane top edge
        if (isSelected) {
            const glm::vec3 apex = nc + up * (nh * 1.25f);
            emitLine(nc + up * nh - right * (nw * 0.25f), apex, col);
            emitLine(nc + up * nh + right * (nw * 0.25f), apex, col);
        }
    }

    // Selected SpringArm probe boom visualization
    if (selectedHandle != entt::null && reg.valid(selectedHandle) &&
        reg.all_of<Kite::TransformComponent, Kite::SpringArmComponent>(selectedHandle)) {
        const auto& arm = reg.get<Kite::SpringArmComponent>(selectedHandle);
        const glm::mat4 worldMat = m_Scene->GetWorldTransform(selectedHandle);
        const glm::vec3 ax = safeAxis(glm::vec3(worldMat[0]), {1, 0, 0});
        const glm::vec3 ay = safeAxis(glm::vec3(worldMat[1]), {0, 1, 0});
        const glm::vec3 az = safeAxis(glm::vec3(worldMat[2]), {0, 0, 1});
        const glm::vec3 pivot = glm::vec3(worldMat[3]) + arm.TargetOffset;
        const glm::vec3 endPt = pivot + az * arm.EffectiveLength + ax * arm.SocketOffset.x + ay * arm.SocketOffset.y + az * arm.SocketOffset.z;
        const glm::vec4 boomCol(1.0f, 0.72f, 0.25f, 0.9f);
        emitLine(pivot, endPt, boomCol);
        const float r = std::clamp(arm.ProbeRadius, 0.05f, 1.0f);
        emitLine(endPt - ax * r, endPt + ax * r, boomCol);
        emitLine(endPt - ay * r, endPt + ay * r, boomCol);
        emitLine(endPt - az * r, endPt + az * r, boomCol);
    }
}

void EditorLayer::AppendDecalGizmos(std::vector<Kite::RenderDebugLine>& outLines) const {
    if (!m_Scene) return;
    auto& reg = m_Scene->GetRegistry();
    const auto selected = m_SceneHierarchyPanel.GetSelectedEntity();
    const entt::entity selectedHandle = selected ? static_cast<entt::entity>(selected) : entt::null;

    auto decalView = reg.view<Kite::TransformComponent, Kite::DecalVolumeComponent>();
    for (auto ent : decalView) {
        if (!Kite::IsEntityVisible(reg, ent, false)) continue;
        const auto& dvc = decalView.get<Kite::DecalVolumeComponent>(ent);
        const bool isSelected = (ent == selectedHandle);
        const glm::mat4 worldMat = m_Scene->GetWorldTransform(ent);
        const Kite::DecalWireframeGeometry geom =
            Kite::DecalProjectionHelper::BuildWireframeOBBAndArrow(worldMat, dvc.BoxExtents);
        if (!geom.Valid) continue;

        const glm::vec4 boxCol = isSelected
            ? (dvc.Enabled ? glm::vec4(0.24f, 0.88f, 1.0f, 1.0f) : glm::vec4(0.62f, 0.56f, 0.42f, 0.85f))
            : (dvc.Enabled ? glm::vec4(0.24f, 0.78f, 0.92f, 0.45f) : glm::vec4(0.45f, 0.45f, 0.48f, 0.30f));
        const glm::vec4 arrowCol = isSelected
            ? (dvc.Enabled ? glm::vec4(1.0f, 0.78f, 0.22f, 1.0f) : glm::vec4(0.70f, 0.60f, 0.42f, 0.85f))
            : (dvc.Enabled ? glm::vec4(0.95f, 0.72f, 0.25f, 0.50f) : glm::vec4(0.55f, 0.50f, 0.42f, 0.30f));

        for (const auto& edge : geom.BoxEdges) {
            outLines.push_back(Kite::RenderDebugLine{nullptr, edge.first, edge.second, boxCol});
        }
        outLines.push_back(Kite::RenderDebugLine{nullptr, geom.ProjectionShaft.first, geom.ProjectionShaft.second, arrowCol});
        for (const auto& barb : geom.ArrowHead) {
            outLines.push_back(Kite::RenderDebugLine{nullptr, barb.first, barb.second, arrowCol});
        }
    }
}

void EditorLayer::AppendDirectionalLightGizmos(std::vector<Kite::RenderDebugLine>& outLines) const {
    if (!m_Scene) return;

    const Kite::Entity selected = m_SceneHierarchyPanel.GetSelectedEntity();
    const entt::entity selectedHandle = selected
        ? static_cast<entt::entity>(selected)
        : entt::null;

    auto& reg = m_Scene->GetRegistry();
    auto view = reg.view<Kite::DirectionalLightComponent, Kite::TransformComponent>();
    for (auto ent : view) {
        if (reg.all_of<Kite::EntityStateComponent>(ent)) {
            const auto& state = reg.get<Kite::EntityStateComponent>(ent);
            if (!state.EnabledSelf || !state.VisibleSelf) continue;
        }

        const auto& dlc = view.get<Kite::DirectionalLightComponent>(ent);
        const glm::mat4 worldMat = m_Scene->GetWorldTransform(ent);
        const glm::vec3 center = glm::vec3(worldMat[3]);
        const glm::vec3 worldPlusZ = glm::vec3(worldMat[2]);
        const float zLen = glm::length(worldPlusZ);
        const glm::vec3 towardSun = (dlc.DirectionMode == Kite::SunDirectionMode::TransformRotation &&
                                     std::isfinite(zLen) && zLen > 1e-6f)
            ? (worldPlusZ / zLen)
            : dlc.GetDirection();
        const glm::vec3 emitDir = -towardSun;

        const glm::vec3 refUp = (std::abs(emitDir.y) < 0.92f)
            ? glm::vec3(0.0f, 1.0f, 0.0f)
            : glm::vec3(1.0f, 0.0f, 0.0f);
        const glm::vec3 uAxis = glm::normalize(glm::cross(refUp, emitDir));
        const glm::vec3 vAxis = glm::cross(emitDir, uAxis);

        const bool isSelected = (ent == selectedHandle);
        const bool isMoon = (dlc.AtmosphereSunLight && dlc.AtmosphereSunIndex == 1);
        const float alpha = isSelected ? 0.98f : 0.62f;
        const glm::vec4 baseCol = isMoon
            ? glm::vec4(0.62f, 0.82f, 1.0f, alpha)
            : (dlc.AtmosphereSunLight
                ? glm::vec4(1.0f, 0.86f, 0.24f, alpha)
                : glm::vec4(glm::clamp(dlc.Color, glm::vec3(0.35f), glm::vec3(1.0f)), alpha));

        auto emitLine = [&](const glm::vec3& a, const glm::vec3& b, const glm::vec4& c) {
            outLines.push_back(Kite::RenderDebugLine{ nullptr, a, b, c, true });
        };

        constexpr float kTwoPi = 6.28318530718f;
        constexpr int kCircleSegs = 20;
        const float ringRadius = isSelected ? 0.55f : 0.42f;
        for (int i = 0; i < kCircleSegs; ++i) {
            const float a0 = (static_cast<float>(i) / static_cast<float>(kCircleSegs)) * kTwoPi;
            const float a1 = (static_cast<float>(i + 1) / static_cast<float>(kCircleSegs)) * kTwoPi;
            emitLine(
                center + (uAxis * std::cos(a0) + vAxis * std::sin(a0)) * ringRadius,
                center + (uAxis * std::cos(a1) + vAxis * std::sin(a1)) * ringRadius,
                baseCol);
        }

        const float shaftLen = isSelected ? 3.2f : 2.1f;
        const auto emitArrow = [&](const glm::vec3& start, float len, const glm::vec4& col) {
            const glm::vec3 tip = start + emitDir * len;
            emitLine(start, tip, col);
            const float headLen = len * 0.14f;
            const float headWidth = len * 0.06f;
            emitLine(tip, tip - emitDir * headLen + uAxis * headWidth, col);
            emitLine(tip, tip - emitDir * headLen - uAxis * headWidth, col);
            emitLine(tip, tip - emitDir * headLen + vAxis * headWidth, col);
            emitLine(tip, tip - emitDir * headLen - vAxis * headWidth, col);
        };

        emitArrow(center, shaftLen, baseCol);

        constexpr int kOuterRays = 6;
        const float outerRadius = ringRadius * 0.82f;
        const float outerLen = shaftLen * 0.72f;
        const glm::vec4 outerCol(baseCol.r, baseCol.g, baseCol.b, baseCol.a * 0.78f);
        for (int i = 0; i < kOuterRays; ++i) {
            const float ang = (static_cast<float>(i) / static_cast<float>(kOuterRays)) * kTwoPi;
            const glm::vec3 offset = (uAxis * std::cos(ang) + vAxis * std::sin(ang)) * outerRadius;
            emitLine(center + offset, center + offset + emitDir * outerLen, outerCol);
        }
    }
}

void EditorLayer::AppendPhysicsColliderGizmos(std::vector<Kite::RenderDebugLine>& outLines) const {
    if (!m_Scene) return;
    auto& reg = m_Scene->GetRegistry();
    const auto selected = m_SceneHierarchyPanel.GetSelectedEntity();
    const entt::entity selectedHandle = selected ? static_cast<entt::entity>(selected) : entt::null;
    const bool drawAll = (m_ShowPhysicsDebug || m_PhysicsDrawSettings.DrawWireframe) &&
                         !m_PhysicsDrawSettings.DrawCollidersSelectedOnly;

    auto emitLine = [&](const glm::vec3& a, const glm::vec3& b, const glm::vec4& col) {
        outLines.push_back(Kite::RenderDebugLine{nullptr, a, b, col});
    };

    auto safeNormalize = [](const glm::vec3& v, const glm::vec3& fallback) {
        const float len = glm::length(v);
        return (std::isfinite(len) && len > 1e-5f) ? (v / len) : fallback;
    };

    auto decomposeWorld = [&](entt::entity ent, glm::vec3& outPos, glm::quat& outRot, glm::vec3& outScale) {
        const glm::mat4 worldMat = m_Scene->GetWorldTransform(ent);
        outPos = glm::vec3(worldMat[3]);
        const glm::vec3 c0 = glm::vec3(worldMat[0]);
        const glm::vec3 c1 = glm::vec3(worldMat[1]);
        const glm::vec3 c2 = glm::vec3(worldMat[2]);
        outScale = glm::vec3(
            std::max(0.001f, glm::length(c0)),
            std::max(0.001f, glm::length(c1)),
            std::max(0.001f, glm::length(c2)));
        const glm::vec3 ax = safeNormalize(c0, {1, 0, 0});
        const glm::vec3 ay = safeNormalize(c1, {0, 1, 0});
        glm::vec3 az = glm::cross(ax, ay);
        if (glm::length(az) <= 1e-5f) az = safeNormalize(c2, {0, 0, 1});
        else az = glm::normalize(az);
        const glm::vec3 orthoY = glm::normalize(glm::cross(az, ax));
        outRot = glm::normalize(glm::quat_cast(glm::mat3(ax, orthoY, az)));
    };

    auto emitBox = [&](const glm::vec3& center, const glm::quat& rot, const glm::vec3& halfExt, const glm::vec4& col) {
        const glm::vec3 h = glm::max(halfExt, glm::vec3(0.005f));
        glm::vec3 c[8];
        for (int i = 0; i < 8; ++i) {
            const glm::vec3 local((i & 1) ? h.x : -h.x, (i & 2) ? h.y : -h.y, (i & 4) ? h.z : -h.z);
            c[i] = center + (rot * local);
        }
        static constexpr int kEdges[12][2] = {
            {0,1},{1,3},{3,2},{2,0},
            {4,5},{5,7},{7,6},{6,4},
            {0,4},{1,5},{2,6},{3,7}
        };
        for (const auto& e : kEdges) emitLine(c[e[0]], c[e[1]], col);
    };

    auto emitCircle = [&](const glm::vec3& center, const glm::vec3& axisU, const glm::vec3& axisV, float r, const glm::vec4& col, int segs = 16) {
        constexpr float kTwoPi = 6.28318530718f;
        for (int i = 0; i < segs; ++i) {
            const float a0 = (static_cast<float>(i) / static_cast<float>(segs)) * kTwoPi;
            const float a1 = (static_cast<float>(i + 1) / static_cast<float>(segs)) * kTwoPi;
            const glm::vec3 p0 = center + (axisU * std::cos(a0) + axisV * std::sin(a0)) * r;
            const glm::vec3 p1 = center + (axisU * std::cos(a1) + axisV * std::sin(a1)) * r;
            emitLine(p0, p1, col);
        }
    };

    auto emitCapsule = [&](const glm::vec3& center, const glm::quat& rot, float radius, float halfHeight, uint8_t axisIdx, const glm::vec4& col) {
        const glm::vec3 localU = (axisIdx == 0) ? glm::vec3(1, 0, 0) : ((axisIdx == 2) ? glm::vec3(0, 0, 1) : glm::vec3(0, 1, 0));
        const glm::vec3 localA = (axisIdx == 0) ? glm::vec3(0, 1, 0) : glm::vec3(1, 0, 0);
        const glm::vec3 localB = (axisIdx == 2) ? glm::vec3(0, 1, 0) : glm::vec3(0, 0, 1);
        const glm::vec3 up = glm::normalize(rot * localU);
        const glm::vec3 right = glm::normalize(rot * localA);
        const glm::vec3 fwd = glm::normalize(rot * localB);
        const float r = std::max(radius, 0.005f);
        const float hh = std::max(halfHeight, 0.005f);
        const glm::vec3 tip = center + up * hh;
        const glm::vec3 base = center - up * hh;

        emitLine(base + right * r, tip + right * r, col);
        emitLine(base - right * r, tip - right * r, col);
        emitLine(base + fwd * r, tip + fwd * r, col);
        emitLine(base - fwd * r, tip - fwd * r, col);
        emitCircle(base, right, fwd, r, col, 16);
        emitCircle(tip, right, fwd, r, col, 16);

        constexpr int kHalfSegs = 8;
        constexpr float kPi = 3.14159265359f;
        for (int i = 0; i < kHalfSegs; ++i) {
            const float t0 = (static_cast<float>(i) / static_cast<float>(kHalfSegs)) * kPi;
            const float t1 = (static_cast<float>(i + 1) / static_cast<float>(kHalfSegs)) * kPi;
            emitLine(tip + (right * std::cos(t0) + up * std::sin(t0)) * r,
                     tip + (right * std::cos(t1) + up * std::sin(t1)) * r, col);
            emitLine(tip + (fwd * std::cos(t0) + up * std::sin(t0)) * r,
                     tip + (fwd * std::cos(t1) + up * std::sin(t1)) * r, col);
            emitLine(base + (right * std::cos(t0) - up * std::sin(t0)) * r,
                     base + (right * std::cos(t1) - up * std::sin(t1)) * r, col);
            emitLine(base + (fwd * std::cos(t0) - up * std::sin(t0)) * r,
                     base + (fwd * std::cos(t1) - up * std::sin(t1)) * r, col);
        }
    };

    auto pickColliderColor = [&](entt::entity ent, bool isTrigger, bool isSelected) -> glm::vec4 {
        const float alpha = isSelected ? 0.95f : 0.72f;
        if (isTrigger) return {1.0f, 0.85f, 0.15f, alpha};
        if (reg.all_of<Kite::RigidBody3D>(ent)) {
            const auto& rb = reg.get<Kite::RigidBody3D>(ent);
            if (rb.MotionType == Kite::BodyMotionType::Kinematic) {
                return {0.25f, 0.78f, 1.0f, alpha};
            }
            if (rb.MotionType == Kite::BodyMotionType::Dynamic || rb.IsDynamic) {
                return isSelected ? glm::vec4{0.35f, 1.0f, 0.55f, alpha} : glm::vec4{0.20f, 0.88f, 0.42f, alpha};
            }
        }
        return {0.72f, 0.76f, 0.84f, alpha};
    };

    auto emitShape = [&](entt::entity ent, const Kite::CollisionShape3D& cs,
                         const glm::vec3& worldPos, const glm::quat& worldRot, const glm::vec3& worldScale,
                         const glm::vec4& col) {
        const glm::vec3 shapePos = worldPos + (worldRot * (cs.Offset * worldScale));
        const glm::quat shapeRot = glm::normalize(worldRot * cs.Rotation);
        const float maxRadial = std::max(worldScale.x, worldScale.z);
        const float maxScale = std::max({worldScale.x, worldScale.y, worldScale.z});

        switch (cs.ShapeType) {
            case Kite::CollisionShapeType::Box:
                emitBox(shapePos, shapeRot, cs.HalfExtent * worldScale, col);
                break;
            case Kite::CollisionShapeType::Sphere: {
                const float r = std::max(0.005f, cs.Radius * maxScale);
                emitCircle(shapePos, shapeRot * glm::vec3(1, 0, 0), shapeRot * glm::vec3(0, 1, 0), r, col);
                emitCircle(shapePos, shapeRot * glm::vec3(1, 0, 0), shapeRot * glm::vec3(0, 0, 1), r, col);
                emitCircle(shapePos, shapeRot * glm::vec3(0, 1, 0), shapeRot * glm::vec3(0, 0, 1), r, col);
                break;
            }
            case Kite::CollisionShapeType::Capsule: {
                const float axS = (cs.CapsuleAxis == 0) ? worldScale.x : ((cs.CapsuleAxis == 2) ? worldScale.z : worldScale.y);
                const float radS = (cs.CapsuleAxis == 0)
                    ? std::max(worldScale.y, worldScale.z)
                    : ((cs.CapsuleAxis == 2) ? std::max(worldScale.x, worldScale.y) : std::max(worldScale.x, worldScale.z));
                emitCapsule(shapePos, shapeRot, cs.Radius * radS, cs.HalfHeight * axS, cs.CapsuleAxis, col);
                break;
            }
            case Kite::CollisionShapeType::Cylinder:
            case Kite::CollisionShapeType::Cone: {
                const glm::vec3 ax = shapeRot * glm::vec3(1, 0, 0);
                const glm::vec3 ay = shapeRot * glm::vec3(0, 1, 0);
                const glm::vec3 az = shapeRot * glm::vec3(0, 0, 1);
                const float r = std::max(0.005f, cs.Radius * maxRadial);
                const float hh = std::max(0.005f, cs.HalfHeight * worldScale.y);
                const glm::vec3 top = shapePos + ay * hh;
                const glm::vec3 bot = shapePos - ay * hh;
                emitCircle(bot, ax, az, r, col);
                if (cs.ShapeType == Kite::CollisionShapeType::Cylinder) {
                    emitCircle(top, ax, az, r, col);
                    emitLine(bot + ax * r, top + ax * r, col);
                    emitLine(bot - ax * r, top - ax * r, col);
                    emitLine(bot + az * r, top + az * r, col);
                    emitLine(bot - az * r, top - az * r, col);
                } else {
                    emitLine(bot + ax * r, top, col);
                    emitLine(bot - ax * r, top, col);
                    emitLine(bot + az * r, top, col);
                    emitLine(bot - az * r, top, col);
                }
                break;
            }
            case Kite::CollisionShapeType::Plane: {
                const glm::vec3 ax = shapeRot * glm::vec3(1, 0, 0);
                const glm::vec3 ay = shapeRot * glm::vec3(0, 1, 0);
                const glm::vec3 az = shapeRot * glm::vec3(0, 0, 1);
                const float hx = std::clamp(cs.HalfExtent.x * worldScale.x, 1.0f, 12.0f);
                const float hz = std::clamp(cs.HalfExtent.z * worldScale.z, 1.0f, 12.0f);
                const glm::vec3 p0 = shapePos - ax * hx - az * hz;
                const glm::vec3 p1 = shapePos + ax * hx - az * hz;
                const glm::vec3 p2 = shapePos + ax * hx + az * hz;
                const glm::vec3 p3 = shapePos - ax * hx + az * hz;
                emitLine(p0, p1, col); emitLine(p1, p2, col); emitLine(p2, p3, col); emitLine(p3, p0, col);
                emitLine(p0, p2, col); emitLine(p1, p3, col);
                emitLine(shapePos, shapePos + ay * 0.75f, col);
                break;
            }
            case Kite::CollisionShapeType::ConvexHull:
            case Kite::CollisionShapeType::Mesh: {
                Kite::CollisionShape3D fitted = cs;
                fitted.ShapeType = Kite::CollisionShapeType::Box;
                if (reg.all_of<Kite::MeshInstance3D>(ent)) {
                    if (auto src = Kite::ResolveMeshSourceCPU(const_cast<Kite::MeshInstance3D&>(reg.get<Kite::MeshInstance3D>(ent)))) {
                        Kite::FitColliderToMeshSource(*src, fitted);
                    }
                }
                const glm::vec3 meshPos = worldPos + (worldRot * (fitted.Offset * worldScale));
                const glm::vec3 h = glm::max(fitted.HalfExtent * worldScale, glm::vec3(0.05f));
                emitBox(meshPos, shapeRot, h, col);
                emitLine(meshPos - shapeRot * h, meshPos + shapeRot * h, col);
                break;
            }
        }
    };

    for (auto ent : reg.view<Kite::TransformComponent>()) {
        if (!drawAll && ent != selectedHandle) continue;
        if (!Kite::IsEntityVisible(reg, ent, false)) continue;

        const bool hasShape = reg.all_of<Kite::CollisionShape3D>(ent);
        const bool hasCompound = reg.all_of<Kite::CompoundCollider3D>(ent);
        const bool hasChar = reg.all_of<Kite::CharacterControllerComponent>(ent);
        const bool hasBody = reg.all_of<Kite::RigidBody3D>(ent);
        if (!hasShape && !hasCompound && !hasChar && !hasBody) continue;

        glm::vec3 worldPos(0.0f), worldScale(1.0f);
        glm::quat worldRot(1.0f, 0.0f, 0.0f, 0.0f);
        decomposeWorld(ent, worldPos, worldRot, worldScale);
        const bool isSelected = (ent == selectedHandle);

        if (hasShape) {
            const auto& cs = reg.get<Kite::CollisionShape3D>(ent);
            emitShape(ent, cs, worldPos, worldRot, worldScale, pickColliderColor(ent, cs.IsTrigger, isSelected));
        }

        if (hasCompound) {
            const auto& compound = reg.get<Kite::CompoundCollider3D>(ent);
            for (const auto& sub : compound.SubShapes) {
                emitShape(ent, sub.ToCollisionShape3D(), worldPos, worldRot, worldScale,
                          pickColliderColor(ent, sub.IsTrigger, isSelected));
            }
        }

        if (hasChar) {
            const auto& cc = reg.get<Kite::CharacterControllerComponent>(ent);
            const glm::vec4 charCol = isSelected ? glm::vec4{0.25f, 1.0f, 0.90f, 0.95f} : glm::vec4{0.18f, 0.85f, 0.78f, 0.72f};
            const float r = std::max(0.05f, cc.Settings.Radius * std::max(worldScale.x, worldScale.z));
            const float hh = std::max(0.05f, cc.Settings.HalfHeight * worldScale.y);
            const glm::vec3 center = worldPos + (worldRot * glm::vec3(0.0f, hh + r, 0.0f));
            emitCapsule(center, worldRot, r, hh, 1, charCol);
        }

        if (hasBody) {
            const auto& rb = reg.get<Kite::RigidBody3D>(ent);
            if (m_PhysicsDrawSettings.DrawCenterOfMass || glm::length(rb.CenterOfMassOffset) > 1e-4f) {
                const glm::vec3 com = worldPos + (worldRot * (rb.CenterOfMassOffset * worldScale));
                const glm::vec4 comCol(1.0f, 0.45f, 0.1f, 0.95f);
                constexpr float cross = 0.14f;
                emitLine(com - glm::vec3(cross, 0, 0), com + glm::vec3(cross, 0, 0), comCol);
                emitLine(com - glm::vec3(0, cross, 0), com + glm::vec3(0, cross, 0), comCol);
                emitLine(com - glm::vec3(0, 0, cross), com + glm::vec3(0, 0, cross), comCol);
            }
        }
    }
}

namespace {

    void PushSceneRigSeg(std::vector<Kite::RenderDebugLine>& outLines,
                         const glm::mat4& worldMat,
                         const glm::vec3& a,
                         const glm::vec3& b,
                         const glm::vec4& color) {
        const glm::vec3 wa = glm::vec3(worldMat * glm::vec4(a, 1.0f));
        const glm::vec3 wb = glm::vec3(worldMat * glm::vec4(b, 1.0f));
        outLines.push_back(Kite::RenderDebugLine{ nullptr, wa, wb, color, false });
    }

    void AppendSceneRigCircle(std::vector<Kite::RenderDebugLine>& outLines,
                              const glm::mat4& worldMat,
                              float radius,
                              int axisMode,
                              const glm::vec4& color,
                              int segs = 28) {
        constexpr float kTwoPi = 6.28318530718f;
        auto pt = [&](float a) -> glm::vec3 {
            const float c = std::cos(a) * radius;
            const float s = std::sin(a) * radius;
            if (axisMode == 0) return glm::vec3(c, 0.0f, s);
            if (axisMode == 1) return glm::vec3(c, s, 0.0f);
            return glm::vec3(0.0f, c, s);
        };
        for (int i = 0; i < segs; ++i) {
            PushSceneRigSeg(outLines, worldMat,
                            pt(kTwoPi * (static_cast<float>(i) / segs)),
                            pt(kTwoPi * (static_cast<float>(i + 1) / segs)), color);
        }
    }

    void AppendSceneRigShape(std::vector<Kite::RenderDebugLine>& outLines,
                             const glm::mat4& worldMat,
                             Kite::RigControlShape shape,
                             float scale,
                             const glm::vec4& color) {
        const float r = std::max(0.015f, scale);
        switch (shape) {
            case Kite::RigControlShape::Circle: {
                AppendSceneRigCircle(outLines, worldMat, r, 0, color, 32);
                break;
            }
            case Kite::RigControlShape::Box: {
                const glm::vec3 p[8] = {
                    { -r, -r, -r }, {  r, -r, -r }, {  r,  r, -r }, { -r,  r, -r },
                    { -r, -r,  r }, {  r, -r,  r }, {  r,  r,  r }, { -r,  r,  r }
                };
                static const int kEdges[12][2] = {
                    {0,1},{1,2},{2,3},{3,0},{4,5},{5,6},{6,7},{7,4},{0,4},{1,5},{2,6},{3,7}
                };
                for (const auto& e : kEdges) {
                    PushSceneRigSeg(outLines, worldMat, p[e[0]], p[e[1]], color);
                }
                break;
            }
            case Kite::RigControlShape::Sphere: {
                AppendSceneRigCircle(outLines, worldMat, r, 0, color, 20);
                AppendSceneRigCircle(outLines, worldMat, r, 1, color, 20);
                AppendSceneRigCircle(outLines, worldMat, r, 2, color, 20);
                break;
            }
            case Kite::RigControlShape::Diamond: {
                // UE5-style horizontal waist diamond + thin octagon ring
                const float h = r * 0.22f;
                const glm::vec3 ring[4] = {
                    { r, 0.0f, 0.0f }, { 0.0f, 0.0f, r }, { -r, 0.0f, 0.0f }, { 0.0f, 0.0f, -r }
                };
                const glm::vec3 top(0.0f, h, 0.0f);
                const glm::vec3 bot(0.0f, -h, 0.0f);
                for (int i = 0; i < 4; ++i) {
                    const glm::vec3& next = ring[(i + 1) & 3];
                    PushSceneRigSeg(outLines, worldMat, ring[i], next, color);
                    PushSceneRigSeg(outLines, worldMat, top, ring[i], color);
                    PushSceneRigSeg(outLines, worldMat, bot, ring[i], color);
                }
                break;
            }
            case Kite::RigControlShape::Arrow: {
                // UE5-style flat ground arrow pointing along +Z
                const float hw = r * 0.32f;
                const float aw = r * 0.65f;
                const glm::vec3 pts[7] = {
                    { -hw, 0.0f, -r * 0.85f }, {  hw, 0.0f, -r * 0.85f },
                    {  hw, 0.0f,  r * 0.25f }, {  aw, 0.0f,  r * 0.25f },
                    { 0.0f, 0.0f,  r * 1.10f },
                    { -aw, 0.0f,  r * 0.25f }, { -hw, 0.0f,  r * 0.25f }
                };
                for (int i = 0; i < 7; ++i) {
                    PushSceneRigSeg(outLines, worldMat, pts[i], pts[(i + 1) % 7], color);
                }
                break;
            }
        }
    }

    bool EntityHasRigGraph(Kite::Entity ent) {
        if (!ent || !ent.HasComponent<Kite::AnimatorComponent>()) return false;
        const auto& ac = ent.GetComponent<Kite::AnimatorComponent>();
        if (!ac.AnimatorInstance) return false;
        const auto& prog = ac.AnimatorInstance->GetCompiledProgram();
        return prog && !prog->RigGraphs.empty() && prog->RigGraphs.front() != nullptr;
    }

    bool GetRigData(Kite::Entity ent,
                    std::shared_ptr<const Kite::RigGraphProgram>& outRig,
                    std::shared_ptr<const Kite::Skeleton>& outSkel,
                    Kite::AnimationPose& outPose) {
        if (!EntityHasRigGraph(ent)) return false;
        const auto& ac = ent.GetComponent<Kite::AnimatorComponent>();
        const auto& prog = ac.AnimatorInstance->GetCompiledProgram();
        outRig = prog->RigGraphs.front();
        outSkel = ac.AnimatorInstance->GetSkeleton();
        if (!outRig || !outSkel || outSkel->GetBoneCount() == 0) return false;
        outPose = ac.AnimatorInstance->GetCurrentPose();
        if (outPose.Transforms.size() != outSkel->GetBoneCount()) {
            outPose.InitFromSkeletonBindPose(*outSkel);
        }
        return true;
    }

    glm::mat4 SceneRigComposeTRS(const Kite::BoneTransform& xf) noexcept {
        return glm::translate(glm::mat4(1.0f), xf.Translation) *
               glm::mat4_cast(glm::normalize(xf.Rotation)) *
               glm::scale(glm::mat4(1.0f), xf.Scale);
    }

    Kite::BoneTransform SceneRigDecomposeTRS(const glm::mat4& m) noexcept {
        Kite::BoneTransform out;
        out.Translation = glm::vec3(m[3]);
        const glm::vec3 sx(m[0]), sy(m[1]), sz(m[2]);
        out.Scale = glm::vec3(glm::length(sx), glm::length(sy), glm::length(sz));
        glm::mat3 rot(1.0f);
        if (out.Scale.x > 1e-6f) rot[0] = sx / out.Scale.x;
        if (out.Scale.y > 1e-6f) rot[1] = sy / out.Scale.y;
        if (out.Scale.z > 1e-6f) rot[2] = sz / out.Scale.z;
        out.Rotation = glm::normalize(glm::quat_cast(rot));
        return out;
    }

    std::string PickSceneRigControl(const Kite::RigGraphProgram& rig,
                                    const std::vector<glm::mat4>& ctrlWorlds,
                                    const Kite::PerspectiveCamera& cam,
                                    const ImVec2& viewportMin,
                                    const ImVec2& viewportBounds,
                                    const ImVec2& mousePos,
                                    float pickRadiusPx = 22.0f) {
        const float w = std::max(1.0f, viewportBounds.x);
        const float h = std::max(1.0f, viewportBounds.y);
        const glm::vec2 clickPx(mousePos.x - viewportMin.x, mousePos.y - viewportMin.y);
        if (clickPx.x < 0.0f || clickPx.x > w || clickPx.y < 0.0f || clickPx.y > h) return {};

        const glm::mat4 vp = cam.GetViewProjectionMatrix();
        const glm::mat4 invVp = glm::inverse(vp);
        const float ndcX = (clickPx.x / w) * 2.0f - 1.0f;
        const float ndcY = 1.0f - (clickPx.y / h) * 2.0f;
        glm::vec4 nearW = invVp * glm::vec4(ndcX, ndcY, 0.0f, 1.0f);
        glm::vec4 farW  = invVp * glm::vec4(ndcX, ndcY, 1.0f, 1.0f);
        glm::vec3 rayO(0.0f), rayD(0.0f, 0.0f, -1.0f);
        if (std::abs(nearW.w) > 1e-6f && std::abs(farW.w) > 1e-6f) {
            nearW /= nearW.w;
            farW  /= farW.w;
            rayO = glm::vec3(nearW);
            const glm::vec3 dir = glm::vec3(farW - nearW);
            const float len = glm::length(dir);
            if (len > 1e-6f) rayD = dir / len;
        }

        std::string bestName;
        float bestDepth = 1e30f;
        float bestDistPx = 1e30f;
        const size_t n = std::min(rig.Controls.size(), ctrlWorlds.size());
        for (size_t i = 0; i < n; ++i) {
            const auto& c = rig.Controls[i];
            if (!c.Visible) continue;
            const glm::vec3 center = glm::vec3(ctrlWorlds[i][3]);
            const glm::vec4 clip = vp * glm::vec4(center, 1.0f);
            if (clip.w <= 1e-5f) continue;
            const glm::vec3 ndc = glm::vec3(clip) / clip.w;
            const glm::vec2 sp((ndc.x * 0.5f + 0.5f) * w, (0.5f - ndc.y * 0.5f) * h);
            const float distPx = glm::length(sp - clickPx);

            const float worldAxisScale = std::max({
                glm::length(glm::vec3(ctrlWorlds[i][0])),
                glm::length(glm::vec3(ctrlWorlds[i][1])),
                glm::length(glm::vec3(ctrlWorlds[i][2]))
            });
            const glm::vec3 oc = rayO - center;
            const float b = glm::dot(oc, rayD);
            const float r = std::max(0.03f, c.ShapeScale * worldAxisScale * 0.55f);
            const float disc = b * b - (glm::dot(oc, oc) - r * r);
            const bool sphereHit = (disc >= 0.0f && (-b + std::sqrt(std::max(0.0f, disc))) > 0.0f);
            if (!sphereHit && distPx > pickRadiusPx) continue;

            const float depth = clip.w;
            const bool closerCursor = (distPx < bestDistPx - 8.0f);
            const bool tiedCursorCloserDepth = (std::abs(distPx - bestDistPx) <= 8.0f && depth < bestDepth);
            if (bestName.empty() || closerCursor || tiedCursorCloserDepth) {
                bestName = c.Name;
                bestDepth = depth;
                bestDistPx = distPx;
            }
        }
        return bestName;
    }

} // namespace

Kite::Entity EditorLayer::ResolveActiveSceneControlRigActor() const {
    if (!m_Scene) return {};
    const Kite::Entity sel = m_SceneHierarchyPanel.GetSelectedEntity();
    if (EntityHasRigGraph(sel)) {
        m_ControlRigActorUUID = static_cast<std::uint64_t>(sel.GetUUID());
        return sel;
    }
    if (m_ControlRigActorUUID != 0ull) {
        Kite::Entity cached = m_Scene->GetEntityByUUID(Kite::UUID(m_ControlRigActorUUID));
        if (EntityHasRigGraph(cached)) return cached;
        m_ControlRigActorUUID = 0ull;
    }
    return {};
}

void EditorLayer::AppendSceneControlRigGizmos(std::vector<Kite::RenderDebugLine>& outLines) const {
    const Kite::Entity actor = ResolveActiveSceneControlRigActor();
    std::shared_ptr<const Kite::RigGraphProgram> rig;
    std::shared_ptr<const Kite::Skeleton> skel;
    Kite::AnimationPose pose;
    if (!GetRigData(actor, rig, skel, pose)) return;

    const auto& ac = actor.GetComponent<Kite::AnimatorComponent>();
    const glm::mat4 actorWorld = m_Scene->GetWorldTransform(actor);
    std::vector<glm::mat4> ctrlWorlds;
    if (!Kite::RigGraphVM::ComputeControlWorldTransforms(
            *rig, *skel, pose, &ac.RigControlOverrides, actorWorld, ctrlWorlds)) {
        return;
    }

    const size_t n = std::min(rig->Controls.size(), ctrlWorlds.size());
    for (size_t i = 0; i < n; ++i) {
        const auto& c = rig->Controls[i];
        if (!c.Visible) continue;
        glm::vec4 col = c.ShapeColor;
        float scale = c.ShapeScale;
        if (c.Name == m_SelectedSceneRigControl) {
            col = glm::vec4(1.0f, 0.82f, 0.22f, 1.0f);
            scale *= 1.15f;
        } else if (c.Name == m_HoveredSceneRigControl) {
            col = glm::vec4(0.32f, 0.92f, 1.0f, 1.0f);
            scale *= 1.08f;
        }
        AppendSceneRigShape(outLines, ctrlWorlds[i], c.Shape, scale, col);
    }
}

void EditorLayer::UpdateSceneControlRigHover(const ImVec2& viewportMin,
                                             const ImVec2& viewportBounds,
                                             const ImVec2& mousePos) {
    m_HoveredSceneRigControl.clear();
    if (!m_CameraController) return;
    const Kite::Entity actor = ResolveActiveSceneControlRigActor();
    std::shared_ptr<const Kite::RigGraphProgram> rig;
    std::shared_ptr<const Kite::Skeleton> skel;
    Kite::AnimationPose pose;
    if (!GetRigData(actor, rig, skel, pose)) return;

    const auto& ac = actor.GetComponent<Kite::AnimatorComponent>();
    const glm::mat4 actorWorld = m_Scene->GetWorldTransform(actor);
    std::vector<glm::mat4> ctrlWorlds;
    if (!Kite::RigGraphVM::ComputeControlWorldTransforms(
            *rig, *skel, pose, &ac.RigControlOverrides, actorWorld, ctrlWorlds)) {
        return;
    }
    m_HoveredSceneRigControl = PickSceneRigControl(
        *rig, ctrlWorlds, m_CameraController->GetCamera(), viewportMin, viewportBounds, mousePos);
}

bool EditorLayer::TryPickSceneControlRigControl(const ImVec2& viewportMin,
                                                const ImVec2& viewportBounds,
                                                const ImVec2& mousePos) {
    if (!m_CameraController) return false;
    const Kite::Entity actor = ResolveActiveSceneControlRigActor();
    std::shared_ptr<const Kite::RigGraphProgram> rig;
    std::shared_ptr<const Kite::Skeleton> skel;
    Kite::AnimationPose pose;
    if (!GetRigData(actor, rig, skel, pose)) return false;

    const auto& ac = actor.GetComponent<Kite::AnimatorComponent>();
    const glm::mat4 actorWorld = m_Scene->GetWorldTransform(actor);
    std::vector<glm::mat4> ctrlWorlds;
    if (!Kite::RigGraphVM::ComputeControlWorldTransforms(
            *rig, *skel, pose, &ac.RigControlOverrides, actorWorld, ctrlWorlds)) {
        return false;
    }
    const std::string picked = PickSceneRigControl(
        *rig, ctrlWorlds, m_CameraController->GetCamera(), viewportMin, viewportBounds, mousePos);
    if (picked.empty()) return false;
    m_SelectedSceneRigControl = picked;
    m_SceneRigGizmoState = {};
    m_ControlRigActorUUID = static_cast<std::uint64_t>(actor.GetUUID());
    m_SceneHierarchyPanel.SetSelectedEntity(actor);
    return true;
}

bool EditorLayer::RenderSceneControlRigGizmo(const ImVec2& viewportMin,
                                             const ImVec2& viewportBounds) {
    if (m_SelectedSceneRigControl.empty() || !m_CameraController) return false;
    if (!ImGui::GetIO().WantTextInput && ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
        m_SelectedSceneRigControl.clear();
        m_SceneRigGizmoState = {};
        return false;
    }
    Kite::Entity actor = ResolveActiveSceneControlRigActor();
    std::shared_ptr<const Kite::RigGraphProgram> rig;
    std::shared_ptr<const Kite::Skeleton> skel;
    Kite::AnimationPose pose;
    if (!GetRigData(actor, rig, skel, pose)) {
        m_SelectedSceneRigControl.clear();
        return false;
    }

    const int32_t cIdx = rig->FindControlIndex(m_SelectedSceneRigControl);
    if (cIdx < 0 || !rig->Controls[static_cast<size_t>(cIdx)].Visible) {
        m_SelectedSceneRigControl.clear();
        return false;
    }

    auto& ac = actor.GetComponent<Kite::AnimatorComponent>();
    const glm::mat4 actorWorld = m_Scene->GetWorldTransform(actor);
    std::vector<glm::mat4> ctrlWorlds;
    if (!Kite::RigGraphVM::ComputeControlWorldTransforms(
            *rig, *skel, pose, &ac.RigControlOverrides, actorWorld, ctrlWorlds) ||
        static_cast<size_t>(cIdx) >= ctrlWorlds.size()) {
        return false;
    }

    const glm::mat4 curWorld = ctrlWorlds[static_cast<size_t>(cIdx)];
    const Kite::BoneTransform curW = SceneRigDecomposeTRS(curWorld);

    Kite::StudioGizmoParams gp;
    gp.Operation = (m_GizmoType == ImGuizmo::OPERATION::ROTATE) ? Kite::StudioGizmoOp::Rotate
                 : (m_GizmoType == ImGuizmo::OPERATION::SCALE)  ? Kite::StudioGizmoOp::Scale
                                                                : Kite::StudioGizmoOp::Translate;
    gp.Space = (gp.Operation == Kite::StudioGizmoOp::Scale || m_GizmoModeLocal)
        ? Kite::StudioGizmoSpace::Local
        : Kite::StudioGizmoSpace::World;
    gp.SnapEnabled = m_SnapEnabled;
    gp.TranslateSnapStep = m_SnapTranslation;
    gp.RotateSnapDegrees = m_SnapRotation;
    gp.ScaleSnapStep = m_SnapScale;
    gp.CurrentScale = curW.Scale;
    gp.ScreenRadiusPx = 56.0f;
    const bool altHeldNow = Kite::Input::IsKeyPressed(Kite::KeyCode::LeftAlt) ||
                            Kite::Input::IsKeyPressed(Kite::KeyCode::RightAlt);
    gp.AllowInput = m_ViewportHovered && !m_PlayUIConsumedMouse && !m_SunOrbitActive &&
                    !ImGui::IsMouseDown(ImGuiMouseButton_Right) &&
                    !ImGui::IsMouseDown(ImGuiMouseButton_Middle) && !altHeldNow;

    const ImVec2 imgMax(viewportMin.x + viewportBounds.x, viewportMin.y + viewportBounds.y);
    ImDrawList* drawList = ImGui::GetWindowDrawList();
    const Kite::StudioGizmoResult res = Kite::ManipulateStudioTransformGizmo(
        drawList, viewportMin, imgMax, m_CameraController->GetCamera(),
        curW.Translation, curW.Rotation, gp, m_SceneRigGizmoState);

    // Subtle label pill next to the active control so the user always sees what they are dragging.
    {
        const glm::vec4 clip = m_CameraController->GetCamera().GetViewProjectionMatrix() *
                               glm::vec4(curW.Translation, 1.0f);
        if (clip.w > 1e-5f) {
            const glm::vec3 ndc = glm::vec3(clip) / clip.w;
            if (ndc.x >= -1.0f && ndc.x <= 1.0f && ndc.y >= -1.0f && ndc.y <= 1.0f) {
                const ImVec2 textPos(
                    viewportMin.x + (ndc.x * 0.5f + 0.5f) * viewportBounds.x + 12.0f,
                    viewportMin.y + (0.5f - ndc.y * 0.5f) * viewportBounds.y - 24.0f);
                const ImVec2 textSize = ImGui::CalcTextSize(m_SelectedSceneRigControl.c_str());
                drawList->AddRectFilled(
                    ImVec2(textPos.x - 5.0f, textPos.y - 2.0f),
                    ImVec2(textPos.x + textSize.x + 5.0f, textPos.y + textSize.y + 2.0f),
                    IM_COL32(20, 22, 26, 200), 4.0f);
                drawList->AddText(textPos, IM_COL32(255, 212, 72, 255), m_SelectedSceneRigControl.c_str());
            }
        }
    }

    if (res.Changed) {
        Kite::BoneTransform newW;
        newW.Translation = (gp.Operation == Kite::StudioGizmoOp::Scale) ? curW.Translation : res.NewWorldPos;
        newW.Rotation = (gp.Operation == Kite::StudioGizmoOp::Scale) ? curW.Rotation : glm::normalize(res.NewWorldRot);
        newW.Scale = (gp.Operation == Kite::StudioGizmoOp::Scale) ? glm::max(glm::vec3(0.01f), res.NewScale) : curW.Scale;

        std::vector<glm::mat4> boneGlobals;
        pose.ComputeGlobalMatrices(*skel, boneGlobals);
        const glm::mat4 newModelMat = glm::inverse(actorWorld) * SceneRigComposeTRS(newW);
        const auto& cc = rig->Controls[static_cast<size_t>(cIdx)];
        glm::mat4 parentMat(1.0f);
        if (cc.ParentSpace == Kite::RigSpaceType::ParentBone && cc.ParentIndex >= 0 &&
            static_cast<size_t>(cc.ParentIndex) < boneGlobals.size()) {
            parentMat = boneGlobals[static_cast<size_t>(cc.ParentIndex)];
        } else if (cc.ParentSpace == Kite::RigSpaceType::NullAnchor && cc.ParentIndex >= 0 &&
                   static_cast<size_t>(cc.ParentIndex) < rig->Nulls.size()) {
            const auto& n = rig->Nulls[static_cast<size_t>(cc.ParentIndex)];
            glm::mat4 nParent(1.0f);
            if (n.ParentBoneIndex >= 0 && static_cast<size_t>(n.ParentBoneIndex) < boneGlobals.size()) {
                nParent = boneGlobals[static_cast<size_t>(n.ParentBoneIndex)];
            }
            parentMat = nParent * SceneRigComposeTRS(n.OffsetTransform);
        } else if (cc.ParentSpace == Kite::RigSpaceType::ParentControl && cc.ParentIndex >= 0) {
            std::vector<glm::mat4> modelCtrls;
            if (Kite::RigGraphVM::ComputeControlWorldTransforms(
                    *rig, *skel, pose, &ac.RigControlOverrides, glm::mat4(1.0f), modelCtrls) &&
                static_cast<size_t>(cc.ParentIndex) < modelCtrls.size()) {
                parentMat = modelCtrls[static_cast<size_t>(cc.ParentIndex)];
            }
        }
        const glm::mat4 refMat = parentMat * SceneRigComposeTRS(cc.OffsetTransform);
        const Kite::BoneTransform localXf = SceneRigDecomposeTRS(glm::inverse(refMat) * newModelMat);
        ac.RigControlOverrides.SetTransform(*rig, m_SelectedSceneRigControl, localXf, true);
        ac.PendingRigControlTransforms.erase(m_SelectedSceneRigControl);
        ac.RigControlStateDirty = true;
    }
    return true;
}

void EditorLayer::EvaluateEditModeControlRigs(Kite::Timestep ts) {
    if (!m_Scene || m_SceneState != SceneState::Edit) return;
    bool anyRig = false;
    auto view = m_Scene->GetRegistry().view<Kite::AnimatorComponent>();
    for (auto e : view) {
        const auto& ac = view.get<Kite::AnimatorComponent>(e);
        if (ac.AnimatorInstance && ac.AnimatorInstance->GetCompiledProgram() &&
            !ac.AnimatorInstance->GetCompiledProgram()->RigGraphs.empty()) {
            anyRig = true;
            break;
        }
    }
    if (!anyRig) return;
    const float clampedDt = std::clamp(ts.GetSeconds(), 0.0f, 0.05f);
    m_Scene->ExecuteAnimationVFXPhase(Kite::Timestep(clampedDt), m_PhysicsScene.get());
}

