#include "AnimationStudioInternal.hpp"
#include <Kite/RetargetToolPanel.hpp>

namespace Kite {
using namespace Kite::AnimationStudioInternal;

    RetargetToolPanel::RetargetToolPanel() {
        m_Document.NewProfile("NewRetargetProfile");
        m_SourceViewport.SetSourceTint(true);
    }

    RetargetToolPanel::~RetargetToolPanel() {
        Shutdown();
    }

    void RetargetToolPanel::InitRHI(ImGuiLayer* imguiLayer) {
        m_SourceViewport.InitRHI(imguiLayer, "RetargetSourcePreview");
        m_TargetViewport.InitRHI(imguiLayer, "RetargetTargetPreview");
    }

    void RetargetToolPanel::SetSceneContext(Scene* scene, const SceneSerializerContext* serializerContext) {
        m_HostScene = scene;
        m_SerializerContext = serializerContext;
    }

    void RetargetToolPanel::SetSceneRenderSettings(const SceneRenderSettings& settings) {
        m_SourceViewport.SetSceneRenderSettings(settings);
        m_TargetViewport.SetSceneRenderSettings(settings);
    }

    void RetargetToolPanel::Shutdown() {
        m_SourceViewport.Shutdown();
        m_TargetViewport.Shutdown();
    }

    void RetargetToolPanel::TickBackground() {
        ++m_BackgroundTickCount;
        // Release secondary offscreen preview targets when Retarget tab is inactive.
        if (m_SourceViewport.IsAllocated()) {
            m_SourceViewport.ReleaseResources();
        }
        if (m_TargetViewport.IsAllocated()) {
            m_TargetViewport.ReleaseResources();
        }
    }

    void RetargetToolPanel::NewProfile(const std::string& name) {
        m_Document.NewProfile(name.empty() ? "NewRetargetProfile" : name);
        m_Step = RetargetWizardStep::SourceAndTarget;
        m_StatusMessage.clear();
        m_StatusIsError = false;
    }

    void RetargetToolPanel::SetTargetSkeletonPath(const std::filesystem::path& skelPath) {
        m_TargetSkeletonHint = skelPath;
    }

    bool RetargetToolPanel::OpenAsset(const std::filesystem::path& path, std::string* outError) {
        if (outError) outError->clear();
        const std::filesystem::path resolved = path.is_absolute() ? path : FileSystem::ResolveAssetPath(path);
        const std::string resolvedStr = PathToUtf8(resolved);
        const AssetKind kind = AssetDSL::PeekAssetKindFromFile(resolvedStr);
        if (kind != AssetKind::AnimationRetargetProfile) {
            const std::string err = "Retarget Tool expects an AnimationRetargetProfile asset: " + resolvedStr;
            if (outError) *outError = err;
            m_StatusMessage = err;
            m_StatusIsError = true;
            return false;
        }

        std::string err;
        RetargetEditorDocument candidate;
        if (candidate.OpenProfile(resolvedStr, &err) != LifecycleResult::Executed) {
            if (outError) *outError = err;
            m_StatusMessage = err.empty() ? "Failed loading Retarget Profile" : err;
            m_StatusIsError = true;
            return false;
        }

        m_Document = std::move(candidate);
        m_Step = RetargetWizardStep::SourceAndTarget;
        m_StatusMessage = "Opened Retarget Profile: " + m_Document.GetDefinition().Name;
        m_StatusIsError = false;
        return true;
    }

    std::optional<std::filesystem::path> RetargetToolPanel::GetCurrentPath() const {
        if (m_Document.GetFilePath().empty()) return std::nullopt;
        return PathFromUtf8(m_Document.GetFilePath());
    }

    std::string RetargetToolPanel::GetWorkspaceTitle() const {
        if (!m_Document.GetDefinition().Name.empty()) {
            return m_Document.GetDefinition().Name;
        }
        if (!m_Document.GetFilePath().empty()) {
            return PathToUtf8(PathFromUtf8(m_Document.GetFilePath()).stem());
        }
        return "Retarget Tool";
    }

