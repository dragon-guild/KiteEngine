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

#include <Kite/MaterialGraph.hpp>
#include <Kite/MaterialCustomHLSL.hpp>
#include <Kite/MaterialSwitchAndDerivatives.hpp>
#include <Kite/MaterialInstanceAndCustomUV.hpp>
#include <Kite/MaterialShadingModelFromExpression.hpp>
#include <Kite/MaterialFunction.hpp>
#include "MaterialGraphInternal.hpp"
#include <Kite/FileSystem.hpp>
#include <Kite/UUID.hpp>
#include <algorithm>
#include <charconv>
#include <cctype>
#include <cmath>
#include <iomanip>
#include <locale>
#include <limits>
#include <map>
#include <set>
#include <sstream>

namespace Kite {
namespace {
    using Location = AssetSourceLocation;
    using ValueType = MaterialValueType;

    [[noreturn]] void Fail(std::string code, std::string message, Location source = {},
                           uint64_t node = 0, std::string field = {}) {
        throw MaterialGraphDiagnostic{std::move(code), std::move(message), source, node, std::move(field)};
    }

    template<class F> bool Checked(MaterialGraphDiagnostic* error, F&& operation) {
        if (error) *error = {};
        try { operation(); return true; }
        catch (const MaterialGraphDiagnostic& diagnostic) {
            if (error) {
                *error = diagnostic;
                if (error->Stage.empty()) error->Stage = "Validation";
            }
            return false;
        }
        catch (const std::filesystem::filesystem_error& failure) {
            if (error) *error = {"MG_IO", failure.what(), {}, 0, {}, "Validation"};
            return false;
        }
    }

    size_t Width(ValueType type) {
        switch (type) {
            case ValueType::Float: return 1;
            case ValueType::Float2: return 2;
            case ValueType::Float3: return 3;
            case ValueType::Float4: return 4;
            case ValueType::MaterialAttributes:
            case ValueType::Texture2D:
            case ValueType::Texture2DArray:
            case ValueType::TextureCube:
            case ValueType::Texture3D:
                return 0;
        }
        Fail("MG_TYPE", "Unsupported value type");
    }

    std::string TypeName(ValueType type) {
        switch (type) {
            case ValueType::Float: return "Float";
            case ValueType::Float2: return "Float2";
            case ValueType::Float3: return "Float3";
            case ValueType::Float4: return "Float4";
            case ValueType::MaterialAttributes: return "MaterialAttributes";
            case ValueType::Texture2D: return "Texture2D";
            case ValueType::Texture2DArray: return "Texture2DArray";
            case ValueType::TextureCube: return "TextureCube";
            case ValueType::Texture3D: return "Texture3D";
        }
        Fail("MG_TYPE", "Unsupported value type");
    }

    ValueType ParseType(const std::string& text, Location source) {
        for (auto type : {
                ValueType::Float,
                ValueType::Float2,
                ValueType::Float3,
                ValueType::Float4,
                ValueType::MaterialAttributes,
                ValueType::Texture2D,
                ValueType::Texture2DArray,
                ValueType::TextureCube,
                ValueType::Texture3D}) {
            if (text == TypeName(type)) return type;
        }
        Fail("MG_TYPE", "Unsupported value type '" + text + "'", source);
    }

    std::string_view TrimValue(std::string_view value) {
        while (!value.empty() && std::isspace(static_cast<unsigned char>(value.front()))) value.remove_prefix(1);
        while (!value.empty() && std::isspace(static_cast<unsigned char>(value.back()))) value.remove_suffix(1);
        return value;
    }

    uint64_t Unsigned(std::string_view text, Location source) {
        uint64_t value = 0;
        auto [end, ec] = std::from_chars(text.data(), text.data()+text.size(), value);
        if (ec != std::errc{} || end != text.data()+text.size() || text.empty())
            Fail("MG_NUMBER", "Expected an unsigned 64-bit integer", source);
        return value;
    }

    float Number(std::string_view text, Location source) {
        text = TrimValue(text);
        float value = 0;
        auto [end, ec] = std::from_chars(text.data(), text.data()+text.size(), value);
        if (ec != std::errc{} || end != text.data()+text.size() || text.empty() || !std::isfinite(value))
            Fail("MG_NUMBER", "Expected a finite Float value", source);
        return value;
    }

    MaterialValue Value(std::string_view text, ValueType type, Location source) {
        text = TrimValue(text);
        MaterialValue value{type, {}};
        if (type == ValueType::MaterialAttributes || IsMaterialTextureObjectType(type)) {
            if (text == "[]" || text == "default") return value;
            Fail("MG_VALUE", "Expected [] or default for non-numeric type", source);
        }
        if (type == ValueType::Float) value.Components.push_back(Number(text, source));
        else {
            if (text.size() < 2 || text.front() != '[' || text.back() != ']')
                Fail("MG_VALUE", "Expected a vector for " + TypeName(type), source);
            text.remove_prefix(1); text.remove_suffix(1);
            while (true) {
                const auto comma = text.find(',');
                value.Components.push_back(Number(text.substr(0, comma), source));
                if (comma == std::string_view::npos) break;
                text.remove_prefix(comma+1);
            }
        }
        if (value.Components.size() != Width(type)) Fail("MG_VALUE", "Incorrect vector width", source);
        return value;
    }

    MaterialValue PolyNumberValue(std::string_view text, Location source) {
        text = TrimValue(text);
        if (text.empty()) Fail("MG_VALUE", "Expected a finite numeric scalar or vector", source);
        if (text.front() != '[') return Value(text, ValueType::Float, source);
        if (text.size() < 2 || text.back() != ']')
            Fail("MG_VALUE", "Expected a bracketed vector for polymorphic numeric property", source);
        std::string_view inner = text.substr(1, text.size() - 2);
        std::vector<float> components;
        while (true) {
            const auto comma = inner.find(',');
            components.push_back(Number(inner.substr(0, comma), source));
            if (comma == std::string_view::npos) break;
            inner.remove_prefix(comma + 1);
        }
        if (components.size() < 2 || components.size() > 4)
            Fail("MG_VALUE", "Vector properties must have 2, 3, or 4 components", source);
        const ValueType type = static_cast<ValueType>(components.size() - 1);
        return MaterialValue{type, std::move(components)};
    }

    void CheckValue(const MaterialValue& value, ValueType expected, Location source) {
        if (value.Type != expected || value.Components.size() != Width(expected) ||
            !std::all_of(value.Components.begin(), value.Components.end(), [](float v){return std::isfinite(v);}))
            Fail("MG_VALUE", "Default value must match its declared finite type", source);
    }

    void CheckString(const std::string& value, Location source) {
        for (unsigned char c : value) if (c < 32 && c != '\n' && c != '\r' && c != '\t' && c != '\b' && c != '\f')
            Fail("MG_STRING", "String contains an unsupported control character", source);
    }

    std::string FormatValue(const MaterialValue& value) {
        std::ostringstream out;
        out.imbue(std::locale::classic());
        out << std::setprecision(std::numeric_limits<float>::max_digits10);
        if (value.Type != ValueType::Float) out << '[';
        for (size_t i = 0; i < value.Components.size(); ++i) {
            if (i) out << ", ";
            out << (value.Components[i] == 0 ? 0.0f : value.Components[i]);
        }
        if (value.Type != ValueType::Float) out << ']';
        return out.str();
    }

