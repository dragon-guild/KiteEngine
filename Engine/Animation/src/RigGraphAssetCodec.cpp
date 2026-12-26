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

#include <Kite/AnimationAssetCodec.hpp>
#include <Kite/AnimationDocumentCommon.hpp>
#include <Kite/FileSystem.hpp>
#include <Kite/Path.hpp>
#include <algorithm>
#include <iomanip>
#include <limits>
#include <locale>
#include <sstream>
#include <string_view>

namespace Kite {

namespace {

    void SetNumericText(AssetBlock& block, const std::string& key, std::string text) {
        for (auto& property : block.Properties) {
            if (property.Key == key) {
                property.RawValue = std::move(text);
                return;
            }
        }
        block.Properties.push_back({ key, std::move(text) });
    }

    void SetPreciseNumber(AssetBlock& block, const std::string& key, float value) {
        std::ostringstream stream;
        stream.imbue(std::locale::classic());
        stream << std::setprecision(std::numeric_limits<float>::max_digits10) << value;
        SetNumericText(block, key, stream.str());
    }

    template<glm::length_t N, glm::qualifier Q>
    void SetPreciseNumber(AssetBlock& block, const std::string& key, const glm::vec<N, float, Q>& value) {
        std::ostringstream stream;
        stream.imbue(std::locale::classic());
        stream << std::setprecision(std::numeric_limits<float>::max_digits10) << '[';
        for (glm::length_t i = 0; i < N; ++i) {
            if (i) stream << ", ";
            stream << value[i];
        }
        stream << ']';
        SetNumericText(block, key, stream.str());
    }

    std::string RigOpCodeToString(RigGraphOpCode op) {
        switch (op) {
            case RigGraphOpCode::GetBoneLocal: return "GetBoneLocal";
            case RigGraphOpCode::GetBoneModel: return "GetBoneModel";
            case RigGraphOpCode::SetBoneLocal: return "SetBoneLocal";
            case RigGraphOpCode::SetBoneModel: return "SetBoneModel";
            case RigGraphOpCode::PropagateChildrenFK: return "PropagateChildrenFK";
            case RigGraphOpCode::AimConstraint: return "AimConstraint";
            case RigGraphOpCode::ParentConstraint: return "ParentConstraint";
            case RigGraphOpCode::TwistDistribute: return "TwistDistribute";
            case RigGraphOpCode::CorrectivePoseDriver: return "CorrectivePoseDriver";
            case RigGraphOpCode::TwoBoneIK: return "TwoBoneIK";
            case RigGraphOpCode::FABRIK: return "FABRIK";
            case RigGraphOpCode::FBIKPelvisConstraint: return "FBIKPelvisConstraint";
            case RigGraphOpCode::SpringStep: return "SpringStep";
            case RigGraphOpCode::MathScalar: return "MathScalar";
            case RigGraphOpCode::MathVec3: return "MathVec3";
            case RigGraphOpCode::MathQuat: return "MathQuat";
            case RigGraphOpCode::Clamp: return "Clamp";
            case RigGraphOpCode::Remap: return "Remap";
            case RigGraphOpCode::CurveEval: return "CurveEval";
            case RigGraphOpCode::WriteCurve: return "WriteCurve";
            case RigGraphOpCode::GetControl: return "GetControl";
            case RigGraphOpCode::SetControl: return "SetControl";
            case RigGraphOpCode::SpaceSwitch: return "SpaceSwitch";
            case RigGraphOpCode::TransformMul: return "TransformMul";
            case RigGraphOpCode::TransformInverse: return "TransformInverse";
            case RigGraphOpCode::FullBodyIK: return "FullBodyIK";
            case RigGraphOpCode::ComposeTransform: return "ComposeTransform";
            case RigGraphOpCode::DecomposeTransform: return "DecomposeTransform";
            case RigGraphOpCode::MakeVec3: return "MakeVec3";
            case RigGraphOpCode::BreakVec3: return "BreakVec3";
            case RigGraphOpCode::HingeConstraint: return "HingeConstraint";
            case RigGraphOpCode::CCDIK: return "CCDIK";
            case RigGraphOpCode::WorldTrace: return "WorldTrace";
            case RigGraphOpCode::ReadSceneEntity: return "ReadSceneEntity";
            default: return "MathScalar";
        }
    }

