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

#include "CompiledControllerProgramInternal.hpp"
#include "ControllerHierarchyFlattener.hpp"
#include <Kite/DistanceMatching.hpp>
#include <Kite/MemoryTelemetry.hpp>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <limits>
#include <queue>
#include <string_view>

namespace Kite {
    using namespace Kite::Detail;

namespace {

    constexpr uint16_t kInvalidPoseReg = 0xFFFFu;

    std::string ToLowerAscii(std::string_view s) {
        std::string out(s);
        for (char& ch : out) {
            ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
        }
        return out;
    }

    int32_t ParsePinCaseIndex(std::string_view pin) {
        const std::string lower = ToLowerAscii(pin);
        if (lower == "false" || lower == "default" || lower == "0") return 0;
        if (lower == "true" || lower == "1") return 1;
        if (lower.rfind("case", 0) == 0 && lower.size() > 4) {
            size_t i = 4;
            if (i < lower.size() && (lower[i] == '_' || lower[i] == ':')) ++i;
            int32_t val = 0;
            bool any = false;
            while (i < lower.size() && std::isdigit(static_cast<unsigned char>(lower[i]))) {
                val = val * 10 + (lower[i] - '0');
                any = true;
                ++i;
            }
            if (any && i == lower.size()) return val;
        }
        return -1;
    }

    std::string ResolveCacheKey(const PoseGraphNodeDefinition& node) {
        if (!node.CacheName.empty()) return node.CacheName;
        if (!node.TargetRef.empty()) return node.TargetRef;
        return node.Name;
    }

