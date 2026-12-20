#include <Kite/RigGraph.hpp>
#include <Kite/AnimationDefinition.hpp>
#include <Kite/SectionedBinaryContainer.hpp>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <queue>
#include <unordered_map>
#include <unordered_set>

namespace Kite {

namespace {

    template<typename T>
    void WritePOD(std::vector<uint8_t>& buf, const T& val) {
        const size_t offset = buf.size();
        buf.resize(offset + sizeof(T));
        std::memcpy(buf.data() + offset, &val, sizeof(T));
    }

    void WriteString(std::vector<uint8_t>& buf, const std::string& str) {
        const uint32_t len = static_cast<uint32_t>(str.size());
        WritePOD(buf, len);
        if (len > 0u) {
            const size_t offset = buf.size();
            buf.resize(offset + len);
            std::memcpy(buf.data() + offset, str.data(), len);
        }
    }

    template<typename T>
    bool ReadPOD(std::span<const uint8_t> data, size_t& cursor, T& outVal) {
        if (cursor + sizeof(T) > data.size()) {
            return false;
        }
        std::memcpy(&outVal, data.data() + cursor, sizeof(T));
        cursor += sizeof(T);
        return true;
    }

    bool ReadString(std::span<const uint8_t> data, size_t& cursor, std::string& outStr) {
        uint32_t len = 0u;
        if (!ReadPOD(data, cursor, len) || cursor + len > data.size()) {
            return false;
        }
        outStr.assign(reinterpret_cast<const char*>(data.data() + cursor), len);
        cursor += len;
        return true;
    }

    bool IsFiniteVec3(const glm::vec3& v) {
        return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
    }

    bool IsFiniteQuat(const glm::quat& q) {
        return std::isfinite(q.x) && std::isfinite(q.y) && std::isfinite(q.z) && std::isfinite(q.w);
    }

    bool IsFiniteTransformLocal(const BoneTransform& xf) {
        return IsFiniteVec3(xf.Translation) && IsFiniteQuat(xf.Rotation) && IsFiniteVec3(xf.Scale);
    }

} // namespace

