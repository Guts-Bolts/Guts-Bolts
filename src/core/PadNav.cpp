#include "PadNav.h"
#include "Pad.h"
#include <imgui_internal.h>
#include <algorithm>
#include <cmath>

namespace PadNav {

const char* label(Button b) {
    switch (b) {
    case Button::A: return "A";
    case Button::B: return "B";
    case Button::X: return "X";
    case Button::Y: return "Y";
    case Button::LB: return "LB";
    case Button::RB: return "RB";
    case Button::LT: return "LT";
    case Button::RT: return "RT";
    case Button::Menu: return "Menu";
    case Button::View: return "View";
    case Button::DpadUp: return "Up";
    case Button::DpadDown: return "Down";
    case Button::DpadLeft: return "Left";
    case Button::DpadRight: return "Right";
    case Button::LStick: return "L";
    case Button::RStick: return "R";
    }
    return "?";
}

bool round(Button b) {
    switch (b) {
    case Button::LB: case Button::RB: case Button::LT: case Button::RT: case Button::Menu: case Button::View: return false;
    default: return true;
    }
}

int nextTab(int tab, int count, int dir) {
    if (count <= 0) return 0;
    return ((tab + dir) % count + count) % count;
}

bool tabStep(int& tab, int count) {
    if (count <= 1 || !Pad::connected()) return false;
    int dir = 0;
    if (ImGui::IsKeyPressed(ImGuiKey_GamepadL1, true) || ImGui::IsKeyPressed(ImGuiKey_GamepadL2, false)) dir -= 1;
    if (ImGui::IsKeyPressed(ImGuiKey_GamepadR1, true) || ImGui::IsKeyPressed(ImGuiKey_GamepadR2, false)) dir += 1;
    if (!dir) return false;
    tab = nextTab(tab, count, dir);
    return true;
}

namespace {
ImU32 faceColour(Button b, int a) {
    switch (b) {
    case Button::A: return IM_COL32(110, 205, 90, a);
    case Button::B: return IM_COL32(240, 90, 80, a);
    case Button::X: return IM_COL32(80, 150, 240, a);
    case Button::Y: return IM_COL32(245, 200, 60, a);
    default: return IM_COL32(235, 238, 245, a);
    }
}

// The D-pad buttons draw as a little arrow instead of a word.
bool arrow(Button b, ImGuiDir* dir) {
    switch (b) {
    case Button::DpadUp: *dir = ImGuiDir_Up; return true;
    case Button::DpadDown: *dir = ImGuiDir_Down; return true;
    case Button::DpadLeft: *dir = ImGuiDir_Left; return true;
    case Button::DpadRight: *dir = ImGuiDir_Right; return true;
    default: return false;
    }
}

float glyphWidth(Button b, float size) {
    if (round(b)) return size;
    const float ts = ImGui::CalcTextSize(label(b)).x * (size * 0.62f / ImGui::GetFontSize());
    return std::max(size * 1.5f, ts + size * 0.8f);
}

float defaultSize(float size) { return size > 0.0f ? size : std::round(ImGui::GetFontSize() * 1.35f); }
} // namespace

float hintWidth(Button b, const char* text, float size) {
    size = defaultSize(size);
    float w = glyphWidth(b, size);
    if (text && *text) w += size * 0.3f + ImGui::CalcTextSize(text).x;
    return w;
}

float drawHint(ImDrawList* dl, ImVec2 pos, Button b, const char* text, float size, float alpha) {
    size = defaultSize(size);
    const int a = (int)(255 * std::clamp(alpha, 0.0f, 1.0f));
    const float gw = glyphWidth(b, size);
    const ImVec2 lo(std::round(pos.x), std::round(pos.y)), hi(lo.x + gw, lo.y + size);
    // A dark button with a light rim, the label (or arrow) in its colour.
    dl->AddRectFilled(lo, hi, IM_COL32(18, 20, 26, (int)(a * 0.85f)), size * 0.5f);
    dl->AddRect(lo, hi, IM_COL32(255, 255, 255, (int)(a * 0.55f)), size * 0.5f, 0, 1.5f);
    ImGuiDir dir;
    if (arrow(b, &dir)) {
        const ImVec2 c((lo.x + hi.x) * 0.5f, (lo.y + hi.y) * 0.5f);
        const float r = size * 0.22f;
        ImVec2 p0, p1, p2;
        switch (dir) {
        case ImGuiDir_Up:    p0 = ImVec2(c.x, c.y - r); p1 = ImVec2(c.x + r, c.y + r * 0.7f); p2 = ImVec2(c.x - r, c.y + r * 0.7f); break;
        case ImGuiDir_Down:  p0 = ImVec2(c.x, c.y + r); p1 = ImVec2(c.x - r, c.y - r * 0.7f); p2 = ImVec2(c.x + r, c.y - r * 0.7f); break;
        case ImGuiDir_Left:  p0 = ImVec2(c.x - r, c.y); p1 = ImVec2(c.x + r * 0.7f, c.y - r); p2 = ImVec2(c.x + r * 0.7f, c.y + r); break;
        default:             p0 = ImVec2(c.x + r, c.y); p1 = ImVec2(c.x - r * 0.7f, c.y + r); p2 = ImVec2(c.x - r * 0.7f, c.y - r); break;
        }
        dl->AddTriangleFilled(p0, p1, p2, faceColour(b, a));
    } else {
        ImFont* font = ImGui::GetFont();
        const float fs = size * 0.62f;
        const char* l = label(b);
        const ImVec2 ls = font->CalcTextSizeA(fs, FLT_MAX, 0.0f, l);
        dl->AddText(font, fs, ImVec2(std::round(lo.x + (gw - ls.x) * 0.5f), std::round(lo.y + (size - ls.y) * 0.5f)), faceColour(b, a), l);
    }
    float w = gw;
    if (text && *text) {
        const ImVec2 ts = ImGui::CalcTextSize(text);
        const ImVec2 tp(std::round(hi.x + size * 0.3f), std::round(lo.y + (size - ts.y) * 0.5f));
        dl->AddText(ImVec2(tp.x + 1, tp.y + 1), IM_COL32(0, 0, 0, (int)(a * 0.6f)), text);   // (a soft shadow, for over the game)
        dl->AddText(tp, IM_COL32(255, 255, 255, a), text);
        w += size * 0.3f + ts.x;
    }
    return w;
}

void drawHintRow(ImDrawList* dl, float minX, float maxX, float y, const Hint* hints, int n, float size) {
    size = defaultSize(size);
    // (A hint with no text sits close to the next one: "LB RB Tabs".)
    auto gap = [&](int i) { return i == 0 ? 0.0f : (hints[i - 1].text && *hints[i - 1].text) ? size * 0.9f : size * 0.25f; };
    float total = 0.0f;
    for (int i = 0; i < n; ++i) total += hintWidth(hints[i].b, hints[i].text, size) + gap(i);
    float x = std::max(minX, (minX + maxX - total) * 0.5f);
    for (int i = 0; i < n; ++i) {
        x += gap(i);
        x += drawHint(dl, ImVec2(x, y), hints[i].b, hints[i].text, size);
    }
}

void ringRect(ImVec2 min, ImVec2 max, float pulse, ImVec2* outMin, ImVec2* outMax) {
    const float grow = 4.0f + 2.0f * std::clamp(pulse, 0.0f, 1.0f);
    *outMin = ImVec2(min.x - grow, min.y - grow);
    *outMax = ImVec2(max.x + grow, max.y + grow);
}

void drawFocusRing() {
    ImGuiContext* ctx = ImGui::GetCurrentContext();
    if (!ctx || !Pad::inUse()) return;
    ImGuiContext& g = *ctx;
    ImGuiWindow* w = g.NavWindow;
    if (!g.NavCursorVisible || !g.NavId || !g.NavIdIsAlive || !w || !w->WasActive || w->Hidden) return;
    if (w->Flags & ImGuiWindowFlags_NoNavInputs) return;
    const ImRect r = ImGui::WindowRectRelToAbs(w, w->NavRectRel[g.NavLayer]);
    if (r.GetWidth() < 1.0f || r.GetHeight() < 1.0f) return;
    // A gentle breathing pulse, so the eye finds it.
    const float pulse = 0.5f + 0.5f * std::sin((float)ImGui::GetTime() * 5.0f);
    ImVec2 lo, hi;
    ringRect(r.Min, r.Max, pulse, &lo, &hi);
    const float rounding = g.Style.FrameRounding + 5.0f;
    // Clipped to the window it belongs to (the selected window is the one on top).
    ImGuiWindow* root = w->RootWindow ? w->RootWindow : w;
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    dl->PushClipRect(ImVec2(root->Pos.x - 8, root->Pos.y - 8), ImVec2(root->Pos.x + root->Size.x + 8, root->Pos.y + root->Size.y + 8), false);
    const ImVec4 c = g.Style.Colors[ImGuiCol_NavCursor];
    const int R = (int)(c.x * 255), G = (int)(c.y * 255), B = (int)(c.z * 255);
    dl->AddRect(ImVec2(lo.x - 3, lo.y - 3), ImVec2(hi.x + 3, hi.y + 3), IM_COL32(R, G, B, (int)(50 + 40 * pulse)), rounding + 3.0f, 0, 6.0f);   // soft glow
    dl->AddRect(lo, hi, IM_COL32(255, 255, 255, (int)(200 + 55 * pulse)), rounding, 0, 3.0f);                                               // bright ring
    dl->PopClipRect();
}

} // namespace PadNav
