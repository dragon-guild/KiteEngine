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

#include <Kite/PoseSearchNormalizationSet.hpp>
#include <Kite/PoseSearchDatabase.hpp>
#include <Kite/SectionedBinaryContainer.hpp>
#include <algorithm>
#include <cmath>
#include <cstring>

namespace Kite {
namespace {

    struct NormBinW {
        std::vector<uint8_t> Bytes;
        void U32(uint32_t v) { const size_t o = Bytes.size(); Bytes.resize(o + 4u); std::memcpy(Bytes.data() + o, &v, 4u); }
        void U64(uint64_t v) { const size_t o = Bytes.size(); Bytes.resize(o + 8u); std::memcpy(Bytes.data() + o, &v, 8u); }
        void F32(float v) { const size_t o = Bytes.size(); Bytes.resize(o + 4u); std::memcpy(Bytes.data() + o, &v, 4u); }
        void Str(const std::string& s) {
            U32(static_cast<uint32_t>(s.size()));
            if (!s.empty()) {
                const size_t o = Bytes.size();
                Bytes.resize(o + s.size());
                std::memcpy(Bytes.data() + o, s.data(), s.size());
            }
        }
    };

    struct NormBinR {
        std::span<const uint8_t> Data;
        size_t Pos = 0u;
        bool Good = true;
        uint32_t U32() {
            if (!Good || Pos + 4u > Data.size()) { Good = false; return 0u; }
            uint32_t v = 0u; std::memcpy(&v, Data.data() + Pos, 4u); Pos += 4u; return v;
        }
        uint64_t U64() {
            if (!Good || Pos + 8u > Data.size()) { Good = false; return 0u; }
            uint64_t v = 0u; std::memcpy(&v, Data.data() + Pos, 8u); Pos += 8u; return v;
        }
        float F32() {
            if (!Good || Pos + 4u > Data.size()) { Good = false; return 0.0f; }
            float v = 0.0f; std::memcpy(&v, Data.data() + Pos, 4u); Pos += 4u; return v;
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

    bool PoseSearchNormalizationSetDefinition::Validate(std::vector<std::string>* outErrors) const {
        bool valid = true;
        auto err = [&](const std::string& msg) {
            valid = false;
            if (outErrors) outErrors->push_back("PoseSearchNormalizationSet '" + Name + "': " + msg);
        };
        if (SchemaVersion != 1u) err("Unsupported SchemaVersion");
        if (Id.empty()) err("Id cannot be empty");
        if (Name.empty()) err("Name cannot be empty");
        if (SkeletonRef.empty()) err("SkeletonRef cannot be empty");
        if (DatabaseRefs.empty()) err("DatabaseRefs must contain at least one database");
        for (size_t i = 0; i < DatabaseRefs.size(); ++i) {
            if (DatabaseRefs[i].empty()) err("DatabaseRefs[" + std::to_string(i) + "] cannot be empty");
        }
        return valid;
    }

    bool PoseSearchNormalizationSet::ComputeSharedStats(
        const std::vector<std::shared_ptr<const PoseSearchDatabase>>& databases,
        PoseSearchNormalizationStats& outStats,
        std::string* outError) {
        outStats = PoseSearchNormalizationStats{};
        if (outError) outError->clear();
        auto fail = [&](const std::string& msg) {
            if (outError) *outError = msg;
            return false;
        };
        if (databases.empty()) {
            return fail("PoseSearchNormalizationSet requires at least one member database");
        }

        const PoseSearchDatabase* refDb = nullptr;
        for (const auto& db : databases) {
            if (db && !db->IsEmpty()) { refDb = db.get(); break; }
        }
        if (!refDb) {
            return fail("PoseSearchNormalizationSet member databases contain zero pose samples");
        }

        const uint32_t dim = refDb->GetFeatureDim();
        if (dim == 0u || dim > kMaxPoseSearchFeatureDim) {
            return fail("PoseSearchNormalizationSet invalid feature dimension");
        }
        const auto& schema = refDb->GetSchema();

        std::array<double, kMaxPoseSearchFeatureDim> mergedMean{};
        std::array<double, kMaxPoseSearchFeatureDim> mergedM2{};
        uint64_t totalCount = 0u;

        for (size_t i = 0; i < databases.size(); ++i) {
            const auto& db = databases[i];
            if (!db || db->IsEmpty()) continue;
            if (db->GetFeatureDim() != dim) {
                return fail("Member database '" + db->GetName() + "' feature dimension mismatch in NormalizationSet");
            }
            std::array<double, kMaxPoseSearchFeatureDim> dbMean{};
            std::array<double, kMaxPoseSearchFeatureDim> dbVar{};
            uint64_t dbCount = 0u;
            if (!db->ExtractRawMeanAndVariance(dbMean, dbVar, dbCount) || dbCount == 0u) {
                continue;
            }
            // Exact parallel variance merge (Chan's algorithm).
            if (totalCount == 0u) {
                mergedMean = dbMean;
                for (uint32_t d = 0u; d < dim; ++d) {
                    mergedM2[d] = dbVar[d] * static_cast<double>(dbCount);
                }
                totalCount = dbCount;
            } else {
                const double nA = static_cast<double>(totalCount);
                const double nB = static_cast<double>(dbCount);
                const double nAB = nA + nB;
                for (uint32_t d = 0u; d < dim; ++d) {
                    const double delta = dbMean[d] - mergedMean[d];
                    mergedMean[d] += delta * (nB / nAB);
                    mergedM2[d] += dbVar[d] * nB + delta * delta * (nA * nB / nAB);
                }
                totalCount += dbCount;
            }
        }

        if (totalCount == 0u) {
            return fail("PoseSearchNormalizationSet merged sample count is zero");
        }

        std::array<float, kMaxPoseSearchFeatureDim> dimWeight{};
        std::array<float, kMaxPoseSearchFeatureDim> dimMinStd{};
        dimWeight.fill(1.0f);
        dimMinStd.fill(1e-3f);
        if (!schema.Channels.empty()) {
            uint32_t off = 0u;
            for (const auto& ch : schema.Channels) {
                const uint32_t dc = ch.GetDimCount();
                const float minS = ch.GetEffectiveMinStdDev();
                for (uint32_t k = 0u; k < dc && (off + k) < kMaxPoseSearchFeatureDim; ++k) {
                    dimWeight[off + k] = ch.Weight;
                    dimMinStd[off + k] = minS;
                }
                off += dc;
            }
        } else {
            // Legacy M38 27-dim fallback: inherit weights directly from reference DB ratio.
            std::array<double, kMaxPoseSearchFeatureDim> rMean{}, rVar{};
            uint64_t rCnt = 0u;
            refDb->ExtractRawMeanAndVariance(rMean, rVar, rCnt);
            for (uint32_t d = 0u; d < dim; ++d) {
                const double rSd = std::max(1e-3, std::sqrt(std::max(0.0, rVar[d])));
                dimWeight[d] = static_cast<float>(refDb->GetFeatureInvStdWeight()[d] * rSd);
                dimMinStd[d] = 1e-3f;
            }
        }

        outStats.FeatureDim = dim;
        outStats.TotalSampleCount = totalCount;
        outStats.FeatureMeans.fill(0.0f);
        outStats.FeatureInvStdWeight.fill(0.0f);
        for (uint32_t d = 0u; d < dim; ++d) {
            if (schema.NormalizationMode == PoseSearchNormalizationMode::PhysicalUnits) {
                outStats.FeatureMeans[d] = 0.0f;
                outStats.FeatureInvStdWeight[d] = dimWeight[d];
            } else {
                const double var = std::max(0.0, mergedM2[d] / static_cast<double>(totalCount));
                const float stdDev = std::max(dimMinStd[d], static_cast<float>(std::sqrt(var)));
                outStats.FeatureMeans[d] = static_cast<float>(mergedMean[d]);
                outStats.FeatureInvStdWeight[d] = dimWeight[d] / stdDev;
            }
        }
        outStats.Valid = true;
        return true;
    }

    std::shared_ptr<PoseSearchNormalizationSet> PoseSearchNormalizationSet::Create(
        const PoseSearchNormalizationSetDefinition& def,
        const PoseSearchNormalizationStats& stats) {
        auto set = std::make_shared<PoseSearchNormalizationSet>();
        set->m_Def = def;
        set->m_Stats = stats;
        return set;
    }

    bool PoseSearchNormalizationSet::SerializeToKTDC(const SHA256Digest& productKey,
                                                     std::vector<uint8_t>& outBytes,
                                                     std::string* outError) const {
        if (outError) outError->clear();
        if (!m_Stats.Valid || m_Stats.FeatureDim == 0u || m_Stats.FeatureDim > kMaxPoseSearchFeatureDim) {
            if (outError) *outError = "Cannot serialize PoseSearchNormalizationSet with invalid stats";
            return false;
        }
        NormBinW w;
        w.U32(m_Def.SchemaVersion);
        w.Str(m_Def.Id);
        w.Str(m_Def.Name);
        w.Str(m_Def.SkeletonRef);
        w.Str(m_Def.SchemaRef);
        w.Str(m_Def.CompatibilitySignature);
        w.U32(static_cast<uint32_t>(m_Def.DatabaseRefs.size()));
        for (const auto& r : m_Def.DatabaseRefs) w.Str(r);
        w.U32(m_Stats.FeatureDim);
        w.U64(m_Stats.TotalSampleCount);
        for (uint32_t d = 0u; d < m_Stats.FeatureDim; ++d) w.F32(m_Stats.FeatureMeans[d]);
        for (uint32_t d = 0u; d < m_Stats.FeatureDim; ++d) w.F32(m_Stats.FeatureInvStdWeight[d]);

        std::vector<SectionedBinaryWriter::SectionInput> sections;
        sections.emplace_back();
        std::memcpy(sections[0].FourCC, kPoseSearchNormSetSectionFourCC, 4u);
        sections[0].SchemaVersion = kPoseSearchNormSetBinaryVersion;
        sections[0].Flags = KTDC_SECTION_MANDATORY;
        sections[0].Data = std::move(w.Bytes);
        return SectionedBinaryWriter::Serialize(kPoseSearchNormSetKTDCDomain, productKey, sections, outBytes, 0u, outError);
    }

    bool PoseSearchNormalizationSet::DeserializeFromKTDC(std::span<const uint8_t> bytes,
                                                         std::shared_ptr<PoseSearchNormalizationSet>& outSet,
                                                         std::string* outError) {
        if (outError) outError->clear();
        auto fail = [&](const std::string& msg) {
            if (outError) *outError = msg;
            return false;
        };
        SectionedBinaryReader reader;
        if (!reader.Parse(bytes, kPoseSearchNormSetKTDCDomain, outError)) return false;
        std::span<const uint8_t> payload;
        if (reader.ReadSection(kPoseSearchNormSetSectionFourCC, kPoseSearchNormSetBinaryVersion, payload, outError) !=
            SectionedBinaryReader::SectionReadStatus::Ok || payload.empty()) {
            if (outError && outError->empty()) *outError = "Missing NSET section in PSNS KTDC payload";
            return false;
        }
        NormBinR r{ payload };
        auto set = std::make_shared<PoseSearchNormalizationSet>();
        set->m_Def.SchemaVersion = r.U32();
        set->m_Def.Id = r.Str();
        set->m_Def.Name = r.Str();
        set->m_Def.SkeletonRef = r.Str();
        set->m_Def.SchemaRef = r.Str();
        set->m_Def.CompatibilitySignature = r.Str();
        const uint32_t dbCount = r.U32();
        if (!r.Good || dbCount > 4096u) return fail("Invalid PSNS database count");
        set->m_Def.DatabaseRefs.resize(dbCount);
        for (uint32_t i = 0u; i < dbCount; ++i) set->m_Def.DatabaseRefs[i] = r.Str();
        set->m_Stats.FeatureDim = r.U32();
        set->m_Stats.TotalSampleCount = r.U64();
        if (!r.Good || set->m_Stats.FeatureDim == 0u || set->m_Stats.FeatureDim > kMaxPoseSearchFeatureDim) {
            return fail("Invalid PSNS feature dimension");
        }
        for (uint32_t d = 0u; d < set->m_Stats.FeatureDim; ++d) {
            set->m_Stats.FeatureMeans[d] = r.F32();
            if (!std::isfinite(set->m_Stats.FeatureMeans[d])) return fail("Non-finite PSNS mean");
        }
        for (uint32_t d = 0u; d < set->m_Stats.FeatureDim; ++d) {
            set->m_Stats.FeatureInvStdWeight[d] = r.F32();
            if (!std::isfinite(set->m_Stats.FeatureInvStdWeight[d])) return fail("Non-finite PSNS invStdWeight");
        }
        if (!r.Good) return fail("Truncated PSNS payload");
        set->m_Stats.Valid = true;
        outSet = std::move(set);
        return true;
    }

} // namespace Kite
