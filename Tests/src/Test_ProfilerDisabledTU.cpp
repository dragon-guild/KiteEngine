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

#ifdef KITE_ENABLE_PROFILER
#undef KITE_ENABLE_PROFILER
#endif
#define KITE_ENABLE_PROFILER 0

#include <Kite/Profiler.hpp>

#if KITE_ENABLE_PROFILER != 0
#error "KITE_ENABLE_PROFILER must evaluate to 0 inside Test_ProfilerDisabledTU.cpp"
#endif

bool VerifyProfilerMacrosDisabledTU() {
    KITE_PROFILE_THREAD("DisabledThread");
    KITE_PROFILE_FRAME(0);
    {
        KITE_PROFILE_SCOPE("DisabledScope");
        KITE_PROFILE_SCOPE_CAT("DisabledCategorizedScope", "Test");
        KITE_PROFILE_SCOPE_DYNAMIC("DisabledDynamicScope");
        KITE_PROFILE_SCOPE_DYNAMIC_CAT("DisabledDynamicCatScope", "Test");
        KITE_PROFILE_COUNTER("DisabledCounter", 42.0);
        KITE_PROFILE_COUNTER_DYNAMIC("DisabledDynamicCounter", 7.0);
    }
    return true;
}
