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

#include <Kite/EditorIconAtlas.hpp>
#include <Kite/EditorTheme.hpp>
#include <Kite/FileSystem.hpp>
#include <Kite/ImGuiLayer.hpp>
#include <Kite/ImageTextureCache.hpp>
#include <Kite/Log.hpp>
#include <Kite/RHI/RHIDevice.hpp>
#include <Kite/RHI/RHITexture.hpp>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

#if defined(_MSC_VER)
#pragma warning(push)
#pragma warning(disable : 4244 4267 4996)
#endif
#define NANOSVG_IMPLEMENTATION
#include <nanosvg.h>
#define NANOSVGRAST_IMPLEMENTATION
#include <nanosvgrast.h>
#if defined(_MSC_VER)
#pragma warning(pop)
#endif

#include <algorithm>
#include <cmath>
#include <fstream>
#include <string>
#include <vector>

namespace Kite {

    namespace {
        constexpr EditorIconMetadata kFallbackMeta = {
            EditorIconId::Count, "", "", "Unknown", "", EditorTheme::IconNeutral, EditorTheme::IconTab
        };

        constexpr EditorIconMetadata kIconTable[] = {
            { EditorIconId::Select,           "select",           "select.svg",           "Select",           "Select Tool",              EditorTheme::IconNeutral,  EditorTheme::IconViewport },
            { EditorIconId::Move,             "move",             "move.svg",             "Move",             "Move Tool",                EditorTheme::IconNeutral,  EditorTheme::IconViewport },
            { EditorIconId::Rotate,           "rotate",           "rotate.svg",           "Rotate",           "Rotate Tool",              EditorTheme::IconNeutral,  EditorTheme::IconViewport },
            { EditorIconId::Scale,            "scale",            "scale.svg",            "Scale",            "Scale Tool",               EditorTheme::IconNeutral,  EditorTheme::IconViewport },
            { EditorIconId::Transform,        "transform",        "transform.svg",        "Transform",        "Transform",                EditorTheme::IconNeutral,  EditorTheme::IconComponent },
            { EditorIconId::Space,            "space",            "space.svg",            "Space",            "Toggle World/Local Space", EditorTheme::IconNeutral,  EditorTheme::IconViewport },
            { EditorIconId::Layout,           "layout",           "layout.svg",           "Layout",           "Workspace Layout",         EditorTheme::IconNeutral,  EditorTheme::IconToolbar },

            { EditorIconId::SkyLight,         "sky-light",        "sky-light.svg",        "Sky Light",        "Sky Light / Atmosphere",   EditorTheme::IconLight,    EditorTheme::IconComponent },
            { EditorIconId::PointLight,       "point-light",      "point-light.svg",      "Point Light",      "Point Light",              EditorTheme::IconLight,    EditorTheme::IconComponent },
            { EditorIconId::SpotLight,        "spot-light",       "spot-light.svg",       "Spot Light",       "Spot Light",               EditorTheme::IconLight,    EditorTheme::IconComponent },
            { EditorIconId::Controller,       "controller",       "controller.svg",       "Controller",       "Character Controller",     EditorTheme::IconNeutral,  EditorTheme::IconComponent },
            { EditorIconId::Script,           "script",           "script.svg",           "Script",           "Script Component",         EditorTheme::IconNeutral,  EditorTheme::IconComponent },
            { EditorIconId::Camera,           "camera",           "camera.svg",           "Camera",           "Camera",                   EditorTheme::IconNeutral,  EditorTheme::IconComponent },
            { EditorIconId::Mesh,             "mesh",             "mesh.svg",             "Mesh",             "Static Mesh",              EditorTheme::IconNeutral,  EditorTheme::IconComponent },
            { EditorIconId::BoxCollider,      "box-collider",     "box-collider.svg",     "Box Collider",     "Box Collider",             EditorTheme::IconCollider, EditorTheme::IconComponent },
            { EditorIconId::SphereCollider,   "sphere-collider",  "sphere-collider.svg",  "Sphere Collider",  "Sphere Collider",          EditorTheme::IconCollider, EditorTheme::IconComponent },
            { EditorIconId::Trigger,          "trigger",          "trigger.svg",          "Trigger",          "Trigger Volume",           EditorTheme::IconTrigger,  EditorTheme::IconComponent },
            { EditorIconId::Joint,            "joint",            "joint.svg",            "Joint",            "Physics Joint",            EditorTheme::IconTrigger,  EditorTheme::IconComponent },
            { EditorIconId::Entity,           "entity",           "entity.svg",           "Entity",           "Entity",                   EditorTheme::IconNeutral,  EditorTheme::IconComponent },
            { EditorIconId::Visible,          "visible",          "visible.svg",          "Visible",          "Toggle Visibility (On)",   EditorTheme::IconNeutral,  EditorTheme::IconInline },
            { EditorIconId::Hidden,           "hidden",           "hidden.svg",           "Hidden",           "Toggle Visibility (Off)",  EditorTheme::IconMuted,    EditorTheme::IconInline },

            { EditorIconId::Play,             "play",             "play.svg",             "Play",             "Play Simulation",          EditorTheme::PlayGreen,    EditorTheme::IconToolbar },
            { EditorIconId::Pause,            "pause",            "pause.svg",            "Pause",            "Pause Simulation",         EditorTheme::PauseAmber,   EditorTheme::IconToolbar },
            { EditorIconId::Stop,             "stop",             "stop.svg",             "Stop",             "Stop Simulation",          EditorTheme::StopRed,      EditorTheme::IconToolbar },
            { EditorIconId::StepForward,      "step-forward",     "step-forward.svg",     "Step Forward",     "Step One Frame",           EditorTheme::IconNeutral,  EditorTheme::IconToolbar },

            { EditorIconId::RectTool,         "rect-tool",        "rect-tool.svg",        "Rect Tool",        "Rect Transform Tool",      EditorTheme::IconNeutral,  EditorTheme::IconViewport },
            { EditorIconId::Snap,             "snap",             "snap.svg",             "Snap",             "Toggle Snapping",          EditorTheme::IconNeutral,  EditorTheme::IconViewport },
            { EditorIconId::Grid,             "grid",             "grid.svg",             "Grid",             "Toggle Grid",              EditorTheme::IconNeutral,  EditorTheme::IconViewport },
            { EditorIconId::Globe,            "globe",            "globe.svg",            "World",            "World / Environment",      EditorTheme::IconNeutral,  EditorTheme::IconToolbar },
            { EditorIconId::ResetView,        "reset-view",       "reset-view.svg",       "Reset View",       "Reset Camera View",        EditorTheme::IconNeutral,  EditorTheme::IconViewport },
            { EditorIconId::Sparkles,         "sparkles",         "sparkles.svg",         "Effects",          "Render Effects",           EditorTheme::IconNeutral,  EditorTheme::IconViewport },

            { EditorIconId::DirectionalLight, "directional-light","directional-light.svg","Directional Light","Directional Light",        EditorTheme::IconLight,    EditorTheme::IconComponent },
            { EditorIconId::AreaLight,        "area-light",       "area-light.svg",       "Area Light",       "Area Light",               EditorTheme::IconLight,    EditorTheme::IconComponent },
            { EditorIconId::Audio,            "audio",            "audio.svg",            "Audio",            "Audio Source",             EditorTheme::IconTrigger,  EditorTheme::IconComponent },
            { EditorIconId::VFX,              "vfx",              "vfx.svg",              "VFX",              "VFX Particle System",      EditorTheme::IconLight,    EditorTheme::IconComponent },
            { EditorIconId::Decal,            "decal",            "decal.svg",            "Decal",            "Projected Decal",          EditorTheme::IconCollider, EditorTheme::IconComponent },
            { EditorIconId::Material,         "material",         "material.svg",         "Material",         "Material Asset",           EditorTheme::IconCollider, EditorTheme::IconComponent },
            { EditorIconId::Animation,        "animation",        "animation.svg",        "Animation",        "Animation Asset",          EditorTheme::IconLight,    EditorTheme::IconComponent },
            { EditorIconId::UICanvas,         "ui-canvas",        "ui-canvas.svg",        "UI Canvas",        "UI Canvas",                EditorTheme::IconTrigger,  EditorTheme::IconComponent },
            { EditorIconId::Prefab,           "prefab",           "prefab.svg",           "Prefab",           "Prefab Asset",             EditorTheme::IconNeutral,  EditorTheme::IconComponent },
            { EditorIconId::ReflectionProbe,  "reflection-probe", "reflection-probe.svg", "Reflection Probe", "Reflection Probe",         EditorTheme::IconNeutral,  EditorTheme::IconComponent },
            { EditorIconId::RigidBody,        "rigidbody",        "rigidbody.svg",        "Rigid Body",       "RigidBody 3D",             EditorTheme::IconCollider, EditorTheme::IconComponent },

            { EditorIconId::MeshSphere,       "mesh-sphere",      "mesh-sphere.svg",      "Sphere",           "Preview Sphere Mesh",      EditorTheme::IconNeutral,  EditorTheme::IconInline },
            { EditorIconId::MeshCube,         "mesh-cube",        "mesh-cube.svg",        "Cube",             "Preview Cube Mesh",        EditorTheme::IconNeutral,  EditorTheme::IconInline },
            { EditorIconId::MeshPlane,        "mesh-plane",       "mesh-plane.svg",       "Plane",            "Preview Plane Mesh",       EditorTheme::IconNeutral,  EditorTheme::IconInline },
            { EditorIconId::LightKey,         "light-key",        "light-key.svg",        "Key Light",        "Toggle Preview Key Light", EditorTheme::IconLight,    EditorTheme::IconInline },
            { EditorIconId::LightFill,        "light-fill",       "light-fill.svg",       "Fill Light",       "Toggle Preview Fill Light",EditorTheme::IconLight,    EditorTheme::IconInline },

            { EditorIconId::Save,             "save",             "save.svg",             "Save",             "Save",                     EditorTheme::IconNeutral,  EditorTheme::IconToolbar },
            { EditorIconId::Plus,             "plus",             "plus.svg",             "Add",              "Add New",                  EditorTheme::IconNeutral,  EditorTheme::IconToolbar },
            { EditorIconId::Compile,          "compile",          "compile.svg",          "Compile",          "Compile / Build",          EditorTheme::CompileCyan,  EditorTheme::IconToolbar },
            { EditorIconId::Search,           "search",           "search.svg",           "Search",           "Search",                   EditorTheme::IconNeutral,  EditorTheme::IconInline },
            { EditorIconId::Folder,           "folder",           "folder.svg",           "Folder",           "Folder",                   EditorTheme::CatFolder,    EditorTheme::IconComponent },
            { EditorIconId::FolderOpen,       "folder-open",      "folder-open.svg",      "Open Folder",      "Expanded Folder",          EditorTheme::CatFolder,    EditorTheme::IconComponent },
            { EditorIconId::Settings,         "settings",         "settings.svg",         "Settings",         "Settings",                 EditorTheme::IconNeutral,  EditorTheme::IconToolbar },
            { EditorIconId::Plugins,          "plugins",          "plugins.svg",          "Plugins",          "Plugins",                  EditorTheme::IconNeutral,  EditorTheme::IconToolbar },
            { EditorIconId::Info,             "info",             "info.svg",             "Info",             "Information",              EditorTheme::InfoBlue,     EditorTheme::IconInline },
            { EditorIconId::Warning,          "warning",          "warning.svg",          "Warning",          "Warning",                  EditorTheme::WarningAmber, EditorTheme::IconInline },
            { EditorIconId::Error,            "error",            "error.svg",            "Error",            "Error",                    EditorTheme::ErrorRed,     EditorTheme::IconInline },
            { EditorIconId::Undo,             "undo",             "undo.svg",             "Undo",             "Undo",                     EditorTheme::IconNeutral,  EditorTheme::IconToolbar },
            { EditorIconId::Lock,             "lock",             "lock.svg",             "Lock",             "Locked",                   EditorTheme::IconNeutral,  EditorTheme::IconInline },
            { EditorIconId::Unlock,           "unlock",           "unlock.svg",           "Unlock",           "Unlocked",                 EditorTheme::IconNeutral,  EditorTheme::IconInline },
        };

