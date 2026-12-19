#include <Kite/EditorActivityRail.hpp>
#include <Kite/EditorTheme.hpp>
#include <imgui.h>

#include <cstdio>
#include <vector>

namespace {
    int g_Failures = 0;

    void Check(bool cond, const char* msg) {
        if (!cond) {
            std::fprintf(stderr, "[FAIL] %s\n", msg);
            ++g_Failures;
        }
    }
} // namespace

int main() {
    IMGUI_CHECKVERSION();
    ImGuiContext* ctx = ImGui::CreateContext();
    Check(ctx != nullptr, "ImGui::CreateContext succeeded");

    ImGuiIO& io = ImGui::GetIO();
    io.DisplaySize = ImVec2(1280.0f, 720.0f);
    io.DeltaTime = 1.0f / 60.0f;
    unsigned char* fontPixels = nullptr;
    int fontW = 0;
    int fontH = 0;
    io.Fonts->GetTexDataAsRGBA32(&fontPixels, &fontW, &fontH);
    io.Fonts->SetTexID(static_cast<ImTextureID>(1));
    Kite::EditorTheme::ApplyObsidianTheme(ImGui::GetStyle(), 1.0f);

    std::vector<Kite::ActivityRailItem> items;
    items.push_back({ "scene", "Scene", "Scene Workspace", "", Kite::EditorIconId::Select, "", true, false, false, false });
    items.push_back({ "material", "Material", "Material Graph Studio", "", Kite::EditorIconId::Material, "", false, false, false, false });
    items.push_back({ "animation", "Animation", "Animation Studio", "", Kite::EditorIconId::Animation, "", false, false, false, false });
    items.push_back({ "plugin:terrain", "Terrain", "Terrain Sculpt Mode (Play Disabled)", "", Kite::EditorIconId::Globe, "terrain", false, true, true, true });

    ImGui::NewFrame();
    const auto res = Kite::DrawActivityRail("##TestActivityRail", ImVec2(0.0f, 36.0f), 600.0f, items);
    ImGui::Render();

    Check(res.RailWidth == Kite::EditorTheme::ActivityRailW, "ActivityRail returns ActivityRailW");
    Check(res.ClickedId.empty(), "No spurious click on idle ActivityRail frame");
    Check(ImGui::GetDrawData() != nullptr && ImGui::GetDrawData()->Valid, "ImGui draw data valid for ActivityRail");

    // Empty item list should collapse rail width to 0
    ImGui::NewFrame();
    const auto emptyRes = Kite::DrawActivityRail("##EmptyRail", ImVec2(0.0f, 36.0f), 600.0f, {});
    ImGui::Render();
    Check(emptyRes.RailWidth == 0.0f, "Empty ActivityRail collapses to 0 width");

    ImGui::DestroyContext(ctx);
    if (g_Failures == 0) {
        std::printf("[PASS] KiteM56WorkspaceChromeTests\n");
        return 0;
    }
    return 1;
}
