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

#include "VisualCaptureAnimation.hpp"
#include "VisualCapture.hpp"
#include "EditorLayer.hpp"

#include <Kite/AnimationComponents.hpp>
#include <Kite/AnimationStudioPanel.hpp>
#include <Kite/Components.hpp>
#include <Kite/FileSystem.hpp>
#include <Kite/Log.hpp>
#include <Kite/MotionMatchDebugRecorder.hpp>
#include <Kite/Path.hpp>
#include <Kite/ScriptHotReloadManager.hpp>
#include <Kite/Skeleton.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <stdexcept>
#include <unordered_map>
#include <unordered_set>

namespace Kite {
namespace {

    struct SyntheticInputState {
        std::unordered_set<int> HeldKeys;
        std::unordered_map<int, int> JustPressedTTL;
        InputContext Context{};
        const InputContext* Base = nullptr;
    };

    SyntheticInputState& GetSyntheticInput() {
        static SyntheticInputState s_State;
        return s_State;
    }

    bool SyntheticIsKeyPressed(KeyCode key) {
        auto& st = GetSyntheticInput();
        const int code = static_cast<int>(key);
        if (st.HeldKeys.count(code) != 0 || st.JustPressedTTL.count(code) != 0) return true;
        return st.Base && st.Base->IsKeyPressedFn ? st.Base->IsKeyPressedFn(key) : false;
    }

    bool SyntheticIsKeyJustPressed(KeyCode key) {
        auto& st = GetSyntheticInput();
        auto it = st.JustPressedTTL.find(static_cast<int>(key));
        if (it != st.JustPressedTTL.end()) {
            st.JustPressedTTL.erase(it);
            return true;
        }
        return st.Base && st.Base->IsKeyJustPressedFn ? st.Base->IsKeyJustPressedFn(key) : false;
    }

    bool SyntheticIsGameplayInputBlocked() {
        return false;
    }

    std::string ToLowerAscii(std::string_view sv) {
        std::string out(sv);
        std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c) {
            return static_cast<char>(std::tolower(c));
        });
        return out;
    }

    std::vector<std::string> SplitTokens(const std::string& args) {
        std::vector<std::string> out;
        std::istringstream iss(args);
        std::string tok;
        while (iss >> tok) out.push_back(tok);
        return out;
    }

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

    KeyCode ParseKeyName(std::string_view raw) {
        const std::string k = ToLowerAscii(raw);
        if (k == "w") return KeyCode::W;
        if (k == "a") return KeyCode::A;
        if (k == "s") return KeyCode::S;
        if (k == "d") return KeyCode::D;
        if (k == "up") return KeyCode::Up;
        if (k == "down") return KeyCode::Down;
        if (k == "left") return KeyCode::Left;
        if (k == "right") return KeyCode::Right;
        if (k == "leftshift" || k == "shift") return KeyCode::LeftShift;
        if (k == "rightshift") return KeyCode::RightShift;
        if (k == "leftalt" || k == "alt") return KeyCode::LeftAlt;
        if (k == "rightalt") return KeyCode::RightAlt;
        if (k == "space") return KeyCode::Space;
        if (k == "c") return KeyCode::C;
        if (k == "f") return KeyCode::F;
        if (k == "tab") return KeyCode::Tab;
        if (k == "q") return KeyCode::Q;
        if (k == "e") return KeyCode::E;
        if (k == "r") return KeyCode::R;
        if (k == "d1" || k == "1") return KeyCode::D1;
        if (k == "d2" || k == "2") return KeyCode::D2;
        if (k == "d3" || k == "3") return KeyCode::D3;
        if (k == "f1") return KeyCode::F1;
        if (k == "f2") return KeyCode::F2;
        throw std::runtime_error("VisualCapture: unknown key name '" + std::string(raw) + "'");
    }

    Entity FindEntityByTag(Scene* scene, std::string_view tag) {
        if (!scene) return Entity{};
        auto view = scene->GetRegistry().view<TagComponent>();
        for (auto id : view) {
            if (view.get<TagComponent>(id).Tag == tag) {
                return Entity{ id, scene };
            }
        }
        return Entity{};
    }

    Animator* ResolveTargetAnimator(EditorLayer& editor, std::string_view target, Entity* outEntity = nullptr) {
        if (outEntity) *outEntity = Entity{};
        if (ToLowerAscii(target) == "studio") {
            return editor.GetAnimationStudioPanel().GetPreviewControllerAnimator();
        }
        const auto scene = editor.GetActiveScene();
        Entity ent = FindEntityByTag(scene.get(), target);
        if (!ent || !ent.HasComponent<AnimatorComponent>()) return nullptr;
        if (outEntity) *outEntity = ent;
        return ent.GetComponent<AnimatorComponent>().AnimatorInstance.get();
    }

    AnimatorInstanceState* ResolveTargetState(EditorLayer& editor, std::string_view target, Animator** outAnim = nullptr, Entity* outEnt = nullptr) {
        Animator* anim = ResolveTargetAnimator(editor, target, outEnt);
        if (outAnim) *outAnim = anim;
        if (!anim || !anim->GetStateMachine()) return nullptr;
        return &anim->GetStateMachine()->GetMutableInstanceState();
    }

    int FindFirstBone(const Skeleton& skel, std::initializer_list<const char*> candidates) {
        for (const char* name : candidates) {
            const int idx = skel.FindBoneIndex(name);
            if (idx >= 0) return idx;
        }
        return -1;
    }

    bool IsFiniteVec3(const glm::vec3& v) {
        return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
    }

} // namespace

