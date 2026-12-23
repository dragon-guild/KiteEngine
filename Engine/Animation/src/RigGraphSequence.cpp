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

#include <Kite/RigGraphSequence.hpp>
#include <algorithm>
#include <cmath>
#include <unordered_set>

namespace Kite {

namespace {

    template<typename T>
    void UpsertKeyframe(std::vector<Keyframe<T>>& keys, float t, const T& val, float eps = 1e-4f) {
        for (auto& k : keys) {
            if (std::abs(k.TimeStamp - t) <= eps) {
                k.TimeStamp = t;
                k.Value = val;
                return;
            }
        }
        Keyframe<T> kf;
        kf.TimeStamp = t;
        kf.Value = val;
        auto it = std::upper_bound(keys.begin(), keys.end(), t,
            [](float timeVal, const Keyframe<T>& existing) { return timeVal < existing.TimeStamp; });
        keys.insert(it, kf);
    }

    template<typename T>
    bool RemoveKeyframeNear(std::vector<Keyframe<T>>& keys, float t, float eps) {
        const size_t before = keys.size();
        keys.erase(std::remove_if(keys.begin(), keys.end(),
            [&](const Keyframe<T>& k) { return std::abs(k.TimeStamp - t) <= eps; }), keys.end());
        return keys.size() != before;
    }

    template<typename T>
    T EvalCatmullRom(const T& p0, const T& p1, const T& p2, const T& p3, float u) {
        const float u2 = u * u;
        const float u3 = u2 * u;
        return 0.5f * ((2.0f * p1) +
                       (-p0 + p2) * u +
                       (2.0f * p0 - 5.0f * p1 + 4.0f * p2 - p3) * u2 +
                       (-p0 + 3.0f * p1 - 3.0f * p2 + p3) * u3);
    }

    template<typename T>
    T SampleScalarOrVecTrack(const std::vector<Keyframe<T>>& keys, float t, AnimationInterpolation interp, const T& fallback) {
        if (keys.empty()) return fallback;
        if (keys.size() == 1u || t <= keys.front().TimeStamp) return keys.front().Value;
        if (t >= keys.back().TimeStamp) return keys.back().Value;

        size_t i1 = 1u;
        while (i1 < keys.size() && keys[i1].TimeStamp < t) ++i1;
        const size_t i0 = i1 - 1u;
        if (interp == AnimationInterpolation::Step) {
            return keys[i0].Value;
        }
        const float dt = keys[i1].TimeStamp - keys[i0].TimeStamp;
        const float u = (dt > 1e-6f) ? std::clamp((t - keys[i0].TimeStamp) / dt, 0.0f, 1.0f) : 0.0f;
        if (interp == AnimationInterpolation::CubicSpline && keys.size() >= 4u) {
            const size_t im1 = (i0 > 0u) ? (i0 - 1u) : 0u;
            const size_t ip2 = (i1 + 1u < keys.size()) ? (i1 + 1u) : (keys.size() - 1u);
            return EvalCatmullRom(keys[im1].Value, keys[i0].Value, keys[i1].Value, keys[ip2].Value, u);
        }
        return keys[i0].Value + (keys[i1].Value - keys[i0].Value) * u;
    }

    glm::quat SampleQuatTrack(const std::vector<Keyframe<glm::quat>>& keys, float t, AnimationInterpolation interp, const glm::quat& fallback) {
        if (keys.empty()) return fallback;
        if (keys.size() == 1u || t <= keys.front().TimeStamp) return glm::normalize(keys.front().Value);
        if (t >= keys.back().TimeStamp) return glm::normalize(keys.back().Value);

        size_t i1 = 1u;
        while (i1 < keys.size() && keys[i1].TimeStamp < t) ++i1;
        const size_t i0 = i1 - 1u;
        if (interp == AnimationInterpolation::Step) {
            return glm::normalize(keys[i0].Value);
        }
        const float dt = keys[i1].TimeStamp - keys[i0].TimeStamp;
        const float u = (dt > 1e-6f) ? std::clamp((t - keys[i0].TimeStamp) / dt, 0.0f, 1.0f) : 0.0f;
        glm::quat q0 = glm::normalize(keys[i0].Value);
        glm::quat q1 = glm::normalize(keys[i1].Value);
        if (glm::dot(q0, q1) < 0.0f) q1 = -q1;
        return glm::normalize(glm::slerp(q0, q1, u));
    }

} // namespace

