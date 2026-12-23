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

#include <Kite/MaterialUsageFallback.hpp>
#include <Kite/Log.hpp>

#include <mutex>
#include <string>
#include <unordered_set>

namespace Kite {
namespace {

    std::mutex g_UsageFallbackMutex;
    std::unordered_set<std::string> g_LoggedMissingUsageKeys;
    uint64_t g_MissingUsageLogCount = 0u;

} // namespace

    bool RecordMissingMaterialUsageFallback(std::string_view materialPath,
                                              MaterialUsageFlag requiredFlag) {
        const char* flagName = MaterialUsageFlagName(requiredFlag);
        std::string key;
        key.reserve(materialPath.size() + 1u + 24u);
        key.append(materialPath);
        key.push_back('|');
        key.append(flagName ? flagName : "None");

        bool isFirst = false;
        {
            std::scoped_lock lock(g_UsageFallbackMutex);
            if (g_LoggedMissingUsageKeys.insert(key).second) {
                ++g_MissingUsageLogCount;
                isFirst = true;
            }
        }
        if (isFirst) {
            KITE_WARN("MaterialGraph '{}' missing required Usage flag '{}'; falling back to built-in default material (logged once).",
                      materialPath.empty() ? "<unnamed>" : materialPath,
                      flagName ? flagName : "None");
        }
        return isFirst;
    }

    void ResetMaterialUsageFallbackLogForTests() {
        std::scoped_lock lock(g_UsageFallbackMutex);
        g_LoggedMissingUsageKeys.clear();
        g_MissingUsageLogCount = 0u;
    }

    uint64_t GetMaterialUsageFallbackCountForTests() {
        std::scoped_lock lock(g_UsageFallbackMutex);
        return g_MissingUsageLogCount;
    }

} // namespace Kite
