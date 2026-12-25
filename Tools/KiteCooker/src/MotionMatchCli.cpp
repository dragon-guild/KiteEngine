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

#include "MotionMatchCli.hpp"

#include <Kite/AnimationAssetCodec.hpp>
#include <Kite/AssetDSL.hpp>
#include <Kite/ChooserTable.hpp>
#include <Kite/FileSystem.hpp>
#include <Kite/MirrorDataTable.hpp>
#include <Kite/PoseSearchDatabase.hpp>
#include <Kite/PoseSearchInteraction.hpp>
#include <Kite/PoseSearchNormalizationSet.hpp>
#include <Kite/PoseSearchSchema.hpp>
#include <Kite/Project.hpp>
#include <Kite/ProjectSerializer.hpp>

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <iostream>
#include <sstream>

namespace KiteCookerCli {
namespace {

    std::string EscapeJson(std::string_view sv) {
        std::string out;
        out.reserve(sv.size() + 4);
        for (char c : sv) {
            if (c == '\\') out += "\\\\";
            else if (c == '"') out += "\\\"";
            else if (c == '\n') out += "\\n";
            else if (c == '\r') out += "\\r";
            else if (c == '\t') out += "\\t";
            else out.push_back(c);
        }
        return out;
    }

    bool ConsumeOpt(const std::vector<std::string>& args, size_t& i, const char* flag, std::string& out) {
        if (i + 1 >= args.size()) {
            std::cerr << "KiteCooker error: Missing value for '" << flag << "'\n";
            return false;
        }
        out = args[++i];
        return true;
    }

    void ApplyOptionalProject(const std::string& projectPath) {
        if (projectPath.empty()) return;
        auto proj = Kite::Project::New();
        Kite::ProjectSerializer ser(proj);
        if (ser.Deserialize(projectPath)) {
            Kite::FileSystem::SetAssetDirectory(std::filesystem::path(projectPath).parent_path() / proj->GetConfig().AssetDirectory);
        }
    }

    void ParseEvalAssignments(const std::string& evalStr, Kite::ChooserEvalContext& ctx) {
        size_t pos = 0;
        while (pos < evalStr.size()) {
            const size_t comma = evalStr.find(',', pos);
            const std::string tok = (comma == std::string::npos) ? evalStr.substr(pos) : evalStr.substr(pos, comma - pos);
            if (!tok.empty()) {
                if (tok.rfind("tag:", 0) == 0) {
                    ctx.AddGameplayTag(tok.substr(4));
                } else {
                    const size_t eq = tok.find('=');
                    if (eq != std::string::npos) {
                        const std::string key = tok.substr(0, eq);
                        const std::string val = tok.substr(eq + 1);
                        if (key.rfind("obj:", 0) == 0) {
                            ctx.SetObjectValid(key.substr(4), val == "true" || val == "1" || val == "valid");
                        } else if (val == "true" || val == "false") {
                            ctx.SetBool(key, val == "true");
                        } else {
                            char* endPtr = nullptr;
                            const long iv = std::strtol(val.c_str(), &endPtr, 10);
                            if (endPtr && *endPtr == '\0') {
                                ctx.SetInt(key, static_cast<int32_t>(iv));
                                ctx.SetFloat(key, static_cast<float>(iv));
                            } else {
                                const float fv = std::strtof(val.c_str(), &endPtr);
                                if (endPtr && *endPtr == '\0') {
                                    ctx.SetFloat(key, fv);
                                }
                            }
                        }
                    }
                }
            }
            if (comma == std::string::npos) break;
            pos = comma + 1;
        }
    }

} // namespace

