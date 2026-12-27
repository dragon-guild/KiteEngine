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

#include "AnimClipCli.hpp"
#include "MeshCli.hpp"
#include "MotionMatchCli.hpp"
#include "PluginCli.hpp"
#include "AICli.hpp"
#include "FractureCli.hpp"
#include "SplineCli.hpp"
#include "VFXCli.hpp"
#include "VehicleCli.hpp"
#include "WeatherCli.hpp"
#include <Kite/AnimationImporter.hpp>
#include <Kite/AssetImporter.hpp>
#include <Kite/AssetLinter.hpp>
#include <Kite/FoliageImporter.hpp>
#include <Kite/Log.hpp>
#include <Kite/MaterialImporter.hpp>
#include <Kite/MediaImporter.hpp>
#include <Kite/ModelImporter.hpp>
#include <Kite/Path.hpp>
#include <Kite/Project.hpp>
#include <Kite/ProjectCooker.hpp>
#include <Kite/ProjectSerializer.hpp>
#include <Kite/TerrainImporter.hpp>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <csignal>
#include <filesystem>
#include <functional>
#include <future>
#include <iostream>
#include <string>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace {

    std::atomic_bool g_CookerCancelRequested{ false };

    void SignalCancelHandler(int) {
        g_CookerCancelRequested.store(true);
    }

#ifdef _WIN32
    BOOL WINAPI ConsoleCtrlCancelHandler(DWORD ctrlType) {
        if (ctrlType == CTRL_C_EVENT || ctrlType == CTRL_BREAK_EVENT || ctrlType == CTRL_CLOSE_EVENT) {
            g_CookerCancelRequested.store(true);
            return TRUE;
        }
        return FALSE;
    }