    RigGraphOpCode StringToRigOpCode(std::string_view str) {
        if (str == "GetBoneLocal") return RigGraphOpCode::GetBoneLocal;
        if (str == "GetBoneModel") return RigGraphOpCode::GetBoneModel;
        if (str == "SetBoneLocal") return RigGraphOpCode::SetBoneLocal;
        if (str == "SetBoneModel") return RigGraphOpCode::SetBoneModel;
        if (str == "PropagateChildrenFK") return RigGraphOpCode::PropagateChildrenFK;
        if (str == "AimConstraint") return RigGraphOpCode::AimConstraint;
        if (str == "ParentConstraint") return RigGraphOpCode::ParentConstraint;
        if (str == "TwistDistribute") return RigGraphOpCode::TwistDistribute;
        if (str == "CorrectivePoseDriver") return RigGraphOpCode::CorrectivePoseDriver;
        if (str == "TwoBoneIK") return RigGraphOpCode::TwoBoneIK;
        if (str == "FABRIK") return RigGraphOpCode::FABRIK;
        if (str == "FBIKPelvisConstraint") return RigGraphOpCode::FBIKPelvisConstraint;
        if (str == "SpringStep") return RigGraphOpCode::SpringStep;
        if (str == "MathScalar") return RigGraphOpCode::MathScalar;
        if (str == "MathVec3") return RigGraphOpCode::MathVec3;
        if (str == "MathQuat") return RigGraphOpCode::MathQuat;
        if (str == "Clamp") return RigGraphOpCode::Clamp;
        if (str == "Remap") return RigGraphOpCode::Remap;
        if (str == "CurveEval") return RigGraphOpCode::CurveEval;
        if (str == "WriteCurve") return RigGraphOpCode::WriteCurve;
        if (str == "GetControl") return RigGraphOpCode::GetControl;
        if (str == "SetControl") return RigGraphOpCode::SetControl;
        if (str == "SpaceSwitch") return RigGraphOpCode::SpaceSwitch;
        if (str == "TransformMul") return RigGraphOpCode::TransformMul;
        if (str == "TransformInverse") return RigGraphOpCode::TransformInverse;
        if (str == "FullBodyIK") return RigGraphOpCode::FullBodyIK;
        if (str == "ComposeTransform") return RigGraphOpCode::ComposeTransform;
        if (str == "DecomposeTransform") return RigGraphOpCode::DecomposeTransform;
        if (str == "MakeVec3") return RigGraphOpCode::MakeVec3;
        if (str == "BreakVec3") return RigGraphOpCode::BreakVec3;
        if (str == "HingeConstraint") return RigGraphOpCode::HingeConstraint;
        if (str == "CCDIK") return RigGraphOpCode::CCDIK;
        if (str == "WorldTrace") return RigGraphOpCode::WorldTrace;
        if (str == "ReadSceneEntity") return RigGraphOpCode::ReadSceneEntity;
        return RigGraphOpCode::MathScalar;
    }

    void EncodeTransformFields(AssetBlock& blk, const char* prefix, const BoneTransform& xf) {
        SetPreciseNumber(blk, std::string(prefix) + "Pos", xf.Translation);
        SetPreciseNumber(blk, std::string(prefix) + "Rot", glm::vec4(xf.Rotation.x, xf.Rotation.y, xf.Rotation.z, xf.Rotation.w));
        SetPreciseNumber(blk, std::string(prefix) + "Scale", xf.Scale);
    }

    BoneTransform DecodeTransformFields(const AssetBlock& blk, const char* prefix) {
        BoneTransform xf;
        xf.Translation = blk.GetVec3(std::string(prefix) + "Pos", glm::vec3(0.0f));
        const glm::vec4 q = blk.GetVec4(std::string(prefix) + "Rot", glm::vec4(0.0f, 0.0f, 0.0f, 1.0f));
        xf.Rotation = glm::quat(q.w, q.x, q.y, q.z);
        xf.Scale = blk.GetVec3(std::string(prefix) + "Scale", glm::vec3(1.0f));
        return xf;
    }

