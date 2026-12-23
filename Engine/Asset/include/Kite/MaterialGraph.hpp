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
#include <Kite/Export.hpp>

#include <Kite/AssetDSL.hpp>
#include <array>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace Kite {

    enum class MaterialValueType : uint8_t {
        Float,
        Float2,
        Float3,
        Float4,
        MaterialAttributes,
        Texture2D,
        Texture2DArray,
        TextureCube,
        Texture3D
    };

    inline constexpr bool IsMaterialTextureObjectType(MaterialValueType type) noexcept {
        return type == MaterialValueType::Texture2D ||
               type == MaterialValueType::Texture2DArray ||
               type == MaterialValueType::TextureCube ||
               type == MaterialValueType::Texture3D;
    }

    inline constexpr bool IsMaterialNumericType(MaterialValueType type) noexcept {
        return type == MaterialValueType::Float ||
               type == MaterialValueType::Float2 ||
               type == MaterialValueType::Float3 ||
               type == MaterialValueType::Float4;
    }

    struct MaterialValue {
        MaterialValueType Type = MaterialValueType::Float;
        std::vector<float> Components;
        bool operator==(const MaterialValue&) const = default;
    };

    struct MaterialGraphDiagnostic {
        std::string Code;
        std::string Message;
        AssetSourceLocation Source;
        uint64_t NodeID = 0;
        std::string Field;
        std::string Stage;
    };

    struct MaterialGraphParameter {
        std::string Name;
        MaterialValue Default;
        AssetSourceLocation Source;
        std::string Group;
        int32_t SortPriority = 0;
    };

    struct MaterialGraphPin {
        std::string Name;
        MaterialValueType Type = MaterialValueType::Float;
        std::optional<MaterialValue> Default;
        AssetSourceLocation Source;
    };

    using MaterialNodePropertyValue = std::variant<std::string, bool, MaterialValue>;

    struct MaterialNodeProperty {
        std::string Name;
        MaterialNodePropertyValue Value;
        AssetSourceLocation Source;
    };

    struct MaterialGraphNode {
        uint64_t ID = 0;
        std::string Type;
        std::array<float, 2> EditorPosition{};
        // Attributes are node-level fields (e.g. ParameterRef.parameter).
        // Properties are fields inside the authored properties block.
        std::vector<MaterialNodeProperty> Attributes;
        std::vector<MaterialNodeProperty> Properties;
        std::vector<MaterialGraphPin> Inputs;
        std::vector<MaterialGraphPin> Outputs;
        AssetSourceLocation Source;
    };

    enum class MaterialPropertyKind : uint8_t { String, Boolean, Number };

    struct MaterialNodePropertyDefinition {
        std::string Name;
        MaterialPropertyKind Kind = MaterialPropertyKind::String;
        MaterialValueType NumberType = MaterialValueType::Float;
        bool AllowAnyNumberType = false;
        bool Required = true;
        std::optional<MaterialNodePropertyValue> Default;
        std::vector<std::string> AllowedStrings;
        bool AssetPath = false;
        std::string DiagnosticCode = "MG_PROPERTY";
    };

    struct MaterialNodePinDefinition {
        std::string Name;
        // nullopt binds to the parameter selected by ParameterAttribute.
        std::optional<MaterialValueType> Type = MaterialValueType::Float;
        std::optional<MaterialValue> Default; // Initial authoring value when creating nodes.
    };

    struct MaterialNodeSignature {
        std::vector<MaterialNodePinDefinition> Inputs;
        std::vector<MaterialNodePinDefinition> Outputs;
    };

    enum class MaterialNodeRole : uint8_t { Operation, SurfaceOutput };

    struct MaterialNodeDefinition {
        std::string Type;
        uint32_t Revision = 1;
        MaterialNodeRole Role = MaterialNodeRole::Operation;
        std::vector<MaterialNodeSignature> Signatures;
        std::vector<MaterialNodePropertyDefinition> Attributes;
        std::vector<MaterialNodePropertyDefinition> Properties;
        std::optional<std::string> ParameterAttribute;
    };

    // Explicitly owned, copyable schemas: no process-global mutable registration or
    // callbacks into plugin DLLs. Registration rejects duplicate keys and bad schemas.
    class MaterialNodeRegistry {
    public:
        KITE_API bool Register(MaterialNodeDefinition definition, MaterialGraphDiagnostic* error = nullptr);
        KITE_API const MaterialNodeDefinition* Find(std::string_view type) const;
        const std::map<std::string, MaterialNodeDefinition, std::less<>>& Definitions() const noexcept { return m_Definitions; }
        KITE_API static const MaterialNodeRegistry& Builtins();
    private:
        std::map<std::string, MaterialNodeDefinition, std::less<>> m_Definitions;
    };

    struct MaterialGraphEndpoint {
        uint64_t NodeID = 0;
        std::string Pin;
        bool operator==(const MaterialGraphEndpoint&) const = default;
    };

    struct MaterialGraphConnection {
        MaterialGraphEndpoint From;
        MaterialGraphEndpoint To;
        AssetSourceLocation Source;
    };

    enum class MaterialDomain : uint8_t {
        Surface = 0,
        DeferredDecal,
        PostProcess,
        LightFunction,
        UI,
        Volume
    };

    enum class MaterialBlendMode : uint8_t {
        Opaque = 0,
        Masked,
        Translucent,
        Additive,
        Modulate,
        AlphaComposite,
        AlphaHoldout
    };

    using MaterialTranslucencyLighting = TranslucencyLightingMode;

    enum class MaterialPostProcessLocation : uint8_t {
        BeforeTranslucency = 0,
        BeforeBloom,
        ReplacingTonemapper,
        AfterTonemapping
    };

    enum class MaterialDecalOutputMask : uint32_t {
        None = 0u,
        Color = 1u << 0,
        Normal = 1u << 1,
        RoughnessMetallicSpecular = 1u << 2,
        Emissive = 1u << 3,
        All = Color | Normal | RoughnessMetallicSpecular | Emissive
    };

    struct MaterialPostProcessSettings {
        std::string Location = "BeforeBloom";
        int32_t Priority = 0;
        bool operator==(const MaterialPostProcessSettings&) const = default;
    };

    struct MaterialDecalSettings {
        uint32_t OutputMask = static_cast<uint32_t>(MaterialDecalOutputMask::All);
        int32_t SortPriority = 0;
        bool operator==(const MaterialDecalSettings&) const = default;
    };

    // Authored state. Saving never removes unused nodes, parameters, or defaults.
    struct MaterialGraphDocument {
        uint64_t Identity = 0;
        uint32_t SchemaVersion = 1;
        std::string Name;
        std::string ShadingModel = "DefaultLit";
        std::vector<std::string> ShadingModels;
        std::string SubsurfaceProfilePath;
        std::string SurfaceType = "Opaque";
        std::string CullMode = "Back";
        bool DepthWrite = true;
        // Additive Schema v2 fields (omitted when all hold default values so v1 saves byte-identically)
        std::string Domain = "Surface";
        std::string BlendMode;
        std::vector<std::string> Usage;
        std::string TranslucencyLighting = "SurfaceForward";
        int32_t SortPriority = 0;
        bool RenderAfterDOF = false;
        MaterialPostProcessSettings PostProcess{};
        MaterialDecalSettings Decal{};
        std::vector<MaterialGraphParameter> Parameters;
        std::vector<MaterialGraphNode> Nodes;
        std::vector<MaterialGraphConnection> Connections;
        AssetSourceLocation Source;
    };

    enum class MaterialInputConversion : uint8_t { Exact, ScalarSplat };

    struct MaterialIRInput {
        std::string Name;
        MaterialValueType Type = MaterialValueType::Float;
        std::optional<MaterialValue> Default;
        std::optional<MaterialGraphEndpoint> Connection;
        MaterialInputConversion Conversion = MaterialInputConversion::Exact;
    };

    struct MaterialIRNode {
        uint64_t ID = 0;
        std::string Type;
        uint32_t DefinitionRevision = 0;
        std::vector<std::pair<std::string, MaterialNodePropertyValue>> Attributes;
        std::vector<std::pair<std::string, MaterialNodePropertyValue>> Properties;
        std::vector<MaterialIRInput> Inputs;
        // No editor positions, source locations, or authored defaults on outputs.
        std::vector<std::pair<std::string, MaterialValueType>> Outputs;
    };

    // Validated CPU compiler input; independent of RHI, Editor and shader languages.
    struct MaterialGraphIR {
        uint64_t OutputNode = 0;
        std::string ShadingModel = "DefaultLit";
        std::vector<std::string> ShadingModels;
        std::string SubsurfaceProfilePath;
        std::string SurfaceType = "Opaque";
        std::string Domain = "Surface";
        std::string BlendMode = "Opaque";
        std::string TranslucencyLighting = "SurfaceForward";
        int32_t SortPriority = 0;
        bool RenderAfterDOF = false;
        MaterialPostProcessSettings PostProcess{};
        std::vector<std::string> Usage;
        std::vector<MaterialIRNode> Nodes; // Reachable nodes, deterministic topological order.
        std::vector<MaterialGraphParameter> Parameters; // Used keys, sorted by name.
        std::vector<std::string> ReferencedFunctions;
        // Full canonical semantic description, not a GPU shader/pipeline cache key.
        // Includes effective defaults and render state; excludes layout and unused data.
        std::string SemanticKey;
    };

    KITE_API bool IsValidMaterialDomain(std::string_view domain);
    KITE_API bool IsValidMaterialBlendMode(std::string_view blendMode);
    KITE_API bool IsValidMaterialUsageFlag(std::string_view usage);
    KITE_API bool IsValidMaterialTranslucencyLighting(std::string_view mode);
    KITE_API bool IsValidMaterialPostProcessLocation(std::string_view loc);
    KITE_API std::string DeriveBlendModeFromSurfaceType(std::string_view surfaceType);
    KITE_API std::string DeriveSurfaceTypeFromBlendMode(std::string_view blendMode);
    KITE_API bool UsesMaterialGraphSchemaV2(const MaterialGraphDocument& doc);
    KITE_API bool ValidateMaterialGraphDomainContract(
        const MaterialGraphDocument& doc,
        MaterialGraphDiagnostic* outError = nullptr);

    class MaterialGraph {
    public:
        KITE_API static MaterialGraphDocument Create(std::string name);
        // All output arguments remain unchanged on failure. Diagnostics are first-error.
        KITE_API static bool Parse(std::string_view source, MaterialGraphDocument& outDocument,
                          MaterialGraphDiagnostic* error = nullptr,
                          const MaterialNodeRegistry& registry = MaterialNodeRegistry::Builtins());
        KITE_API static bool Validate(const MaterialGraphDocument& document, MaterialGraphIR& outIR,
                             MaterialGraphDiagnostic* error = nullptr,
                             const MaterialNodeRegistry& registry = MaterialNodeRegistry::Builtins());
        KITE_API static bool Serialize(const MaterialGraphDocument& document, std::string& outSource,
                              MaterialGraphDiagnostic* error = nullptr,
                              const MaterialNodeRegistry& registry = MaterialNodeRegistry::Builtins());
        KITE_API static bool Load(const std::filesystem::path& path, MaterialGraphDocument& outDocument,
                         MaterialGraphDiagnostic* error = nullptr,
                         const MaterialNodeRegistry& registry = MaterialNodeRegistry::Builtins());
        KITE_API static bool Save(const std::filesystem::path& path, const MaterialGraphDocument& document,
                         MaterialGraphDiagnostic* error = nullptr,
                         const MaterialNodeRegistry& registry = MaterialNodeRegistry::Builtins());
        // Applies compile-time StaticSwitch boolean overrides onto a copy of document,
        // leaving non-matching nodes and authored metadata intact.
        KITE_API static MaterialGraphDocument ApplyStaticSwitchOverrides(
            const MaterialGraphDocument& document,
            const std::vector<std::pair<std::string, bool>>& overrides);
        // Sets activeQuality on QualitySwitch nodes (valid tiers: Default, Low, Medium, High, Ultra).
        KITE_API static MaterialGraphDocument ApplyQualityOverride(
            const MaterialGraphDocument& document,
            std::string_view qualityTier);
        // Sets activeShadingPath on ShadingPathSwitch nodes; when onlyWhenDefault is true,
        // nodes already pinned (e.g. Preview) are left unchanged.
        KITE_API static MaterialGraphDocument ApplyShadingPathOverride(
            const MaterialGraphDocument& document,
            std::string_view shadingPath,
            bool onlyWhenDefault = true);
    };
}
