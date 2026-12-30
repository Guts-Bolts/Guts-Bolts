// Studio's ribbon (HOME / MODEL / TEST / VIEW), laid out like Roblox Studio's.
#include "Editor.h"
#include "LearnHighlight.h"
#include "../online/OnlineClient.h"
#include "panels/ScriptEditorPanel.h"
#include "Icons.h"
#include "Theme.h"
#include "panels/ViewportPanel.h"
#include "../scene/Scene.h"
#include "../scene/Physics.h"
#include "../scene/Arrange.h"
#include "../scene/EditMesh.h"
#include "Plugins.h"
#include "MultiTest.h"
#include "../core/Log.h"

#include <imgui.h>
#include <imgui_internal.h>
#include "../scene/MeshSculpt.h"
#include <algorithm>
#include <cstdio>

namespace {

const ImU32 kRibbonBg  = IM_COL32(46, 46, 46, 255);
const ImU32 kTabsBg    = IM_COL32(37, 37, 37, 255);
const ImU32 kHover     = IM_COL32(70, 70, 70, 255);
const ImU32 kActive    = IM_COL32(11, 90, 175, 255);
const ImU32 kGroupText = IM_COL32(150, 150, 150, 255);

// A big ribbon button: icon on top, label underneath.
bool bigButton(const char* label, Icons::Id icon, bool active = false, bool enabled = true, const char* tip = nullptr) {
    ImGui::PushID(label);
    ImVec2 textSize = ImGui::CalcTextSize(label);
    float w = std::max(52.0f, textSize.x + 14.0f), h = 62.0f;
    ImVec2 p = ImGui::GetCursorScreenPos();
    ImGui::BeginDisabled(!enabled);
    bool clicked = ImGui::InvisibleButton("##b", ImVec2(w, h));
    StudioLearnHighlight::mark(std::string("ribbon.") + label);
    ImGui::EndDisabled();
    bool hover = ImGui::IsItemHovered();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    if (active) dl->AddRectFilled(p, ImVec2(p.x + w, p.y + h), kActive, 3.0f);
    else if (hover && enabled) dl->AddRectFilled(p, ImVec2(p.x + w, p.y + h), kHover, 3.0f);
    Icons::draw(dl, ImVec2(p.x + w * 0.5f, p.y + 20), 28.0f, icon,
                enabled ? IM_COL32(225, 225, 225, 255) : IM_COL32(110, 110, 110, 255));
    dl->AddText(ImVec2(p.x + (w - textSize.x) * 0.5f, p.y + h - textSize.y - 5),
                enabled ? IM_COL32(225, 225, 225, 255) : IM_COL32(110, 110, 110, 255), label);
    if (hover && tip) ImGui::SetTooltip("%s", tip);
    ImGui::PopID();
    ImGui::SameLine(0, 2);
    return clicked && enabled;
}

// A small ribbon button (icon + text), stacked three high.
bool smallButton(const char* label, Icons::Id icon, bool active = false, bool enabled = true, const char* tip = nullptr) {
    ImGui::PushID(label);
    ImVec2 textSize = ImGui::CalcTextSize(label);
    float w = textSize.x + 30.0f, h = 19.0f;
    ImVec2 p = ImGui::GetCursorScreenPos();
    ImGui::BeginDisabled(!enabled);
    bool clicked = ImGui::InvisibleButton("##s", ImVec2(w, h));
    StudioLearnHighlight::mark(std::string("ribbon.") + label);
    ImGui::EndDisabled();
    bool hover = ImGui::IsItemHovered();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    if (active) dl->AddRectFilled(p, ImVec2(p.x + w, p.y + h), kActive, 2.0f);
    else if (hover && enabled) dl->AddRectFilled(p, ImVec2(p.x + w, p.y + h), kHover, 2.0f);
    ImU32 col = enabled ? IM_COL32(225, 225, 225, 255) : IM_COL32(110, 110, 110, 255);
    Icons::draw(dl, ImVec2(p.x + 11, p.y + h * 0.5f), 15.0f, icon, col);
    dl->AddText(ImVec2(p.x + 24, p.y + (h - textSize.y) * 0.5f), col, label);
    if (hover && tip) ImGui::SetTooltip("%s", tip);
    ImGui::PopID();
    return clicked && enabled;
}

// Groups: a column of buttons with a caption under it and a divider after.
//
// Simple layout (EditorSimple.cpp): each tab shows its everyday groups, and the rest
// wait behind the tab's "More" button. `where` says which a group is.
enum GroupWhere {
    kEveryday   = 0,   // always on the tab
    kMore       = 1,   // Simple layout: behind "More". Advanced: on the tab
    kSimpleOnly = 2,   // only in the Simple layout, on the tab (a short version of a kMore group)
    kSimpleMore = 3,   // only in the Simple layout, behind "More"
};
bool g_simple = false;     // this frame: the Simple layout is on
bool g_morePass = false;   // this frame: drawing the "More" window's groups
int  g_moreGroups = 0;     // how many groups "More" holds for the tab just drawn

struct Group {
    ImVec2 start;
    float  top = 0;
    const char* name;
    bool show = true;
    explicit operator bool() const { return show; }
    Group(const char* n, GroupWhere where = kEveryday) : name(n) {
        if (!g_simple) show = where == kEveryday || where == kMore;
        else if (g_morePass) show = where == kMore || where == kSimpleMore;
        else {
            show = where == kEveryday || where == kSimpleOnly;
            if (!show) ++g_moreGroups;
        }
        if (!show) return;
        start = ImGui::GetCursorScreenPos();
        top = start.y;
        ImGui::BeginGroup();
    }
    ~Group() {
        if (!show) return;
        ImGui::EndGroup();
        ImVec2 mn = ImGui::GetItemRectMin(), mx = ImGui::GetItemRectMax();
        ImDrawList* dl = ImGui::GetWindowDrawList();
        ImVec2 ts = ImGui::CalcTextSize(name);
        float capY = top + 66;
        float width = std::max(mx.x - mn.x, ts.x);
        dl->AddText(ImVec2(mn.x + (width - ts.x) * 0.5f, capY), kGroupText, name);
        ImGui::SameLine(0, 0);
        ImVec2 p = ImGui::GetCursorScreenPos();
        float x = std::max(p.x, mn.x + width) + 8;
        dl->AddLine(ImVec2(x, top + 4), ImVec2(x, top + 80), IM_COL32(70, 70, 70, 255));
        ImGui::SetCursorScreenPos(ImVec2(x + 9, top));
    }
};

// Three small buttons stacked in a column.
struct Stack {
    Stack() { ImGui::BeginGroup(); ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(2, 2)); }
    ~Stack() { ImGui::PopStyleVar(); ImGui::EndGroup(); ImGui::SameLine(0, 4); }
};

} // namespace

