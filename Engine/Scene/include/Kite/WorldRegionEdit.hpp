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
#include <Kite/WorldRecords.hpp>
#include <set>

namespace Kite {
    class Scene;
    // The authoring registry remains complete. A region is an independent working copy.
    class WorldRegionEdit {
    public:
        KITE_API bool Begin(std::string_view full, std::set<uint64_t> visible, std::string& error);
        KITE_API std::string Region() const;
        KITE_API bool Apply(std::string_view edited, const std::set<uint64_t>& deleted, std::string& error);
        KITE_API bool Undo();
        KITE_API bool Redo();
        std::string Complete() const { return m_Full.Write(); }
        bool Dirty() const { return !m_Undo.empty(); }
    private:
        WorldRecords m_Full;
        std::set<uint64_t> m_Visible;
        std::vector<WorldRecords> m_Undo, m_Redo;
    };
}