    bool RetargetToolPanel::SaveDocument(std::string* outError) {
        std::string err;
        if (!m_Document.Save(&err)) {
            if (outError) *outError = err;
            m_StatusMessage = err.empty() ? "Failed saving Retarget Profile" : err;
            m_StatusIsError = true;
            return false;
        }
        const auto p = GetCurrentPath();
        if (p && m_OnPublished) m_OnPublished(*p);
        m_StatusMessage = "Saved Retarget Profile: " + m_Document.GetDefinition().Name;
        m_StatusIsError = false;
        return true;
    }

    bool RetargetToolPanel::SaveDocumentAs(const std::filesystem::path& path, std::string* outError) {
        std::string err;
        if (!m_Document.SaveAs(PathToUtf8(path), &err)) {
            if (outError) *outError = err;
            m_StatusMessage = err.empty() ? "Failed saving Retarget Profile" : err;
            m_StatusIsError = true;
            return false;
        }
        AssetManager::GetOrCreateMetadata(path);
        if (m_OnPublished) m_OnPublished(path);
        m_StatusMessage = "Saved Retarget Profile: " + PathToUtf8(path.filename());
        m_StatusIsError = false;
        return true;
    }

    bool RetargetToolPanel::DiscardChanges(std::string* outError) {
        if (m_Document.GetFilePath().empty()) {
            NewProfile("NewRetargetProfile");
            return true;
        }
        return OpenAsset(PathFromUtf8(m_Document.GetFilePath()), outError);
    }

    void RetargetToolPanel::RelocateCleanDocument(const std::filesystem::path& newPath) {
        if (IsDirty() || newPath.empty()) return;
        std::error_code ec;
        if (std::filesystem::exists(newPath, ec) && !ec) {
            m_Document.OpenProfile(PathToUtf8(newPath));
        }
    }

    void RetargetToolPanel::RenderWorkspaceContents() {
        const ImVec2 avail = ImGui::GetContentRegionAvail();
        const ImVec2 panePos = ImGui::GetCursorScreenPos();
        DrawStudioPaneShell(ImGui::GetWindowDrawList(), panePos,
                            ImVec2(panePos.x + avail.x, panePos.y + avail.y), 38.0f);

        ImFont* boldFont = ImGuiLayer::GetBoldFont() ? ImGuiLayer::GetBoldFont() : ImGui::GetFont();
        const std::string title = GetWorkspaceTitle() + (IsDirty() ? "*" : "");
        ImGui::GetWindowDrawList()->AddText(
            boldFont, ImGui::GetFontSize(),
            ImVec2(panePos.x + 14.0f, panePos.y + 10.0f),
            EditorTheme::ToU32(EditorTheme::TextPrimary),
            title.c_str());

        ImGui::SetCursorPos(ImVec2(14.0f, 52.0f));
        EditorWidgets::DrawEmptyState(
            EditorIconId::ResetView,
            m_Document.GetFilePath().empty() ? "Retarget Tool (3-Step Wizard)" : m_Document.GetDefinition().Name.c_str(),
            "Dual synced Source/Target viewports, Auto-Map & Batch Bake migrate here in M58 Wave 4 (M58-D0.1..M58-D1.2).");
    }

    void RetargetToolPanel::RenderWorkspaceView(const ImVec2& pos, const ImVec2& size, std::string_view windowID) {
        m_IsOpen = true;
        std::string title = "##RetargetToolWorkspace";
        if (!windowID.empty()) {
            title.push_back('_');
            title.append(windowID);
        }
        ImGui::SetNextWindowPos(pos);
        ImGui::SetNextWindowSize(ImVec2(std::max(1.0f, size.x), std::max(1.0f, size.y)));
        if (const ImGuiViewport* mainVp = ImGui::GetMainViewport()) {
            ImGui::SetNextWindowViewport(mainVp->ID);
        }
        const ImGuiWindowFlags flags =
            ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
            ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoBringToFrontOnFocus |
            ImGuiWindowFlags_NoSavedSettings;

        ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(8.0f, 6.0f));
        ImGui::PushStyleColor(ImGuiCol_WindowBg, EditorTheme::BgVoid);
        if (ImGui::Begin(title.c_str(), nullptr, flags)) {
            RenderWorkspaceContents();
        }
        ImGui::End();
        ImGui::PopStyleColor();
        ImGui::PopStyleVar(3);
    }

} // namespace Kite
