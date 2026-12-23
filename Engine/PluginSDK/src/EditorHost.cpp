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

#include <Kite/PluginSDK.hpp>
#include <thread>
namespace {
Kite::SDK::EditorServices RevokedServices() {
    Kite::SDK::EditorServices api{}; api.StructSize = sizeof(api); api.Version = Kite::SDK::Version;
    api.Context = [](void*) -> const void* { return nullptr; };
    api.RegisterInspector = [](void*, std::uint64_t, const char*, Kite::SDK::InspectorDraw, void*) { return false; };
    api.Text = [](void*, const char*) {};
    api.DragFloat = [](void*, const char*, float*, float) { return false; };
    api.Button = [](void*, const char*) { return false; };
    return api;
}
Kite::SDK::EditorServices services = RevokedServices();
std::thread::id owner;
}
extern "C" const Kite::SDK::EditorServices* KiteEditorHost_GetV1() noexcept { return &services; }
extern "C" const char* KiteEditorHost_SdkFingerprint() noexcept { return KITE_PLUGIN_HOST_SDK; }
extern "C" bool KiteEditorHost_BindV1(const Kite::SDK::EditorServices* candidate) noexcept {
    if (!candidate || candidate->StructSize != sizeof(services) || candidate->Version != Kite::SDK::Version ||
        !candidate->User || !candidate->Context || !candidate->RegisterInspector || !candidate->Text ||
        !candidate->DragFloat || !candidate->Button || services.User) return false;
    if (!KiteRuntimeHost_GetV1()->User) return false;
    services = *candidate; owner = std::this_thread::get_id(); return true;
}
extern "C" bool KiteEditorHost_UnbindV1(void* user) noexcept {
    if (!user || services.User != user || owner != std::this_thread::get_id()) return false;
    services = RevokedServices(); owner = {}; return true;
}