    RigControlTrack* RigGraphSequence::FindTrack(const std::string& controlName) noexcept {
        for (auto& tr : Tracks) {
            if (tr.ControlName == controlName) return &tr;
        }
        return nullptr;
    }

    const RigControlTrack* RigGraphSequence::FindTrack(const std::string& controlName) const noexcept {
        for (const auto& tr : Tracks) {
            if (tr.ControlName == controlName) return &tr;
        }
        return nullptr;
    }

    void RigGraphSequence::Clear() noexcept {
        Tracks.clear();
    }

    void RigGraphSequence::InsertControlKey(const std::string& controlName,
                                            float timeSeconds,
                                            const RigControlValue& value,
                                            AnimationInterpolation interp) {
        if (controlName.empty() || !std::isfinite(timeSeconds)) return;
        const float clampedT = std::max(0.0f, timeSeconds);
        if (clampedT > Duration) Duration = clampedT;

        RigControlTrack* tr = FindTrack(controlName);
        if (!tr) {
            RigControlTrack created;
            created.ControlName = controlName;
            created.Interp = interp;
            Tracks.push_back(std::move(created));
            tr = &Tracks.back();
        }
        UpsertKeyframe(tr->Positions, clampedT, value.Transform.Translation);
        UpsertKeyframe(tr->Rotations, clampedT, glm::normalize(value.Transform.Rotation));
        UpsertKeyframe(tr->Scales, clampedT, value.Transform.Scale);
        UpsertKeyframe(tr->Scalars, clampedT, value.Scalar);
    }

    bool RigGraphSequence::RemoveControlKey(const std::string& controlName, float timeSeconds, float timeTolerance) {
        RigControlTrack* tr = FindTrack(controlName);
        if (!tr) return false;
        bool removed = false;
        removed |= RemoveKeyframeNear(tr->Positions, timeSeconds, timeTolerance);
        removed |= RemoveKeyframeNear(tr->Rotations, timeSeconds, timeTolerance);
        removed |= RemoveKeyframeNear(tr->Scales, timeSeconds, timeTolerance);
        removed |= RemoveKeyframeNear(tr->Scalars, timeSeconds, timeTolerance);
        return removed;
    }

    void RigGraphSequence::SampleAtTime(float timeSeconds,
                                        const RigGraphProgram& program,
                                        RigControlStateBuffer& outState) const {
        if (outState.Values.size() != program.Controls.size()) {
            outState.InitializeFromProgram(program);
        }
        for (const auto& tr : Tracks) {
            const int32_t idx = program.FindControlIndex(tr.ControlName);
            if (idx < 0 || static_cast<size_t>(idx) >= outState.Values.size()) continue;
            const auto& cc = program.Controls[static_cast<size_t>(idx)];
            auto& dst = outState.Values[static_cast<size_t>(idx)];
            BoneTransform xf;
            xf.Translation = SampleScalarOrVecTrack(tr.Positions, timeSeconds, tr.Interp, cc.DefaultTransform.Translation);
            xf.Rotation = SampleQuatTrack(tr.Rotations, timeSeconds, tr.Interp, cc.DefaultTransform.Rotation);
            xf.Scale = SampleScalarOrVecTrack(tr.Scales, timeSeconds, tr.Interp, cc.DefaultTransform.Scale);
            dst.Transform = RigControlStateBuffer::ClampTransformToLimits(xf, cc.Limits);
            const float sc = SampleScalarOrVecTrack(tr.Scalars, timeSeconds, tr.Interp, cc.DefaultScalar);
            dst.Scalar = cc.Limits.ClampScalar ? std::clamp(sc, cc.Limits.MinScalar, cc.Limits.MaxScalar) : sc;
            dst.HasOverride = true;
        }
    }

