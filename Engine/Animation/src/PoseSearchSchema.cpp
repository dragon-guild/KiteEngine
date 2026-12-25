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

#include <Kite/PoseSearchSchema.hpp>
#include <Kite/SectionedBinaryContainer.hpp>
#include <cmath>
#include <cstring>
#include <vector>

namespace Kite {
namespace {

    struct SchemaBinWriter {
        std::vector<uint8_t> Bytes;
        void U32(uint32_t v) {
            const size_t off = Bytes.size();
            Bytes.resize(off + 4u);
            std::memcpy(Bytes.data() + off, &v, 4u);
        }
        void F32(float v) {
            const size_t off = Bytes.size();
            Bytes.resize(off + 4u);
            std::memcpy(Bytes.data() + off, &v, 4u);
        }
        void Str(const std::string& s) {
            U32(static_cast<uint32_t>(s.size()));
            if (!s.empty()) {
                const size_t off = Bytes.size();
                Bytes.resize(off + s.size());
                std::memcpy(Bytes.data() + off, s.data(), s.size());
            }
        }
    };

    struct SchemaBinReader {
        std::span<const uint8_t> Data;
        size_t Pos = 0;
        bool Good = true;

        uint32_t U32() {
            if (!Good || Pos + 4u > Data.size()) { Good = false; return 0u; }
            uint32_t v = 0u;
            std::memcpy(&v, Data.data() + Pos, 4u);
            Pos += 4u;
            return v;
        }
        float F32() {
            if (!Good || Pos + 4u > Data.size()) { Good = false; return 0.0f; }
            float v = 0.0f;
            std::memcpy(&v, Data.data() + Pos, 4u);
            Pos += 4u;
            return v;
        }
        std::string Str() {
            const uint32_t len = U32();
            if (!Good || len > 1024u * 1024u || Pos + len > Data.size()) { Good = false; return {}; }
            std::string s(reinterpret_cast<const char*>(Data.data() + Pos), len);
            Pos += len;
            return s;
        }
    };

} // namespace

    uint32_t PoseSearchChannelDef::GetDimCount() const noexcept {
        switch (Kind) {
            case PoseSearchChannelKind::TrajectoryPosition:
            case PoseSearchChannelKind::TrajectoryFacing:
            case PoseSearchChannelKind::TrajectoryVelocity:
            case PoseSearchChannelKind::BoneHeading:
            case PoseSearchChannelKind::RelativeActorHeading:
                return 2u;
            case PoseSearchChannelKind::BonePosition:
            case PoseSearchChannelKind::BoneVelocity:
            case PoseSearchChannelKind::RelativeActorPosition:
                return 3u;
            case PoseSearchChannelKind::Phase:
                return 1u;
            default:
                return 0u;
        }
    }

    float PoseSearchChannelDef::GetEffectiveMinStdDev() const noexcept {
        if (std::isfinite(MinStdDev) && MinStdDev > 0.0f) {
            return MinStdDev;
        }
        switch (Kind) {
            case PoseSearchChannelKind::TrajectoryPosition: return 0.25f;
            case PoseSearchChannelKind::TrajectoryFacing:   return 0.35f;
            case PoseSearchChannelKind::TrajectoryVelocity: return 0.50f;
            case PoseSearchChannelKind::BonePosition:       return 0.08f;
            case PoseSearchChannelKind::BoneVelocity:       return 0.50f;
            case PoseSearchChannelKind::BoneHeading:           return 0.35f;
            case PoseSearchChannelKind::Phase:                 return 0.25f;
            case PoseSearchChannelKind::RelativeActorPosition: return 0.25f;
            case PoseSearchChannelKind::RelativeActorHeading:  return 0.35f;
            default:                                           return 0.25f;
        }
    }

    bool PoseSearchChannelDef::IsTrajectoryChannel() const noexcept {
        return Kind == PoseSearchChannelKind::TrajectoryPosition ||
               Kind == PoseSearchChannelKind::TrajectoryFacing ||
               Kind == PoseSearchChannelKind::TrajectoryVelocity;
    }

    bool PoseSearchChannelDef::IsInteractionChannel() const noexcept {
        return Kind == PoseSearchChannelKind::RelativeActorPosition ||
               Kind == PoseSearchChannelKind::RelativeActorHeading ||
               InteractionRole != PoseSearchInteractionRole::None;
    }

