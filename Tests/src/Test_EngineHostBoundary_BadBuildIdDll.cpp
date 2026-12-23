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

extern "C" {

    KITE_SCRIPT_API void Kite_InitializeScripts(Kite::ScriptRegisterCallback) {}

    KITE_SCRIPT_API void Kite_ShutdownScripts() {}

    KITE_SCRIPT_API uint32_t Kite_GetScriptCount() {
        return 0;
    }

    KITE_SCRIPT_API uint32_t Kite_GetScriptABIVersion() {
        return Kite::KITE_SCRIPT_ABI_VERSION;
    }

    KITE_SCRIPT_API uint64_t Kite_GetScriptBuildIdentity() {
        // Flip bit 57 (KITE_ENABLE_PROFILER) to simulate an incompatible script build configuration.
        return Kite::KITE_SCRIPT_BUILD_ID ^ (uint64_t(1) << 57);
    }

}