    int HandleMotionMatchInspect(const std::vector<std::string>& args) {
        std::string assetPath;
        std::string projectPath;
        std::string format = "text";

        for (size_t i = 0; i < args.size(); ++i) {
            const auto& arg = args[i];
            if (arg == "--project") {
                if (!ConsumeOpt(args, i, "--project", projectPath)) return 2;
            } else if (arg == "--format") {
                if (!ConsumeOpt(args, i, "--format", format)) return 2;
                if (format != "text" && format != "json") {
                    std::cerr << "KiteCooker mm-inspect error: Invalid --format (expected text|json)\n";
                    return 2;
                }
            } else if (!arg.empty() && arg[0] != '-' && assetPath.empty()) {
                assetPath = arg;
            } else {
                std::cerr << "KiteCooker mm-inspect error: Unknown option '" << arg << "'\n";
                return 2;
            }
        }
        if (assetPath.empty()) {
            std::cerr << "Usage: KiteCooker mm-inspect <asset.kiteasset> [--project <p.kiteproj>] [--format text|json]\n";
            return 2;
        }
        ApplyOptionalProject(projectPath);

        if (!Kite::FileSystem::Exists(assetPath)) {
            std::cerr << "KiteCooker mm-inspect error: File not found: " << assetPath << "\n";
            return 1;
        }

        const auto bytes = Kite::FileSystem::ReadBinaryFile(assetPath);
        const bool isKtdc = (bytes.size() >= 4u && std::memcmp(bytes.data(), "KTDC", 4) == 0);
        std::string err;

        if (isKtdc) {
            // Try KTDC POSE v1/v2 first, then PSSC schema.
            std::shared_ptr<Kite::PoseSearchDatabase> db;
            if (Kite::PoseSearchDatabase::DeserializeFromKTDC(bytes, db, &err) && db) {
                if (format == "json") {
                    std::cout << "{\"kind\":\"PoseSearchDatabase\",\"format\":\"ktdc\","
                              << "\"name\":\"" << EscapeJson(db->GetName()) << "\","
                              << "\"featureDim\":" << db->GetFeatureDim() << ","
                              << "\"entryCount\":" << db->GetEntryCount() << ","
                              << "\"clipCount\":" << db->GetClipCount() << ","
                              << "\"kdNodeCount\":" << db->GetKDNodeCount() << ","
                              << "\"sampleRate\":" << db->GetSampleRate() << ","
                              << "\"mirrorDataTableRef\":\"" << EscapeJson(db->GetMirrorDataTableRef()) << "\"}\n";
                } else {
                    std::cout << "PoseSearchDatabase (KTDC): " << db->GetName()
                              << " | Dim=" << db->GetFeatureDim()
                              << " | Poses=" << db->GetEntryCount()
                              << " | Clips=" << db->GetClipCount()
                              << " | KDNodes=" << db->GetKDNodeCount() << "\n";
                }
                return 0;
            }
            Kite::PoseSearchSchemaDefinition schema;
            if (Kite::PoseSearchSchemaDefinition::DeserializeFromKTDC(bytes, schema, &err)) {
                if (format == "json") {
                    std::cout << "{\"kind\":\"PoseSearchSchema\",\"format\":\"ktdc\","
                              << "\"name\":\"" << EscapeJson(schema.Name) << "\","
                              << "\"channelCount\":" << schema.Channels.size() << ","
                              << "\"featureDim\":" << schema.ComputeTotalFeatureDim() << ","
                              << "\"normalizationMode\":\"" << Kite::PoseSearchNormalizationModeToString(schema.NormalizationMode) << "\"}\n";
                } else {
                    std::cout << "PoseSearchSchema (KTDC): " << schema.Name
                              << " | Channels=" << schema.Channels.size()
                              << " | Dim=" << schema.ComputeTotalFeatureDim() << "\n";
                }
                return 0;
            }
            std::shared_ptr<Kite::PoseSearchNormalizationSet> normSet;
            if (Kite::PoseSearchNormalizationSet::DeserializeFromKTDC(bytes, normSet, &err) && normSet) {
                if (format == "json") {
                    std::cout << "{\"kind\":\"PoseSearchNormalizationSet\",\"format\":\"ktdc\","
                              << "\"name\":\"" << EscapeJson(normSet->GetName()) << "\","
                              << "\"featureDim\":" << normSet->GetStats().FeatureDim << ","
                              << "\"databaseCount\":" << normSet->GetDatabaseRefs().size() << ","
                              << "\"totalSamples\":" << normSet->GetStats().TotalSampleCount << "}\n";
                } else {
                    std::cout << "PoseSearchNormalizationSet (KTDC): " << normSet->GetName()
                              << " | Dim=" << normSet->GetStats().FeatureDim
                              << " | DBs=" << normSet->GetDatabaseRefs().size()
                              << " | TotalSamples=" << normSet->GetStats().TotalSampleCount << "\n";
                }
                return 0;
            }
            std::shared_ptr<Kite::PoseSearchInteractionDatabase> interactionDb;
            if (Kite::PoseSearchInteractionDatabase::DeserializeFromKTDC(bytes, interactionDb, &err) && interactionDb) {
                if (format == "json") {
                    std::cout << "{\"kind\":\"PoseSearchInteractionDatabase\",\"format\":\"ktdc\","
                              << "\"name\":\"" << EscapeJson(interactionDb->GetName()) << "\","
                              << "\"pairCount\":" << interactionDb->GetPairCount() << ","
                              << "\"sampleCount\":" << interactionDb->GetSampleCount() << ","
                              << "\"kdNodeCount\":" << interactionDb->GetKDNodeCount() << "}\n";
                } else {
                    std::cout << "PoseSearchInteractionDatabase (KTDC): " << interactionDb->GetName()
                              << " | Pairs=" << interactionDb->GetPairCount()
                              << " | Samples=" << interactionDb->GetSampleCount()
                              << " | KDNodes=" << interactionDb->GetKDNodeCount() << "\n";
                }
                return 0;
            }
            std::cerr << "KiteCooker mm-inspect error: Unrecognized KTDC asset: " << err << "\n";
            return 1;
        }

        const Kite::AssetKind kind = Kite::AssetDSL::PeekAssetKindFromFile(assetPath);
        if (kind == Kite::AssetKind::PoseSearchDatabase) {
            Kite::PoseSearchDatabaseDefinition def;
            if (!Kite::AnimationAssetCodec::LoadPoseSearchDatabase(assetPath, def, &err)) {
                std::cerr << "KiteCooker mm-inspect error: " << err << "\n";
                return 1;
            }
            if (format == "json") {
                std::cout << "{\"kind\":\"PoseSearchDatabase\",\"format\":\"text\","
                          << "\"name\":\"" << EscapeJson(def.Name) << "\","
                          << "\"skeletonRef\":\"" << EscapeJson(def.SkeletonRef) << "\","
                          << "\"schemaRef\":\"" << EscapeJson(def.SchemaRef) << "\","
                          << "\"mirrorDataTableRef\":\"" << EscapeJson(def.MirrorDataTableRef) << "\","
                          << "\"sampleRate\":" << def.SampleRate << ","
                          << "\"clipCount\":" << def.ClipRefs.size() << "}\n";
            } else {
                std::cout << "PoseSearchDatabase: " << def.Name
                          << " | Skeleton=" << def.SkeletonRef
                          << " | Schema=" << (def.SchemaRef.empty() ? "<legacy>" : def.SchemaRef)
                          << " | Mirror=" << (def.MirrorDataTableRef.empty() ? "<none>" : def.MirrorDataTableRef)
                          << " | Clips=" << def.ClipRefs.size() << "\n";
            }
            return 0;
        }
        if (kind == Kite::AssetKind::PoseSearchSchema) {
            Kite::PoseSearchSchemaDefinition def;
            if (!Kite::AnimationAssetCodec::LoadPoseSearchSchema(assetPath, def, &err)) {
                std::cerr << "KiteCooker mm-inspect error: " << err << "\n";
                return 1;
            }
            if (format == "json") {
                std::cout << "{\"kind\":\"PoseSearchSchema\",\"format\":\"text\","
                          << "\"name\":\"" << EscapeJson(def.Name) << "\","
                          << "\"channelCount\":" << def.Channels.size() << ","
                          << "\"featureDim\":" << def.ComputeTotalFeatureDim() << ","
                          << "\"normalizationMode\":\"" << Kite::PoseSearchNormalizationModeToString(def.NormalizationMode) << "\"}\n";
            } else {
                std::cout << "PoseSearchSchema: " << def.Name
                          << " | Channels=" << def.Channels.size()
                          << " | Dim=" << def.ComputeTotalFeatureDim() << "\n";
            }
            return 0;
        }
        if (kind == Kite::AssetKind::PoseSearchNormalizationSet) {
            Kite::PoseSearchNormalizationSetDefinition def;
            if (!Kite::AnimationAssetCodec::LoadPoseSearchNormalizationSet(assetPath, def, &err)) {
                std::cerr << "KiteCooker mm-inspect error: " << err << "\n";
                return 1;
            }
            if (format == "json") {
                std::cout << "{\"kind\":\"PoseSearchNormalizationSet\",\"format\":\"text\","
                          << "\"name\":\"" << EscapeJson(def.Name) << "\","
                          << "\"skeletonRef\":\"" << EscapeJson(def.SkeletonRef) << "\","
                          << "\"schemaRef\":\"" << EscapeJson(def.SchemaRef) << "\","
                          << "\"databaseCount\":" << def.DatabaseRefs.size() << "}\n";
            } else {
                std::cout << "PoseSearchNormalizationSet: " << def.Name
                          << " | Skeleton=" << def.SkeletonRef
                          << " | Schema=" << def.SchemaRef
                          << " | DBs=" << def.DatabaseRefs.size() << "\n";
            }
            return 0;
        }
        if (kind == Kite::AssetKind::PoseSearchInteractionDatabase) {
            Kite::PoseSearchInteractionDatabaseDefinition def;
            if (!Kite::AnimationAssetCodec::LoadPoseSearchInteractionDatabase(assetPath, def, &err)) {
                std::cerr << "KiteCooker mm-inspect error: " << err << "\n";
                return 1;
            }
            if (format == "json") {
                std::cout << "{\"kind\":\"PoseSearchInteractionDatabase\",\"format\":\"text\","
                          << "\"name\":\"" << EscapeJson(def.Name) << "\","
                          << "\"skeletonARef\":\"" << EscapeJson(def.SkeletonARef) << "\","
                          << "\"skeletonBRef\":\"" << EscapeJson(def.SkeletonBRef) << "\","
                          << "\"pairCount\":" << def.Pairs.size() << "}\n";
            } else {
                std::cout << "PoseSearchInteractionDatabase: " << def.Name
                          << " | SkeletonA=" << def.SkeletonARef
                          << " | SkeletonB=" << def.SkeletonBRef
                          << " | Pairs=" << def.Pairs.size() << "\n";
            }
            return 0;
        }
        if (kind == Kite::AssetKind::MirrorDataTable) {
            Kite::MirrorDataTableDefinition def;
            if (!Kite::AnimationAssetCodec::LoadMirrorDataTable(assetPath, def, &err)) {
                std::cerr << "KiteCooker mm-inspect error: " << err << "\n";
                return 1;
            }
            if (format == "json") {
                std::cout << "{\"kind\":\"MirrorDataTable\",\"format\":\"text\","
                          << "\"name\":\"" << EscapeJson(def.Name) << "\","
                          << "\"axis\":\"" << Kite::MirrorAxisToString(def.Axis) << "\","
                          << "\"pairCount\":" << def.BonePairs.size() << "}\n";
            } else {
                std::cout << "MirrorDataTable: " << def.Name
                          << " | Axis=" << Kite::MirrorAxisToString(def.Axis)
                          << " | Pairs=" << def.BonePairs.size() << "\n";
            }
            return 0;
        }

        std::cerr << "KiteCooker mm-inspect error: Unsupported asset kind\n";
        return 1;
    }

