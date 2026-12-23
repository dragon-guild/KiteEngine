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
#include <cstdint>

// Windows x64 uses the platform C calling convention. No ownership, exceptions,
// STL, vendor objects or compiler RTTI cross this boundary. All strings are UTF-8,
// NUL-terminated, borrowed and valid until module/session teardown. Start must
// join initialization work before returning; failure transfers no work to host.
namespace Kite::PluginRuntime {
inline constexpr std::uint32_t kPluginAbiVersion = 2;
struct PluginHostApi {
    std::uint32_t struct_size;
    std::uint32_t abi_version;
    void* user_data;
    std::uint64_t owner_id;
    const char* sdk_fingerprint;
    bool (*register_resource)(void*, const char*, void*, void (*)(void*));
    const void* (*get_service)(void*, std::uint32_t service_id, std::uint32_t minimum_size);
};
struct PluginDescriptor {
    std::uint32_t struct_size;
    std::uint32_t abi_version;
    const char* plugin_id;
    const char* module_id;
    const char* build_config;
    const char* sdk_fingerprint;
    const char* toolchain_fingerprint;
};
using GetDescriptorFn = const PluginDescriptor* (*)();
using StartFn = bool (*)(const PluginHostApi*);
using StopFn = void (*)();
}
