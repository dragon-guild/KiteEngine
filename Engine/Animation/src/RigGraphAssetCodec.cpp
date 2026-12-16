#include <Kite/AnimationAssetCodec.hpp>
#include <Kite/AnimationDocumentCommon.hpp>
#include <Kite/FileSystem.hpp>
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
        return RigGraphOpCode::MathScalar;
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

        for (const auto& node : def.Nodes) {
            auto nBlock = std::make_shared<AssetBlock>();
            nBlock->Type = "RigNode";
            nBlock->SetString("id", node.Id);
            nBlock->SetString("opCode", RigOpCodeToString(node.OpCode));
            nBlock->SetUInt("mathOp", static_cast<uint32_t>(node.MathOp));
            if (!node.PrimaryBone.empty()) nBlock->SetString("primaryBone", node.PrimaryBone);
            if (!node.SecondaryBone.empty()) nBlock->SetString("secondaryBone", node.SecondaryBone);
            if (!node.EndBone.empty()) nBlock->SetString("endBone", node.EndBone);
            if (!node.TargetName.empty()) nBlock->SetString("targetName", node.TargetName);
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
            root->Children.push_back(std::move(nBlock));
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
        candidate.SchemaVersion = doc.Root->GetUInt("version", kRigGraphSchemaVersion);
        candidate.Id = doc.Root->GetString("id");
        candidate.Name = doc.Root->GetString("name");
        candidate.SkeletonRef = doc.Root->GetString("skeletonRef");
        candidate.CompatibilitySignature = doc.Root->GetString("signature");

        for (const auto& child : doc.Root->Children) {
            if (child->Type != "RigNode") continue;
            RigGraphNodeDefinition node;
            node.Id = child->GetString("id");
            node.OpCode = StringToRigOpCode(child->GetString("opCode"));
            node.MathOp = static_cast<RigMathSubOp>(child->GetUInt("mathOp", 0u));
            node.PrimaryBone = child->GetString("primaryBone");
            node.SecondaryBone = child->GetString("secondaryBone");
            node.EndBone = child->GetString("endBone");
            node.TargetName = child->GetString("targetName");
            node.AllowMissingOptional = child->GetBool("allowMissingOptional", false);
            node.Weight = child->GetFloat("weight", 1.0f);
            node.ScalarA = child->GetFloat("scalarA", 0.0f);
            node.ScalarB = child->GetFloat("scalarB", 1.0f);
            node.ScalarC = child->GetFloat("scalarC", 0.0f);
            node.ScalarD = child->GetFloat("scalarD", 1.0f);
            node.ClampMin = child->GetFloat("clampMin", 0.0f);
            node.ClampMax = child->GetFloat("clampMax", 1.0f);
            node.ConeAngleDegrees = child->GetFloat("coneAngleDegrees", 45.0f);
            node.SpringStiffness = child->GetFloat("springStiffness", 120.0f);
            node.SpringDamping = child->GetFloat("springDamping", 14.0f);
            node.Iterations = child->GetUInt("iterations", 8u);
            node.VecA = child->GetVec3("vecA", glm::vec3(0.0f));
            node.VecB = child->GetVec3("vecB", glm::vec3(0.0f, 1.0f, 0.0f));
            node.VecC = child->GetVec3("vecC", glm::vec3(0.0f));
            const glm::vec4 qA = child->GetVec4("quatA", glm::vec4(0.0f, 0.0f, 0.0f, 1.0f));
            const glm::vec4 qB = child->GetVec4("quatB", glm::vec4(0.0f, 0.0f, 0.0f, 1.0f));
            node.QuatA = glm::quat(qA.w, qA.x, qA.y, qA.z);
            node.QuatB = glm::quat(qB.w, qB.x, qB.y, qB.z);

            const uint32_t chainCount = std::min<uint32_t>(1024u, child->GetUInt("chainCount", 0u));
            node.ChainBones.reserve(chainCount);
            for (uint32_t i = 0; i < chainCount; ++i) {
                node.ChainBones.push_back(child->GetString("chain_" + std::to_string(i)));
            }
            const uint32_t inputCount = std::min<uint32_t>(64u, child->GetUInt("inputCount", 0u));
            node.InputNodeIds.reserve(inputCount);
            for (uint32_t i = 0; i < inputCount; ++i) {
                node.InputNodeIds.push_back(child->GetString("input_" + std::to_string(i)));
            }
            candidate.Nodes.push_back(std::move(node));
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
        return FileSystem::WriteIdentifiedTextFile(filepath, AssetDSL::SerializeDocument(doc), outError);
    }

    bool AnimationAssetCodec::LoadRigGraph(const std::string& filepath, RigGraphDefinition& outDef, std::string* outError) {
        std::string content = FileSystem::ReadTextFile(filepath);
        if (content.empty() && !FileSystem::Exists(filepath)) {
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
