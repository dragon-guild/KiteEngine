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

#include <Kite/Components.hpp>
#include <Kite/VFXComponents.hpp>
#include <iosfwd>
#include <string>

namespace Kite {

    struct VFXComponentParseState {
        bool InInlineBlock = false;
        std::string InlineBuffer;
        bool HadError = false;
    };

    void WriteVFXComponentLines(std::ostream& out, const VFXComponent& comp);
    bool ReadVFXComponentLine(const std::string& rawLine,
                              const std::string& trimmed,
                              VFXComponent& comp,
                              VFXComponentParseState& state);
    bool FinalizeVFXComponentParse(VFXComponent& comp, VFXComponentParseState& state);

    void WriteCharacterVFXComponentLines(std::ostream& out, const CharacterVFXComponent& cvfx);
    bool ReadCharacterVFXComponentLine(const std::string& trimmed, CharacterVFXComponent& cvfx);

} // namespace Kite
