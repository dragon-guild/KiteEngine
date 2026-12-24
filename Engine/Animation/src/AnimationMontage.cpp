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

#include <Kite/AnimationMontage.hpp>
#include <Kite/AnimationAssetCodec.hpp>
#include <Kite/QuantizedAnimationClip.hpp>
#include <Kite/FileSystem.hpp>
#include <Kite/Path.hpp>
#include <Kite/SectionedBinaryContainer.hpp>

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>
#include <unordered_set>

namespace Kite {

    namespace {

        struct BinWriter {
            std::vector<uint8_t> Bytes;
            void U8(uint8_t v) { Bytes.push_back(v); }
            void U32(uint32_t v) {
                for (int i = 0; i < 4; ++i) Bytes.push_back(static_cast<uint8_t>((v >> (i * 8)) & 0xFFu));
            }
            void I32(int32_t v) { U32(std::bit_cast<uint32_t>(v)); }
            void F32(float v) { U32(std::bit_cast<uint32_t>(v)); }
            void Vec3(const glm::vec3& v) { F32(v.x); F32(v.y); F32(v.z); }
            void Quat(const glm::quat& q) { F32(q.x); F32(q.y); F32(q.z); F32(q.w); }
            void Str(const std::string& s) {
                U32(static_cast<uint32_t>(s.size()));
                Bytes.insert(Bytes.end(), s.begin(), s.end());
            }
            void Raw(const void* data, size_t size) {
                if (size > 0) {
                    const auto* p = static_cast<const uint8_t*>(data);
                    Bytes.insert(Bytes.end(), p, p + size);
                }
            }
        };

        struct BinReader {
            std::span<const uint8_t> Bytes;
            size_t Offset = 0;
            bool Good = true;

            size_t Left() const noexcept { return Bytes.size() - Offset; }
            uint8_t U8() {
                if (Left() < 1u) { Good = false; return 0u; }
                return Bytes[Offset++];
            }
            uint32_t U32() {
                if (Left() < 4u) { Good = false; return 0u; }
                uint32_t v = 0u;
                for (int i = 0; i < 4; ++i) v |= static_cast<uint32_t>(Bytes[Offset++]) << (i * 8);
                return v;
            }
            int32_t I32() { return std::bit_cast<int32_t>(U32()); }
            float F32() { return std::bit_cast<float>(U32()); }
            glm::vec3 Vec3() { const float x = F32(), y = F32(), z = F32(); return glm::vec3(x, y, z); }
            glm::quat Quat() { const float x = F32(), y = F32(), z = F32(), w = F32(); return glm::quat(w, x, y, z); }
            std::string Str() {
                const uint32_t len = U32();
                if (!Good || len > 1048576u || len > Left()) { Good = false; return {}; }
                std::string s(reinterpret_cast<const char*>(Bytes.data() + Offset), len);
                Offset += len;
                return s;
            }
            void ReadBytes(std::vector<uint8_t>& out, uint32_t size) {
                if (!Good || size > Left()) { Good = false; return; }
                out.assign(Bytes.data() + Offset, Bytes.data() + Offset + size);
                Offset += size;
            }
        };

        constexpr uint32_t kMaxMontageItems = 100000u;

    } // namespace

    bool AnimationNotifyStateDefinition::Validate(float maxDuration, std::vector<std::string>* outErrors) const {
        bool ok = true;
        if (NotifyName.empty()) {
            if (outErrors) outErrors->push_back("AnimationNotifyStateDefinition NotifyName cannot be empty");
            ok = false;
        }
        if (!std::isfinite(StartTime) || !std::isfinite(EndTime) || StartTime < 0.0f || EndTime <= StartTime) {
            if (outErrors) outErrors->push_back("AnimationNotifyStateDefinition requires finite 0 <= StartTime < EndTime");
            ok = false;
        }
        if (maxDuration > 0.0f && EndTime > maxDuration + 1e-4f) {
            if (outErrors) outErrors->push_back("AnimationNotifyStateDefinition EndTime exceeds clip duration");
            ok = false;
        }
        if (!std::isfinite(FloatParam)) {
            if (outErrors) outErrors->push_back("AnimationNotifyStateDefinition FloatParam must be finite");
            ok = false;
        }
        return ok;
    }

