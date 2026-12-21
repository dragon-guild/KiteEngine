#include "AnimationStudioInternal.hpp"
#include <Kite/ControlRigStudioPanel.hpp>

namespace Kite {
using namespace Kite::AnimationStudioInternal;

    ControlRigStudioPanel::ControlRigStudioPanel() {
        m_Document.NewDocument("NewControlRig");
    }

    ControlRigStudioPanel::~ControlRigStudioPanel() {
        Shutdown();
    }

    void ControlRigStudioPanel::InitRHI(ImGuiLayer* imguiLayer) {
        m_PreviewViewport.InitRHI(imguiLayer, "ControlRigStudioPreview");
    }

    void ControlRigStudioPanel::SetSceneContext(Scene* scene, const SceneSerializerContext* serializerContext) {
        m_HostScene = scene;
        m_SerializerContext = serializerContext;
    }

    void ControlRigStudioPanel::SetSceneRenderSettings(const SceneRenderSettings& settings) {
        m_PreviewViewport.SetSceneRenderSettings(settings);
    }

    void ControlRigStudioPanel::Shutdown() {
        m_PreviewViewport.Shutdown();
    }

    void ControlRigStudioPanel::TickBackground() {
        ++m_BackgroundTickCount;
        if (m_PreviewViewport.IsAllocated()) {
            m_PreviewViewport.ReleaseResources();
        }
    }

    void ControlRigStudioPanel::NewDocument(const std::string& name) {
        m_Document.NewDocument(name.empty() ? "NewControlRig" : name);
        m_FilePath.clear();
        m_StatusMessage.clear();
        m_StatusIsError = false;
    }

    bool ControlRigStudioPanel::OpenAsset(const std::filesystem::path& path, std::string* outError) {
        if (outError) outError->clear();
        const std::filesystem::path resolved = path.is_absolute() ? path : FileSystem::ResolveAssetPath(path);
        const std::string resolvedStr = PathToUtf8(resolved);
        const AssetKind kind = AssetDSL::PeekAssetKindFromFile(resolvedStr);
        if (kind != AssetKind::AnimationRigGraph) {
            const std::string err = "Control Rig Studio expects an AnimationRigGraph asset: " + resolvedStr;
            if (outError) *outError = err;
            m_StatusMessage = err;
            m_StatusIsError = true;
            return false;
        }

        RigGraphDefinition def;
        std::string err;
        if (!AnimationAssetCodec::LoadRigGraph(resolvedStr, def, &err)) {
            if (outError) *outError = err;
            m_StatusMessage = err.empty() ? "Failed loading RigGraph" : err;
            m_StatusIsError = true;
            return false;
        }

        m_Document.LoadDefinition(std::move(def), resolvedStr);
        m_FilePath = resolved;
        m_StatusMessage = "Opened Control Rig: " + m_Document.GetDefinition().Name;
        m_StatusIsError = false;
        return true;
    }

    std::optional<std::filesystem::path> ControlRigStudioPanel::GetCurrentPath() const {
        if (m_FilePath.empty()) return std::nullopt;
        return m_FilePath;
    }

    std::string ControlRigStudioPanel::GetWorkspaceTitle() const {
        if (!m_Document.GetDefinition().Name.empty()) {
            return m_Document.GetDefinition().Name;
        }
        if (!m_FilePath.empty()) {
            return PathToUtf8(m_FilePath.stem());
        }
        return "Control Rig Studio";
    }

    bool ControlRigStudioPanel::SaveDocument(std::string* outError) {
        if (m_FilePath.empty()) {
            const std::string msg = "No file path assigned to Control Rig document; use Save As.";
            if (outError) *outError = msg;
            m_StatusMessage = msg;
            m_StatusIsError = true;
            return false;
        }
        return SaveDocumentAs(m_FilePath, outError);
    }

    bool ControlRigStudioPanel::SaveDocumentAs(const std::filesystem::path& path, std::string* outError) {
        std::string err;
        if (!AnimationAssetCodec::SaveRigGraph(PathToUtf8(path), m_Document.GetDefinition(), &err)) {
            if (outError) *outError = err;
            m_StatusMessage = err.empty() ? "Failed saving Control Rig" : err;
            m_StatusIsError = true;
            return false;
        }
        m_FilePath = path;
        m_Document.MarkSaved(PathToUtf8(path));
        AssetManager::GetOrCreateMetadata(path);
        if (m_OnPublished) m_OnPublished(path);
        m_StatusMessage = "Saved Control Rig: " + m_Document.GetDefinition().Name;
        m_StatusIsError = false;
        return true;
    }

    bool ControlRigStudioPanel::DiscardChanges(std::string* outError) {
        if (m_FilePath.empty()) {
            NewDocument("NewControlRig");
            return true;
        }
        return OpenAsset(m_FilePath, outError);
    }

    void ControlRigStudioPanel::RelocateCleanDocument(const std::filesystem::path& newPath) {
        if (IsDirty() || newPath.empty()) return;
        m_FilePath = newPath;
        m_Document.MarkSaved(PathToUtf8(newPath));
    }

    void ControlRigStudioPanel::RenderWorkspaceContents() {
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
            EditorIconId::Joint,
            m_FilePath.empty() ? "Control Rig Studio" : m_Document.GetDefinition().Name.c_str(),
            "Full Control Rig 2.0 4-pane authoring migrates here in M58 Wave 3 (M58-C0.1..M58-C1.2).");
    }

    void ControlRigStudioPanel::RenderWorkspaceView(const ImVec2& pos, const ImVec2& size, std::string_view windowID) {
        m_IsOpen = true;
        std::string title = "##ControlRigStudioWorkspace";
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