    void Fields(const AssetBlock& block, std::initializer_list<std::string_view> properties,
                std::initializer_list<std::string_view> children = {}) {
        for (const auto& property : block.Properties)
            if (std::find(properties.begin(), properties.end(), property.Key) == properties.end())
                Fail("MG_FIELD", "Unsupported property '" + property.Key + "' in " + block.Type, property.Source);
        for (const auto& child : block.Children)
            if (std::find(children.begin(), children.end(), child->Type) == children.end())
                Fail("MG_FIELD", "Unsupported block '" + child->Type + "' in " + block.Type, child->Source);
    }

    const AssetProperty& Property(const AssetBlock& block, const std::string& name) {
        const auto* property = block.GetProperty(name);
        if (!property) Fail("MG_FIELD", "Missing property '" + name + "' in " + block.Type, block.Source);
        return *property;
    }

    std::string String(const AssetBlock& block, const std::string& name) {
        const auto& property = Property(block, name);
        if (property.RawValue.size() < 2 || property.RawValue.front() != '"' || property.RawValue.back() != '"')
            Fail("MG_STRING", "Expected quoted string for '" + name + "'", property.Source);
        return property.AsString();
    }

    const AssetBlock* Child(const AssetBlock& block, const std::string& name, bool required = true) {
        const AssetBlock* result = nullptr;
        for (const auto& child : block.Children) if (child->Type == name) {
            if (result) Fail("MG_BLOCK", "Duplicate block '" + name + "'", child->Source);
            result = child.get();
        }
        if (!result && required) Fail("MG_BLOCK", "Missing block '" + name + "'", block.Source);
        return result;
    }

    std::vector<MaterialGraphPin> Pins(const AssetBlock* block) {
        std::vector<MaterialGraphPin> pins;
        if (!block) return pins;
        Fields(*block, {}, {"Pin"});
        for (const auto& child : block->Children) {
            Fields(*child, {"name", "type", "default"});
            MaterialGraphPin pin;
            pin.Name = String(*child, "name"); pin.Source = child->Source;
            pin.Type = ParseType(String(*child, "type"), Property(*child, "type").Source);
            if (const auto* property = child->GetProperty("default")) pin.Default = Value(property->RawValue, pin.Type, property->Source);
            pins.push_back(std::move(pin));
        }
        return pins;
    }

    MaterialGraphEndpoint Endpoint(const AssetProperty& property) {
        const auto text = property.AsString();
        if (property.RawValue.empty() || property.RawValue.front() != '"')
            Fail("MG_ENDPOINT", "Connection endpoints must be quoted nodeId.pin strings", property.Source);
        const auto dot = text.find('.');
        if (dot == std::string::npos || dot+1 == text.size() || text.find('.', dot+1) != std::string::npos)
            Fail("MG_ENDPOINT", "Expected nodeId.pin endpoint", property.Source);
        return {Unsigned(std::string_view(text).substr(0, dot), property.Source), text.substr(dot+1)};
    }

    const MaterialNodePropertyDefinition* FindPropertySchema(const std::vector<MaterialNodePropertyDefinition>& schemas, const std::string& name) {
        const auto found = std::find_if(schemas.begin(), schemas.end(), [&](const auto& p){return p.Name == name;});
        return found == schemas.end() ? nullptr : &*found;
    }

    MaterialNodeProperty DecodeProperty(const AssetProperty& property, const std::vector<MaterialNodePropertyDefinition>& schemas) {
        const auto* schema = FindPropertySchema(schemas, property.Key);
        if (!schema) Fail("MG_FIELD", "Property is not declared by node definition", property.Source, 0, property.Key);
        MaterialNodeProperty result; result.Name = property.Key; result.Source = property.Source;
        switch (schema->Kind) {
            case MaterialPropertyKind::String:
                if (property.RawValue.size() < 2 || property.RawValue.front() != '"' || property.RawValue.back() != '"')
                    Fail("MG_STRING", "Expected quoted node property", property.Source, 0, property.Key);
                result.Value = property.AsString(); break;
            case MaterialPropertyKind::Boolean:
                if (property.RawValue != "true" && property.RawValue != "false") Fail("MG_BOOL", "Expected Boolean node property", property.Source, 0, property.Key);
                result.Value = property.RawValue == "true"; break;
            case MaterialPropertyKind::Number:
                result.Value = schema->AllowAnyNumberType
                    ? PolyNumberValue(property.RawValue, property.Source)
                    : Value(property.RawValue, schema->NumberType, property.Source);
                break;
        }
        return result;
    }

    std::string FormatProperty(const MaterialNodePropertyValue& property) {
        if (const auto* text = std::get_if<std::string>(&property)) return AssetDSL::QuoteString(*text);
        if (const auto* boolean = std::get_if<bool>(&property)) return *boolean ? "true" : "false";
        return FormatValue(std::get<MaterialValue>(property));
    }