        static_assert(sizeof(kIconTable) / sizeof(kIconTable[0]) == static_cast<size_t>(EditorIconId::Count),
                      "EditorIconAtlas kIconTable must match EditorIconId::Count");

        bool ReadTextFile(const std::filesystem::path& path, std::string& outText) {
            std::ifstream file(path, std::ios::in | std::ios::binary);
            if (!file) return false;
            file.seekg(0, std::ios::end);
            const auto size = file.tellg();
            if (size <= 0) return false;
            outText.resize(static_cast<size_t>(size));
            file.seekg(0, std::ios::beg);
            file.read(outText.data(), size);
            return true;
        }

        // Normalize currentColor -> #FFFFFF in memory so nanosvg rasterizes a tintable white mask
        // while preserving fill-opacity / stroke-opacity shading (e.g., mesh.svg 3-face cube).
        std::string NormalizeSvgForWhiteMask(std::string svgText) {
            const std::string needle = "currentColor";
            const std::string replacement = "#FFFFFF";
            size_t pos = 0;
            while ((pos = svgText.find(needle, pos)) != std::string::npos) {
                svgText.replace(pos, needle.size(), replacement);
                pos += replacement.size();
            }
            return svgText;
        }

        size_t SelectBucketIndex(float logicalSize) {
            const auto& buckets = EditorIconCpuAtlas::kLogicalBuckets;
            for (size_t i = 0; i < buckets.size(); ++i) {
                if (logicalSize <= static_cast<float>(buckets[i]) + 0.5f) {
                    return i;
                }
            }
            return buckets.size() - 1;
        }
    } // namespace