    std::shared_ptr<AssetBlock> EncodeRigNodeBlock(const char* blockType, const RigGraphNodeDefinition& node) {
        auto nBlock = std::make_shared<AssetBlock>();
        nBlock->Type = blockType;
        nBlock->SetString("id", node.Id);
        nBlock->SetString("opCode", RigOpCodeToString(node.OpCode));
        nBlock->SetUInt("mathOp", static_cast<uint32_t>(node.MathOp));
        if (!node.PrimaryBone.empty()) nBlock->SetString("primaryBone", node.PrimaryBone);
        if (!node.SecondaryBone.empty()) nBlock->SetString("secondaryBone", node.SecondaryBone);
        if (!node.EndBone.empty()) nBlock->SetString("endBone", node.EndBone);
        if (!node.TargetName.empty()) nBlock->SetString("targetName", node.TargetName);
        if (!node.ControlName.empty()) nBlock->SetString("controlName", node.ControlName);
        if (!node.SpaceName.empty()) nBlock->SetString("spaceName", node.SpaceName);
        if (node.EditorPos.x != 0.0f || node.EditorPos.y != 0.0f) {
            SetPreciseNumber(*nBlock, "editorPos", node.EditorPos);
        }
        if (node.AllowMissingOptional) nBlock->SetBool("allowMissingOptional", true);
        SetPreciseNumber(*nBlock, "weight", node.Weight);
        SetPreciseNumber(*nBlock, "scalarA", node.ScalarA);
        SetPreciseNumber(*nBlock, "scalarB", node.ScalarB);
        SetPreciseNumber(*nBlock, "scalarC", node.ScalarC);
        SetPreciseNumber(*nBlock, "scalarD", node.ScalarD);
        SetPreciseNumber(*nBlock, "clampMin", node.ClampMin);
        SetPreciseNumber(*nBlock, "clampMax", node.ClampMax);
        SetPreciseNumber(*nBlock, "coneAngleDegrees", node.ConeAngleDegrees);
        SetPreciseNumber(*nBlock, "springStiffness", node.SpringStiffness);
        SetPreciseNumber(*nBlock, "springDamping", node.SpringDamping);
        nBlock->SetUInt("iterations", node.Iterations);
        SetPreciseNumber(*nBlock, "vecA", node.VecA);
        SetPreciseNumber(*nBlock, "vecB", node.VecB);
        SetPreciseNumber(*nBlock, "vecC", node.VecC);
        SetPreciseNumber(*nBlock, "quatA", glm::vec4(node.QuatA.x, node.QuatA.y, node.QuatA.z, node.QuatA.w));
        SetPreciseNumber(*nBlock, "quatB", glm::vec4(node.QuatB.x, node.QuatB.y, node.QuatB.z, node.QuatB.w));

        if (!node.ChainBones.empty()) {
            nBlock->SetUInt("chainCount", static_cast<uint32_t>(node.ChainBones.size()));
            for (size_t i = 0; i < node.ChainBones.size(); ++i) {
                nBlock->SetString("chain_" + std::to_string(i), node.ChainBones[i]);
            }
        }
        if (!node.InputNodeIds.empty()) {
            nBlock->SetUInt("inputCount", static_cast<uint32_t>(node.InputNodeIds.size()));
            for (size_t i = 0; i < node.InputNodeIds.size(); ++i) {
                nBlock->SetString("input_" + std::to_string(i), node.InputNodeIds[i]);
            }
        }
        if (!node.InputPinNames.empty()) {
            nBlock->SetUInt("inputPinCount", static_cast<uint32_t>(node.InputPinNames.size()));
            for (size_t i = 0; i < node.InputPinNames.size(); ++i) {
                nBlock->SetString("inputPin_" + std::to_string(i), node.InputPinNames[i]);
            }
        }
        return nBlock;
    }

