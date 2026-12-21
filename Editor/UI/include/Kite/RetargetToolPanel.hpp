#pragma once

#include <Kite/RetargetEditorDocument.hpp>
#include <Kite/SkeletalPreviewViewport.hpp>
#include <Kite/Scene.hpp>
#include <Kite/SceneRenderSettings.hpp>
#include <Kite/SceneSerializer.hpp>
#include <imgui.h>

#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>

namespace Kite {

    class ImGuiLayer;

    enum class RetargetWizardStep : uint8_t {
        SourceAndTarget = 0,
        MapAndAlign = 1,
        PreviewAndBake = 2
    };

    /**
     * Dedicated 3-step Retarget Tool workspace (WorkspaceTabKind::Retarget).
     * Shell scaffold introduced in M58 Wave 1; full dual-viewport wizard &
     * Batch Bake workflow migrates in Wave 4 (M58-D0.1..M58-D1.2).
     */
    class RetargetToolPanel {
    public:
        RetargetToolPanel();
        ~RetargetToolPanel();

        RetargetToolPanel(const RetargetToolPanel&) = delete;
        RetargetToolPanel& operator=(const RetargetToolPanel&) = delete;

        void InitRHI(ImGuiLayer* imguiLayer);
        void SetSceneContext(Scene* scene, const SceneSerializerContext* serializerContext = nullptr);
        void SetSceneRenderSettings(const SceneRenderSettings& settings);
        void Shutdown();
        void TickBackground();
        void RenderWorkspaceView(const ImVec2& pos, const ImVec2& size, std::string_view windowID = {});

        void SetOpen(bool open) noexcept { m_IsOpen = open; }
        bool IsOpen() const noexcept { return m_IsOpen; }

        bool OpenAsset(const std::filesystem::path& path, std::string* outError = nullptr);
        void NewProfile(const std::string& name = "NewRetargetProfile");
        void SetTargetSkeletonPath(const std::filesystem::path& skelPath);

        RetargetWizardStep GetStep() const noexcept { return m_Step; }
        void SetStep(RetargetWizardStep step) noexcept { m_Step = step; }

        std::optional<std::filesystem::path> GetCurrentPath() const;
        std::string GetWorkspaceTitle() const;
        bool IsDirty() const noexcept { return m_Document.IsDirty(); }
        bool SaveDocument(std::string* outError = nullptr);
        bool SaveDocumentAs(const std::filesystem::path& path, std::string* outError = nullptr);
        bool DiscardChanges(std::string* outError = nullptr);
        void RelocateCleanDocument(const std::filesystem::path& newPath);

        SkeletalPreviewViewport& SourceViewport() noexcept { return m_SourceViewport; }
        const SkeletalPreviewViewport& SourceViewport() const noexcept { return m_SourceViewport; }
        SkeletalPreviewViewport& TargetViewport() noexcept { return m_TargetViewport; }
        const SkeletalPreviewViewport& TargetViewport() const noexcept { return m_TargetViewport; }
        RetargetEditorDocument& Document() noexcept { return m_Document; }
        const RetargetEditorDocument& Document() const noexcept { return m_Document; }
        const std::string& GetStatusMessage() const noexcept { return m_StatusMessage; }
        uint64_t GetBackgroundTickCount() const noexcept { return m_BackgroundTickCount; }

        void SetOnPublishedCallback(std::function<void(const std::filesystem::path&)> cb) { m_OnPublished = std::move(cb); }
        void SetOnOpenClipInAnimationStudioCallback(std::function<void(const std::filesystem::path&)> cb) {
            m_OnOpenClipInAnimationStudio = std::move(cb);
        }

    private:
        void RenderWorkspaceContents();

    private:
        bool m_IsOpen = false;
        Scene* m_HostScene = nullptr;
        const SceneSerializerContext* m_SerializerContext = nullptr;

        RetargetEditorDocument m_Document;
        RetargetWizardStep m_Step = RetargetWizardStep::SourceAndTarget;
        std::filesystem::path m_TargetSkeletonHint;

        SkeletalPreviewViewport m_SourceViewport;
        SkeletalPreviewViewport m_TargetViewport;

        std::string m_StatusMessage;
        bool m_StatusIsError = false;
        uint64_t m_BackgroundTickCount = 0;

        std::function<void(const std::filesystem::path&)> m_OnPublished;
        std::function<void(const std::filesystem::path&)> m_OnOpenClipInAnimationStudio;
    };

} // namespace Kite