    bool RigGraphBackwardSolver::SolveFromClip(const RigGraphProgram& program,
                                               const Skeleton& rig,
                                               const AnimationClip& sourceClip,
                                               float sampleRate,
                                               RigGraphSequence& outSequence,
                                               std::string* outError) {
        if (outError) outError->clear();
        if (!rig.IsValid() || rig.GetBoneCount() == 0) {
            if (outError) *outError = "RigGraphBackwardSolver requires a valid Skeleton.";
            return false;
        }
        if (program.Controls.empty()) {
            if (outError) *outError = "RigGraphProgram has no Controls to solve into.";
            return false;
        }

        const float fps = (sampleRate > 1e-3f) ? sampleRate
                        : (sourceClip.GetTicksPerSecond() > 1e-3f ? sourceClip.GetTicksPerSecond() : 30.0f);
        const float duration = std::max(0.0f, sourceClip.GetDuration());
        const size_t frameCount = std::max<size_t>(1u, static_cast<size_t>(std::ceil(duration * fps)) + 1u);

        outSequence.Clear();
        outSequence.Duration = duration;
        outSequence.FrameRate = fps;

        AnimationPose pose(rig.GetBoneCount());
        std::vector<glm::mat4> boneGlobals;
        RigGraphScratch scratch;
        RigControlStateBuffer ctrlState;
        ctrlState.InitializeFromProgram(program);

        std::vector<size_t> evalOrder;
        rig.BuildEvaluationOrder(evalOrder);
        RigGraphExecutionContext ctx;
        ctx.FixedDt = 1.0f / fps;
        ctx.EvalOrder = &evalOrder;

        const bool hasAuthoredBackward = !program.BackwardOps.empty();
        std::vector<int32_t> fallbackBoneMap(program.Controls.size(), -1);
        if (!hasAuthoredBackward) {
            for (size_t i = 0; i < program.Controls.size(); ++i) {
                const auto& c = program.Controls[i];
                if (c.ParentSpace == RigSpaceType::ParentBone && c.ParentIndex >= 0) {
                    fallbackBoneMap[i] = c.ParentIndex;
                } else if (c.Name.starts_with("ctrl_")) {
                    fallbackBoneMap[i] = rig.FindBoneIndex(c.Name.substr(5));
                } else {
                    fallbackBoneMap[i] = rig.FindBoneIndex(c.Name);
                }
            }
        }

        for (size_t f = 0; f < frameCount; ++f) {
            const float t = std::min(duration, static_cast<float>(f) / fps);
            pose.InitFromSkeletonBindPose(rig);
            sourceClip.SamplePose(t, rig, pose, false);

            if (hasAuthoredBackward) {
                if (!RigGraphVM::ExecuteBackward(program, rig, pose, ctrlState, scratch, ctx, outError)) {
                    return false;
                }
                for (size_t i = 0; i < program.Controls.size(); ++i) {
                    if (ctrlState.Values[i].HasOverride) {
                        outSequence.InsertControlKey(program.Controls[i].Name, t, ctrlState.Values[i]);
                    }
                }
            } else {
                pose.ComputeGlobalMatricesWithOrder(rig, evalOrder, boneGlobals);
                for (size_t i = 0; i < program.Controls.size(); ++i) {
                    const int32_t bIdx = fallbackBoneMap[i];
                    if (bIdx < 0 || static_cast<size_t>(bIdx) >= boneGlobals.size()) continue;
                    const auto& cc = program.Controls[i];
                    const glm::mat4 refMat = cc.OffsetTransform.ToMatrix();
                    const BoneTransform localXf = BoneTransform::FromMatrix(
                        glm::inverse(refMat) * boneGlobals[static_cast<size_t>(bIdx)]);
                    RigControlValue v;
                    v.Transform = RigControlStateBuffer::ClampTransformToLimits(localXf, cc.Limits);
                    v.HasOverride = true;
                    outSequence.InsertControlKey(cc.Name, t, v);
                }
            }
        }
        return true;
    }

namespace {