    RigGraphNodeDefinition DecodeRigNodeBlock(const AssetBlock& child) {
        RigGraphNodeDefinition node;
        node.Id = child.GetString("id");
        node.OpCode = StringToRigOpCode(child.GetString("opCode"));
        node.MathOp = static_cast<RigMathSubOp>(child.GetUInt("mathOp", 0u));
        node.PrimaryBone = child.GetString("primaryBone");
        node.SecondaryBone = child.GetString("secondaryBone");
        node.EndBone = child.GetString("endBone");
        node.TargetName = child.GetString("targetName");
        node.ControlName = child.GetString("controlName");
        node.SpaceName = child.GetString("spaceName");
        node.EditorPos = child.GetVec2("editorPos", glm::vec2(0.0f));
        node.AllowMissingOptional = child.GetBool("allowMissingOptional", false);
        node.Weight = child.GetFloat("weight", 1.0f);
        node.ScalarA = child.GetFloat("scalarA", 0.0f);
        node.ScalarB = child.GetFloat("scalarB", 1.0f);
        node.ScalarC = child.GetFloat("scalarC", 0.0f);
        node.ScalarD = child.GetFloat("scalarD", 1.0f);
        node.ClampMin = child.GetFloat("clampMin", 0.0f);
        node.ClampMax = child.GetFloat("clampMax", 1.0f);
        node.ConeAngleDegrees = child.GetFloat("coneAngleDegrees", 45.0f);
        node.SpringStiffness = child.GetFloat("springStiffness", 120.0f);
        node.SpringDamping = child.GetFloat("springDamping", 14.0f);
        node.Iterations = child.GetUInt("iterations", 8u);
        node.VecA = child.GetVec3("vecA", glm::vec3(0.0f));
        node.VecB = child.GetVec3("vecB", glm::vec3(0.0f, 1.0f, 0.0f));
        node.VecC = child.GetVec3("vecC", glm::vec3(0.0f));
        const glm::vec4 qA = child.GetVec4("quatA", glm::vec4(0.0f, 0.0f, 0.0f, 1.0f));
        const glm::vec4 qB = child.GetVec4("quatB", glm::vec4(0.0f, 0.0f, 0.0f, 1.0f));
        node.QuatA = glm::quat(qA.w, qA.x, qA.y, qA.z);
        node.QuatB = glm::quat(qB.w, qB.x, qB.y, qB.z);

        const uint32_t chainCount = std::min<uint32_t>(1024u, child.GetUInt("chainCount", 0u));
        node.ChainBones.reserve(chainCount);
        for (uint32_t i = 0; i < chainCount; ++i) {
            node.ChainBones.push_back(child.GetString("chain_" + std::to_string(i)));
        }
        const uint32_t inputCount = std::min<uint32_t>(64u, child.GetUInt("inputCount", 0u));
        node.InputNodeIds.reserve(inputCount);
        for (uint32_t i = 0; i < inputCount; ++i) {
            node.InputNodeIds.push_back(child.GetString("input_" + std::to_string(i)));
        }
        const uint32_t inputPinCount = std::min<uint32_t>(64u, child.GetUInt("inputPinCount", 0u));
        node.InputPinNames.reserve(inputPinCount);
        for (uint32_t i = 0; i < inputPinCount; ++i) {
            node.InputPinNames.push_back(child.GetString("inputPin_" + std::to_string(i)));
        }
        return node;
    }

} // namespace