    bool CompileSinglePoseGraphNode(
        const PoseGraphNodeDefinition& node,
        size_t nodeIdx,
        uint8_t effectiveMaxLOD,
        uint16_t primaryInReg,
        const std::unordered_map<std::string, uint16_t>& pinRegs,
        const std::shared_ptr<const Skeleton>& rig,
        const ControllerCompileExtras* extras,
        const std::function<bool(const std::string&, int32_t&, const char*)>& addClipFn,
        std::unordered_map<std::string, int32_t>& cacheNameToSlotIdx,
        uint16_t& ioNextVReg,
        bool allocateFreshOut,
        uint16_t& outNodeReg,
        CompiledControllerProgram& outProgram,
        std::string* diagnostic) {

        auto fail = [&](const std::string& msg) {
            if (diagnostic) *diagnostic = msg;
            return false;
        };

        auto lookupPin = [&](std::initializer_list<const char*> names, uint16_t fallback) -> uint16_t {
            for (const char* pname : names) {
                if (auto it = pinRegs.find(pname); it != pinRegs.end()) {
                    return it->second;
                }
            }
            return fallback;
        };

        const std::string& nt = node.NodeType;

        if (nt == "BasePose" || nt == "StateMachine") {
            outNodeReg = primaryInReg;
            return true;
        }

        if (nt == "BindPose") {
            const uint16_t dstReg = ioNextVReg++;
            CompiledPoseOp op;
            op.Kind = CompiledPoseOpKind::ResetToBindPose;
            op.DstReg = dstReg;
            op.SrcRegA = kInvalidPoseReg;
            op.SrcRegB = kInvalidPoseReg;
            op.DataIndex = -1;
            op.MaxLOD = effectiveMaxLOD;
            outProgram.Ops.push_back(op);
            outNodeReg = dstReg;
            return true;
        }

        if (nt == "OutputPose") {
            outNodeReg = lookupPin({ "Input", "Pose", "Base", "Source", "" }, primaryInReg);
            return true;
        }

        if (nt == "SampleClip") {
            if (node.TargetRef.empty()) {
                return fail("PoseGraph SampleClip node '" + node.Name + "' requires TargetRef clip path");
            }
            int32_t clipIdx = -1;
            if (!addClipFn(node.TargetRef, clipIdx, ("PoseGraph SampleClip '" + node.Name + "'").c_str()) || clipIdx < 0) {
                if (diagnostic && diagnostic->empty()) {
                    *diagnostic = "PoseGraph SampleClip '" + node.Name + "' could not resolve clip '" + node.TargetRef + "'";
                }
                return false;
            }
            const uint16_t dstReg = ioNextVReg++;
            CompiledPoseOp op;
            op.Kind = CompiledPoseOpKind::SampleClip;
            op.DstReg = dstReg;
            op.SrcRegA = kInvalidPoseReg;
            op.SrcRegB = kInvalidPoseReg;
            op.DataIndex = clipIdx;
            op.MaxLOD = effectiveMaxLOD;
            op.Flags = PoseOpFlag_DirectClip;
            outProgram.Ops.push_back(op);
            outNodeReg = dstReg;
            return true;
        }

        if (nt == "SaveCachedPose") {
            const std::string key = ResolveCacheKey(node);
            if (key.empty()) {
                return fail("SaveCachedPose node '" + node.Name + "' requires CacheName, TargetRef, or Name");
            }
            const uint16_t srcReg = lookupPin({ "Input", "Pose", "Source", "" }, primaryInReg);
            int32_t slotIdx = -1;
            uint16_t cacheReg = 0;
            if (auto it = cacheNameToSlotIdx.find(key); it != cacheNameToSlotIdx.end()) {
                slotIdx = it->second;
                cacheReg = outProgram.CachedPoseSlots[static_cast<size_t>(slotIdx)].Reg;
            } else {
                slotIdx = static_cast<int32_t>(outProgram.CachedPoseSlots.size());
                cacheReg = ioNextVReg++;
                CompiledCachedPoseSlot slot;
                slot.Name = key;
                slot.Reg = cacheReg;
                slot.MaxLOD = effectiveMaxLOD;
                outProgram.CachedPoseSlots.push_back(std::move(slot));
                cacheNameToSlotIdx.emplace(key, slotIdx);
            }
            CompiledPoseOp op;
            op.Kind = CompiledPoseOpKind::SaveCachedPose;
            op.DstReg = cacheReg;
            op.SrcRegA = srcReg;
            op.SrcRegB = kInvalidPoseReg;
            op.DataIndex = slotIdx;
            op.MaxLOD = effectiveMaxLOD;
            outProgram.Ops.push_back(op);
            outNodeReg = allocateFreshOut ? cacheReg : primaryInReg;
            return true;
        }

        if (nt == "UseCachedPose") {
            const std::string key = ResolveCacheKey(node);
            auto it = cacheNameToSlotIdx.find(key);
            if (it == cacheNameToSlotIdx.end()) {
                return fail("UseCachedPose node '" + node.Name + "' references undefined cache '" + key + "'");
            }
            const int32_t slotIdx = it->second;
            const uint16_t cacheReg = outProgram.CachedPoseSlots[static_cast<size_t>(slotIdx)].Reg;
            const uint16_t dstReg = allocateFreshOut ? ioNextVReg++ : primaryInReg;
            CompiledPoseOp op;
            op.Kind = CompiledPoseOpKind::UseCachedPose;
            op.DstReg = dstReg;
            op.SrcRegA = cacheReg;
            op.SrcRegB = kInvalidPoseReg;
            op.DataIndex = slotIdx;
            op.MaxLOD = effectiveMaxLOD;
            outProgram.Ops.push_back(op);
            outNodeReg = dstReg;
            return true;
        }

        if (nt == "BlendByBool" || nt == "BlendByInt" || nt == "SelectPoseByEnum") {
            const bool isBool = (nt == "BlendByBool");
            const std::string& pRef = !node.ParameterName.empty() ? node.ParameterName : node.TargetRef;
            const int32_t pIdx = pRef.empty() ? -1 : outProgram.FindParameterIndex(pRef);
            if (pIdx < 0) {
                return fail("PoseGraph node '" + node.Name + "' (" + nt + ") could not find parameter '" + pRef + "'");
            }
            const auto& paramDef = outProgram.Parameters[static_cast<size_t>(pIdx)];
            if (isBool && paramDef.Type != AnimatorParameterType::Bool) {
                return fail("PoseGraph BlendByBool node '" + node.Name + "' requires a Bool parameter");
            }
            if (!isBool && paramDef.Type != AnimatorParameterType::Int) {
                return fail("PoseGraph " + nt + " node '" + node.Name + "' requires an Int parameter");
            }

            CompiledPoseBranchNode br;
            br.ParameterIndex = pIdx;
            br.ExpectedType = paramDef.Type;
            br.FallbackReg = primaryInReg;
            br.MaxLOD = effectiveMaxLOD;

            int32_t maxCase = isBool ? 1 : -1;
            std::unordered_map<int32_t, uint16_t> caseRegs;
            for (const auto& [pinName, reg] : pinRegs) {
                const int32_t cIdx = ParsePinCaseIndex(pinName);
                if (cIdx >= 0) {
                    caseRegs[cIdx] = reg;
                    maxCase = std::max(maxCase, cIdx);
                }
            }
            for (size_t ci = 0; ci < node.CaseRefs.size(); ++ci) {
                const int32_t cIdx = static_cast<int32_t>(ci);
                maxCase = std::max(maxCase, cIdx);
                if (caseRegs.contains(cIdx) || node.CaseRefs[ci].empty()) continue;

                if (auto cit = cacheNameToSlotIdx.find(node.CaseRefs[ci]); cit != cacheNameToSlotIdx.end()) {
                    const uint16_t tmpReg = ioNextVReg++;
                    CompiledPoseOp uOp;
                    uOp.Kind = CompiledPoseOpKind::UseCachedPose;
                    uOp.DstReg = tmpReg;
                    uOp.SrcRegA = outProgram.CachedPoseSlots[static_cast<size_t>(cit->second)].Reg;
                    uOp.SrcRegB = kInvalidPoseReg;
                    uOp.DataIndex = cit->second;
                    uOp.MaxLOD = effectiveMaxLOD;
                    outProgram.Ops.push_back(uOp);
                    caseRegs[cIdx] = tmpReg;
                } else {
                    int32_t clipIdx = -1;
                    if (!addClipFn(node.CaseRefs[ci], clipIdx, ("PoseGraph branch '" + node.Name + "'").c_str()) || clipIdx < 0) {
                        if (diagnostic && diagnostic->empty()) {
                            *diagnostic = "PoseGraph branch '" + node.Name + "' CaseRef '" + node.CaseRefs[ci] + "' failed to resolve";
                        }
                        return false;
                    }
                    const uint16_t tmpReg = ioNextVReg++;
                    CompiledPoseOp sOp;
                    sOp.Kind = CompiledPoseOpKind::SampleClip;
                    sOp.DstReg = tmpReg;
                    sOp.SrcRegA = kInvalidPoseReg;
                    sOp.SrcRegB = kInvalidPoseReg;
                    sOp.DataIndex = clipIdx;
                    sOp.MaxLOD = effectiveMaxLOD;
                    sOp.Flags = PoseOpFlag_DirectClip;
                    outProgram.Ops.push_back(sOp);
                    caseRegs[cIdx] = tmpReg;
                }
            }

            if (maxCase < 0) {
                return fail("PoseGraph " + nt + " node '" + node.Name + "' requires at least one case input or CaseRef");
            }
            br.CaseInputRegs.assign(static_cast<size_t>(maxCase + 1), primaryInReg);
            for (const auto& [cIdx, reg] : caseRegs) {
                if (cIdx >= 0 && static_cast<size_t>(cIdx) < br.CaseInputRegs.size()) {
                    br.CaseInputRegs[static_cast<size_t>(cIdx)] = reg;
                }
            }
            if (!br.CaseInputRegs.empty()) {
                br.FallbackReg = br.CaseInputRegs[0];
            }

            const int32_t brIdx = static_cast<int32_t>(outProgram.BranchNodes.size());
            outProgram.BranchNodes.push_back(std::move(br));

            const uint16_t dstReg = allocateFreshOut ? ioNextVReg++ : primaryInReg;
            CompiledPoseOp bOp;
            bOp.Kind = isBool
                ? CompiledPoseOpKind::BlendByBool
                : (nt == "SelectPoseByEnum" ? CompiledPoseOpKind::SelectPoseByEnum : CompiledPoseOpKind::BlendByInt);
            bOp.DstReg = dstReg;
            bOp.SrcRegA = primaryInReg;
            bOp.SrcRegB = kInvalidPoseReg;
            bOp.DataIndex = brIdx;
            bOp.MaxLOD = effectiveMaxLOD;
            outProgram.Ops.push_back(bOp);
            outNodeReg = dstReg;
            return true;
        }

        if (nt == "BlendAdditive" || nt == "BlendOverride" ||
            nt == "BlendLayerAdditive" || nt == "BlendLayerOverride") {
            const bool isAdditive = (nt == "BlendAdditive" || nt == "BlendLayerAdditive");
            const uint16_t baseReg = lookupPin({ "Input", "Base", "Pose", "" }, primaryInReg);
            uint16_t overlayReg = lookupPin({ "Overlay", "Blend", "Add", "B" }, kInvalidPoseReg);
            if (overlayReg == kInvalidPoseReg && !node.CaseRefs.empty() && !node.CaseRefs[0].empty()) {
                int32_t clipIdx = -1;
                if (!addClipFn(node.CaseRefs[0], clipIdx, ("PoseGraph overlay '" + node.Name + "'").c_str()) || clipIdx < 0) {
                    return false;
                }
                overlayReg = ioNextVReg++;
                CompiledPoseOp sOp;
                sOp.Kind = CompiledPoseOpKind::SampleClip;
                sOp.DstReg = overlayReg;
                sOp.SrcRegA = kInvalidPoseReg;
                sOp.SrcRegB = kInvalidPoseReg;
                sOp.DataIndex = clipIdx;
                sOp.MaxLOD = effectiveMaxLOD;
                sOp.Flags = PoseOpFlag_DirectClip;
                outProgram.Ops.push_back(sOp);
            }
            if (overlayReg == kInvalidPoseReg) {
                return fail("PoseGraph node '" + node.Name + "' (" + nt + ") requires an Overlay input or CaseRefs[0]");
            }

            CompiledGraphBlendNode gb;
            gb.Mode = isAdditive ? AnimationLayerMode::Additive : AnimationLayerMode::Override;
            gb.MaxLOD = effectiveMaxLOD;
            gb.DefaultWeight = (node.BlendTimeSeconds > 0.0f) ? std::clamp(node.BlendTimeSeconds, 0.0f, 1.0f) : 1.0f;
            if (!node.ParameterName.empty()) {
                gb.WeightParamIndex = outProgram.FindParameterIndex(node.ParameterName);
            }
            if (!node.TargetRef.empty()) {
                if (auto mit = outProgram.MaskLookup.find(node.TargetRef); mit != outProgram.MaskLookup.end()) {
                    gb.MaskIndex = static_cast<int32_t>(mit->second);
                }
            }
            if (isAdditive && rig) {
                gb.ReferencePose.Resize(rig->GetBoneCount());
                gb.ReferencePose.InitFromSkeletonBindPose(*rig);
            }

            const int32_t gbIdx = static_cast<int32_t>(outProgram.GraphBlendNodes.size());
            outProgram.GraphBlendNodes.push_back(std::move(gb));

            const uint16_t dstReg = allocateFreshOut ? ioNextVReg++ : primaryInReg;
            CompiledPoseOp gOp;
            gOp.Kind = isAdditive ? CompiledPoseOpKind::BlendLayerAdditive : CompiledPoseOpKind::BlendLayerOverride;
            gOp.DstReg = dstReg;
            gOp.SrcRegA = baseReg;
            gOp.SrcRegB = overlayReg;
            gOp.DataIndex = gbIdx;
            gOp.MaskIndex = outProgram.GraphBlendNodes[static_cast<size_t>(gbIdx)].MaskIndex;
            gOp.MaxLOD = effectiveMaxLOD;
            gOp.Flags = PoseOpFlag_GraphOverlay;
            outProgram.Ops.push_back(gOp);
            outNodeReg = dstReg;
            return true;
        }

        if (nt == "ApplyLocalBoneOverride" || nt == "LocalBoneOverride") {
            const uint16_t srcReg = lookupPin({ "Input", "Pose", "Base", "" }, primaryInReg);
            const uint16_t dstReg = allocateFreshOut ? ioNextVReg++ : primaryInReg;
            CompiledPoseOp overrideOp;
            overrideOp.Kind = CompiledPoseOpKind::ApplyLocalBoneOverride;
            overrideOp.DstReg = dstReg;
            overrideOp.SrcRegA = srcReg;
            overrideOp.SrcRegB = kInvalidPoseReg;
            overrideOp.DataIndex = static_cast<int32_t>(nodeIdx);
            overrideOp.MaxLOD = effectiveMaxLOD;
            outProgram.Ops.push_back(overrideOp);
            outNodeReg = dstReg;
            return true;
        }

        if (nt == "RuntimeRetarget") {
            const uint16_t srcReg = lookupPin({ "Input", "Pose", "Base", "" }, primaryInReg);
            const uint16_t dstReg = allocateFreshOut ? ioNextVReg++ : primaryInReg;
            CompiledRuntimeRetargetNode rtNode;
            rtNode.Name = node.Name;
            rtNode.TargetRef = node.TargetRef;
            rtNode.MaxLOD = effectiveMaxLOD;
            if (extras) {
                if (auto it = extras->RuntimeRetargetTables.find(node.TargetRef);
                    it != extras->RuntimeRetargetTables.end()) {
                    rtNode.Table = it->second;
                } else if (auto itN = extras->RuntimeRetargetTables.find(node.Name);
                           itN != extras->RuntimeRetargetTables.end()) {
                    rtNode.Table = itN->second;
                }
                if (auto clipIt = extras->RetargetSourceClips.find(node.TargetRef);
                    clipIt != extras->RetargetSourceClips.end()) {
                    rtNode.SourceClip = clipIt->second;
                } else if (auto clipItN = extras->RetargetSourceClips.find(node.Name);
                           clipItN != extras->RetargetSourceClips.end()) {
                    rtNode.SourceClip = clipItN->second;
                }
                if (rtNode.Table && rtNode.Table->GetSourceRig() && rtNode.SourceClip) {
                    rtNode.SourceClip->BuildBoneChannelMap(*rtNode.Table->GetSourceRig(), rtNode.SourceBoneToChannel);
                }
            }
            const int32_t rtIdx = static_cast<int32_t>(outProgram.RuntimeRetargetNodes.size());
            outProgram.RuntimeRetargetNodes.push_back(std::move(rtNode));

            CompiledPoseOp rtOp;
            rtOp.Kind = CompiledPoseOpKind::RuntimeRetarget;
            rtOp.DstReg = dstReg;
            rtOp.SrcRegA = srcReg;
            rtOp.SrcRegB = kInvalidPoseReg;
            rtOp.DataIndex = rtIdx;
            rtOp.MaxLOD = effectiveMaxLOD;
            outProgram.Ops.push_back(rtOp);
            outNodeReg = dstReg;
            return true;
        }

        if (nt == "EvaluateSlot" || nt == "EvaluateSlotAdditive") {
            const uint16_t srcReg = lookupPin({ "Input", "Pose", "Base", "" }, primaryInReg);
            const uint16_t dstReg = allocateFreshOut ? ioNextVReg++ : primaryInReg;

            CompiledSlotNode slotNode;
            slotNode.SlotName = !node.TargetRef.empty()
                ? node.TargetRef
                : (!node.Name.empty() ? node.Name : std::string("DefaultSlot"));
            slotNode.MaxLOD = effectiveMaxLOD;
            slotNode.Mode = (nt == "EvaluateSlotAdditive" ||
                             (!node.CaseRefs.empty() && node.CaseRefs[0] == "Additive"))
                ? AnimationLayerMode::Additive
                : AnimationLayerMode::Override;
            if (!node.ParameterName.empty()) {
                if (auto mit = outProgram.MaskLookup.find(node.ParameterName); mit != outProgram.MaskLookup.end()) {
                    slotNode.MaskIndex = static_cast<int32_t>(mit->second);
                }
            } else if (node.CaseRefs.size() > 1 && !node.CaseRefs[1].empty()) {
                if (auto mit = outProgram.MaskLookup.find(node.CaseRefs[1]); mit != outProgram.MaskLookup.end()) {
                    slotNode.MaskIndex = static_cast<int32_t>(mit->second);
                }
            }

            const int32_t slotIdx = static_cast<int32_t>(outProgram.SlotNodes.size());
            outProgram.SlotNodes.push_back(std::move(slotNode));

            CompiledPoseOp slotOp;
            slotOp.Kind = CompiledPoseOpKind::EvaluateSlot;
            slotOp.DstReg = dstReg;
            slotOp.SrcRegA = srcReg;
            slotOp.SrcRegB = kInvalidPoseReg;
            slotOp.DataIndex = slotIdx;
            slotOp.MaxLOD = effectiveMaxLOD;
            outProgram.Ops.push_back(slotOp);
            outNodeReg = dstReg;
            return true;
        }

        if (nt == "InvokeLinkedLayer" || nt == "InvokeLinkedLayerAdditive") {
            const uint16_t srcReg = lookupPin({ "Input", "Pose", "Base", "" }, primaryInReg);
            const uint16_t dstReg = allocateFreshOut ? ioNextVReg++ : primaryInReg;

            CompiledLinkedLayerSlot slot;
            slot.SlotName = !node.TargetRef.empty()
                ? node.TargetRef
                : (!node.Name.empty() ? node.Name : std::string("DefaultLinkedLayer"));
            slot.InterfaceName = node.CacheName;
            slot.MaxLOD = effectiveMaxLOD;
            slot.Mode = (nt == "InvokeLinkedLayerAdditive" ||
                         (!node.CaseRefs.empty() && node.CaseRefs[0] == "Additive"))
                ? AnimationLayerMode::Additive
                : AnimationLayerMode::Override;
            if (!node.ParameterName.empty()) {
                if (auto mit = outProgram.MaskLookup.find(node.ParameterName); mit != outProgram.MaskLookup.end()) {
                    slot.MaskIndex = static_cast<int32_t>(mit->second);
                }
            } else if (node.CaseRefs.size() > 1 && !node.CaseRefs[1].empty()) {
                if (auto mit = outProgram.MaskLookup.find(node.CaseRefs[1]); mit != outProgram.MaskLookup.end()) {
                    slot.MaskIndex = static_cast<int32_t>(mit->second);
                }
            }
            if (outProgram.SourceDefinition) {
                for (const auto& iface : outProgram.SourceDefinition->LayerInterfaces) {
                    for (const auto& sDef : iface.Slots) {
                        if (sDef.SlotName == slot.SlotName) {
                            if (slot.InterfaceName.empty()) {
                                slot.InterfaceName = !sDef.InterfaceName.empty() ? sDef.InterfaceName : iface.InterfaceName;
                            }
                            slot.ExpectedParameters = sDef.ExpectedParameters;
                            if (sDef.MaxLOD < slot.MaxLOD) {
                                slot.MaxLOD = sDef.MaxLOD;
                            }
                        }
                    }
                }
            }

            uint32_t slotIdx = 0;
            if (auto sit = outProgram.LinkedLayerLookup.find(slot.SlotName); sit != outProgram.LinkedLayerLookup.end()) {
                slotIdx = sit->second;
            } else {
                slotIdx = static_cast<uint32_t>(outProgram.LinkedLayerSlots.size());
                outProgram.LinkedLayerLookup[slot.SlotName] = slotIdx;
                outProgram.LinkedLayerSlots.push_back(std::move(slot));
            }

            CompiledPoseOp linkOp;
            linkOp.Kind = CompiledPoseOpKind::InvokeLinkedLayer;
            linkOp.DstReg = dstReg;
            linkOp.SrcRegA = srcReg;
            linkOp.SrcRegB = kInvalidPoseReg;
            linkOp.DataIndex = static_cast<int32_t>(slotIdx);
            linkOp.MaskIndex = outProgram.LinkedLayerSlots[slotIdx].MaskIndex;
            linkOp.MaxLOD = outProgram.LinkedLayerSlots[slotIdx].MaxLOD;
            outProgram.Ops.push_back(linkOp);
            outNodeReg = dstReg;
            return true;
        }

        if (nt == "RecordPoseHistory" || nt == "PoseHistory") {
            const uint16_t srcReg = lookupPin({ "Input", "Pose", "Base", "" }, primaryInReg);
            const uint16_t dstReg = allocateFreshOut ? ioNextVReg++ : primaryInReg;

            CompiledPoseHistoryNode hNode;
            hNode.Name = node.Name.empty() ? std::string("PoseHistory") : node.Name;
            hNode.MaxHistorySeconds = (node.BlendTimeSeconds > 0.1f) ? node.BlendTimeSeconds : 1.5f;
            hNode.SampleRateHz = 30.0f;
            hNode.MaxLOD = effectiveMaxLOD;
            for (const auto& bName : node.CaseRefs) {
                if (!bName.empty()) hNode.TrackedBones.push_back(bName);
            }
            if (hNode.TrackedBones.empty()) {
                for (const auto& st : outProgram.States) {
                    if (st.NodeType == AnimationNodeType::MotionMatching && st.PoseDatabase) {
                        for (const auto& ch : st.PoseDatabase->GetSchema().Channels) {
                            if (!ch.BoneName.empty()) hNode.TrackedBones.push_back(ch.BoneName);
                        }
                        if (!hNode.TrackedBones.empty()) break;
                    }
                }
            }
            if (hNode.TrackedBones.empty() && rig) {
                for (const char* defBone : { "pelvis", "Hips", "foot_l", "LeftFoot", "foot_r", "RightFoot" }) {
                    if (rig->FindBoneIndex(defBone) >= 0) {
                        hNode.TrackedBones.emplace_back(defBone);
                    }
                }
            }

            const int32_t hIdx = static_cast<int32_t>(outProgram.PoseHistoryNodes.size());
            outProgram.PoseHistoryNodes.push_back(std::move(hNode));

            CompiledPoseOp hOp;
            hOp.Kind = CompiledPoseOpKind::RecordPoseHistory;
            hOp.DstReg = dstReg;
            hOp.SrcRegA = srcReg;
            hOp.SrcRegB = kInvalidPoseReg;
            hOp.DataIndex = hIdx;
            hOp.MaxLOD = effectiveMaxLOD;
            outProgram.Ops.push_back(hOp);
            outNodeReg = dstReg;
            return true;
        }

        if (nt == "SelectByChooser" || nt == "ChooserTable") {
            const uint16_t srcReg = lookupPin({ "Input", "Pose", "Base", "" }, primaryInReg);
            const uint16_t dstReg = allocateFreshOut ? ioNextVReg++ : primaryInReg;

            CompiledChooserNode cNode;
            cNode.Name = node.Name.empty() ? std::string("SelectByChooser") : node.Name;
            cNode.MaxLOD = effectiveMaxLOD;
            if (extras) {
                if (auto it = extras->ChooserTables.find(node.TargetRef); it != extras->ChooserTables.end()) {
                    cNode.Table = it->second;
                } else if (auto it2 = extras->ChooserTables.find(node.Name); it2 != extras->ChooserTables.end()) {
                    cNode.Table = it2->second;
                }
            }
            if (cNode.Table) {
                const auto& refs = cNode.Table->GetAssetTable();
                cNode.BoundDatabases.resize(refs.size());
                cNode.BoundDatabaseClipMaps.resize(refs.size());
                cNode.BoundClipIndices.assign(refs.size(), -1);
                for (size_t i = 0; i < refs.size(); ++i) {
                    if (extras) {
                        if (auto dbIt = extras->PoseSearchDatabases.find(refs[i]); dbIt != extras->PoseSearchDatabases.end()) {
                            cNode.BoundDatabases[i] = dbIt->second;
                            if (dbIt->second) {
                                const auto& dbClipRefs = dbIt->second->GetClipRefs();
                                auto& clipMap = cNode.BoundDatabaseClipMaps[i];
                                clipMap.reserve(dbClipRefs.size());
                                for (const auto& dbClipRef : dbClipRefs) {
                                    int32_t dbClipIdx = -1;
                                    addClipFn(dbClipRef, dbClipIdx, ("Chooser '" + cNode.Name + "' PoseDB clip").c_str());
                                    clipMap.push_back(dbClipIdx);
                                }
                            }
                        }
                    }
                    int32_t cIdx = -1;
                    for (size_t ci = 0; ci < outProgram.Clips.size(); ++ci) {
                        if (outProgram.Clips[ci].Reference == refs[i] ||
                            (outProgram.Clips[ci].Clip && outProgram.Clips[ci].Clip->GetName() == refs[i])) {
                            cIdx = static_cast<int32_t>(ci);
                            break;
                        }
                    }
                    if (cIdx < 0 && !cNode.BoundDatabases[i] && !refs[i].empty()) {
                        const bool isKnownChooser = (extras && extras->ChooserTables.contains(refs[i]));
                        if (!isKnownChooser) {
                            const std::string prevDiag = diagnostic ? *diagnostic : std::string();
                            if (!addClipFn(refs[i], cIdx, ("Chooser '" + cNode.Name + "' clip").c_str())) {
                                cIdx = -1;
                                if (diagnostic) *diagnostic = prevDiag;
                            }
                        }
                    }
                    cNode.BoundClipIndices[i] = cIdx;
                }
            }

            const int32_t cIdx = static_cast<int32_t>(outProgram.ChooserNodes.size());
            outProgram.ChooserNodes.push_back(std::move(cNode));

            CompiledPoseOp cOp;
            cOp.Kind = CompiledPoseOpKind::SelectByChooser;
            cOp.DstReg = dstReg;
            cOp.SrcRegA = srcReg;
            cOp.SrcRegB = kInvalidPoseReg;
            cOp.DataIndex = cIdx;
            cOp.MaxLOD = effectiveMaxLOD;
            outProgram.Ops.push_back(cOp);
            outNodeReg = dstReg;
            return true;
        }

        if (nt == "ExecuteRigGraph" || nt == "RigGraph") {
            if (!rig) {
                return fail("ExecuteRigGraph node '" + node.Name + "' requires a valid rig");
            }
            const std::shared_ptr<const RigGraphProgram>* foundRig = nullptr;
            if (extras) {
                if (auto it = extras->RigGraphs.find(node.TargetRef); it != extras->RigGraphs.end() && it->second) {
                    foundRig = &it->second;
                } else if (auto itName = extras->RigGraphs.find(node.Name); itName != extras->RigGraphs.end() && itName->second) {
                    foundRig = &itName->second;
                } else if (auto itCache = extras->RigGraphs.find(node.CacheName); itCache != extras->RigGraphs.end() && itCache->second) {
                    foundRig = &itCache->second;
                }
            }
            if (!foundRig || !(*foundRig)) {
                return fail("ExecuteRigGraph node '" + node.Name + "' missing RigGraphProgram '" + node.TargetRef + "' in compile extras");
            }
            const auto& rg = *foundRig;
            for (const auto& rgOp : rg->Ops) {
                if (!rgOp.TargetName.empty() &&
                    (rgOp.OpCode == RigGraphOpCode::CurveEval ||
                     rgOp.OpCode == RigGraphOpCode::WriteCurve ||
                     rgOp.OpCode == RigGraphOpCode::CorrectivePoseDriver)) {
                    if (outProgram.CurveLookup.find(rgOp.TargetName) == outProgram.CurveLookup.end()) {
                        const uint32_t cIdx = static_cast<uint32_t>(outProgram.CurveNames.size());
                        outProgram.CurveLookup.emplace(rgOp.TargetName, cIdx);
                        outProgram.CurveNames.push_back(rgOp.TargetName);
                    }
                }
            }
            const uint16_t srcReg = lookupPin({ "Input", "Pose", "Base", "" }, primaryInReg);
            const uint16_t dstReg = allocateFreshOut ? ioNextVReg++ : primaryInReg;
            const int32_t rgIdx = static_cast<int32_t>(outProgram.RigGraphs.size());
            outProgram.RigGraphs.push_back(rg);

            CompiledPoseOp rgPoseOp;
            rgPoseOp.Kind = CompiledPoseOpKind::ExecuteRigGraph;
            rgPoseOp.DstReg = dstReg;
            rgPoseOp.SrcRegA = srcReg;
            rgPoseOp.SrcRegB = kInvalidPoseReg;
            rgPoseOp.DataIndex = rgIdx;
            rgPoseOp.MaxLOD = effectiveMaxLOD;
            outProgram.Ops.push_back(rgPoseOp);
            outNodeReg = dstReg;
            return true;
        }

        auto mapInlineProcedural = [&](CompiledPoseOpKind& outKind, uint32_t& outMaskBit) -> bool {
            if (nt == "ApplyOffsetRootBone" || nt == "OffsetRootBone") {
                outKind = CompiledPoseOpKind::ApplyOffsetRootBone;
                outMaskBit = InlineProc_OffsetRootBone;
                return true;
            }
            if (nt == "ApplyLocomotionWarping" || nt == "LocomotionWarping") {
                outKind = CompiledPoseOpKind::ApplyLocomotionWarping;
                outMaskBit = InlineProc_LocomotionWarping;
                return true;
            }
            if (nt == "ApplyFootIK" || nt == "FootIK") {
                outKind = CompiledPoseOpKind::ApplyFootIK;
                outMaskBit = InlineProc_FootIK;
                return true;
            }
            if (nt == "ApplyLookAtIK" || nt == "LookAtIK") {
                outKind = CompiledPoseOpKind::ApplyLookAtIK;
                outMaskBit = InlineProc_LookAtIK;
                return true;
            }
            if (nt == "ApplyHandIK" || nt == "HandIK") {
                outKind = CompiledPoseOpKind::ApplyHandIK;
                outMaskBit = InlineProc_HandIK;
                return true;
            }
            if (nt == "ApplyChainIK" || nt == "ChainIK") {
                outKind = CompiledPoseOpKind::ApplyChainIK;
                outMaskBit = InlineProc_ChainIK;
                return true;
            }
            if (nt == "ApplySpringBones" || nt == "SpringBones") {
                outKind = CompiledPoseOpKind::ApplySpringBones;
                outMaskBit = InlineProc_SpringBones;
                return true;
            }
            return false;
        };

        CompiledPoseOpKind procKind{};
        uint32_t procMaskBit = 0u;
        if (mapInlineProcedural(procKind, procMaskBit)) {
            const uint16_t srcReg = lookupPin({ "Input", "Pose", "Base", "" }, primaryInReg);
            const uint16_t dstReg = allocateFreshOut ? ioNextVReg++ : primaryInReg;
            outProgram.InlineProceduralMask |= procMaskBit;
            CompiledPoseOp procOp;
            procOp.Kind = procKind;
            procOp.DstReg = dstReg;
            procOp.SrcRegA = srcReg;
            procOp.SrcRegB = kInvalidPoseReg;
            procOp.DataIndex = static_cast<int32_t>(nodeIdx);
            procOp.MaxLOD = effectiveMaxLOD;
            outProgram.Ops.push_back(procOp);
            outNodeReg = dstReg;
            return true;
        }

        return fail("Unsupported PoseGraph node type '" + nt + "' on node '" + node.Name + "'");
    }