// Line the selection up along one axis (0 = X, 1 = Y, 2 = Z): where 0 = low
// side, 1 = centre, 2 = high side of the whole selection's box.
void Editor::alignSelected(int axis, int where) {
    auto items = m_scene->selectionRoots();
    if (items.size() < 2) { Log::warn("Align: select two or more things first."); return; }
    auto bounds = [&](SceneNode* n, AABB& out) {
        bool any = false;
        std::vector<SceneNode*> stack{n};
        while (!stack.empty()) {
            SceneNode* k = stack.back(); stack.pop_back();
            if (k->isPart()) {
                AABB b = Physics::worldBounds(k);
                if (!any) out = b; else { out.min = glm::min(out.min, b.min); out.max = glm::max(out.max, b.max); }
                any = true;
            }
            for (auto& c : k->children) stack.push_back(c.get());
        }
        return any;
    };
    AABB all{};
    bool first = true;
    for (SceneNode* n : items) {
        AABB b;
        if (!bounds(n, b)) continue;
        if (first) { all = b; first = false; }
        else { all.min = glm::min(all.min, b.min); all.max = glm::max(all.max, b.max); }
    }
    if (first) return;
    float target = where == 0 ? all.min[axis] : where == 2 ? all.max[axis] : (all.min[axis] + all.max[axis]) * 0.5f;
    for (SceneNode* n : items) {
        AABB b;
        if (!canEdit(n) || !bounds(n, b)) continue;
        float cur = where == 0 ? b.min[axis] : where == 2 ? b.max[axis] : (b.min[axis] + b.max[axis]) * 0.5f;
        glm::vec3 d(0.0f);
        d[axis] = target - cur;
        if (n->parent) d = glm::vec3(glm::inverse(n->parentFrame()) * glm::vec4(d, 0.0f));
        n->transform.position += d;
    }
}

// Spread the selection out evenly along one axis (0 X, 1 Y, 2 Z): the same gap between
// each thing and the next, the first and last staying where they are (Arrange.h).
void Editor::spreadSelected(int axis) {
    auto items = m_scene->selectionRoots();
    std::vector<SceneNode*> movable;
    std::vector<AABB> boxes;
    for (SceneNode* n : items) {
        AABB b{};
        bool any = false;
        std::vector<SceneNode*> stack{n};
        while (!stack.empty()) {
            SceneNode* k = stack.back(); stack.pop_back();
            if (k->isPart()) {
                AABB kb = Physics::worldBounds(k);
                if (!any) b = kb; else { b.min = glm::min(b.min, kb.min); b.max = glm::max(b.max, kb.max); }
                any = true;
            }
            for (auto& c : k->children) stack.push_back(c.get());
        }
        if (any) { movable.push_back(n); boxes.push_back(b); }
    }
    if (boxes.size() < 3) { Log::warn("Spread: select three or more things first."); return; }
    const std::vector<float> move = Arrange::spreadEvenly(boxes, axis, true);
    for (size_t i = 0; i < movable.size(); ++i) {
        SceneNode* n = movable[i];
        if (!canEdit(n) || move[i] == 0.0f) continue;
        glm::vec3 d(0.0f);
        d[axis] = move[i];
        if (n->parent) d = glm::vec3(glm::inverse(n->parentFrame()) * glm::vec4(d, 0.0f));
        n->transform.position += d;
    }
}