    MaterialGraphDocument Decode(const AssetDocument& asset, uint64_t identity, const MaterialNodeRegistry& registry) {
        const auto& root = *asset.Root;
        if (root.Type != "Material") Fail("MG_ROOT", "Expected Material root", root.Source);
        Fields(root,
               {"schemaVersion", "name", "type", "shadingModel", "subsurfaceProfile", "surfaceType", "cullMode", "depthWrite",
                "domain", "blendMode", "translucencyLighting", "sortPriority", "renderAfterDOF"},
               {"Parameters", "Graph", "Usage", "ShadingModels", "PostProcess", "Decal"});
        MaterialGraphDocument doc;
        doc.Identity = identity; doc.Source = root.Source;
        const auto version = Unsigned(Property(root, "schemaVersion").RawValue, Property(root, "schemaVersion").Source);
        if (version != 1 && version != 2) Fail("MG_VERSION", "Unsupported Material Graph schemaVersion", Property(root, "schemaVersion").Source);
        doc.SchemaVersion = static_cast<uint32_t>(version);
        if (String(root, "type") != "Graph") Fail("MG_ROOT", "Material type must be Graph", Property(root, "type").Source);
        doc.Name = String(root, "name"); doc.ShadingModel = String(root, "shadingModel");
        doc.SurfaceType = String(root, "surfaceType"); doc.CullMode = String(root, "cullMode");
        const auto& depth = Property(root, "depthWrite");
        if (depth.RawValue != "true" && depth.RawValue != "false") Fail("MG_BOOL", "depthWrite must be true or false", depth.Source);
        doc.DepthWrite = depth.RawValue == "true";

        if (const auto* domainProp = root.GetProperty("domain")) {
            doc.Domain = String(root, "domain");
        }
        if (root.GetProperty("subsurfaceProfile")) {
            doc.SubsurfaceProfilePath = String(root, "subsurfaceProfile");
        }
        if (const auto* blendProp = root.GetProperty("blendMode")) {
            doc.BlendMode = String(root, "blendMode");
        }
        if (const auto* transProp = root.GetProperty("translucencyLighting")) {
            doc.TranslucencyLighting = String(root, "translucencyLighting");
        }
        if (const auto* sortProp = root.GetProperty("sortPriority")) {
            doc.SortPriority = sortProp->AsInt(0);
        }
        if (const auto* dofProp = root.GetProperty("renderAfterDOF")) {
            if (dofProp->RawValue != "true" && dofProp->RawValue != "false") {
                Fail("MG_BOOL", "renderAfterDOF must be true or false", dofProp->Source);
            }
            doc.RenderAfterDOF = (dofProp->RawValue == "true");
        }
        if (const auto* usageBlock = Child(root, "Usage", false)) {
            Fields(*usageBlock, {}, {"Entry"});
            for (const auto& entry : usageBlock->Children) {
                Fields(*entry, {"name"});
                doc.Usage.push_back(String(*entry, "name"));
            }
        }
        if (const auto* shadingModelsBlock = Child(root, "ShadingModels", false)) {
            Fields(*shadingModelsBlock, {}, {"Entry"});
            for (const auto& entry : shadingModelsBlock->Children) {
                Fields(*entry, {"name"});
                doc.ShadingModels.push_back(String(*entry, "name"));
            }
        }
        if (const auto* ppBlock = Child(root, "PostProcess", false)) {
            Fields(*ppBlock, {"location", "priority"});
            if (ppBlock->GetProperty("location")) {
                doc.PostProcess.Location = String(*ppBlock, "location");
            }
            if (const auto* prio = ppBlock->GetProperty("priority")) {
                doc.PostProcess.Priority = prio->AsInt(0);
            }
        }
        if (const auto* decalBlock = Child(root, "Decal", false)) {
            Fields(*decalBlock, {"color", "normal", "roughnessMetallicSpecular", "emissive", "sortPriority"});
            uint32_t mask = static_cast<uint32_t>(MaterialDecalOutputMask::All);
            auto applyFlag = [&](const char* key, MaterialDecalOutputMask bit) {
                if (const auto* prop = decalBlock->GetProperty(key)) {
                    if (prop->RawValue != "true" && prop->RawValue != "false") {
                        Fail("MG_BOOL", std::string(key) + " must be true or false", prop->Source);
                    }
                    if (prop->RawValue == "true") mask |= static_cast<uint32_t>(bit);
                    else mask &= ~static_cast<uint32_t>(bit);
                }
            };
            applyFlag("color", MaterialDecalOutputMask::Color);
            applyFlag("normal", MaterialDecalOutputMask::Normal);
            applyFlag("roughnessMetallicSpecular", MaterialDecalOutputMask::RoughnessMetallicSpecular);
            applyFlag("emissive", MaterialDecalOutputMask::Emissive);
            doc.Decal.OutputMask = mask;
            if (const auto* sp = decalBlock->GetProperty("sortPriority")) {
                doc.Decal.SortPriority = sp->AsInt(0);
            }
        }
        const auto* parameters = Child(root, "Parameters");
        Fields(*parameters, {}, {"Parameter"});
        for (const auto& block : parameters->Children) {
            Fields(*block, {"name", "type", "default", "group", "sortPriority"});
            const auto type = ParseType(String(*block, "type"), Property(*block, "type").Source);
            const auto& value = Property(*block, "default");
            MaterialGraphParameter param{String(*block, "name"), Value(value.RawValue, type, value.Source), block->Source};
            if (const auto* grp = block->GetProperty("group")) {
                param.Group = grp->AsString();
            }
            if (const auto* sp = block->GetProperty("sortPriority")) {
                param.SortPriority = sp->AsInt(0);
            }
            doc.Parameters.push_back(std::move(param));
        }
        const auto* graph = Child(root, "Graph");
        Fields(*graph, {}, {"Node", "Connections"});
        for (const auto& block : graph->Children) if (block->Type == "Node") {
            for (const auto& child : block->Children)
                if (child->Type != "inputs" && child->Type != "outputs" && child->Type != "properties")
                    Fail("MG_FIELD", "Unsupported node block", child->Source);
            MaterialGraphNode node;
            node.Source = block->Source;
            node.ID = Unsigned(Property(*block, "id").RawValue, Property(*block, "id").Source);
            node.Type = String(*block, "type");
            const auto* definition = registry.Find(node.Type);
            if (!definition) Fail("MG_NODE", "Unregistered node type '" + node.Type + "'", node.Source, node.ID);
            const auto& position = Property(*block, "editorPos");
            const auto coordinates = Value(position.RawValue, ValueType::Float2, position.Source);
            std::copy_n(coordinates.Components.begin(), 2, node.EditorPosition.begin());
            for (const auto& property : block->Properties)
                if (property.Key != "id" && property.Key != "type" && property.Key != "editorPos")
                    node.Attributes.push_back(DecodeProperty(property, definition->Attributes));
            node.Inputs = Pins(Child(*block, "inputs", false));
            node.Outputs = Pins(Child(*block, "outputs", false));
            if (const auto* properties = Child(*block, "properties", false)) {
                if (!properties->Children.empty()) Fail("MG_FIELD", "Nested node property blocks are unsupported", properties->Source);
                for (const auto& property : properties->Properties)
                    node.Properties.push_back(DecodeProperty(property, definition->Properties));
            }
            doc.Nodes.push_back(std::move(node));
        }
        const auto* connections = Child(*graph, "Connections");
        Fields(*connections, {}, {"Connection"});
        for (const auto& block : connections->Children) {
            Fields(*block, {"from", "to"});
            doc.Connections.push_back({Endpoint(Property(*block, "from")), Endpoint(Property(*block, "to")), block->Source});
        }
        return doc;
    }

    using PinSpec = std::pair<std::string, ValueType>;
    void PinContract(const MaterialGraphNode& node, const std::vector<MaterialGraphPin>& pins,
                     const std::vector<PinSpec>& expected, bool output) {
        if (pins.size() != expected.size()) Fail("MG_PIN", "Incorrect pin count on " + node.Type, node.Source, node.ID);
        std::set<std::string> names;
        for (const auto& pin : pins) {
            const auto match = std::find_if(expected.begin(), expected.end(), [&](const PinSpec& s){return s.first == pin.Name;});
            if (!names.insert(pin.Name).second || match == expected.end() || match->second != pin.Type)
                Fail("MG_PIN", "Pin name/direction/type does not match node definition", pin.Source, node.ID, pin.Name);
            if (pin.Default) {
                if (output) Fail("MG_PIN", "Output pins cannot have defaults", pin.Source, node.ID, pin.Name);
                CheckValue(*pin.Default, pin.Type, pin.Source);
            }
        }
    }

    const MaterialGraphPin* FindPin(const std::vector<MaterialGraphPin>& pins, const std::string& name) {
        const auto it = std::find_if(pins.begin(), pins.end(), [&](const auto& p){return p.Name == name;});
        return it == pins.end() ? nullptr : &*it;
    }

    using ResolvedProperties = std::vector<std::pair<std::string, MaterialNodePropertyValue>>;

    ResolvedProperties ResolveProperties(const MaterialGraphNode& node, const std::vector<MaterialNodeProperty>& authored,
                                         const std::vector<MaterialNodePropertyDefinition>& schemas, bool attributes) {
        ResolvedProperties result;
        std::set<std::string> names;
        for (const auto& property : authored) {
            const auto* schema = FindPropertySchema(schemas, property.Name);
            if (!schema) Fail(attributes ? "MG_NODE" : "MG_FIELD", "Property is not declared by node definition", property.Source, node.ID, property.Name);
            if (!names.insert(property.Name).second) Fail("MG_PROPERTY", "Duplicate node property", property.Source, node.ID, property.Name);
            auto fail = [&](std::string message) { Fail(schema->DiagnosticCode, std::move(message), property.Source, node.ID, property.Name); };
            switch (schema->Kind) {
                case MaterialPropertyKind::String: {
                    const auto* value = std::get_if<std::string>(&property.Value);
                    if (!value) fail("Expected a string node property");
                    CheckString(*value, property.Source);
                    if (schema->AssetPath && !MaterialGraphInternal::CanonicalAssetPath(*value)) fail("Expected a canonical root-relative asset path");
                    if (!schema->AllowedStrings.empty() && std::find(schema->AllowedStrings.begin(), schema->AllowedStrings.end(), *value) == schema->AllowedStrings.end())
                        fail("Value is not one of the node property's declared choices");
                    break;
                }
                case MaterialPropertyKind::Boolean:
                    if (!std::holds_alternative<bool>(property.Value)) fail("Expected a Boolean node property");
                    break;
                case MaterialPropertyKind::Number: {
                    const auto* value = std::get_if<MaterialValue>(&property.Value);
                    if (!value || (!schema->AllowAnyNumberType && value->Type != schema->NumberType) ||
                        !MaterialGraphInternal::ValidValue(*value))
                        fail("Numeric node property does not match its declared finite type");
                    break;
                }
            }
            result.emplace_back(property.Name, property.Value);
        }
        for (const auto& schema : schemas) if (!names.contains(schema.Name)) {
            if (schema.Required) Fail(schema.DiagnosticCode, "Missing required node property", node.Source, node.ID, schema.Name);
            if (schema.Default) result.emplace_back(schema.Name, *schema.Default);
        }
        std::sort(result.begin(), result.end(), [](const auto& a, const auto& b){return a.first < b.first;});
        return result;
    }