    bool MontageSectionDefinition::Validate(float maxDuration, std::vector<std::string>* outErrors) const {
        bool ok = true;
        if (Name.empty()) {
            if (outErrors) outErrors->push_back("MontageSectionDefinition Name cannot be empty");
            ok = false;
        }
        if (!std::isfinite(StartTime) || !std::isfinite(EndTime) || StartTime < 0.0f || EndTime <= StartTime) {
            if (outErrors) outErrors->push_back("MontageSectionDefinition requires finite 0 <= StartTime < EndTime");
            ok = false;
        }
        if (maxDuration > 0.0f && EndTime > maxDuration + 1e-4f) {
            if (outErrors) outErrors->push_back("MontageSectionDefinition EndTime exceeds clip duration");
            ok = false;
        }
        if (!std::isfinite(BlendInSeconds) || BlendInSeconds < 0.0f) {
            if (outErrors) outErrors->push_back("MontageSectionDefinition BlendInSeconds must be finite >= 0");
            ok = false;
        }
        return ok;
    }

    bool AnimationMontageDefinition::Validate(std::vector<std::string>* outErrors) const {
        bool ok = true;
        if (Name.empty()) {
            if (outErrors) outErrors->push_back("AnimationMontageDefinition Name cannot be empty");
            ok = false;
        }
        if (SlotName.empty()) {
            if (outErrors) outErrors->push_back("AnimationMontageDefinition SlotName cannot be empty");
            ok = false;
        }
        if (!std::isfinite(BlendInSeconds) || BlendInSeconds < 0.0f ||
            !std::isfinite(BlendOutSeconds) || BlendOutSeconds < 0.0f) {
            if (outErrors) outErrors->push_back("AnimationMontageDefinition blend durations must be finite >= 0");
            ok = false;
        }
        if (!std::isfinite(PlayRate) || PlayRate <= 0.0f) {
            if (outErrors) outErrors->push_back("AnimationMontageDefinition PlayRate must be finite > 0");
            ok = false;
        }
        if (NotifyStates.size() > 64u) {
            if (outErrors) outErrors->push_back("AnimationMontageDefinition supports at most 64 NotifyState windows");
            ok = false;
        }

        std::unordered_set<std::string> secNames;
        for (const auto& s : Sections) {
            ok &= s.Validate(0.0f, outErrors);
            if (!secNames.insert(s.Name).second) {
                if (outErrors) outErrors->push_back("Duplicate Montage section name: " + s.Name);
                ok = false;
            }
        }
        for (const auto& s : Sections) {
            if (!s.NextSectionName.empty() && !secNames.contains(s.NextSectionName)) {
                if (outErrors) outErrors->push_back("Montage section references missing NextSectionName: " + s.NextSectionName);
                ok = false;
            }
        }
        for (const auto& ns : NotifyStates) {
            ok &= ns.Validate(0.0f, outErrors);
        }
        for (const auto& mw : MotionWarpWindows) {
            ok &= mw.Validate(0.0f, outErrors);
        }
        return ok;
    }

    int32_t CompiledMontage::FindSectionIndex(const std::string& name) const noexcept {
        for (size_t i = 0; i < Sections.size(); ++i) {
            if (Sections[i].Name == name) {
                return static_cast<int32_t>(i);
            }
        }
        return -1;
    }