AnimVisualCaptureController::~AnimVisualCaptureController() {
    RestoreSyntheticInput();
}

bool AnimVisualCaptureController::IsRenderPhaseAnimCommand(std::string_view op) noexcept {
    return op == "anim_capture_preview" || op == "anim_sample_end";
}

void AnimVisualCaptureController::InstallSyntheticInput() {
    auto& st = GetSyntheticInput();
    if (!m_InputOverrideActive) {
        m_PreviousInputContext = Input::GetInputContext();
        st.Base = m_PreviousInputContext;
        if (m_PreviousInputContext) st.Context = *m_PreviousInputContext;
        else st.Context = InputContext{};
        st.Context.IsKeyPressedFn = &SyntheticIsKeyPressed;
        st.Context.IsKeyJustPressedFn = &SyntheticIsKeyJustPressed;
        st.Context.IsGameplayInputBlockedFn = &SyntheticIsGameplayInputBlocked;
        Input::SetInputContext(&st.Context);
        ScriptHotReloadManager::Get().SyncInputContext();
        m_InputOverrideActive = true;
    }
}

void AnimVisualCaptureController::RestoreSyntheticInput() {
    auto& st = GetSyntheticInput();
    st.HeldKeys.clear();
    st.JustPressedTTL.clear();
    if (m_InputOverrideActive) {
        Input::SetInputContext(m_PreviousInputContext);
        ScriptHotReloadManager::Get().SyncInputContext();
        m_PreviousInputContext = nullptr;
        st.Base = nullptr;
        m_InputOverrideActive = false;
    }
}

