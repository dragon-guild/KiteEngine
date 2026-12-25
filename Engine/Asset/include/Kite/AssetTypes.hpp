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

#pragma once
#include <Kite/Path.hpp>
#include <Kite/Types.hpp>
#include <Kite/AssetDSL.hpp>
#include <string>
#include <string_view>
#include <filesystem>
#include <algorithm>

namespace Kite {

    enum class AssetType : uint16_t {
        None = 0,
        Scene,
        Mesh,
        Prefab,
        Material,
        PhysicsMaterial,
        PhysicsRagdoll,
        Script,
        Texture,
        Audio,
        Font,
        ParticleEmitter,
        Canvas,
        Terrain,
        Skeleton,
        SkeletalMesh,
        AnimationClip,
        AnimatorController,
        AnimationRetargetProfile,
        AnimationMontage,
        AnimationRigGraph,
        NavMesh,
        FoliageSpecies,
        MaterialInstance,
        MaterialFunction,
        PoseSearchDatabase,
        PoseSearchSchema,
        MirrorDataTable,
        ChooserTable,
        VectorField,
        BehaviorTree,
        SoundCue,
        WeatherProfile,
        VehicleBlueprint,
        AirfoilProfile
    };

    inline const char* AssetTypeToString(AssetType type) {
        switch (type) {
            case AssetType::Scene:           return "Scene";
            case AssetType::Mesh:            return "Mesh";
            case AssetType::Prefab:          return "Prefab";
            case AssetType::Material:        return "Material";
            case AssetType::PhysicsMaterial: return "PhysicsMaterial";
            case AssetType::PhysicsRagdoll:  return "PhysicsRagdoll";
            case AssetType::Script:          return "Script";
            case AssetType::Texture:         return "Texture";
            case AssetType::Audio:           return "Audio";
            case AssetType::Font:            return "Font";
            case AssetType::ParticleEmitter: return "ParticleEmitter";
            case AssetType::Canvas:          return "Canvas";
            case AssetType::Terrain:         return "Terrain";
            case AssetType::Skeleton:        return "Skeleton";
            case AssetType::SkeletalMesh:    return "SkeletalMesh";
            case AssetType::AnimationClip:   return "AnimationClip";
            case AssetType::AnimatorController: return "AnimatorController";
            case AssetType::AnimationRetargetProfile: return "AnimationRetargetProfile";
            case AssetType::AnimationMontage: return "AnimationMontage";
            case AssetType::AnimationRigGraph: return "AnimationRigGraph";
            case AssetType::NavMesh:         return "NavMesh";
            case AssetType::FoliageSpecies:  return "FoliageSpecies";
            case AssetType::MaterialInstance: return "MaterialInstance";
            case AssetType::MaterialFunction: return "MaterialFunction";
            case AssetType::PoseSearchDatabase: return "PoseSearchDatabase";
            case AssetType::PoseSearchSchema: return "PoseSearchSchema";
            case AssetType::MirrorDataTable: return "MirrorDataTable";
            case AssetType::ChooserTable: return "ChooserTable";
            case AssetType::VectorField:      return "VectorField";
            case AssetType::BehaviorTree:     return "BehaviorTree";
            case AssetType::SoundCue:         return "SoundCue";
            case AssetType::WeatherProfile:   return "WeatherProfile";
            case AssetType::VehicleBlueprint: return "VehicleBlueprint";
            case AssetType::AirfoilProfile:   return "AirfoilProfile";
            case AssetType::None:
            default:                         return "None";
        }
    }

    inline AssetType AssetTypeFromString(std::string_view typeStr) {
        if (typeStr == "Scene")                                  return AssetType::Scene;
        if (typeStr == "Mesh")                                   return AssetType::Mesh;
        if (typeStr == "Prefab")                                 return AssetType::Prefab;
        if (typeStr == "Material")                               return AssetType::Material;
        if (typeStr == "PhysicsMaterial")                        return AssetType::PhysicsMaterial;
        if (typeStr == "PhysicsRagdoll")                         return AssetType::PhysicsRagdoll;
        if (typeStr == "Script")                                 return AssetType::Script;
        if (typeStr == "Texture" || typeStr == "Texture2D")      return AssetType::Texture;
        if (typeStr == "Audio")                                  return AssetType::Audio;
        if (typeStr == "Font")                                   return AssetType::Font;
        if (typeStr == "ParticleEmitter" || typeStr == "VFX")    return AssetType::ParticleEmitter;
        if (typeStr == "Canvas" || typeStr == "UI")              return AssetType::Canvas;
        if (typeStr == "Terrain")                                return AssetType::Terrain;
        if (typeStr == "Skeleton")                               return AssetType::Skeleton;
        if (typeStr == "SkeletalMesh")                           return AssetType::SkeletalMesh;
        if (typeStr == "AnimationClip" || typeStr == "Animation") return AssetType::AnimationClip;
        if (typeStr == "AnimatorController" || typeStr == "Animator") return AssetType::AnimatorController;
        if (typeStr == "AnimationRetargetProfile" || typeStr == "RetargetProfile") return AssetType::AnimationRetargetProfile;
        if (typeStr == "AnimationMontage" || typeStr == "Montage") return AssetType::AnimationMontage;
        if (typeStr == "AnimationRigGraph" || typeStr == "RigGraph") return AssetType::AnimationRigGraph;
        if (typeStr == "NavMesh")                                return AssetType::NavMesh;
        if (typeStr == "FoliageSpecies")                         return AssetType::FoliageSpecies;
        if (typeStr == "MaterialInstance")                       return AssetType::MaterialInstance;
        if (typeStr == "MaterialFunction")                       return AssetType::MaterialFunction;
        if (typeStr == "PoseSearchDatabase")                     return AssetType::PoseSearchDatabase;
        if (typeStr == "PoseSearchSchema")                       return AssetType::PoseSearchSchema;
        if (typeStr == "MirrorDataTable")                        return AssetType::MirrorDataTable;
        if (typeStr == "ChooserTable")                           return AssetType::ChooserTable;
        if (typeStr == "VectorField")                            return AssetType::VectorField;
        if (typeStr == "BehaviorTree")                           return AssetType::BehaviorTree;
        if (typeStr == "SoundCue")                               return AssetType::SoundCue;
        if (typeStr == "WeatherProfile")                         return AssetType::WeatherProfile;
        if (typeStr == "VehicleBlueprint")                       return AssetType::VehicleBlueprint;
        if (typeStr == "AirfoilProfile")                         return AssetType::AirfoilProfile;
        return AssetType::None;
    }

