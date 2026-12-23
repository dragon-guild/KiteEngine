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

namespace {

    void WriteBoneTransformPOD(std::vector<uint8_t>& buf, const BoneTransform& xf) {
        WritePOD(buf, xf.Translation);
        WritePOD(buf, xf.Rotation);
        WritePOD(buf, xf.Scale);
    }

    bool ReadBoneTransformPOD(std::span<const uint8_t> data, size_t& cursor, BoneTransform& outXf) {
        return ReadPOD(data, cursor, outXf.Translation) &&
               ReadPOD(data, cursor, outXf.Rotation) &&
               ReadPOD(data, cursor, outXf.Scale);
    }

    void WriteOpRecord(std::vector<uint8_t>& payload, const CompiledRigOp& op, bool writeV2Fields) {
        WritePOD(payload, static_cast<uint8_t>(op.OpCode));
        WritePOD(payload, static_cast<uint8_t>(op.MathOp));
        WritePOD(payload, op.DstReg);
        WritePOD(payload, op.SrcRegA);
        WritePOD(payload, op.SrcRegB);
        WritePOD(payload, op.SrcRegC);
        WritePOD(payload, op.BoneIndex);
        WritePOD(payload, op.SecondaryBoneIndex);
        WritePOD(payload, op.EndBoneIndex);
        if (writeV2Fields) {
            WritePOD(payload, op.ControlIndex);
            WritePOD(payload, op.SpaceIndex);
        }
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

    bool ReadOpRecord(std::span<const uint8_t> payload, size_t& cursor, CompiledRigOp& op, bool readV2Fields, std::string* outError) {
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
            !ReadPOD(payload, cursor, op.EndBoneIndex)) {
            if (outError) *outError = "Corrupt RigGraph KTDC op record";
            return false;
        }
        if (readV2Fields) {
            if (!ReadPOD(payload, cursor, op.ControlIndex) ||
                !ReadPOD(payload, cursor, op.SpaceIndex)) {
                if (outError) *outError = "Corrupt RigGraph KTDC v2 op indices";
                return false;
            }
        } else {
            op.ControlIndex = -1;
            op.SpaceIndex = -1;
        }
        if (!ReadPOD(payload, cursor, chainCount) || chainCount > 1024u) {
            if (outError) *outError = "Corrupt RigGraph KTDC op chain count";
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
        return true;
    }

    bool CompileNodeList(const std::vector<RigGraphNodeDefinition>& nodes,
                         const Skeleton& rig,
                         const RigGraphProgram& prog,
                         const char* label,
                         std::vector<CompiledRigOp>& outOps,
                         uint32_t& outRegCount,
                         uint32_t& outSpringSlotCount,
                         std::string* outDiagnostic) {
        auto fail = [&](const std::string& msg) {
            if (outDiagnostic) *outDiagnostic = msg;
            return false;
        };
        const size_t n = nodes.size();
        outOps.clear();
        if (n == 0u) {
            outRegCount = 1u;
            outSpringSlotCount = 0u;
            return true;
        }

        std::unordered_map<std::string, size_t> idToIndex;
        idToIndex.reserve(n);
        for (size_t i = 0; i < n; ++i) {
            idToIndex.emplace(nodes[i].Id, i);
        }

        std::vector<std::vector<size_t>> adj(n);
        std::vector<uint32_t> inDegree(n, 0u);
        for (size_t u = 0; u < n; ++u) {
            const auto& node = nodes[u];
            for (const std::string& depId : node.InputNodeIds) {
                auto it = idToIndex.find(depId);
                if (it == idToIndex.end()) {
                    return fail(std::string(label) + " node '" + node.Id + "' references missing input node '" + depId + "'");
                }
                if (it->second == u) {
                    return fail(std::string("Cyclic self-dependency on ") + label + " node '" + node.Id + "'");
                }
                adj[it->second].push_back(u);
                ++inDegree[u];
            }
        }

        std::queue<size_t> q;
        for (size_t i = 0; i < n; ++i) {
            if (inDegree[i] == 0u) q.push(i);
        }

        std::vector<size_t> topoOrder;
        topoOrder.reserve(n);
        while (!q.empty()) {
            const size_t u = q.front();
            q.pop();
            topoOrder.push_back(u);
            for (size_t v : adj[u]) {
                if (--inDegree[v] == 0u) q.push(v);
            }
        }
        if (topoOrder.size() != n) {
            return fail(std::string("Cyclic dependency detected in ") + label);
        }

        outOps.reserve(topoOrder.size());
        std::vector<uint16_t> nodeOutReg(n, 0xFFFFu);
        uint32_t nextReg = 0u;
        uint32_t springIdx = 0u;

        auto resolveBone = [&](const std::string& boneName, bool optional, const char* context,
                               const std::string& nodeId, int32_t& outIdx) -> bool {
            outIdx = -1;
            if (boneName.empty()) return true;
            const int idx = rig.FindBoneIndex(boneName);
            if (idx < 0) {
                if (!optional) {
                    return fail(std::string(label) + " node '" + nodeId + "' " + context + " unknown bone '" + boneName + "'");
                }
                return true;
            }
            outIdx = idx;
            return true;
        };

        for (size_t u : topoOrder) {
            const auto& node = nodes[u];
            CompiledRigOp op;
            op.OpCode = node.OpCode;
            op.MathOp = node.MathOp;
            op.DstReg = static_cast<uint16_t>(nextReg++);
            nodeOutReg[u] = op.DstReg;

            if (!node.InputNodeIds.empty()) op.SrcRegA = nodeOutReg[idToIndex[node.InputNodeIds[0]]];
            if (node.InputNodeIds.size() >= 2u) op.SrcRegB = nodeOutReg[idToIndex[node.InputNodeIds[1]]];
            if (node.InputNodeIds.size() >= 3u) op.SrcRegC = nodeOutReg[idToIndex[node.InputNodeIds[2]]];

            if (!resolveBone(node.PrimaryBone, node.AllowMissingOptional, "PrimaryBone", node.Id, op.BoneIndex) ||
                !resolveBone(node.SecondaryBone, node.AllowMissingOptional, "SecondaryBone", node.Id, op.SecondaryBoneIndex) ||
                !resolveBone(node.EndBone, node.AllowMissingOptional, "EndBone", node.Id, op.EndBoneIndex)) {
                return false;
            }

            if (!node.ControlName.empty()) {
                op.ControlIndex = prog.FindControlIndex(node.ControlName);
                if (op.ControlIndex < 0 && !node.AllowMissingOptional) {
                    return fail(std::string(label) + " node '" + node.Id + "' unknown control '" + node.ControlName + "'");
                }
            }
            if (!node.SpaceName.empty()) {
                op.SpaceIndex = prog.FindNullIndex(node.SpaceName);
                if (op.SpaceIndex < 0) {
                    // Fallback: allow SpaceName to reference a bone index encoded as -(boneIdx + 2) if needed,
                    // otherwise validate strictly against Nulls when required.
                    const int boneSpace = rig.FindBoneIndex(node.SpaceName);
                    if (boneSpace >= 0) {
                        op.SpaceIndex = -(boneSpace + 2);
                    } else if (!node.AllowMissingOptional) {
                        return fail(std::string(label) + " node '" + node.Id + "' unknown space/null '" + node.SpaceName + "'");
                    }
                }
            }

            op.ChainBoneIndices.reserve(node.ChainBones.size());
            for (const std::string& cb : node.ChainBones) {
                int32_t cbIdx = -1;
                if (!resolveBone(cb, node.AllowMissingOptional, "ChainBone", node.Id, cbIdx)) {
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
            outOps.push_back(std::move(op));
        }

        if (outOps.size() > kRigGraphHardOpLimit) {
            return fail(std::string(label) + " compiled op count exceeds limit");
        }
        outRegCount = std::max<uint32_t>(1u, nextReg);
        outSpringSlotCount = springIdx;
        return true;
    }

} // namespace

    int32_t RigGraphProgram::FindControlIndex(std::string_view name) const noexcept {
        if (name.empty()) return -1;
        if (!ControlNameToIndex.empty()) {
            const auto it = ControlNameToIndex.find(std::string(name));
            return (it != ControlNameToIndex.end()) ? it->second : -1;
        }
        for (size_t i = 0; i < Controls.size(); ++i) {
            if (Controls[i].Name == name) return static_cast<int32_t>(i);
        }
        return -1;
    }

    int32_t RigGraphProgram::FindNullIndex(std::string_view name) const noexcept {
        if (name.empty()) return -1;
        for (size_t i = 0; i < Nulls.size(); ++i) {
            if (Nulls[i].Name == name) return static_cast<int32_t>(i);
        }
        return -1;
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

        auto prog = std::make_shared<RigGraphProgram>();
        prog->SchemaVersion = def.SchemaVersion;
        prog->Id = def.Id;
        prog->Name = def.Name;
        prog->CompatibilitySignature = rigSig;

        // Compile Nulls
        prog->Nulls.reserve(def.Nulls.size());
        std::unordered_map<std::string, int32_t> nullNameToIndex;
        for (size_t i = 0; i < def.Nulls.size(); ++i) {
            const auto& nDef = def.Nulls[i];
            CompiledRigNull cn;
            cn.Name = nDef.Name;
            cn.OffsetTransform = nDef.OffsetTransform;
            if (!nDef.ParentBone.empty()) {
                const int bIdx = rig.FindBoneIndex(nDef.ParentBone);
                if (bIdx < 0) {
                    return fail("RigGraph null '" + nDef.Name + "' references unknown bone '" + nDef.ParentBone + "'");
                }
                cn.ParentBoneIndex = bIdx;
            }
            nullNameToIndex.emplace(cn.Name, static_cast<int32_t>(i));
            prog->Nulls.push_back(std::move(cn));
        }

        // Compile Controls + lookup table
        prog->Controls.reserve(def.Controls.size());
        prog->ControlNameToIndex.reserve(def.Controls.size());
        for (size_t i = 0; i < def.Controls.size(); ++i) {
            prog->ControlNameToIndex.emplace(def.Controls[i].Name, static_cast<int32_t>(i));
        }
        for (size_t i = 0; i < def.Controls.size(); ++i) {
            const auto& cDef = def.Controls[i];
            CompiledRigControl cc;
            cc.Name = cDef.Name;
            cc.ParentSpace = cDef.ParentSpace;
            cc.ValueType = cDef.ValueType;
            cc.OffsetTransform = cDef.OffsetTransform;
            cc.DefaultTransform = cDef.DefaultTransform;
            cc.DefaultScalar = cDef.DefaultScalar;
            cc.DefaultBool = cDef.DefaultBool;
            cc.Limits = cDef.Limits;
            cc.Shape = cDef.Shape;
            cc.ShapeScale = cDef.ShapeScale;
            cc.ShapeColor = cDef.ShapeColor;
            cc.Visible = cDef.Visible;

            if (!cDef.ParentName.empty()) {
                if (cDef.ParentSpace == RigSpaceType::ParentBone) {
                    const int bIdx = rig.FindBoneIndex(cDef.ParentName);
                    if (bIdx < 0) {
                        return fail("RigGraph control '" + cDef.Name + "' references unknown parent bone '" + cDef.ParentName + "'");
                    }
                    cc.ParentIndex = bIdx;
                } else if (cDef.ParentSpace == RigSpaceType::ParentControl) {
                    auto it = prog->ControlNameToIndex.find(cDef.ParentName);
                    if (it == prog->ControlNameToIndex.end()) {
                        return fail("RigGraph control '" + cDef.Name + "' references unknown parent control '" + cDef.ParentName + "'");
                    }
                    cc.ParentIndex = it->second;
                } else if (cDef.ParentSpace == RigSpaceType::NullAnchor) {
                    auto it = nullNameToIndex.find(cDef.ParentName);
                    if (it == nullNameToIndex.end()) {
                        return fail("RigGraph control '" + cDef.Name + "' references unknown null anchor '" + cDef.ParentName + "'");
                    }
                    cc.ParentIndex = it->second;
                }
            }
            prog->Controls.push_back(std::move(cc));
        }

        // Compute topological evaluation order for Controls
        const size_t ctrlCount = prog->Controls.size();
        if (ctrlCount > 0u) {
            std::vector<std::vector<uint32_t>> cAdj(ctrlCount);
            std::vector<uint32_t> cInDeg(ctrlCount, 0u);
            for (size_t i = 0; i < ctrlCount; ++i) {
                const auto& cc = prog->Controls[i];
                if (cc.ParentSpace == RigSpaceType::ParentControl && cc.ParentIndex >= 0 &&
                    static_cast<size_t>(cc.ParentIndex) < ctrlCount) {
                    cAdj[static_cast<size_t>(cc.ParentIndex)].push_back(static_cast<uint32_t>(i));
                    ++cInDeg[i];
                }
            }
            std::queue<uint32_t> cq;
            for (size_t i = 0; i < ctrlCount; ++i) {
                if (cInDeg[i] == 0u) cq.push(static_cast<uint32_t>(i));
            }
            prog->ControlEvalOrder.reserve(ctrlCount);
            while (!cq.empty()) {
                const uint32_t u = cq.front();
                cq.pop();
                prog->ControlEvalOrder.push_back(u);
                for (uint32_t v : cAdj[u]) {
                    if (--cInDeg[v] == 0u) cq.push(v);
                }
            }
            if (prog->ControlEvalOrder.size() != ctrlCount) {
                return fail("Cyclic ParentControl dependency detected during compile");
            }
        }

        if (!CompileNodeList(def.Nodes, rig, *prog, "RigGraph", prog->Ops,
                             prog->RegisterCount, prog->SpringSlotCount, outDiagnostic)) {
            return false;
        }
        if (!CompileNodeList(def.BackwardNodes, rig, *prog, "RigGraph Backward", prog->BackwardOps,
                             prog->BackwardRegisterCount, prog->BackwardSpringSlotCount, outDiagnostic)) {
            return false;
        }

        outProgram = std::move(prog);
        return true;
    }

    bool RigGraphProgram::SerializeToKTDC(const SHA256Digest& productKey,
                                          std::vector<uint8_t>& outBytes,
                                          std::string* outError) const {
        outBytes.clear();
        if (Ops.size() > kRigGraphHardOpLimit || BackwardOps.size() > kRigGraphHardOpLimit) {
            if (outError) *outError = "RigGraph op count exceeds KTDC hard limit";
            return false;
        }

        std::vector<uint8_t> payload;
        const uint32_t writeVersion = kRigGraphSchemaVersion;
        WritePOD(payload, writeVersion);
        WriteString(payload, Id);
        WriteString(payload, Name);
        WriteString(payload, CompatibilitySignature);
        WritePOD(payload, RegisterCount);
        WritePOD(payload, SpringSlotCount);

        const uint32_t opCount = static_cast<uint32_t>(Ops.size());
        WritePOD(payload, opCount);
        for (const auto& op : Ops) {
            WriteOpRecord(payload, op, true);
        }

        // V2 extension sections: Nulls, Controls, ControlEvalOrder, BackwardOps
        const uint32_t nullCount = static_cast<uint32_t>(Nulls.size());
        WritePOD(payload, nullCount);
        for (const auto& n : Nulls) {
            WriteString(payload, n.Name);
            WritePOD(payload, n.ParentBoneIndex);
            WriteBoneTransformPOD(payload, n.OffsetTransform);
        }

        const uint32_t ctrlCount = static_cast<uint32_t>(Controls.size());
        WritePOD(payload, ctrlCount);
        for (const auto& c : Controls) {
            WriteString(payload, c.Name);
            WritePOD(payload, static_cast<uint8_t>(c.ParentSpace));
            WritePOD(payload, c.ParentIndex);
            WritePOD(payload, static_cast<uint8_t>(c.ValueType));
            WriteBoneTransformPOD(payload, c.OffsetTransform);
            WriteBoneTransformPOD(payload, c.DefaultTransform);
            WritePOD(payload, c.DefaultScalar);
            const uint8_t defBool = c.DefaultBool ? 1u : 0u;
            WritePOD(payload, defBool);
            const uint8_t cTrans = c.Limits.ClampTranslation ? 1u : 0u;
            const uint8_t cRot = c.Limits.ClampRotationEulerDeg ? 1u : 0u;
            const uint8_t cScale = c.Limits.ClampScale ? 1u : 0u;
            const uint8_t cScalar = c.Limits.ClampScalar ? 1u : 0u;
            WritePOD(payload, cTrans);
            WritePOD(payload, c.Limits.MinTranslation);
            WritePOD(payload, c.Limits.MaxTranslation);
            WritePOD(payload, cRot);
            WritePOD(payload, c.Limits.MinRotationDeg);
            WritePOD(payload, c.Limits.MaxRotationDeg);
            WritePOD(payload, cScale);
            WritePOD(payload, c.Limits.MinScale);
            WritePOD(payload, c.Limits.MaxScale);
            WritePOD(payload, cScalar);
            WritePOD(payload, c.Limits.MinScalar);
            WritePOD(payload, c.Limits.MaxScalar);
            WritePOD(payload, static_cast<uint8_t>(c.Shape));
            WritePOD(payload, c.ShapeScale);
            WritePOD(payload, c.ShapeColor);
            const uint8_t vis = c.Visible ? 1u : 0u;
            WritePOD(payload, vis);
        }

        const uint32_t evalOrderCount = static_cast<uint32_t>(ControlEvalOrder.size());
        WritePOD(payload, evalOrderCount);
        for (uint32_t idx : ControlEvalOrder) {
            WritePOD(payload, idx);
        }

        WritePOD(payload, BackwardRegisterCount);
        WritePOD(payload, BackwardSpringSlotCount);
        const uint32_t bwOpCount = static_cast<uint32_t>(BackwardOps.size());
        WritePOD(payload, bwOpCount);
        for (const auto& op : BackwardOps) {
            WriteOpRecord(payload, op, true);
        }

        SectionedBinaryWriter::SectionInput section;
        std::memcpy(section.FourCC, kRigGraphSectionFourCC, 4);
        section.SchemaVersion = writeVersion;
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
        uint32_t sectionVer = kRigGraphSchemaVersion;
        std::string readErr;
        if (reader.ReadSection(kRigGraphSectionFourCC, kRigGraphSchemaVersion, payload, &readErr) !=
            SectionedBinaryReader::SectionReadStatus::Ok) {
            sectionVer = kRigGraphSchemaVersionV1;
            if (reader.ReadSection(kRigGraphSectionFourCC, kRigGraphSchemaVersionV1, payload, outError) !=
                SectionedBinaryReader::SectionReadStatus::Ok) {
                return false;
            }
        }
        const bool isV2 = (sectionVer >= kRigGraphSchemaVersion);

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
            if (!ReadOpRecord(payload, cursor, prog->Ops[i], isV2, outError)) {
                return false;
            }
        }

        if (isV2 && cursor < payload.size()) {
            uint32_t nullCount = 0u;
            if (!ReadPOD(payload, cursor, nullCount) || nullCount > 4096u) {
                if (outError) *outError = "Corrupt RigGraph KTDC null count";
                return false;
            }
            prog->Nulls.resize(nullCount);
            for (uint32_t i = 0; i < nullCount; ++i) {
                auto& n = prog->Nulls[i];
                if (!ReadString(payload, cursor, n.Name) ||
                    !ReadPOD(payload, cursor, n.ParentBoneIndex) ||
                    !ReadBoneTransformPOD(payload, cursor, n.OffsetTransform)) {
                    if (outError) *outError = "Corrupt RigGraph KTDC null record";
                    return false;
                }
            }

            uint32_t ctrlCount = 0u;
            if (!ReadPOD(payload, cursor, ctrlCount) || ctrlCount > 4096u) {
                if (outError) *outError = "Corrupt RigGraph KTDC control count";
                return false;
            }
            prog->Controls.resize(ctrlCount);
            prog->ControlNameToIndex.reserve(ctrlCount);
            for (uint32_t i = 0; i < ctrlCount; ++i) {
                auto& c = prog->Controls[i];
                uint8_t pSpace = 0u, vType = 0u, defBool = 0u, cT = 0u, cR = 0u, cS = 0u, cF = 0u, shape = 0u, vis = 1u;
                if (!ReadString(payload, cursor, c.Name) ||
                    !ReadPOD(payload, cursor, pSpace) ||
                    !ReadPOD(payload, cursor, c.ParentIndex) ||
                    !ReadPOD(payload, cursor, vType) ||
                    !ReadBoneTransformPOD(payload, cursor, c.OffsetTransform) ||
                    !ReadBoneTransformPOD(payload, cursor, c.DefaultTransform) ||
                    !ReadPOD(payload, cursor, c.DefaultScalar) ||
                    !ReadPOD(payload, cursor, defBool) ||
                    !ReadPOD(payload, cursor, cT) ||
                    !ReadPOD(payload, cursor, c.Limits.MinTranslation) ||
                    !ReadPOD(payload, cursor, c.Limits.MaxTranslation) ||
                    !ReadPOD(payload, cursor, cR) ||
                    !ReadPOD(payload, cursor, c.Limits.MinRotationDeg) ||
                    !ReadPOD(payload, cursor, c.Limits.MaxRotationDeg) ||
                    !ReadPOD(payload, cursor, cS) ||
                    !ReadPOD(payload, cursor, c.Limits.MinScale) ||
                    !ReadPOD(payload, cursor, c.Limits.MaxScale) ||
                    !ReadPOD(payload, cursor, cF) ||
                    !ReadPOD(payload, cursor, c.Limits.MinScalar) ||
                    !ReadPOD(payload, cursor, c.Limits.MaxScalar) ||
                    !ReadPOD(payload, cursor, shape) ||
                    !ReadPOD(payload, cursor, c.ShapeScale) ||
                    !ReadPOD(payload, cursor, c.ShapeColor) ||
                    !ReadPOD(payload, cursor, vis)) {
                    if (outError) *outError = "Corrupt RigGraph KTDC control record";
                    return false;
                }
                c.ParentSpace = static_cast<RigSpaceType>(pSpace);
                c.ValueType = static_cast<RigControlValueType>(vType);
                c.DefaultBool = (defBool != 0u);
                c.Limits.ClampTranslation = (cT != 0u);
                c.Limits.ClampRotationEulerDeg = (cR != 0u);
                c.Limits.ClampScale = (cS != 0u);
                c.Limits.ClampScalar = (cF != 0u);
                c.Shape = static_cast<RigControlShape>(shape);
                c.Visible = (vis != 0u);
                prog->ControlNameToIndex.emplace(c.Name, static_cast<int32_t>(i));
            }

            uint32_t evalOrderCount = 0u;
            if (!ReadPOD(payload, cursor, evalOrderCount) || evalOrderCount > 4096u) {
                if (outError) *outError = "Corrupt RigGraph KTDC control eval order";
                return false;
            }
            prog->ControlEvalOrder.resize(evalOrderCount);
            for (uint32_t i = 0; i < evalOrderCount; ++i) {
                if (!ReadPOD(payload, cursor, prog->ControlEvalOrder[i])) {
                    if (outError) *outError = "Corrupt RigGraph KTDC control eval order index";
                    return false;
                }
            }

            uint32_t bwOpCount = 0u;
            if (!ReadPOD(payload, cursor, prog->BackwardRegisterCount) ||
                !ReadPOD(payload, cursor, prog->BackwardSpringSlotCount) ||
                !ReadPOD(payload, cursor, bwOpCount) || bwOpCount > kRigGraphHardOpLimit) {
                if (outError) *outError = "Corrupt RigGraph KTDC backward op header";
                return false;
            }
            prog->BackwardOps.resize(bwOpCount);
            for (uint32_t i = 0; i < bwOpCount; ++i) {
                if (!ReadOpRecord(payload, cursor, prog->BackwardOps[i], true, outError)) {
                    return false;
                }
            }
        }

        outProgram = std::move(prog);
        return true;
    }

} // namespace Kite