bool AnimVisualCaptureController::TryExecuteImmediate(EditorLayer& editor,
                                                      const std::string& op,
                                                      const std::string& args,
                                                      const std::filesystem::path& planDir,
                                                      int& outWaitFrames) {
    if (op == "anim_open_asset") {
        std::filesystem::path p = PathFromUtf8(args);
        if (!p.is_absolute()) {
            const auto relAsset = FileSystem::ResolveAssetPath(p);
            if (std::filesystem::exists(relAsset)) p = relAsset;
            else p = planDir / p;
        }
        if (!editor.OpenAnimationAssetForCapture(p)) {
            throw std::runtime_error("VisualCapture: anim_open_asset failed for " + args);
        }
        outWaitFrames = 3;
        return true;
    }
    if (op == "anim_seek") {
        auto& panel = editor.GetAnimationStudioPanel();
        panel.SetPlaying(false);
        panel.SetPreviewTimeSeconds(std::stof(args));
        outWaitFrames = 2;
        return true;
    }
    if (op == "anim_play") {
        editor.GetAnimationStudioPanel().SetPlaying(std::stoi(args) != 0);
        outWaitFrames = 1;
        return true;
    }
    if (op == "anim_camera") {
        const auto t = SplitTokens(args);
        if (t.size() < 3u) throw std::runtime_error("VisualCapture: anim_camera expects <yawDeg> <pitchDeg> <zoom>");
        editor.GetAnimationStudioPanel().SetPreviewCameraOrbit(std::stof(t[0]), std::stof(t[1]), std::stof(t[2]));
        outWaitFrames = 2;
        return true;
    }
    if (op == "anim_gizmos") {
        const auto t = SplitTokens(args);
        if (t.size() < 3u) throw std::runtime_error("VisualCapture: anim_gizmos expects <bones:0|1> <mm:0|1> <ik:0|1>");
        auto& panel = editor.GetAnimationStudioPanel();
        panel.SetShowBones(std::stoi(t[0]) != 0);
        panel.SetShowMotionMatchingGizmos(std::stoi(t[1]) != 0);
        panel.SetShowIKAndSpringGizmos(std::stoi(t[2]) != 0);
        outWaitFrames = 2;
        return true;
    }
    if (op == "anim_mm_drive") {
        const auto t = SplitTokens(args);
        if (t.size() < 2u) throw std::runtime_error("VisualCapture: anim_mm_drive expects <yawDeg> <speed>");
        editor.GetAnimationStudioPanel().SetPreviewMotionMatchDirection(std::stof(t[0]), std::stof(t[1]));
        outWaitFrames = 2;
        return true;
    }
    if (op == "viewport_debug") {
        const auto t = SplitTokens(args);
        if (t.empty()) throw std::runtime_error("VisualCapture: viewport_debug expects <showMM:0|1> [showPhysics:0|1]");
        ViewportDebugDrawSettings dbg = editor.GetViewportDebugDrawSettings();
        dbg.ShowMotionMatching = (std::stoi(t[0]) != 0);
        if (t.size() >= 2u) dbg.ShowPhysicsDebug = (std::stoi(t[1]) != 0);
        editor.SetViewportDebugDrawSettings(dbg);
        outWaitFrames = 1;
        return true;
    }
    if (op == "pie_key_down") {
        InstallSyntheticInput();
        GetSyntheticInput().HeldKeys.insert(static_cast<int>(ParseKeyName(args)));
        return true;
    }
    if (op == "pie_key_up") {
        GetSyntheticInput().HeldKeys.erase(static_cast<int>(ParseKeyName(args)));
        return true;
    }
    if (op == "pie_key_tap") {
        InstallSyntheticInput();
        GetSyntheticInput().JustPressedTTL[static_cast<int>(ParseKeyName(args))] = 6;
        return true;
    }
    if (op == "pie_keys_clear") {
        RestoreSyntheticInput();
        return true;
    }
    if (op == "pie_set_intent") {
        const auto t = SplitTokens(args);
        if (t.size() < 5u) throw std::runtime_error("VisualCapture: pie_set_intent expects <entityTag> <vx> <vz> <faceX> <faceZ>");
        Entity ent = FindEntityByTag(editor.GetActiveScene().get(), t[0]);
        if (!ent) throw std::runtime_error("VisualCapture: pie_set_intent entity not found: " + t[0]);
        if (!ent.HasComponent<MotionTrajectoryComponent>()) ent.AddComponent<MotionTrajectoryComponent>();
        auto& traj = ent.GetComponent<MotionTrajectoryComponent>();
        traj.HasExternalIntent = true;
        traj.DesiredVelocity = glm::vec3(std::stof(t[1]), 0.0f, std::stof(t[2]));
        traj.DesiredFacing = glm::vec3(std::stof(t[3]), 0.0f, std::stof(t[4]));
        return true;
    }
    if (op == "pie_set_anim_param") {
        const auto t = SplitTokens(args);
        if (t.size() < 4u) throw std::runtime_error("VisualCapture: pie_set_anim_param expects <entity|studio> <float|int|bool> <name> <val>");
        Animator* anim = ResolveTargetAnimator(editor, t[0]);
        if (!anim) throw std::runtime_error("VisualCapture: pie_set_anim_param missing animator for " + t[0]);
        const std::string type = ToLowerAscii(t[1]);
        if (type == "float") anim->SetFloat(t[2], std::stof(t[3]));
        else if (type == "int") anim->SetInt(t[2], std::stoi(t[3]));
        else if (type == "bool") anim->SetBool(t[2], (t[3] == "1" || ToLowerAscii(t[3]) == "true"));
        else throw std::runtime_error("VisualCapture: pie_set_anim_param unknown type " + t[1]);
        return true;
    }
    if (op == "pie_event_tag") {
        const auto t = SplitTokens(args);
        if (t.size() < 2u) throw std::runtime_error("VisualCapture: pie_event_tag expects <entity|studio> <tag|clear> [bias] [requireExact]");
        auto* inst = ResolveTargetState(editor, t[0]);
        if (!inst) throw std::runtime_error("VisualCapture: pie_event_tag missing instance for " + t[0]);
        if (ToLowerAscii(t[1]) == "clear") {
            inst->ClearMotionMatchEventTagOverride();
        } else {
            const float bias = (t.size() >= 3u) ? std::stof(t[2]) : -0.25f;
            const bool req = (t.size() >= 4u) ? (std::stoi(t[3]) != 0) : false;
            inst->SetMotionMatchEventTagOverride(HashPoseSearchTag(t[1]), bias, req);
        }
        return true;
    }
    if (op == "pie_mm_record") {
        const auto t = SplitTokens(args);
        if (t.size() < 2u) throw std::runtime_error("VisualCapture: pie_mm_record expects <entity|studio> <0|1>");
        auto* inst = ResolveTargetState(editor, t[0]);
        if (!inst) throw std::runtime_error("VisualCapture: pie_mm_record missing instance for " + t[0]);
        inst->SetMotionMatchDebugRecordingEnabled(std::stoi(t[1]) != 0);
        return true;
    }
    if (op == "anim_rewind_scrub") {
        const auto t = SplitTokens(args);
        if (t.size() < 2u) throw std::runtime_error("VisualCapture: anim_rewind_scrub expects <entity|studio> <latest|prev_switch|next_switch|int> [candidateIdx]");
        auto* inst = ResolveTargetState(editor, t[0]);
        if (!inst) throw std::runtime_error("VisualCapture: anim_rewind_scrub missing instance for " + t[0]);
        auto* rec = inst->GetMutableMotionMatchDebugRecorder();
        if (!rec) throw std::runtime_error("VisualCapture: MotionMatchDebugRecorder not enabled for " + t[0]);
        const uint32_t count = rec->GetFrameCount();
        if (count > 0u) {
            const int32_t maxIdx = static_cast<int32_t>(count) - 1;
            const int32_t curIdx = (rec->ScrubFrameIndex >= 0 && rec->ScrubFrameIndex <= maxIdx) ? rec->ScrubFrameIndex : maxIdx;
            const std::string mode = ToLowerAscii(t[1]);
            auto& dbgPanel = editor.GetAnimationStudioPanel().GetRewindDebugger();
            if (mode == "latest") {
                rec->ScrubFrameIndex = maxIdx;
                rec->IsScrubPaused = false;
                dbgPanel.SetAutoFollowLive(true);
            } else if (mode == "prev_switch") {
                const int32_t prev = rec->FindPrevSwitchFrame(curIdx);
                rec->ScrubFrameIndex = (prev >= 0) ? prev : std::max(0, curIdx - 1);
                rec->IsScrubPaused = true;
                dbgPanel.SetAutoFollowLive(false);
            } else if (mode == "next_switch") {
                const int32_t nxt = rec->FindNextSwitchFrame(curIdx);
                rec->ScrubFrameIndex = (nxt >= 0) ? nxt : std::min(maxIdx, curIdx + 1);
                rec->IsScrubPaused = true;
                dbgPanel.SetAutoFollowLive(false);
            } else {
                rec->ScrubFrameIndex = std::clamp(std::stoi(t[1]), 0, maxIdx);
                rec->IsScrubPaused = true;
                dbgPanel.SetAutoFollowLive(false);
            }
            if (t.size() >= 3u) {
                const int32_t cIdx = std::clamp(std::stoi(t[2]), 0, 7);
                rec->SelectedCandidateIndex = cIdx;
                dbgPanel.SetSelectedCandidateIndex(cIdx);
            }
        }
        outWaitFrames = 2;
        return true;
    }
    if (op == "anim_sample_begin") {
        m_Sampling = true;
        m_SampleTarget = args.empty() ? "GASPHero" : args;
        m_CurrentMark.clear();
        m_HasPrevSample = false;
        m_PelvisBoneIdx = -1;
        m_FootLBoneIdx = -1;
        m_FootRBoneIdx = -1;
        m_LastNanBoneCount = 0u;
        m_MaxPelvisDeltaM = 0.0f;
        m_MaxFootDeltaM = 0.0f;
        m_MaxLockedFootSlideM = 0.0f;
        m_MinPlayRate = 1.0f;
        m_MaxPlayRate = 1.0f;
        m_LastRecorderFrames = 0u;
        m_MaxJumpCount = 0u;
        m_MaxSearchCount = 0u;
        m_MaxBlendOverflows = 0u;
        m_ObservedDBs.clear();
        m_Frames.clear();
        return true;
    }
    if (op == "anim_sample_mark") {
        m_CurrentMark = args;
        return true;
    }
    return false;
}

