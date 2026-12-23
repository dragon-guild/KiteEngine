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

#include <Kite/ScriptModule.hpp>
#include <Kite/Log.hpp>

#if __has_include("AutoScripts.inc")
    #include "AutoScripts.inc"
#endif

extern "C" {

    KITE_SCRIPT_API void Kite_InitializeScripts(Kite::ScriptRegisterCallback registerCallback) {
        if (!registerCallback) {
            KITE_ERROR("Kite_InitializeScripts called with null registerCallback!");
            return;
        }

        const auto& scripts = Kite::ScriptModuleRegistry::GetRegisteredScripts();
        KITE_INFO("KiteScripts.dll: Initializing and exporting {0} script(s)", scripts.size());

        for (const auto& [name, meta] : scripts) {
            registerCallback(name.c_str(), &meta);
            KITE_TRACE("  -> Exported Script: {0}", name);
        }
    }

    KITE_SCRIPT_API void Kite_ShutdownScripts() {
        KITE_INFO("KiteScripts.dll: Shutting down script module");
    }

    KITE_SCRIPT_API uint32_t Kite_GetScriptCount() {
        return static_cast<uint32_t>(Kite::ScriptModuleRegistry::GetRegisteredScripts().size());
    }

    KITE_SCRIPT_API uint32_t Kite_GetScriptABIVersion() {
        return Kite::KITE_SCRIPT_ABI_VERSION;
    }

    KITE_SCRIPT_API uint64_t Kite_GetScriptBuildIdentity() {
        return Kite::KITE_SCRIPT_BUILD_ID;
    }

}