    bool CompiledMontage::BuildFromDefinition(const AnimationMontageDefinition& def,
                                              const Skeleton& rig,
                                              std::shared_ptr<const AnimationClip> clip,
                                              std::shared_ptr<CompiledMontage>& outMontage,
                                              std::string* outError) {
        std::vector<std::string> errors;
        if (!def.Validate(&errors)) {
            if (outError) *outError = errors.empty() ? "Invalid AnimationMontageDefinition" : errors.front();
            return false;
        }
        if (!clip) {
            if (outError) *outError = "CompiledMontage requires a non-null AnimationClip";
            return false;
        }
        const float dur = std::max(0.0f, clip->GetDuration());
        if (dur <= 1e-5f) {
            if (outError) *outError = "CompiledMontage clip duration must be > 0";
            return false;
        }

        auto montage = std::make_shared<CompiledMontage>();
        montage->Id = def.Id.empty() ? GenerateAnimationId() : def.Id;
        montage->Name = def.Name;
        montage->CompatibilitySignature = !def.CompatibilitySignature.empty()
            ? def.CompatibilitySignature
            : SkeletonDefinition::ComputeSignature(rig.GetBones());
        montage->SlotName = def.SlotName;
        montage->ClipRef = def.ClipRef;
        montage->Clip = clip;
        montage->Duration = dur;
        montage->BlendInSeconds = def.BlendInSeconds;
        montage->BlendOutSeconds = def.BlendOutSeconds;
        montage->BlendMode = def.BlendMode;
        montage->PlayRate = def.PlayRate;
        montage->Priority = def.Priority;
        montage->RootMotionDominance = def.RootMotionDominance;

        if (!def.Sections.empty()) {
            for (const auto& sec : def.Sections) {
                if (!sec.Validate(dur, &errors)) {
                    if (outError) *outError = errors.empty() ? "Invalid MontageSection against clip duration" : errors.front();
                    return false;
                }
            }
            montage->Sections = def.Sections;
        } else {
            MontageSectionDefinition defSec;
            defSec.Id = GenerateAnimationId();
            defSec.Name = "Default";
            defSec.StartTime = 0.0f;
            defSec.EndTime = dur;
            montage->Sections.push_back(std::move(defSec));
        }

        for (const auto& ns : def.NotifyStates) {
            if (!ns.Validate(dur, &errors)) {
                if (outError) *outError = errors.empty() ? "Invalid NotifyState against clip duration" : errors.front();
                return false;
            }
        }
        montage->NotifyStates = def.NotifyStates;

        if (!def.MotionWarpWindows.empty()) {
            for (const auto& mw : def.MotionWarpWindows) {
                if (!mw.Validate(dur, &errors)) {
                    if (outError) *outError = errors.empty() ? "Invalid MotionWarpWindow against clip duration" : errors.front();
                    return false;
                }
            }
            montage->MotionWarpWindows = def.MotionWarpWindows;
            // Ensure Clip exposes merged motion warp windows when used by Step 1B solver
            if (clip->GetMotionWarpWindows().empty()) {
                auto clipCopy = std::make_shared<AnimationClip>(*clip);
                clipCopy->SetMotionWarpWindows(def.MotionWarpWindows);
                montage->Clip = clipCopy;
            }
        } else {
            montage->MotionWarpWindows = clip->GetMotionWarpWindows();
        }

        montage->Clip->BuildBoneChannelMap(rig, montage->BoneToChannel);
        const auto& rm = montage->Clip->GetRootMotion();
        if (rm.Mode == RootMotionMode::RootBone) {
            montage->LocomotionBoneIndex = 0;
        } else if (rm.Mode == RootMotionMode::LocomotionBone && !rm.LocomotionBone.empty()) {
            montage->LocomotionBoneIndex = rig.FindBoneIndex(rm.LocomotionBone);
        }
        if (montage->LocomotionBoneIndex >= 0 &&
            static_cast<size_t>(montage->LocomotionBoneIndex) < rig.GetBoneCount()) {
            const Bone* b = rig.GetBone(montage->LocomotionBoneIndex);
            montage->LocomotionBindTransform.Translation = b->BindTranslation;
            montage->LocomotionBindTransform.Rotation = b->BindRotation;
            montage->LocomotionBindTransform.Scale = b->BindScale;
            if (montage->LocomotionBoneIndex > 0) {
                const size_t boneCount = rig.GetBoneCount();
                std::vector<int> chain;
                int cur = b->ParentID;
                while (cur >= 0 && static_cast<size_t>(cur) < boneCount && chain.size() < boneCount) {
                    chain.push_back(cur);
                    cur = rig.GetBones()[static_cast<size_t>(cur)].ParentID;
                }
                glm::mat4 parentGlobal(1.0f);
                for (auto it = chain.rbegin(); it != chain.rend(); ++it) {
                    const auto& anc = rig.GetBones()[static_cast<size_t>(*it)];
                    BoneTransform bt;
                    parentGlobal = parentGlobal * (anc.GetBindTransform(bt) ? bt.ToMatrix() : anc.LocalTransform);
                }
                montage->LocomotionParentBindGlobal = parentGlobal;
                const float det = glm::determinant(glm::mat3(parentGlobal));
                montage->LocomotionParentBindGlobalInv = (std::abs(det) > 1e-12f)
                    ? glm::inverse(parentGlobal)
                    : glm::mat4(1.0f);
                glm::vec3 c0(parentGlobal[0]), c1(parentGlobal[1]), c2(parentGlobal[2]);
                const float l0 = glm::length(c0), l1 = glm::length(c1), l2 = glm::length(c2);
                if (l0 > 1e-6f) c0 /= l0;
                if (l1 > 1e-6f) c1 /= l1;
                if (l2 > 1e-6f) c2 /= l2;
                montage->LocomotionParentBindRot = glm::normalize(glm::quat_cast(glm::mat3(c0, c1, c2)));
            }
        }

        outMontage = std::move(montage);
        return true;
    }

