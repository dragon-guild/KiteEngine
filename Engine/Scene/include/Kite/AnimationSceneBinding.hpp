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
#include <Kite/AnimationResources.hpp>
#include <iosfwd>
#include <string>
#include <vector>
#include <Kite/AnimationComponents.hpp>

namespace Kite {
    struct SkeletalMeshComponent;
    struct AnimatorComponent;
    struct BoneSocketComponent;
    struct FootIKComponent;
    KITE_API bool ResolveAnimationBinding(SkeletalMeshComponent* mesh, AnimatorComponent* animator,
                                 const std::string& ownerPath = "");
    KITE_API bool MakeUniqueAnimatorController(SkeletalMeshComponent* mesh, AnimatorComponent& animator,
                                      const std::string& ownerPath = "",
                                      std::string* outNewAssetRef = nullptr,
                                      std::string* diagnostic = nullptr);
    void EnumerateEntityAnimationDependencies(const SkeletalMeshComponent* mesh,
                                              const AnimatorComponent* animator,
                                              std::vector<AnimationDependencyEdge>& outEdges);
    bool WriteAnimationComponentBindingLines(std::ostream& out,
                                             const SkeletalMeshComponent* mesh,
                                             const AnimatorComponent* animator,
                                             std::string* diagnostic = nullptr);

    void WriteBoneSocketComponentLines(std::ostream& out, const BoneSocketComponent& socket);
    bool ReadBoneSocketComponentLine(const std::string& trimmed, BoneSocketComponent& socket);

    void WriteFootIKComponentLines(std::ostream& out, const FootIKComponent& footIK);
    bool ReadFootIKComponentLine(const std::string& trimmed, FootIKComponent& footIK);
}
