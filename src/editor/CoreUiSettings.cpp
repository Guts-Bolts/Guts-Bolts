#include "CoreUiSettings.h"
#include "PropGrid.h"
#include "../game/CoreTheme.h"
#include "../scene/CoreUiStyle.h"

#include <imgui.h>
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace CoreUiSettings {

namespace {
ImU32 c3(const glm::vec3& c, float a = 1.0f) { return ImGui::ColorConvertFloat4ToU32(ImVec4(c.r, c.g, c.b, a)); }
ImU32 c4(const glm::vec4& c) { return ImGui::ColorConvertFloat4ToU32(ImVec4(c.r, c.g, c.b, c.a)); }

// A tiny picture of a theme: a dark "world", a panel with a title, two rows and a health bar.
bool card(const char* theme, bool picked, float w) {
    CoreUiStyle preview;
    preview.theme = theme;
    const CoreTheme::Look l = CoreTheme::resolve(preview, 0.0f, 0.0f);
    const float h = std::floor(w * 0.72f);
    ImGui::PushID(theme);
    const ImVec2 a = ImGui::GetCursorScreenPos();
    const bool clicked = ImGui::InvisibleButton("##card", ImVec2(w, h + ImGui::GetTextLineHeight() + 4));
    const bool hover = ImGui::IsItemHovered();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 b(a.x + w, a.y + h);
    dl->AddRectFilledMultiColor(a, b, IM_COL32(92, 140, 196, 255), IM_COL32(92, 140, 196, 255), IM_COL32(70, 110, 70, 255), IM_COL32(70, 110, 70, 255));
    const float r = std::min(l.radius * 0.5f, 6.0f);
    const ImVec2 p0(a.x + w * 0.38f, a.y + h * 0.12f), p1(b.x - w * 0.06f, a.y + h * 0.66f);
    dl->AddRectFilled(p0, p1, c4(l.panel), r);
    if (l.border.a > 0.0f) dl->AddRect(p0, p1, c4(l.border), r, 0, std::max(1.0f, l.borderWidth * 0.5f));
    dl->AddRectFilled(p0, ImVec2(p1.x, p0.y + h * 0.12f), c4(l.panelHi), r, ImDrawFlags_RoundCornersTop);
    if (!l.classic) dl->AddRectFilled(ImVec2(p0.x, p0.y + h * 0.12f - 1.5f), ImVec2(p1.x, p0.y + h * 0.12f), c3(l.accent));
    dl->AddRectFilled(ImVec2(p0.x + 4, p0.y + h * 0.035f), ImVec2(p0.x + (p1.x - p0.x) * 0.55f, p0.y + h * 0.085f), c3(l.title), 1.0f);
    for (int i = 0; i < 3; ++i) {
        const float y = p0.y + h * (0.17f + i * 0.13f);
        if (i == 0 && !l.classic) dl->AddRectFilled(ImVec2(p0.x + 2, y - 2), ImVec2(p1.x - 2, y + h * 0.08f), c3(l.accent, 0.25f), 2.0f);
        dl->AddRectFilled(ImVec2(p0.x + 5, y + 1), ImVec2(p0.x + (p1.x - p0.x) * (0.6f - i * 0.08f), y + h * 0.05f), c3(l.text, 0.85f), 1.0f);
    }
    const ImVec2 h0(a.x + w * 0.06f, b.y - h * 0.2f), h1(a.x + w * 0.62f, b.y - h * 0.08f);
    dl->AddRectFilled(h0, h1, c4(l.panel), r);
    dl->AddRectFilled(ImVec2(h0.x + 2, h0.y + 2), ImVec2(h0.x + (h1.x - h0.x) * 0.7f, h1.y - 2), c3(l.healthHigh), std::max(0.0f, r - 1));
    dl->AddRect(a, b, picked ? IM_COL32(40, 150, 255, 255) : hover ? IM_COL32(255, 255, 255, 120) : IM_COL32(255, 255, 255, 30), 4.0f, 0, picked ? 3.0f : 1.0f);
    const ImVec2 ts = ImGui::CalcTextSize(theme);
    dl->AddText(ImVec2(a.x + (w - ts.x) * 0.5f, b.y + 2), picked ? IM_COL32(120, 190, 255, 255) : ImGui::GetColorU32(ImGuiCol_Text), theme);
    if (hover) ImGui::SetTooltip("%s", CoreTheme::describe(theme));
    ImGui::PopID();
    return clicked;
}

// A colour the theme gives unless the game picks its own ("Theme's" button puts it back).
bool optColor(const char* label, std::optional<glm::vec3>& c, const glm::vec3& fromTheme, const char* tip) {
    bool changed = false;
    glm::vec3 v = c ? *c : fromTheme;
    if (PG::ColorEdit3(label, &v.x, ImGuiColorEditFlags_NoInputs)) { c = v; changed = true; }
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", tip);
    if (c && !PG::filtering()) {
        ImGui::SameLine();
        ImGui::PushID(label);
        if (ImGui::SmallButton("Theme's")) { c.reset(); changed = true; }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Use the theme's own colour again.");
        ImGui::PopID();
    }
    return changed;
}
}  // namespace

bool themeCards(CoreUiStyle& ui, float width) {
    bool changed = false;
    const int perRow = width > 520 ? 6 : width > 260 ? 3 : 2;
    const float gap = 6.0f, w = std::floor((width - gap * (perRow - 1)) / perRow);
    for (int i = 0; i < CoreTheme::kThemeCount; ++i) {
        if (i % perRow) ImGui::SameLine(0, gap);
        if (card(CoreTheme::kThemes[i], ui.theme == CoreTheme::kThemes[i], w)) { ui.theme = CoreTheme::kThemes[i]; changed = true; }
    }
    return changed;
}

bool draw(CoreUiStyle& ui) {
    bool changed = false;
    const CoreTheme::Look look = CoreTheme::resolve(ui, 0.0f, 0.0f);
    if (!PG::filtering()) {
        ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
        ImGui::TextWrapped("How the health bar, player list, hotbar, chat and messages look.");
        ImGui::PopStyleColor();
        changed |= themeCards(ui, ImGui::GetContentRegionAvail().x);
    } else {
        int t = 0;
        for (int i = 0; i < CoreTheme::kThemeCount; ++i) if (ui.theme == CoreTheme::kThemes[i]) t = i;
        if (PG::Combo("UI Theme", &t, CoreTheme::kThemes, CoreTheme::kThemeCount)) { ui.theme = CoreTheme::kThemes[t]; changed = true; }
    }
    changed |= optColor("Accent colour", ui.accent, look.accent, "Highlights: your row in the player list, the picked tool, title lines.\n"
                        "Scripts: StarterGui:SetCore(\"CoreUiStyle\", { AccentColor = Color3.fromRGB(255, 200, 0) })");
    changed |= optColor("Panel colour", ui.panel, glm::vec3(look.panel), "The boxes' background.");
    changed |= optColor("UI text colour", ui.text, look.text, "Words on the boxes.");
    float see = ui.panelTransparency >= 0.0f ? ui.panelTransparency : 1.0f - look.panel.a;
    if (PG::SliderFloat("Panel see-through", &see, 0.0f, 1.0f, "%.2f")) { ui.panelTransparency = see; changed = true; }
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("0 = solid, 1 = invisible boxes (words only).");
    float corner = ui.cornerRadius >= 0.0f ? ui.cornerRadius : look.radius;
    if (PG::SliderFloat("Corner roundness", &corner, 0.0f, 30.0f, "%.0f px")) { ui.cornerRadius = corner; changed = true; }
    if (PG::SliderFloat("UI text size", &ui.textScale, 0.75f, 1.75f, "%.2fx")) changed = true;
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Bigger words (and boxes to fit). 1 = normal.\nScripts: CoreUiStyle TextScale = 1.25");
    bool bold = look.bold;
    if (PG::Checkbox("Bold UI text", &bold)) { ui.boldText = bold ? 1 : 0; changed = true; }
    if (PG::Checkbox("Grow on big screens", &ui.autoScale)) changed = true;
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("On: words and boxes get bigger on big screens, so they never look tiny.\n(The Classic theme always stays the same size.)");

    auto pick = [&](const char* label, std::string& v, const char* const* items, int n, const char* tip) {
        int cur = 0;
        for (int i = 0; i < n; ++i) if (v == items[i]) cur = i;
        if (PG::Combo(label, &cur, items, n)) { v = items[cur]; changed = true; }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", tip);
    };
    pick("Player list place", ui.playerListPosition, CoreTheme::kListPositions, 3,
         "Which corner the player list (leaderboard) sits in.\nScripts: CoreUiStyle PlayerListPosition = \"TopLeft\"");
    pick("Health bar place", ui.healthPosition, CoreTheme::kHealthPositions, 4,
         "Where the health bar goes. BottomCenter = just above the hotbar.\nScripts: CoreUiStyle HealthBarPosition = \"BottomCenter\"");
    if (PG::Checkbox("Health numbers", &ui.healthNumbers)) changed = true;
    if (PG::SliderInt("Player list rows", &ui.playerListMaxRows, 0, 40, ui.playerListMaxRows ? "%d" : "all")) changed = true;
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("How many rows show before the list scrolls (0 = all that fit).");
    if (PG::Button("Default UI look")) { ui = CoreUiStyle{}; changed = true; }
    return changed;
}

}  // namespace CoreUiSettings
