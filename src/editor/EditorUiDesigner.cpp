// Studio's UI Designer (Window > UI Designer...): build game UI by dragging. The game's
// screen is shown at a real device size (phone, tablet, computer...). Drag a Frame,
// label or button from the left onto it, drag things to move them (they snap to the
// screen's edges and middle and line up with each other), pull the 8 blue handles to
// resize (Shift keeps the shape), arrow keys nudge (Shift = 10 pixels). "Fit every
// screen" turns pixels into scale so it looks the same on a phone and a big screen.
// The maths is in game/GuiDesign.h (tested by UiDesignerTests).
#include "Editor.h"
#include "../game/GameGui.h"
#include "../game/GuiDesign.h"
#include "../game/Hud.h"
#include "CoreUiSettings.h"
#include "../scene/Scene.h"

#include <imgui.h>
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace {

struct Device { const char* name; float w, h; };
const Device kDevices[] = {
    {"Phone (sideways)", 844, 390},
    {"Phone (upright)", 390, 844},
    {"Tablet", 1024, 768},
    {"Computer", 1280, 720},
    {"Big screen", 1920, 1080},
};
const int kDeviceCount = (int)(sizeof(kDevices) / sizeof(kDevices[0]));

// "Built-in UI": show the engine's own health bar, player list and hotbar on the screen (in
// the game's theme), and warn when the game's own boxes sit under them.
bool g_showBuiltIn = true;

const char* const kPalette[] = {"Frame", "TextLabel", "TextButton", "TextBox", "ImageLabel", "ImageButton", "ScrollingFrame"};
const char* const kPaletteNice[] = {"Frame (box)", "Text label", "Button", "Typing box", "Picture", "Picture button", "Scrolling box"};

GuiDesign::Box boxOf(ImVec2 a, ImVec2 b) { return {a.x, a.y, b.x, b.y}; }

}  // namespace