bool AnimVisualCaptureController::TryExecuteRenderPhase(EditorLayer& editor,
                                                        const std::string& op,
                                                        const std::string& args,
                                                        const std::filesystem::path& outputBase,
                                                        int& outWaitFrames) {
    auto resolveOut = [&](const std::string& raw) {
        const std::filesystem::path p(raw);
        return p.is_absolute() ? p : (outputBase / p);
    };
    if (op == "anim_capture_preview") {
        const auto outPath = resolveOut(args);
        auto* tex = editor.GetAnimationStudioPanel().GetPreviewColorTexture();
        if (!tex || !tex->IsValid()) {
            throw std::runtime_error("VisualCapture: missing AnimationStudio preview color texture");
        }
        uint32_t w = 0, h = 0;
        std::vector<uint8_t> rgba8;
        std::string stats;
        if (!CaptureEditorTextureRGBA8(tex, w, h, rgba8, stats)) {
            throw std::runtime_error("VisualCapture: CaptureEditorTextureRGBA8 failed for anim preview " + PathToUtf8(outPath));
        }
        if (!WriteEditorPngRGBA8(outPath, w, h, rgba8)) {
            throw std::runtime_error("VisualCapture: failed writing anim preview PNG to " + PathToUtf8(outPath));
        }
        KITE_INFO("VISUAL_CAPTURE_ANIM_PREVIEW path={0} {1}", PathToUtf8(outPath), stats);
        outWaitFrames = 1;
        return true;
    }
    if (op == "anim_sample_end") {
        const auto outPath = resolveOut(args);
        m_Sampling = false;
        if (!WriteMetricsJson(outPath)) {
            throw std::runtime_error("VisualCapture: failed writing animation metrics JSON to " + PathToUtf8(outPath));
        }
        KITE_INFO("VISUAL_CAPTURE_ANIM_METRICS path={0} frames={1}", PathToUtf8(outPath), m_Frames.size());
        return true;
    }
    return false;
}