    bool CompilePoseGraphSection(
        const AnimatorControllerDefinition& definition,
        const std::shared_ptr<const Skeleton>& rig,
        const ControllerCompileExtras* extras,
        const std::function<bool(const std::string&, int32_t&, const char*)>& addClipFn,
        uint16_t& ioAccReg,
        uint16_t& ioNextVReg,
        CompiledControllerProgram& outProgram,
        std::string* diagnostic) {

        std::unordered_map<std::string, int32_t> cacheNameToSlotIdx;
        if (definition.PoseGraphNodes.empty()) {
            return true;
        }

        if (definition.PoseGraphLinks.empty()) {
            for (size_t nIdx = 0; nIdx < definition.PoseGraphNodes.size(); ++nIdx) {
                const auto& node = definition.PoseGraphNodes[nIdx];
                const size_t opBefore = outProgram.Ops.size();
                uint16_t unusedOut = ioAccReg;
                std::unordered_map<std::string, uint16_t> emptyPins;
                if (!CompileSinglePoseGraphNode(
                        node, nIdx, node.MaxLOD, ioAccReg, emptyPins,
                        rig, extras, addClipFn, cacheNameToSlotIdx,
                        ioNextVReg, false, unusedOut, outProgram, diagnostic)) {
                    return false;
                }
                if (outProgram.PoseOpSourceNodeIds.size() < outProgram.Ops.size()) {
                    outProgram.PoseOpSourceNodeIds.resize(outProgram.Ops.size());
                }
                for (size_t oi = opBefore; oi < outProgram.Ops.size(); ++oi) {
                    outProgram.PoseOpSourceNodeIds[oi] = node.Id;
                }
                outProgram.PoseNodeToOpIndex[node.Id] = (outProgram.Ops.size() > opBefore)
                    ? static_cast<int32_t>(outProgram.Ops.size() - 1)
                    : -1;
                ioAccReg = unusedOut;
            }
            return true;
        }

        const size_t nodeCount = definition.PoseGraphNodes.size();
        std::unordered_map<AnimationId, size_t> idToIndex;
        idToIndex.reserve(nodeCount);
        for (size_t i = 0; i < nodeCount; ++i) {
            idToIndex[definition.PoseGraphNodes[i].Id] = i;
        }

        std::vector<std::vector<size_t>> adj(nodeCount);
        std::vector<uint32_t> inDegree(nodeCount, 0u);
        std::vector<std::vector<std::pair<std::string, size_t>>> incoming(nodeCount);

        for (const auto& link : definition.PoseGraphLinks) {
            auto itFrom = idToIndex.find(link.FromNodeId);
            auto itTo = idToIndex.find(link.ToNodeId);
            if (itFrom == idToIndex.end() || itTo == idToIndex.end()) {
                if (diagnostic) *diagnostic = "PoseGraphLink '" + link.Id + "' references unknown node";
                return false;
            }
            adj[itFrom->second].push_back(itTo->second);
            incoming[itTo->second].emplace_back(link.InputPin, itFrom->second);
            ++inDegree[itTo->second];
        }

        std::queue<size_t> q;
        for (size_t i = 0; i < nodeCount; ++i) {
            if (inDegree[i] == 0u) q.push(i);
        }
        std::vector<size_t> topoOrder;
        topoOrder.reserve(nodeCount);
        while (!q.empty()) {
            const size_t u = q.front();
            q.pop();
            topoOrder.push_back(u);
            for (size_t v : adj[u]) {
                if (--inDegree[v] == 0u) q.push(v);
            }
        }
        if (topoOrder.size() != nodeCount) {
            if (diagnostic) *diagnostic = "PoseGraph contains a cycle";
            return false;
        }

        std::vector<uint8_t> effectiveMaxLOD(nodeCount, 255u);
        for (size_t i = 0; i < nodeCount; ++i) {
            effectiveMaxLOD[i] = definition.PoseGraphNodes[i].MaxLOD;
        }
        for (auto it = topoOrder.rbegin(); it != topoOrder.rend(); ++it) {
            const size_t u = *it;
            if (adj[u].empty()) continue;
            uint8_t maxConsumerLOD = 0u;
            for (size_t v : adj[u]) {
                maxConsumerLOD = std::max(maxConsumerLOD, effectiveMaxLOD[v]);
            }
            effectiveMaxLOD[u] = std::min(effectiveMaxLOD[u], maxConsumerLOD);
        }

        std::vector<uint16_t> nodeOutReg(nodeCount, ioAccReg);
        size_t outputNodeIdx = SIZE_MAX;

        for (size_t u : topoOrder) {
            const auto& node = definition.PoseGraphNodes[u];
            std::unordered_map<std::string, uint16_t> pinRegs;
            for (const auto& [pinName, fromIdx] : incoming[u]) {
                pinRegs[pinName] = nodeOutReg[fromIdx];
            }
            uint16_t defaultInReg = ioAccReg;
            if (!incoming[u].empty()) {
                defaultInReg = nodeOutReg[incoming[u].front().second];
            }

            const size_t opBefore = outProgram.Ops.size();
            uint16_t outReg = ioAccReg;
            if (!CompileSinglePoseGraphNode(
                    node, u, effectiveMaxLOD[u], defaultInReg, pinRegs,
                    rig, extras, addClipFn, cacheNameToSlotIdx,
                    ioNextVReg, true, outReg, outProgram, diagnostic)) {
                return false;
            }
            if (outProgram.PoseOpSourceNodeIds.size() < outProgram.Ops.size()) {
                outProgram.PoseOpSourceNodeIds.resize(outProgram.Ops.size());
            }
            for (size_t oi = opBefore; oi < outProgram.Ops.size(); ++oi) {
                outProgram.PoseOpSourceNodeIds[oi] = node.Id;
            }
            outProgram.PoseNodeToOpIndex[node.Id] = (outProgram.Ops.size() > opBefore)
                ? static_cast<int32_t>(outProgram.Ops.size() - 1)
                : -1;
            nodeOutReg[u] = outReg;
            if (node.NodeType == "OutputPose") {
                outputNodeIdx = u;
            }
        }

        ioAccReg = (outputNodeIdx != SIZE_MAX) ? nodeOutReg[outputNodeIdx] : nodeOutReg[topoOrder.back()];
        return true;
    }

} // namespace

