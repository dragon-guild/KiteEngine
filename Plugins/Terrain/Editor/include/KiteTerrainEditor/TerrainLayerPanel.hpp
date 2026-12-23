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
#include <Kite/PluginSDK.hpp>
#include <cstdint>

namespace KiteTerrainEditor {

struct TerrainLayerPanel {
    static bool PushSnapshotUndo(const Kite::SDK::RuntimeServices* runtime,
                                 const Kite::SDK::EditorViewportToolService* viewportTools,
                                 std::uint64_t owner,
                                 Kite::SDK::EntityRef entity,
                                 const char* label,
                                 void* beforeSnap,
                                 void* afterSnap);

    static std::uint32_t FlushPendingErosionUndo(const Kite::SDK::RuntimeServices* runtime,
                                                 const Kite::SDK::EditorViewportToolService* viewportTools,
                                                 std::uint64_t owner,
                                                 Kite::SDK::EntityRef entity,
                                                 void* terrainComp);

    static void Draw(const Kite::SDK::EditorServices* editor,
                     const Kite::SDK::RuntimeServices* runtime,
                     const Kite::SDK::EditorViewportToolService* viewportTools,
                     std::uint64_t owner,
                     Kite::SDK::EntityRef entity,
                     void* terrainComp);

    static void DrawInPanel(const Kite::SDK::EditorPanelService* panels,
                            const Kite::SDK::RuntimeServices* runtime,
                            const Kite::SDK::EditorViewportToolService* viewportTools,
                            std::uint64_t owner,
                            Kite::SDK::EntityRef entity,
                            void* terrainComp);
};

} // namespace KiteTerrainEditor
