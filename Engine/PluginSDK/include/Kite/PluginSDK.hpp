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
#include <Kite/SDK/CoreTypes.hpp>
#include <Kite/SDK/ComponentSchema.hpp>
#include <Kite/SDK/SimulationScale.hpp>
#include <Kite/SDK/Physics.hpp>
#include <Kite/SDK/Navigation.hpp>
#include <Kite/SDK/Environment.hpp>
#include <Kite/SDK/ProceduralGeometry.hpp>
#include <Kite/SDK/AssetIO.hpp>
#include <Kite/SDK/PluginBus.hpp>
#include <Kite/SDK/WorldQuery.hpp>
#include <Kite/SDK/EditorViewportTool.hpp>
#include <Kite/SDK/EditorPanel.hpp>
#include <Kite/SDK/NetworkTransport.hpp>

#if defined(_WIN32)
#if defined(KITE_STATIC_RUNTIME)
#define KITE_RUNTIME_HOST_API
#elif defined(KITE_RUNTIME_HOST_EXPORTS)
#define KITE_RUNTIME_HOST_API __declspec(dllexport)
#else
#define KITE_RUNTIME_HOST_API __declspec(dllimport)
#endif
#if defined(KITE_EDITOR_HOST_EXPORTS)
#define KITE_EDITOR_HOST_API __declspec(dllexport)
#else
#define KITE_EDITOR_HOST_API __declspec(dllimport)
#endif
#if defined(KITE_STATIC_RUNTIME)
#define KITE_PLUGIN_EXPORT extern "C"
#else
#define KITE_PLUGIN_EXPORT extern "C" __declspec(dllexport)
#endif
#else
#define KITE_RUNTIME_HOST_API __attribute__((visibility("default")))
#define KITE_EDITOR_HOST_API __attribute__((visibility("default")))
#define KITE_PLUGIN_EXPORT extern "C" __attribute__((visibility("default")))
#endif
extern "C" {
KITE_RUNTIME_HOST_API const Kite::SDK::RuntimeServices* KiteRuntimeHost_GetV1() noexcept;
KITE_RUNTIME_HOST_API const char* KiteRuntimeHost_SdkFingerprint() noexcept;
KITE_RUNTIME_HOST_API const char* KiteRuntimeHost_ToolchainFingerprint() noexcept;
KITE_RUNTIME_HOST_API bool KiteRuntimeHost_BindV1(const Kite::SDK::RuntimeServices*) noexcept;
KITE_RUNTIME_HOST_API bool KiteRuntimeHost_UnbindV1(void* user) noexcept;
KITE_EDITOR_HOST_API const Kite::SDK::EditorServices* KiteEditorHost_GetV1() noexcept;
KITE_EDITOR_HOST_API const char* KiteEditorHost_SdkFingerprint() noexcept;
KITE_EDITOR_HOST_API bool KiteEditorHost_BindV1(const Kite::SDK::EditorServices*) noexcept;
KITE_EDITOR_HOST_API bool KiteEditorHost_UnbindV1(void* user) noexcept;
}

// Build helpers provide these exact identities; there is no guessed fallback.
#if defined(KITE_PLUGIN_SDK_FINGERPRINT) && defined(KITE_PLUGIN_TOOLCHAIN_FINGERPRINT) && defined(KITE_PLUGIN_BUILD_CONFIGURATION)
#define KITE_PLUGIN_DESCRIPTOR(pluginId, moduleId) \
    KITE_PLUGIN_EXPORT const Kite::PluginRuntime::PluginDescriptor* kite_plugin_get_descriptor() noexcept { \
        static const Kite::PluginRuntime::PluginDescriptor descriptor{sizeof(Kite::PluginRuntime::PluginDescriptor), \
            Kite::PluginRuntime::kPluginAbiVersion, pluginId, moduleId, KITE_PLUGIN_BUILD_CONFIGURATION, \
            KITE_PLUGIN_SDK_FINGERPRINT, KITE_PLUGIN_TOOLCHAIN_FINGERPRINT}; return &descriptor; }
#endif