    uint32_t PoseSearchSchemaDefinition::ComputeTotalFeatureDim() const noexcept {
        uint32_t total = 0u;
        for (const auto& ch : Channels) {
            total += ch.GetDimCount();
        }
        return total;
    }

    uint32_t PoseSearchSchemaDefinition::ComputeTrajectoryFeatureDim() const noexcept {
        uint32_t total = 0u;
        for (const auto& ch : Channels) {
            if (ch.IsTrajectoryChannel()) {
                total += ch.GetDimCount();
            }
        }
        return total;
    }

    bool PoseSearchSchemaDefinition::Validate(std::vector<std::string>* outErrors) const {
        bool valid = true;
        auto err = [&](const std::string& msg) {
            valid = false;
            if (outErrors) outErrors->push_back("PoseSearchSchema '" + Name + "': " + msg);
        };

        if (SchemaVersion != 1u) err("Unsupported SchemaVersion");
        if (Id.empty()) err("Id cannot be empty");
        if (Name.empty()) err("Name cannot be empty");
        if (Channels.empty()) {
            err("Channels cannot be empty");
            return false;
        }

        uint32_t posTrajCount = 0u;
        uint32_t facTrajCount = 0u;
        uint32_t velTrajCount = 0u;
        uint32_t totalDim = 0u;
        std::vector<float> posOffsets;
        std::vector<float> facOffsets;
        std::vector<float> velOffsets;

        for (size_t i = 0; i < Channels.size(); ++i) {
            const auto& ch = Channels[i];
            const std::string prefix = "Channels[" + std::to_string(i) + "]: ";
            if (!std::isfinite(ch.Weight) || ch.Weight < 0.0f) {
                err(prefix + "Weight must be finite >= 0");
            }
            if (!std::isfinite(ch.MinStdDev) || ch.MinStdDev < 0.0f) {
                err(prefix + "MinStdDev must be finite >= 0");
            }
            const uint32_t d = ch.GetDimCount();
            if (d == 0u) {
                err(prefix + "Invalid channel kind");
                continue;
            }
            totalDim += d;

            if (ch.Kind == PoseSearchChannelKind::TrajectoryPosition ||
                ch.Kind == PoseSearchChannelKind::TrajectoryFacing ||
                ch.Kind == PoseSearchChannelKind::TrajectoryVelocity) {
                if (!std::isfinite(ch.TimeOffset) || std::abs(ch.TimeOffset) > 5.0f) {
                    err(prefix + "TimeOffset must be finite and within [-5, 5] seconds");
                }
                auto& seen = (ch.Kind == PoseSearchChannelKind::TrajectoryPosition) ? posOffsets :
                             (ch.Kind == PoseSearchChannelKind::TrajectoryFacing) ? facOffsets : velOffsets;
                for (float prev : seen) {
                    if (std::abs(prev - ch.TimeOffset) < 1e-4f) {
                        err(prefix + "Duplicate trajectory TimeOffset " + std::to_string(ch.TimeOffset));
                        break;
                    }
                }
                seen.push_back(ch.TimeOffset);
                if (ch.Kind == PoseSearchChannelKind::TrajectoryPosition) ++posTrajCount;
                else if (ch.Kind == PoseSearchChannelKind::TrajectoryFacing) ++facTrajCount;
                else ++velTrajCount;
            } else if (ch.Kind == PoseSearchChannelKind::BonePosition ||
                       ch.Kind == PoseSearchChannelKind::BoneVelocity ||
                       ch.Kind == PoseSearchChannelKind::BoneHeading) {
                if (ch.BoneName.empty()) {
                    err(prefix + "Bone channel requires non-empty BoneName");
                }
            }
        }

        if (posTrajCount > kMaxPoseSearchTrajectorySamples) {
            err("Too many TrajectoryPosition samples (max " + std::to_string(kMaxPoseSearchTrajectorySamples) + ")");
        }
        if (facTrajCount > kMaxPoseSearchTrajectorySamples) {
            err("Too many TrajectoryFacing samples (max " + std::to_string(kMaxPoseSearchTrajectorySamples) + ")");
        }
        if (velTrajCount > kMaxPoseSearchTrajectorySamples) {
            err("Too many TrajectoryVelocity samples (max " + std::to_string(kMaxPoseSearchTrajectorySamples) + ")");
        }
        if (totalDim == 0u || totalDim > kMaxPoseSearchFeatureDim) {
            err("Total feature dimension must be in [1, " + std::to_string(kMaxPoseSearchFeatureDim) + "]");
        }
        return valid;
    }