    inline AssetType GetAssetTypeFromPath(const std::filesystem::path& path) {
        std::string ext = path.extension().string();
        std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return std::tolower(c); });

        if (ext == ".kitescene") return AssetType::Scene;
        if (ext == ".kiteasset") {
            AssetKind kind = AssetDSL::PeekAssetKindFromFile(PathToUtf8(path));
            switch (kind) {
                case AssetKind::Material:        return AssetType::Material;
                case AssetKind::ParticleEmitter: return AssetType::ParticleEmitter;
                case AssetKind::Texture:         return AssetType::Texture;
                case AssetKind::Canvas:          return AssetType::Canvas;
                case AssetKind::Mesh:            return AssetType::Mesh;
                case AssetKind::Terrain:         return AssetType::Terrain;
                case AssetKind::PhysicsMaterial: return AssetType::PhysicsMaterial;
                case AssetKind::PhysicsRagdoll:  return AssetType::PhysicsRagdoll;
                case AssetKind::Skeleton:        return AssetType::Skeleton;
                case AssetKind::SkeletalMesh:    return AssetType::SkeletalMesh;
                case AssetKind::AnimationClip:   return AssetType::AnimationClip;
                case AssetKind::AnimatorController: return AssetType::AnimatorController;
                case AssetKind::AnimationRetargetProfile: return AssetType::AnimationRetargetProfile;
                case AssetKind::AnimationMontage: return AssetType::AnimationMontage;
                case AssetKind::AnimationRigGraph: return AssetType::AnimationRigGraph;
                case AssetKind::Prefab:          return AssetType::Prefab;
                case AssetKind::NavMesh:         return AssetType::NavMesh;
                case AssetKind::FoliageSpecies:  return AssetType::FoliageSpecies;
                case AssetKind::MaterialInstance: return AssetType::MaterialInstance;
                case AssetKind::MaterialFunction: return AssetType::MaterialFunction;
                case AssetKind::PoseSearchDatabase: return AssetType::PoseSearchDatabase;
                case AssetKind::PoseSearchSchema: return AssetType::PoseSearchSchema;
                case AssetKind::MirrorDataTable: return AssetType::MirrorDataTable;
                case AssetKind::ChooserTable: return AssetType::ChooserTable;
                case AssetKind::VectorField:      return AssetType::VectorField;
                case AssetKind::BehaviorTree:     return AssetType::BehaviorTree;
                case AssetKind::SoundCue:         return AssetType::SoundCue;
                case AssetKind::WeatherProfile:   return AssetType::WeatherProfile;
                case AssetKind::VehicleBlueprint: return AssetType::VehicleBlueprint;
                case AssetKind::AirfoilProfile:   return AssetType::AirfoilProfile;
                default:                         return AssetType::None;
            }
        }
        if (ext == ".obj" || ext == ".gltf" || ext == ".glb" || ext == ".fbx") return AssetType::Mesh;
        if (ext == ".kiteterrain") return AssetType::Terrain;
        if (ext == ".kitenav") return AssetType::NavMesh;
        if (ext == ".hpp" || ext == ".cpp" || ext == ".cs" || ext == ".lua") return AssetType::Script;
        if (ext == ".png" || ext == ".jpg" || ext == ".jpeg" || ext == ".tga" || ext == ".bmp" || ext == ".hdr" ||
            ext == ".ies" || ext == ".cube") return AssetType::Texture;
        if (ext == ".wav" || ext == ".mp3" || ext == ".ogg" || ext == ".flac") return AssetType::Audio;
        if (ext == ".ttf" || ext == ".otf") return AssetType::Font;

        return AssetType::None;
    }

}