    bool CompiledMontage::SerializeToKTDC(const SHA256Digest& productKey,
                                          std::vector<uint8_t>& outBytes,
                                          std::string* outError) const {
        BinWriter w;
        w.Str(Id);
        w.Str(Name);
        w.Str(CompatibilitySignature);
        w.Str(SlotName);
        w.Str(ClipRef);
        w.F32(Duration);
        w.F32(BlendInSeconds);
        w.F32(BlendOutSeconds);
        w.U8(static_cast<uint8_t>(BlendMode));
        w.F32(PlayRate);
        w.I32(Priority);
        w.U8(RootMotionDominance ? 1u : 0u);

        w.U32(static_cast<uint32_t>(BoneToChannel.size()));
        for (int ch : BoneToChannel) w.I32(ch);
        w.I32(LocomotionBoneIndex);
        w.Vec3(LocomotionBindTransform.Translation);
        w.Quat(LocomotionBindTransform.Rotation);
        w.Vec3(LocomotionBindTransform.Scale);

        w.U32(static_cast<uint32_t>(Sections.size()));
        for (const auto& s : Sections) {
            w.Str(s.Id);
            w.Str(s.Name);
            w.F32(s.StartTime);
            w.F32(s.EndTime);
            w.Str(s.NextSectionName);
            w.U8(s.Loop ? 1u : 0u);
            w.U8(static_cast<uint8_t>(s.BlendMode));
            w.F32(s.BlendInSeconds);
        }

        w.U32(static_cast<uint32_t>(NotifyStates.size()));
        for (const auto& ns : NotifyStates) {
            w.Str(ns.Id);
            w.Str(ns.NotifyName);
            w.F32(ns.StartTime);
            w.F32(ns.EndTime);
            w.Str(ns.StringParam);
            w.F32(ns.FloatParam);
            w.I32(ns.IntParam);
            w.U8(ns.BranchingPoint ? 1u : 0u);
        }

        w.U32(static_cast<uint32_t>(MotionWarpWindows.size()));
        for (const auto& mw : MotionWarpWindows) {
            w.Str(mw.Id);
            w.Str(mw.WindowName);
            w.Str(mw.WarpTargetName);
            w.F32(mw.StartTime);
            w.F32(mw.EndTime);
            w.U8(mw.WarpTranslation ? 1u : 0u);
            w.U8(mw.WarpRotation ? 1u : 0u);
            w.U8(mw.WarpVertical ? 1u : 0u);
            w.F32(mw.MaxTranslationSpeed);
            w.F32(mw.MaxYawRateRadians);
            w.F32(mw.WarpWeight);
        }

        std::vector<uint8_t> embeddedClipBytes;
        if (Clip) {
            std::shared_ptr<const QuantizedAnimationClip> qBacking = Clip->GetQuantizedBacking();
            std::shared_ptr<QuantizedAnimationClip> localQ;
            if (!qBacking) {
                localQ = std::make_shared<QuantizedAnimationClip>();
                if (!QuantizedAnimationClip::CompressFromClip(*Clip, CompatibilitySignature, *localQ, nullptr, outError)) {
                    return false;
                }
                qBacking = localQ;
            }
            if (!qBacking->SerializeToKTDC(productKey, embeddedClipBytes, outError)) {
                return false;
            }
        }
        w.U32(static_cast<uint32_t>(embeddedClipBytes.size()));
        w.Raw(embeddedClipBytes.data(), embeddedClipBytes.size());

        SectionedBinaryWriter::SectionInput sec;
        std::memcpy(sec.FourCC, kAnimationMontageSectionFourCC, 4);
        sec.SchemaVersion = kAnimationMontageSchemaVersion;
        sec.Flags = KTDC_SECTION_MANDATORY;
        sec.Data = std::move(w.Bytes);
        return SectionedBinaryWriter::Serialize(
            kAnimationMontageKTDCDomain, productKey, { std::move(sec) }, outBytes, 0u, outError);
    }

