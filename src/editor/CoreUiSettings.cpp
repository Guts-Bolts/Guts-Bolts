#include "CoreUiSettings.h"
#include "PropGrid.h"
#include "../game/CoreTheme.h"
#include "../scene/CoreUiStyle.h"

#include <imgui.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <utility>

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

// The "Theme's" button after a setting the game changed: puts the theme's own value back.
bool themesButton(const char* id) {
    if (PG::filtering()) return false;
    ImGui::SameLine();
    ImGui::PushID(id);
    const bool hit = ImGui::SmallButton("Theme's");
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Use the theme's own setting again.");
    ImGui::PopID();
    return hit;
}

// What Studio calls each setting (the script name is in the tooltip).
const char* studioName(const char* lua) {
    static const std::pair<const char*, const char*> kNames[] = {
        {"AccentColor", "Accent"}, {"PanelColor", "Panel"}, {"TextColor", "Text"},
        {"TitleColor", "Titles"}, {"SubtextColor", "Small text"}, {"BorderColor", "Edges"},
        {"HealthColor", "Health"}, {"HealthMidColor", "Half health"}, {"LowHealthColor", "Low health"},
        {"PanelTransparency", "Panel see-through"}, {"CornerRadius", "Corner roundness"}, {"BorderThickness", "Edge thickness"},
        {"TextScale", "UI text size"}, {"BoldText", "Bold UI text"}, {"UppercaseTitles", "CAPITAL titles"},
        {"Shadows", "Box shadows"}, {"Glow", "Glowing edges"}, {"StripedRows", "Striped rows"},
        {"AutoScale", "Grow on big screens"}, {"Animations", "Animations"}, {"EdgeMargin", "Gap from edge"},
        {"HealthBarPosition", "Health bar place"}, {"ShowHealthNumbers", "Health numbers"}, {"HealthBarWidth", "Health bar width"},
        {"HealthIcon", "Heart icon"}, {"LowHealthWarning", "Low health pulse"},
        {"PlayerListPosition", "Player list place"}, {"PlayerListMaxRows", "Player list rows"}, {"PlayerListWidth", "Player list width"},
        {"ShowPlayerCount", "Player count"}, {"ShowColumnNames", "Stat names"}, {"ShowBadges", "Badges by names"},
        {"PlayerListOpen", "Open at start"},
        {"HotbarPosition", "Hotbar place"}, {"HotbarSize", "Hotbar size"}, {"ShowHotbarNumbers", "Key numbers"},
        {"ShowToolNames", "Tool names"},
        {"MessagePosition", "Message place"}, {"MessageScale", "Message size"}, {"ShowDeathScreen", "\"You died!\" box"},
        {"DeathText", "Death words"},
        {"ChatPosition", "Chat place"}, {"ChatSize", "Chat size"}, {"ChatFadeWhenIdle", "Fade when idle"}};
    for (const auto& [l, n] : kNames) if (!std::strcmp(l, lua)) return n;
    return lua;
}