    int HandleChooserInspect(const std::vector<std::string>& args) {
        std::string assetPath;
        std::string projectPath;
        std::string evalArgs;
        std::string format = "text";

        for (size_t i = 0; i < args.size(); ++i) {
            const auto& arg = args[i];
            if (arg == "--project") {
                if (!ConsumeOpt(args, i, "--project", projectPath)) return 2;
            } else if (arg == "--eval") {
                if (!ConsumeOpt(args, i, "--eval", evalArgs)) return 2;
            } else if (arg == "--format") {
                if (!ConsumeOpt(args, i, "--format", format)) return 2;
                if (format != "text" && format != "json") {
                    std::cerr << "KiteCooker chooser-inspect error: Invalid --format (expected text|json)\n";
                    return 2;
                }
            } else if (!arg.empty() && arg[0] != '-' && assetPath.empty()) {
                assetPath = arg;
            } else {
                std::cerr << "KiteCooker chooser-inspect error: Unknown option '" << arg << "'\n";
                return 2;
            }
        }
        if (assetPath.empty()) {
            std::cerr << "Usage: KiteCooker chooser-inspect <chooser.kiteasset> [--project <p.kiteproj>] [--eval k=v,...] [--format text|json]\n";
            return 2;
        }
        ApplyOptionalProject(projectPath);

        if (!Kite::FileSystem::Exists(assetPath)) {
            std::cerr << "KiteCooker chooser-inspect error: File not found: " << assetPath << "\n";
            return 1;
        }

        std::shared_ptr<Kite::ChooserTable> table;
        std::string err;
        const auto bytes = Kite::FileSystem::ReadBinaryFile(assetPath);
        if (bytes.size() >= 4u && std::memcmp(bytes.data(), "KTDC", 4) == 0) {
            if (!Kite::ChooserTable::DeserializeFromKTDC(bytes, table, &err) || !table) {
                std::cerr << "KiteCooker chooser-inspect error: " << err << "\n";
                return 1;
            }
        } else {
            Kite::ChooserTableDefinition def;
            if (!Kite::AnimationAssetCodec::LoadChooserTable(assetPath, def, &err)) {
                std::cerr << "KiteCooker chooser-inspect error: " << err << "\n";
                return 1;
            }
            table = Kite::ChooserTable::Compile(def, &err);
            if (!table) {
                std::cerr << "KiteCooker chooser-inspect error: " << err << "\n";
                return 1;
            }
        }

        const bool hasEval = !evalArgs.empty();
        Kite::ChooserEvalResult res{};
        bool matched = false;
        if (hasEval) {
            Kite::ChooserEvalContext ctx;
            ParseEvalAssignments(evalArgs, ctx);
            matched = table->Evaluate(ctx, res);
        }

        if (format == "json") {
            std::cout << "{\"kind\":\"ChooserTable\","
                      << "\"name\":\"" << EscapeJson(table->GetName()) << "\","
                      << "\"columnCount\":" << table->GetColumnCount() << ","
                      << "\"rowCount\":" << table->GetRowCount();
            if (hasEval) {
                std::cout << ",\"evalMatched\":" << (matched ? "true" : "false")
                          << ",\"matchedRowIndex\":" << res.MatchedRowIndex
                          << ",\"resultKind\":\"" << Kite::ChooserResultKindToString(res.ResultKind) << "\""
                          << ",\"resultAssetRef\":\"" << EscapeJson(res.ResultAssetRef) << "\"";
            }
            std::cout << "}\n";
        } else {
            std::cout << "ChooserTable: " << table->GetName()
                      << " | Columns=" << table->GetColumnCount()
                      << " | Rows=" << table->GetRowCount() << "\n";
            if (hasEval) {
                std::cout << "Eval: matched=" << (matched ? "true" : "false")
                          << " row=" << res.MatchedRowIndex
                          << " kind=" << Kite::ChooserResultKindToString(res.ResultKind)
                          << " asset=" << res.ResultAssetRef << "\n";
            }
        }
        return 0;
    }

} // namespace KiteCookerCli