    bool CompiledMontage::DeserializeFromKTDC(std::span<const uint8_t> bytes,
                                              std::shared_ptr<CompiledMontage>& outMontage,
                                              std::string* outError) {
        outMontage.reset();
        auto fail = [&](const char* msg) {
            if (outError) *outError = msg;
            return false;
        };

        SectionedBinaryReader reader;
        if (!reader.Parse(bytes, kAnimationMontageKTDCDomain, outError) ||
            !reader.ValidateMandatorySections(outError)) {
            return false;
        }
        std::span<const uint8_t> payload;
        if (reader.ReadSection(kAnimationMontageSectionFourCC, kAnimationMontageSchemaVersion, payload, outError) !=
            SectionedBinaryReader::SectionReadStatus::Ok) {
            return false;
        }

        BinReader r{ payload };
        auto m = std::make_shared<CompiledMontage>();
        m->Id = r.Str();
        m->Name = r.Str();
        m->CompatibilitySignature = r.Str();
        m->SlotName = r.Str();
        m->ClipRef = r.Str();
        m->Duration = r.F32();
        m->BlendInSeconds = r.F32();
        m->BlendOutSeconds = r.F32();
        m->BlendMode = static_cast<TransitionBlendMode>(r.U8());
        m->PlayRate = r.F32();
        m->Priority = r.I32();
        m->RootMotionDominance = (r.U8() != 0u);
        if (!r.Good) return fail("Corrupt MNTG header");

        const uint32_t b2cCount = r.U32();
        if (!r.Good || b2cCount > kMaxMontageItems) return fail("Invalid MNTG BoneToChannel count");
        m->BoneToChannel.resize(b2cCount);
        for (uint32_t i = 0; i < b2cCount; ++i) m->BoneToChannel[i] = r.I32();
        m->LocomotionBoneIndex = r.I32();
        m->LocomotionBindTransform.Translation = r.Vec3();
        m->LocomotionBindTransform.Rotation = r.Quat();
        m->LocomotionBindTransform.Scale = r.Vec3();

        const uint32_t secCount = r.U32();
        if (!r.Good || secCount > kMaxMontageItems) return fail("Invalid MNTG section count");
        m->Sections.resize(secCount);
        for (uint32_t i = 0; i < secCount; ++i) {
            auto& s = m->Sections[i];
            s.Id = r.Str();
            s.Name = r.Str();
            s.StartTime = r.F32();
            s.EndTime = r.F32();
            s.NextSectionName = r.Str();
            s.Loop = (r.U8() != 0u);
            s.BlendMode = static_cast<TransitionBlendMode>(r.U8());
            s.BlendInSeconds = r.F32();
            if (!r.Good) return fail("Corrupt MNTG section payload");
        }

        const uint32_t nsCount = r.U32();
        if (!r.Good || nsCount > 64u) return fail("Invalid MNTG NotifyState count");
        m->NotifyStates.resize(nsCount);
        for (uint32_t i = 0; i < nsCount; ++i) {
            auto& ns = m->NotifyStates[i];
            ns.Id = r.Str();
            ns.NotifyName = r.Str();
            ns.StartTime = r.F32();
            ns.EndTime = r.F32();
            ns.StringParam = r.Str();
            ns.FloatParam = r.F32();
            ns.IntParam = r.I32();
            ns.BranchingPoint = (r.U8() != 0u);
            if (!r.Good) return fail("Corrupt MNTG NotifyState payload");
        }

        const uint32_t mwCount = r.U32();
        if (!r.Good || mwCount > kMaxMontageItems) return fail("Invalid MNTG MotionWarpWindow count");
        m->MotionWarpWindows.resize(mwCount);
        for (uint32_t i = 0; i < mwCount; ++i) {
            auto& mw = m->MotionWarpWindows[i];
            mw.Id = r.Str();
            mw.WindowName = r.Str();
            mw.WarpTargetName = r.Str();
            mw.StartTime = r.F32();
            mw.EndTime = r.F32();
            mw.WarpTranslation = (r.U8() != 0u);
            mw.WarpRotation = (r.U8() != 0u);
            mw.WarpVertical = (r.U8() != 0u);
            mw.MaxTranslationSpeed = r.F32();
            mw.MaxYawRateRadians = r.F32();
            mw.WarpWeight = r.F32();
            if (!r.Good) return fail("Corrupt MNTG MotionWarpWindow payload");
        }

        const uint32_t clipBytesSize = r.U32();
        if (!r.Good || clipBytesSize > 128u * 1024u * 1024u) return fail("Invalid embedded QCLP size in MNTG");
        if (clipBytesSize > 0u) {
            std::vector<uint8_t> clipBytes;
            r.ReadBytes(clipBytes, clipBytesSize);
            if (!r.Good) return fail("Truncated embedded QCLP bytes in MNTG");
            std::shared_ptr<QuantizedAnimationClip> qClip;
            if (!QuantizedAnimationClip::DeserializeFromKTDC(clipBytes, qClip, outError) || !qClip) {
                return false;
            }
            auto restoredClip = std::make_shared<AnimationClip>(qClip->GetName(), qClip->GetDuration(), qClip->GetTicksPerSecond());
            restoredClip->AttachQuantizedBacking(qClip);
            if (!m->MotionWarpWindows.empty() && restoredClip->GetMotionWarpWindows().empty()) {
                restoredClip->SetMotionWarpWindows(m->MotionWarpWindows);
            }
            m->Clip = restoredClip;
        }

        outMontage = std::move(m);
        return true;
    }

