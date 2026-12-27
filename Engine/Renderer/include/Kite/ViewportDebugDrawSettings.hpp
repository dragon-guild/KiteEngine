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
#include <Kite/PhysicsDrawSettings.hpp>
#include <string>
#include <string_view>
#include <unordered_map>

namespace Kite {

    struct ViewportDebugDrawSettings {
        bool Enabled = false;
        bool ShowPhysicsDebug = false;
        bool ShowDestructionConnectivity = false;
        PhysicsDrawSettings Physics{};
        bool ShowEntityBounds = false;
        bool ShowLightVolumes = false;
        bool ShowReflectionProbes = false;
        bool ShowNavMesh = false;
        bool ShowWindFieldGrid = false;
        bool ShowMotionMatching = false;
        bool ShowExtensionDebug = true;
        bool DepthTestEnabled = true;
        std::unordered_map<std::string, bool> CustomChannels{
            {"NavMeshPolys", false},
            {"NavMeshTileBorders", false},
            {"NavMeshObstacles", false},
            {"NavOffMeshLinks", false},
            {"NavAgentPaths", false},
            {"WindFieldGrid", false},
            {"MotionMatching", false},
            {"TerrainChunkBounds", false},
            {"TerrainLODColors", false},
            {"TerrainSlopeHeatmap", false},
            {"SplineFrames", false},
            {"WaterFlow", false},
            {"StreamingRings", false},
            {"TextureMipStreaming", false},
            {"FoliageCells", false},
            {"FoliageCollisionPool", false},
            {"GrassBendMap", false},
            {"DDGICascades", false},
            {"DDGIProbeStates", false}
        };

        static ViewportDebugDrawSettings Disabled() {
            ViewportDebugDrawSettings s{};
            s.Enabled = false;
            s.ShowPhysicsDebug = false;
            s.ShowEntityBounds = false;
            s.ShowLightVolumes = false;
            s.ShowReflectionProbes = false;
            s.ShowNavMesh = false;
            s.ShowWindFieldGrid = false;
            s.ShowMotionMatching = false;
            s.ShowExtensionDebug = false;
            return s;
        }

        bool HasAnyOverlayEnabled() const {
            if (!Enabled) return false;
            if (ShowPhysicsDebug || ShowDestructionConnectivity || ShowEntityBounds || ShowLightVolumes || ShowReflectionProbes || ShowNavMesh || ShowWindFieldGrid || ShowMotionMatching) {
                return true;
            }
            for (const auto& [name, on] : CustomChannels) {
                (void)name;
                if (on) return true;
            }
            return false;
        }

        bool IsChannelEnabled(std::string_view channel) const {
            if (!ShowExtensionDebug) {
                return false;
            }
            if (channel.empty()) {
                return true;
            }
            if (const auto it = CustomChannels.find(std::string(channel)); it != CustomChannels.end()) {
                return it->second;
            }
            return true;
        }

        bool IsNavChannelEnabled(std::string_view channel) const {
            if (channel.empty()) {
                return false;
            }
            if (const auto it = CustomChannels.find(std::string(channel)); it != CustomChannels.end()) {
                return it->second;
            }
            return false;
        }

        bool IsWindChannelEnabled() const {
            return ShowWindFieldGrid || IsNavChannelEnabled("WindFieldGrid");
        }

        void SetChannelEnabled(std::string channel, bool enabled) {
            if (!channel.empty()) {
                CustomChannels[std::move(channel)] = enabled;
            }
        }
    };

} // namespace Kite