    PoseSearchSchemaDefinition PoseSearchSchemaDefinition::CreateLegacyM38Schema(
        const std::string& pelvisBone,
        const std::string& leftFootBone,
        const std::string& rightFootBone,
        float trajWeight,
        float poseWeight,
        float velWeight) {
        PoseSearchSchemaDefinition s;
        s.SchemaVersion = 1u;
        s.Id = "pssc-legacy-m38";
        s.Name = "LegacyM38Schema";
        s.NormalizationMode = PoseSearchNormalizationMode::BoundedZScore;

        const float horizons[3] = { 0.3f, 0.6f, 1.0f };
        for (float h : horizons) {
            s.Channels.push_back({ PoseSearchChannelKind::TrajectoryPosition, h, {}, trajWeight, 0.25f });
        }
        for (float h : horizons) {
            s.Channels.push_back({ PoseSearchChannelKind::TrajectoryFacing, h, {}, trajWeight, 0.35f });
        }
        s.Channels.push_back({ PoseSearchChannelKind::BonePosition, 0.0f, leftFootBone.empty() ? "LeftFoot" : leftFootBone, poseWeight, 0.08f });
        s.Channels.push_back({ PoseSearchChannelKind::BonePosition, 0.0f, rightFootBone.empty() ? "RightFoot" : rightFootBone, poseWeight, 0.08f });
        s.Channels.push_back({ PoseSearchChannelKind::BoneVelocity, 0.0f, leftFootBone.empty() ? "LeftFoot" : leftFootBone, velWeight, 0.50f });
        s.Channels.push_back({ PoseSearchChannelKind::BoneVelocity, 0.0f, rightFootBone.empty() ? "RightFoot" : rightFootBone, velWeight, 0.50f });
        s.Channels.push_back({ PoseSearchChannelKind::BoneVelocity, 0.0f, pelvisBone.empty() ? "Hips" : pelvisBone, velWeight, 0.50f });
        return s;
    }

    PoseSearchSchemaDefinition PoseSearchSchemaDefinition::CreateDefaultPastFutureSchema(
        const std::string& pelvisBone,
        const std::string& leftFootBone,
        const std::string& rightFootBone) {
        PoseSearchSchemaDefinition s;
        s.SchemaVersion = 1u;
        s.Id = "pssc-default-past-future";
        s.Name = "DefaultPastFutureSchema";
        s.NormalizationMode = PoseSearchNormalizationMode::BoundedZScore;

        const float offsets[5] = { -0.4f, -0.2f, 0.2f, 0.4f, 0.8f };
        for (float t : offsets) {
            const float w = (t < 0.0f) ? 1.4f : 2.0f;
            s.Channels.push_back({ PoseSearchChannelKind::TrajectoryPosition, t, {}, w, 0.25f });
        }
        for (float t : offsets) {
            const float w = (t < 0.0f) ? 1.0f : 1.5f;
            s.Channels.push_back({ PoseSearchChannelKind::TrajectoryFacing, t, {}, w, 0.35f });
        }
        s.Channels.push_back({ PoseSearchChannelKind::BonePosition, 0.0f, leftFootBone.empty() ? "foot_l" : leftFootBone, 1.0f, 0.08f });
        s.Channels.push_back({ PoseSearchChannelKind::BonePosition, 0.0f, rightFootBone.empty() ? "foot_r" : rightFootBone, 1.0f, 0.08f });
        s.Channels.push_back({ PoseSearchChannelKind::BoneVelocity, 0.0f, leftFootBone.empty() ? "foot_l" : leftFootBone, 0.8f, 0.50f });
        s.Channels.push_back({ PoseSearchChannelKind::BoneVelocity, 0.0f, rightFootBone.empty() ? "foot_r" : rightFootBone, 0.8f, 0.50f });
        s.Channels.push_back({ PoseSearchChannelKind::BoneVelocity, 0.0f, pelvisBone.empty() ? "pelvis" : pelvisBone, 0.8f, 0.50f });
        return s;
    }