    // --- AnimationAssetCodec Montage Serialization ---

    bool AnimationAssetCodec::EncodeAnimationMontage(const AnimationMontageDefinition& def, AssetDocument& outDoc) {
        if (!def.Validate()) return false;
        outDoc.Kind = AssetKind::AnimationMontage;
        auto root = std::make_shared<AssetBlock>();
        root->Type = "AnimationMontage";
        root->SetUInt("version", def.SchemaVersion);
        root->SetString("id", def.Id);
        root->SetString("name", def.Name);
        if (!def.SkeletonRef.empty()) root->SetString("skeletonRef", def.SkeletonRef);
        if (!def.CompatibilitySignature.empty()) root->SetString("compatibilitySignature", def.CompatibilitySignature);
        root->SetString("clipRef", def.ClipRef);
        root->SetString("slotName", def.SlotName);
        root->SetFloat("blendInSeconds", def.BlendInSeconds);
        root->SetFloat("blendOutSeconds", def.BlendOutSeconds);
        root->SetString("blendMode", def.BlendMode == TransitionBlendMode::Inertialize ? "Inertialize" : "Crossfade");
        root->SetFloat("playRate", def.PlayRate);
        root->SetInt("priority", def.Priority);
        root->SetBool("rootMotionDominance", def.RootMotionDominance);

        for (const auto& s : def.Sections) {
            auto blk = std::make_shared<AssetBlock>();
            blk->Type = "Section";
            blk->SetString("id", s.Id);
            blk->SetString("name", s.Name);
            blk->SetFloat("startTime", s.StartTime);
            blk->SetFloat("endTime", s.EndTime);
            if (!s.NextSectionName.empty()) blk->SetString("nextSection", s.NextSectionName);
            blk->SetBool("loop", s.Loop);
            blk->SetString("blendMode", s.BlendMode == TransitionBlendMode::Inertialize ? "Inertialize" : "Crossfade");
            blk->SetFloat("blendInSeconds", s.BlendInSeconds);
            root->Children.push_back(std::move(blk));
        }

        for (const auto& ns : def.NotifyStates) {
            auto blk = std::make_shared<AssetBlock>();
            blk->Type = "NotifyState";
            blk->SetString("id", ns.Id);
            blk->SetString("notifyName", ns.NotifyName);
            blk->SetFloat("startTime", ns.StartTime);
            blk->SetFloat("endTime", ns.EndTime);
            if (!ns.StringParam.empty()) blk->SetString("stringParam", ns.StringParam);
            blk->SetFloat("floatParam", ns.FloatParam);
            blk->SetInt("intParam", ns.IntParam);
            blk->SetBool("branchingPoint", ns.BranchingPoint);
            root->Children.push_back(std::move(blk));
        }

        for (const auto& mw : def.MotionWarpWindows) {
            auto blk = std::make_shared<AssetBlock>();
            blk->Type = "MotionWarpWindow";
            blk->SetString("id", mw.Id);
            blk->SetString("windowName", mw.WindowName);
            blk->SetString("warpTargetName", mw.WarpTargetName);
            blk->SetFloat("startTime", mw.StartTime);
            blk->SetFloat("endTime", mw.EndTime);
            blk->SetBool("warpTranslation", mw.WarpTranslation);
            blk->SetBool("warpRotation", mw.WarpRotation);
            blk->SetBool("warpVertical", mw.WarpVertical);
            blk->SetFloat("maxTranslationSpeed", mw.MaxTranslationSpeed);
            blk->SetFloat("maxYawRateRadians", mw.MaxYawRateRadians);
            blk->SetFloat("warpWeight", mw.WarpWeight);
            root->Children.push_back(std::move(blk));
        }

        outDoc.Root = root;
        return true;
    }