    bool RigGraphDefinition::Validate(std::vector<std::string>* outErrors) const {
        bool valid = true;
        auto report = [&](const std::string& msg) {
            valid = false;
            if (outErrors) outErrors->push_back(msg);
        };

        if (SchemaVersion != kRigGraphSchemaVersionV1 && SchemaVersion != kRigGraphSchemaVersion) {
            report("RigGraph unsupported schemaVersion");
        }
        if (Id.empty()) {
            report("RigGraph Id cannot be empty");
        }
        if (Name.empty()) {
            report("RigGraph Name cannot be empty");
        }

        std::unordered_set<std::string> nullNames;
        nullNames.reserve(Nulls.size());
        for (size_t i = 0; i < Nulls.size(); ++i) {
            const auto& n = Nulls[i];
            if (n.Name.empty()) {
                report("RigGraph null at index " + std::to_string(i) + " has empty Name");
            } else if (!nullNames.insert(n.Name).second) {
                report("Duplicate RigGraph null Name: " + n.Name);
            }
            if (!IsFiniteTransformLocal(n.OffsetTransform)) {
                report("RigGraph null '" + n.Name + "' has non-finite OffsetTransform");
            }
        }

        std::unordered_map<std::string, size_t> controlByName;
        controlByName.reserve(Controls.size());
        for (size_t i = 0; i < Controls.size(); ++i) {
            const auto& c = Controls[i];
            if (c.Name.empty()) {
                report("RigGraph control at index " + std::to_string(i) + " has empty Name");
            } else if (!controlByName.emplace(c.Name, i).second) {
                report("Duplicate RigGraph control Name: " + c.Name);
            }
            if (!IsFiniteTransformLocal(c.OffsetTransform) || !IsFiniteTransformLocal(c.DefaultTransform) ||
                !std::isfinite(c.DefaultScalar) || !std::isfinite(c.ShapeScale) ||
                !IsFiniteVec3(glm::vec3(c.ShapeColor)) || !std::isfinite(c.ShapeColor.w)) {
                report("RigGraph control '" + c.Name + "' contains non-finite transform/visual fields");
            }
            if (c.ShapeScale <= 0.0f) {
                report("RigGraph control '" + c.Name + "' ShapeScale must be > 0");
            }
            const auto& lim = c.Limits;
            if (!IsFiniteVec3(lim.MinTranslation) || !IsFiniteVec3(lim.MaxTranslation) ||
                !IsFiniteVec3(lim.MinRotationDeg) || !IsFiniteVec3(lim.MaxRotationDeg) ||
                !IsFiniteVec3(lim.MinScale) || !IsFiniteVec3(lim.MaxScale) ||
                !std::isfinite(lim.MinScalar) || !std::isfinite(lim.MaxScalar)) {
                report("RigGraph control '" + c.Name + "' contains non-finite limits");
            } else {
                if (lim.ClampTranslation &&
                    (lim.MinTranslation.x > lim.MaxTranslation.x ||
                     lim.MinTranslation.y > lim.MaxTranslation.y ||
                     lim.MinTranslation.z > lim.MaxTranslation.z)) {
                    report("RigGraph control '" + c.Name + "' has MinTranslation > MaxTranslation");
                }
                if (lim.ClampRotationEulerDeg &&
                    (lim.MinRotationDeg.x > lim.MaxRotationDeg.x ||
                     lim.MinRotationDeg.y > lim.MaxRotationDeg.y ||
                     lim.MinRotationDeg.z > lim.MaxRotationDeg.z)) {
                    report("RigGraph control '" + c.Name + "' has MinRotationDeg > MaxRotationDeg");
                }
                if (lim.ClampScale &&
                    (lim.MinScale.x > lim.MaxScale.x ||
                     lim.MinScale.y > lim.MaxScale.y ||
                     lim.MinScale.z > lim.MaxScale.z)) {
                    report("RigGraph control '" + c.Name + "' has MinScale > MaxScale");
                }
                if (lim.ClampScalar && lim.MinScalar > lim.MaxScalar) {
                    report("RigGraph control '" + c.Name + "' has MinScalar > MaxScalar");
                }
            }
        }

        // Detect cycles in control parent hierarchy.
        std::vector<uint8_t> visitState(Controls.size(), 0u);
        for (size_t i = 0; i < Controls.size(); ++i) {
            if (visitState[i] != 0u) continue;
            size_t cur = i;
            std::vector<size_t> chain;
            while (true) {
                if (visitState[cur] == 1u) {
                    report("Cyclic parent hierarchy detected on RigGraph control '" + Controls[cur].Name + "'");
                    break;
                }
                if (visitState[cur] == 2u) break;
                visitState[cur] = 1u;
                chain.push_back(cur);
                const auto& c = Controls[cur];
                if (c.ParentSpace != RigSpaceType::ParentControl || c.ParentName.empty()) break;
                auto it = controlByName.find(c.ParentName);
                if (it == controlByName.end()) break;
                cur = it->second;
            }
            for (size_t idx : chain) visitState[idx] = 2u;
        }

        auto validateNodeList = [&](const std::vector<RigGraphNodeDefinition>& list, const char* label) {
            if (list.size() > kRigGraphHardOpLimit) {
                report(std::string(label) + " exceeds hard op limit (" + std::to_string(kRigGraphHardOpLimit) + ")");
            }
            std::unordered_set<std::string> nodeIds;
            nodeIds.reserve(list.size());
            for (size_t i = 0; i < list.size(); ++i) {
                const auto& n = list[i];
                if (n.Id.empty()) {
                    report(std::string(label) + " node at index " + std::to_string(i) + " has empty Id");
                } else if (!nodeIds.insert(n.Id).second) {
                    report(std::string("Duplicate ") + label + " node Id: " + n.Id);
                }
                if (!std::isfinite(n.Weight) || !std::isfinite(n.ScalarA) || !std::isfinite(n.ScalarB) ||
                    !std::isfinite(n.ScalarC) || !std::isfinite(n.ScalarD) ||
                    !std::isfinite(n.ClampMin) || !std::isfinite(n.ClampMax) ||
                    !std::isfinite(n.ConeAngleDegrees) || !std::isfinite(n.SpringStiffness) ||
                    !std::isfinite(n.SpringDamping) || !IsFiniteVec3(n.VecA) || !IsFiniteVec3(n.VecB) ||
                    !IsFiniteVec3(n.VecC) || !IsFiniteQuat(n.QuatA) || !IsFiniteQuat(n.QuatB) ||
                    !std::isfinite(n.EditorPos.x) || !std::isfinite(n.EditorPos.y)) {
                    report(std::string(label) + " node '" + n.Id + "' contains non-finite constant");
                }
            }
        };

        validateNodeList(Nodes, "RigGraph");
        validateNodeList(BackwardNodes, "RigGraph Backward");
        return valid;
    }