    struct ResolvedNode {
        const MaterialNodeDefinition* Definition = nullptr;
        std::optional<std::string> Parameter;
        ResolvedProperties Attributes;
        ResolvedProperties Properties;
    };

    ResolvedNode NodeContract(const MaterialGraphNode& node,
                              const std::map<std::string, const MaterialGraphParameter*>& parameters,
                              const MaterialNodeRegistry& registry) {
        if (node.ID == 0) Fail("MG_NODE_ID", "Node ID must be nonzero", node.Source);
        if (!std::isfinite(node.EditorPosition[0]) || !std::isfinite(node.EditorPosition[1]))
            Fail("MG_VALUE", "Editor position must be finite", node.Source, node.ID);
        const auto* definition = registry.Find(node.Type);
        if (!definition) Fail("MG_NODE", "Unregistered node type '" + node.Type + "'", node.Source, node.ID);
        ResolvedNode resolved;
        resolved.Definition = definition;
        resolved.Attributes = ResolveProperties(node, node.Attributes, definition->Attributes, true);
        resolved.Properties = ResolveProperties(node, node.Properties, definition->Properties, false);

        std::optional<ValueType> parameterType;
        if (definition->ParameterAttribute) {
            const auto attribute = std::find_if(resolved.Attributes.begin(), resolved.Attributes.end(), [&](const auto& p){return p.first == *definition->ParameterAttribute;});
            resolved.Parameter = std::get<std::string>(attribute->second);
            const auto parameter = parameters.find(*resolved.Parameter);
            if (parameter == parameters.end()) Fail("MG_PARAMETER", "Unknown parameter key '" + *resolved.Parameter + "'", node.Source, node.ID, *definition->ParameterAttribute);
            parameterType = parameter->second->Default.Type;
        }

        auto matches = [&](const std::vector<MaterialGraphPin>& pins, const std::vector<MaterialNodePinDefinition>& expected) {
            if (pins.size() != expected.size()) return false;
            for (const auto& spec : expected) {
                const auto* pin = FindPin(pins, spec.Name);
                const auto type = spec.Type ? *spec.Type : *parameterType;
                if (!pin || pin->Type != type) return false;
            }
            return true;
        };
        if (node.Type == "MaterialFunctionCall") {
            auto checkDynamicPins = [&](const std::vector<MaterialGraphPin>& pins, bool isOut) {
                std::set<std::string> names;
                for (const auto& pin : pins) {
                    if (pin.Name.empty() || !names.insert(pin.Name).second) {
                        Fail("MG_PIN", "Duplicate or empty pin on MaterialFunctionCall", pin.Source, node.ID, pin.Name);
                    }
                    if (pin.Default) {
                        if (isOut) Fail("MG_PIN", "Output pins cannot have defaults", pin.Source, node.ID, pin.Name);
                        CheckValue(*pin.Default, pin.Type, pin.Source);
                    }
                }
            };
            checkDynamicPins(node.Inputs, false);
            checkDynamicPins(node.Outputs, true);
            return resolved;
        }
        if (node.Type == "CustomHLSL") {
            auto checkPinDefaults = [&](const std::vector<MaterialGraphPin>& pins, bool isOut) {
                for (const auto& pin : pins) {
                    if (pin.Default) {
                        if (isOut || IsMaterialTextureObjectType(pin.Type)) {
                            Fail("MG_PIN", "CustomHLSL outputs and texture inputs cannot have defaults", pin.Source, node.ID, pin.Name);
                        }
                        CheckValue(*pin.Default, pin.Type, pin.Source);
                    }
                }
            };
            checkPinDefaults(node.Inputs, false);
            checkPinDefaults(node.Outputs, true);
            MaterialGraphDiagnostic customDiag{};
            if (!ValidateCustomHLSLNode(node, nullptr, &customDiag)) {
                throw customDiag;
            }
            return resolved;
        }
        MaterialGraphDiagnostic customNodeDiag{};
        if (!TryValidateCustomDataAndUVNodeContract(node, resolved.Properties, &customNodeDiag)) {
            throw customNodeDiag;
        }
        if (node.Type == "PBRMasterOutput") {
            std::vector<MaterialGraphPin> coreInputs;
            coreInputs.reserve(node.Inputs.size());
            std::vector<PinSpec> customUVSpecs;
            std::set<std::string> seenCustomUV;
            bool seenShadingModelPin = false;
            for (const auto& pin : node.Inputs) {
                uint32_t ch = 0u;
                if (IsCustomUVPinName(pin.Name, ch)) {
                    if (!seenCustomUV.insert(pin.Name).second) {
                        Fail("MG_PIN", "Duplicate CustomizedUV pin on PBRMasterOutput", pin.Source, node.ID, pin.Name);
                    }
                    if (pin.Type != ValueType::Float2) {
                        Fail("MG_PIN", "CustomizedUV0..3 pins must have type Float2", pin.Source, node.ID, pin.Name);
                    }
                    if (pin.Default) CheckValue(*pin.Default, pin.Type, pin.Source);
                    customUVSpecs.emplace_back(pin.Name, ValueType::Float2);
                } else if (pin.Name == "ShadingModel") {
                    if (seenShadingModelPin) {
                        Fail("MG_PIN", "Duplicate ShadingModel pin on PBRMasterOutput", pin.Source, node.ID, pin.Name);
                    }
                    if (pin.Type != ValueType::Float) {
                        Fail("MG_PIN", "ShadingModel pin on PBRMasterOutput must have type Float", pin.Source, node.ID, pin.Name);
                    }
                    if (pin.Default) CheckValue(*pin.Default, pin.Type, pin.Source);
                    seenShadingModelPin = true;
                } else {
                    coreInputs.push_back(pin);
                }
            }
            const auto signature = std::find_if(definition->Signatures.begin(), definition->Signatures.end(), [&](const auto& s){
                return matches(coreInputs, s.Inputs) && matches(node.Outputs, s.Outputs);
            });
            if (signature == definition->Signatures.end()) {
                Fail("MG_PIN", "Declared pins do not match a registered node signature", node.Source, node.ID);
            }
            std::vector<PinSpec> expectedInputs;
            expectedInputs.reserve(signature->Inputs.size() + customUVSpecs.size() + (seenShadingModelPin ? 1u : 0u));
            for (const auto& pin : signature->Inputs) expectedInputs.emplace_back(pin.Name, *pin.Type);
            for (const auto& spec : customUVSpecs) expectedInputs.push_back(spec);
            if (seenShadingModelPin) expectedInputs.emplace_back("ShadingModel", ValueType::Float);
            PinContract(node, node.Inputs, expectedInputs, false);
            PinContract(node, node.Outputs, {}, true);
            return resolved;
        }
        const auto signature = std::find_if(definition->Signatures.begin(), definition->Signatures.end(), [&](const auto& s){
            return matches(node.Inputs, s.Inputs) && matches(node.Outputs, s.Outputs);
        });
        if (signature == definition->Signatures.end()) Fail("MG_PIN", "Declared pins do not match a registered node signature", node.Source, node.ID);
        if (node.Type == "Swizzle") {
            std::string mask = "xyz";
            for (const auto& [pname, pval] : resolved.Properties) {
                if (pname == "mask") mask = std::get<std::string>(pval);
            }
            if (mask.empty() || mask.size() > 4u) {
                Fail("MG_SWIZZLE", "Swizzle mask must be 1 to 4 components (x/y/z/w or r/g/b/a)", node.Source, node.ID, "mask");
            }
            const bool rgba = (mask[0] == 'r' || mask[0] == 'g' || mask[0] == 'b' || mask[0] == 'a');
            const size_t inW = MaterialGraphInternal::Width(signature->Inputs[0].Type.value());
            for (char ch : mask) {
                const bool isRgba = (ch == 'r' || ch == 'g' || ch == 'b' || ch == 'a');
                const bool isXyzw = (ch == 'x' || ch == 'y' || ch == 'z' || ch == 'w');
                if ((rgba && !isRgba) || (!rgba && !isXyzw)) {
                    Fail("MG_SWIZZLE", "Swizzle mask mixes xyzw and rgba or has invalid component", node.Source, node.ID, "mask");
                }
                const size_t idx = (ch == 'x' || ch == 'r') ? 0u : (ch == 'y' || ch == 'g') ? 1u : (ch == 'z' || ch == 'b') ? 2u : 3u;
                if (idx >= inW) {
                    Fail("MG_SWIZZLE", "Swizzle component out of range for input vector width", node.Source, node.ID, "mask");
                }
            }
            const auto outW = MaterialGraphInternal::Width(signature->Outputs[0].Type.value());
            if (outW != mask.size()) {
                Fail("MG_SWIZZLE", "Swizzle output pin width does not match mask length", node.Source, node.ID, "mask");
            }
        }
        auto resolvedPins = [&](const auto& pins) {
            std::vector<PinSpec> result;
            for (const auto& pin : pins) result.emplace_back(pin.Name, pin.Type ? *pin.Type : *parameterType);
            return result;
        };
        PinContract(node, node.Inputs, resolvedPins(signature->Inputs), false);
        PinContract(node, node.Outputs, resolvedPins(signature->Outputs), true);
        if (signature->Outputs.size() == 1 && signature->Outputs[0].Type) {
            const auto expectedType = *signature->Outputs[0].Type;
            for (const auto& propSchema : definition->Properties) {
                if (!propSchema.AllowAnyNumberType) continue;
                const auto found = std::find_if(resolved.Properties.begin(), resolved.Properties.end(),
                    [&](const auto& p) { return p.first == propSchema.Name; });
                if (found != resolved.Properties.end()) {
                    const auto& val = std::get<MaterialValue>(found->second);
                    if (val.Type != expectedType)
                        Fail(propSchema.DiagnosticCode, "Polymorphic numeric property must match node output pin type",
                             node.Source, node.ID, propSchema.Name);
                }
            }
        }
        return resolved;
    }