    bool AnimationAssetCodec::EncodeRigGraph(const RigGraphDefinition& def, AssetDocument& outDoc) {
        if (!def.Validate()) return false;
        outDoc.Kind = AssetKind::AnimationRigGraph;
        auto root = std::make_shared<AssetBlock>();
        root->Type = "AnimationRigGraph";
        root->SetUInt("version", def.SchemaVersion);
        root->SetString("id", def.Id);
        root->SetString("name", def.Name);
        if (!def.SkeletonRef.empty()) root->SetString("skeletonRef", def.SkeletonRef);
        if (!def.CompatibilitySignature.empty()) root->SetString("signature", def.CompatibilitySignature);

        for (const auto& ctrl : def.Controls) {
            auto cBlock = std::make_shared<AssetBlock>();
            cBlock->Type = "RigControl";
            cBlock->SetString("name", ctrl.Name);
            if (!ctrl.ParentName.empty()) cBlock->SetString("parentName", ctrl.ParentName);
            cBlock->SetUInt("parentSpace", static_cast<uint32_t>(ctrl.ParentSpace));
            cBlock->SetUInt("valueType", static_cast<uint32_t>(ctrl.ValueType));
            EncodeTransformFields(*cBlock, "offset", ctrl.OffsetTransform);
            EncodeTransformFields(*cBlock, "default", ctrl.DefaultTransform);
            SetPreciseNumber(*cBlock, "defaultScalar", ctrl.DefaultScalar);
            if (ctrl.DefaultBool) cBlock->SetBool("defaultBool", true);
            cBlock->SetBool("clampTrans", ctrl.Limits.ClampTranslation);
            SetPreciseNumber(*cBlock, "minTrans", ctrl.Limits.MinTranslation);
            SetPreciseNumber(*cBlock, "maxTrans", ctrl.Limits.MaxTranslation);
            cBlock->SetBool("clampRot", ctrl.Limits.ClampRotationEulerDeg);
            SetPreciseNumber(*cBlock, "minRotDeg", ctrl.Limits.MinRotationDeg);
            SetPreciseNumber(*cBlock, "maxRotDeg", ctrl.Limits.MaxRotationDeg);
            cBlock->SetBool("clampScale", ctrl.Limits.ClampScale);
            SetPreciseNumber(*cBlock, "minScale", ctrl.Limits.MinScale);
            SetPreciseNumber(*cBlock, "maxScale", ctrl.Limits.MaxScale);
            cBlock->SetBool("clampScalar", ctrl.Limits.ClampScalar);
            SetPreciseNumber(*cBlock, "minScalar", ctrl.Limits.MinScalar);
            SetPreciseNumber(*cBlock, "maxScalar", ctrl.Limits.MaxScalar);
            cBlock->SetUInt("shape", static_cast<uint32_t>(ctrl.Shape));
            SetPreciseNumber(*cBlock, "shapeScale", ctrl.ShapeScale);
            SetPreciseNumber(*cBlock, "shapeColor", ctrl.ShapeColor);
            cBlock->SetBool("visible", ctrl.Visible);
            root->Children.push_back(std::move(cBlock));
        }

        for (const auto& n : def.Nulls) {
            auto nb = std::make_shared<AssetBlock>();
            nb->Type = "RigNull";
            nb->SetString("name", n.Name);
            if (!n.ParentBone.empty()) nb->SetString("parentBone", n.ParentBone);
            EncodeTransformFields(*nb, "offset", n.OffsetTransform);
            root->Children.push_back(std::move(nb));
        }

        for (const auto& node : def.Nodes) {
            root->Children.push_back(EncodeRigNodeBlock("RigNode", node));
        }
        for (const auto& node : def.BackwardNodes) {
            root->Children.push_back(EncodeRigNodeBlock("BackwardRigNode", node));
        }

        for (const auto& preset : def.PosePresets) {
            auto pBlock = std::make_shared<AssetBlock>();
            pBlock->Type = "RigPosePreset";
            pBlock->SetString("name", preset.Name);
            for (const auto& e : preset.Entries) {
                auto eBlock = std::make_shared<AssetBlock>();
                eBlock->Type = "Entry";
                eBlock->SetString("controlName", e.ControlName);
                EncodeTransformFields(*eBlock, "xf", e.Transform);
                SetPreciseNumber(*eBlock, "scalar", e.Scalar);
                if (e.BoolValue) eBlock->SetBool("boolValue", true);
                pBlock->Children.push_back(std::move(eBlock));
            }
            root->Children.push_back(std::move(pBlock));
        }

        outDoc.Root = std::move(root);
        return true;
    }

