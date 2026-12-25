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

#include <Kite/SectionedBinaryContainer.hpp>
#include <Kite/VehicleCooker.hpp>

#include <cmath>
#include <cstring>
#include <span>
#include <unordered_set>

namespace Kite {
    namespace {

        void AddUniqueNonEmpty(std::vector<std::string>& out,
                               std::unordered_set<std::string>& seen,
                               const std::string& val) {
            if (!val.empty() && seen.insert(val).second) {
                out.push_back(val);
            }
        }

    } // namespace

    SHA256Digest VehicleCooker::ComputeVehicleBlueprintProductKey(std::string_view normalizedText,
                                                                  const SHA256Digest& profileHash) {
        SHA256Hasher hasher;
        hasher.Update("KiteVehicleCooker-VBLP-v1", 25u);
        hasher.Update(profileHash.Bytes.data(), profileHash.Bytes.size());
        hasher.Update(normalizedText.data(), normalizedText.size());
        return hasher.Finalize();
    }

    bool VehicleCooker::CookVehicleBlueprintTextToBinary(std::string_view text,
                                                         const SHA256Digest& productKey,
                                                         std::vector<uint8_t>& outBytes,
                                                         std::string& outError) {
        outBytes.clear();
        VehicleBlueprintData bp{};
        if (!VehicleBlueprintCodec::ParseText(text, bp, &outError)) {
            return false;
        }
        if (!VehicleBlueprintCodec::Validate(bp, &outError)) {
            return false;
        }
        std::vector<uint8_t> rawBytes;
        if (!VehicleBlueprintCodec::EncodeBinary(bp, rawBytes, &outError)) {
            return false;
        }
        SectionedBinaryReader reader;
        if (!reader.Parse(std::span<const uint8_t>(rawBytes.data(), rawBytes.size()), "VBLP", &outError)) {
            return false;
        }
        const char* fourccs[5] = { "PART", "SOCK", "SHFT", "WIRE", "PIPE" };
        std::vector<SectionedBinaryWriter::SectionInput> sections;
        sections.reserve(5u);
        for (const char* tag : fourccs) {
            std::span<const uint8_t> secData;
            if (reader.ReadSection(tag, VehicleBlueprintCodec::kBinaryVersion, secData, &outError) ==
                SectionedBinaryReader::SectionReadStatus::Ok) {
                SectionedBinaryWriter::SectionInput s{};
                std::memcpy(s.FourCC, tag, 4u);
                s.SchemaVersion = VehicleBlueprintCodec::kBinaryVersion;
                s.Flags = KTDC_SECTION_MANDATORY;
                s.Data.assign(secData.begin(), secData.end());
                sections.push_back(std::move(s));
            }
        }
        return SectionedBinaryWriter::Serialize("VBLP", productKey, sections, outBytes, 0u, &outError);
    }

    std::vector<std::string> VehicleCooker::CollectReferencedAssetPaths(const VehicleBlueprintData& bp) {
        std::vector<std::string> result;
        std::unordered_set<std::string> seen;
        for (const auto& p : bp.Parts) {
            AddUniqueNonEmpty(result, seen, p.PrefabPath);
        }
        AddUniqueNonEmpty(result, seen, bp.SoundCuePath);
        AddUniqueNonEmpty(result, seen, bp.VfxPresetPath);
        return result;
    }

    VehicleInspectSummary VehicleCooker::BuildVehicleInspectSummary(const VehicleBlueprintData& bp) {
        VehicleInspectSummary sum{};
        sum.PartCount = static_cast<uint32_t>(bp.Parts.size());
        sum.SocketLinkCount = static_cast<uint32_t>(bp.SocketLinks.size());
        sum.ShaftLinkCount = static_cast<uint32_t>(bp.ShaftLinks.size());
        sum.WireLinkCount = static_cast<uint32_t>(bp.WireLinks.size());
        sum.PipeLinkCount = static_cast<uint32_t>(bp.PipeLinks.size());

        glm::dvec3 weightedPos{ 0.0 };
        double totalMass = 0.0;
        for (const auto& p : bp.Parts) {
            if (std::isfinite(p.MassKg) && p.MassKg > 0.0f) {
                totalMass += p.MassKg;
                weightedPos += glm::dvec3(p.LocalPosition) * static_cast<double>(p.MassKg);
            }
        }
        sum.TotalMassKg = static_cast<float>(totalMass);
        if (totalMass > 1e-6) {
            sum.CenterOfMass = glm::vec3(weightedPos / totalMass);
        }
        // Standard theoretical gear speeds @ 6500 RPM, final 3.9, R=0.35 m for quick inspection.
        const float defaultRatios[5] = { 3.5f, 2.2f, 1.5f, 1.1f, 0.85f };
        for (float r : defaultRatios) {
            const float wheelRadPerSec = (6500.0f * 0.104719755f) / (r * 3.9f);
            sum.TheoreticalGearSpeedsKmh.push_back(wheelRadPerSec * 0.35f * 3.6f);
        }
        return sum;
    }

} // namespace Kite