    std::string EndpointText(const MaterialGraphEndpoint& endpoint) { return std::to_string(endpoint.NodeID) + "." + endpoint.Pin; }

    MaterialGraphIR BuildIR(const MaterialGraphDocument& inputDoc, const MaterialNodeRegistry& registry) {
        MaterialGraphDocument expandedStorage;
        std::vector<std::string> referencedFunctions;
        const bool hasFuncCalls = std::any_of(inputDoc.Nodes.begin(), inputDoc.Nodes.end(),
            [](const MaterialGraphNode& n) { return n.Type == "MaterialFunctionCall"; });
        if (hasFuncCalls) {
            MaterialGraphDiagnostic funcDiag{};
            if (!MaterialGraphFunctionInliner::ExpandDocument(inputDoc, expandedStorage, referencedFunctions, {}, &funcDiag)) {
                throw funcDiag;
            }
        }
        const MaterialGraphDocument& doc = hasFuncCalls ? expandedStorage : inputDoc;
        if (!doc.Identity) Fail("MG_IDENTITY", "Material identity must be nonzero", doc.Source);
        if (doc.SchemaVersion != 1 && doc.SchemaVersion != 2) Fail("MG_VERSION", "Unsupported Material Graph schemaVersion", doc.Source);
        if (doc.Name.empty()) Fail("MG_NAME", "Material name must not be empty", doc.Source);
        CheckString(doc.Name, doc.Source);
        if ((doc.ShadingModel != "DefaultLit" && doc.ShadingModel != "SubsurfaceProfile" &&
             doc.ShadingModel != "Eye" && doc.ShadingModel != "Hair" &&
             doc.ShadingModel != "SingleLayerWater" && doc.ShadingModel != "ThinTranslucent" &&
             doc.ShadingModel != "FromExpression") ||
            (doc.SurfaceType != "Opaque" && doc.SurfaceType != "Cutout" &&
             doc.SurfaceType != "Transparent" && doc.SurfaceType != "Additive" &&
             doc.SurfaceType != "Modulate" && doc.SurfaceType != "AlphaComposite" &&
             doc.SurfaceType != "AlphaHoldout"))
            Fail("MG_SURFACE", "Supported ShadingModel values require Opaque, Cutout, Transparent, Additive, Modulate, AlphaComposite, or AlphaHoldout surfaces", doc.Source);
        {
            MaterialGraphDiagnostic seDiag{};
            if (!ValidateFromExpressionDocument(doc, &seDiag)) {
                throw seDiag;
            }
        }
        if (doc.CullMode != "Back" && doc.CullMode != "Front" && doc.CullMode != "None")
            Fail("MG_SURFACE", "Unsupported cullMode", doc.Source);
        {
            MaterialGraphDiagnostic domainDiag{};
            if (!ValidateMaterialGraphDomainContract(doc, &domainDiag)) {
                throw domainDiag;
            }
        }
        std::map<std::string, const MaterialGraphParameter*> parameters;
        for (const auto& parameter : doc.Parameters) {
            CheckString(parameter.Name, parameter.Source);
            if (parameter.Name.empty() || !parameters.emplace(parameter.Name, &parameter).second)
                Fail("MG_PARAMETER", "Parameter names must be nonempty unique case-sensitive keys", parameter.Source);
            if (parameter.Default.Type == ValueType::MaterialAttributes ||
                IsMaterialTextureObjectType(parameter.Default.Type))
                Fail("MG_PARAMETER", "Parameters must have numeric type Float, Float2, Float3, or Float4", parameter.Source);
            CheckValue(parameter.Default, parameter.Default.Type, parameter.Source);
        }
        std::map<uint64_t, const MaterialGraphNode*> nodes;
        MaterialGraphIR ir;
        std::map<uint64_t, ResolvedNode> resolvedNodes;
        for (const auto& node : doc.Nodes) {
            if (!nodes.emplace(node.ID, &node).second) Fail("MG_NODE_ID", "Duplicate node ID", node.Source, node.ID);
            auto resolved = NodeContract(node, parameters, registry);
            const auto role = resolved.Definition->Role;
            resolvedNodes.emplace(node.ID, std::move(resolved));
            if (role == MaterialNodeRole::SurfaceOutput) {
                if (ir.OutputNode) Fail("MG_OUTPUT", "Exactly one surface-output node is required", node.Source, node.ID);
                ir.OutputNode = node.ID;
            }
        }
        if (!ir.OutputNode) Fail("MG_OUTPUT", "Exactly one surface-output node is required", doc.Source);

        struct RerouteDeclTarget {
            uint64_t NodeID = 0;
            ValueType OutputType = ValueType::Float;
        };
        std::map<std::string, RerouteDeclTarget> rerouteDecls;
        std::map<uint64_t, RerouteDeclTarget> rerouteUsageMap;
        auto getRerouteName = [&](const ResolvedNode& resolved) -> std::string {
            for (const auto& [pname, pval] : resolved.Properties) {
                if (pname == "name") {
                    if (const auto* s = std::get_if<std::string>(&pval)) return *s;
                }
            }
            return {};
        };
        for (const auto& node : doc.Nodes) {
            if (node.Type == "NamedRerouteDeclaration") {
                const std::string rname = getRerouteName(resolvedNodes.at(node.ID));
                if (rname.empty()) {
                    Fail("MG_REROUTE", "NamedRerouteDeclaration requires a nonempty name", node.Source, node.ID, "name");
                }
                const ValueType outType = node.Outputs.empty() ? ValueType::Float : node.Outputs.front().Type;
                if (!rerouteDecls.emplace(rname, RerouteDeclTarget{node.ID, outType}).second) {
                    Fail("MG_REROUTE", "Duplicate NamedRerouteDeclaration name '" + rname + "'", node.Source, node.ID, "name");
                }
            }
        }
        for (const auto& node : doc.Nodes) {
            if (node.Type == "NamedRerouteUsage") {
                const std::string rname = getRerouteName(resolvedNodes.at(node.ID));
                const auto declIt = rerouteDecls.find(rname);
                if (rname.empty() || declIt == rerouteDecls.end()) {
                    Fail("MG_REROUTE", "NamedRerouteUsage references unknown declaration '" + rname + "'", node.Source, node.ID, "name");
                }
                const ValueType usageType = node.Outputs.empty() ? ValueType::Float : node.Outputs.front().Type;
                if (usageType != declIt->second.OutputType) {
                    Fail("MG_REROUTE", "NamedRerouteUsage output type does not match declaration '" + rname + "'", node.Source, node.ID, "name");
                }
                rerouteUsageMap.emplace(node.ID, declIt->second);
            }
        }

        std::vector<MaterialGraphConnection> effectiveConnections = doc.Connections;
        if (!rerouteUsageMap.empty()) {
            for (auto& conn : effectiveConnections) {
                auto it = rerouteUsageMap.find(conn.From.NodeID);
                if (it != rerouteUsageMap.end()) {
                    conn.From.NodeID = it->second.NodeID;
                    conn.From.Pin = "out";
                }
            }
        }

        using InputKey = std::pair<uint64_t, std::string>;
        std::map<InputKey, const MaterialGraphConnection*> incoming;
        std::map<uint64_t, size_t> degree;
        std::map<uint64_t, std::vector<uint64_t>> consumers, dependencies;
        for (const auto& [id, node] : nodes) degree[id] = 0;
        for (const auto& connection : effectiveConnections) {
            auto from = nodes.find(connection.From.NodeID), to = nodes.find(connection.To.NodeID);
            if (from == nodes.end() || to == nodes.end()) Fail("MG_ENDPOINT", "Connection references missing node", connection.Source);
            const auto* output = FindPin(from->second->Outputs, connection.From.Pin);
            const auto* input = FindPin(to->second->Inputs, connection.To.Pin);
            if (!output || !input) Fail("MG_ENDPOINT", "Connection requires an existing output-to-input pin pair", connection.Source);
            if (output->Type != input->Type &&
                (output->Type != ValueType::Float || !IsMaterialNumericType(input->Type)))
                Fail("MG_CONNECTION_TYPE", "Only exact types and Float-to-vector splats are supported", connection.Source, to->first, input->Name);
            if (!incoming.emplace(InputKey{to->first, input->Name}, &connection).second)
                Fail("MG_CONNECTION", "Input has multiple incoming connections", connection.Source, to->first, input->Name);
            ++degree[to->first]; consumers[from->first].push_back(to->first); dependencies[to->first].push_back(from->first);
        }
        auto resolveStaticBranchPin = [&](uint64_t id, const MaterialGraphNode& sourceNode, const ResolvedNode& resolved) -> std::optional<std::string> {
            auto hasPinValue = [&](std::string_view pinName) -> bool {
                const std::string keyName(pinName);
                if (incoming.contains({id, keyName})) return true;
                const auto* pin = FindPin(sourceNode.Inputs, keyName);
                return pin && pin->Default.has_value();
            };
            if (sourceNode.Type == "StaticSwitch") {
                bool takeTrue = false;
                for (const auto& [pname, pval] : resolved.Properties) {
                    if (pname == "defaultValue") {
                        if (const auto* b = std::get_if<bool>(&pval)) {
                            takeTrue = *b;
                        }
                        break;
                    }
                }
                return std::string(takeTrue ? "true" : "false");
            }
            if (sourceNode.Type == "QualitySwitch") {
                return ResolveQualitySwitchActivePin(resolved.Properties, hasPinValue);
            }
            if (sourceNode.Type == "ShadingPathSwitch") {
                return ResolveShadingPathSwitchActivePin(resolved.Properties, hasPinValue);
            }
            return std::nullopt;
        };
        for (const auto& [id, node] : nodes) {
            const auto activePin = resolveStaticBranchPin(id, *node, resolvedNodes.at(id));
            for (const auto& input : node->Inputs) {
                if (activePin.has_value() && input.Name != *activePin) continue;
                if (!input.Default && !incoming.contains({id, input.Name}))
                    Fail("MG_INPUT", "Unconnected input has no default", input.Source, id, input.Name);
            }
        }
        std::set<uint64_t> ready;
        for (const auto& [id, count] : degree) if (!count) ready.insert(id);
        std::vector<uint64_t> order;
        while (!ready.empty()) {
            auto id = *ready.begin(); ready.erase(ready.begin()); order.push_back(id);
            for (auto consumer : consumers[id]) if (--degree[consumer] == 0) ready.insert(consumer);
        }
        if (order.size() != nodes.size()) Fail("MG_CYCLE", "Material graph contains a cycle (including unused nodes)", doc.Source);
        std::set<uint64_t> reachable;
        std::vector<uint64_t> stack{ir.OutputNode};
        while (!stack.empty()) {
            auto id = stack.back(); stack.pop_back();
            if (!reachable.insert(id).second) continue;
            const auto& sourceNode = *nodes.at(id);
            const auto activePin = resolveStaticBranchPin(id, sourceNode, resolvedNodes.at(id));
            if (activePin.has_value()) {
                if (auto conn = incoming.find({id, *activePin}); conn != incoming.end()) {
                    stack.push_back(conn->second->From.NodeID);
                }
            } else {
                for (auto dependency : dependencies[id]) stack.push_back(dependency);
            }
        }
        std::set<std::string> usedParameters;
        for (auto id : order) if (reachable.contains(id)) {
            const auto& source = *nodes.at(id);
            const auto& resolved = resolvedNodes.at(id);
            MaterialIRNode node;
            node.ID = id; node.Type = source.Type; node.DefinitionRevision = resolved.Definition->Revision;
            node.Attributes = resolved.Attributes; node.Properties = resolved.Properties;
            if (resolved.Parameter) usedParameters.insert(*resolved.Parameter);
            const std::optional<std::string> activeSwitchPin = resolveStaticBranchPin(id, source, resolved);
            for (const auto& pin : source.Inputs) {
                MaterialIRInput input; input.Name = pin.Name; input.Type = pin.Type;
                const bool followConnection = !activeSwitchPin.has_value() || pin.Name == *activeSwitchPin;
                if (followConnection) {
                    if (auto connection = incoming.find({id, pin.Name}); connection != incoming.end()) {
                        input.Connection = connection->second->From;
                        const auto* output = FindPin(nodes.at(input.Connection->NodeID)->Outputs, input.Connection->Pin);
                        if (output->Type != input.Type) input.Conversion = MaterialInputConversion::ScalarSplat;
                    } else input.Default = pin.Default;
                } else if (source.Type == "StaticSwitch") {
                    input.Default = pin.Default
                        ? pin.Default
                        : MaterialValue{pin.Type, std::vector<float>(
                              (pin.Type == ValueType::MaterialAttributes || IsMaterialTextureObjectType(pin.Type))
                                  ? 0u
                                  : MaterialGraphInternal::Width(pin.Type),
                              0.0f)};
                } else {
                    input.Default = pin.Default;
                }
                node.Inputs.push_back(std::move(input));
            }
            for (const auto& pin : source.Outputs) node.Outputs.emplace_back(pin.Name, pin.Type);
            std::sort(node.Inputs.begin(), node.Inputs.end(), [](const auto& a, const auto& b){return a.Name < b.Name;});
            if (source.Type != "CustomHLSL") {
                std::sort(node.Outputs.begin(), node.Outputs.end());
            }
            ir.Nodes.push_back(std::move(node));
        }
        for (const auto& name : usedParameters) {
            auto parameter = *parameters.at(name); parameter.Source = {};
            ir.Parameters.push_back(std::move(parameter));
        }
        ir.BlendMode = doc.BlendMode.empty() ? DeriveBlendModeFromSurfaceType(doc.SurfaceType) : doc.BlendMode;
        ir.SurfaceType = !doc.BlendMode.empty() ? DeriveSurfaceTypeFromBlendMode(doc.BlendMode) : doc.SurfaceType;
        ir.ShadingModel = doc.ShadingModel;
        ir.ShadingModels = doc.ShadingModels;
        ir.SubsurfaceProfilePath = doc.SubsurfaceProfilePath;
        ir.Domain = doc.Domain;
        ir.TranslucencyLighting = doc.TranslucencyLighting;
        ir.SortPriority = doc.SortPriority;
        ir.RenderAfterDOF = doc.RenderAfterDOF;
        ir.PostProcess = doc.PostProcess;
        ir.Usage = doc.Usage;
        ir.ReferencedFunctions = std::move(referencedFunctions);
        std::ostringstream key;
        key.imbue(std::locale::classic());
        key << "MaterialIR:1 " << doc.ShadingModel << ' ' << doc.SurfaceType << ' ' << doc.CullMode << ' ' << doc.DepthWrite << '\n';
        if (UsesMaterialGraphSchemaV2(doc)) {
            key << "V2 " << ir.Domain << ' ' << ir.BlendMode << ' ' << doc.TranslucencyLighting << ' '
                << doc.SortPriority << ' ' << doc.RenderAfterDOF << ' '
                << doc.PostProcess.Location << ':' << doc.PostProcess.Priority << ' '
                << doc.Decal.OutputMask << ':' << doc.Decal.SortPriority << '\n';
            if (!doc.ShadingModels.empty()) {
                key << "SE " << doc.ShadingModels.size();
                for (const auto& sm : doc.ShadingModels) {
                    key << ' ' << sm;
                }
                key << '\n';
            }
        }
        for (const auto& parameter : ir.Parameters)
            key << "P " << AssetDSL::QuoteString(parameter.Name) << ' ' << TypeName(parameter.Default.Type) << ' ' << FormatValue(parameter.Default) << '\n';
        for (const auto& node : ir.Nodes) {
            key << "N " << node.ID << ' ' << node.Type << ' ' << node.DefinitionRevision << '\n';
            for (const auto& attribute : node.Attributes) key << "A " << attribute.first << ' ' << FormatProperty(attribute.second) << '\n';
            for (const auto& property : node.Properties) key << "R " << property.first << ' ' << FormatProperty(property.second) << '\n';
            for (const auto& input : node.Inputs) {
                key << "I " << input.Name << ' ' << TypeName(input.Type) << ' ';
                if (input.Connection) key << EndpointText(*input.Connection) << ' ' << static_cast<unsigned>(input.Conversion);
                else if (input.Default) key << FormatValue(*input.Default);
                else key << "<inactive>";
                key << '\n';
            }
            for (const auto& output : node.Outputs) key << "O " << output.first << ' ' << TypeName(output.second) << '\n';
        }
        ir.SemanticKey = key.str();
        {
            MaterialGraphDiagnostic texObjDiag{};
            if (!ValidateTextureObjectIR(ir, &texObjDiag)) {
                throw texObjDiag;
            }
        }
        {
            uint32_t customUVMask = 0u;
            std::array<std::unordered_set<uint64_t>, 4> customUVChannels;
            std::unordered_set<uint64_t> customUVNodes;
            MaterialGraphDiagnostic customUVDiag{};
            if (!CollectCustomUVSubgraphNodeIds(ir, customUVMask, customUVChannels, customUVNodes, &customUVDiag)) {
                throw customUVDiag;
            }
        }
        return ir;
    }