    bool RigGraphProgram::Compile(const RigGraphDefinition& def,
                                  const Skeleton& rig,
                                  std::shared_ptr<RigGraphProgram>& outProgram,
                                  std::string* outDiagnostic) {
        auto fail = [&](const std::string& msg) {
            if (outDiagnostic) *outDiagnostic = msg;
            outProgram.reset();
            return false;
        };
        if (outDiagnostic) outDiagnostic->clear();

        if (!rig.IsValid() || rig.GetBoneCount() == 0) {
            return fail("RigGraphProgram::Compile requires a valid non-empty Skeleton");
        }

        std::vector<std::string> errs;
        if (!def.Validate(&errs)) {
            return fail(errs.empty() ? "RigGraphDefinition validation failed" : errs.front());
        }

        const std::string rigSig = SkeletonDefinition::ComputeSignature(rig.GetBones());
        if (!def.CompatibilitySignature.empty() && def.CompatibilitySignature != rigSig) {
            return fail("RigGraph compatibility signature mismatch");
        }

        const size_t n = def.Nodes.size();
        std::unordered_map<std::string, size_t> idToIndex;
        idToIndex.reserve(n);
        for (size_t i = 0; i < n; ++i) {
            idToIndex.emplace(def.Nodes[i].Id, i);
        }

        // Kahn's topological sort for DAG validation + deterministic dependency order.
        std::vector<std::vector<size_t>> adj(n);
        std::vector<uint32_t> inDegree(n, 0u);
        for (size_t u = 0; u < n; ++u) {
            const auto& node = def.Nodes[u];
            for (const std::string& depId : node.InputNodeIds) {
                auto it = idToIndex.find(depId);
                if (it == idToIndex.end()) {
                    return fail("RigGraph node '" + node.Id + "' references missing input node '" + depId + "'");
                }
                if (it->second == u) {
                    return fail("Cyclic self-dependency on RigGraph node '" + node.Id + "'");
                }
                adj[it->second].push_back(u);
                ++inDegree[u];
            }
        }

        std::queue<size_t> q;
        for (size_t i = 0; i < n; ++i) {
            if (inDegree[i] == 0u) {
                q.push(i);
            }
        }

        std::vector<size_t> topoOrder;
        topoOrder.reserve(n);
        while (!q.empty()) {
            const size_t u = q.front();
            q.pop();
            topoOrder.push_back(u);
            for (size_t v : adj[u]) {
                if (--inDegree[v] == 0u) {
                    q.push(v);
                }
            }
        }

        if (topoOrder.size() != n) {
            return fail("Cyclic dependency detected in RigGraph");
        }

        auto prog = std::make_shared<RigGraphProgram>();
        prog->SchemaVersion = def.SchemaVersion;
        prog->Id = def.Id;
        prog->Name = def.Name;
        prog->CompatibilitySignature = rigSig;
        prog->Ops.reserve(topoOrder.size());

        std::vector<uint16_t> nodeOutReg(n, 0xFFFFu);
        uint32_t nextReg = 0u;
        uint32_t springIdx = 0u;

        auto resolveBone = [&](const std::string& boneName, bool optional, const char* context,
                               const std::string& nodeId, int32_t& outIdx) -> bool {
            outIdx = -1;
            if (boneName.empty()) {
                return true;
            }
            const int idx = rig.FindBoneIndex(boneName);
            if (idx < 0) {
                if (!optional) {
                    if (outDiagnostic) {
                        *outDiagnostic = "RigGraph node '" + nodeId + "' " + context + " unknown bone '" + boneName + "'";
                    }
                    return false;
                }
                return true;
            }
            outIdx = idx;
            return true;
        };

        for (size_t u : topoOrder) {
            const auto& node = def.Nodes[u];
            CompiledRigOp op;
            op.OpCode = node.OpCode;
            op.MathOp = node.MathOp;
            op.DstReg = static_cast<uint16_t>(nextReg++);
            nodeOutReg[u] = op.DstReg;

            if (!node.InputNodeIds.empty()) {
                op.SrcRegA = nodeOutReg[idToIndex[node.InputNodeIds[0]]];
            }
            if (node.InputNodeIds.size() >= 2u) {
                op.SrcRegB = nodeOutReg[idToIndex[node.InputNodeIds[1]]];
            }
            if (node.InputNodeIds.size() >= 3u) {
                op.SrcRegC = nodeOutReg[idToIndex[node.InputNodeIds[2]]];
            }

            if (!resolveBone(node.PrimaryBone, node.AllowMissingOptional, "PrimaryBone", node.Id, op.BoneIndex) ||
                !resolveBone(node.SecondaryBone, node.AllowMissingOptional, "SecondaryBone", node.Id, op.SecondaryBoneIndex) ||
                !resolveBone(node.EndBone, node.AllowMissingOptional, "EndBone", node.Id, op.EndBoneIndex)) {
                outProgram.reset();
                return false;
            }

            op.ChainBoneIndices.reserve(node.ChainBones.size());
            for (const std::string& cb : node.ChainBones) {
                int32_t cbIdx = -1;
                if (!resolveBone(cb, node.AllowMissingOptional, "ChainBone", node.Id, cbIdx)) {
                    outProgram.reset();
                    return false;
                }
                op.ChainBoneIndices.push_back(cbIdx);
            }

            op.TargetName = node.TargetName;
            op.AllowMissingOptional = node.AllowMissingOptional;
            op.Weight = node.Weight;
            op.ScalarA = node.ScalarA;
            op.ScalarB = node.ScalarB;
            op.ScalarC = node.ScalarC;
            op.ScalarD = node.ScalarD;
            op.ClampMin = node.ClampMin;
            op.ClampMax = node.ClampMax;
            op.ConeAngleDegrees = node.ConeAngleDegrees;
            op.SpringStiffness = node.SpringStiffness;
            op.SpringDamping = node.SpringDamping;
            op.Iterations = (node.OpCode == RigGraphOpCode::SpringStep) ? springIdx++ : node.Iterations;
            op.VecA = node.VecA;
            op.VecB = node.VecB;
            op.VecC = node.VecC;
            op.QuatA = node.QuatA;
            op.QuatB = node.QuatB;

            prog->Ops.push_back(std::move(op));
        }

        if (prog->Ops.size() > kRigGraphHardOpLimit) {
            return fail("RigGraph compiled op count exceeds limit (" + std::to_string(kRigGraphHardOpLimit) + ")");
        }

        prog->RegisterCount = std::max<uint32_t>(1u, nextReg);
        prog->SpringSlotCount = springIdx;
        outProgram = std::move(prog);
        return true;
    }

