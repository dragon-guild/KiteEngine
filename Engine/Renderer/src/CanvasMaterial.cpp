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

#include <Kite/CanvasMaterial.hpp>

#include <mutex>
#include <unordered_map>

namespace Kite {
namespace {

    struct ResolverState {
        std::mutex Mutex;
        CanvasMaterialResolver::ProgramResolverFn Resolver;
        std::unordered_map<std::string, CanvasMaterialProgram> Overrides;
        uint64_t NextRevision = 1ull;
    };

    ResolverState& State() {
        static ResolverState s;
        return s;
    }

} // namespace

    void CanvasMaterialResolver::SetProgramResolver(ProgramResolverFn resolver) {
        std::lock_guard<std::mutex> lock(State().Mutex);
        State().Resolver = std::move(resolver);
    }

    void CanvasMaterialResolver::SetPublishedProgramOverride(std::string_view materialPath,
                                                             CanvasMaterialProgram program) {
        if (materialPath.empty()) return;
        std::lock_guard<std::mutex> lock(State().Mutex);
        if (program.Revision == 0ull) {
            program.Revision = State().NextRevision++;
        }
        State().Overrides[std::string(materialPath)] = std::move(program);
    }

    void CanvasMaterialResolver::ClearPublishedProgramOverride(std::string_view materialPath) {
        if (materialPath.empty()) return;
        std::lock_guard<std::mutex> lock(State().Mutex);
        State().Overrides.erase(std::string(materialPath));
    }

    void CanvasMaterialResolver::ClearPublishedProgramOverrides() {
        std::lock_guard<std::mutex> lock(State().Mutex);
        State().Overrides.clear();
    }

    bool CanvasMaterialResolver::Resolve(std::string_view materialPath,
                                         RHI::RHIShaderFormat format,
                                         CanvasMaterialProgram& outProgram,
                                         std::string& outError) {
        outProgram = {};
        outError.clear();
        if (materialPath.empty()) {
            outError = "UI_MAT_EMPTY_PATH: empty UI material path";
            return false;
        }

        ProgramResolverFn resolverCopy;
        {
            std::lock_guard<std::mutex> lock(State().Mutex);
            if (const auto it = State().Overrides.find(std::string(materialPath)); it != State().Overrides.end()) {
                if (it->second.Valid && it->second.Vertex.Format == format && it->second.Fragment.Format == format) {
                    outProgram = it->second;
                    return true;
                }
            }
            resolverCopy = State().Resolver;
        }

        if (!resolverCopy) {
            outError = "UI_MAT_NO_RESOLVER: CanvasMaterialResolver provider is not registered";
            return false;
        }
        return resolverCopy(materialPath, format, outProgram, outError);
    }

} // namespace Kite