    template<typename T, typename DistFn, typename LerpFn>
    void ReduceLinearKeys(std::vector<Keyframe<T>>& keys, float tol, DistFn distFn, LerpFn lerpFn) {
        if (keys.size() <= 2u) return;
        std::vector<Keyframe<T>> kept;
        kept.reserve(keys.size());
        kept.push_back(keys.front());
        size_t anchorIdx = 0u;
        for (size_t i = 1u; i + 1u < keys.size(); ++i) {
            const size_t nextIdx = i + 1u;
            const float span = keys[nextIdx].TimeStamp - keys[anchorIdx].TimeStamp;
            bool needKey = false;
            for (size_t j = anchorIdx + 1u; j < nextIdx; ++j) {
                const float u = (span > 1e-6f) ? std::clamp((keys[j].TimeStamp - keys[anchorIdx].TimeStamp) / span, 0.0f, 1.0f) : 0.0f;
                const T interp = lerpFn(keys[anchorIdx].Value, keys[nextIdx].Value, u);
                if (distFn(interp, keys[j].Value) > tol) {
                    needKey = true;
                    break;
                }
            }
            if (needKey) {
                kept.push_back(keys[i]);
                anchorIdx = i;
            }
        }
        kept.push_back(keys.back());
        keys = std::move(kept);
    }

} // namespace