    const EditorIconMetadata& GetEditorIconMetadata(EditorIconId id) {
        const size_t idx = static_cast<size_t>(id);
        if (idx >= static_cast<size_t>(EditorIconId::Count)) return kFallbackMeta;
        return kIconTable[idx];
    }

    ImVec4 GetEditorIconTint(EditorIconId id, EditorIconState state, bool useSemanticColor) {
        if (state == EditorIconState::Disabled) {
            return EditorTheme::IconDisabled;
        }
        if (state == EditorIconState::Active) {
            return EditorTheme::AccentPrimaryHover;
        }
        if (state == EditorIconState::Hovered) {
            return useSemanticColor ? GetEditorIconSemanticColor(id) : EditorTheme::TextPrimary;
        }
        return useSemanticColor ? GetEditorIconSemanticColor(id) : EditorTheme::IconNeutral;
    }

    const char* GetEditorIconFilename(EditorIconId id) {
        return GetEditorIconMetadata(id).Filename;
    }

    ImVec4 GetEditorIconSemanticColor(EditorIconId id) {
        return GetEditorIconMetadata(id).SemanticColor;
    }

    EditorIconId ResolveComponentEditorIcon(std::string_view componentName) {
        std::string lower(componentName);
        std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) {
            return static_cast<char>(std::tolower(c));
        });
        auto has = [&](const char* needle) { return lower.find(needle) != std::string::npos; };

        if (has("directional")) return EditorIconId::DirectionalLight;
        if (has("point") && has("light")) return EditorIconId::PointLight;
        if (has("spot")) return EditorIconId::SpotLight;
        if ((has("rect") || has("area")) && has("light")) return EditorIconId::AreaLight;
        if (has("sky") || has("fog") || has("ddgi")) return EditorIconId::SkyLight;
        if (has("camera")) return EditorIconId::Camera;
        if (has("skeletal") || has("animator") || has("animation")) return EditorIconId::Animation;
        if (has("mesh")) return EditorIconId::Mesh;
        if (has("transform") && !has("recttransform")) return EditorIconId::Transform;
        if (has("recttransform")) return EditorIconId::RectTool;
        if (has("material")) return EditorIconId::Material;
        if (has("rigidbody")) return EditorIconId::RigidBody;
        if (has("trigger")) return EditorIconId::Trigger;
        if (has("sphere") && (has("collider") || has("shape") || has("collision"))) return EditorIconId::SphereCollider;
        if (has("collider") || has("collision") || has("compound")) return EditorIconId::BoxCollider;
        if (has("joint") || has("ragdoll") || has("constraint")) return EditorIconId::Joint;
        if (has("script")) return EditorIconId::Script;
        if (has("audio")) return EditorIconId::Audio;
        if (has("vfx") || has("particle")) return EditorIconId::VFX;
        if (has("decal")) return EditorIconId::Decal;
        if (has("canvas") || has("uicanvas")) return EditorIconId::UICanvas;
        if (has("probe") || has("reflection") || has("planar")) return EditorIconId::ReflectionProbe;
        if (has("prefab")) return EditorIconId::Prefab;
        if (has("controller") || has("character")) return EditorIconId::Controller;
        return EditorIconId::Entity;
    }

    bool TryResolveEditorIconByName(std::string_view iconName, EditorIconId& outId) {
        std::string lower(iconName);
        std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) {
            return (c == '_' || c == ' ') ? '-' : static_cast<char>(std::tolower(c));
        });
        for (const auto& entry : kIconTable) {
            if (lower == entry.Name) {
                outId = entry.Id;
                return true;
            }
            // Also accept filename stem and compact alphanumeric match (e.g., "boxcollider", "ui-canvas")
            std::string compact;
            for (const char* p = entry.Name; *p; ++p) {
                if (*p != '-') compact.push_back(*p);
            }
            if (lower == compact) {
                outId = entry.Id;
                return true;
            }
            std::string stem(entry.Filename);
            if (stem.size() > 4 && stem.ends_with(".svg")) {
                stem.resize(stem.size() - 4);
            }
            if (lower == stem) {
                outId = entry.Id;
                return true;
            }
        }
        return false;
    }

    EditorIconId ResolveEditorIconByName(std::string_view iconName) {
        EditorIconId resolved = EditorIconId::Plugins;
        if (TryResolveEditorIconByName(iconName, resolved)) {
            return resolved;
        }
        return EditorIconId::Plugins;
    }

    EditorIconAtlas& EditorIconAtlas::Get() {
        static EditorIconAtlas s_Instance;
        return s_Instance;
    }

    std::filesystem::path EditorIconAtlas::ResolveSvgDirectory() {
        std::error_code ec;
#ifdef _WIN32
        wchar_t executable[32768]{};
        const auto length = GetModuleFileNameW(nullptr, executable, 32768);
        if (length > 0 && length < 32768) {
            const auto exeCandidate = std::filesystem::path(executable).parent_path() / "Resources" / "Icons" / "svg";
            if (std::filesystem::exists(exeCandidate, ec) && std::filesystem::is_directory(exeCandidate, ec)) {
                return exeCandidate;
            }
        }
#endif
        if (auto resolved = FileSystem::ResolveAssetPath(std::filesystem::path("Icons") / "svg");
            !resolved.empty() && std::filesystem::exists(resolved, ec) && std::filesystem::is_directory(resolved, ec)) {
            return resolved;
        }

        std::filesystem::path probe = std::filesystem::current_path(ec);
        for (int depth = 0; depth < 6 && !probe.empty(); ++depth) {
            const auto direct = probe / "Resources" / "Icons" / "svg";
            if (std::filesystem::exists(direct, ec) && std::filesystem::is_directory(direct, ec)) return direct;
            const auto editorRes = probe / "Editor" / "Resources" / "Icons" / "svg";
            if (std::filesystem::exists(editorRes, ec) && std::filesystem::is_directory(editorRes, ec)) return editorRes;
            probe = probe.parent_path();
        }
        return {};
    }

    bool EditorIconAtlas::BuildCpuAtlas(float dpiScale,
                                        const std::filesystem::path& svgDirectory,
                                        EditorIconCpuAtlas& outAtlas) {
        outAtlas = {};
        const float clampedScale = std::clamp(dpiScale, 0.5f, 4.0f);
        outAtlas.DpiScale = clampedScale;

        std::error_code ec;
        if (svgDirectory.empty() || !std::filesystem::exists(svgDirectory, ec)) {
            return false;
        }

        constexpr size_t kIconCount = static_cast<size_t>(EditorIconId::Count);
        constexpr size_t kBucketCount = EditorIconCpuAtlas::kLogicalBuckets.size();
        constexpr uint32_t kPadding = 1u;
        constexpr uint32_t kAtlasWidth = 1024u;

        // Parse each SVG once, then rasterize across all logical size buckets.
        std::vector<NSVGimage*> parsedIcons(kIconCount, nullptr);
        bool allLoaded = true;
        for (size_t i = 0; i < kIconCount; ++i) {
            std::string rawSvg;
            if (!ReadTextFile(svgDirectory / kIconTable[i].Filename, rawSvg)) {
                allLoaded = false;
                continue;
            }
            std::string normalized = NormalizeSvgForWhiteMask(std::move(rawSvg));
            parsedIcons[i] = nsvgParse(normalized.data(), "px", 96.0f);
            if (!parsedIcons[i] || parsedIcons[i]->width <= 0.0f || parsedIcons[i]->height <= 0.0f) {
                allLoaded = false;
            }
        }

        NSVGrasterizer* rast = nsvgCreateRasterizer();
        if (!rast) {
            for (NSVGimage* img : parsedIcons) {
                if (img) nsvgDelete(img);
            }
            return false;
        }

        struct PendingCell {
            size_t BucketIdx = 0;
            size_t IconIdx = 0;
            uint32_t X = 0;
            uint32_t Y = 0;
            uint32_t PixelSize = 0;
        };

        std::vector<PendingCell> placements;
        placements.reserve(kBucketCount * kIconCount);

        uint32_t cursorX = kPadding;
        uint32_t cursorY = kPadding;
        uint32_t rowHeight = 0;

        for (size_t b = 0; b < kBucketCount; ++b) {
            outAtlas.Buckets[b].resize(kIconCount);
            const uint32_t px = std::max(8u, static_cast<uint32_t>(std::lround(
                static_cast<float>(EditorIconCpuAtlas::kLogicalBuckets[b]) * clampedScale)));
            const uint32_t cellStride = px + kPadding * 2u;

            for (size_t i = 0; i < kIconCount; ++i) {
                if (!parsedIcons[i]) continue;
                if (cursorX + cellStride > kAtlasWidth) {
                    cursorX = kPadding;
                    cursorY += rowHeight + kPadding;
                    rowHeight = 0;
                }
                placements.push_back({ b, i, cursorX, cursorY, px });
                cursorX += cellStride;
                rowHeight = (std::max)(rowHeight, px);
            }
        }

        const uint32_t rawHeight = cursorY + rowHeight + kPadding * 2u;
        const uint32_t atlasHeight = ((rawHeight + 15u) / 16u) * 16u;

        outAtlas.Width = kAtlasWidth;
        outAtlas.Height = (std::max)(16u, atlasHeight);
        outAtlas.Pixels.resize(static_cast<size_t>(outAtlas.Width) * outAtlas.Height * 4u, 0u);

        // Initialize every pixel RGB=255, A=0 so bilinear texture filtering never introduces dark edge halos.
        for (size_t p = 0; p < outAtlas.Pixels.size(); p += 4u) {
            outAtlas.Pixels[p + 0u] = 255u;
            outAtlas.Pixels[p + 1u] = 255u;
            outAtlas.Pixels[p + 2u] = 255u;
            outAtlas.Pixels[p + 3u] = 0u;
        }

        std::vector<uint8_t> scratch;
        for (const PendingCell& cell : placements) {
            NSVGimage* img = parsedIcons[cell.IconIdx];
            if (!img) continue;

            const uint32_t px = cell.PixelSize;
            scratch.assign(static_cast<size_t>(px) * px * 4u, 0u);
            const float scale = static_cast<float>(px) / (std::max)(img->width, img->height);
            const float tx = (static_cast<float>(px) - img->width * scale) * 0.5f;
            const float ty = (static_cast<float>(px) - img->height * scale) * 0.5f;

            nsvgRasterize(rast, img, tx, ty, scale, scratch.data(),
                          static_cast<int>(px), static_cast<int>(px), static_cast<int>(px * 4u));

            for (uint32_t row = 0; row < px; ++row) {
                const uint32_t dstY = cell.Y + row;
                for (uint32_t col = 0; col < px; ++col) {
                    const uint32_t dstX = cell.X + col;
                    const uint8_t alpha = scratch[(static_cast<size_t>(row) * px + col) * 4u + 3u];
                    const size_t dstOff = (static_cast<size_t>(dstY) * outAtlas.Width + dstX) * 4u;
                    outAtlas.Pixels[dstOff + 3u] = alpha;
                }
            }

            auto& entry = outAtlas.Buckets[cell.BucketIdx][cell.IconIdx];
            entry.PixelSize = px;
            entry.UV0 = ImVec2(static_cast<float>(cell.X) / static_cast<float>(outAtlas.Width),
                               static_cast<float>(cell.Y) / static_cast<float>(outAtlas.Height));
            entry.UV1 = ImVec2(static_cast<float>(cell.X + px) / static_cast<float>(outAtlas.Width),
                               static_cast<float>(cell.Y + px) / static_cast<float>(outAtlas.Height));
            entry.Valid = true;
        }

        nsvgDeleteRasterizer(rast);
        for (NSVGimage* img : parsedIcons) {
            if (img) nsvgDelete(img);
        }

        return allLoaded && !placements.empty();
    }

    bool EditorIconAtlas::RasterizeSingleSvgCpu(std::string_view svgContent,
                                                uint32_t pixelSize,
                                                std::vector<uint8_t>& outRgbaPixels) {
        outRgbaPixels.clear();
        if (svgContent.empty() || pixelSize < 4u || pixelSize > 512u) return false;

        std::string mutableSvg = NormalizeSvgForWhiteMask(std::string(svgContent));
        NSVGimage* img = nsvgParse(mutableSvg.data(), "px", 96.0f);
        if (!img || img->width <= 0.0f || img->height <= 0.0f) {
            if (img) nsvgDelete(img);
            return false;
        }

        NSVGrasterizer* rast = nsvgCreateRasterizer();
        if (!rast) {
            nsvgDelete(img);
            return false;
        }

        outRgbaPixels.assign(static_cast<size_t>(pixelSize) * pixelSize * 4u, 0u);
        const float scale = static_cast<float>(pixelSize) / (std::max)(img->width, img->height);
        const float tx = (static_cast<float>(pixelSize) - img->width * scale) * 0.5f;
        const float ty = (static_cast<float>(pixelSize) - img->height * scale) * 0.5f;
        nsvgRasterize(rast, img, tx, ty, scale, outRgbaPixels.data(),
                      static_cast<int>(pixelSize), static_cast<int>(pixelSize), static_cast<int>(pixelSize * 4u));

        nsvgDeleteRasterizer(rast);
        nsvgDelete(img);

        for (size_t p = 0; p < outRgbaPixels.size(); p += 4u) {
            outRgbaPixels[p + 0u] = 255u;
            outRgbaPixels[p + 1u] = 255u;
            outRgbaPixels[p + 2u] = 255u;
        }
        return true;
    }

    bool EditorIconAtlas::Initialize(ImGuiLayer* layer, float dpiScale) {
        m_Layer = layer;
        if (!m_Layer) return false;
        return RebuildForDpi(dpiScale);
    }

    bool EditorIconAtlas::RebuildForDpi(float dpiScale) {
        if (!m_Layer || !m_Layer->IsInitialized()) return false;
        const auto svgDir = ResolveSvgDirectory();
        if (svgDir.empty()) {
            KITE_CORE_WARN("EditorIconAtlas: Could not locate Editor/Resources/Icons/svg directory");
            return false;
        }

        EditorIconCpuAtlas cpuAtlas;
        if (!BuildCpuAtlas(dpiScale, svgDir, cpuAtlas)) {
            KITE_CORE_WARN("EditorIconAtlas: Failed to rasterize SVG atlas from '{0}'", svgDir.generic_string());
            return false;
        }

        m_CpuAtlas = std::move(cpuAtlas);
        const float clampedScale = std::clamp(m_CpuAtlas.DpiScale, 0.75f, 3.0f);
        const uint32_t dynPx = static_cast<uint32_t>(std::clamp(
            static_cast<int>(std::lround(48.0f * clampedScale)), 32, 96));
        for (auto& [name, glyph] : m_DynamicIcons) {
            std::vector<uint8_t> pixels;
            if (RasterizeSingleSvgCpu(glyph.SvgContent, dynPx, pixels)) {
                glyph.PixelSize = dynPx;
                glyph.Pixels = std::move(pixels);
                glyph.Revision = ++m_AtlasRevision;
                glyph.Lease = {};
                glyph.Texture.reset();
            }
        }
        return UploadCurrentAtlas();
    }

    bool EditorIconAtlas::UploadCurrentAtlas() {
        if (!m_Layer || m_CpuAtlas.Pixels.empty()) {
            return false;
        }

        bool uploaded = false;
        m_Layer->ExecuteOnOwnerThread([&] {
            if (!m_Layer || !RHI::RHIDevice::Get().CanCreateResources()) {
                return;
            }

            auto decoded = std::make_shared<DecodedImage>();
            decoded->Format = CookedPixelFormat::RGBA8_UNORM;
            decoded->SourceChannels = 4;
            decoded->Options.UsageHint = ImageUsageHint::UI;
            ImageMipData mip{};
            mip.Width = m_CpuAtlas.Width;
            mip.Height = m_CpuAtlas.Height;
            mip.Pixels = m_CpuAtlas.Pixels;
            decoded->Mips.push_back(std::move(mip));

            ImageSourceData src{};
            src.SourceKey = "KiteEditorIconAtlas";
            src.ImportKey = "nanosvg";
            src.RequestKey = "KiteEditorIconAtlas";
            src.Revision = ++m_AtlasRevision;
            src.Image = decoded;

            auto texture = ImageTextureCache::GetNative(src);
            if (!texture || !texture->IsValid()) {
                KITE_CORE_WARN("EditorIconAtlas: Failed to upload GPU texture");
                return;
            }

            auto lease = m_Layer->RegisterTexture(*texture);
            if (!lease.IsValid()) {
                KITE_CORE_WARN("EditorIconAtlas: Failed to register atlas descriptor lease");
                return;
            }

            m_Texture = std::move(texture);
            m_TextureLease = std::move(lease);

            for (auto& [name, glyph] : m_DynamicIcons) {
                if (!glyph.Lease.IsValid()) {
                    UploadDynamicGlyph(name, glyph);
                }
            }
            uploaded = true;
        });
        return uploaded;
    }

    bool EditorIconAtlas::UploadDynamicGlyph(const std::string& iconName, DynamicGlyph& glyph) {
        if (!m_Layer || !m_Layer->IsInitialized() || glyph.Pixels.empty() || glyph.PixelSize == 0u) {
            return false;
        }

        bool uploaded = false;
        m_Layer->ExecuteOnOwnerThread([&] {
            if (!m_Layer || !m_Layer->IsInitialized() || !RHI::RHIDevice::Get().CanCreateResources()) {
                return;
            }

            auto decoded = std::make_shared<DecodedImage>();
            decoded->Format = CookedPixelFormat::RGBA8_UNORM;
            decoded->SourceChannels = 4;
            decoded->Options.UsageHint = ImageUsageHint::UI;
            ImageMipData mip{};
            mip.Width = glyph.PixelSize;
            mip.Height = glyph.PixelSize;
            mip.Pixels = glyph.Pixels;
            decoded->Mips.push_back(std::move(mip));

            ImageSourceData src{};
            src.SourceKey = "KitePluginIcon/" + iconName;
            src.ImportKey = "nanosvg";
            src.RequestKey = src.SourceKey;
            src.Revision = glyph.Revision;
            src.Image = decoded;

            auto texture = ImageTextureCache::GetNative(src);
            if (!texture || !texture->IsValid()) {
                KITE_CORE_WARN("EditorIconAtlas: Failed to upload dynamic plugin icon '{0}'", iconName);
                return;
            }

            auto lease = m_Layer->RegisterTexture(*texture);
            if (!lease.IsValid()) {
                KITE_CORE_WARN("EditorIconAtlas: Failed to register lease for plugin icon '{0}'", iconName);
                return;
            }

            glyph.Texture = std::move(texture);
            glyph.Lease = std::move(lease);
            uploaded = true;
        });
        return uploaded;
    }

    bool EditorIconAtlas::RegisterDynamicIconSvg(std::string_view iconName, std::string_view svgContent) {
        if (iconName.empty() || svgContent.empty()) return false;
        const float clampedScale = m_CpuAtlas.DpiScale > 0.0f
            ? std::clamp(m_CpuAtlas.DpiScale, 0.75f, 3.0f)
            : 1.0f;
        const uint32_t px = static_cast<uint32_t>(std::clamp(
            static_cast<int>(std::lround(48.0f * clampedScale)), 32, 96));

        DynamicGlyph glyph{};
        if (!RasterizeSingleSvgCpu(svgContent, px, glyph.Pixels)) {
            return false;
        }
        glyph.SvgContent = std::string(svgContent);
        glyph.PixelSize = px;
        glyph.Revision = ++m_AtlasRevision;

        const std::string key(iconName);
        if (m_Layer && m_Layer->IsInitialized()) {
            UploadDynamicGlyph(key, glyph);
        }
        m_DynamicIcons[key] = std::move(glyph);
        return true;
    }

    void EditorIconAtlas::UnregisterDynamicIcon(std::string_view iconName) {
        if (iconName.empty()) return;
        m_DynamicIcons.erase(std::string(iconName));
    }

    void EditorIconAtlas::ClearDynamicIcons() {
        m_DynamicIcons.clear();
    }

    bool EditorIconAtlas::HasDynamicIcon(std::string_view iconName) const {
        if (iconName.empty()) return false;
        return m_DynamicIcons.find(std::string(iconName)) != m_DynamicIcons.end();
    }

    void EditorIconAtlas::Shutdown() {
        m_DynamicIcons.clear();
        m_TextureLease = {};
        m_Texture.reset();
        m_Layer = nullptr;
    }

    bool EditorIconAtlas::IsReady() const {
        return m_TextureLease.IsValid() && m_TextureLease.GetID() != 0;
    }

    bool EditorIconAtlas::Draw(ImDrawList* dl,
                               ImVec2 pos,
                               float logicalSize,
                               EditorIconId id,
                               ImU32 tint) const {
        if (!dl || !m_TextureLease.IsValid()) return false;
        const uint64_t texID = m_TextureLease.GetID();
        if (texID == 0) return false;

        const size_t iconIdx = static_cast<size_t>(id);
        if (iconIdx >= static_cast<size_t>(EditorIconId::Count)) return false;

        const size_t bucketIdx = SelectBucketIndex(logicalSize);
        const auto& bucket = m_CpuAtlas.Buckets[bucketIdx];
        if (iconIdx >= bucket.size() || !bucket[iconIdx].Valid) return false;

        const auto& glyph = bucket[iconIdx];
        const ImVec2 snappedPos(std::floor(pos.x + 0.5f), std::floor(pos.y + 0.5f));
        const ImVec2 endPos(snappedPos.x + logicalSize, snappedPos.y + logicalSize);
        dl->AddImage(static_cast<ImTextureID>(texID),
                     snappedPos, endPos, glyph.UV0, glyph.UV1, tint);
        return true;
    }

    bool EditorIconAtlas::DrawCentered(ImDrawList* dl,
                                       ImVec2 center,
                                       float logicalSize,
                                       EditorIconId id,
                                       ImU32 tint) const {
        return Draw(dl,
                    ImVec2(center.x - logicalSize * 0.5f, center.y - logicalSize * 0.5f),
                    logicalSize, id, tint);
    }

    bool EditorIconAtlas::DrawByName(ImDrawList* dl,
                                     ImVec2 pos,
                                     float logicalSize,
                                     std::string_view iconName,
                                     ImU32 tint) const {
        if (!dl || iconName.empty()) return false;
        const auto it = m_DynamicIcons.find(std::string(iconName));
        if (it != m_DynamicIcons.end()) {
            if (!it->second.Lease.IsValid()) return false;
            const uint64_t texID = it->second.Lease.GetID();
            if (texID == 0) return false;
            const ImVec2 snappedPos(std::floor(pos.x + 0.5f), std::floor(pos.y + 0.5f));
            const ImVec2 endPos(snappedPos.x + logicalSize, snappedPos.y + logicalSize);
            dl->AddImage(static_cast<ImTextureID>(texID),
                         snappedPos, endPos, ImVec2(0.0f, 0.0f), ImVec2(1.0f, 1.0f), tint);
            return true;
        }
        return Draw(dl, pos, logicalSize, ResolveEditorIconByName(iconName), tint);
    }

    bool EditorIconAtlas::DrawCenteredByName(ImDrawList* dl,
                                             ImVec2 center,
                                             float logicalSize,
                                             std::string_view iconName,
                                             ImU32 tint) const {
        return DrawByName(dl,
                          ImVec2(center.x - logicalSize * 0.5f, center.y - logicalSize * 0.5f),
                          logicalSize, iconName, tint);
    }

} // namespace Kite