    bool AnimationAssetCodec::DecodeAnimationMontage(const AssetDocument& doc,
                                                     AnimationMontageDefinition& outDef,
                                                     std::string* outError) {
        if (!doc.Root || doc.Root->Type != "AnimationMontage") {
            if (outError) *outError = "Document root is not of type AnimationMontage";
            return false;
        }
        AnimationMontageDefinition cand;
        cand.SchemaVersion = doc.Root->GetUInt("version", 1u);
        cand.Id = doc.Root->GetString("id");
        cand.Name = doc.Root->GetString("name", "Montage");
        cand.SkeletonRef = doc.Root->GetString("skeletonRef");
        cand.CompatibilitySignature = doc.Root->GetString("compatibilitySignature");
        cand.ClipRef = doc.Root->GetString("clipRef");
        cand.SlotName = doc.Root->GetString("slotName", "DefaultSlot");
        cand.BlendInSeconds = doc.Root->GetFloat("blendInSeconds", 0.12f);
        cand.BlendOutSeconds = doc.Root->GetFloat("blendOutSeconds", 0.15f);
        cand.BlendMode = (doc.Root->GetString("blendMode", "Inertialize") == "Crossfade")
            ? TransitionBlendMode::Crossfade
            : TransitionBlendMode::Inertialize;
        cand.PlayRate = doc.Root->GetFloat("playRate", 1.0f);
        cand.Priority = doc.Root->GetInt("priority", 0);
        cand.RootMotionDominance = doc.Root->GetBool("rootMotionDominance", true);

        for (const auto& child : doc.Root->Children) {
            if (child->Type == "Section") {
                MontageSectionDefinition s;
                s.Id = child->GetString("id");
                s.Name = child->GetString("name");
                s.StartTime = child->GetFloat("startTime", 0.0f);
                s.EndTime = child->GetFloat("endTime", 0.0f);
                s.NextSectionName = child->GetString("nextSection");
                s.Loop = child->GetBool("loop", false);
                s.BlendMode = (child->GetString("blendMode", "Inertialize") == "Crossfade")
                    ? TransitionBlendMode::Crossfade
                    : TransitionBlendMode::Inertialize;
                s.BlendInSeconds = child->GetFloat("blendInSeconds", 0.08f);
                cand.Sections.push_back(std::move(s));
            } else if (child->Type == "NotifyState") {
                AnimationNotifyStateDefinition ns;
                ns.Id = child->GetString("id");
                ns.NotifyName = child->GetString("notifyName");
                ns.StartTime = child->GetFloat("startTime", 0.0f);
                ns.EndTime = child->GetFloat("endTime", 0.0f);
                ns.StringParam = child->GetString("stringParam");
                ns.FloatParam = child->GetFloat("floatParam", 0.0f);
                ns.IntParam = child->GetInt("intParam", 0);
                ns.BranchingPoint = child->GetBool("branchingPoint", false);
                cand.NotifyStates.push_back(std::move(ns));
            } else if (child->Type == "MotionWarpWindow") {
                MotionWarpWindowDefinition mw;
                mw.Id = child->GetString("id");
                mw.WindowName = child->GetString("windowName");
                mw.WarpTargetName = child->GetString("warpTargetName");
                mw.StartTime = child->GetFloat("startTime", 0.0f);
                mw.EndTime = child->GetFloat("endTime", 0.0f);
                mw.WarpTranslation = child->GetBool("warpTranslation", true);
                mw.WarpRotation = child->GetBool("warpRotation", true);
                mw.WarpVertical = child->GetBool("warpVertical", false);
                mw.MaxTranslationSpeed = child->GetFloat("maxTranslationSpeed", 0.0f);
                mw.MaxYawRateRadians = child->GetFloat("maxYawRateRadians", 0.0f);
                mw.WarpWeight = child->GetFloat("warpWeight", 1.0f);
                cand.MotionWarpWindows.push_back(std::move(mw));
            }
        }

        std::vector<std::string> errors;
        if (!cand.Validate(&errors)) {
            if (outError) *outError = errors.empty() ? "Invalid AnimationMontage asset" : errors.front();
            return false;
        }
        outDef = std::move(cand);
        return true;
    }

