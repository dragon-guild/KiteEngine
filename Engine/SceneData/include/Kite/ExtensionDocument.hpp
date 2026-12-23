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
#include <cstdint>
#include <ostream>
#include <string>
#include <vector>
namespace Kite {
struct ExtensionDocument {
    std::string TypeId;
    std::uint32_t Schema = 0;
    bool Required = false;
    bool EntityReferences = false;
    std::string Payload;
};
bool IsExtensionDocument(const std::string& section);
KITE_API bool ParseExtensionDocument(const std::string& section, const std::vector<std::string>& lines, ExtensionDocument& document);
KITE_API void WriteExtensionDocument(std::ostream& output, const ExtensionDocument& document);
}