    bool RigGraphClipBaker::BakeToClip(const RigGraphProgram& program,
                                       const Skeleton& rig,
                                       const RigGraphSequence& sequence,
                                       const RigBakeOptions& opts,
                                       AnimationClipDefinition& outClipDef,
                                       std::string* outError) {
        if (outError) outError->clear();
        if (!rig.IsValid() || rig.GetBoneCount() == 0) {
            if (outError) *outError = "RigGraphClipBaker requires a valid Skeleton.";
            return false;
        }
        const float fps = std::max(1.0f, opts.SampleRate);
        const float duration = std::max(0.0f, sequence.Duration);
        const size_t frameCount = std::max<size_t>(1u, static_cast<size_t>(std::ceil(duration * fps)) + 1u);
        const size_t boneCount = rig.GetBoneCount();

        outClipDef = AnimationClipDefinition{};
        outClipDef.SchemaVersion = 1u;
        outClipDef.Id = "baked_" + (program.Id.empty() ? "rig" : program.Id);
        outClipDef.Name = opts.ClipName.empty() ? "BakedRigClip" : opts.ClipName;
        outClipDef.Duration = duration;
        outClipDef.FrameRate = fps;
        outClipDef.SkeletonRef = opts.SkeletonRef;
        outClipDef.CompatibilitySignature = SkeletonDefinition::ComputeSignature(rig.GetBones());

        outClipDef.Channels.resize(boneCount);
        for (size_t b = 0; b < boneCount; ++b) {
            auto& ch = outClipDef.Channels[b];
            ch.BoneName = rig.GetBones()[b].Name;
            ch.BoneIndex = static_cast<int32_t>(b);
            ch.Positions.reserve(frameCount);
            ch.Rotations.reserve(frameCount);
            ch.Scales.reserve(frameCount);
        }

        // Gather curve target names written by ForwardOps.
        std::vector<std::string> curveNames;
        std::unordered_set<std::string> seenCurves;
        for (const auto& op : program.Ops) {
            if (!op.TargetName.empty() &&
                (op.OpCode == RigGraphOpCode::WriteCurve || op.OpCode == RigGraphOpCode::CorrectivePoseDriver)) {
                if (seenCurves.insert(op.TargetName).second) {
                    curveNames.push_back(op.TargetName);
                }
            }
        }
        std::vector<float> curveValues(curveNames.size(), 0.0f);
        outClipDef.Curves.resize(curveNames.size());
        for (size_t c = 0; c < curveNames.size(); ++c) {
            outClipDef.Curves[c].Id = "curve_" + curveNames[c];
            outClipDef.Curves[c].Name = curveNames[c];
            outClipDef.Curves[c].Keys.reserve(frameCount);
        }

        std::vector<size_t> evalOrder;
        rig.BuildEvaluationOrder(evalOrder);
        AnimationPose pose(boneCount);
        RigGraphScratch scratch;
        RigControlStateBuffer ctrlState;
        ctrlState.InitializeFromProgram(program);

        RigGraphExecutionContext ctx;
        ctx.FixedDt = 1.0f / fps;
        ctx.EvalOrder = &evalOrder;
        ctx.ControlState = &ctrlState;
        ctx.ReadOnlyControlState = &ctrlState;
        ctx.CurveNames = curveNames.empty() ? nullptr : &curveNames;
        ctx.Curves = curveNames.empty() ? nullptr : &curveValues;

        for (size_t f = 0; f < frameCount; ++f) {
            const float t = std::min(duration, static_cast<float>(f) / fps);
            pose.InitFromSkeletonBindPose(rig);
            if (opts.BaseClip) {
                opts.BaseClip->SamplePose(t, rig, pose, false);
            }
            sequence.SampleAtTime(t, program, ctrlState);
            std::fill(curveValues.begin(), curveValues.end(), 0.0f);

            if (!RigGraphVM::Execute(program, rig, pose, scratch, ctx, outError)) {
                return false;
            }

            for (size_t b = 0; b < boneCount; ++b) {
                const BoneTransform& xf = pose.Transforms[b];
                outClipDef.Channels[b].Positions.push_back({ t, xf.Translation });
                outClipDef.Channels[b].Rotations.push_back({ t, glm::normalize(xf.Rotation) });
                outClipDef.Channels[b].Scales.push_back({ t, xf.Scale });
            }
            for (size_t c = 0; c < curveNames.size(); ++c) {
                outClipDef.Curves[c].Keys.push_back({ t, curveValues[c] });
            }
        }

        if (opts.EnableKeyReduction) {
            auto vecDist = [](const glm::vec3& a, const glm::vec3& b) { return glm::length(a - b); };
            auto vecLerp = [](const glm::vec3& a, const glm::vec3& b, float u) { return a + (b - a) * u; };
            auto quatDist = [](const glm::quat& a, const glm::quat& b) {
                const float d = std::clamp(std::abs(glm::dot(glm::normalize(a), glm::normalize(b))), 0.0f, 1.0f);
                return 2.0f * std::acos(d);
            };
            auto quatLerp = [](const glm::quat& a, const glm::quat& b, float u) {
                glm::quat qa = glm::normalize(a);
                glm::quat qb = glm::normalize(b);
                if (glm::dot(qa, qb) < 0.0f) qb = -qb;
                return glm::normalize(glm::slerp(qa, qb, u));
            };
            auto fltDist = [](float a, float b) { return std::abs(a - b); };
            auto fltLerp = [](float a, float b, float u) { return a + (b - a) * u; };

            for (auto& ch : outClipDef.Channels) {
                ReduceLinearKeys(ch.Positions, opts.PositionTolerance, vecDist, vecLerp);
                ReduceLinearKeys(ch.Rotations, opts.RotationToleranceRad, quatDist, quatLerp);
                ReduceLinearKeys(ch.Scales, opts.ScaleTolerance, vecDist, vecLerp);
            }
            for (auto& crv : outClipDef.Curves) {
                ReduceLinearKeys(crv.Keys, opts.CurveTolerance, fltDist, fltLerp);
            }
        }
        return true;
    }

} // namespace Kite
