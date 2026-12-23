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

#include <Kite/DistanceMatching.hpp>

#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <limits>
#include <vector>

namespace Kite {
namespace {

    bool ContainsCaseInsensitive(const std::string& haystack, const char* needle) {
        if (!needle || !*needle) return false;
        std::string lowerHay;
        lowerHay.reserve(haystack.size());
        for (unsigned char c : haystack) {
            lowerHay.push_back(static_cast<char>(std::tolower(c)));
        }
        std::string lowerNeedle;
        for (const char* p = needle; *p; ++p) {
            lowerNeedle.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(*p))));
        }
        return lowerHay.find(lowerNeedle) != std::string::npos;
    }

    glm::mat4 ComputeAncestorBindMatrix(const Skeleton& skeleton, int boneIndex) {
        const auto& bones = skeleton.GetBones();
        glm::mat4 acc(1.0f);
        if (boneIndex < 0 || static_cast<size_t>(boneIndex) >= bones.size()) {
            return acc;
        }
        int parent = bones[static_cast<size_t>(boneIndex)].ParentID;
        int guard = 0;
        while (parent >= 0 && static_cast<size_t>(parent) < bones.size() && guard < static_cast<int>(bones.size())) {
            acc = bones[static_cast<size_t>(parent)].LocalTransform * acc;
            parent = bones[static_cast<size_t>(parent)].ParentID;
            ++guard;
        }
        return acc;
    }

} // namespace

    float DistanceMatching::FindTimeForDistance(const AnimationFloatCurve& curve, float targetDistance) noexcept {
        const auto& keys = curve.Keys;
        if (keys.empty()) {
            return 0.0f;
        }
        if (keys.size() == 1u || !std::isfinite(targetDistance)) {
            return keys.front().TimeStamp;
        }

        const float firstVal = keys.front().Value;
        if (targetDistance <= firstVal + 1e-6f) {
            return keys.front().TimeStamp;
        }

        const float lastVal = keys.back().Value;
        if (targetDistance >= lastVal - 1e-6f) {
            size_t i = keys.size() - 1u;
            while (i > 0u && std::abs(keys[i - 1u].Value - lastVal) <= 1e-6f) {
                --i;
            }
            return keys[i].TimeStamp;
        }

        const auto it = std::lower_bound(
            keys.begin() + 1,
            keys.end(),
            targetDistance - 1e-6f,
            [](const Keyframe<float>& k, float v) { return k.Value < v; });
        if (it == keys.end()) {
            return keys.back().TimeStamp;
        }
        const size_t idx = static_cast<size_t>(it - keys.begin());
        const float v0 = keys[idx - 1u].Value;
        const float v1 = keys[idx].Value;
        const float dv = v1 - v0;
        if (dv <= 1e-7f) {
            return keys[idx - 1u].TimeStamp;
        }
        const float t = std::clamp((targetDistance - v0) / dv, 0.0f, 1.0f);
        return keys[idx - 1u].TimeStamp + t * (keys[idx].TimeStamp - keys[idx - 1u].TimeStamp);
    }

    float DistanceMatching::FindZeroCrossingTime(const AnimationFloatCurve& curve) noexcept {
        return FindTimeForDistance(curve, 0.0f);
    }

    bool DistanceMatching::BakeDistanceCurve(const AnimationClip& clip,
                                             const Skeleton* skeleton,
                                             const DistanceCurveBakeOptions& options,
                                             AnimationFloatCurve& outCurve,
                                             std::string* outDiagnostic) {
        auto fail = [&](const std::string& msg) {
            if (outDiagnostic) *outDiagnostic = msg;
            return false;
        };

        if (options.CurveName.empty()) {
            return fail("Distance curve name cannot be empty");
        }

        const AnimationChannel* rootChannel = clip.FindChannel(options.RootBoneName);
        int rootBoneIndex = -1;
        if (skeleton) {
            rootBoneIndex = skeleton->FindBoneIndex(options.RootBoneName);
            if (!rootChannel && rootBoneIndex >= 0) {
                rootChannel = clip.FindChannel(rootBoneIndex);
            }
            if (!rootChannel && skeleton->GetBoneCount() > 0) {
                rootBoneIndex = 0;
                rootChannel = clip.FindChannel(skeleton->GetBones()[0].Name);
                if (!rootChannel) {
                    rootChannel = clip.FindChannel(0);
                }
            }
        } else if (!rootChannel && !clip.GetChannels().empty()) {
            rootChannel = &clip.GetChannels().front();
        }

        if (!rootChannel || rootChannel->Positions.empty()) {
            return fail("No root translation channel found for distance curve bake");
        }

        const float duration = std::max(0.0f, clip.GetDuration());
        if (!std::isfinite(duration) || duration <= 0.0f) {
            return fail("Clip duration must be positive and finite for distance curve bake");
        }

        // Transform root bone positions into character space via ancestor bind transforms.
        const bool useSkeletonTransform = (skeleton != nullptr && rootBoneIndex >= 0);
        glm::mat4 ancestorBind(1.0f);
        if (useSkeletonTransform) {
            ancestorBind = ComputeAncestorBindMatrix(*skeleton, rootBoneIndex);
        }
        const float explicitScale = (options.PositionScaleOverride > 0.0f && std::isfinite(options.PositionScaleOverride))
            ? options.PositionScaleOverride
            : 0.0f;

        // If an explicit scale override is given alongside a skeleton, apply only the rotation basis from ancestorBind
        // and replace the linear scale magnitude with PositionScaleOverride.
        if (useSkeletonTransform && explicitScale > 0.0f) {
            for (int c = 0; c < 3; ++c) {
                const float colLen = glm::length(glm::vec3(ancestorBind[c]));
                if (colLen > 1e-6f) {
                    ancestorBind[c] *= (explicitScale / colLen);
                }
            }
        }
        const float fallbackScale = (explicitScale > 0.0f) ? explicitScale : 1.0f;

        // Filter to strictly increasing finite timestamps clamped to [0, duration].
        std::vector<float> times;
        std::vector<glm::vec2> horizPos;
        times.reserve(rootChannel->Positions.size());
        horizPos.reserve(rootChannel->Positions.size());

        for (const auto& k : rootChannel->Positions) {
            if (!std::isfinite(k.TimeStamp) ||
                !std::isfinite(k.Value.x) || !std::isfinite(k.Value.y) || !std::isfinite(k.Value.z)) {
                continue;
            }
            const float t = std::clamp(k.TimeStamp, 0.0f, duration);
            glm::vec3 charPos = useSkeletonTransform
                ? glm::vec3(ancestorBind * glm::vec4(k.Value, 1.0f))
                : (k.Value * fallbackScale);
            const glm::vec2 xz(charPos.x, charPos.z);

            if (!times.empty() && t <= times.back() + 1e-6f) {
                horizPos.back() = xz;
                continue;
            }
            times.push_back(t);
            horizPos.push_back(xz);
        }

        if (times.empty()) {
            return fail("No valid position keyframes found on root channel");
        }

        const size_t n = times.size();
        std::vector<float> cumDist(n, 0.0f);
        for (size_t i = 1u; i < n; ++i) {
            cumDist[i] = cumDist[i - 1u] + glm::length(horizPos[i] - horizPos[i - 1u]);
        }
        const float totalDist = cumDist.back();

        std::vector<float> speeds(n, 0.0f);
        float maxSpeed = 0.0f;
        if (n >= 2u) {
            for (size_t i = 0u; i < n; ++i) {
                const size_t i0 = (i == 0u) ? 0u : (i - 1u);
                const size_t i1 = (i + 1u < n) ? (i + 1u) : (n - 1u);
                const float dt = times[i1] - times[i0];
                if (dt > 1e-6f) {
                    speeds[i] = glm::length(horizPos[i1] - horizPos[i0]) / dt;
                    maxSpeed = std::max(maxSpeed, speeds[i]);
                }
            }
        }

        // Resolve curve bake mode.
        DistanceCurveBakeMode resolvedMode = options.Mode;
        if (resolvedMode == DistanceCurveBakeMode::Auto) {
            const std::string& clipName = clip.GetName();
            const size_t tailIdx = static_cast<size_t>(static_cast<double>(n - 1u) * 0.75);
            const float tailDist = totalDist - cumDist[tailIdx];

            bool hasInteriorVelMin = false;
            if (n >= 3u && maxSpeed > 1e-3f) {
                const float tMin = duration * 0.10f;
                const float tMax = duration * 0.75f;
                for (size_t i = 1u; i + 1u < n; ++i) {
                    if (times[i] >= tMin && times[i] <= tMax && speeds[i] < 0.15f * maxSpeed) {
                        hasInteriorVelMin = true;
                        break;
                    }
                }
            }

            if (ContainsCaseInsensitive(clipName, "stop") || (totalDist > 0.05f && tailDist < 0.01f)) {
                resolvedMode = DistanceCurveBakeMode::ToStop;
            } else if (ContainsCaseInsensitive(clipName, "pivot") || hasInteriorVelMin) {
                resolvedMode = DistanceCurveBakeMode::Pivot;
            } else {
                resolvedMode = DistanceCurveBakeMode::FromStart;
            }
        }

        outCurve = AnimationFloatCurve{};
        outCurve.Id = "curve-distance";
        outCurve.Name = options.CurveName;
        outCurve.Interpolation = AnimationInterpolation::Linear;
        outCurve.Keys.resize(n);

        if (resolvedMode == DistanceCurveBakeMode::ToStop) {
            const float eps = std::max(0.0f, options.StopDistanceEpsilonMeters);
            bool stopped = false;
            for (size_t i = 0u; i < n; ++i) {
                const float rem = std::max(0.0f, totalDist - cumDist[i]);
                if (!stopped && rem <= eps) {
                    stopped = true;
                }
                Keyframe<float> k{};
                k.TimeStamp = times[i];
                k.Value = stopped ? 0.0f : -rem;
                outCurve.Keys[i] = k;
            }
        } else if (resolvedMode == DistanceCurveBakeMode::Pivot) {
            size_t apexIdx = n / 2u;
            float minSpd = std::numeric_limits<float>::infinity();
            const float tMin = std::min(0.15f, duration * 0.10f);
            const float tMax = duration * 0.75f;
            bool found = false;
            for (size_t i = 1u; i + 1u < n; ++i) {
                if (times[i] >= tMin && times[i] <= tMax && speeds[i] < minSpd) {
                    minSpd = speeds[i];
                    apexIdx = i;
                    found = true;
                }
            }
            if (!found && n >= 3u) {
                for (size_t i = 1u; i + 1u < n; ++i) {
                    if (speeds[i] < minSpd) {
                        minSpd = speeds[i];
                        apexIdx = i;
                    }
                }
            }
            const float apexDist = cumDist[apexIdx];
            for (size_t i = 0u; i < n; ++i) {
                Keyframe<float> k{};
                k.TimeStamp = times[i];
                k.Value = (i < apexIdx) ? -(apexDist - cumDist[i])
                    : (i == apexIdx) ? 0.0f
                    : (cumDist[i] - apexDist);
                outCurve.Keys[i] = k;
            }
        } else {
            for (size_t i = 0u; i < n; ++i) {
                Keyframe<float> k{};
                k.TimeStamp = times[i];
                k.Value = cumDist[i];
                outCurve.Keys[i] = k;
            }
        }

        // Enforce strict monotonic non-decreasing values against floating-point drift.
        for (size_t i = 1u; i < outCurve.Keys.size(); ++i) {
            if (outCurve.Keys[i].Value < outCurve.Keys[i - 1u].Value) {
                outCurve.Keys[i].Value = outCurve.Keys[i - 1u].Value;
            }
        }

        std::vector<std::string> errors;
        if (!outCurve.Validate(duration, &errors)) {
            return fail(errors.empty() ? "Baked distance curve failed validation" : errors.front());
        }
        return true;
    }

} // namespace Kite