    bool PoseSearchSchemaDefinition::SerializeToKTDC(const SHA256Digest& productKey,
                                                     std::vector<uint8_t>& outBytes,
                                                     std::string* outError) const {
        if (outError) outError->clear();
        std::vector<std::string> valErrs;
        if (!Validate(&valErrs)) {
            if (outError) *outError = valErrs.empty() ? "Invalid PoseSearchSchemaDefinition" : valErrs.front();
            return false;
        }

        SchemaBinWriter w;
        w.U32(SchemaVersion);
        w.Str(Id);
        w.Str(Name);
        w.Str(SkeletonRef);
        w.Str(CompatibilitySignature);
        w.U32(static_cast<uint32_t>(NormalizationMode));
        w.U32(static_cast<uint32_t>(Channels.size()));
        for (const auto& ch : Channels) {
            w.U32(static_cast<uint32_t>(ch.Kind));
            w.F32(ch.TimeOffset);
            w.Str(ch.BoneName);
            w.F32(ch.Weight);
            w.F32(ch.MinStdDev);
        }

        std::vector<SectionedBinaryWriter::SectionInput> sections(1);
        std::memcpy(sections[0].FourCC, kPoseSearchSchemaSectionFourCC, 4u);
        sections[0].SchemaVersion = kPoseSearchSchemaBinaryVersion;
        sections[0].Flags = KTDC_SECTION_MANDATORY;
        sections[0].Data = std::move(w.Bytes);
        bool hasInteractionRole = false;
        for (const auto& ch : Channels) {
            if (ch.InteractionRole != PoseSearchInteractionRole::None) { hasInteractionRole = true; break; }
        }
        if (hasInteractionRole) {
            SchemaBinWriter rw;
            rw.U32(static_cast<uint32_t>(Channels.size()));
            for (const auto& ch : Channels) rw.U32(static_cast<uint32_t>(ch.InteractionRole));
            sections.emplace_back();
            constexpr char kRoleFourCC[4] = { 'I', 'R', 'O', 'L' };
            std::memcpy(sections.back().FourCC, kRoleFourCC, 4u);
            sections.back().SchemaVersion = 1u;
            sections.back().Flags = 0u;
            sections.back().Data = std::move(rw.Bytes);
        }
        return SectionedBinaryWriter::Serialize(kPoseSearchSchemaKTDCDomain, productKey, sections, outBytes, 0u, outError);
    }

    bool PoseSearchSchemaDefinition::DeserializeFromKTDC(std::span<const uint8_t> bytes,
                                                         PoseSearchSchemaDefinition& outDef,
                                                         std::string* outError) {
        if (outError) outError->clear();
        auto fail = [&](const std::string& msg) {
            if (outError) *outError = msg;
            return false;
        };

        SectionedBinaryReader reader;
        if (!reader.Parse(bytes, kPoseSearchSchemaKTDCDomain, outError)) {
            return false;
        }
        std::span<const uint8_t> payload;
        if (reader.ReadSection(kPoseSearchSchemaSectionFourCC, kPoseSearchSchemaBinaryVersion, payload, outError) !=
            SectionedBinaryReader::SectionReadStatus::Ok || payload.empty()) {
            if (outError && outError->empty()) {
                *outError = "Missing or invalid SCHM section in PSSC KTDC payload";
            }
            return false;
        }

        SchemaBinReader r{ payload };
        PoseSearchSchemaDefinition cand;
        cand.SchemaVersion = r.U32();
        cand.Id = r.Str();
        cand.Name = r.Str();
        cand.SkeletonRef = r.Str();
        cand.CompatibilitySignature = r.Str();
        const uint32_t normMode = r.U32();
        if (normMode > 1u) return fail("Invalid PoseSearchNormalizationMode");
        cand.NormalizationMode = static_cast<PoseSearchNormalizationMode>(normMode);
        const uint32_t chCount = r.U32();
        if (!r.Good || chCount == 0u || chCount > 64u) return fail("Invalid PoseSearchSchema channel count");
        cand.Channels.resize(chCount);
        for (uint32_t i = 0; i < chCount; ++i) {
            const uint32_t k = r.U32();
            if (k > static_cast<uint32_t>(PoseSearchChannelKind::TrajectoryVelocity)) return fail("Invalid PoseSearchChannelKind");
            cand.Channels[i].Kind = static_cast<PoseSearchChannelKind>(k);
            cand.Channels[i].TimeOffset = r.F32();
            cand.Channels[i].BoneName = r.Str();
            cand.Channels[i].Weight = r.F32();
            cand.Channels[i].MinStdDev = r.F32();
        }
        if (!r.Good) return fail("Truncated SCHM section");
        std::span<const uint8_t> rolePayload;
        constexpr char kRoleFourCC[4] = { 'I', 'R', 'O', 'L' };
        if (reader.ReadSection(kRoleFourCC, 1u, rolePayload, nullptr) ==
                SectionedBinaryReader::SectionReadStatus::Ok && !rolePayload.empty()) {
            SchemaBinReader rr{ rolePayload };
            const uint32_t rc = rr.U32();
            if (rr.Good && rc == chCount) {
                for (uint32_t i = 0; i < chCount; ++i) {
                    const uint32_t rv = rr.U32();
                    if (rv <= static_cast<uint32_t>(PoseSearchInteractionRole::Responder)) {
                        cand.Channels[i].InteractionRole = static_cast<PoseSearchInteractionRole>(rv);
                    }
                }
            }
        }
        std::vector<std::string> errs;
        if (!cand.Validate(&errs)) {
            return fail(errs.empty() ? "Invalid PoseSearchSchemaDefinition" : errs.front());
        }
        outDef = std::move(cand);
        return true;
    }