void Editor::renderToolbar() {
    ImDrawList* bg = ImGui::GetWindowDrawList();
    ImVec2 origin = ImGui::GetCursorScreenPos();
    float width = ImGui::GetContentRegionAvail().x;

    // --- Tab row ---
    const float tabsH = 26.0f, ribbonH = 88.0f;
    bg->AddRectFilled(origin, ImVec2(origin.x + width, origin.y + tabsH), kTabsBg);
    bg->AddRectFilled(ImVec2(origin.x, origin.y + tabsH), ImVec2(origin.x + width, origin.y + tabsH + ribbonH), kRibbonBg);
    bg->AddLine(ImVec2(origin.x, origin.y + tabsH + ribbonH - 1), ImVec2(origin.x + width, origin.y + tabsH + ribbonH - 1),
                IM_COL32(26, 26, 26, 255));
    const char* tabs[] = {"HOME", "MODEL", "TEST", "VIEW", "PLUGINS", "MESH", "AVATAR", "TERRAIN"};
    const bool modeling = m_state.mode == StudioMode::Modeling;
    // Shown in Roblox Studio's order; MESH only shows up in Modeling mode.
    const int order[] = {0, 1, 7, 6, 2, 3, 4, 5};
    int tabCount = modeling ? 8 : 7;
    float x = origin.x + 10;
    for (int oi = 0; oi < tabCount; ++oi) {
        const int i = order[oi];
        ImVec2 ts = ImGui::CalcTextSize(tabs[i]);
        ImVec2 a(x, origin.y), b(x + ts.x + 24, origin.y + tabsH);
        ImGui::SetCursorScreenPos(a);
        ImGui::PushID(i);
        if (ImGui::InvisibleButton("##tab", ImVec2(b.x - a.x, tabsH))) m_ribbonTab = i;
        StudioLearnHighlight::mark(std::string("ribbon.tab.") + tabs[i]);
        ImGui::PopID();
        bool on = m_ribbonTab == i;
        if (on) {
            bg->AddRectFilled(a, b, kRibbonBg);
            bg->AddLine(ImVec2(a.x, a.y + 1), ImVec2(b.x, a.y + 1), EditorTheme::kRobloxBlue, 2.0f);
        } else if (ImGui::IsItemHovered()) {
            bg->AddRectFilled(a, b, IM_COL32(55, 55, 55, 255));
        }
        bg->AddText(ImVec2(a.x + 12, a.y + (tabsH - ts.y) * 0.5f),
                    i == 5 ? IM_COL32(255, 170, 70, 255) : i == 7 && m_state.terrainBrush >= 0 ? IM_COL32(140, 230, 120, 255) : on ? IM_COL32(255, 255, 255, 255) : IM_COL32(180, 180, 180, 255), tabs[i]);
        x = b.x + 2;
    }

    // Quick buttons on the right of the tab row (like Roblox's undo / redo).
    {
        // Search Studio: every tool, window and object by name (EditorSimple.cpp).
        {
            const char* hint = "Search Studio";
            const float sw = 190, sx = origin.x + width - 70 - sw - 12;
            if (sx > x + 20) {
                ImGui::SetCursorScreenPos(ImVec2(sx, origin.y + 3));
                if (ImGui::InvisibleButton("##searchstudio", ImVec2(sw, 20))) openSearch();
                StudioLearnHighlight::mark("ribbon.search");
                const bool hov = ImGui::IsItemHovered();
                if (hov) ImGui::SetTooltip("Find any tool, window or object by name (Ctrl+Shift+P)");
                ImVec2 a(sx, origin.y + 3), b(sx + sw, origin.y + 23);
                bg->AddRectFilled(a, b, hov ? IM_COL32(64, 64, 64, 255) : IM_COL32(50, 50, 50, 255), 3.0f);
                bg->AddCircle(ImVec2(a.x + 11, a.y + 9), 4.0f, IM_COL32(170, 170, 170, 255), 12, 1.5f);
                bg->AddLine(ImVec2(a.x + 14, a.y + 12), ImVec2(a.x + 17, a.y + 15), IM_COL32(170, 170, 170, 255), 1.5f);
                bg->AddText(ImVec2(a.x + 24, a.y + (20 - ImGui::GetFontSize()) * 0.5f), IM_COL32(150, 150, 150, 255), hint);
            }
        }
        float qx = origin.x + width - 70;
        ImGui::SetCursorScreenPos(ImVec2(qx, origin.y + 3));
        ImGui::PushID("quick");
        ImVec2 p = ImGui::GetCursorScreenPos();
        ImGui::BeginDisabled(m_undo.empty() || m_playing);
        if (ImGui::InvisibleButton("##undo", ImVec2(28, 20))) undo();
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Undo (Ctrl+Z)");
        ImGui::EndDisabled();
        Icons::draw(bg, ImVec2(p.x + 14, p.y + 10), 16, Icons::Id::Undo);
        ImGui::SameLine(0, 4);
        p = ImGui::GetCursorScreenPos();
        ImGui::BeginDisabled(m_redo.empty() || m_playing);
        if (ImGui::InvisibleButton("##redo", ImVec2(28, 20))) redo();
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Redo (Ctrl+Y)");
        ImGui::EndDisabled();
        Icons::draw(bg, ImVec2(p.x + 14, p.y + 10), 16, Icons::Id::Redo);
        ImGui::PopID();
    }

    // --- Ribbon contents ---
    ImGui::SetCursorScreenPos(ImVec2(origin.x + 10, origin.y + tabsH + 3));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(2, 2));
    SceneNode* sel = m_scene->selected();
    bool editable = canEdit(sel) && !m_playing;
    auto tool = [&](const char* label, Icons::Id icon, GizmoTool t, const char* tip) {
        bool usable = !m_playing || m_state.mode == StudioMode::Simulate;   // Simulate: drag things live
        if (bigButton(label, icon, m_state.tool == t, usable, tip)) m_state.tool = t;
    };
    auto tools = [&] {
        Group g("Tools");
        if (!g) return;
        tool("Select", Icons::Id::Select, GizmoTool::Select, "Select (Ctrl+1)");
        tool("Move", Icons::Id::Move, GizmoTool::Translate, "Move (Ctrl+2)");
        tool("Scale", Icons::Id::Scale, GizmoTool::Scale, "Scale (Ctrl+3)");
        tool("Rotate", Icons::Id::Rotate, GizmoTool::Rotate, "Rotate (Ctrl+4)");
    };
    auto test = [&](bool pauseButtons, bool stepButton, bool brief = false) {
        Group g("Test");
        if (!g) return;
        if (bigButton("Play", Icons::Id::Play, m_playing && m_playMode == 0, !m_playing, "Play mode: playtest with your character (F5)"))
            startPlay(0);
        // (Simple layout's HOME: just Play and Stop; the TEST tab has every way to test.)
        if (!brief && bigButton("Play Here", Icons::Id::PlayHere, m_playing && m_playMode == 1, !m_playing,
                      "Play, starting where the camera is looking")) startPlay(1);
        if (!brief && bigButton("Simulate", Icons::Id::Simulate, m_playing && m_playMode == 2, !m_playing,
                      "Simulate mode: physics and scripts run live, no character.\n"
                      "Fly around, click things to inspect them and drag them with the gizmo (F8)")) startPlay(2);
        if (pauseButtons && bigButton(m_state.simPaused ? "Resume" : "Pause", m_state.simPaused ? Icons::Id::Play : Icons::Id::Pause,
                      m_state.simPaused, m_playing, "Freeze / unfreeze the world (F6)"))
            m_state.simPaused = !m_state.simPaused;
        if (stepButton && bigButton("Step", Icons::Id::Step, false, m_playing && m_state.simPaused, "Move on one frame while paused (F7)"))
            m_state.simStep = true;
        if (bigButton("Stop", Icons::Id::Stop, false, m_playing, "Stop and go back to Build mode (Shift+F5)")) togglePlay();
    };

    g_simple = simpleLayout();
    g_morePass = false;
    g_moreGroups = 0;
    // (Drawn once for the tab, and once more for the "More" window in the Simple layout.)
    auto drawTab = [&] {
    switch (m_ribbonTab) {
    case 0: {   // HOME
        if (Group g("Clipboard", kMore); g) {
            if (bigButton("Paste", Icons::Id::Paste, false, !m_clipboard.empty() && !m_playing, "Paste (Ctrl+V)")) paste();
            Stack st;
            if (smallButton("Copy", Icons::Id::Copy, false, editable, "Copy (Ctrl+C)")) copySelected();
            if (smallButton("Cut", Icons::Id::Cut, false, editable, "Cut (Ctrl+X)")) cutSelected();
            if (smallButton("Duplicate", Icons::Id::Duplicate, false, editable, "Duplicate (Ctrl+D)")) duplicateSelected();
        }
        tools();
        if (Group g("Insert"); g) {
            if (bigButton("Part", Icons::Id::Part, false, !m_playing, "Insert a block (Ctrl+Shift+P for more shapes in the MODEL tab)"))
                spawnPrimitive(PrimitiveType::Cube);
            if (bigButton("Object", Icons::Id::Insert, false, !m_playing, "Insert Object... (Ctrl+I)")) m_openInsert = true;
            if (bigButton("Import", Icons::Id::Import, false, !m_playing,
                          "Import a 3D model (.fbx .obj .gltf .glb .stl .ply), picture, sound or script.\n"
                          "Or just drag files from your computer onto Studio.\n(Roblox files: File > Import Roblox File)"))
                importDialog();
        }
        if (Group g("Edit", kSimpleOnly); g) {
            // The four everyone uses; snapping, the grid and the rest are behind More.
            if (bigButton("Duplicate", Icons::Id::Duplicate, false, editable, "A copy of what's selected (Ctrl+D)")) duplicateSelected();
            if (bigButton("Group", Icons::Id::Group, false, editable, "Group as Model (Ctrl+G)")) groupSelected();
            if (bigButton("Anchor", Icons::Id::Anchor, sel && sel->anchored && sel->isPart(), editable,
                          "Anchor: stays put instead of falling (Alt+A)"))
                toggleAnchored();
            if (bigButton("Lock", Icons::Id::Lock, sel && sel->locked, editable, "Lock: can't be clicked in the Viewport (Alt+L)"))
                toggleLocked();
        }
        if (Group g("Edit", kMore); g) {
            {
                Stack st;
                if (smallButton("Group", Icons::Id::Group, false, editable, "Group as Model (Ctrl+G)")) groupSelected();
                if (smallButton("Ungroup", Icons::Id::Ungroup, false, editable && sel->kind == NodeKind::Model, "Ungroup (Ctrl+U)"))
                    ungroupSelected();
                if (smallButton("Lock", Icons::Id::Lock, sel && sel->locked, editable, "Lock: can't be clicked in the Viewport (Alt+L)"))
                    toggleLocked();
                if (smallButton("Find", Icons::Id::Select, m_showBulkEdit, true,
                                "Find and Change: find objects by kind, tag or value and change them all at once (Ctrl+Shift+E)"))
                    m_showBulkEdit = !m_showBulkEdit;
            }
            {
                Stack st;
                if (smallButton("Anchor", Icons::Id::Anchor, sel && sel->anchored && sel->isPart(), editable, "Anchor: stays put (Alt+A)"))
                    toggleAnchored();
                if (smallButton("Snap", Icons::Id::Snap, m_state.snapEnabled, true, "Move in steps of the grid (studs: Increments)"))
                    m_state.snapEnabled = !m_state.snapEnabled;
                if (smallButton(m_state.gizmoLocal ? "Local" : "World", Icons::Id::Transform, false, true, "Local / world axes (Ctrl+L)"))
                    m_state.gizmoLocal = !m_state.gizmoLocal;
            }
            {
                Stack st;
                if (smallButton("Collide", Icons::Id::Collide, m_state.collisions, true,
                                "Collisions: moved parts stop flush against others instead of going through"))
                    m_state.collisions = !m_state.collisions;
                if (smallButton("Rot snap", Icons::Id::Rotate, m_state.rotSnapEnabled, true,
                                "Turn in steps (degrees: Increments)"))
                    m_state.rotSnapEnabled = !m_state.rotSnapEnabled;
                if (smallButton("Grid", Icons::Id::Snap, m_state.showGrid, true, "Show the floor grid"))
                    m_state.showGrid = !m_state.showGrid;
                if (smallButton("Ortho", Icons::Id::Plane, m_state.orthographic, true,
                                "Orthographic view: no perspective, far things aren't smaller (numpad 5)"))
                    m_state.orthographic = !m_state.orthographic;
            }
        }
        if (Group g("Increments", kMore); g) {
            // Like modern Roblox Studio: the step sizes right on the Home tab. Ticked =
            // moves / sizes / turns in steps; unticked = free (Blender style). While you
            // drag, how far shows next to the mouse.
            // Line the boxes up after the longer word (measured from the group's left
            // edge), sized to fit: the heavy font is wide.
            const float labelEnd = ImGui::GetFrameHeight() + 2 +
                std::max(ImGui::CalcTextSize("Rotate").x, ImGui::CalcTextSize("Move").x) + 6;
            const float boxWidth = ImGui::CalcTextSize("00.00 st").x + ImGui::GetStyle().FramePadding.x * 2;
            ImGui::BeginGroup();
            ImGui::Checkbox("##rotinc", &m_state.rotSnapEnabled);
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Rotate in steps (unticked: turn freely)");
            ImGui::SameLine(0, 2);
            ImGui::TextUnformatted("Rotate");
            ImGui::SameLine(labelEnd);
            ImGui::SetNextItemWidth(boxWidth);
            ImGui::BeginDisabled(!m_state.rotSnapEnabled);
            ImGui::DragFloat("##rotdeg", &m_state.snapRotate, 1.0f, 1.0f, 180.0f, "%.0f\xC2\xB0");
            ImGui::EndDisabled();
            ImGui::Checkbox("##moveinc", &m_state.snapEnabled);
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Move and resize in steps of studs (unticked: free)");
            ImGui::SameLine(0, 2);
            ImGui::TextUnformatted("Move");
            ImGui::SameLine(labelEnd);
            ImGui::SetNextItemWidth(boxWidth);
            ImGui::BeginDisabled(!m_state.snapEnabled);
            ImGui::DragFloat("##movestuds", &m_state.snapTranslate, 0.05f, 0.05f, 64.0f, "%.2f st");
            ImGui::EndDisabled();
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Studs per step (moving, and growing / shrinking with Scale)");
            ImGui::EndGroup();
            ImGui::SameLine(0, 4);
        }
        test(m_playing, false, g_simple);   // Pause only while testing (Pause and Step are always on the TEST tab)
        if (Group g("Check"); g) {
            if (bigButton("Check Game", Icons::Id::Done, m_showGameCheck, true,
                          "Check my game: look over the whole place for things that would break when people play it\n"
                          "(nowhere to spawn, broken scripts, parts that fall through the floor...) and fix them"))
                m_showGameCheck = !m_showGameCheck;
        }
        if (Group g("Team", kSimpleMore); g) {
            if (bigButton("Team Create", Icons::Id::Team, false, true, "Edit together with friends")) m_openTeam = true;
        }
        if (Group g("Settings"); g) {
            if (bigButton("Game Settings", Icons::Id::Settings, false, !m_playing, "Title, description and more")) m_openInfo = true;
            if (bigButton("Avatar", Icons::Id::Player, m_showAvatarSettings, true,
                          "Avatar Settings: what players spawn as (B6, B15 or your own StarterCharacter)"))
                m_showAvatarSettings = !m_showAvatarSettings;
            if (!g_simple && bigButton("Team Create", Icons::Id::Team, false, true, "Edit together with friends")) m_openTeam = true;
            if (bigButton("Assistant", Icons::Id::CommandBar, m_showPanel[kPanelAssistant], true,
                          "AI help: chat with Claude, or let AI apps (MCP) build with you"))
                m_showPanel[kPanelAssistant] = true;
        }
        break;
    }
    case 1: {   // MODEL
        tools();
        if (Group g("Snap to Grid", kMore); g) {
            ImGui::BeginGroup();
            ImGui::Checkbox("Move##snapmv", &m_state.snapEnabled);
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Move (and resize) in steps of this many studs; the grid follows");
            ImGui::SameLine(80);
            ImGui::SetNextItemWidth(60);
            ImGui::DragFloat("studs##mv", &m_state.snapTranslate, 0.05f, 0.05f, 64.0f, "%.2f");
            ImGui::Checkbox("Rotate##snaprot", &m_state.rotSnapEnabled);
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Turn in steps of this many degrees");
            ImGui::SameLine(80);
            ImGui::SetNextItemWidth(60);
            ImGui::DragFloat("deg##rot", &m_state.snapRotate, 1.0f, 1.0f, 180.0f, "%.0f");
            ImGui::Checkbox("Collisions", &m_state.collisions);
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("Moved parts stop flush against other parts instead of going through them");
            ImGui::SameLine();
            ImGui::Checkbox("Grid", &m_state.showGrid);
            ImGui::SameLine();
            ImGui::Checkbox("Ortho", &m_state.orthographic);
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Orthographic view: no perspective, far things aren't smaller (numpad 5)");
            ImGui::EndGroup();
            ImGui::SameLine(0, 4);
        }
        if (Group g("Parts"); g) {
            if (bigButton("Block", Icons::Id::Part, false, !m_playing)) spawnPrimitive(PrimitiveType::Cube);
            if (bigButton("Sphere", Icons::Id::Sphere, false, !m_playing)) spawnPrimitive(PrimitiveType::Sphere);
            if (bigButton("Cylinder", Icons::Id::Cylinder, false, !m_playing)) spawnPrimitive(PrimitiveType::Cylinder);
            if (bigButton("Plane", Icons::Id::Plane, false, !m_playing)) spawnPrimitive(PrimitiveType::Plane);
        }
        if (Group g("Mesh"); g) {
            if (bigButton("MeshPart", Icons::Id::Mesh, false, !m_playing, "A new part you shape yourself (starts as a cube)"))
                addMeshPart();
            if (bigButton("Edit Mesh", Icons::Id::Extrude, false, editable && sel->isPart() && !m_scene->isCharacterPart(sel),
                          "Modeling mode: reshape the selected part's corners, edges and faces (Tab)"))
                setMode(StudioMode::Modeling);
        }
        if (Group g("Solid Modeling"); g) {
            const bool parts = !m_playing && m_scene->selectionRoots().size() >= 2;
            if (bigButton("Union", Icons::Id::Union, false, parts, "Join the selected parts into one (Ctrl+Shift+G). "
                          "Negated parts in the selection get cut out."))
                unionSelected(0);
            {
                Stack st;
                if (smallButton("Negate", Icons::Id::Negate, sel && sel->negated, editable && sel->isPart(),
                                "Turn the part into a hole that Union cuts out (Ctrl+Shift+N)"))
                    negateSelected();
                if (smallButton("Intersect", Icons::Id::Intersect, false, parts, "Keep only where the parts overlap (Ctrl+Shift+I)"))
                    unionSelected(1);
                if (smallButton("Separate", Icons::Id::Separate, false, editable && !sel->unionSource.empty(),
                                "Break a union back into its parts (Ctrl+Shift+U)"))
                    separateSelected();
            }
        }
        if (Group g("Navigation", kMore); g) {
            if (bigButton("Navmesh", Icons::Id::NavMesh, m_state.showNavMesh, true,
                          "Show the navigation mesh: the blue floor is where characters can walk; yellow arcs are "
                          "jumps, orange lines are drops. PathfindingService uses it."))
                m_state.showNavMesh = !m_state.showNavMesh;
            std::string tip = "Bake the navigation mesh again now (it also rebakes by itself when parts change)";
            if (!m_state.navInfo.empty()) tip += "\n" + m_state.navInfo;
            if (bigButton("Bake", Icons::Id::Bake, false, true, tip.c_str())) {
                m_state.bakeNavMesh = 1;
                m_state.showNavMesh = true;
            }
        }
        if (Group g("Levels", kMore); g) {
            if (bigButton("Generate", Icons::Id::Terrain, m_showLevelGen, true, "Level Generator: make a dungeon or an obby from a seed"))
                m_showLevelGen = !m_showLevelGen;
        }
        if (Group g("Constraints"); g) {
            const char* names[] = {"Rope", "Rod", "Spring", "Weld", "Hinge", "Motor", "Ball Socket", "Prismatic", "Cylindrical"};
            for (int col = 0; col < 3; ++col) {
                Stack st;
                for (int r = 0; r < 3; ++r) {
                    int t = col * 3 + r;
                    if (smallButton(names[t], Icons::Id::Constraint, m_state.connectTool == t, !m_playing,
                                    "Click this, then click two parts to join them")) {
                        m_state.connectTool = t;
                        m_state.connectFirst = 0;
                    }
                }
            }
        }
        if (Group g("Advanced", kMore); g) {
            {
                Stack st;
                if (smallButton("Script", Icons::Id::Script, false, !m_playing, "Add a Script (Ctrl+I for more)")) addScript(sel);
                if (smallButton("Model", Icons::Id::Model, false, !m_playing)) addModel();
                if (smallButton("Light", Icons::Id::Light, false, !m_playing)) addLight(LightType::Point);
            }
            {
                Stack st;
                if (smallButton("Sound", Icons::Id::Sound, false, !m_playing)) addSound();
                if (smallButton("Pivot to middle", Icons::Id::Transform, false, editable && sel->kind == NodeKind::Model,
                                "Move this Model's origin to the middle of its parts"))
                    centerModelPivot();
                if (smallButton("Export", Icons::Id::Export, false, !m_playing, "Export As: Roblox, .obj, .fbx, .glb, .mesh, .stl...")) openExportAs(m_scene->selected() != nullptr);
            }
        }
        if (Group g("Physics", kMore); g) {
            if (bigButton("Collision Groups", Icons::Id::Collide, m_showCollisionGroups, true,
                          "Which groups of parts bump into each other (players walking through each other, team doors...)"))
                m_showCollisionGroups = !m_showCollisionGroups;
            if (bigButton("Physics View", Icons::Id::Simulate, m_state.showPhysics, true,
                          "See the physics: moving and sleeping parts, speeds, where things touch, how hard each joint is pulled, force zones"))
                m_state.showPhysics = !m_state.showPhysics;
            if (bigButton("Replay", Icons::Id::Play, m_showReplay, true,
                          "Record the physics, watch it again frame by frame, and save it as a test"))
                m_showReplay = !m_showReplay;
        }
        if (Group g("Align", kMore); g) {
            ImGui::BeginGroup();
            static int axis = 0;
            ImGui::RadioButton("X", &axis, 0); ImGui::SameLine(); ImGui::RadioButton("Y", &axis, 1); ImGui::SameLine();
            ImGui::RadioButton("Z", &axis, 2);
            bool can = m_scene->selectionRoots().size() >= 2 && !m_playing;
            ImGui::BeginDisabled(!can);
            if (ImGui::Button("Min")) alignSelected(axis, 0);
            ImGui::SameLine();
            if (ImGui::Button("Center")) alignSelected(axis, 1);
            ImGui::SameLine();
            if (ImGui::Button("Max")) alignSelected(axis, 2);
            ImGui::EndDisabled();
            ImGui::EndGroup();
            ImGui::SameLine(0, 4);
            {
                Stack st;
                if (smallButton("Spread", Icons::Id::Transform, false, m_scene->selectionRoots().size() >= 3 && !m_playing,
                                "Spread out evenly along the axis picked on the left:\n"
                                "the same gap between each one, the first and last stay put"))
                    spreadSelected(axis);
                if (smallButton("Measure", Icons::Id::Transform, m_state.measureTool, !m_playing,
                                "Click two spots in the view to see how far apart they are, in studs")) {
                    m_state.measureTool = !m_state.measureTool;
                    m_state.measurePoints = 0;
                }
            }
        }
        break;
    }
    case 2: {   // TEST
        test(true, true);
        if (Group g("Check"); g) {
            if (bigButton("Check Game", Icons::Id::Done, m_showGameCheck, true,
                          "Check my game: look over the whole place for things that would break when people play it\n"
                          "(nowhere to spawn, broken scripts, parts that fall through the floor...) and fix them"))
                m_showGameCheck = !m_showGameCheck;
        }
        if (Group g("Multiplayer"); g) {
            // Test with 2-4 players: a local test server and that many Player windows on this computer.
            MultiTest& mt = multiTest();
            const bool on = mt.running();
            if (bigButton("Players", Icons::Id::Team, on, true,
                          on ? "A multiplayer test is running: add a player or stop it"
                             : "Test with more than one player: a local test server and a Player window for each,\n"
                               "joined as Player1, Player2... Output shows what the server and each player print."))
                ImGui::OpenPopup("##multitest");
            if (bigButton("End Test", Icons::Id::Stop, false, on, "Stop the multiplayer test (closes the server and every player window)"))
                stopMultiTest();
            if (ImGui::BeginPopup("##multitest")) {
                std::string err;
                for (int n = MultiTest::kMinPlayers; n <= MultiTest::kMaxPlayers; ++n) {
                    const std::string label = "Test with " + std::to_string(n) + " players";
                    if (ImGui::MenuItem(label.c_str(), nullptr, false, !on)) startMultiTest(n, err);
                }
                ImGui::Separator();
                if (ImGui::MenuItem("Add a player", nullptr, false, on && mt.playerCount() < MultiTest::kMostPlayers) &&
                    !mt.addPlayer(err))
                    Log::warn(err);
                if (ImGui::MenuItem("Stop multiplayer test", nullptr, false, on)) stopMultiTest();
                ImGui::EndPopup();
            }
        }
        if (Group g("Versions", kMore); g) {
            if (bigButton("Compare", Icons::Id::Merge, m_showCompare, true,
                          "Compare and Merge: see what's different from another saved version of this game, and bring changes in"))
                m_showCompare = !m_showCompare;
        }
        if (Group g("Settings"); g) {
            if (bigButton("Player", Icons::Id::Player, false, true, "Walk speed, jump, death and gore")) m_showPanel[kPanelPlayer] = true;
            if (bigButton("Lighting", Icons::Id::Lighting, false, true)) m_showPanel[kPanelLighting] = true;
        }
        break;
    }
    case 6: {   // AVATAR
        if (Group g("Rig"); g) {
            if (bigButton("Rig Builder", Icons::Id::Rig, false, !m_playing, "Insert a dummy character to animate (or use as an NPC)"))
                insertObject("Rig", nullptr);
            if (bigButton("Avatar Settings", Icons::Id::Player, m_showAvatarSettings, true,
                          "What players spawn as: B6, B15 or your own StarterCharacter"))
                m_showAvatarSettings = !m_showAvatarSettings;
            if (bigButton("Armature", Icons::Id::Rig, m_showArmature, !m_playing,
                          "Bones inside a MeshPart that bend it, posed and animated like a rig's parts"))
                m_showArmature = !m_showArmature;
        }
        if (Group g("Catalog"); g) {
            if (bigButton("Accessories", Icons::Id::Rig, m_showAccessory, !m_playing,
                          "Verified creators: put a hat or accessory on a mannequin, save where it sits, and upload it"))
                m_showAccessory = !m_showAccessory;
            if (Online::staff() &&
                bigButton("Bundles", Icons::Id::Rig, m_showBundles, !m_playing,
                          "Staff: give the mannequin a new body (and items) and upload it as a bundle"))
                m_showBundles = !m_showBundles;
        }
        if (Group g("Animation"); g) {
            if (bigButton("Animation Editor", Icons::Id::Animation, m_showPanel[kPanelAnimation], !m_playing,
                          "Make animations for a rig: pose its parts on a timeline"))
                openAnimationEditor();
            if (bigButton("Animation", Icons::Id::Animation, false, !m_playing && sel,
                          "Add an Animation object to the selected rig (then open it in the Animation Editor)"))
                insertObject("Animation", sel);
        }
        tools();
        break;
    }
    case 4:     // PLUGINS
        renderPluginsTab();
        break;
    case 7: {   // TERRAIN
        Terrain& terrain = m_scene->terrain();
        const bool can = !m_playing;
        if (Group g("Create"); g) {
            static const int kSizes[] = {256, 512, 1024};
            const int size = kSizes[std::clamp(m_state.terrainGenSize, 0, 2)];
            if (bigButton("Generate", Icons::Id::Terrain, false, can,
                          "Make new land of the kind picked below (replaces the terrain you have). Each click makes a different one.")) {
                static uint32_t seed = 1;
                seed = seed * 1664525u + 1013904223u + (uint32_t)(ImGui::GetTime() * 1000.0);
                const auto style = (TerrainStyle)std::clamp(m_state.terrainStyle, 0, kTerrainStyleCount - 1);
                terrain.generateStyle(style, size / (int)Terrain::kDefaultCell, Terrain::kDefaultCell, seed, m_state.terrainHills);
            }
            if (bigButton("Erode", Icons::Id::TerrainSmooth, false, can && !terrain.empty(),
                          "Let it rain for years: water runs down the slopes and carves gullies and valleys, and loose ground slides off cliffs. Click again for more")) {
                static uint32_t rain = 1;
                terrain.erode(0.35f, ++rain);
            }
            if (bigButton("Auto Paint", Icons::Id::TerrainPaint, false, can && !terrain.empty(),
                          "Paint the ground by its shape: rock on cliffs, snow on high peaks, sand by the water, mud in hollows, grass elsewhere")) {
                terrain.autoPaint();
            }
            if (bigButton("Clear", Icons::Id::TerrainClear, false, can && !terrain.empty(), "Remove all the terrain")) {
                terrain.clear();
                m_state.terrainBrush = -1;
            }
            Stack st;
            ImGui::SetNextItemWidth(110);
            ImGui::Combo("##tstyle", &m_state.terrainStyle, kTerrainStyleNames, kTerrainStyleCount);
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("What kind of land Generate makes: rolling Hills, snowy Mountains, Islands in a sea (put water at height 0), desert Canyons, sand Dunes or flat Plains");
            ImGui::SetNextItemWidth(110);
            ImGui::SliderFloat("##hills", &m_state.terrainHills, 0.0f, 1.0f, "Size %.2f");
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("How big Generate makes the hills, mountains or dunes (0 = gentle, 1 = huge)");
            ImGui::SetNextItemWidth(110);
            static const char* kSizeNames[] = {"256 studs", "512 studs", "1024 studs"};
            ImGui::Combo("##tsize", &m_state.terrainGenSize, kSizeNames, 3);
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("How big Generate makes it (across)");
        }
        if (Group g("Sculpt"); g) {
            struct B { const char* label; Icons::Id icon; const char* tip; };
            const B brushes[] = {{"Raise", Icons::Id::TerrainRaise, "Drag to pull the ground up"},
                                 {"Lower", Icons::Id::TerrainLower, "Drag to push the ground down"},
                                 {"Smooth", Icons::Id::TerrainSmooth, "Drag to round off bumps and sharp edges"},
                                 {"Flatten", Icons::Id::TerrainFlatten, "Drag to level the ground to where you started"},
                                 {"Paint", Icons::Id::TerrainPaint, "Drag to change the ground (grass, sand, rock...)"},
                                 {"Erode", Icons::Id::TerrainLower, "Drag to rain on the ground there: water carves little gullies down the slopes"}};
            for (int i = 0; i < Terrain::kBrushCount; ++i)
                if (bigButton(brushes[i].label, brushes[i].icon, m_state.terrainBrush == i, can, brushes[i].tip)) {
                    m_state.terrainBrush = m_state.terrainBrush == i ? -1 : i;
                    m_state.connectTool = -1;
                }
        }
        if (Group g("Brush"); g) {
            Stack st;
            ImGui::SetNextItemWidth(130);
            ImGui::SliderFloat("##bsize", &m_state.terrainSize, 2.0f, 64.0f, "Size %.0f");
            StudioLearnHighlight::mark("ribbon.terrain.brushSize");
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("How big the brush is (studs from the middle to the edge)");
            ImGui::SetNextItemWidth(130);
            ImGui::SliderFloat("##bstr", &m_state.terrainStrength, 0.05f, 1.0f, "Strength %.2f");
            StudioLearnHighlight::mark("ribbon.terrain.strength");
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("How fast it changes the ground");
            ImGui::SetNextItemWidth(130);
            ImGui::Combo("##bmat", &m_state.terrainMaterial, kTerrainMaterialNames, kTerrainMaterialCount);
            StudioLearnHighlight::mark("ribbon.terrain.material");
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("What Paint paints");
        }
        break;
    }
    case 5: {   // MESH (Modeling mode)
        ModelingState& ms = m_state.modeling;
        if (Group g("Pick"); g) {
            if (bigButton("Vertex", Icons::Id::Vertex, ms.selectMode == 0, true, "Pick corners (1)")) ms.selectMode = 0;
            if (bigButton("Edge", Icons::Id::Edge, ms.selectMode == 1, true, "Pick edges (2)")) ms.selectMode = 1;
            if (bigButton("Face", Icons::Id::Face, ms.selectMode == 2, true, "Pick faces (3)")) ms.selectMode = 2;
            Stack st;
            if (smallButton("All", Icons::Id::Select, false, true, "Pick everything / nothing (A)")) meshOp(MeshOp::SelectAll);
            if (smallButton("Invert", Icons::Id::Select, false, true, "Swap picked and not picked (Ctrl+I)")) meshOp(MeshOp::Invert);
            if (smallButton("X-Ray", Icons::Id::XRay, ms.xray, true, "See and pick through the mesh (Alt+Z)")) ms.xray = !ms.xray;
        }
        tools();
        if (Group g("Shape"); g) {
            if (bigButton("Extrude", Icons::Id::Extrude, false, true, "Pull the picked faces (or edges) out into new ones (E)"))
                meshOp(MeshOp::Extrude);
            if (bigButton("Inset", Icons::Id::Inset, false, true, "A smaller face inside each picked face (I)")) meshOp(MeshOp::Inset);
            if (bigButton("Subdivide", Icons::Id::Subdivide, false, true, "Cut the picked faces (or all) into smaller ones"))
                meshOp(MeshOp::Subdivide);
            Stack st;
            if (smallButton("Merge", Icons::Id::Merge, false, true, "Squash the picked corners into one (M for more)")) meshOp(MeshOp::Merge);
            if (smallButton("Fill", Icons::Id::Fill, false, true, "Make a face between the picked corners (F)")) meshOp(MeshOp::Fill);
            if (smallButton("Delete", Icons::Id::Delete, false, true, "Delete what's picked (Del; X for the Delete menu)")) meshOp(MeshOp::Delete);
        }
        if (Group g("Sculpt"); g) {
            // Like Blender's Sculpt Mode: drag over the mesh to shape it (ViewportSculpt.cpp).
            static const Icons::Id kIcons[Sculpt::kBrushCount] = {Icons::Id::TerrainRaise, Icons::Id::TerrainSmooth, Icons::Id::Sphere,
                                                                   Icons::Id::TerrainLower, Icons::Id::TerrainFlatten, Icons::Id::Move};
            for (int i = 0; i < Sculpt::kBrushCount; i += 2) {
                Stack st;
                for (int j = i; j < i + 2 && j < Sculpt::kBrushCount; ++j)
                    if (smallButton(Sculpt::kBrushNames[j], kIcons[j], ms.sculptBrush == j, true, Sculpt::kBrushTips[j]))
                        ms.sculptBrush = ms.sculptBrush == j ? -1 : j;
            }
            Stack st;
            if (smallButton("Add Detail", Icons::Id::Subdivide, false, true,
                            "Cut every face into four, so the brushes have more corners to shape (finer detail)"))
                sculptAddDetail();
            ImGui::SetNextItemWidth(120);
            ImGui::SliderFloat("##sculptSize", &ms.sculptSize, 0.1f, 20.0f, "Size %.1f", ImGuiSliderFlags_Logarithmic);
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("How big the sculpt brush is (studs from the middle to the edge)");
            ImGui::SetNextItemWidth(120);
            ImGui::SliderFloat("##sculptStrength", &ms.sculptStrength, 0.05f, 1.0f, "Strength %.2f");
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("How fast the sculpt brush changes the shape");
        }
        if (Group g("Cut"); g) {
            Stack st;
            if (smallButton("Loop Cut", Icons::Id::Subdivide, false, true, "Cut a new loop of edges round the mesh: point at an edge, click (Ctrl+R)"))
                meshOp(MeshOp::LoopCut);
            if (smallButton("Bridge", Icons::Id::Edge, false, true, "Join two picked edge loops with faces")) meshOp(MeshOp::Bridge);
            if (smallButton("Smooth Sub.", Icons::Id::Smooth, false, true, "Subdivide smooth: smaller AND rounder faces (Ctrl+1)"))
                meshOp(MeshOp::SubdivideSmooth);
        }
        if (Group g("Menus"); g) {
            // Blender's header menus; each opens at the mouse (the same ones the keys open).
            Stack st;
            if (smallButton("Select", Icons::Id::Select, false, true, "Pick more, less, linked, loops...")) m_meshMenu = "Select";
            if (smallButton("Add", Icons::Id::Part, false, true, "Add a shape into this mesh (Shift+A)")) m_meshMenu = "Add";
            if (smallButton("Mesh", Icons::Id::Mesh, false, true, "Move, mirror, hide, separate... (right-click and F3 have the rest)"))
                m_meshMenu = "Mesh";
        }
        if (Group g("Surface"); g) {
            SceneNode* mn = m_scene->findById(ms.node);
            bool smooth = mn && mn->editMesh && mn->editMesh->smooth;
            if (bigButton(smooth ? "Smooth" : "Flat", Icons::Id::Smooth, smooth, true, "Smooth or flat shading"))
                meshOp(MeshOp::Smooth);
            Stack st;
            if (smallButton("Flip", Icons::Id::Flip, false, true, "Turn the picked faces (or all) inside out")) meshOp(MeshOp::Flip);
            if (smallButton("Outside", Icons::Id::Face, false, true, "Make every face point outwards (Shift+N)")) meshOp(MeshOp::NormalsOut);
            if (smallButton("Proportional", Icons::Id::Snap, ms.proportional, true,
                            "Moving corners drags nearby ones along, fading out (O; mouse wheel while moving = how far)"))
                meshOp(MeshOp::Proportional);
        }
        if (Group g("UV"); g) {
            // One button with a menu, so the tab still fits a small window.
            if (bigButton("UV", Icons::Id::GuiImage, m_uv.show, true, "Lay the mesh out flat for a picture: UV Editor, Unwrap, seams"))
                ImGui::OpenPopup("##uvmenu");
            if (ImGui::BeginPopup("##uvmenu")) {
                if (ImGui::MenuItem("UV Editor", nullptr, m_uv.show)) m_uv.show = !m_uv.show;
                if (ImGui::MenuItem("Unwrap...", "U")) m_uv.openUnwrap = true;
                ImGui::Separator();
                if (ImGui::MenuItem("Mark Seam")) markSeams(true);
                if (ImGui::MenuItem("Clear Seam")) markSeams(false);
                ImGui::EndPopup();
            }
        }
        if (Group g("Mode"); g) {
            if (bigButton("Done", Icons::Id::Done, false, true, "Back to Build mode (Tab)")) setMode(StudioMode::Build);
        }
        break;
    }
    case 3: {   // VIEW
        if (Group g("Show"); g) {
            struct P { const char* label; Icons::Id icon; int panel; };
            const P panels[] = {{"Explorer", Icons::Id::Explorer, kPanelExplorer}, {"Properties", Icons::Id::Properties, kPanelProperties},
                                {"Toolbox", Icons::Id::Toolbox, kPanelToolbox}, {"Output", Icons::Id::Output, kPanelOutput},
                                {"Command Bar", Icons::Id::CommandBar, kPanelCommandBar}, {"Script Editor", Icons::Id::Script, kPanelScript},
                                {"Lighting", Icons::Id::Lighting, kPanelLighting}, {"Player", Icons::Id::Player, kPanelPlayer},
                                {"Team Chat", Icons::Id::Team, kPanelTeam}, {"Animation", Icons::Id::Animation, kPanelAnimation},
                                {"Assistant", Icons::Id::CommandBar, kPanelAssistant}};
            // (Simple layout: the four main panels here, the others behind More.)
            const int count = g_simple ? 4 : (int)(sizeof(panels) / sizeof(panels[0]));
            for (int i = 0; i < count; ++i) {
                const P& p = panels[i];
                if (bigButton(p.label, p.icon, m_showPanel[p.panel], true, "Show / hide")) m_showPanel[p.panel] = !m_showPanel[p.panel];
            }
        }
        if (Group g("More Panels", kSimpleMore); g) {
            struct P { const char* label; Icons::Id icon; int panel; };
            const P panels[] = {{"Command Bar", Icons::Id::CommandBar, kPanelCommandBar}, {"Script Editor", Icons::Id::Script, kPanelScript},
                                {"Lighting", Icons::Id::Lighting, kPanelLighting}, {"Player", Icons::Id::Player, kPanelPlayer},
                                {"Team Chat", Icons::Id::Team, kPanelTeam}, {"Animation", Icons::Id::Animation, kPanelAnimation},
                                {"Assistant", Icons::Id::CommandBar, kPanelAssistant}};
            for (const P& p : panels)
                if (bigButton(p.label, p.icon, m_showPanel[p.panel], true, "Show / hide")) m_showPanel[p.panel] = !m_showPanel[p.panel];
        }
        if (Group g("Layout"); g) {
            if (bigButton("Simple", Icons::Id::Build, g_simple, true,
                          "Simple layout: only the everyday buttons and panels. Everything else is behind More,\n"
                          "in the menus, and in Search (Ctrl+Shift+P)."))
                m_deferred = [this] { setSimpleLayout(true); };
            if (bigButton("Advanced", Icons::Id::Settings, !g_simple, true, "Advanced layout: every button and panel on screen"))
                m_deferred = [this] { setSimpleLayout(false); };
        }
        if (Group g("3D View"); g) {
            ViewportPanel* v = activeView();
            if (bigButton("X-Ray", Icons::Id::XRay, v->xray, true, "See through everything in the 3D view, and box-select what's behind (Alt+Z)"))
                v->xray = !v->xray;
            if (bigButton("Wireframe", Icons::Id::Mesh, v->shading == SceneRenderer::Shading::Wireframe, true,
                          "Only the edges of everything (Shift+Z). The buttons in the 3D view's corner have the other styles."))
                v->shading = v->shading == SceneRenderer::Shading::Wireframe ? SceneRenderer::Shading::Material : SceneRenderer::Shading::Wireframe;
            if (bigButton("Add View", Icons::Id::Workspace, false, true, "Another 3D view with its own camera. Drag its tab anywhere."))
                addViewport();
            if (bigButton("4 Views", Icons::Id::Workspace, m_moreViews.size() >= 3, true,
                          "Like Blender's Quad View: your view plus flat views from the top, front and right (Ctrl+Alt+Q)"))
                quadView();
            if (bigButton("Reset Workspace", Icons::Id::Workspace, false, true, "Put every panel back where it started and close the extra views"))
                resetWorkspace();
        }
        if (Group g("Other", kMore); g) {
            if (bigButton("Script Analysis", Icons::Id::Script, m_scriptEditor->analysisShown(), true,
                          "Find mistakes in every script without pressing Play"))
                m_scriptEditor->showAnalysis();
            if (bigButton("Blocks", Icons::Id::Script, m_showBlocks, true, "Visual Scripting: make scripts by connecting blocks"))
                m_showBlocks = !m_showBlocks;
            if (bigButton("Materials", Icons::Id::Lighting, m_showMaterialEditor, true,
                          "Material Editor: make your own materials from pictures (colours, bumps, shine)"))
                m_showMaterialEditor = !m_showMaterialEditor;
            if (bigButton("AI Activity", Icons::Id::CommandBar, m_showAiActivity, true,
                          "Everything the AI assistant did, what it changed (undo it all in one click),\nand its requests to delete things"))
                m_showAiActivity = !m_showAiActivity;
            if (bigButton("Script History", Icons::Id::Output, m_showScriptHistory, true,
                          "Record what your scripts change while you playtest, and see why something changed"))
                m_showScriptHistory = !m_showScriptHistory;
            if (bigButton("Shortcuts", Icons::Id::Keyboard, m_showShortcuts, true, "Every keyboard shortcut (F1)"))
                m_showShortcuts = !m_showShortcuts;
            if (bigButton("Settings", Icons::Id::Settings, false, true, "Graphics and frame rate")) m_showSettings = true;
            if (bigButton("Reset Camera", Icons::Id::Workspace, false, true)) m_viewport->resetCamera();
        }
        break;
    }
    }
    };
    drawTab();
    // Simple layout: what the tab left out waits behind one "More" button.
    if (g_simple && g_moreGroups > 0) {
        if (bigButton("More", Icons::Id::More, ImGui::IsPopupOpen("##ribbonmore"), true,
                      "The rest of this tab's buttons.\n(VIEW > Advanced puts every button back on the tab.)"))
            ImGui::OpenPopup("##ribbonmore");
        if (m_openRibbonMore) { m_openRibbonMore = false; ImGui::OpenPopup("##ribbonmore"); }
        // Under the ribbon, its right edge at the window's (it can be wide).
        ImGui::SetNextWindowPos(ImVec2(origin.x + width - 6, origin.y + tabsH + ribbonH), ImGuiCond_Always, ImVec2(1.0f, 0.0f));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(10, 6));
        ImGui::PushStyleColor(ImGuiCol_PopupBg, ImGui::ColorConvertU32ToFloat4(kRibbonBg));
        if (ImGui::BeginPopup("##ribbonmore")) {
            g_morePass = true;
            drawTab();
            g_morePass = false;
            ImGui::Dummy(ImVec2(1, 82));
            ImGui::EndPopup();
        }
        ImGui::PopStyleColor();
        ImGui::PopStyleVar();
    }
    ImGui::PopStyleVar();
    ImGui::SetCursorScreenPos(ImVec2(origin.x, origin.y + tabsH + ribbonH));
    ImGui::Dummy(ImVec2(0, 0));
}