#endif

    void PrintUsage() {
        std::cout
            << "KiteCooker 0.2.0 (Modular Headless Asset & Project Cooker CLI)\n"
            << "Usage:\n"
            << "  KiteCooker --help | -h | help\n"
            << "  KiteCooker --version\n"
            << "  KiteCooker pack --project <path.kiteproj> [options]\n"
            << "  KiteCooker lint --project <path.kiteproj> [options]\n"
            << "  KiteCooker import-model --project <path.kiteproj> --source <file_or_dir> [options]     (alias: import)\n"
            << "  KiteCooker import-material --project <path.kiteproj> --source <dir_or_tex> [options]\n"
            << "  KiteCooker import-animation --project <path.kiteproj> --source <fbx_or_gltf> [options]\n"
            << "  KiteCooker import-media --project <path.kiteproj> [--source <file> | --kind physics-material] [options]\n"
            << "  KiteCooker import-terrain --project <path.kiteproj> --source <heightmap.png|.r16> [options]\n"
            << "  KiteCooker import-foliage --project <path.kiteproj> --species <kv;...> [options]\n"
            << "  KiteCooker import-volume --project <path.kiteproj> --name <Name> [--procedural-fire-smoke] [options]\n"
            << "  KiteCooker anim-inspect <clip.kiteasset> [--project <p>] [--bones a,b] [--keys] [--max-keys N] [--all-keys] [--format text|json]\n"
            << "  KiteCooker anim-unpack <clip.kiteasset> (--out <file> | --in-place) [--bones a,b] [--project <p>]\n"
            << "  KiteCooker anim-pack (<clip.kiteasset> [--out <target>] | --patch <patch> <target> | --dir <dir> [--recursive] [--force]) [--project <p>]\n"
            << "  KiteCooker anim-bake-footlock <clip_or_dir> [--recursive] [--project <p>] [--skeleton <skel>] [--left-foot <bone>] [--right-foot <bone>] [--speed-threshold <m/s>] [--height-threshold <m>] [--min-hold <s>] [--blend-time <s>] [--dry-run] [--format text|json]\n"
            << "  KiteCooker mesh-inspect <mesh.kiteasset> [--project <p>] [--format text|json]\n"
            << "  KiteCooker mesh-unpack <mesh.kiteasset> (--out <file> | --in-place) [--project <p>]\n"
            << "  KiteCooker mesh-pack (<mesh.kiteasset> [--out <target>] | --dir <dir> [--recursive] [--force]) [--project <p>]\n"
            << "  KiteCooker skel-inspect <skeletal_mesh.kiteasset> [--project <p>] [--bones] [--format text|json]\n"
            << "  KiteCooker skel-cook-clusters <skeletal_mesh.kiteasset> [--project <p>]\n"
            << "  KiteCooker mm-inspect <asset.kiteasset> [--project <p>] [--format text|json]\n"
            << "  KiteCooker chooser-inspect <chooser.kiteasset> [--project <p>] [--eval k=v,...] [--format text|json]\n"
            << "  KiteCooker spline-inspect <scene.kitescene> [--format text|json]\n"
            << "  KiteCooker vfx-inspect <effect.kiteasset> [--format text|json]\n"
            << "  KiteCooker fracture --name <Name> [--project <p>] [--mode uniform|radial|brick|planar] [options]\n"
            << "  KiteCooker fracture-inspect <asset.kiteasset> [--format text|json]\n"
            << "  KiteCooker ai-inspect <bt.kiteasset|scene.kitescene> [--format text|json]\n"
            << "  KiteCooker weather-inspect <profile.kiteasset|scene.kitescene> [--format text|json]\n"
            << "  KiteCooker vehicle-inspect <blueprint.kiteasset|scene.kitescene> [--format text|json]\n"
            << "  KiteCooker plugin-inspect <project_or_scene_or_dir> [--format text|json] [--engine-plugins <dir>]\n\n"
            << "Pack Options:\n"
            << "  --project <path>            Required path to .kiteproj file\n"
            << "  --output <dir>              Output directory (default: <projectDir>/Export)\n"
            << "  --package <filename>        Package archive filename (default: Data.kitepak)\n"
            << "  --profile <Dev|Shipping>    Development or Shipping cook profile\n"
            << "  --backends <list>           Target shader backends (default: dx12,vulkan)\n"
            << "  --no-bake-meshes            Skip baking text .kiteasset meshes into .kitebin\n"
            << "  --no-shaders                Skip bundling engine shader sources\n"
            << "  --no-prewarm-shaders        Skip offline DXIL/SPIR-V .kiteshader prewarming\n"
            << "  --shaders-dir <dir>         Explicit shader directory\n"
            << "  --derived-cache <dir>       Explicit derived cache directory\n"
            << "  --copy-executables          Copy standalone player binaries when available\n"
            << "  --executable-dir <dir>      Explicit executable directory for standalone binaries\n"
            << "  --require-scripts-dll       Require KiteScripts.dll alongside KiteRuntime.exe\n"
            << "  --no-verify-runtime         Skip staged KiteRuntime --check-content verification\n"
            << "  --no-lint                   Skip pre-cook AssetLinter preflight\n\n"
            << "Lint Options:\n"
            << "  --project <path>            Required path to .kiteproj file\n"
            << "  --profile <name>            Target cook profile (Development, Shipping, or custom)\n"
            << "  --format <text|json>        Diagnostic output format (default: text)\n"
            << "  --engine-plugins <dir>      Optional Engine/Plugins root for overlay discovery\n"
            << "  --warnings-as-errors        Treat warnings as failures (exit 1)\n\n"
            << "Model Import Options (import-model | import):\n"
            << "  --project <path>            Required path to .kiteproj file\n"
            << "  --source <path>             Required source model (.fbx/.gltf/.glb/.obj/.kiteasset) or pack folder\n"
            << "  --model <filter>            Optional filename/path substring selector in pack folder\n"
            << "  --name <name>               Override clean asset base name\n"
            << "  --prefer-res <res>          Preferred resolution token for PBR maps (default: 2k)\n"
            << "  --max-res <px>              Optional max texture dimension cap (downscales oversized maps to PNG)\n"
            << "  --mesh <relPath>            Override output mesh .kiteasset relative to AssetDir\n"
            << "  --texture-dir <relDir>      Override copied texture dir relative to AssetDir\n"
            << "  --albedo/--normal/--roughness/--metallic/--ao/--emissive/--orm/--height <file>\n"
            << "  --relief-mode <None|ParallaxOcclusion|NaniteTessellation|Auto>\n"
            << "  --height-scale <0..0.25> / --disp-mag <0..2> / --disp-center <0..1> / --height-from-normal / --auto-relief / --pack-orm-height-alpha\n"
            << "  --flip-normal-y / --normal-convention <auto|gl|dx|opengl|directx>\n"
            << "  --no-textures / --copy-all-textures / --no-split-submeshes / --skip-existing\n"
            << "  --pivot <center|bottom|preserve>  Mesh origin placement (default: center)\n"
            << "  --foliage-normals <0..1>          Flip downward normals up & blend toward hemisphere\n"
            << "  --prefab [relPath]          Create reusable Prefab .kiteasset (default: prefabs/<Name>.kiteasset)\n"
            << "  --scene <path.kitescene>    Instantiate imported asset/prefab into target scene\n"
            << "  --create-scene / --replace / --tag <name> / --pos x,y,z / --rot rx,ry,rz / --scale s|sx,sy,sz\n"
            << "  --engine-plugins <dir> / --no-lint / --dry-run / --format <text|json>\n\n"
            << "Material Import Options (import-material):\n"
            << "  --project <path>            Required path to .kiteproj file\n"
            << "  --source <dir_or_file>      Texture pack folder or texture file (optional if slots set explicitly)\n"
            << "  --name <name>               Override Material name (default: folder/file stem)\n"
            << "  --prefer-res <res>          Preferred resolution token (default: 2k)\n"
            << "  --max-res <px>              Optional max texture dimension cap (e.g. 2048 for clean Dev lint)\n"
            << "  --material <relPath>        Override output .kiteasset relative to AssetDir (default: materials/<Name>.kiteasset)\n"
            << "  --texture-dir <relDir>      Override copied texture dir (default: textures/<Name>)\n"
            << "  --albedo/--normal/--roughness/--metallic/--ao/--emissive/--orm/--height <file>\n"
            << "  --relief-mode <None|ParallaxOcclusion|NaniteTessellation|Auto>\n"
            << "  --height-scale <0..0.25> / --disp-mag <0..2> / --disp-center <0..1> / --height-from-normal / --auto-relief / --pack-orm-height-alpha\n"
            << "  --flip-normal-y / --normal-convention <auto|gl|dx|opengl|directx>\n"
            << "  --parent <mat.kiteasset>    Create MaterialInstance inheriting Parent Master/Instance\n"
            << "  --uv-tiling <u,v>           Texture UV tiling (default: 1,1)\n"
            << "  --uv-offset <u,v>           Texture UV offset (default: 0,0)\n"
            << "  --surface <Opaque|Cutout|Transparent|Additive>  Surface shading mode (default: Opaque)\n"
            << "  --cull <Back|Front|None>    Face culling mode (default: Back)\n"
            << "  --alpha-cutoff <0..1>       Cutout alpha threshold (default: 0.5)\n"
            << "  --roughness-val <f> / --metallic-val <f> / --normal-strength <f> / --albedo-color r,g,b,a\n"
            << "  --descriptors               Also emit TextureDescriptor .kiteasset files next to textures\n"
            << "  --scene <path.kitescene> --entity <Tag>  Assign imported material onto a scene entity\n"
            << "  --copy-all-textures / --skip-existing / --engine-plugins <dir> / --no-lint / --dry-run / --format <text|json>\n\n"
            << "Animation Import Options (import-animation):\n"
            << "  --project <path>            Required path to .kiteproj file\n"
            << "  --source <path>             Required .fbx/.gltf/.glb file or pack folder\n"
            << "  --selector <filter>         Optional filename/path substring selector in pack folder\n"
            << "  --name <name>               Override character/motion base name\n"
            << "  --mode <auto|character|motion>  Force Skinned Character or Meshless Motion pipeline\n"
            << "  --output-dir <relDir>       Override output directory relative to AssetDir\n"
            << "  --skeleton <skel.kiteasset> Attach motion clips onto an existing Skeleton (motion mode)\n"
            << "  --no-clips / --starter-controller / --no-lods  Character import toggles\n"
            << "  --engine-plugins <dir> / --no-lint / --dry-run / --format <text|json>\n\n"
            << "Media Import Options (import-media):\n"
            << "  --project <path>            Required path to .kiteproj file\n"
            << "  --source <file>             Source audio/texture/hdri/ies/lut/vectorfield file\n"
            << "  --kind <auto|audio|texture|hdri|ies|lut|vectorfield|physics-material>\n"
            << "  --name <name> / --output <relPath> / --skip-existing\n"
            << "  --descriptor / --tex-type <Color|NormalMap|Data|CubemapHDR> / --max-res <px>\n"
            << "  --friction <f> / --restitution <f> / --density <f> / --surface-tag <tag>  (physics-material)\n"
            << "  --engine-plugins <dir> / --no-lint / --dry-run / --format <text|json>\n\n"
            << "Terrain Import Options (import-terrain):\n"
            << "  --project <path>            Required path to .kiteproj file\n"
            << "  --source <file>             Required 16-bit PNG or .r16/.raw heightmap\n"
            << "  --raw-width <px> / --raw-depth <px> / --raw-big-endian  (RAW16 geometry)\n"
            << "  --name <name> / --output <relPath>  (.kiteterrain output under AssetDir)\n"
            << "  --chunk-size <33|65> / --splat-res <8..256> / --spacing <m> / --elevation <m>\n"
            << "  --min-height <m> / --max-height <m> / --clipmap / --streaming / --auto-splat\n"
            << "  --biome <island>            Preset 5-layer biome rules (Sand/Grass/Dirt_Moss/Cliff_Rock/Snow) + Auto-Splat\n"
            << "  --layer-mat <idx>:<vfs> / --layer-tex <idx>:<alb>[,<nrm>[,<orm>]] / --layer-tiling <idx>:<f> / --layer-color <idx>:<r,g,b>\n"
            << "  --splat-bank0 <raw> / --splat-bank1 <raw> / --splat-width <px> / --splat-height <px>\n"
            << "  --scene <path.kitescene> / --create-scene / --replace / --add-sky / --add-ocean / --sea-level <m> / --tag <name> / --pos x,y,z\n"
            << "  --skip-existing / --engine-plugins <dir> / --no-lint / --dry-run / --format <text|json>\n\n"
            << "Foliage Import Options (import-foliage):\n"
            << "  --project <path>            Required path to .kiteproj file\n"
            << "  --species <k=v;...>         Repeatable semicolon-separated species definition\n"
            << "  --name <name> / --output <relPath> / --scene <path.kitescene> / --create-scene / --replace / --tag <name>\n"
            << "  --add-wind / --streaming / --cell-size <m> / --engine-plugins <dir> / --no-lint / --dry-run / --format <text|json>\n";
    }

    std::string ToLowerAscii(std::string s) {
        std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
            return static_cast<char>(std::tolower(c));
        });
        return s;
    }

    bool ParseProfileArg(const std::string& raw, Kite::CookProfile& outProfile, std::string& outName) {
        const std::string lower = ToLowerAscii(raw);
        if (lower == "development" || lower == "dev") {
            outProfile = Kite::CookProfile::Development;
            outName = "Development";
            return true;
        }
        if (lower == "shipping" || lower == "ship") {
            outProfile = Kite::CookProfile::Shipping;
            outName = "Shipping";
            return true;
        }
        return false;
    }

    int HandlePack(const std::vector<std::string>& args) {
        Kite::CookSettings settings;
        settings.CopyExecutables = false;
        settings.RequireScriptsDll = false;
        settings.RunAssetLintPreflight = true;

        std::filesystem::path projectPath;
        std::filesystem::path outputDir;
        bool hasOutputDir = false;
        std::string profileName = "Development";

        for (size_t i = 0; i < args.size(); ++i) {
            const std::string& arg = args[i];
            const auto needValue = [&](const std::string& flag, std::string& outVal) -> bool {
                if (i + 1 >= args.size()) {
                    std::cerr << "KiteCooker error: Missing value for argument '" << flag << "'\n";
                    return false;
                }
                outVal = args[++i];
                return true;
            };

            if (arg == "--project") {
                std::string val;
                if (!needValue(arg, val)) return 2;
                projectPath = Kite::PathFromUtf8(val);
            } else if (arg == "--output") {
                std::string val;
                if (!needValue(arg, val)) return 2;
                outputDir = Kite::PathFromUtf8(val);
                hasOutputDir = true;
            } else if (arg == "--package") {
                std::string val;
                if (!needValue(arg, val)) return 2;
                settings.PackageName = val;
            } else if (arg == "--profile") {
                std::string val;
                if (!needValue(arg, val)) return 2;
                if (!ParseProfileArg(val, settings.Profile, profileName)) {
                    std::cerr << "KiteCooker error: Invalid --profile '" << val << "' (expected Development or Shipping)\n";
                    return 2;
                }
                settings.StripRawCookedTextures = (settings.Profile == Kite::CookProfile::Shipping);
            } else if (arg == "--backends") {
                std::string val;
                if (!needValue(arg, val)) return 2;
                settings.TargetBackends = val;
            } else if (arg == "--no-bake-meshes") {
                settings.BakeMeshesToBinary = false;
            } else if (arg == "--no-shaders") {
                settings.IncludeShaders = false;
            } else if (arg == "--no-prewarm-shaders") {
                settings.PrewarmShaders = false;
            } else if (arg == "--shaders-dir") {
                std::string val;
                if (!needValue(arg, val)) return 2;
                settings.ShaderDirectory = Kite::PathFromUtf8(val);
            } else if (arg == "--derived-cache") {
                std::string val;
                if (!needValue(arg, val)) return 2;
                settings.DerivedCacheDirectory = Kite::PathFromUtf8(val);
            } else if (arg == "--copy-executables") {
                settings.CopyExecutables = true;
            } else if (arg == "--executable-dir") {
                std::string val;
                if (!needValue(arg, val)) return 2;
                settings.ExecutableDirectory = Kite::PathFromUtf8(val);
            } else if (arg == "--require-scripts-dll") {
                settings.RequireScriptsDll = true;
            } else if (arg == "--no-verify-runtime") {
                settings.VerifyStagedRuntimeContent = false;
            } else if (arg == "--no-lint") {
                settings.RunAssetLintPreflight = false;
            } else if (arg == "--help" || arg == "-h") {
                PrintUsage();
                return 0;
            } else {
                std::cerr << "KiteCooker error: Unknown pack option '" << arg << "'\n";
                return 2;
            }
        }

        if (projectPath.empty()) {
            std::cerr << "KiteCooker error: 'pack' requires --project <path.kiteproj>\n";
            return 2;
        }

        std::error_code ec;
        if (!std::filesystem::is_regular_file(projectPath, ec)) {
            std::cerr << "KiteCooker error: Project file does not exist: " << Kite::PathToUtf8(projectPath) << "\n";
            return 2;
        }

        auto project = std::make_shared<Kite::Project>();
        Kite::ProjectSerializer serializer(project);
        if (!serializer.Deserialize(projectPath)) {
            std::cerr << "KiteCooker error: Failed to parse project file: " << Kite::PathToUtf8(projectPath) << "\n";
            return 2;
        }

        const auto canonicalProj = std::filesystem::weakly_canonical(projectPath, ec);
        if (!ec && !canonicalProj.empty()) projectPath = canonicalProj;
        const auto projectRoot = projectPath.parent_path();

        auto assetDir = project->GetConfig().AssetDirectory;
        if (assetDir.empty()) assetDir = "Content";
        if (assetDir.is_relative()) assetDir = projectRoot / assetDir;

        settings.ProjectPath = projectPath;
        settings.AssetDirectory = assetDir;
        settings.OutputDirectory = hasOutputDir
            ? (outputDir.is_relative() ? (std::filesystem::current_path() / outputDir) : outputDir)
            : (projectRoot / "Export");

        g_CookerCancelRequested.store(false);
        settings.CancelFlag = &g_CookerCancelRequested;
        std::signal(SIGINT, SignalCancelHandler);
        std::signal(SIGTERM, SignalCancelHandler);
#ifdef _WIN32
        SetConsoleCtrlHandler(ConsoleCtrlCancelHandler, TRUE);
#endif

        auto worker = std::async(std::launch::async, [settings]() {
            return Kite::ProjectCooker::PackProject(settings);
        });
        const auto res = worker.get();

#ifdef _WIN32
        SetConsoleCtrlHandler(ConsoleCtrlCancelHandler, FALSE);
#endif

        if (res.Cancelled) {
            std::cerr << "KiteCooker pack CANCELLED [" << profileName << "]: " << res.ErrorMessage << "\n";
            return 1;
        }
        if (!res.Success) {
            std::cerr << "KiteCooker pack FAIL [" << profileName << "]: " << res.ErrorMessage << "\n";
            return 1;
        }

        std::cout << "KiteCooker pack PASS [" << profileName << "]: "
                  << Kite::PathToUtf8(res.PackagePath)
                  << " (" << res.TotalAssetsCooked << " assets, "
                  << res.ShadersPrewarmed << " shaders, "
                  << res.PackageSizeBytes << " bytes, receipt="
                  << Kite::PathToUtf8(res.ReceiptPath)
                  << ", sha256=" << res.PackageSHA256 << ")\n";
        return 0;
    }

    int HandleLint(const std::vector<std::string>& args) {
        std::filesystem::path projectPath;
        std::filesystem::path enginePluginRoot;
        std::string requestedProfile;
        std::string format = "text";
        bool warningsAsErrors = false;

        for (size_t i = 0; i < args.size(); ++i) {
            const std::string& arg = args[i];
            const auto needValue = [&](const std::string& flag, std::string& outVal) -> bool {
                if (i + 1 >= args.size()) {
                    std::cerr << "KiteCooker error: Missing value for argument '" << flag << "'\n";
                    return false;
                }
                outVal = args[++i];
                return true;
            };

            if (arg == "--project") {
                std::string val;
                if (!needValue(arg, val)) return 2;
                projectPath = Kite::PathFromUtf8(val);
            } else if (arg == "--profile") {
                std::string val;
                if (!needValue(arg, val)) return 2;
                requestedProfile = val;
            } else if (arg == "--format") {
                std::string val;
                if (!needValue(arg, val)) return 2;
                const std::string lower = ToLowerAscii(val);
                if (lower != "text" && lower != "json") {
                    std::cerr << "KiteCooker error: Invalid --format '" << val << "' (expected text or json)\n";
                    return 2;
                }
                format = lower;
            } else if (arg == "--engine-plugins") {
                std::string val;
                if (!needValue(arg, val)) return 2;
                enginePluginRoot = Kite::PathFromUtf8(val);
            } else if (arg == "--warnings-as-errors") {
                warningsAsErrors = true;
            } else if (arg == "--help" || arg == "-h") {
                PrintUsage();
                return 0;
            } else {
                std::cerr << "KiteCooker error: Unknown lint option '" << arg << "'\n";
                return 2;
            }
        }

        if (projectPath.empty()) {
            std::cerr << "KiteCooker error: 'lint' requires --project <path.kiteproj>\n";
            return 2;
        }

        // Silence stdout logger output so --format json emits pure RFC 8259 JSON cleanly.
        Kite::Log::SetCoreLevel(Kite::LogLevel::Off);
        Kite::Log::SetClientLevel(Kite::LogLevel::Off);

        std::error_code ec;
        if (!std::filesystem::is_regular_file(projectPath, ec)) {
            std::cerr << "KiteCooker error: Project file does not exist: " << Kite::PathToUtf8(projectPath) << "\n";
            return 2;
        }

        auto project = std::make_shared<Kite::Project>();
        Kite::ProjectSerializer serializer(project);
        if (!serializer.Deserialize(projectPath)) {
            std::cerr << "KiteCooker error: Failed to parse project file: " << Kite::PathToUtf8(projectPath) << "\n";
            return 2;
        }

        if (!requestedProfile.empty()) {
            Kite::ProjectCookProfileConfig resolvedProfile{};
            std::string resolvedName;
            if (!Kite::AssetLinter::ResolveProfile(project->GetConfig(), requestedProfile, resolvedProfile, resolvedName)) {
                std::cerr << "KiteCooker error: Unknown --profile '" << requestedProfile
                          << "' (not defined in ProjectConfig CookProfiles)\n";
                return 2;
            }
        }

        Kite::AssetLintOptions lintOptions;
        lintOptions.ProfileName = requestedProfile;
        lintOptions.WarningsAsErrors = warningsAsErrors;
        lintOptions.ValidateTextures = true;
        lintOptions.GraphOptions.EnginePluginRoot = enginePluginRoot;

        const Kite::AssetLintReport report = Kite::AssetLinter::LintProject(projectPath, lintOptions);
        if (format == "json") {
            std::cout << report.FormatJsonV1() << "\n";
        } else {
            if (report.Passed()) {
                std::cout << report.FormatText();
            } else {
                std::cerr << report.FormatText();
            }
        }
        return static_cast<int>(report.ExitCode);
    }

    template <size_t N>
    bool ParseFloatTupleArg(const std::string& raw, float (&outVals)[N], bool allowScalar = false) {
        std::vector<float> vals;
        std::string token;
        std::istringstream iss(raw);
        while (std::getline(iss, token, ',')) {
            if (token.empty()) return false;
            try {
                size_t idx = 0;
                const float v = std::stof(token, &idx);
                if (idx != token.size()) return false;
                vals.push_back(v);
            } catch (...) {
                return false;
            }
        }
        if (allowScalar && vals.size() == 1u) {
            for (size_t k = 0; k < N; ++k) outVals[k] = vals[0];
            return true;
        }
        if (vals.size() == N) {
            for (size_t k = 0; k < N; ++k) outVals[k] = vals[k];
            return true;
        }
        return false;
    }

    bool ParseVec2Arg(const std::string& raw, glm::vec2& outVec) {
        float v[2]{};
        if (!ParseFloatTupleArg(raw, v, true)) return false;
        outVec = glm::vec2(v[0], v[1]);
        return true;
    }

    bool ParseVec3Arg(const std::string& raw, glm::vec3& outVec, bool allowScalar = false) {
        float v[3]{};
        if (!ParseFloatTupleArg(raw, v, allowScalar)) return false;
        outVec = glm::vec3(v[0], v[1], v[2]);
        return true;
    }

    bool ParseVec4Arg(const std::string& raw, glm::vec4& outVec) {
        float v[4]{};
        if (!ParseFloatTupleArg(raw, v, false)) return false;
        outVec = glm::vec4(v[0], v[1], v[2], v[3]);
        return true;
    }

    bool ParseFloatScalar(const std::string& raw, float& outVal) {
        try {
            size_t idx = 0;
            const float v = std::stof(raw, &idx);
            if (idx != raw.size()) return false;
            outVal = v;
            return true;
        } catch (...) {
            return false;
        }
    }

    bool ParseUintScalar(const std::string& raw, uint32_t& outVal) {
        try {
            size_t idx = 0;
            const unsigned long v = std::stoul(raw, &idx);
            if (idx != raw.size()) return false;
            outVal = static_cast<uint32_t>(v);
            return true;
        } catch (...) {
            return false;
        }
    }

    bool TryParsePbrTextureFlag(const std::string& arg,
                                const std::function<bool(const std::string&, std::string&)>& needValue,
                                Kite::PBRTextureSetInput& textures,
                                int& outErrorCode) {
        std::filesystem::path* target = nullptr;
        if (arg == "--albedo") target = &textures.Albedo;
        else if (arg == "--normal") target = &textures.Normal;
        else if (arg == "--roughness") target = &textures.Roughness;
        else if (arg == "--metallic") target = &textures.Metallic;
        else if (arg == "--ao") target = &textures.AO;
        else if (arg == "--emissive") target = &textures.Emissive;
        else if (arg == "--orm") target = &textures.ORM;
        else if (arg == "--height") target = &textures.Height;
        else return false;

        std::string val;
        if (!needValue(arg, val)) {
            outErrorCode = 2;
            return true;
        }
        *target = Kite::PathFromUtf8(val);
        outErrorCode = 0;
        return true;
    }

    template <typename TResult>
    int EmitImportResult(const TResult& res, const std::string& format) {
        if (format == "json") {
            std::cout << res.FormatJsonV1() << "\n";
        } else if (res.Success) {
            std::cout << res.FormatText();
        } else {
            std::cerr << res.FormatText();
        }
        return res.Success ? 0 : 1;
    }

    int HandleImportModel(const std::vector<std::string>& args) {
        Kite::ModelImportRequest req;
        std::string format = "text";

        for (size_t i = 0; i < args.size(); ++i) {
            const std::string& arg = args[i];
            const auto needValue = [&](const std::string& flag, std::string& outVal) -> bool {
                if (i + 1 >= args.size()) {
                    std::cerr << "KiteCooker error: Missing value for argument '" << flag << "'\n";
                    return false;
                }
                outVal = args[++i];
                return true;
            };

            int texErr = 0;
            if (TryParsePbrTextureFlag(arg, needValue, req.ExplicitTextures, texErr)) {
                if (texErr != 0) return texErr;
                continue;
            }

            if (arg == "--project") {
                std::string val;
                if (!needValue(arg, val)) return 2;
                req.ProjectPath = Kite::PathFromUtf8(val);
            } else if (arg == "--source") {
                std::string val;
                if (!needValue(arg, val)) return 2;
                req.SourcePath = Kite::PathFromUtf8(val);
            } else if (arg == "--model") {
                if (!needValue(arg, req.ModelSelector)) return 2;
            } else if (arg == "--name") {
                if (!needValue(arg, req.AssetName)) return 2;
            } else if (arg == "--prefer-res") {
                if (!needValue(arg, req.PreferredResolution)) return 2;
            } else if (arg == "--max-res") {
                std::string val;
                if (!needValue(arg, val)) return 2;
                if (!ParseUintScalar(val, req.MaxTextureResolution)) {
                    std::cerr << "KiteCooker error: Invalid --max-res '" << val << "'\n";
                    return 2;
                }
            } else if (arg == "--mesh") {
                std::string val;
                if (!needValue(arg, val)) return 2;
                req.MeshRelativePath = Kite::PathFromUtf8(val);
            } else if (arg == "--texture-dir") {
                std::string val;
                if (!needValue(arg, val)) return 2;
                req.TextureRelativeDir = Kite::PathFromUtf8(val);
            } else if (arg == "--no-textures") {
                req.ImportTextures = false;
            } else if (arg == "--copy-all-textures") {
                req.CopyAllTextures = true;
            } else if (arg == "--no-split-submeshes") {
                req.SplitSubmeshes = false;
            } else if (arg == "--split-submeshes") {
                req.SplitSubmeshes = true;
            } else if (arg == "--skip-existing") {
                req.SkipExisting = true;
            } else if (arg == "--pivot") {
                std::string val;
                if (!needValue(arg, val)) return 2;
                const std::string lower = ToLowerAscii(val);
                if (lower == "center") req.PivotMode = Kite::MeshPivotMode::Center;
                else if (lower == "bottom") req.PivotMode = Kite::MeshPivotMode::BottomCenter;
                else if (lower == "preserve") req.PivotMode = Kite::MeshPivotMode::Preserve;
                else {
                    std::cerr << "KiteCooker error: Invalid --pivot '" << val << "' (expected center, bottom, or preserve)\n";
                    return 2;
                }
            } else if (arg == "--foliage-normals") {
                std::string val;
                if (!needValue(arg, val)) return 2;
                float blend = 0.0f;
                if (!ParseFloatScalar(val, blend) || blend < 0.0f || blend > 1.0f) {
                    std::cerr << "KiteCooker error: Invalid --foliage-normals '" << val << "' (expected 0..1)\n";
                    return 2;
                }
                req.UpwardNormalBlend = blend;
            } else if (arg == "--create-prefab") {
                req.CreatePrefab = true;
            } else if (arg == "--prefab") {
                req.CreatePrefab = true;
                if (i + 1 < args.size() && args[i + 1].rfind("--", 0) != 0) {
                    req.PrefabRelativePath = Kite::PathFromUtf8(args[++i]);
                }
            } else if (arg == "--scene") {
                std::string val;
                if (!needValue(arg, val)) return 2;
                req.ScenePath = Kite::PathFromUtf8(val);
            } else if (arg == "--create-scene") {
                req.CreateSceneIfMissing = true;
            } else if (arg == "--replace") {
                req.ReplaceExistingEntity = true;
            } else if (arg == "--tag") {
                if (!needValue(arg, req.EntityTag)) return 2;
            } else if (arg == "--pos" || arg == "--position") {
                std::string val;
                if (!needValue(arg, val)) return 2;
                if (!ParseVec3Arg(val, req.Position, false)) {
                    std::cerr << "KiteCooker error: Invalid --pos '" << val << "' (expected x,y,z)\n";
                    return 2;
                }
            } else if (arg == "--rot" || arg == "--rotation") {
                std::string val;
                if (!needValue(arg, val)) return 2;
                if (!ParseVec3Arg(val, req.RotationEulerDeg, false)) {
                    std::cerr << "KiteCooker error: Invalid --rot '" << val << "' (expected rx,ry,rz)\n";
                    return 2;
                }
            } else if (arg == "--scale") {
                std::string val;
                if (!needValue(arg, val)) return 2;
                if (!ParseVec3Arg(val, req.Scale, true)) {
                    std::cerr << "KiteCooker error: Invalid --scale '" << val << "' (expected s or sx,sy,sz)\n";
                    return 2;
                }
            } else if (arg == "--engine-plugins") {
                std::string val;
                if (!needValue(arg, val)) return 2;
                req.EnginePluginRoot = Kite::PathFromUtf8(val);
            } else if (arg == "--no-lint") {
                req.RunLint = false;
            } else if (arg == "--dry-run") {
                req.DryRun = true;
            } else if (arg == "--format") {
                std::string val;
                if (!needValue(arg, val)) return 2;
                const std::string lower = ToLowerAscii(val);
                if (lower != "text" && lower != "json") {
                    std::cerr << "KiteCooker error: Invalid --format '" << val << "' (expected text or json)\n";
                    return 2;
                }
                format = lower;
            } else if (arg == "--help" || arg == "-h") {
                PrintUsage();
                return 0;
            } else {
                std::cerr << "KiteCooker error: Unknown import-model option '" << arg << "'\n";
                return 2;
            }
        }

        if (req.ProjectPath.empty() || req.SourcePath.empty()) {
            std::cerr << "KiteCooker error: 'import-model' requires --project <path.kiteproj> and --source <file_or_dir>\n";
            return 2;
        }
        if (format == "json") {
            Kite::Log::SetCoreLevel(Kite::LogLevel::Off);
            Kite::Log::SetClientLevel(Kite::LogLevel::Off);
        }
        return EmitImportResult(Kite::ModelImporter::Import(req), format);
    }

    int HandleImportMaterial(const std::vector<std::string>& args) {
        Kite::MaterialImportRequest req;
        std::string format = "text";

        for (size_t i = 0; i < args.size(); ++i) {
            const std::string& arg = args[i];
            const auto needValue = [&](const std::string& flag, std::string& outVal) -> bool {
                if (i + 1 >= args.size()) {
                    std::cerr << "KiteCooker error: Missing value for argument '" << flag << "'\n";
                    return false;
                }
                outVal = args[++i];
                return true;
            };

            int texErr = 0;
            if (TryParsePbrTextureFlag(arg, needValue, req.ExplicitTextures, texErr)) {
                if (texErr != 0) return texErr;
                continue;
            }

            if (arg == "--project") {
                std::string val;
                if (!needValue(arg, val)) return 2;
                req.ProjectPath = Kite::PathFromUtf8(val);
            } else if (arg == "--source") {
                std::string val;
                if (!needValue(arg, val)) return 2;
                req.SourcePath = Kite::PathFromUtf8(val);
            } else if (arg == "--name") {
                if (!needValue(arg, req.AssetName)) return 2;
            } else if (arg == "--prefer-res") {
                if (!needValue(arg, req.PreferredResolution)) return 2;
            } else if (arg == "--max-res") {
                std::string val;
                if (!needValue(arg, val)) return 2;
                if (!ParseUintScalar(val, req.MaxTextureResolution)) {
                    std::cerr << "KiteCooker error: Invalid --max-res '" << val << "'\n";
                    return 2;
                }
            } else if (arg == "--material") {
                std::string val;
                if (!needValue(arg, val)) return 2;
                req.MaterialRelativePath = Kite::PathFromUtf8(val);
            } else if (arg == "--texture-dir") {
                std::string val;
                if (!needValue(arg, val)) return 2;
                req.TextureRelativeDir = Kite::PathFromUtf8(val);
            } else if (arg == "--parent") {
                std::string val;
                if (!needValue(arg, val)) return 2;
                req.ParentMaterialPath = Kite::PathFromUtf8(val);
            } else if (arg == "--uv-tiling") {
                std::string val;
                if (!needValue(arg, val)) return 2;
                if (!ParseVec2Arg(val, req.UVTiling)) return 2;
            } else if (arg == "--uv-offset") {
                std::string val;
                if (!needValue(arg, val)) return 2;
                if (!ParseVec2Arg(val, req.UVOffset)) return 2;
            } else if (arg == "--surface") {
                if (!needValue(arg, req.SurfaceType)) return 2;
            } else if (arg == "--cull") {
                if (!needValue(arg, req.CullMode)) return 2;
            } else if (arg == "--alpha-cutoff") {
                std::string val;
                if (!needValue(arg, val)) return 2;
                if (!ParseFloatScalar(val, req.AlphaCutoff)) return 2;
            } else if (arg == "--normal-strength") {
                std::string val;
                if (!needValue(arg, val)) return 2;
                if (!ParseFloatScalar(val, req.NormalStrength)) return 2;
            } else if (arg == "--roughness-val") {
                std::string val;
                if (!needValue(arg, val)) return 2;
                float v = 0.5f;
                if (!ParseFloatScalar(val, v)) return 2;
                req.RoughnessOverride = v;
            } else if (arg == "--metallic-val") {
                std::string val;
                if (!needValue(arg, val)) return 2;
                float v = 0.0f;
                if (!ParseFloatScalar(val, v)) return 2;
                req.MetallicOverride = v;
            } else if (arg == "--albedo-color") {
                std::string val;
                if (!needValue(arg, val)) return 2;
                if (!ParseVec4Arg(val, req.AlbedoColor)) return 2;
            } else if (arg == "--relief-mode") {
                std::string val;
                if (!needValue(arg, val)) return 2;
                req.ReliefModeOverride = val;
            } else if (arg == "--height-scale") {
                std::string val;
                if (!needValue(arg, val)) return 2;
                float v = 0.03f;
                if (!ParseFloatScalar(val, v)) return 2;
                req.HeightScaleOverride = v;
            } else if (arg == "--disp-mag") {
                std::string val;
                if (!needValue(arg, val)) return 2;
                float v = 0.0f;
                if (!ParseFloatScalar(val, v)) return 2;
                req.DisplacementMagnitudeOverride = v;
            } else if (arg == "--disp-center") {
                std::string val;
                if (!needValue(arg, val)) return 2;
                float v = 0.5f;
                if (!ParseFloatScalar(val, v)) return 2;
                req.DisplacementCenterOverride = v;
            } else if (arg == "--height-from-normal") {
                req.HeightFromNormal = true;
            } else if (arg == "--auto-relief") {
                req.AutoRelief = true;
            } else if (arg == "--pack-orm-height-alpha") {
                req.PackORMHeightInAlpha = true;
            } else if (arg == "--flip-normal-y") {
                req.FlipNormalYOverride = true;
            } else if (arg == "--normal-convention") {
                std::string val;
                if (!needValue(arg, val)) return 2;
                const std::string lower = ToLowerAscii(val);
                if (lower == "auto") req.FlipNormalYOverride.reset();
                else if (lower == "gl" || lower == "opengl") req.FlipNormalYOverride = false;
                else if (lower == "dx" || lower == "directx") req.FlipNormalYOverride = true;
                else return 2;
            } else if (arg == "--descriptors") {
                req.CreateTextureDescriptors = true;
            } else if (arg == "--copy-all-textures") {
                req.CopyAllTextures = true;
            } else if (arg == "--skip-existing") {
                req.SkipExisting = true;
            } else if (arg == "--scene") {
                std::string val;
                if (!needValue(arg, val)) return 2;
                req.ScenePath = Kite::PathFromUtf8(val);
            } else if (arg == "--entity") {
                if (!needValue(arg, req.TargetEntityTag)) return 2;
            } else if (arg == "--engine-plugins") {
                std::string val;
                if (!needValue(arg, val)) return 2;
                req.EnginePluginRoot = Kite::PathFromUtf8(val);
            } else if (arg == "--no-lint") {
                req.RunLint = false;
            } else if (arg == "--dry-run") {
                req.DryRun = true;
            } else if (arg == "--format") {
                std::string val;
                if (!needValue(arg, val)) return 2;
                const std::string lower = ToLowerAscii(val);
                if (lower != "text" && lower != "json") return 2;
                format = lower;
            } else if (arg == "--help" || arg == "-h") {
                PrintUsage();
                return 0;
            } else {
                std::cerr << "KiteCooker error: Unknown import-material option '" << arg << "'\n";
                return 2;
            }
        }

        if (req.ProjectPath.empty()) {
            std::cerr << "KiteCooker error: 'import-material' requires --project <path.kiteproj>\n";
            return 2;
        }
        if (format == "json") {
            Kite::Log::SetCoreLevel(Kite::LogLevel::Off);
            Kite::Log::SetClientLevel(Kite::LogLevel::Off);
        }
        return EmitImportResult(Kite::MaterialImporter::Import(req), format);
    }

    int HandleImportAnimation(const std::vector<std::string>& args) {
        Kite::AnimationImportRequest req;
        std::string format = "text";

        for (size_t i = 0; i < args.size(); ++i) {
            const std::string& arg = args[i];
            const auto needValue = [&](const std::string& flag, std::string& outVal) -> bool {
                if (i + 1 >= args.size()) {
                    std::cerr << "KiteCooker error: Missing value for argument '" << flag << "'\n";
                    return false;
                }
                outVal = args[++i];
                return true;
            };

            if (arg == "--project") {
                std::string val;
                if (!needValue(arg, val)) return 2;
                req.ProjectPath = Kite::PathFromUtf8(val);
            } else if (arg == "--source") {
                std::string val;
                if (!needValue(arg, val)) return 2;
                req.SourcePath = Kite::PathFromUtf8(val);
            } else if (arg == "--selector" || arg == "--model") {
                if (!needValue(arg, req.Selector)) return 2;
            } else if (arg == "--name") {
                if (!needValue(arg, req.AssetName)) return 2;
            } else if (arg == "--mode") {
                std::string val;
                if (!needValue(arg, val)) return 2;
                const std::string lower = ToLowerAscii(val);
                if (lower == "auto") req.Mode = Kite::AnimationImportMode::Auto;
                else if (lower == "character") req.Mode = Kite::AnimationImportMode::Character;
                else if (lower == "motion") req.Mode = Kite::AnimationImportMode::Motion;
                else {
                    std::cerr << "KiteCooker error: Invalid --mode '" << val << "' (expected auto|character|motion)\n";
                    return 2;
                }
            } else if (arg == "--output-dir") {
                std::string val;
                if (!needValue(arg, val)) return 2;
                req.OutputRelativeDir = Kite::PathFromUtf8(val);
            } else if (arg == "--skeleton") {
                std::string val;
                if (!needValue(arg, val)) return 2;
                req.TargetSkeletonPath = Kite::PathFromUtf8(val);
            } else if (arg == "--no-clips") {
                req.ImportClips = false;
            } else if (arg == "--starter-controller") {
                req.CreateStarterController = true;
            } else if (arg == "--no-lods") {
                req.GenerateLODs = false;
            } else if (arg == "--engine-plugins") {
                std::string val;
                if (!needValue(arg, val)) return 2;
                req.EnginePluginRoot = Kite::PathFromUtf8(val);
            } else if (arg == "--no-lint") {
                req.RunLint = false;
            } else if (arg == "--dry-run") {
                req.DryRun = true;
            } else if (arg == "--format") {
                std::string val;
                if (!needValue(arg, val)) return 2;
                const std::string lower = ToLowerAscii(val);
                if (lower != "text" && lower != "json") return 2;
                format = lower;
            } else if (arg == "--help" || arg == "-h") {
                PrintUsage();
                return 0;
            } else {
                std::cerr << "KiteCooker error: Unknown import-animation option '" << arg << "'\n";
                return 2;
            }
        }

        if (req.ProjectPath.empty() || req.SourcePath.empty()) {
            std::cerr << "KiteCooker error: 'import-animation' requires --project <path.kiteproj> and --source <file_or_dir>\n";
            return 2;
        }
        if (format == "json") {
            Kite::Log::SetCoreLevel(Kite::LogLevel::Off);
            Kite::Log::SetClientLevel(Kite::LogLevel::Off);
        }
        return EmitImportResult(Kite::AnimationImporter::Import(req), format);
    }

    int HandleImportMedia(const std::vector<std::string>& args) {
        Kite::MediaImportRequest req;
        std::string format = "text";

        for (size_t i = 0; i < args.size(); ++i) {
            const std::string& arg = args[i];
            const auto needValue = [&](const std::string& flag, std::string& outVal) -> bool {
                if (i + 1 >= args.size()) {
                    std::cerr << "KiteCooker error: Missing value for argument '" << flag << "'\n";
                    return false;
                }
                outVal = args[++i];
                return true;
            };

            if (arg == "--project") {
                std::string val;
                if (!needValue(arg, val)) return 2;
                req.ProjectPath = Kite::PathFromUtf8(val);
            } else if (arg == "--source") {
                std::string val;
                if (!needValue(arg, val)) return 2;
                req.SourcePath = Kite::PathFromUtf8(val);
            } else if (arg == "--kind") {
                std::string val;
                if (!needValue(arg, val)) return 2;
                const std::string lower = ToLowerAscii(val);
                if (lower == "auto") req.Kind = Kite::MediaAssetKind::Auto;
                else if (lower == "audio") req.Kind = Kite::MediaAssetKind::Audio;
                else if (lower == "texture") req.Kind = Kite::MediaAssetKind::Texture;
                else if (lower == "hdri") req.Kind = Kite::MediaAssetKind::HDRI;
                else if (lower == "ies") req.Kind = Kite::MediaAssetKind::IES;
                else if (lower == "lut") req.Kind = Kite::MediaAssetKind::ColorLUT;
                else if (lower == "vectorfield") req.Kind = Kite::MediaAssetKind::VectorField;
                else if (lower == "physics-material") req.Kind = Kite::MediaAssetKind::PhysicsMaterial;
                else {
                    std::cerr << "KiteCooker error: Invalid --kind '" << val << "'\n";
                    return 2;
                }
            } else if (arg == "--name") {
                if (!needValue(arg, req.AssetName)) return 2;
            } else if (arg == "--output") {
                std::string val;
                if (!needValue(arg, val)) return 2;
                req.OutputRelativePath = Kite::PathFromUtf8(val);
            } else if (arg == "--descriptor") {
                req.CreateTextureDescriptor = true;
            } else if (arg == "--tex-type") {
                if (!needValue(arg, req.TextureType)) return 2;
            } else if (arg == "--max-res") {
                std::string val;
                if (!needValue(arg, val)) return 2;
                if (!ParseUintScalar(val, req.MaxTextureResolution)) return 2;
            } else if (arg == "--friction") {
                std::string val;
                if (!needValue(arg, val)) return 2;
                if (!ParseFloatScalar(val, req.Friction)) return 2;
            } else if (arg == "--restitution") {
                std::string val;
                if (!needValue(arg, val)) return 2;
                if (!ParseFloatScalar(val, req.Restitution)) return 2;
            } else if (arg == "--density") {
                std::string val;
                if (!needValue(arg, val)) return 2;
                if (!ParseFloatScalar(val, req.Density)) return 2;
            } else if (arg == "--surface-tag") {
                if (!needValue(arg, req.SurfaceTag)) return 2;
            } else if (arg == "--skip-existing") {
                req.SkipExisting = true;
            } else if (arg == "--engine-plugins") {
                std::string val;
                if (!needValue(arg, val)) return 2;
                req.EnginePluginRoot = Kite::PathFromUtf8(val);
            } else if (arg == "--no-lint") {
                req.RunLint = false;
            } else if (arg == "--dry-run") {
                req.DryRun = true;
            } else if (arg == "--format") {
                std::string val;
                if (!needValue(arg, val)) return 2;
                const std::string lower = ToLowerAscii(val);
                if (lower != "text" && lower != "json") return 2;
                format = lower;
            } else if (arg == "--help" || arg == "-h") {
                PrintUsage();
                return 0;
            } else {
                std::cerr << "KiteCooker error: Unknown import-media option '" << arg << "'\n";
                return 2;
            }
        }

        if (req.ProjectPath.empty()) {
            std::cerr << "KiteCooker error: 'import-media' requires --project <path.kiteproj>\n";
            return 2;
        }
        if (format == "json") {
            Kite::Log::SetCoreLevel(Kite::LogLevel::Off);
            Kite::Log::SetClientLevel(Kite::LogLevel::Off);
        }
        return EmitImportResult(Kite::MediaImporter::Import(req), format);
    }

    int HandleImportTerrain(const std::vector<std::string>& args) {
        Kite::TerrainImportRequest req;
        std::string format = "text";

        for (size_t i = 0; i < args.size(); ++i) {
            const std::string& arg = args[i];
            const auto needValue = [&](const std::string& flag, std::string& outVal) -> bool {
                if (i + 1 >= args.size()) {
                    std::cerr << "KiteCooker error: Missing value for argument '" << flag << "'\n";
                    return false;
                }
                outVal = args[++i];
                return true;
            };

            if (arg == "--project") {
                std::string val;
                if (!needValue(arg, val)) return 2;
                req.ProjectPath = Kite::PathFromUtf8(val);
            } else if (arg == "--source") {
                std::string val;
                if (!needValue(arg, val)) return 2;
                req.SourcePath = Kite::PathFromUtf8(val);
            } else if (arg == "--raw-width") {
                std::string val;
                if (!needValue(arg, val) || !ParseUintScalar(val, req.RawWidth)) return 2;
            } else if (arg == "--raw-depth") {
                std::string val;
                if (!needValue(arg, val) || !ParseUintScalar(val, req.RawDepth)) return 2;
            } else if (arg == "--raw-big-endian") {
                req.RawBigEndian = true;
            } else if (arg == "--name") {
                if (!needValue(arg, req.AssetName)) return 2;
            } else if (arg == "--output") {
                std::string val;
                if (!needValue(arg, val)) return 2;
                req.OutputRelativePath = Kite::PathFromUtf8(val);
            } else if (arg == "--chunk-size") {
                std::string val;
                if (!needValue(arg, val) || !ParseUintScalar(val, req.ChunkSize)) return 2;
            } else if (arg == "--splat-res") {
                std::string val;
                if (!needValue(arg, val) || !ParseUintScalar(val, req.SplatResolution)) return 2;
            } else if (arg == "--spacing") {
                std::string val;
                if (!needValue(arg, val) || !ParseFloatScalar(val, req.Spacing)) return 2;
            } else if (arg == "--elevation") {
                std::string val;
                if (!needValue(arg, val) || !ParseFloatScalar(val, req.Elevation)) return 2;
            } else if (arg == "--min-height") {
                std::string val;
                if (!needValue(arg, val) || !ParseFloatScalar(val, req.MinHeight)) return 2;
            } else if (arg == "--max-height") {
                std::string val;
                if (!needValue(arg, val) || !ParseFloatScalar(val, req.MaxHeight)) return 2;
            } else if (arg == "--clipmap") {
                req.EnableClipmap = true;
            } else if (arg == "--streaming") {
                req.EnableStreaming = true;
            } else if (arg == "--auto-splat") {
                req.AutoSplat = true;
            } else if (arg == "--biome") {
                if (!needValue(arg, req.BiomePreset)) return 2;
                req.AutoSplat = true;
            } else if (arg == "--layer-mat" || arg == "--layer-tex" || arg == "--layer-tiling" || arg == "--layer-color") {
                std::string val;
                if (!needValue(arg, val)) return 2;
                const size_t colon = val.find(':');
                if (colon == std::string::npos || colon == 0u) {
                    std::cerr << "KiteCooker error: " << arg << " expects <0..7>:<value>\n";
                    return 2;
                }
                uint32_t layerIdx = 0u;
                if (!ParseUintScalar(val.substr(0u, colon), layerIdx) || layerIdx >= 8u) {
                    std::cerr << "KiteCooker error: Invalid layer index in '" << val << "' (must be 0..7)\n";
                    return 2;
                }
                const std::string rhs = val.substr(colon + 1u);
                Kite::TerrainLayerOverrideSpec ov{};
                ov.LayerIndex = layerIdx;
                if (arg == "--layer-mat") {
                    ov.MaterialPath = rhs;
                } else if (arg == "--layer-tex") {
                    std::stringstream tss(rhs);
                    std::getline(tss, ov.AlbedoPath, ',');
                    std::getline(tss, ov.NormalPath, ',');
                    std::getline(tss, ov.ORMPath, ',');
                } else if (arg == "--layer-tiling") {
                    if (!ParseFloatScalar(rhs, ov.TilingScale)) return 2;
                    ov.HasTiling = true;
                } else {
                    glm::vec3 col{};
                    if (!ParseVec3Arg(rhs, col)) return 2;
                    ov.GroundAlbedoRGB = { col.x, col.y, col.z };
                    ov.HasColor = true;
                }
                req.LayerOverrides.push_back(std::move(ov));
            } else if (arg == "--splat-bank0") {
                std::string val;
                if (!needValue(arg, val)) return 2;
                req.SplatBank0Path = Kite::PathFromUtf8(val);
            } else if (arg == "--splat-bank1") {
                std::string val;
                if (!needValue(arg, val)) return 2;
                req.SplatBank1Path = Kite::PathFromUtf8(val);
            } else if (arg == "--splat-width") {
                std::string val;
                if (!needValue(arg, val) || !ParseUintScalar(val, req.SplatWidth)) return 2;
            } else if (arg == "--splat-height") {
                std::string val;
                if (!needValue(arg, val) || !ParseUintScalar(val, req.SplatHeight)) return 2;
            } else if (arg == "--scene") {
                std::string val;
                if (!needValue(arg, val)) return 2;
                req.ScenePath = Kite::PathFromUtf8(val);
            } else if (arg == "--create-scene") {
                req.CreateSceneIfMissing = true;
            } else if (arg == "--replace") {
                req.ReplaceExistingEntity = true;
            } else if (arg == "--add-sky") {
                req.AddSkyRig = true;
            } else if (arg == "--add-ocean") {
                req.AddOcean = true;
            } else if (arg == "--sea-level") {
                std::string val;
                float sl = 1.25f;
                if (!needValue(arg, val) || !ParseFloatScalar(val, sl)) return 2;
                req.OceanSeaLevelY = static_cast<double>(sl);
            } else if (arg == "--tag") {
                if (!needValue(arg, req.EntityTag)) return 2;
            } else if (arg == "--pos") {
                std::string val;
                if (!needValue(arg, val) || !ParseVec3Arg(val, req.Position)) return 2;
            } else if (arg == "--skip-existing") {
                req.SkipExisting = true;
            } else if (arg == "--engine-plugins") {
                std::string val;
                if (!needValue(arg, val)) return 2;
                req.EnginePluginRoot = Kite::PathFromUtf8(val);
            } else if (arg == "--no-lint") {
                req.RunLint = false;
            } else if (arg == "--dry-run") {
                req.DryRun = true;
            } else if (arg == "--format") {
                std::string val;
                if (!needValue(arg, val)) return 2;
                const std::string lower = ToLowerAscii(val);
                if (lower != "text" && lower != "json") return 2;
                format = lower;
            } else if (arg == "--help" || arg == "-h") {
                PrintUsage();
                return 0;
            } else {
                std::cerr << "KiteCooker error: Unknown import-terrain option '" << arg << "'\n";
                return 2;
            }
        }

        if (req.ProjectPath.empty() || req.SourcePath.empty()) {
            std::cerr << "KiteCooker error: 'import-terrain' requires --project <path.kiteproj> and --source <heightmap>\n";
            return 2;
        }
        if (format == "json") {
            Kite::Log::SetCoreLevel(Kite::LogLevel::Off);
            Kite::Log::SetClientLevel(Kite::LogLevel::Off);
        }
        return EmitImportResult(Kite::TerrainImporter::Import(req), format);
    }

    bool ParseFoliageSpeciesSpec(const std::string& raw, Kite::FoliageSpeciesAsset& outSp, std::string& outErr) {
        outSp = Kite::FoliageSpeciesAsset{};
        outSp.SpeciesId.clear();
        outSp.Name.clear();
        outSp.LODCount = 1u;

        auto splitChar = [](const std::string& s, char delim) {
            std::vector<std::string> parts;
            size_t start = 0;
            while (start <= s.size()) {
                size_t next = s.find(delim, start);
                if (next == std::string::npos) {
                    parts.push_back(s.substr(start));
                    break;
                }
                parts.push_back(s.substr(start, next - start));
                start = next + 1;
            }
            return parts;
        };
        auto parseBool = [](const std::string& v) {
            const std::string low = ToLowerAscii(v);
            return low == "1" || low == "true" || low == "yes" || low == "on";
        };

        for (const std::string& item : splitChar(raw, ';')) {
            if (item.empty()) continue;
            const size_t eq = item.find('=');
            if (eq == std::string::npos) {
                outErr = "Invalid --species key=value entry: '" + item + "'";
                return false;
            }
            const std::string key = ToLowerAscii(item.substr(0, eq));
            const std::string val = item.substr(eq + 1);
            float fVal = 0.0f;
            if (key == "id") {
                outSp.SpeciesId = val;
                outSp.Name = val;
            } else if (key == "mesh") {
                outSp.MeshPaths[0] = val;
            } else if (key == "mat") {
                outSp.MaterialPath = val;
            } else if (key == "density") {
                if (!ParseFloatScalar(val, fVal)) { outErr = "Invalid density '" + val + "'"; return false; }
                outSp.DensityPerSqM = fVal;
            } else if (key == "spacing") {
                if (!ParseFloatScalar(val, fVal)) { outErr = "Invalid spacing '" + val + "'"; return false; }
                outSp.MinSpacingMeters = fVal;
            } else if (key == "minscale") {
                if (!ParseFloatScalar(val, fVal)) { outErr = "Invalid minScale '" + val + "'"; return false; }
                outSp.MinScale = fVal;
            } else if (key == "maxscale") {
                if (!ParseFloatScalar(val, fVal)) { outErr = "Invalid maxScale '" + val + "'"; return false; }
                outSp.MaxScale = fVal;
            } else if (key == "cull") {
                if (!ParseFloatScalar(val, fVal)) { outErr = "Invalid cull '" + val + "'"; return false; }
                outSp.CullDistance = fVal;
            } else if (key == "fadestart") {
                if (!ParseFloatScalar(val, fVal)) { outErr = "Invalid fadeStart '" + val + "'"; return false; }
                outSp.ScaleToZeroStart = fVal;
            } else if (key == "dither") {
                if (!ParseFloatScalar(val, fVal)) { outErr = "Invalid dither '" + val + "'"; return false; }
                outSp.DitherTransitionWidth = fVal;
            } else if (key == "ring") {
                if (!ParseFloatScalar(val, fVal)) { outErr = "Invalid ring '" + val + "'"; return false; }
                outSp.ProceduralRingRadius = fVal;
            } else if (key == "align") {
                if (!ParseFloatScalar(val, fVal)) { outErr = "Invalid align '" + val + "'"; return false; }
                outSp.AlignToNormalBlend = fVal;
            } else if (key == "clumpscale") {
                if (!ParseFloatScalar(val, fVal)) { outErr = "Invalid clumpScale '" + val + "'"; return false; }
                outSp.NoiseClumpingScale = fVal;
            } else if (key == "clumpstrength") {
                if (!ParseFloatScalar(val, fVal)) { outErr = "Invalid clumpStrength '" + val + "'"; return false; }
                outSp.NoiseClumpingStrength = fVal;
            } else if (key == "procedural") {
                outSp.IsProceduralOnly = parseBool(val);
            } else if (key == "nanite") {
                outSp.EnableNanite = parseBool(val);
            } else if (key == "preservearea") {
                outSp.NanitePreserveArea = parseBool(val);
            } else if (key == "preservescale") {
                if (!ParseFloatScalar(val, fVal)) { outErr = "Invalid preserveScale '" + val + "'"; return false; }
                outSp.NanitePreserveAreaScale = fVal;
            } else if (key == "shadow") {
                const std::string low = ToLowerAscii(val);
                if (low == "nearonly" || low == "near") outSp.ShadowPolicy = Kite::FoliageSpeciesShadowPolicy::NearOnly;
                else if (low == "none" || low == "off") outSp.ShadowPolicy = Kite::FoliageSpeciesShadowPolicy::None;
                else outSp.ShadowPolicy = Kite::FoliageSpeciesShadowPolicy::Full;
            } else if (key == "splats") {
                const auto elems = splitChar(val, ',');
                outSp.SplatLayerWeights.fill(0.0f);
                for (size_t idx = 0; idx < elems.size() && idx < 8u; ++idx) {
                    if (!ParseFloatScalar(elems[idx], outSp.SplatLayerWeights[idx])) {
                        outErr = "Invalid splats element '" + elems[idx] + "'";
                        return false;
                    }
                }
            } else if (key == "slope") {
                const auto elems = splitChar(val, ',');
                if (elems.size() != 2u || !ParseFloatScalar(elems[0], outSp.MinSlopeDeg) ||
                    !ParseFloatScalar(elems[1], outSp.MaxSlopeDeg)) {
                    outErr = "Invalid slope pair '" + val + "' (expected min,max)";
                    return false;
                }
            } else if (key == "height") {
                const auto elems = splitChar(val, ',');
                if (elems.size() != 2u || !ParseFloatScalar(elems[0], outSp.MinHeight) ||
                    !ParseFloatScalar(elems[1], outSp.MaxHeight)) {
                    outErr = "Invalid height pair '" + val + "' (expected min,max)";
                    return false;
                }
            } else {
                outErr = "Unknown --species attribute '" + key + "'";
                return false;
            }
        }
        return true;
    }

    int HandleImportFoliage(const std::vector<std::string>& args) {
        Kite::FoliageImportRequest req;
        std::string format = "text";

        for (size_t i = 0; i < args.size(); ++i) {
            const std::string& arg = args[i];
            const auto needValue = [&](const std::string& flag, std::string& outVal) -> bool {
                if (i + 1 >= args.size()) {
                    std::cerr << "KiteCooker error: Missing value for argument '" << flag << "'\n";
                    return false;
                }
                outVal = args[++i];
                return true;
            };

            if (arg == "--project") {
                std::string val;
                if (!needValue(arg, val)) return 2;
                req.ProjectPath = Kite::PathFromUtf8(val);
            } else if (arg == "--name") {
                if (!needValue(arg, req.Name)) return 2;
            } else if (arg == "--output") {
                std::string val;
                if (!needValue(arg, val)) return 2;
                req.OutputRelativePath = Kite::PathFromUtf8(val);
            } else if (arg == "--scene") {
                std::string val;
                if (!needValue(arg, val)) return 2;
                req.ScenePath = Kite::PathFromUtf8(val);
            } else if (arg == "--create-scene") {
                req.CreateSceneIfMissing = true;
            } else if (arg == "--replace") {
                req.ReplaceExistingEntity = true;
            } else if (arg == "--tag") {
                if (!needValue(arg, req.EntityTag)) return 2;
            } else if (arg == "--add-wind") {
                req.AddWind = true;
            } else if (arg == "--streaming") {
                req.EnableStreaming = true;
            } else if (arg == "--cell-size") {
                std::string val;
                if (!needValue(arg, val) || !ParseFloatScalar(val, req.CellSizeMeters)) return 2;
            } else if (arg == "--species") {
                std::string val, err;
                if (!needValue(arg, val)) return 2;
                Kite::FoliageSpeciesAsset sp{};
                if (!ParseFoliageSpeciesSpec(val, sp, err)) {
                    std::cerr << "KiteCooker error: " << err << "\n";
                    return 2;
                }
                req.Species.push_back(std::move(sp));
            } else if (arg == "--engine-plugins") {
                std::string val;
                if (!needValue(arg, val)) return 2;
                req.EnginePluginRoot = Kite::PathFromUtf8(val);
            } else if (arg == "--no-lint") {
                req.RunLint = false;
            } else if (arg == "--dry-run") {
                req.DryRun = true;
            } else if (arg == "--format") {
                std::string val;
                if (!needValue(arg, val)) return 2;
                const std::string lower = ToLowerAscii(val);
                if (lower != "text" && lower != "json") return 2;
                format = lower;
            } else if (arg == "--help" || arg == "-h") {
                PrintUsage();
                return 0;
            } else {
                std::cerr << "KiteCooker error: Unknown import-foliage option '" << arg << "'\n";
                return 2;
            }
        }

        if (req.ProjectPath.empty() || req.Species.empty()) {
            std::cerr << "KiteCooker error: 'import-foliage' requires --project <path.kiteproj> and at least one --species\n";
            return 2;
        }
        if (format == "json") {
            Kite::Log::SetCoreLevel(Kite::LogLevel::Off);
            Kite::Log::SetClientLevel(Kite::LogLevel::Off);
        }
        return EmitImportResult(Kite::FoliageImporter::Import(req), format);
    }

} // namespace