    bool AnimationAssetCodec::DecodeRigGraph(const AssetDocument& doc, RigGraphDefinition& outDef, std::string* outError) {
        if (!doc.Root || doc.Root->Type != "AnimationRigGraph") {
            if (outError) *outError = "Document root is not AnimationRigGraph";
            return false;
        }
        RigGraphDefinition candidate;
        candidate.SchemaVersion = doc.Root->GetUInt("version", kRigGraphSchemaVersionV1);
        candidate.Id = doc.Root->GetString("id");
        candidate.Name = doc.Root->GetString("name");
        candidate.SkeletonRef = doc.Root->GetString("skeletonRef");
        candidate.CompatibilitySignature = doc.Root->GetString("signature");

        for (const auto& child : doc.Root->Children) {
            if (!child) continue;
            if (child->Type == "RigControl") {
                RigControlDefinition ctrl;
                ctrl.Name = child->GetString("name");
                ctrl.ParentName = child->GetString("parentName");
                ctrl.ParentSpace = static_cast<RigSpaceType>(child->GetUInt("parentSpace", 0u));
                ctrl.ValueType = static_cast<RigControlValueType>(child->GetUInt("valueType", 0u));
                ctrl.OffsetTransform = DecodeTransformFields(*child, "offset");
                ctrl.DefaultTransform = DecodeTransformFields(*child, "default");
                ctrl.DefaultScalar = child->GetFloat("defaultScalar", 0.0f);
                ctrl.DefaultBool = child->GetBool("defaultBool", false);
                ctrl.Limits.ClampTranslation = child->GetBool("clampTrans", false);
                ctrl.Limits.MinTranslation = child->GetVec3("minTrans", glm::vec3(-10.0f));
                ctrl.Limits.MaxTranslation = child->GetVec3("maxTrans", glm::vec3(10.0f));
                ctrl.Limits.ClampRotationEulerDeg = child->GetBool("clampRot", false);
                ctrl.Limits.MinRotationDeg = child->GetVec3("minRotDeg", glm::vec3(-180.0f));
                ctrl.Limits.MaxRotationDeg = child->GetVec3("maxRotDeg", glm::vec3(180.0f));
                ctrl.Limits.ClampScale = child->GetBool("clampScale", false);
                ctrl.Limits.MinScale = child->GetVec3("minScale", glm::vec3(0.01f));
                ctrl.Limits.MaxScale = child->GetVec3("maxScale", glm::vec3(10.0f));
                ctrl.Limits.ClampScalar = child->GetBool("clampScalar", false);
                ctrl.Limits.MinScalar = child->GetFloat("minScalar", 0.0f);
                ctrl.Limits.MaxScalar = child->GetFloat("maxScalar", 1.0f);
                ctrl.Shape = static_cast<RigControlShape>(child->GetUInt("shape", 0u));
                ctrl.ShapeScale = child->GetFloat("shapeScale", 0.12f);
                ctrl.ShapeColor = child->GetVec4("shapeColor", glm::vec4(0.95f, 0.72f, 0.22f, 1.0f));
                ctrl.Visible = child->GetBool("visible", true);
                candidate.Controls.push_back(std::move(ctrl));
            } else if (child->Type == "RigNull") {
                RigNullDefinition n;
                n.Name = child->GetString("name");
                n.ParentBone = child->GetString("parentBone");
                n.OffsetTransform = DecodeTransformFields(*child, "offset");
                candidate.Nulls.push_back(std::move(n));
            } else if (child->Type == "RigNode") {
                candidate.Nodes.push_back(DecodeRigNodeBlock(*child));
            } else if (child->Type == "BackwardRigNode") {
                candidate.BackwardNodes.push_back(DecodeRigNodeBlock(*child));
            } else if (child->Type == "RigPosePreset") {
                RigPosePresetDefinition preset;
                preset.Name = child->GetString("name");
                for (const auto& eb : child->Children) {
                    if (!eb || eb->Type != "Entry") continue;
                    RigPosePresetEntry e;
                    e.ControlName = eb->GetString("controlName");
                    e.Transform = DecodeTransformFields(*eb, "xf");
                    e.Scalar = eb->GetFloat("scalar", 0.0f);
                    e.BoolValue = eb->GetBool("boolValue", false);
                    preset.Entries.push_back(std::move(e));
                }
                candidate.PosePresets.push_back(std::move(preset));
            }
        }

        std::vector<std::string> errors;
        if (!candidate.Validate(&errors)) {
            if (outError) *outError = errors.empty() ? "Invalid RigGraphDefinition" : errors.front();
            return false;
        }
        outDef = std::move(candidate);
        return true;
    }

    bool AnimationAssetCodec::SaveRigGraph(const std::string& filepath, const RigGraphDefinition& def, std::string* outError) {
        AssetDocument doc;
        if (!EncodeRigGraph(def, doc)) {
            if (outError) *outError = "Failed to encode RigGraphDefinition";
            return false;
        }
        return FileSystem::WriteIdentifiedTextFile(PathFromUtf8(filepath), AssetDSL::SerializeDocument(doc), outError);
    }

    bool AnimationAssetCodec::LoadRigGraph(const std::string& filepath, RigGraphDefinition& outDef, std::string* outError) {
        std::string content = FileSystem::ReadTextFile(PathFromUtf8(filepath));
        if (content.empty() && !FileSystem::Exists(PathFromUtf8(filepath))) {
            if (outError) *outError = "RigGraph file not found: " + filepath;
            return false;
        }
        AssetDocument doc;
        if (!AssetDSL::ParseSource(content, doc, outError)) {
            return false;
        }
        return DecodeRigGraph(doc, outDef, outError);
    }

    std::vector<AnimationDependencyEdge> AnimationAssetCodec::EnumerateAnimationDependencies(const RigGraphDefinition& def) {
        std::vector<AnimationDependencyEdge> deps;
        if (!def.SkeletonRef.empty()) {
            deps.push_back(AnimationDependencyEdge{
                "skeletonRef",
                def.SkeletonRef,
                AnimationDependencyKind::Skeleton,
                true
            });
        }
        return deps;
    }

} // namespace Kite
