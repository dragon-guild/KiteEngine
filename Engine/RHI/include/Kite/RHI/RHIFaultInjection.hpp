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
#include <NRI.h>
#include <Kite/RHI/RHIStatus.hpp>
#include <functional>
#include <optional>
#include <string_view>
#include <utility>

namespace Kite::RHI {
    // Scoped, owner-thread fault injection at real native operation boundaries.
    // Returning no result executes the native operation normally.
    class ScopedRHIFault final {
    public:
        using Hook = std::function<std::optional<nri::Result>(std::string_view)>;
        explicit ScopedRHIFault(Hook hook) : m_Previous(std::exchange(CurrentHook(), std::move(hook))) {}
        ~ScopedRHIFault() { CurrentHook() = std::move(m_Previous); }
        ScopedRHIFault(const ScopedRHIFault&) = delete;
        ScopedRHIFault& operator=(const ScopedRHIFault&) = delete;
        KITE_API static Hook& CurrentHook();
        template<class F> static nri::Result Invoke(std::string_view operation, F&& nativeCall) {
            nri::Result result = nri::Result::SUCCESS;
            bool injected = false;
            if (!IsRHIOperationAllowed(operation)) {
                result = nri::Result::FAILURE;
                injected = true;
            }
            if (auto& hook = CurrentHook()) {
                if (auto failure = hook(operation); failure && *failure != nri::Result::SUCCESS) {
                    result = *failure;
                    injected = true;
                }
            }
            if (!injected) result = std::forward<F>(nativeCall)();
            ReportRHIFailure(result, operation, ScopedRHIOperation::Resource());
            return result;
        }
    private:
        Hook m_Previous;
    };
}
