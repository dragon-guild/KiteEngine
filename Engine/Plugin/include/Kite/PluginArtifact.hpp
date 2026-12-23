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
#include <Kite/Plugin.hpp>
#include <map>

namespace Kite::Plugin {

// The sidecar and the binary form one immutable artifact. Every consumer uses
// this parser; presence of a DLL or a subset of receipt fields is insufficient.
struct ArtifactIdentity {
    std::string PluginId;
    std::string ModuleName;
    ModuleKind Kind = ModuleKind::Runtime;
    ProductKind Product = ProductKind::Editor;
    std::string Configuration;
    std::string SdkFingerprint;
    std::string ToolchainFingerprint;
    std::string Fingerprint;
    std::string BinaryHash;
    std::filesystem::path SourceRoot;
};

KITE_API std::string HashArtifactFile(const std::filesystem::path& path, std::string& error);
KITE_API std::string PathUtf8(const std::filesystem::path& path);
KITE_API bool ReadArtifactReceipt(const std::filesystem::path& path, ArtifactIdentity& identity, std::string& error);
bool WriteArtifactReceipt(const ArtifactIdentity& identity, const std::filesystem::path& binary,
                          const std::filesystem::path& receipt, std::string& error);
KITE_API bool ValidateArtifact(const ArtifactIdentity& expected, const std::filesystem::path& binary,
                      const std::filesystem::path& receipt, std::string& error);

} // namespace Kite::Plugin