// The PLUGINS tab: every plugin's buttons, plus the plugin and audio Library.
void Editor::renderPluginsTab() {
    if (g_morePass) return;   // (nothing of this tab is behind More)
    auto& list = m_plugins->list();
    for (size_t i = 0; i < list.size(); ++i) {
        Plugins::Plugin& p = *list[i];
        Group g(p.name.c_str());
        if (p.buttons.empty()) {
            bigButton(p.error.empty() ? "(no buttons)" : "Error", Icons::Id::Script, false, false,
                      p.error.empty() ? "This plugin didn't add any buttons" : p.error.c_str());
        }
        for (size_t b = 0; b < p.buttons.size(); ++b) {
            ImGui::PushID((int)(i * 100 + b));
            if (bigButton(p.buttons[b].label.c_str(), Icons::Id::Insert, false, !m_playing,
                          p.buttons[b].tip.empty() ? nullptr : p.buttons[b].tip.c_str()))
                m_plugins->click(i, b);
            ImGui::PopID();
        }
    }
    if (Group g("Make"); g) {
        if (bigButton("New", Icons::Id::Script, false, !m_playing, "Make a new plugin: a Script you change right here in Studio"))
            newPluginScript();
        if (bigButton("Publish", Icons::Id::Export, m_showPublishPlugin, true, "Share a plugin in the Library, or update one you shared")) {
            if (m_showPublishPlugin) m_showPublishPlugin = false;
            else openPublishPlugin("");
        }
    }
    Group g("Manage");
    if (bigButton("Library", Icons::Id::Toolbox, m_showPluginLibrary, true, "Get plugins and audio people uploaded"))
        m_showPluginLibrary = !m_showPluginLibrary;
    if (bigButton("Reload", Icons::Id::Rotate, false, true, "Load the plugins folder again")) m_plugins->reload();
    std::string where = "Open the plugins folder:\n" + Plugins::folder().string();
    if (bigButton("Folder", Icons::Id::Folder, false, true, where.c_str())) Plugins::showFolder();
}