    bool RigGraphProgram::SerializeToKTDC(const SHA256Digest& productKey,
                                          std::vector<uint8_t>& outBytes,
                                          std::string* outError) const {
        outBytes.clear();
        if (Ops.size() > kRigGraphHardOpLimit) {
            if (outError) *outError = "RigGraph op count exceeds KTDC hard limit";
            return false;
        }

        std::vector<uint8_t> payload;
        WritePOD(payload, SchemaVersion);
        WriteString(payload, Id);
        WriteString(payload, Name);
        WriteString(payload, CompatibilitySignature);
        WritePOD(payload, RegisterCount);
        WritePOD(payload, SpringSlotCount);

        const uint32_t opCount = static_cast<uint32_t>(Ops.size());
        WritePOD(payload, opCount);
        for (const auto& op : Ops) {
            WritePOD(payload, static_cast<uint8_t>(op.OpCode));
            WritePOD(payload, static_cast<uint8_t>(op.MathOp));
            WritePOD(payload, op.DstReg);
            WritePOD(payload, op.SrcRegA);
            WritePOD(payload, op.SrcRegB);
            WritePOD(payload, op.SrcRegC);
            WritePOD(payload, op.BoneIndex);
            WritePOD(payload, op.SecondaryBoneIndex);
            WritePOD(payload, op.EndBoneIndex);
            const uint32_t chainCount = static_cast<uint32_t>(op.ChainBoneIndices.size());
            WritePOD(payload, chainCount);
            for (int32_t idx : op.ChainBoneIndices) {
                WritePOD(payload, idx);
            }
            WriteString(payload, op.TargetName);
            const uint8_t allowOpt = op.AllowMissingOptional ? 1u : 0u;
            WritePOD(payload, allowOpt);
            WritePOD(payload, op.Weight);
            WritePOD(payload, op.ScalarA);
            WritePOD(payload, op.ScalarB);
            WritePOD(payload, op.ScalarC);
            WritePOD(payload, op.ScalarD);
            WritePOD(payload, op.ClampMin);
            WritePOD(payload, op.ClampMax);
            WritePOD(payload, op.ConeAngleDegrees);
            WritePOD(payload, op.SpringStiffness);
            WritePOD(payload, op.SpringDamping);
            WritePOD(payload, op.Iterations);
            WritePOD(payload, op.VecA);
            WritePOD(payload, op.VecB);
            WritePOD(payload, op.VecC);
            WritePOD(payload, op.QuatA);
            WritePOD(payload, op.QuatB);
        }

        SectionedBinaryWriter::SectionInput section;
        std::memcpy(section.FourCC, kRigGraphSectionFourCC, 4);
        section.SchemaVersion = kRigGraphSchemaVersion;
        section.Flags = KTDC_SECTION_MANDATORY;
        section.Data = std::move(payload);

        std::vector<SectionedBinaryWriter::SectionInput> sections;
        sections.push_back(std::move(section));
        return SectionedBinaryWriter::Serialize(kRigGraphKTDCDomain, productKey, sections, outBytes, 0u, outError);
    }

