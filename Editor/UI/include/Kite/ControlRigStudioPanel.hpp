#pragma once

#include <Kite/SkeletalPreviewViewport.hpp>
#include <Kite/RigGraph.hpp>
#include <Kite/RigGraphEditorDocument.hpp>
#include <Kite/Scene.hpp>
#include <Kite/SceneRenderSettings.hpp>
#include <Kite/SceneSerializer.hpp>
#include <imgui.h>

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

namespace Kite {

    class ImGuiLayer;

    /**
     * Dedicated Control Rig Studio workspace (WorkspaceTabKind::ControlRig).
     * Shell scaffold introduced in M58 Wave 1; full M57 authoring migration
     * happens in Wave 3 (M58-C0.1..M58-C1.2).
     */
    class ControlRigStudioPanel {
    public:
        ControlRigStudioPanel();
        ~ControlRigStudioPanel();

        ControlRigStudioPanel(const ControlRigStudioPanel&) = delete;
        ControlRigStudioPanel& operator=(const ControlRigStudioPanel&) = delete;

        void InitRHI(ImGuiLayer* imguiLayer);
        void SetSceneContext(Scene* scene, const SceneSerializerContext* serializerContext = nullptr);
        void SetSceneRenderSettings(const SceneRenderSettings& settings);
        void Shutdown();
        void TickBackground();
        void RenderWorkspaceView(const ImVec2& pos, const ImVec2& size, std::string_view windowID = {});

        void SetOpen(bool open) noexcept { m_IsOpen = open; }
        bool IsOpen() const noexcept { return m_IsOpen; }

        bool OpenAsset(const std::filesystem::path& path, std::string* outError = nullptr);
        void NewDocument(const std::string& name = "NewControlRig");

        std::optional<std::filesystem::path> GetCurrentPath() const;
        std::string GetWorkspaceTitle() const;
        bool IsDirty() const noexcept { return m_Document.IsDirty(); }
        bool SaveDocument(std::string* outError = nullptr);
        bool SaveDocumentAs(const std::filesystem::path& path, std::string* outError = nullptr);
        bool DiscardChanges(std::string* outError = nullptr);
        void RelocateCleanDocument(const std::filesystem::path& newPath);

        SkeletalPreviewViewport& PreviewViewport() noexcept { return m_PreviewViewport; }
        const SkeletalPreviewViewport& PreviewViewport() const noexcept { return m_PreviewViewport; }
        RigGraphEditorDocument& Document() noexcept { return m_Document; }
        const RigGraphEditorDocument& Document() const noexcept { return m_Document; }
        const std::string& GetStatusMessage() const noexcept { return m_StatusMessage; }
        uint64_t GetBackgroundTickCount() const noexcept { return m_BackgroundTickCount; }

        void SetOnPublishedCallback(std::function<void(const std::filesystem::path&)> cb) { m_OnPublished = std::move(cb); }
        void SetOnOpenInAnimationStudioCallback(std::function<void(const std::filesystem::path&)> cb) {
            m_OnOpenInAnimationStudio = std::move(cb);
        }

    private:
        void RenderWorkspaceContents();

    private:
        bool m_IsOpen = false;
        Scene* m_HostScene = nullptr;
        const SceneSerializerContext* m_SerializerContext = nullptr;

        RigGraphEditorDocument m_Document;
        std::filesystem::path m_FilePath;
        SkeletalPreviewViewport m_PreviewViewport;

        std::string m_StatusMessage;
        bool m_StatusIsError = false;
        uint64_t m_BackgroundTickCount = 0;

        std::function<void(const std::filesystem::path&)> m_OnPublished;
        std::function<void(const std::filesystem::path&)> m_OnOpenInAnimationStudio;
    };

} // namespace Kite