void AnimVisualCaptureController::OnFrameTick(EditorLayer& editor) {
    if (m_Sampling) {
        CaptureSampleFrame(editor);
    }
    // Decay one-shot synthetic key taps across frames so 60Hz fixed ticks never miss them.
    auto& ttl = GetSyntheticInput().JustPressedTTL;
    for (auto it = ttl.begin(); it != ttl.end();) {
        if (--(it->second) <= 0) it = ttl.erase(it);
        else ++it;
    }
}

bool AnimVisualCaptureController::CaptureSampleFrame(EditorLayer& editor) {
    Animator* anim = nullptr;
    Entity ent{};
    auto* inst = ResolveTargetState(editor, m_SampleTarget, &anim, &ent);
    if (!anim || !inst) return false;

    const auto& skel = anim->GetSkeleton();
    const auto& globals = inst->GetGlobalMatrices();
    if (skel && m_PelvisBoneIdx < 0) {
        m_PelvisBoneIdx = FindFirstBone(*skel, { "pelvis", "Hips", "hips", "Pelvis" });
        m_FootLBoneIdx = FindFirstBone(*skel, { "foot_l", "LeftFoot", "Foot_L", "ankle_l" });
        m_FootRBoneIdx = FindFirstBone(*skel, { "foot_r", "RightFoot", "Foot_R", "ankle_r" });
    }

    uint32_t nanCount = 0u;
    for (const auto& m : globals) {
        for (int c = 0; c < 4; ++c) {
            for (int r = 0; r < 4; ++r) {
                if (!std::isfinite(m[c][r])) ++nanCount;
            }
        }
    }
    m_LastNanBoneCount += nanCount;

    const auto boneWorldPos = [&](int idx) -> glm::vec3 {
        if (idx < 0 || static_cast<size_t>(idx) >= globals.size()) return glm::vec3(0.0f);
        return glm::vec3(globals[static_cast<size_t>(idx)][3]);
    };

    const glm::vec3 pelvisPos = boneWorldPos(m_PelvisBoneIdx);
    const glm::vec3 footLPos = boneWorldPos(m_FootLBoneIdx);
    const glm::vec3 footRPos = boneWorldPos(m_FootRBoneIdx);
    const float lockL = inst->GetCurveValue("FootLock_L", 0.0f);
    const float lockR = inst->GetCurveValue("FootLock_R", 0.0f);

    float pelvisDelta = 0.0f;
    float footDelta = 0.0f;
    float lockedSlide = 0.0f;
    if (m_HasPrevSample && IsFiniteVec3(pelvisPos) && IsFiniteVec3(m_PrevPelvisPos)) {
        pelvisDelta = glm::length(pelvisPos - m_PrevPelvisPos);
        const float dL = glm::length(footLPos - m_PrevFootLPos);
        const float dR = glm::length(footRPos - m_PrevFootRPos);
        footDelta = std::max(dL, dR);
        if (lockL > 0.85f) lockedSlide = std::max(lockedSlide, dL);
        if (lockR > 0.85f) lockedSlide = std::max(lockedSlide, dR);
    }
    m_PrevPelvisPos = pelvisPos;
    m_PrevFootLPos = footLPos;
    m_PrevFootRPos = footRPos;
    m_HasPrevSample = true;

    m_MaxPelvisDeltaM = std::max(m_MaxPelvisDeltaM, pelvisDelta);
    m_MaxFootDeltaM = std::max(m_MaxFootDeltaM, footDelta);
    m_MaxLockedFootSlideM = std::max(m_MaxLockedFootSlideM, lockedSlide);

    const float playRate = inst->GetMotionMatchActivePlayRate();
    if (m_Frames.empty()) {
        m_MinPlayRate = playRate;
        m_MaxPlayRate = playRate;
    } else {
        m_MinPlayRate = std::min(m_MinPlayRate, playRate);
        m_MaxPlayRate = std::max(m_MaxPlayRate, playRate);
    }

    const auto& stack = inst->GetMotionMatchBlendStack();
    const auto res = inst->GetLastMotionMatchResult();
    const std::string dbName = inst->GetActivePoseSearchDatabase() ? inst->GetActivePoseSearchDatabase()->GetName() : "";
    if (!dbName.empty()) m_ObservedDBs.insert(dbName);
    if (const auto* rec = inst->GetMotionMatchDebugRecorder()) {
        m_LastRecorderFrames = rec->GetFrameCount();
    }

    AnimSampleFrame f;
    f.FrameIndex = static_cast<uint32_t>(m_Frames.size());
    f.Mark = m_CurrentMark;
    f.ActiveDB = dbName;
    f.ClipIndex = inst->GetMotionMatchActiveClipIndex();
    f.ClipTime = inst->GetMotionMatchActiveTime();
    f.MatchCost = res.Valid ? res.Cost : 0.0f;
    f.PlayRate = playRate;
    f.JumpCount = inst->GetMotionMatchJumpCount();
    f.SearchCount = inst->GetMotionMatchSearchCount();
    f.BlendLayers = stack.GetActiveLayerCount();
    f.BlendOverflows = stack.GetOverflowCount();
    f.PelvisDeltaM = pelvisDelta;
    f.FootDeltaM = footDelta;
    f.LockedFootSlideM = lockedSlide;
    if (ent && ent.HasComponent<TransformComponent>()) {
        f.EntityPos = ent.GetComponent<TransformComponent>().Translation;
    }
    f.NanBoneCount = nanCount;

    m_MaxJumpCount = std::max(m_MaxJumpCount, f.JumpCount);
    m_MaxSearchCount = std::max(m_MaxSearchCount, f.SearchCount);
    m_MaxBlendOverflows = std::max(m_MaxBlendOverflows, f.BlendOverflows);
    m_Frames.push_back(std::move(f));
    return true;
}