    bool RigGraphProgram::DeserializeFromKTDC(std::span<const uint8_t> bytes,
                                              std::shared_ptr<RigGraphProgram>& outProgram,
                                              std::string* outError) {
        outProgram.reset();
        SectionedBinaryReader reader;
        if (!reader.Parse(bytes, kRigGraphKTDCDomain, outError) ||
            !reader.ValidateMandatorySections(outError)) {
            return false;
        }
        std::span<const uint8_t> payload;
        if (reader.ReadSection(kRigGraphSectionFourCC, kRigGraphSchemaVersion, payload, outError) !=
            SectionedBinaryReader::SectionReadStatus::Ok) {
            return false;
        }

        size_t cursor = 0;
        auto prog = std::make_shared<RigGraphProgram>();
        if (!ReadPOD(payload, cursor, prog->SchemaVersion) ||
            !ReadString(payload, cursor, prog->Id) ||
            !ReadString(payload, cursor, prog->Name) ||
            !ReadString(payload, cursor, prog->CompatibilitySignature) ||
            !ReadPOD(payload, cursor, prog->RegisterCount) ||
            !ReadPOD(payload, cursor, prog->SpringSlotCount)) {
            if (outError) *outError = "Corrupt RigGraph KTDC header";
            return false;
        }

        uint32_t opCount = 0u;
        if (!ReadPOD(payload, cursor, opCount) || opCount > kRigGraphHardOpLimit) {
            if (outError) *outError = "Corrupt or over-limit RigGraph KTDC op table";
            return false;
        }
        prog->Ops.resize(opCount);
        for (uint32_t i = 0; i < opCount; ++i) {
            auto& op = prog->Ops[i];
            uint8_t opByte = 0u, mathByte = 0u, allowByte = 0u;
            uint32_t chainCount = 0u;
            if (!ReadPOD(payload, cursor, opByte) ||
                !ReadPOD(payload, cursor, mathByte) ||
                !ReadPOD(payload, cursor, op.DstReg) ||
                !ReadPOD(payload, cursor, op.SrcRegA) ||
                !ReadPOD(payload, cursor, op.SrcRegB) ||
                !ReadPOD(payload, cursor, op.SrcRegC) ||
                !ReadPOD(payload, cursor, op.BoneIndex) ||
                !ReadPOD(payload, cursor, op.SecondaryBoneIndex) ||
                !ReadPOD(payload, cursor, op.EndBoneIndex) ||
                !ReadPOD(payload, cursor, chainCount) ||
                chainCount > 1024u) {
                if (outError) *outError = "Corrupt RigGraph KTDC op record";
                return false;
            }
            op.OpCode = static_cast<RigGraphOpCode>(opByte);
            op.MathOp = static_cast<RigMathSubOp>(mathByte);
            op.ChainBoneIndices.resize(chainCount);
            for (uint32_t c = 0; c < chainCount; ++c) {
                if (!ReadPOD(payload, cursor, op.ChainBoneIndices[c])) {
                    if (outError) *outError = "Corrupt RigGraph KTDC chain bone indices";
                    return false;
                }
            }
            if (!ReadString(payload, cursor, op.TargetName) ||
                !ReadPOD(payload, cursor, allowByte) ||
                !ReadPOD(payload, cursor, op.Weight) ||
                !ReadPOD(payload, cursor, op.ScalarA) ||
                !ReadPOD(payload, cursor, op.ScalarB) ||
                !ReadPOD(payload, cursor, op.ScalarC) ||
                !ReadPOD(payload, cursor, op.ScalarD) ||
                !ReadPOD(payload, cursor, op.ClampMin) ||
                !ReadPOD(payload, cursor, op.ClampMax) ||
                !ReadPOD(payload, cursor, op.ConeAngleDegrees) ||
                !ReadPOD(payload, cursor, op.SpringStiffness) ||
                !ReadPOD(payload, cursor, op.SpringDamping) ||
                !ReadPOD(payload, cursor, op.Iterations) ||
                !ReadPOD(payload, cursor, op.VecA) ||
                !ReadPOD(payload, cursor, op.VecB) ||
                !ReadPOD(payload, cursor, op.VecC) ||
                !ReadPOD(payload, cursor, op.QuatA) ||
                !ReadPOD(payload, cursor, op.QuatB)) {
                if (outError) *outError = "Corrupt RigGraph KTDC op fields";
                return false;
            }
            op.AllowMissingOptional = (allowByte != 0u);
        }

        outProgram = std::move(prog);
        return true;
    }

} // namespace Kite