    bool AnimationAssetCodec::SaveAnimationMontage(const std::string& filepath,
                                                   const AnimationMontageDefinition& def,
                                                   std::string* outError) {
        AssetDocument doc;
        if (!EncodeAnimationMontage(def, doc)) {
            if (outError) *outError = "Failed to encode AnimationMontage";
            return false;
        }
        const std::string text = AssetDSL::SerializeDocument(doc);
        return FileSystem::WriteIdentifiedTextFile(PathFromUtf8(filepath), text, outError);
    }

    bool AnimationAssetCodec::LoadAnimationMontage(const std::string& filepath,
                                                   AnimationMontageDefinition& outDef,
                                                   std::string* outError) {
        const std::string content = FileSystem::ReadTextFile(PathFromUtf8(filepath));
        if (content.empty() && !FileSystem::Exists(PathFromUtf8(filepath))) {
            if (outError) *outError = "AnimationMontage file not found: " + filepath;
            return false;
        }
        AssetDocument doc;
        if (!AssetDSL::ParseSource(content, doc, outError)) {
            return false;
        }
        return DecodeAnimationMontage(doc, outDef, outError);
    }

    std::vector<AnimationDependencyEdge> AnimationAssetCodec::EnumerateAnimationDependencies(const AnimationMontageDefinition& def) {
        std::vector<AnimationDependencyEdge> edges;
        auto isExt = [](const std::string& r) {
            return !r.empty() && !r.starts_with("inline:") && !r.starts_with("procedural://");
        };
        if (isExt(def.SkeletonRef)) {
            edges.push_back({ "skeletonRef", def.SkeletonRef, AnimationDependencyKind::Skeleton, true });
        }
        if (isExt(def.ClipRef)) {
            edges.push_back({ "clipRef", def.ClipRef, AnimationDependencyKind::AnimationClip, true });
        }
        return edges;
    }

} // namespace Kite