bool AnimVisualCaptureController::WriteMetricsJson(const std::filesystem::path& outPath) const {
    std::error_code ec;
    if (!outPath.parent_path().empty()) std::filesystem::create_directories(outPath.parent_path(), ec);
    std::ofstream out(outPath, std::ios::trunc);
    if (!out.is_open()) return false;

    out << std::fixed << std::setprecision(5);
    out << "{\n"
        << "  \"entity\": \"" << EscapeJson(m_SampleTarget) << "\",\n"
        << "  \"frameCount\": " << m_Frames.size() << ",\n"
        << "  \"nanBoneCount\": " << m_LastNanBoneCount << ",\n"
        << "  \"maxPelvisDeltaM\": " << m_MaxPelvisDeltaM << ",\n"
        << "  \"maxFootDeltaM\": " << m_MaxFootDeltaM << ",\n"
        << "  \"maxLockedFootSlideM\": " << m_MaxLockedFootSlideM << ",\n"
        << "  \"jumpCount\": " << m_MaxJumpCount << ",\n"
        << "  \"searchCount\": " << m_MaxSearchCount << ",\n"
        << "  \"blendStackOverflows\": " << m_MaxBlendOverflows << ",\n"
        << "  \"minPlayRate\": " << m_MinPlayRate << ",\n"
        << "  \"maxPlayRate\": " << m_MaxPlayRate << ",\n"
        << "  \"recorderFrameCount\": " << m_LastRecorderFrames << ",\n"
        << "  \"observedDatabases\": [";
    bool firstDb = true;
    for (const auto& db : m_ObservedDBs) {
        if (!firstDb) out << ", ";
        firstDb = false;
        out << "\"" << EscapeJson(db) << "\"";
    }
    out << "],\n  \"frames\": [\n";
    for (size_t i = 0; i < m_Frames.size(); ++i) {
        const auto& f = m_Frames[i];
        out << "    {\"idx\":" << f.FrameIndex
            << ",\"mark\":\"" << EscapeJson(f.Mark) << "\""
            << ",\"db\":\"" << EscapeJson(f.ActiveDB) << "\""
            << ",\"clip\":" << f.ClipIndex
            << ",\"time\":" << f.ClipTime
            << ",\"cost\":" << f.MatchCost
            << ",\"playRate\":" << f.PlayRate
            << ",\"jumps\":" << f.JumpCount
            << ",\"searches\":" << f.SearchCount
            << ",\"layers\":" << f.BlendLayers
            << ",\"pelvisDelta\":" << f.PelvisDeltaM
            << ",\"footDelta\":" << f.FootDeltaM
            << ",\"lockedSlide\":" << f.LockedFootSlideM
            << ",\"pos\":[" << f.EntityPos.x << "," << f.EntityPos.y << "," << f.EntityPos.z << "]"
            << ",\"nan\":" << f.NanBoneCount << "}"
            << (i + 1u < m_Frames.size() ? "," : "") << "\n";
    }
    out << "  ]\n}\n";
    return out.good();
}

} // namespace Kite