// One setting's row, whatever kind it is.
bool row(CoreUiStyle& ui, const CoreTheme::Look& look, const char* lua) {
    const CoreTheme::Field* f = CoreTheme::field(lua);
    if (!f) return false;
    using F = CoreTheme::Field;
    const char* label = studioName(lua);
    bool changed = false;
    auto tip = [&] {
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s\nScripts: StarterGui:SetCore(\"CoreUiStyle\", { %s = ... })", f->help, f->lua);
    };
    switch (f->kind) {
    case F::Color: {
        std::optional<glm::vec3>& c = ui.*f->color;
        glm::vec3 v = c ? *c : f->lookColor(look);
        if (PG::ColorEdit3(label, &v.x, ImGuiColorEditFlags_NoInputs)) { c = v; changed = true; }
        tip();
        if (c && themesButton(lua)) { c.reset(); changed = true; }
        break;
    }
    case F::Number: {
        float& n = ui.*f->number;
        float v = f->themeDefault && n < 0.0f && f->lookNumber ? f->lookNumber(look) : n;
        const bool times = !f->themeDefault && f->lo < 1.0f && f->hi > 1.0f;   // (sizes: "1.20x")
        const char* fmt = times ? "%.2fx" : f->hi <= 1.0f ? "%.2f" : "%.0f px";
        if (PG::SliderFloat(label, &v, f->lo, f->hi, fmt)) { n = v; changed = true; }
        tip();
        if (f->themeDefault && n >= 0.0f && themesButton(lua)) { n = -1.0f; changed = true; }
        break;
    }
    case F::Integer: {
        int& n = ui.*f->integer;
        if (PG::SliderInt(label, &n, (int)f->lo, std::min(40, (int)f->hi), n ? "%d" : "all")) changed = true;
        tip();
        break;
    }
    case F::Tri: {
        int& n = ui.*f->integer;
        bool v = n >= 0 ? n != 0 : f->lookTri(look);
        if (PG::Checkbox(label, &v)) { n = v ? 1 : 0; changed = true; }
        tip();
        if (n >= 0 && themesButton(lua)) { n = -1; changed = true; }
        break;
    }
    case F::Toggle:
        if (PG::Checkbox(label, &(ui.*f->toggle))) changed = true;
        tip();
        break;
    case F::Choice: {
        std::string& w = ui.*f->word;
        int cur = 0;
        for (int i = 0; i < f->choiceCount; ++i) if (w == f->choices[i]) cur = i;
        if (PG::Combo(label, &cur, f->choices, f->choiceCount)) { w = f->choices[cur]; changed = true; }
        tip();
        break;
    }
    case F::Text: {
        std::string& w = ui.*f->word;
        char buf[96];
        std::snprintf(buf, sizeof(buf), "%s", w.c_str());
        if (PG::InputTextWithHint(label, "You died!", buf, sizeof(buf))) { w = buf; changed = true; }
        tip();
        break;
    }
    }
    return changed;
}

// A group of settings that folds away (every row shows while searching).
bool section(const char* label, bool open = false) {
    if (PG::filtering()) return true;
    return ImGui::TreeNodeEx(label, ImGuiTreeNodeFlags_SpanAvailWidth | (open ? ImGuiTreeNodeFlags_DefaultOpen : 0));
}
void endSection() {
    if (!PG::filtering()) ImGui::TreePop();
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
        ImGui::TextWrapped("How the health bar, player list, hotbar, chat and messages look. Pick a theme, "
                           "then change any bit of it below.");
        ImGui::PopStyleColor();
        changed |= themeCards(ui, ImGui::GetContentRegionAvail().x);
    } else {
        changed |= row(ui, look, "Theme");
    }
    auto rows = [&](std::initializer_list<const char*> names) { for (const char* n : names) changed |= row(ui, look, n); };
    if (section("Colours", true)) {
        rows({"AccentColor", "PanelColor", "TextColor", "TitleColor", "SubtextColor", "BorderColor",
              "HealthColor", "HealthMidColor", "LowHealthColor"});
        endSection();
    }
    if (section("Boxes and words", true)) {
        rows({"PanelTransparency", "CornerRadius", "BorderThickness", "TextScale", "BoldText", "UppercaseTitles",
              "Shadows", "Glow", "StripedRows", "AutoScale", "Animations", "EdgeMargin"});
        endSection();
    }
    if (section("Health bar")) {
        rows({"HealthBarPosition", "ShowHealthNumbers", "HealthBarWidth", "HealthIcon", "LowHealthWarning"});
        endSection();
    }
    if (section("Player list")) {
        rows({"PlayerListPosition", "PlayerListMaxRows", "PlayerListWidth", "ShowPlayerCount", "ShowColumnNames",
              "ShowBadges", "PlayerListOpen"});
        endSection();
    }
    if (section("Hotbar")) {
        rows({"HotbarPosition", "HotbarSize", "ShowHotbarNumbers", "ShowToolNames"});
        endSection();
    }
    if (section("Messages and death")) {
        rows({"MessagePosition", "MessageScale", "ShowDeathScreen", "DeathText"});
        endSection();
    }
    if (section("Chat box")) {
        rows({"ChatPosition", "ChatSize", "ChatFadeWhenIdle"});
        endSection();
    }
    if (PG::Button("Theme's colours and sizes")) { CoreTheme::resetLook(ui); changed = true; }
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Put the colours, sizes and on/off switches back to the theme's (keeps places).");
    if (!PG::filtering()) ImGui::SameLine();
    if (PG::Button("Default UI look")) { ui = CoreUiStyle{}; changed = true; }
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Everything back to how a new game starts.");
    return changed;
}

}  // namespace CoreUiSettings
