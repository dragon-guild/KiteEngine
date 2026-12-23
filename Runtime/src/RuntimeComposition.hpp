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
#include <Kite/PluginServices.hpp>
#include <string>
#include <vector>
namespace Kite {
std::vector<std::string> CompiledRuntimeSelection();
std::string CompiledRuntimeSnapshot();
void RegisterRuntimeModules(PluginRuntime::RegistrationRegistry&, PluginServiceSession&,
                            std::vector<std::unique_ptr<PluginRuntime::NativePlugin>>&);
void InitializeCompiledScripts();
void ValidateCompiledRuntimeContent(const std::filesystem::path& assets);
class RuntimeComposition final {
public:
    RuntimeComposition();
    ~RuntimeComposition();
    void Drain() { m_Services.Drain(); }
private:
    PluginRuntime::RegistrationRegistry m_Registry;
    PluginServiceSession m_Services{m_Registry};
    std::vector<std::unique_ptr<PluginRuntime::NativePlugin>> m_Modules;
};
}
