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
#include <Kite/UI/UIDocument.hpp>
#include <Kite/UI/UIDocumentDef.hpp>
#include <filesystem>
#include <string>
#include <string_view>

namespace Kite {

    class UIParser {
    public:
        KITE_API static bool ParseDefinition(std::string_view source,
                                    UIDocumentDef& outDocument,
                                    UIValidationDiagnostic* outError = nullptr);
        KITE_API static bool ParseFileDefinition(const std::filesystem::path& filepath,
                                        UIDocumentDef& outDocument,
                                        UIValidationDiagnostic* outError = nullptr);

        KITE_API static std::string SerializeDefinition(const UIDocumentDef& document);
        KITE_API static bool SaveDefinition(const std::filesystem::path& filepath,
                                   const UIDocumentDef& document,
                                   UIValidationDiagnostic* outError = nullptr,
                                   uint64_t requestedUUID = 0);

        KITE_API static bool ParseSource(std::string_view source, UIDocument& outDocument, std::string* outError = nullptr);
        KITE_API static bool ParseFile(const std::string& filepath, UIDocument& outDocument, std::string* outError = nullptr);

        KITE_API static std::string SerializeDocument(const UIDocument& document);
        KITE_API static bool SaveFile(const std::string& filepath, const UIDocument& document, std::string* outError = nullptr);
    };

} // namespace Kite