    std::shared_ptr<AssetBlock> AddBlock(AssetBlock& parent, std::string type) {
        auto block = std::make_shared<AssetBlock>(); block->Type = std::move(type); parent.Children.push_back(block); return block;
    }

    void EncodePins(AssetBlock& node, const std::string& direction, const std::vector<MaterialGraphPin>& pins) {
        if (pins.empty()) return;
        auto block = AddBlock(node, direction);
        for (const auto& pin : pins) {
            auto child = AddBlock(*block, "Pin"); child->SetString("name", pin.Name); child->SetString("type", TypeName(pin.Type));
            if (pin.Default) child->Properties.push_back({"default", FormatValue(*pin.Default)});
        }
    }

    std::string Encode(const MaterialGraphDocument& doc) {
        AssetDocument asset{AssetKind::Material, std::make_shared<AssetBlock>()};
        auto& root = *asset.Root; root.Type = "Material";
        const bool writeV2 = UsesMaterialGraphSchemaV2(doc);
        root.SetUInt("schemaVersion", writeV2 ? 2u : 1u); root.SetString("name", doc.Name); root.SetString("type", "Graph");
        root.SetString("shadingModel", doc.ShadingModel); root.SetString("surfaceType", doc.SurfaceType);
        root.SetString("cullMode", doc.CullMode); root.SetBool("depthWrite", doc.DepthWrite);
        if (writeV2) {
            if (!doc.SubsurfaceProfilePath.empty()) root.SetString("subsurfaceProfile", doc.SubsurfaceProfilePath);
            if (doc.Domain != "Surface") root.SetString("domain", doc.Domain);
            if (!doc.BlendMode.empty()) root.SetString("blendMode", doc.BlendMode);
            if (doc.TranslucencyLighting != "SurfaceForward") root.SetString("translucencyLighting", doc.TranslucencyLighting);
            if (doc.SortPriority != 0) root.SetInt("sortPriority", doc.SortPriority);
            if (doc.RenderAfterDOF) root.SetBool("renderAfterDOF", true);
            if (!doc.Usage.empty()) {
                auto usageBlock = AddBlock(root, "Usage");
                auto sortedUsage = doc.Usage;
                std::sort(sortedUsage.begin(), sortedUsage.end());
                for (const auto& flag : sortedUsage) {
                    auto entry = AddBlock(*usageBlock, "Entry");
                    entry->SetString("name", flag);
                }
            }
            if (!doc.ShadingModels.empty()) {
                auto shadingModelsBlock = AddBlock(root, "ShadingModels");
                for (const auto& model : doc.ShadingModels) {
                    auto entry = AddBlock(*shadingModelsBlock, "Entry");
                    entry->SetString("name", model);
                }
            }
            const MaterialPostProcessSettings defaultPost{};
            if (doc.PostProcess != defaultPost) {
                auto ppBlock = AddBlock(root, "PostProcess");
                ppBlock->SetString("location", doc.PostProcess.Location);
                ppBlock->SetInt("priority", doc.PostProcess.Priority);
            }
            const MaterialDecalSettings defaultDecal{};
            if (doc.Decal != defaultDecal) {
                auto decalBlock = AddBlock(root, "Decal");
                auto hasFlag = [&](MaterialDecalOutputMask bit) {
                    return (doc.Decal.OutputMask & static_cast<uint32_t>(bit)) != 0u;
                };
                decalBlock->SetBool("color", hasFlag(MaterialDecalOutputMask::Color));
                decalBlock->SetBool("normal", hasFlag(MaterialDecalOutputMask::Normal));
                decalBlock->SetBool("roughnessMetallicSpecular", hasFlag(MaterialDecalOutputMask::RoughnessMetallicSpecular));
                decalBlock->SetBool("emissive", hasFlag(MaterialDecalOutputMask::Emissive));
                decalBlock->SetInt("sortPriority", doc.Decal.SortPriority);
            }
        }
        auto parameters = AddBlock(root, "Parameters");
        for (const auto& parameter : doc.Parameters) {
            auto block = AddBlock(*parameters, "Parameter"); block->SetString("name", parameter.Name);
            block->SetString("type", TypeName(parameter.Default.Type)); block->Properties.push_back({"default", FormatValue(parameter.Default)});
            if (!parameter.Group.empty()) block->SetString("group", parameter.Group);
            if (parameter.SortPriority != 0) block->SetInt("sortPriority", parameter.SortPriority);
        }
        auto graph = AddBlock(root, "Graph");
        for (const auto& node : doc.Nodes) {
            auto block = AddBlock(*graph, "Node"); block->Properties.push_back({"id", std::to_string(node.ID)}); block->SetString("type", node.Type);
            block->Properties.push_back({"editorPos", FormatValue({ValueType::Float2, {node.EditorPosition[0], node.EditorPosition[1]}})});
            for (const auto& attribute : node.Attributes) block->Properties.push_back({attribute.Name, FormatProperty(attribute.Value)});
            if (!node.Properties.empty()) {
                auto properties = AddBlock(*block, "properties");
                for (const auto& property : node.Properties) properties->Properties.push_back({property.Name, FormatProperty(property.Value)});
            }
            EncodePins(*block, "inputs", node.Inputs); EncodePins(*block, "outputs", node.Outputs);
        }
        auto connections = AddBlock(*graph, "Connections");
        for (const auto& connection : doc.Connections) {
            auto block = AddBlock(*connections, "Connection"); block->SetString("from", EndpointText(connection.From)); block->SetString("to", EndpointText(connection.To));
        }
        return "# KiteFileIdentity: 1 " + std::to_string(doc.Identity) + "\n\n" + AssetDSL::SerializeDocument(asset);
    }
}

