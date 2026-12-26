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

#include <Kite/AnimationComponents.hpp>
#include <Kite/ComponentCodec.hpp>
#include <Kite/PhysicsHandles.hpp>
#include <Kite/PoseEvalContext.hpp>
#include <Kite/SceneData.hpp>
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <string>
#include <utility>
#include <vector>

namespace Kite {
    class PhysicsScene;
}

namespace Kite::SceneAnimationDetail {

    struct InlinePoseContextBundle {
        bool Active = false;
        PoseEvalContext Context{};
        std::vector<PhysicsBodyHandle> IgnoredBodies;
        std::vector<HandIKTargetInput> HandTargets;
        std::vector<ChainIKTargetInput> ChainTargets;
        std::vector<std::pair<std::string, BoneTransform>> RigEntityTargets;
    };

    bool IsFiniteVec3(const glm::vec3& v);
    bool IsFiniteMatrix(const glm::mat4& m);
    bool DecomposeTRS(const glm::mat4& mat, glm::vec3& outTranslation, glm::quat& outRotation, glm::vec3& outScale);
    glm::mat4 InterpolateMatrixTRS(const glm::mat4& prevMat, const glm::mat4& currMat, float alpha);
    glm::mat4 StripMatrixScale(const glm::mat4& mat);

    entt::entity ResolveSocketTargetEntityConst(const SceneData& scene,
                                                entt::entity socketEntity,
                                                const BoneSocketComponent& socket,
                                                std::string* outDiag = nullptr);

    AnimationIKSolver::ContactTraceFn MakeFootContactTraceFn(const PhysicsScene* physicsScene,
                                                              const std::vector<PhysicsBodyHandle>* ignoredBodies);

    void PrepareInlinePoseEvalBundles(SceneData& scene,
                                      const PhysicsScene* physicsScene,
                                      float dt,
                                      bool isRuntime,
                                      const std::vector<entt::entity>& playableActors,
                                      std::vector<InlinePoseContextBundle>& outBundles);

    void ExecuteWave2LocomotionWarping(SceneData& scene,
                                       float dt,
                                       bool isRuntime,
                                       bool forceSerial);

    void ExecuteWave1ProceduralIKAndSprings(SceneData& scene,
                                            float dt,
                                            bool isRuntime,
                                            bool forceSerial);

    void RegisterLocomotionWarpingCodec(ComponentCodecRegistry& codecs);
    void RegisterAnimationWave1ComponentCodecs(ComponentCodecRegistry& codecs);
    void RegisterMotionTrajectoryCodec(ComponentCodecRegistry& codecs);
    void ResetMotionTrajectory(SceneData& scene, entt::entity entity);
    void UpdateMotionTrajectories(SceneData& scene, float dt);
    void RegisterInteractionMotionMatchCodec(ComponentCodecRegistry& codecs);
    void UpdateInteractionMotionMatching(SceneData& scene, float dt);

} // namespace Kite::SceneAnimationDetail
