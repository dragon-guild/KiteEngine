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
#include <filesystem>
#include <map>
#include <string>
#include <vector>
namespace Kite {
struct PluginRestartSnapshot {
    std::filesystem::path Generation;
    std::string ReceiptSet;
    std::map<std::string,std::string> BinaryHashes;
};
bool CapturePluginRestartSnapshot(const std::filesystem::path& generation,
    std::vector<std::string> modules, PluginRestartSnapshot& snapshot, std::string& error);
}