int main(int argc, char** argv) {
    try {
        Kite::Log::Init();

        if (argc <= 1) {
            PrintUsage();
            return 2;
        }

        const std::string cmd = argv[1];
        if (cmd == "--help" || cmd == "-h" || cmd == "help") {
            PrintUsage();
            return 0;
        }
        if (cmd == "--version") {
            std::cout << "KiteCooker 0.2.0 (Modular Asset Importers)\n";
            return 0;
        }

        std::vector<std::string> subArgs;
        for (int i = 2; i < argc; ++i) {
            subArgs.emplace_back(argv[i]);
        }

        if (cmd == "pack") {
            return HandlePack(subArgs);
        }
        if (cmd == "lint") {
            return HandleLint(subArgs);
        }
        if (cmd == "import" || cmd == "import-model") {
            return HandleImportModel(subArgs);
        }
        if (cmd == "import-material") {
            return HandleImportMaterial(subArgs);
        }
        if (cmd == "import-animation") {
            return HandleImportAnimation(subArgs);
        }
        if (cmd == "import-media") {
            return HandleImportMedia(subArgs);
        }
        if (cmd == "import-terrain") {
            return HandleImportTerrain(subArgs);
        }
        if (cmd == "import-foliage") {
            return HandleImportFoliage(subArgs);
        }
        if (cmd == "anim-inspect") {
            return KiteCookerCli::HandleAnimInspect(subArgs);
        }
        if (cmd == "anim-unpack") {
            return KiteCookerCli::HandleAnimUnpack(subArgs);
        }
        if (cmd == "anim-pack") {
            return KiteCookerCli::HandleAnimPack(subArgs);
        }
        if (cmd == "anim-bake-footlock") {
            return KiteCookerCli::HandleAnimBakeFootLock(subArgs);
        }
        if (cmd == "mesh-inspect") {
            return KiteCookerCli::HandleMeshInspect(subArgs);
        }
        if (cmd == "mesh-unpack") {
            return KiteCookerCli::HandleMeshUnpack(subArgs);
        }
        if (cmd == "mesh-pack") {
            return KiteCookerCli::HandleMeshPack(subArgs);
        }
        if (cmd == "skel-inspect") {
            return KiteCookerCli::HandleSkelInspect(subArgs);
        }
        if (cmd == "skel-cook-clusters") {
            return KiteCookerCli::HandleSkelCookClusters(subArgs);
        }
        if (cmd == "mm-inspect") {
            return KiteCookerCli::HandleMotionMatchInspect(subArgs);
        }
        if (cmd == "chooser-inspect") {
            return KiteCookerCli::HandleChooserInspect(subArgs);
        }
        if (cmd == "spline-inspect") {
            return KiteCookerCli::HandleSplineInspect(subArgs);
        }
        if (cmd == "vfx-inspect") {
            return KiteCookerCli::HandleVFXInspect(subArgs);
        }
        if (cmd == "import-volume") {
            return KiteCookerCli::HandleImportVolume(subArgs);
        }
        if (cmd == "fracture") {
            return KiteCookerCli::HandleFracture(subArgs);
        }
        if (cmd == "fracture-inspect") {
            return KiteCookerCli::HandleFractureInspect(subArgs);
        }
        if (cmd == "ai-inspect") {
            return KiteCookerCli::HandleAIInspect(subArgs);
        }
        if (cmd == "weather-inspect") {
            return KiteCookerCli::HandleWeatherInspect(subArgs);
        }
        if (cmd == "vehicle-inspect") {
            return KiteCookerCli::HandleVehicleInspect(subArgs);
        }
        if (cmd == "plugin-inspect") {
            return KiteCookerCli::HandlePluginInspect(subArgs);
        }

        std::cerr << "KiteCooker error: Unknown command '" << cmd << "'\n";
        PrintUsage();
        return 2;
    } catch (const std::exception& ex) {
        std::cerr << "KiteCooker internal error: " << ex.what() << "\n";
        return 3;
    }
}