void Editor::renderUiDesigner() {
    if (!m_showUiDesigner) return;
    {   // big enough for a sideways phone, the palette and the settings (but never bigger than Studio)
        const ImVec2 room = ImGui::GetMainViewport()->Size;
        ImGui::SetNextWindowSize(ImVec2(std::min(1360.0f, room.x - 40.0f), std::min(680.0f, room.y - 60.0f)), ImGuiCond_FirstUseEver);
    }
    if (!ImGui::Begin("UI Designer", &m_showUiDesigner)) { ImGui::End(); return; }

    // --- Top bar ---
    ImGui::SetNextItemWidth(170);
    if (ImGui::BeginCombo("Screen", kDevices[m_uiDevice].name)) {
        for (int i = 0; i < kDeviceCount; ++i)
            if (ImGui::Selectable(kDevices[i].name, i == m_uiDevice)) m_uiDevice = i;
        ImGui::EndCombo();
    }
    ImGui::SameLine();
    ImGui::Checkbox("Snap", &m_uiSnap);
    ImGui::SameLine();
    ImGui::Checkbox("Built-in UI", &g_showBuiltIn);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Show the engine's own health bar, player list and hotbar (in this game's UI theme),\n"
                          "so you can see where they go on each screen. Change their look on the right.");
    ImGui::SameLine();
    ImGui::TextDisabled("(%d x %d)  Drag things in from the left. Shift keeps the shape, arrows nudge.",
                        (int)kDevices[m_uiDevice].w, (int)kDevices[m_uiDevice].h);

    const Device& dev = kDevices[m_uiDevice];
    SceneNode* sel = m_scene->selected();
    if (sel && !sel->isGuiObject()) sel = nullptr;

    // --- Left: things to add ---
    ImGui::BeginChild("##uipalette", ImVec2(150, 0), ImGuiChildFlags_Borders);
    ImGui::TextDisabled("Drag onto the screen");
    for (int i = 0; i < (int)(sizeof(kPalette) / sizeof(kPalette[0])); ++i) {
        ImGui::Button(kPaletteNice[i], ImVec2(-1, 0));
        if (ImGui::BeginDragDropSource(ImGuiDragDropFlags_None)) {
            ImGui::SetDragDropPayload("GB_UI_NEW", &i, sizeof(int));
            ImGui::Text("%s", kPaletteNice[i]);
            ImGui::EndDragDropSource();
        } else if (ImGui::IsItemDeactivated() && ImGui::IsItemHovered()) {
            // A plain click: add it in the middle of whatever is picked.
            insertObject(kPalette[i], sel);
        }
    }
    ImGui::EndChild();
    ImGui::SameLine();

    // --- Middle: the screen ---
    const float sideW = sel ? 230.0f : 300.0f;   // (wider for the built-in UI look's settings)
    ImGui::BeginChild("##uicanvas", ImVec2(-sideW, 0), ImGuiChildFlags_Borders, ImGuiWindowFlags_HorizontalScrollbar);
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    const ImVec2 cmin(std::floor(origin.x + 8), std::floor(origin.y + 8));
    const ImVec2 cmax(cmin.x + dev.w, cmin.y + dev.h);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(cmin, cmax, IM_COL32(58, 64, 74, 255));   // stands in for the 3D world
    for (float x = cmin.x; x < cmax.x; x += 40) dl->AddLine(ImVec2(x, cmin.y), ImVec2(x, cmax.y), IM_COL32(255, 255, 255, 10));
    for (float y = cmin.y; y < cmax.y; y += 40) dl->AddLine(ImVec2(cmin.x, y), ImVec2(cmax.x, y), IM_COL32(255, 255, 255, 10));
    dl->PushClipRect(cmin, cmax, true);
    GameGui::draw(dl, cmin, cmax, *m_scene, nullptr, 0);
    Hud::PreviewBoxes builtIn;
    if (g_showBuiltIn) builtIn = Hud::drawBuiltInPreview(dl, cmin, cmax, m_scene->world().coreUi, m_scene->world().playerList);
    dl->PopClipRect();
    // The game's own boxes (straight under a ScreenGui) that the built-in UI would cover: red outlines.
    int under = 0;
    if (g_showBuiltIn) {
        m_scene->forEach([&](SceneNode* n) {
            if (!n->isGuiObject() || (n->parent && n->parent->isGuiObject())) return;
            ImVec2 a, b;
            if (!GameGui::rectOf(*m_scene, cmin, cmax, n, a, b)) return;
            const CoreTheme::Rect r{a.x, a.y, b.x, b.y};
            if (!r.overlaps(builtIn.health) && !r.overlaps(builtIn.list) && !r.overlaps(builtIn.hotbar)) return;
            ++under;
            dl->AddRect(ImVec2(a.x - 1, a.y - 1), ImVec2(b.x + 1, b.y + 1), IM_COL32(255, 70, 70, 230), 0.0f, 0, 2.0f);
        });
    }
    dl->AddRect(ImVec2(cmin.x - 1, cmin.y - 1), ImVec2(cmax.x + 1, cmax.y + 1), IM_COL32(255, 255, 255, 120));

    // The whole screen is one button, so a drag is one undo step.
    ImGui::SetCursorScreenPos(cmin);
    ImGui::InvisibleButton("##uiscreen", ImVec2(dev.w, dev.h));
    const bool hovered = ImGui::IsItemHovered();
    const bool active = ImGui::IsItemActive();
    const ImVec2 mp = ImGui::GetMousePos();
    ImGui::Dummy(ImVec2(0, 8));
    if (under > 0)
        ImGui::TextColored(ImVec4(1.0f, 0.45f, 0.45f, 1.0f),
                           under == 1 ? "1 of your boxes (red) sits under the built-in UI. Move it, or move the player list / health bar on the right."
                                      : "%d of your boxes (red) sit under the built-in UI. Move them, or move the player list / health bar on the right.", under);

    const GuiDesign::Box screenBox = boxOf(cmin, cmax);
    auto parentBox = [&](SceneNode* n) {
        ImVec2 a, b;
        if (n && n->parent && n->parent->isGuiObject() && GameGui::rectOf(*m_scene, cmin, cmax, n->parent, a, b)) return boxOf(a, b);
        return screenBox;
    };
    auto siblingBoxes = [&](SceneNode* n) {
        std::vector<GuiDesign::Box> out;
        if (!n || !n->parent) return out;
        for (auto& c : n->parent->children) {
            if (c.get() == n || !c->isGuiObject()) continue;
            ImVec2 a, b;
            if (GameGui::rectOf(*m_scene, cmin, cmax, c.get(), a, b)) out.push_back(boxOf(a, b));
        }
        return out;
    };

    // Dropping something new from the left.
    if (ImGui::BeginDragDropTarget()) {
        if (const ImGuiPayload* p = ImGui::AcceptDragDropPayload("GB_UI_NEW")) {
            const int i = *(const int*)p->Data;
            SceneNode* into = GameGui::pick(*m_scene, cmin, cmax, mp);
            if (into && into->gui.type != GuiType::Frame && into->gui.type != GuiType::ScrollingFrame) into = into->parent;
            if (into && !into->isGui()) into = nullptr;
            insertObject(kPalette[i], into);
            SceneNode* n = m_scene->selected();
            ImVec2 a, b;
            if (n && n->isGuiObject() && GameGui::rectOf(*m_scene, cmin, cmax, n, a, b)) {
                GuiDesign::Box from = boxOf(a, b), to = from;
                const float dx = mp.x - (a.x + b.x) * 0.5f, dy = mp.y - (a.y + b.y) * 0.5f;
                to.x0 += dx; to.x1 += dx; to.y0 += dy; to.y1 += dy;
                const GuiDesign::Box pb = parentBox(n);
                GuiDesign::place(n->gui.pos, n->gui.size, n->gui.anchor, from, to, pb.w(), pb.h());
            }
        }
        ImGui::EndDragDropTarget();
    }

    // Picking, moving and resizing.
    std::vector<GuiDesign::Guide> guides;
    if (m_uiDrag && active) {
        SceneNode* g = m_scene->findById(m_uiDragId);
        if (g && g->isGuiObject()) {
            const float dx = mp.x - m_uiDragFrom[0], dy = mp.y - m_uiDragFrom[1];
            const GuiDesign::Box pb = parentBox(g);
            const std::vector<GuiDesign::Box> others = siblingBoxes(g);
            const float th = m_uiSnap && !ImGui::GetIO().KeyAlt ? 6.0f : 0.0f;   // Alt = no snapping
            GuiDesign::Snapped s;
            if (m_uiDrag == 1) {
                GuiDesign::Box b = m_uiDragBox;
                b.x0 += dx; b.x1 += dx; b.y0 += dy; b.y1 += dy;
                s = GuiDesign::snapMove(b, pb, others, th);
            } else {
                s = GuiDesign::resize(m_uiDragBox, m_uiHandle, dx, dy, pb, others, th, ImGui::GetIO().KeyShift);
            }
            g->gui.pos = m_uiDragPos;
            g->gui.size = m_uiDragSize;
            GuiDesign::place(g->gui.pos, g->gui.size, g->gui.anchor, m_uiDragBox, s.box, pb.w(), pb.h());
            guides = s.guides;
        }
    } else {
        m_uiDrag = 0;
        if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
            ImVec2 a, b;
            int handle = -1;
            if (sel && GameGui::rectOf(*m_scene, cmin, cmax, sel, a, b)) handle = GuiDesign::handleAt(boxOf(a, b), mp.x, mp.y, 6.0f);
            SceneNode* hit = handle >= 0 ? sel : GameGui::pick(*m_scene, cmin, cmax, mp);
            if (hit) {
                m_scene->select(hit);
                if (GameGui::rectOf(*m_scene, cmin, cmax, hit, a, b)) {
                    m_uiDrag = handle >= 0 ? 2 : 1;
                    m_uiHandle = handle;
                    m_uiDragId = hit->id;
                    m_uiDragFrom[0] = mp.x; m_uiDragFrom[1] = mp.y;
                    m_uiDragBox = boxOf(a, b);
                    m_uiDragPos = hit->gui.pos;
                    m_uiDragSize = hit->gui.size;
                }
            } else {
                m_scene->deselect();
            }
            sel = m_scene->selected();
            if (sel && !sel->isGuiObject()) sel = nullptr;
        }
    }

    // Arrow keys nudge the picked one (Shift = 10 pixels).
    if (sel && !m_uiDrag && ImGui::IsWindowFocused() && !ImGui::GetIO().WantTextInput) {
        const float step = ImGui::GetIO().KeyShift ? 10.0f : 1.0f;
        float nx = 0, ny = 0;
        if (ImGui::IsKeyPressed(ImGuiKey_LeftArrow))  nx -= step;
        if (ImGui::IsKeyPressed(ImGuiKey_RightArrow)) nx += step;
        if (ImGui::IsKeyPressed(ImGuiKey_UpArrow))    ny -= step;
        if (ImGui::IsKeyPressed(ImGuiKey_DownArrow))  ny += step;
        ImVec2 a, b;
        if ((nx != 0 || ny != 0) && GameGui::rectOf(*m_scene, cmin, cmax, sel, a, b)) {
            GuiDesign::Box from = boxOf(a, b), to = from;
            to.x0 += nx; to.x1 += nx; to.y0 += ny; to.y1 += ny;
            const GuiDesign::Box pb = parentBox(sel);
            GuiDesign::place(sel->gui.pos, sel->gui.size, sel->gui.anchor, from, to, pb.w(), pb.h());
        }
    }

    // The picked one: blue outline, 8 handles, its size.
    {
        ImVec2 a, b;
        if (sel && GameGui::rectOf(*m_scene, cmin, cmax, sel, a, b)) {
            const ImU32 blue = IM_COL32(40, 150, 255, 255);
            dl->AddRect(a, b, blue, 0, 0, 2.0f);
            const GuiDesign::Box bx = boxOf(a, b);
            for (int h = 0; h < 8; ++h) {
                float x, y;
                GuiDesign::handlePos(bx, h, x, y);
                dl->AddRectFilled(ImVec2(x - 4, y - 4), ImVec2(x + 4, y + 4), IM_COL32(255, 255, 255, 255));
                dl->AddRect(ImVec2(x - 4, y - 4), ImVec2(x + 4, y + 4), blue);
            }
            char sz[48];
            std::snprintf(sz, sizeof(sz), "%d x %d", (int)std::round(b.x - a.x), (int)std::round(b.y - a.y));
            dl->AddText(ImVec2(a.x, b.y + 6), blue, sz);
        }
        for (const GuiDesign::Guide& g : guides) {
            const ImU32 pink = IM_COL32(255, 60, 160, 255);
            if (g.vertical) dl->AddLine(ImVec2(g.at, g.from), ImVec2(g.at, g.to), pink, 1.0f);
            else            dl->AddLine(ImVec2(g.from, g.at), ImVec2(g.to, g.at), pink, 1.0f);
        }
        // Show which handle you'd grab.
        if (sel && hovered && !m_uiDrag && GameGui::rectOf(*m_scene, cmin, cmax, sel, a, b)) {
            const int h = GuiDesign::handleAt(boxOf(a, b), mp.x, mp.y, 6.0f);
            if (h == 0 || h == 4) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeNWSE);
            else if (h == 2 || h == 6) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeNESW);
            else if (h == 1 || h == 5) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeNS);
            else if (h == 3 || h == 7) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
        }
    }
    ImGui::EndChild();
    ImGui::SameLine();

    // --- Right: the picked one ---
    ImGui::BeginChild("##uiside", ImVec2(0, 0), ImGuiChildFlags_Borders);
    if (!sel) {
        ImGui::TextWrapped("Click something on the screen to change it, or drag a new one in from the left.");
        ImGui::Spacing();
        if (ImGui::CollapsingHeader("Built-in UI look", ImGuiTreeNodeFlags_DefaultOpen)) {
            CoreUiSettings::draw(m_scene->world().coreUi);
        }
    } else {
        ImGui::Text("%s", sel->name.c_str());
        ImGui::TextDisabled("%s", kGuiClassNames[(int)sel->gui.type]);
        ImGui::Separator();
        const GuiType t = sel->gui.type;
        if (t == GuiType::TextLabel || t == GuiType::TextButton || t == GuiType::TextBox) {
            char buf[512];
            std::snprintf(buf, sizeof(buf), "%s", sel->gui.text.c_str());
            ImGui::SetNextItemWidth(-1);
            if (ImGui::InputText("##uitext", buf, sizeof(buf))) sel->gui.text = buf;
            ImGui::ColorEdit3("Text colour", &sel->gui.textColor.x, ImGuiColorEditFlags_NoInputs);
            ImGui::SetNextItemWidth(-1);
            ImGui::SliderFloat("##uitextsize", &sel->gui.textSize, 6.0f, 96.0f, "Text size %.0f");
            ImGui::Checkbox("Bold", &sel->gui.bold);
            ImGui::SameLine();
            ImGui::Checkbox("Fill the box", &sel->gui.textScaled);
        }
        ImGui::ColorEdit3("Background", &sel->gui.bg.x, ImGuiColorEditFlags_NoInputs);
        ImGui::SetNextItemWidth(-1);
        ImGui::SliderFloat("##uibgt", &sel->gui.bgTransparency, 0.0f, 1.0f, "See-through %.2f");
        ImGui::Separator();

        ImVec2 a, b;
        const GuiDesign::Box pb = parentBox(sel);
        const bool scaled = sel->gui.size.xs != 0.0f || sel->gui.size.ys != 0.0f;
        ImGui::TextWrapped(scaled ? "Stretches with the screen (scale)." : "Fixed size in pixels (same on every screen).");
        if (ImGui::Button("Fit every screen", ImVec2(-1, 0))) GuiDesign::toScale(sel->gui.pos, sel->gui.size, pb.w(), pb.h());
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Same spot and size here, but it grows and shrinks with the screen,\nso it looks the same on a phone and a big screen.");
        if (ImGui::Button("Fixed pixels", ImVec2(-1, 0))) GuiDesign::toPixels(sel->gui.pos, sel->gui.size, pb.w(), pb.h());
        if (GameGui::rectOf(*m_scene, cmin, cmax, sel, a, b)) {
            auto centre = [&](bool across) {
                GuiDesign::Box from = boxOf(a, b), to = from;
                if (across) { float d = (pb.x0 + pb.x1) * 0.5f - (a.x + b.x) * 0.5f; to.x0 += d; to.x1 += d; }
                else        { float d = (pb.y0 + pb.y1) * 0.5f - (a.y + b.y) * 0.5f; to.y0 += d; to.y1 += d; }
                GuiDesign::place(sel->gui.pos, sel->gui.size, sel->gui.anchor, from, to, pb.w(), pb.h());
            };
            if (ImGui::Button("Centre across", ImVec2(-1, 0))) centre(true);
            if (ImGui::Button("Centre up and down", ImVec2(-1, 0))) centre(false);
        }
        ImGui::Separator();
        ImGui::TextDisabled("Position {%.3f, %.0f}, {%.3f, %.0f}", sel->gui.pos.xs, sel->gui.pos.xo, sel->gui.pos.ys, sel->gui.pos.yo);
        ImGui::TextDisabled("Size {%.3f, %.0f}, {%.3f, %.0f}", sel->gui.size.xs, sel->gui.size.xo, sel->gui.size.ys, sel->gui.size.yo);
    }
    ImGui::EndChild();
    ImGui::End();
}