    // =========================================================================
    // PoseEvalScratch & CompiledControllerProgram
    // =========================================================================

    PoseEvalScratch::~PoseEvalScratch() {
        if (TrackedMemoryBytes > 0) {
            MemoryTelemetryRegistry::Get().RecordFree(MemoryDomain::AnimationScratch, TrackedMemoryBytes);
            TrackedMemoryBytes = 0;
        }
    }

    PoseEvalScratch::PoseEvalScratch(const PoseEvalScratch& other)
        : Registers(other.Registers),
          BlendPoses(other.BlendPoses),
          BlendCurves(other.BlendCurves),
          ScratchGlobals(other.ScratchGlobals),
          ActiveOps(other.ActiveOps),
          RigScratch(other.RigScratch),
          LastActiveOpCount(other.LastActiveOpCount),
          LastPrunedOpCount(other.LastPrunedOpCount),
          TrackedMemoryBytes(0) {
        TrackedMemoryBytes = GetMemoryUsageBytes();
        if (TrackedMemoryBytes > 0) {
            MemoryTelemetryRegistry::Get().RecordAlloc(MemoryDomain::AnimationScratch, TrackedMemoryBytes);
        }
    }

    PoseEvalScratch& PoseEvalScratch::operator=(const PoseEvalScratch& other) {
        if (this == &other) return *this;
        if (TrackedMemoryBytes > 0) {
            MemoryTelemetryRegistry::Get().RecordFree(MemoryDomain::AnimationScratch, TrackedMemoryBytes);
            TrackedMemoryBytes = 0;
        }
        Registers = other.Registers;
        BlendPoses = other.BlendPoses;
        BlendCurves = other.BlendCurves;
        ScratchGlobals = other.ScratchGlobals;
        ActiveOps = other.ActiveOps;
        RigScratch = other.RigScratch;
        LastActiveOpCount = other.LastActiveOpCount;
        LastPrunedOpCount = other.LastPrunedOpCount;
        TrackedMemoryBytes = GetMemoryUsageBytes();
        if (TrackedMemoryBytes > 0) {
            MemoryTelemetryRegistry::Get().RecordAlloc(MemoryDomain::AnimationScratch, TrackedMemoryBytes);
        }
        return *this;
    }

    PoseEvalScratch::PoseEvalScratch(PoseEvalScratch&& other) noexcept
        : Registers(std::move(other.Registers)),
          BlendPoses(std::move(other.BlendPoses)),
          BlendCurves(std::move(other.BlendCurves)),
          ScratchGlobals(std::move(other.ScratchGlobals)),
          ActiveOps(std::move(other.ActiveOps)),
          RigScratch(std::move(other.RigScratch)),
          LastActiveOpCount(other.LastActiveOpCount),
          LastPrunedOpCount(other.LastPrunedOpCount),
          TrackedMemoryBytes(other.TrackedMemoryBytes) {
        other.TrackedMemoryBytes = 0;
    }

    PoseEvalScratch& PoseEvalScratch::operator=(PoseEvalScratch&& other) noexcept {
        if (this == &other) return *this;
        if (TrackedMemoryBytes > 0) {
            MemoryTelemetryRegistry::Get().RecordFree(MemoryDomain::AnimationScratch, TrackedMemoryBytes);
        }
        Registers = std::move(other.Registers);
        BlendPoses = std::move(other.BlendPoses);
        BlendCurves = std::move(other.BlendCurves);
        ScratchGlobals = std::move(other.ScratchGlobals);
        ActiveOps = std::move(other.ActiveOps);
        RigScratch = std::move(other.RigScratch);
        LastActiveOpCount = other.LastActiveOpCount;
        LastPrunedOpCount = other.LastPrunedOpCount;
        TrackedMemoryBytes = other.TrackedMemoryBytes;
        other.TrackedMemoryBytes = 0;
        return *this;
    }

    uint64_t PoseEvalScratch::GetMemoryUsageBytes() const noexcept {
        uint64_t bytes = static_cast<uint64_t>(Registers.capacity()) * sizeof(PoseRegister);
        for (const auto& reg : Registers) {
            bytes += static_cast<uint64_t>(reg.Pose.GetBoneCount()) * 48ull;
            bytes += static_cast<uint64_t>(reg.Curves.capacity()) * sizeof(float);
        }
        for (const auto& pose : BlendPoses) {
            bytes += static_cast<uint64_t>(pose.GetBoneCount()) * 48ull;
        }
        for (const auto& curves : BlendCurves) {
            bytes += static_cast<uint64_t>(curves.capacity()) * sizeof(float);
        }
        bytes += static_cast<uint64_t>(ScratchGlobals.capacity()) * sizeof(glm::mat4);
        bytes += static_cast<uint64_t>(ActiveOps.capacity()) * sizeof(uint8_t);
        bytes += RigScratch.GetMemoryUsageBytes();
        return bytes;
    }

    void PoseEvalScratch::EnsureCapacity(uint32_t regCount, uint32_t boneCount, uint32_t curveCount, size_t opCount) {
        const uint32_t neededRegs = std::max<uint32_t>(1u, regCount);
        if (Registers.size() < neededRegs) {
            Registers.resize(neededRegs);
        }
        for (size_t i = 0; i < neededRegs; ++i) {
            if (Registers[i].Pose.GetBoneCount() != boneCount) {
                Registers[i].Pose.Resize(boneCount);
            }
            Registers[i].Curves.resize(curveCount, 0.0f);
        }
        for (size_t i = 0; i < BlendPoses.size(); ++i) {
            if (BlendPoses[i].GetBoneCount() != boneCount) {
                BlendPoses[i].Resize(boneCount);
            }
            BlendCurves[i].resize(curveCount, 0.0f);
        }
        if (BlendStackMirrorPose.GetBoneCount() != boneCount) {
            BlendStackMirrorPose.Resize(boneCount);
        }
        ScratchGlobals.resize(boneCount, glm::mat4(1.0f));
        ActiveOps.resize(opCount, 0);
        RigScratch.EnsureCapacity(std::max<uint32_t>(1u, regCount), boneCount);

        const uint64_t updatedBytes = GetMemoryUsageBytes();
        if (updatedBytes != TrackedMemoryBytes) {
            auto& memReg = MemoryTelemetryRegistry::Get();
            if (TrackedMemoryBytes > 0) {
                memReg.RecordFree(MemoryDomain::AnimationScratch, TrackedMemoryBytes);
            }
            if (updatedBytes > 0) {
                memReg.RecordAlloc(MemoryDomain::AnimationScratch, updatedBytes);
            }
            TrackedMemoryBytes = updatedBytes;
        }
    }

    int32_t CompiledControllerProgram::FindParameterIndex(const std::string& nameOrId) const {
        auto it = ParameterLookup.find(nameOrId);
        return it == ParameterLookup.end() ? -1 : static_cast<int32_t>(it->second);
    }

    int32_t CompiledControllerProgram::FindStateIndex(const std::string& nameOrId) const {
        auto it = StateLookup.find(nameOrId);
        return it == StateLookup.end() ? -1 : static_cast<int32_t>(it->second);
    }

    int32_t CompiledControllerProgram::FindActionIndex(const std::string& nameOrId) const {
        auto it = ActionLookup.find(nameOrId);
        return it == ActionLookup.end() ? -1 : static_cast<int32_t>(it->second);
    }

    int32_t CompiledControllerProgram::FindCurveIndex(const std::string& name) const {
        auto it = CurveLookup.find(name);
        return it == CurveLookup.end() ? -1 : static_cast<int32_t>(it->second);
    }

    int32_t CompiledControllerProgram::FindLinkedLayerSlotIndex(const std::string& slotName) const {
        auto it = LinkedLayerLookup.find(slotName);
        return it == LinkedLayerLookup.end() ? -1 : static_cast<int32_t>(it->second);
    }