    const char* PoseSearchNormalizationModeToString(PoseSearchNormalizationMode mode) noexcept {
        switch (mode) {
            case PoseSearchNormalizationMode::PhysicalUnits: return "PhysicalUnits";
            case PoseSearchNormalizationMode::BoundedZScore:
            default:                                           return "BoundedZScore";
        }
    }

    PoseSearchNormalizationMode PoseSearchNormalizationModeFromString(std::string_view s) noexcept {
        if (s == "PhysicalUnits") return PoseSearchNormalizationMode::PhysicalUnits;
        return PoseSearchNormalizationMode::BoundedZScore;
    }

    const char* PoseSearchChannelKindToString(PoseSearchChannelKind kind) noexcept {
        switch (kind) {
            case PoseSearchChannelKind::TrajectoryPosition: return "TrajectoryPosition";
            case PoseSearchChannelKind::TrajectoryFacing:   return "TrajectoryFacing";
            case PoseSearchChannelKind::TrajectoryVelocity: return "TrajectoryVelocity";
            case PoseSearchChannelKind::BonePosition:       return "BonePosition";
            case PoseSearchChannelKind::BoneVelocity:       return "BoneVelocity";
            case PoseSearchChannelKind::BoneHeading:           return "BoneHeading";
            case PoseSearchChannelKind::Phase:                 return "Phase";
            case PoseSearchChannelKind::RelativeActorPosition: return "RelativeActorPosition";
            case PoseSearchChannelKind::RelativeActorHeading:  return "RelativeActorHeading";
            default:                                           return "TrajectoryPosition";
        }
    }

    bool PoseSearchChannelKindFromString(std::string_view s, PoseSearchChannelKind& outKind) noexcept {
        if (s == "TrajectoryPosition")    { outKind = PoseSearchChannelKind::TrajectoryPosition;    return true; }
        if (s == "TrajectoryFacing")      { outKind = PoseSearchChannelKind::TrajectoryFacing;      return true; }
        if (s == "TrajectoryVelocity")    { outKind = PoseSearchChannelKind::TrajectoryVelocity;    return true; }
        if (s == "BonePosition")          { outKind = PoseSearchChannelKind::BonePosition;          return true; }
        if (s == "BoneVelocity")          { outKind = PoseSearchChannelKind::BoneVelocity;          return true; }
        if (s == "BoneHeading")           { outKind = PoseSearchChannelKind::BoneHeading;           return true; }
        if (s == "Phase")                 { outKind = PoseSearchChannelKind::Phase;                 return true; }
        if (s == "RelativeActorPosition") { outKind = PoseSearchChannelKind::RelativeActorPosition; return true; }
        if (s == "RelativeActorHeading")  { outKind = PoseSearchChannelKind::RelativeActorHeading;  return true; }
        return false;
    }

    const char* PoseSearchInteractionRoleToString(PoseSearchInteractionRole role) noexcept {
        switch (role) {
            case PoseSearchInteractionRole::Initiator: return "Initiator";
            case PoseSearchInteractionRole::Responder: return "Responder";
            case PoseSearchInteractionRole::None:
            default:                                   return "None";
        }
    }

    PoseSearchInteractionRole PoseSearchInteractionRoleFromString(std::string_view s) noexcept {
        if (s == "Initiator") return PoseSearchInteractionRole::Initiator;
        if (s == "Responder") return PoseSearchInteractionRole::Responder;
        return PoseSearchInteractionRole::None;
    }

} // namespace Kite