    MaterialGraphDocument MaterialGraph::Create(std::string name) {
        MaterialGraphDocument doc; doc.Identity = static_cast<uint64_t>(UUID()); doc.Name = std::move(name);
        MaterialGraphNode output; output.ID = 1; output.Type = "PBRMasterOutput";
        const auto* definition = MaterialNodeRegistry::Builtins().Find(output.Type);
        for (const auto& pin : definition->Signatures.front().Inputs)
            output.Inputs.push_back({pin.Name, *pin.Type, pin.Default, {}});
        doc.Nodes.push_back(std::move(output)); return doc;
    }

    bool MaterialGraph::Parse(std::string_view source, MaterialGraphDocument& outDocument, MaterialGraphDiagnostic* error, const MaterialNodeRegistry& registry) {
        return Checked(error, [&] {
            uint64_t identity = 0; std::string message;
            if (!FileSystem::ParseFileIdentity(source, identity, &message)) Fail("MG_IDENTITY", message);
            AssetDocument asset;
            Location location;
            if (!AssetDSL::ParseSource(source, asset, &message, &location)) Fail("MG_SYNTAX", message, location);
            auto candidate = Decode(asset, identity, registry); BuildIR(candidate, registry);
            outDocument = std::move(candidate);
        });
    }

    bool MaterialGraph::Validate(const MaterialGraphDocument& document, MaterialGraphIR& outIR, MaterialGraphDiagnostic* error, const MaterialNodeRegistry& registry) {
        return Checked(error, [&] { auto candidate = BuildIR(document, registry); outIR = std::move(candidate); });
    }