    std::shared_ptr<const CompiledControllerProgram> CompiledControllerProgram::Compile(
        const AnimatorControllerDefinition& definition,
        std::shared_ptr<const Skeleton> rig,
        const std::unordered_map<std::string, std::shared_ptr<const AnimationClip>>& resolvedClips,
        std::string* diagnostic,
        const ControllerCompileExtras* extras) {

        auto fail = [&](const std::string& msg) -> std::shared_ptr<const CompiledControllerProgram> {
            if (diagnostic) *diagnostic = msg;
            return nullptr;
        };
        if (diagnostic) diagnostic->clear();

        std::vector<std::string> errors;
        if (!definition.Validate(&errors)) {
            return fail(errors.empty() ? "Controller definition validation failed" : errors.front());
        }
        if (!rig || !rig->IsValid() || rig->GetBoneCount() == 0 || rig->GetBoneCount() > MaxSupportedJoints) {
            return fail("A valid compatible rig (1..1024 joints) is required to compile controller");
        }

        const std::string sig = SkeletonDefinition::ComputeSignature(rig->GetBones());
        if (!definition.CompatibilitySignature.empty() && definition.CompatibilitySignature != sig) {
            return fail("Controller/rig compatibility signature mismatch");
        }

        auto prog = std::make_shared<CompiledControllerProgram>();
        prog->Id = definition.Id;
        prog->Name = definition.Name;
        prog->SemanticRevision = definition.ComputeSemanticHash();
        prog->RigSignature = sig;
        prog->ImplementsInterfaceName = definition.ImplementsInterfaceName;
        prog->Rig = rig;
        prog->SourceDefinition = std::make_shared<const AnimatorControllerDefinition>(definition);

        if (!rig->BuildEvaluationOrder(prog->EvalOrder, &errors)) {
            return fail(errors.empty() ? "Skeleton evaluation topology error" : errors.front());
        }

        const size_t boneCount = rig->GetBoneCount();
        prog->BindPoseTransforms.resize(boneCount);
        for (size_t i = 0; i < boneCount; ++i) {
            const Bone& b = rig->GetBones()[i];
            if (!b.GetBindTransform(prog->BindPoseTransforms[i])) {
                prog->BindPoseTransforms[i] = BoneTransform::FromMatrix(b.LocalTransform);
            }
        }

        // Helper to pool and pre-bind unique clips.
        std::unordered_map<std::string, int32_t> clipRefToIndex;
        auto addClipEntry = [&](const std::string& ref, int32_t& outIdx, const char* context) -> bool {
            outIdx = -1;
            if (ref.empty()) return true;
            if (auto it = clipRefToIndex.find(ref); it != clipRefToIndex.end()) {
                outIdx = it->second;
                return true;
            }
            auto resolvedIt = resolvedClips.find(ref);
            if (resolvedIt == resolvedClips.end() || !resolvedIt->second) {
                if (diagnostic) *diagnostic = std::string(context) + ": missing resolved clip '" + ref + "'";
                return false;
            }
            const auto& clip = resolvedIt->second;
            std::vector<std::string> clipErrs;
            if (!clip->Validate(rig.get(), &clipErrs)) {
                if (diagnostic) *diagnostic = std::string(context) + ": " + (clipErrs.empty() ? "invalid clip" : clipErrs.front());
                return false;
            }

            CompiledClipEntry entry;
            entry.Reference = ref;
            entry.Clip = clip;
            clip->BuildBoneChannelMap(*rig, entry.BoneToChannel);

            const auto& events = clip->GetEvents();
            entry.SortedEventIndices.resize(events.size());
            for (size_t i = 0; i < events.size(); ++i) entry.SortedEventIndices[i] = i;
            std::stable_sort(entry.SortedEventIndices.begin(), entry.SortedEventIndices.end(),
                [&](size_t a, size_t b) { return events[a].Time < events[b].Time; });

            const auto& rm = clip->GetRootMotion();
            if (rm.Mode == RootMotionMode::RootBone) {
                entry.LocomotionBoneIndex = 0;
            } else if (rm.Mode == RootMotionMode::LocomotionBone && !rm.LocomotionBone.empty()) {
                entry.LocomotionBoneIndex = rig->FindBoneIndex(rm.LocomotionBone);
            }
            if (entry.LocomotionBoneIndex >= 0 && static_cast<size_t>(entry.LocomotionBoneIndex) < boneCount) {
                entry.LocomotionBindTransform = prog->BindPoseTransforms[static_cast<size_t>(entry.LocomotionBoneIndex)];
                if (entry.LocomotionBoneIndex > 0) {
                    std::vector<int> chain;
                    int cur = rig->GetBones()[static_cast<size_t>(entry.LocomotionBoneIndex)].ParentID;
                    while (cur >= 0 && static_cast<size_t>(cur) < boneCount && chain.size() < boneCount) {
                        chain.push_back(cur);
                        cur = rig->GetBones()[static_cast<size_t>(cur)].ParentID;
                    }
                    glm::mat4 parentGlobal(1.0f);
                    for (auto it = chain.rbegin(); it != chain.rend(); ++it) {
                        const auto& bt = prog->BindPoseTransforms[static_cast<size_t>(*it)];
                        parentGlobal = parentGlobal * bt.ToMatrix();
                    }
                    entry.LocomotionParentBindGlobal = parentGlobal;
                    const float det = glm::determinant(glm::mat3(parentGlobal));
                    entry.LocomotionParentBindGlobalInv = (std::abs(det) > 1e-12f)
                        ? glm::inverse(parentGlobal)
                        : glm::mat4(1.0f);
                    glm::vec3 c0(parentGlobal[0]), c1(parentGlobal[1]), c2(parentGlobal[2]);
                    const float l0 = glm::length(c0), l1 = glm::length(c1), l2 = glm::length(c2);
                    if (l0 > 1e-6f) c0 /= l0;
                    if (l1 > 1e-6f) c1 /= l1;
                    if (l2 > 1e-6f) c2 /= l2;
                    entry.LocomotionParentBindRot = glm::normalize(glm::quat_cast(glm::mat3(c0, c1, c2)));
                }
            }

            outIdx = static_cast<int32_t>(prog->Clips.size());
            clipRefToIndex.emplace(ref, outIdx);
            prog->Clips.push_back(std::move(entry));
            return true;
        };

        // Compile typed parameters.
        for (const auto& param : definition.Parameters) {
            CompiledParameter cp;
            cp.Id = param.Id;
            cp.Name = param.Name;
            cp.NameHash = ChooserHashString(cp.Name);
            cp.Type = param.Type;
            cp.Default = param.Default;
            cp.DampingSeconds = param.DampingSeconds;
            switch (param.Type) {
                case AnimatorParameterType::Float: cp.TypedSlotIndex = prog->FloatCount++; break;
                case AnimatorParameterType::Int: cp.TypedSlotIndex = prog->IntCount++; break;
                case AnimatorParameterType::Bool: cp.TypedSlotIndex = prog->BoolCount++; break;
                case AnimatorParameterType::Trigger: cp.TypedSlotIndex = prog->TriggerCount++; break;
            }
            const uint32_t pIdx = static_cast<uint32_t>(prog->Parameters.size());
            prog->ParameterLookup[cp.Id] = pIdx;
            prog->ParameterLookup[cp.Name] = pIdx;
            prog->Parameters.push_back(std::move(cp));
        }

        // Flatten M59 SubStateMachines, StateAliases, and Conduits before compiling flat PoseVM tables.
        FlattenedControllerGraph flatGraph;
        std::string flatError;
        if (!FlattenControllerHierarchy(definition, flatGraph, &flatError)) {
            return fail(flatError.empty() ? "Failed flattening controller hierarchy" : flatError);
        }

        // Compile states & blend nodes.
        for (const auto& s : definition.States) {
            CompiledState cs;
            cs.Id = s.Id;
            cs.Name = s.Name;
            cs.NodeType = s.NodeType;
            cs.MotionAssetRef = s.MotionAssetRef;
            cs.SpeedMultiplier = s.SpeedMultiplier;
            cs.Loop = s.Loop;
            cs.StartTime = std::max(0.0f, s.StartTime);
            cs.GraphPosition = s.GraphPosition;
            cs.SyncGroupName = s.SyncGroupName;
            cs.SyncRole = s.SyncRole;
            cs.DistanceMatchingMode = s.DistanceMatchingMode;
            cs.DistanceMatchCurveName = s.DistanceMatchCurveName;
            cs.DistanceMatchMinPlayRate = s.DistanceMatchMinPlayRate;
            cs.DistanceMatchMaxPlayRate = s.DistanceMatchMaxPlayRate;
            if (cs.DistanceMatchingMode != DistanceMatchMode::None) {
                if (cs.DistanceMatchCurveName.empty()) {
                    return fail("State '" + s.Name + "' requires a non-empty DistanceMatchCurveName");
                }
                cs.DistanceMatchParamIndex = prog->FindParameterIndex(s.DistanceMatchParameter);
                if (cs.DistanceMatchParamIndex < 0) {
                    return fail("State '" + s.Name + "' DistanceMatchParameter '" + s.DistanceMatchParameter + "' not found");
                }
                if (prog->Parameters[static_cast<size_t>(cs.DistanceMatchParamIndex)].Type != AnimatorParameterType::Float) {
                    return fail("State '" + s.Name + "' DistanceMatchParameter '" + s.DistanceMatchParameter + "' must be Float");
                }
            }
            if (auto hpIt = flatGraph.StateHierarchyPaths.find(s.Id); hpIt != flatGraph.StateHierarchyPaths.end()) {
                cs.HierarchyPath = hpIt->second;
            }
            if (!s.BlendParameterX.empty()) cs.BlendParamXIndex = prog->FindParameterIndex(s.BlendParameterX);
            if (!s.BlendParameterY.empty()) cs.BlendParamYIndex = prog->FindParameterIndex(s.BlendParameterY);

            if (s.NodeType == AnimationNodeType::Clip) {
                if (!addClipEntry(s.MotionAssetRef, cs.ClipIndex, ("State '" + s.Name + "'").c_str()) || cs.ClipIndex < 0) {
                    if (diagnostic && diagnostic->empty()) *diagnostic = "State '" + s.Name + "' requires a motion clip";
                    return nullptr;
                }
            } else if (s.NodeType == AnimationNodeType::BlendSpace1D) {
                if (s.BlendPoints.empty()) return fail("BlendSpace1D state '" + s.Name + "' requires clip samples");
                auto b1d = std::make_shared<BlendSpace1D>(s.Name);
                auto sortedPoints = s.BlendPoints;
                std::sort(sortedPoints.begin(), sortedPoints.end(), [](const BlendClipDefinition& a, const BlendClipDefinition& b) {
                    return a.Value < b.Value;
                });
                float prev = -std::numeric_limits<float>::infinity();
                for (const auto& pt : sortedPoints) {
                    if (!std::isfinite(pt.Value) || pt.Value <= prev) {
                        return fail("Invalid or duplicate 1D sample coordinate in state '" + s.Name + "'");
                    }
                    prev = pt.Value;
                    int32_t clipIdx = -1;
                    if (!addClipEntry(pt.ClipRef, clipIdx, ("State '" + s.Name + "' 1D point").c_str()) || clipIdx < 0) {
                        return nullptr;
                    }
                    // Safe immutable runtime view into shared clip for BlendSpace1D API compatibility.
                    b1d->AddPoint(pt.Value, std::const_pointer_cast<AnimationClip>(prog->Clips[static_cast<size_t>(clipIdx)].Clip));
                    cs.PointClipIndices.push_back(clipIdx);
                    cs.PointSyncRoles.push_back(pt.SyncRole);
                }
                cs.Blend1D = std::move(b1d);
            } else if (s.NodeType == AnimationNodeType::BlendSpace2D) {
                if (s.BlendPoints.empty()) return fail("BlendSpace2D state '" + s.Name + "' requires clip samples");
                auto b2d = std::make_shared<BlendSpace2D>(s.Name);
                for (const auto& pt : s.BlendPoints) {
                    int32_t clipIdx = -1;
                    if (!addClipEntry(pt.ClipRef, clipIdx, ("State '" + s.Name + "' 2D point").c_str()) || clipIdx < 0) {
                        return nullptr;
                    }
                    std::string b2Err;
                    if (!b2d->AddPoint(pt.Position, prog->Clips[static_cast<size_t>(clipIdx)].Clip, pt.Id, &b2Err)) {
                        return fail("BlendSpace2D '" + s.Name + "': " + b2Err);
                    }
                    cs.PointClipIndices.push_back(clipIdx);
                    cs.PointSyncRoles.push_back(pt.SyncRole);
                }
                cs.Blend2D = std::move(b2d);
            } else if (s.NodeType == AnimationNodeType::MotionMatching) {
                if (extras) {
                    if (auto dbIt = extras->PoseSearchDatabases.find(s.MotionAssetRef);
                        dbIt != extras->PoseSearchDatabases.end()) {
                        cs.PoseDatabase = dbIt->second;
                    } else if (auto dbItName = extras->PoseSearchDatabases.find(s.Name);
                               dbItName != extras->PoseSearchDatabases.end()) {
                        cs.PoseDatabase = dbItName->second;
                    }
                }
                if (cs.PoseDatabase) {
                    cs.PoseDbMirrorTable = cs.PoseDatabase->GetRuntimeMirrorTable();
                    cs.MotionMatchInertializeSeconds = cs.PoseDatabase->GetInertializeDuration();
                    cs.MotionMatchBlendSeconds = cs.PoseDatabase->GetInertializeDuration();
                    const auto& dbClips = cs.PoseDatabase->GetClipRefs();
                    cs.PoseDbClipToProgramClip.reserve(dbClips.size());
                    for (const auto& cRef : dbClips) {
                        int32_t cIdx = -1;
                        if (!addClipEntry(cRef, cIdx, ("State '" + s.Name + "' PoseDB").c_str())) {
                            cIdx = -1;
                        }
                        cs.PoseDbClipToProgramClip.push_back(cIdx);
                        if (cs.FallbackClipIndex < 0 && cIdx >= 0) {
                            cs.FallbackClipIndex = cIdx;
                        }
                    }
                }
                if (!s.BlendPoints.empty()) {
                    int32_t fbIdx = -1;
                    if (addClipEntry(s.BlendPoints.front().ClipRef, fbIdx, ("State '" + s.Name + "' fallback").c_str()) && fbIdx >= 0) {
                        cs.FallbackClipIndex = fbIdx;
                    }
                }
            }

            if (cs.DistanceMatchingMode != DistanceMatchMode::None) {
                if (cs.NodeType == AnimationNodeType::Clip && cs.ClipIndex >= 0) {
                    const auto& entry = prog->Clips[static_cast<size_t>(cs.ClipIndex)];
                    if (entry.Clip) {
                        cs.ClipDistanceCurve = entry.Clip->FindCurve(cs.DistanceMatchCurveName);
                        if (cs.ClipDistanceCurve) {
                            cs.ClipDistanceZeroTime = DistanceMatching::FindZeroCrossingTime(*cs.ClipDistanceCurve);
                        }
                    }
                } else if (!cs.PointClipIndices.empty()) {
                    cs.PointDistanceCurves.resize(cs.PointClipIndices.size(), nullptr);
                    cs.PointDistanceZeroTimes.resize(cs.PointClipIndices.size(), 0.0f);
                    for (size_t pi = 0; pi < cs.PointClipIndices.size(); ++pi) {
                        const int32_t cIdx = cs.PointClipIndices[pi];
                        if (cIdx < 0 || static_cast<size_t>(cIdx) >= prog->Clips.size()) continue;
                        const auto& entry = prog->Clips[static_cast<size_t>(cIdx)];
                        if (!entry.Clip) continue;
                        const AnimationFloatCurve* curve = entry.Clip->FindCurve(cs.DistanceMatchCurveName);
                        cs.PointDistanceCurves[pi] = curve;
                        if (curve) {
                            cs.PointDistanceZeroTimes[pi] = DistanceMatching::FindZeroCrossingTime(*curve);
                        }
                    }
                }
            }

            const uint32_t sIdx = static_cast<uint32_t>(prog->States.size());
            prog->StateLookup[cs.Id] = sIdx;
            prog->StateLookup[cs.Name] = sIdx;
            prog->States.push_back(std::move(cs));
        }

        // Bind channel maps pointer vector once Clips vector has stopped reallocating? Wait: Clips can still grow for Layers/Actions!
        // Populate PointChannelMaps AFTER compiling Layers and Actions so Clips pointers never invalidate.

        if (!flatGraph.ResolvedEntryStateId.empty()) {
            prog->EntryStateIndex = prog->FindStateIndex(flatGraph.ResolvedEntryStateId);
            if (prog->EntryStateIndex < 0) return fail("Entry state not found in controller");
        } else if (!prog->States.empty()) {
            prog->EntryStateIndex = 0;
        }

        // Compile transitions.
        auto compileCondition = [&](const ConditionDefinition& cond, CompiledCondition& outCond) -> bool {
            outCond.Operator = cond.Operator;
            outCond.Operand = cond.Operand;
            if (cond.Operator == ConditionOperator::AlwaysTrue) {
                outCond.ParameterIndex = -1;
                return true;
            }
            const int32_t pIdx = prog->FindParameterIndex(cond.Parameter);
            if (pIdx < 0) {
                if (diagnostic) *diagnostic = "Transition condition references unknown parameter '" + cond.Parameter + "'";
                return false;
            }
            outCond.ParameterIndex = pIdx;
            outCond.ParameterType = prog->Parameters[static_cast<size_t>(pIdx)].Type;
            return true;
        };

        for (const auto& ft : flatGraph.Transitions) {
            const auto& t = ft.Transition;
            CompiledTransition ct;
            ct.Id = t.Id;
            ct.SourceTransitionId = ft.SourceTransitionId;
            ct.SourceAliasId = ft.SourceAliasId;
            ct.SourceConduitIds = ft.SourceConduitIds;
            ct.IsAnyState = t.IsAnyState;
            ct.CanTransitionToSelf = t.CanTransitionToSelf;
            ct.AllowInterruption = t.AllowInterruption;
            ct.CrossfadeSeconds = t.CrossfadeSeconds;
            ct.BlendMode = t.BlendMode;
            ct.HasExitTime = t.HasExitTime;
            ct.ExitPhase = t.ExitPhase;
            ct.Priority = t.Priority;

            if (!t.IsAnyState) {
                ct.FromStateIndex = prog->FindStateIndex(t.FromState);
                if (ct.FromStateIndex < 0) return fail("Transition FromState not found: " + t.FromState);
            }
            ct.ToStateIndex = prog->FindStateIndex(t.ToState);
            if (ct.ToStateIndex < 0) return fail("Transition ToState not found: " + t.ToState);

            if (!t.ConditionGroups.empty()) {
                for (const auto& grp : t.ConditionGroups) {
                    std::vector<CompiledCondition> compiledGrp;
                    compiledGrp.reserve(grp.Conditions.size());
                    for (const auto& c : grp.Conditions) {
                        CompiledCondition cc;
                        if (!compileCondition(c, cc)) return nullptr;
                        compiledGrp.push_back(std::move(cc));
                    }
                    ct.ConditionGroups.push_back(std::move(compiledGrp));
                }
            }
            if (!t.AllConditions.empty()) {
                std::vector<CompiledCondition> legacyGrp;
                legacyGrp.reserve(t.AllConditions.size());
                for (const auto& c : t.AllConditions) {
                    CompiledCondition cc;
                    if (!compileCondition(c, cc)) return nullptr;
                    legacyGrp.push_back(std::move(cc));
                }
                ct.ConditionGroups.push_back(std::move(legacyGrp));
            }

            if (IsUnconditionalZeroCycleSelfOrLoop(ct)) {
                return fail("Transition '" + t.Id + "' creates an instant unprogressable self cycle");
            }

            prog->Transitions.push_back(std::move(ct));
        }

        prog->SortedTransitionOrder.resize(prog->Transitions.size());
        for (size_t i = 0; i < prog->Transitions.size(); ++i) prog->SortedTransitionOrder[i] = i;
        std::stable_sort(prog->SortedTransitionOrder.begin(), prog->SortedTransitionOrder.end(),
            [&](size_t a, size_t b) {
                return prog->Transitions[a].Priority > prog->Transitions[b].Priority;
            });

        // Compile AvatarMasks.
        for (const auto& mask : definition.Masks) {
            CompiledAvatarMask cm;
            cm.Id = mask.Id;
            cm.Name = mask.Name;
            cm.JointWeights.assign(boneCount, mask.DefaultIncluded ? 1.0f : 0.0f);
            for (const auto& bw : mask.BoneWeights) {
                const int bIdx = rig->FindBoneIndex(bw.BoneName);
                if (bIdx < 0) {
                    return fail("AvatarMask '" + mask.Name + "' references missing bone '" + bw.BoneName + "'");
                }
                cm.JointWeights[static_cast<size_t>(bIdx)] = std::clamp(bw.Weight, 0.0f, 1.0f);
            }
            const uint32_t mIdx = static_cast<uint32_t>(prog->Masks.size());
            prog->MaskLookup[cm.Id] = mIdx;
            prog->MaskLookup[cm.Name] = mIdx;
            prog->Masks.push_back(std::move(cm));
        }

        // Compile Layers.
        for (const auto& layer : definition.Layers) {
            CompiledLayer cl;
            cl.Id = layer.Id;
            cl.Name = layer.Name;
            cl.Mode = layer.Mode;
            cl.DefaultWeight = std::clamp(layer.DefaultWeight, 0.0f, 1.0f);
            cl.SpeedMultiplier = std::max(0.0f, layer.SpeedMultiplier);
            cl.Loop = layer.Loop;
            cl.EmitGameplayEvents = layer.EmitGameplayEvents;
            cl.MaxLOD = layer.MaxLOD;

            if (!layer.WeightParameter.empty()) {
                cl.WeightParamIndex = prog->FindParameterIndex(layer.WeightParameter);
                if (cl.WeightParamIndex < 0 ||
                    prog->Parameters[static_cast<size_t>(cl.WeightParamIndex)].Type != AnimatorParameterType::Float) {
                    return fail("Layer '" + layer.Name + "' WeightParameter must reference a Float parameter");
                }
            }
            if (!layer.MaskId.empty()) {
                auto mit = prog->MaskLookup.find(layer.MaskId);
                if (mit == prog->MaskLookup.end()) return fail("Layer '" + layer.Name + "' MaskId not found");
                cl.MaskIndex = static_cast<int32_t>(mit->second);
            }
            if (!layer.ClipRef.empty()) {
                if (!addClipEntry(layer.ClipRef, cl.ClipIndex, ("Layer '" + layer.Name + "' clip").c_str())) {
                    return nullptr;
                }
            }
            if (!layer.BlendPoints.empty()) {
                cl.BlendParamXIndex = prog->FindParameterIndex(layer.BlendParameterX);
                if (cl.BlendParamXIndex < 0 ||
                    prog->Parameters[static_cast<size_t>(cl.BlendParamXIndex)].Type != AnimatorParameterType::Float) {
                    return fail("Layer '" + layer.Name + "' BlendParameterX must reference a Float parameter");
                }
                cl.BlendParamYIndex = prog->FindParameterIndex(layer.BlendParameterY);
                if (cl.BlendParamYIndex < 0 ||
                    prog->Parameters[static_cast<size_t>(cl.BlendParamYIndex)].Type != AnimatorParameterType::Float) {
                    return fail("Layer '" + layer.Name + "' BlendParameterY must reference a Float parameter");
                }
                auto b2d = std::make_shared<BlendSpace2D>(layer.Name);
                for (const auto& pt : layer.BlendPoints) {
                    int32_t clipIdx = -1;
                    if (!addClipEntry(pt.ClipRef, clipIdx, ("Layer '" + layer.Name + "' 2D point").c_str()) || clipIdx < 0) {
                        return nullptr;
                    }
                    std::string b2Err;
                    if (!b2d->AddPoint(pt.Position, prog->Clips[static_cast<size_t>(clipIdx)].Clip, pt.Id, &b2Err)) {
                        return fail("Layer '" + layer.Name + "' BlendSpace2D: " + b2Err);
                    }
                    cl.PointClipIndices.push_back(clipIdx);
                }
                cl.Blend2D = std::move(b2d);
            }
            if (!layer.ReferencePoseClipRef.empty()) {
                if (!addClipEntry(layer.ReferencePoseClipRef, cl.ReferencePoseClipIndex, ("Layer '" + layer.Name + "' referencePose").c_str())) {
                    return nullptr;
                }
            }
            if (cl.Mode == AnimationLayerMode::Additive) {
                cl.ReferencePose.Resize(boneCount);
                if (cl.ReferencePoseClipIndex >= 0) {
                    const auto& refEntry = prog->Clips[static_cast<size_t>(cl.ReferencePoseClipIndex)];
                    if (!refEntry.Clip->SamplePosePrebound(0.0f, *rig, refEntry.BoneToChannel, prog->BindPoseTransforms, cl.ReferencePose, false)) {
                        return fail("Layer '" + layer.Name + "' failed sampling additive ReferencePose");
                    }
                } else {
                    cl.ReferencePose.InitFromSkeletonBindPose(*rig);
                }
                for (size_t b = 0; b < boneCount; ++b) {
                    const auto& s = cl.ReferencePose.Transforms[b].Scale;
                    if (!std::isfinite(s.x) || !std::isfinite(s.y) || !std::isfinite(s.z) ||
                        std::abs(s.x) < 1e-5f || std::abs(s.y) < 1e-5f || std::abs(s.z) < 1e-5f) {
                        return fail("Layer '" + layer.Name + "' additive ReferencePose has near-zero scale on bone '" + rig->GetBones()[b].Name + "'");
                    }
                }
            }

            const uint32_t lIdx = static_cast<uint32_t>(prog->Layers.size());
            prog->LayerLookup[cl.Id] = lIdx;
            prog->LayerLookup[cl.Name] = lIdx;
            prog->Layers.push_back(std::move(cl));
        }

        // Compile One-Shot Actions.
        for (const auto& action : definition.Actions) {
            CompiledAction ca;
            ca.Id = action.Id;
            ca.Name = action.Name;
            ca.Priority = action.Priority;
            ca.FadeInSeconds = std::max(0.0f, action.FadeInSeconds);
            ca.FadeOutSeconds = std::max(0.0f, action.FadeOutSeconds);
            ca.FadeMode = action.FadeMode;
            ca.SpeedMultiplier = std::max(0.0f, action.SpeedMultiplier);
            ca.EmitGameplayEvents = action.EmitGameplayEvents;

            if (!addClipEntry(action.ClipRef, ca.ClipIndex, ("Action '" + action.Name + "'").c_str()) || ca.ClipIndex < 0) {
                return nullptr;
            }
            if (!action.LayerId.empty()) {
                auto lit = prog->LayerLookup.find(action.LayerId);
                if (lit == prog->LayerLookup.end()) return fail("Action '" + action.Name + "' LayerId not found");
                ca.LayerSlot = static_cast<int32_t>(lit->second);
                ca.MaskIndex = prog->Layers[lit->second].MaskIndex;
            } else {
                prog->HasImplicitActionSlot = true;
                ca.LayerSlot = static_cast<int32_t>(prog->Layers.size());
            }
            if (!action.MaskId.empty()) {
                auto mit = prog->MaskLookup.find(action.MaskId);
                if (mit == prog->MaskLookup.end()) return fail("Action '" + action.Name + "' MaskId not found");
                ca.MaskIndex = static_cast<int32_t>(mit->second);
            }

            const uint32_t aIdx = static_cast<uint32_t>(prog->Actions.size());
            prog->ActionLookup[ca.Id] = aIdx;
            prog->ActionLookup[ca.Name] = aIdx;
            prog->Actions.push_back(std::move(ca));
        }

        // Now Clips vector cannot relocate anymore: populate stable pointers into Clips[i].BoneToChannel.
        for (auto& state : prog->States) {
            state.PointChannelMaps.clear();
            state.PointChannelMaps.reserve(state.PointClipIndices.size());
            for (int32_t clipIdx : state.PointClipIndices) {
                state.PointChannelMaps.push_back(&prog->Clips[static_cast<size_t>(clipIdx)].BoneToChannel);
            }
        }
        for (auto& layer : prog->Layers) {
            layer.PointChannelMaps.clear();
            layer.PointChannelMaps.reserve(layer.PointClipIndices.size());
            for (int32_t clipIdx : layer.PointClipIndices) {
                layer.PointChannelMaps.push_back(&prog->Clips[static_cast<size_t>(clipIdx)].BoneToChannel);
            }
        }

        // Build unified program-wide custom float curve table & cursor capacity metadata.
        for (auto& clipEntry : prog->Clips) {
            if (!clipEntry.Clip) continue;
            prog->MaxClipChannels = std::max(prog->MaxClipChannels, clipEntry.Clip->GetChannelCount());
            const auto& curves = clipEntry.Clip->GetCurves();
            prog->MaxClipCurves = std::max(prog->MaxClipCurves, curves.size());
            clipEntry.CurveToProgramCurve.resize(curves.size(), -1);
            for (size_t c = 0; c < curves.size(); ++c) {
                const std::string& curveName = curves[c].Name;
                if (curveName.empty()) continue;
                auto it = prog->CurveLookup.find(curveName);
                if (it == prog->CurveLookup.end()) {
                    const uint32_t newIdx = static_cast<uint32_t>(prog->CurveNames.size());
                    prog->CurveLookup.emplace(curveName, newIdx);
                    prog->CurveNames.push_back(curveName);
                    clipEntry.CurveToProgramCurve[c] = static_cast<int32_t>(newIdx);
                } else {
                    clipEntry.CurveToProgramCurve[c] = static_cast<int32_t>(it->second);
                }
            }
        }

        // Lower FSM + BlendSpaces + Inertializer + Ordered Layers/Actions into Pose Graph Bytecode (Ops[]).
        constexpr uint16_t kInvalidReg = 0xFFFFu;
        uint16_t nextVReg = 0;
        const uint16_t vAcc = nextVReg++;
        const uint16_t vBaseTarget = nextVReg++;

        auto stateOpKind = [](AnimationNodeType nt) {
            switch (nt) {
                case AnimationNodeType::BlendSpace1D: return CompiledPoseOpKind::SampleBlendSpace1D;
                case AnimationNodeType::BlendSpace2D: return CompiledPoseOpKind::SampleBlendSpace2D;
                case AnimationNodeType::MotionMatching: return CompiledPoseOpKind::MotionMatch;
                case AnimationNodeType::Clip:
                default: return CompiledPoseOpKind::SampleClip;
            }
        };

        for (size_t sIdx = 0; sIdx < prog->States.size(); ++sIdx) {
            CompiledPoseOp op;
            op.Kind = stateOpKind(prog->States[sIdx].NodeType);
            op.DstReg = vAcc;
            op.SrcRegA = kInvalidReg;
            op.SrcRegB = kInvalidReg;
            op.DataIndex = static_cast<int32_t>(sIdx);
            op.MaxLOD = 255;
            op.Flags = PoseOpFlag_BaseSource | PoseOpFlag_RootMotionComp;
            prog->Ops.push_back(op);
        }

        for (size_t sIdx = 0; sIdx < prog->States.size(); ++sIdx) {
            CompiledPoseOp op;
            op.Kind = stateOpKind(prog->States[sIdx].NodeType);
            op.DstReg = vBaseTarget;
            op.SrcRegA = kInvalidReg;
            op.SrcRegB = kInvalidReg;
            op.DataIndex = static_cast<int32_t>(sIdx);
            op.MaxLOD = 255;
            op.Flags = PoseOpFlag_BaseTarget | PoseOpFlag_RootMotionComp;
            prog->Ops.push_back(op);
        }

        {
            CompiledPoseOp blendBase;
            blendBase.Kind = CompiledPoseOpKind::BlendTwoPoses;
            blendBase.DstReg = vAcc;
            blendBase.SrcRegA = vAcc;
            blendBase.SrcRegB = vBaseTarget;
            blendBase.DataIndex = -1;
            blendBase.MaxLOD = 255;
            blendBase.Flags = PoseOpFlag_BaseSource | PoseOpFlag_BaseTarget;
            prog->Ops.push_back(blendBase);
        }

        {
            CompiledPoseOp inertOp;
            inertOp.Kind = CompiledPoseOpKind::ApplyInertialization;
            inertOp.DstReg = vAcc;
            inertOp.SrcRegA = vAcc;
            inertOp.SrcRegB = kInvalidReg;
            inertOp.DataIndex = -1;
            inertOp.MaxLOD = 255;
            prog->Ops.push_back(inertOp);
        }

        const size_t slotCount = prog->Layers.size() + (prog->HasImplicitActionSlot ? 1 : 0);
        for (size_t slotIdx = 0; slotIdx < slotCount; ++slotIdx) {
            const bool isCompiledLayer = (slotIdx < prog->Layers.size());
            const bool hasCont = isCompiledLayer && (prog->Layers[slotIdx].ClipIndex >= 0 || prog->Layers[slotIdx].Blend2D != nullptr);
            bool hasActions = false;
            for (const auto& action : prog->Actions) {
                if (action.LayerSlot == static_cast<int32_t>(slotIdx)) {
                    hasActions = true;
                    break;
                }
            }
            if (!hasCont && !hasActions) continue;

            const uint8_t layerMaxLOD = isCompiledLayer ? prog->Layers[slotIdx].MaxLOD : 255;
            const int32_t layerMaskIndex = isCompiledLayer ? prog->Layers[slotIdx].MaskIndex : -1;
            const CompiledPoseOpKind blendKind = (isCompiledLayer && prog->Layers[slotIdx].Mode == AnimationLayerMode::Additive)
                ? CompiledPoseOpKind::BlendLayerAdditive
                : CompiledPoseOpKind::BlendLayerOverride;

            const uint16_t vLayerPose = nextVReg++;
            if (hasCont) {
                CompiledPoseOp sampleCont;
                sampleCont.Kind = (prog->Layers[slotIdx].Blend2D != nullptr)
                    ? CompiledPoseOpKind::SampleBlendSpace2D
                    : CompiledPoseOpKind::SampleClip;
                sampleCont.DstReg = vLayerPose;
                sampleCont.SrcRegA = kInvalidReg;
                sampleCont.SrcRegB = kInvalidReg;
                sampleCont.DataIndex = static_cast<int32_t>(slotIdx);
                sampleCont.MaskIndex = layerMaskIndex;
                sampleCont.MaxLOD = layerMaxLOD;
                sampleCont.Flags = PoseOpFlag_LayerContinuous;
                prog->Ops.push_back(sampleCont);
            }

            if (hasActions) {
                if (hasCont) {
                    const uint16_t vActionTmp = nextVReg++;
                    CompiledPoseOp sampleAct;
                    sampleAct.Kind = CompiledPoseOpKind::SampleClip;
                    sampleAct.DstReg = vActionTmp;
                    sampleAct.SrcRegA = kInvalidReg;
                    sampleAct.SrcRegB = kInvalidReg;
                    sampleAct.DataIndex = static_cast<int32_t>(slotIdx);
                    sampleAct.MaskIndex = layerMaskIndex;
                    sampleAct.MaxLOD = layerMaxLOD;
                    sampleAct.Flags = PoseOpFlag_LayerAction;
                    prog->Ops.push_back(sampleAct);

                    CompiledPoseOp composeAct;
                    composeAct.Kind = CompiledPoseOpKind::BlendTwoPoses;
                    composeAct.DstReg = vLayerPose;
                    composeAct.SrcRegA = vLayerPose;
                    composeAct.SrcRegB = vActionTmp;
                    composeAct.DataIndex = static_cast<int32_t>(slotIdx);
                    composeAct.MaskIndex = layerMaskIndex;
                    composeAct.MaxLOD = layerMaxLOD;
                    composeAct.Flags = PoseOpFlag_ComposeSlotAction;
                    prog->Ops.push_back(composeAct);
                } else {
                    CompiledPoseOp sampleAct;
                    sampleAct.Kind = CompiledPoseOpKind::SampleClip;
                    sampleAct.DstReg = vLayerPose;
                    sampleAct.SrcRegA = kInvalidReg;
                    sampleAct.SrcRegB = kInvalidReg;
                    sampleAct.DataIndex = static_cast<int32_t>(slotIdx);
                    sampleAct.MaskIndex = layerMaskIndex;
                    sampleAct.MaxLOD = isCompiledLayer ? layerMaxLOD : 255;
                    sampleAct.Flags = PoseOpFlag_LayerAction;
                    prog->Ops.push_back(sampleAct);
                }
            }

            CompiledPoseOp blendLayer;
            blendLayer.Kind = blendKind;
            blendLayer.DstReg = vAcc;
            blendLayer.SrcRegA = vAcc;
            blendLayer.SrcRegB = vLayerPose;
            blendLayer.DataIndex = static_cast<int32_t>(slotIdx);
            blendLayer.MaskIndex = layerMaskIndex;
            blendLayer.MaxLOD = layerMaxLOD;
            prog->Ops.push_back(blendLayer);
        }

        const size_t prePoseGraphClips = prog->Clips.size();
        uint16_t graphAccReg = vAcc;
        if (!CompilePoseGraphSection(
                definition, rig, extras, addClipEntry, graphAccReg, nextVReg, *prog, diagnostic)) {
            return nullptr;
        }
        for (size_t clipIdx = prePoseGraphClips; clipIdx < prog->Clips.size(); ++clipIdx) {
            auto& clipEntry = prog->Clips[clipIdx];
            if (!clipEntry.Clip) continue;
            prog->MaxClipChannels = std::max(prog->MaxClipChannels, clipEntry.Clip->GetChannelCount());
            const auto& curves = clipEntry.Clip->GetCurves();
            prog->MaxClipCurves = std::max(prog->MaxClipCurves, curves.size());
            clipEntry.CurveToProgramCurve.resize(curves.size(), -1);
            for (size_t c = 0; c < curves.size(); ++c) {
                const std::string& curveName = curves[c].Name;
                if (curveName.empty()) continue;
                auto it = prog->CurveLookup.find(curveName);
                if (it == prog->CurveLookup.end()) {
                    const uint32_t newIdx = static_cast<uint32_t>(prog->CurveNames.size());
                    prog->CurveLookup.emplace(curveName, newIdx);
                    prog->CurveNames.push_back(curveName);
                    clipEntry.CurveToProgramCurve[c] = static_cast<int32_t>(newIdx);
                } else {
                    clipEntry.CurveToProgramCurve[c] = static_cast<int32_t>(it->second);
                }
            }
        }

        // Build zero-alloc mirrored FloatCurve partner table (e.g. FootLock_L <-> FootLock_R).
        prog->MirroredCurvePartner.assign(prog->CurveNames.size(), -1);
        auto makeMirroredCurveName = [](const std::string& name) -> std::string {
            auto trySwapSuffix = [&](std::string_view a, std::string_view b) -> std::string {
                if (name.size() > a.size() && name.compare(name.size() - a.size(), a.size(), a) == 0) {
                    return name.substr(0, name.size() - a.size()) + std::string(b);
                }
                if (name.size() > b.size() && name.compare(name.size() - b.size(), b.size(), b) == 0) {
                    return name.substr(0, name.size() - b.size()) + std::string(a);
                }
                return {};
            };
            auto trySwapPrefix = [&](std::string_view a, std::string_view b) -> std::string {
                if (name.size() > a.size() && name.compare(0, a.size(), a) == 0) {
                    return std::string(b) + name.substr(a.size());
                }
                if (name.size() > b.size() && name.compare(0, b.size(), b) == 0) {
                    return std::string(a) + name.substr(b.size());
                }
                return {};
            };
            if (auto s = trySwapSuffix("_L", "_R"); !s.empty()) return s;
            if (auto s = trySwapSuffix("_l", "_r"); !s.empty()) return s;
            if (auto s = trySwapSuffix(".L", ".R"); !s.empty()) return s;
            if (auto s = trySwapPrefix("Left", "Right"); !s.empty()) return s;
            if (auto s = trySwapPrefix("left_", "right_"); !s.empty()) return s;
            return {};
        };
        for (size_t i = 0; i < prog->CurveNames.size(); ++i) {
            if (prog->MirroredCurvePartner[i] >= 0) continue;
            const std::string partnerName = makeMirroredCurveName(prog->CurveNames[i]);
            if (partnerName.empty()) continue;
            if (auto it = prog->CurveLookup.find(partnerName); it != prog->CurveLookup.end() && it->second != i) {
                const int32_t j = static_cast<int32_t>(it->second);
                prog->MirroredCurvePartner[i] = j;
                prog->MirroredCurvePartner[static_cast<size_t>(j)] = static_cast<int32_t>(i);
            }
        }

        {
            CompiledPoseOp outOp;
            outOp.Kind = CompiledPoseOpKind::OutputPose;
            outOp.DstReg = graphAccReg;
            outOp.SrcRegA = graphAccReg;
            outOp.SrcRegB = kInvalidReg;
            outOp.DataIndex = -1;
            outOp.MaxLOD = 255;
            prog->Ops.push_back(outOp);
        }

        prog->VirtualRegisterCount = nextVReg;
        prog->RequiredPoseRegisters = std::max<uint32_t>(
            2u,
            AllocatePoseRegistersLinearScan(prog->Ops, nextVReg, &prog->BranchNodes, &prog->CachedPoseSlots));

        return prog;
    }

