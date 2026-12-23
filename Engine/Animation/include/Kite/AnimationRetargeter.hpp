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
#include <Kite/AnimationClip.hpp>
#include <Kite/AnimationDefinition.hpp>
#include <Kite/AnimationResources.hpp>
#include <Kite/Skeleton.hpp>
#include <string>
#include <vector>

namespace Kite {

    struct RetargetValidationResult {
        bool Valid = false;
        std::vector<std::string> Errors;
        std::vector<std::string> Warnings;
    };

    struct RetargetBakeOptions {
        std::string OutputClipName;
        std::string SourceClipRef;
        std::string SourceSkeletonRef;
        std::string TargetSkeletonRef;
        std::string RetargetProfileRef;
        const AnimationClipDefinition* ExistingTargetClip = nullptr;
    };

    struct RetargetBakeResult {
        bool Success = false;
        AnimationClipDefinition TargetClip;
        std::vector<std::string> Errors;
        std::vector<std::string> Diagnostics;
    };

    class KITE_API AnimationRetargeter {
    public:
        static RetargetValidationResult ValidateProfileForRigs(const AnimationRetargetProfileDefinition& profile,
                                                               const SkeletonDefinition& sourceRig,
                                                               const SkeletonDefinition& targetRig);

        static RetargetBakeResult BakeClip(const AnimationClipDefinition& sourceClip,
                                           const SkeletonDefinition& sourceRig,
                                           const SkeletonDefinition& targetRig,
                                           const AnimationRetargetProfileDefinition& profile,
                                           const RetargetBakeOptions& options = {});

        static RetargetBakeResult BakeAndPublishToFile(const std::string& outputClipPath,
                                                       const AnimationClipDefinition& sourceClip,
                                                       const SkeletonDefinition& sourceRig,
                                                       const SkeletonDefinition& targetRig,
                                                       const AnimationRetargetProfileDefinition& profile,
                                                       const RetargetBakeOptions& options = {});
    };

}