    bool MaterialGraph::Serialize(const MaterialGraphDocument& document, std::string& outSource, MaterialGraphDiagnostic* error, const MaterialNodeRegistry& registry) {
        return Checked(error, [&] { BuildIR(document, registry); auto candidate = Encode(document); outSource = std::move(candidate); });
    }

    bool MaterialGraph::Load(const std::filesystem::path& path, MaterialGraphDocument& outDocument, MaterialGraphDiagnostic* error, const MaterialNodeRegistry& registry) {
        return Checked(error, [&] {
            const auto source = FileSystem::ReadTextFile(path);
            if (source.empty()) Fail("MG_IO", "Cannot read Material Graph file");
            MaterialGraphDocument candidate; MaterialGraphDiagnostic diagnostic;
            if (!Parse(source, candidate, &diagnostic, registry)) throw diagnostic;
            outDocument = std::move(candidate);
        });
    }

    bool MaterialGraph::Save(const std::filesystem::path& path, const MaterialGraphDocument& document, MaterialGraphDiagnostic* error, const MaterialNodeRegistry& registry) {
        std::string source;
        if (!Serialize(document, source, error, registry)) return false;
        return Checked(error, [&] {
            std::string message;
            if (!FileSystem::WriteIdentifiedTextFile(path, source, &message, document.Identity)) Fail("MG_IO", message);
        });
    }

    MaterialGraphDocument MaterialGraph::ApplyStaticSwitchOverrides(
        const MaterialGraphDocument& document,
        const std::vector<std::pair<std::string, bool>>& overrides) {
        MaterialGraphDocument result = document;
        if (overrides.empty()) return result;
        for (auto& node : result.Nodes) {
            if (node.Type != "StaticSwitch") continue;
            std::string switchName;
            for (const auto& prop : node.Properties) {
                if (prop.Name == "name") {
                    if (const auto* s = std::get_if<std::string>(&prop.Value)) {
                        switchName = *s;
                    }
                    break;
                }
            }
            if (switchName.empty()) continue;
            for (const auto& [ovName, ovVal] : overrides) {
                if (ovName != switchName) continue;
                bool updated = false;
                for (auto& prop : node.Properties) {
                    if (prop.Name == "defaultValue") {
                        prop.Value = ovVal;
                        updated = true;
                        break;
                    }
                }
                if (!updated) {
                    node.Properties.push_back({"defaultValue", ovVal, {}});
                }
                break;
            }
        }
        return result;
    }
}