    void AnimatorInstanceState::CaptureSnapshot(AnimatorStateSnapshot& outSnapshot) const {
        outSnapshot = AnimatorStateSnapshot{};
        if (!m_Program) return;

        outSnapshot.ProgramSemanticRevision = m_Program->SemanticRevision;
        outSnapshot.CurrentStateName = GetCurrentStateName();
        if (m_IsTransitioning && m_TargetStateIndex >= 0 && static_cast<size_t>(m_TargetStateIndex) < m_Program->States.size()) {
            outSnapshot.TargetStateName = m_Program->States[static_cast<size_t>(m_TargetStateIndex)].Name;
        }
        outSnapshot.NormalizedPhase = static_cast<float>(WrapPhase01(m_CurrentPhase));
        outSnapshot.StateTimeSeconds = static_cast<float>(m_CurrentTime);
        outSnapshot.IsTransitioning = m_IsTransitioning;
        outSnapshot.TransitionProgress = GetTransitionProgress();
        outSnapshot.BlendMode = m_Inertializer.Active ? TransitionBlendMode::Inertialize : TransitionBlendMode::Crossfade;
        outSnapshot.Inertializing = m_Inertializer.Active && (m_Inertializer.Elapsed < m_Inertializer.Duration);
        outSnapshot.ActiveOpCount = m_LastActiveOpCount;
        outSnapshot.PrunedOpCount = m_LastPrunedOpCount;
        outSnapshot.RequiredPoseRegisters = m_Program->RequiredPoseRegisters;
        outSnapshot.Generation = m_Generation;

        const size_t curveCount = std::min(m_Program->CurveNames.size(), m_FinalCurves.size());
        outSnapshot.ActiveCurves.reserve(curveCount);
        for (size_t c = 0; c < curveCount; ++c) {
            outSnapshot.ActiveCurves.emplace_back(m_Program->CurveNames[c], m_FinalCurves[c]);
        }

        outSnapshot.CurrentStateIndex = m_CurrentStateIndex;
        outSnapshot.CurrentPhase = m_CurrentPhase;
        outSnapshot.CurrentTime = m_CurrentTime;
        outSnapshot.TargetStateIndex = m_TargetStateIndex;
        outSnapshot.TargetPhase = m_TargetPhase;
        outSnapshot.TargetTime = m_TargetTime;
        outSnapshot.TransitionDuration = m_TransitionDuration;
        outSnapshot.TransitionElapsed = m_TransitionElapsed;
        outSnapshot.ActiveTransitionPriority = m_ActiveTransitionPriority;
        outSnapshot.FloatValues = m_FloatValues;
        outSnapshot.SmoothedFloatValues = m_SmoothedFloatValues;
        outSnapshot.IntValues = m_IntValues;
        outSnapshot.BoolValues = m_BoolValues;

        outSnapshot.LayerContinuousTimes.resize(m_LayerStates.size(), 0.0);
        for (size_t i = 0; i < m_LayerStates.size(); ++i) {
            const auto& slot = m_LayerStates[i];
            outSnapshot.LayerContinuousTimes[i] = slot.ContinuousTime;
            if (slot.Action.Active && slot.Action.ActionIndex >= 0 &&
                static_cast<size_t>(slot.Action.ActionIndex) < m_Program->Actions.size()) {
                outSnapshot.ActiveActions.push_back(m_Program->Actions[static_cast<size_t>(slot.Action.ActionIndex)].Name);
                AnimatorStateSnapshot::ActiveActionSnapshot aSnap;
                aSnap.LayerSlot = static_cast<int32_t>(i);
                aSnap.ActionIndex = slot.Action.ActionIndex;
                aSnap.Elapsed = slot.Action.Elapsed;
                aSnap.FadeOutElapsed = slot.Action.FadeOutElapsed;
                aSnap.BlendStartWeight = slot.Action.BlendStartWeight;
                aSnap.ClipTime = slot.Action.ClipTime;
                aSnap.FadingOut = slot.Action.FadingOut;
                aSnap.Priority = slot.Action.Priority;
                outSnapshot.ActiveActionStates.push_back(aSnap);
            }
        }
    }

    bool AnimatorInstanceState::RestoreSnapshot(const AnimatorStateSnapshot& snapshot,
                                                bool inertializeSnap,
                                                float inertializeDuration) {
        if (!m_Program || !m_Program->Rig) return false;
        if (snapshot.ProgramSemanticRevision != 0 && snapshot.ProgramSemanticRevision != m_Program->SemanticRevision) {
            return false;
        }
        if (snapshot.FloatValues.size() != m_FloatValues.size() ||
            snapshot.SmoothedFloatValues.size() != m_SmoothedFloatValues.size() ||
            snapshot.IntValues.size() != m_IntValues.size() ||
            snapshot.BoolValues.size() != m_BoolValues.size() ||
            snapshot.LayerContinuousTimes.size() != m_LayerStates.size()) {
            return false;
        }

        const size_t boneCount = m_Program->Rig->GetBoneCount();
        const size_t curveCount = m_Program->CurveNames.size();
        static thread_local PoseEvalScratch t_RestoreScratch;
        t_RestoreScratch.EnsureCapacity(std::max<uint32_t>(4u, m_Program->RequiredPoseRegisters),
                                        static_cast<uint32_t>(boneCount),
                                        static_cast<uint32_t>(curveCount),
                                        std::max<size_t>(1u, m_Program->Ops.size()));

        const bool captureInertial = inertializeSnap && std::isfinite(inertializeDuration) && inertializeDuration > 1e-5f;
        if (captureInertial) {
            for (size_t b = 0; b < boneCount; ++b) {
                t_RestoreScratch.Registers[0].Pose.Transforms[b] = m_FinalLocalPose.Transforms[b];
            }
            for (size_t c = 0; c < curveCount; ++c) {
                t_RestoreScratch.Registers[0].Curves[c] = m_FinalCurves[c];
            }
        }

        m_FloatValues = snapshot.FloatValues;
        m_SmoothedFloatValues = snapshot.SmoothedFloatValues;
        m_IntValues = snapshot.IntValues;
        m_BoolValues = snapshot.BoolValues;
        std::fill(m_TriggerFlags.begin(), m_TriggerFlags.end(), uint8_t(0));

        m_CurrentStateIndex = snapshot.CurrentStateIndex;
        m_CurrentPhase = snapshot.CurrentPhase;
        m_CurrentTime = snapshot.CurrentTime;
        m_BasePlaybackId = ++m_NextPlaybackId;
        m_BaseEmitZeroPending = false;
        m_IsTransitioning = snapshot.IsTransitioning;
        m_TargetStateIndex = snapshot.TargetStateIndex;
        m_TargetPhase = snapshot.TargetPhase;
        m_TargetTime = snapshot.TargetTime;
        m_TargetPlaybackId = ++m_NextPlaybackId;
        m_TargetEmitZeroPending = false;
        m_TransitionDuration = snapshot.TransitionDuration;
        m_TransitionElapsed = snapshot.TransitionElapsed;
        m_ActiveTransitionPriority = snapshot.ActiveTransitionPriority;
        m_InterruptedFadeActive = false;
        m_Inertializer.Active = false;
        m_Inertializer.Elapsed = 0.0f;

        for (size_t i = 0; i < m_LayerStates.size(); ++i) {
            auto& slot = m_LayerStates[i];
            slot.ContinuousTime = snapshot.LayerContinuousTimes[i];
            slot.ContinuousEmitZeroPending = false;
            slot.Action.Active = false;
            slot.Action.FadingOut = false;
            slot.Action.ActionIndex = -1;
            slot.Action.Handle = 0;
            slot.Action.HasInterruptedPose = false;
            slot.Action.ActionInertializer.Active = false;
            std::fill(slot.ContinuousChannelCursors.begin(), slot.ContinuousChannelCursors.end(), ChannelKeyCursor{});
            std::fill(slot.ContinuousCurveCursors.begin(), slot.ContinuousCurveCursors.end(), CurveKeyCursor{});
            std::fill(slot.ActionChannelCursors.begin(), slot.ActionChannelCursors.end(), ChannelKeyCursor{});
            std::fill(slot.ActionCurveCursors.begin(), slot.ActionCurveCursors.end(), CurveKeyCursor{});
        }
        for (const auto& aSnap : snapshot.ActiveActionStates) {
            if (aSnap.LayerSlot < 0 || static_cast<size_t>(aSnap.LayerSlot) >= m_LayerStates.size()) continue;
            if (aSnap.ActionIndex < 0 || static_cast<size_t>(aSnap.ActionIndex) >= m_Program->Actions.size()) continue;
            auto& actionSlot = m_LayerStates[static_cast<size_t>(aSnap.LayerSlot)].Action;
            actionSlot.Active = true;
            actionSlot.ActionIndex = aSnap.ActionIndex;
            actionSlot.Handle = ++m_NextPlaybackId;
            actionSlot.Generation = m_Generation + 1;
            actionSlot.Priority = aSnap.Priority;
            actionSlot.Elapsed = aSnap.Elapsed;
            actionSlot.FadeOutElapsed = aSnap.FadeOutElapsed;
            actionSlot.BlendStartWeight = aSnap.BlendStartWeight;
            actionSlot.ClipTime = aSnap.ClipTime;
            actionSlot.PlaybackId = actionSlot.Handle;
            actionSlot.EmitZeroPending = false;
            actionSlot.FadingOut = aSnap.FadingOut;
        }

        for (auto& ch : m_BaseSourceCursors.ChannelCursors) std::fill(ch.begin(), ch.end(), ChannelKeyCursor{});
        for (auto& cu : m_BaseSourceCursors.CurveCursors) std::fill(cu.begin(), cu.end(), CurveKeyCursor{});
        for (auto& ch : m_BaseTargetCursors.ChannelCursors) std::fill(ch.begin(), ch.end(), ChannelKeyCursor{});
        for (auto& cu : m_BaseTargetCursors.CurveCursors) std::fill(cu.begin(), cu.end(), CurveKeyCursor{});

        m_CommittedEvents.clear();
        m_EventsOverflowed = false;
        m_CommittedNotifyStateEvents.clear();
        m_PendingNotifyStateEvents.clear();
        m_RootMotionDelta = {};
        m_LastRootMotionStep = {};
        m_LastRootMotionClip.reset();
        m_LastRootMotionLocChannel = -1;
        ResetMontageSlots();
        ++m_Generation;

        if (captureInertial && m_CurrentStateIndex >= 0) {
            EvaluateCurrentPose();
            m_Inertializer.Active = true;
            m_Inertializer.Elapsed = 0.0f;
            m_Inertializer.Duration = inertializeDuration;
            const auto& oldPose = t_RestoreScratch.Registers[0].Pose;
            const auto& oldCurves = t_RestoreScratch.Registers[0].Curves;
            for (size_t b = 0; b < boneCount; ++b) {
                m_Inertializer.TransX0[b] = oldPose.Transforms[b].Translation - m_FinalLocalPose.Transforms[b].Translation;
                m_Inertializer.TransV0[b] = glm::vec3(0.0f);
                m_Inertializer.RotX0[b] = QuatLogDiff(oldPose.Transforms[b].Rotation, m_FinalLocalPose.Transforms[b].Rotation);
                m_Inertializer.RotV0[b] = glm::vec3(0.0f);
                m_Inertializer.ScaleX0[b] = oldPose.Transforms[b].Scale - m_FinalLocalPose.Transforms[b].Scale;
                m_Inertializer.ScaleV0[b] = glm::vec3(0.0f);
            }
            for (size_t c = 0; c < curveCount; ++c) {
                m_Inertializer.CurveX0[c] = oldCurves[c] - m_FinalCurves[c];
                m_Inertializer.CurveV0[c] = 0.0f;
            }
        }

        EvaluateCurrentPose();
        return true;
    }

    AnimatorStateSnapshot AnimatorInstanceState::CaptureDebugSnapshot() const {
        AnimatorStateSnapshot snapshot;
        CaptureSnapshot(snapshot);
        return snapshot;
    }


} // namespace Kite
