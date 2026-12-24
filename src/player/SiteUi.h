#pragma once
#include "../renderer/Textures.h"
// The Guts&Bolts site's look: colours, buttons and drawings shared by the site's
// pages (PlayerApp.cpp, PlayerOnline.cpp). The colours come from core/Brand.h, the
// same ones the website uses, so the Player and the site match.
#include <imgui.h>
#include <imgui_internal.h>
#include "../core/Brand.h"
#include <algorithm>
#include <cmath>
#include <ctime>
#include "../game/Catalog.h"
#include "../online/AssetCache.h"
#include <set>

namespace Site {

inline const ImVec4 kAccent   = Brand::kRed;
inline const ImVec4 kGreen    = Brand::kGreen;
inline const ImVec4 kCardBg   = Brand::kDarkBg2;
inline const ImVec4 kTopBarBg = Brand::kDarkDeep;

// A coloured button like the site's .btn.blue / .btn.green: a soft top-to-bottom
// shine, a glow under it when you point at it, white text, rounded corners.
inline bool bigButton(const char* label, ImVec4 col, ImVec2 size = ImVec2(0, 0)) {
    auto lift = [](ImVec4 c, float k) { return ImVec4(std::min(1.0f, c.x + k), std::min(1.0f, c.y + k), std::min(1.0f, c.z + k), c.w); };
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1, 1, 1, 1));
    ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(0, 0, 0, 0));
    // Draw the colour first (behind the label), sized like the button will be.
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 ts = ImGui::CalcTextSize(label, nullptr, true);
    const ImVec2 pad = ImGui::GetStyle().FramePadding;
    const ImVec2 sz = ImGui::CalcItemSize(size, ts.x + pad.x * 2.0f, ts.y + pad.y * 2.0f);
    const ImVec2 p = ImGui::GetCursorScreenPos();
    // Lit up when the mouse points at it, or when a controller has it selected.
    const bool padOn = GImGui->NavCursorVisible && GImGui->NavId != 0 && GImGui->NavId == ImGui::GetID(label);
    const bool hover = padOn || (ImGui::IsMouseHoveringRect(p, ImVec2(p.x + sz.x, p.y + sz.y)) && ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem));
    const bool held = hover && ImGui::IsMouseDown(ImGuiMouseButton_Left);
    const float rounding = ImGui::GetStyle().FrameRounding;
    const ImVec2 a = held ? ImVec2(p.x + 1, p.y + 1) : p, b(p.x + sz.x - (held ? 1 : 0), p.y + sz.y - (held ? 1 : 0));
    if (hover && !held) Brand::shadow(dl, a, b, rounding, 12.0f, 0.22f);
    ImVec4 top = held ? col : lift(col, hover ? 0.10f : 0.06f), bottom = held ? lift(col, -0.08f) : lift(col, -0.05f);
    top.w *= ImGui::GetStyle().Alpha; bottom.w *= ImGui::GetStyle().Alpha;   // greyed out (BeginDisabled) fades too
    Brand::gradientRect(dl, a, b, ImGui::ColorConvertFloat4ToU32(top), ImGui::ColorConvertFloat4ToU32(bottom), rounding, true);
    dl->AddLine(ImVec2(a.x + rounding * 0.7f, a.y + 1), ImVec2(b.x - rounding * 0.7f, a.y + 1), IM_COL32(255, 255, 255, (int)(45 * ImGui::GetStyle().Alpha)));
    const bool r = ImGui::Button(label, size);
    ImGui::PopStyleColor(5);
    return r;
}

// Inside a popup: was it just tapped / clicked outside? (Phones have no Esc key, so
// tapping the dark area around a popup should close it.) Only for the top popup,
// and not on the frame it opened (that click is the one that opened it).
inline bool tappedOutside() {
    ImGuiContext& g = *GImGui;
    ImGuiWindow* w = ImGui::GetCurrentWindow();
    if (ImGui::IsWindowAppearing() || g.OpenPopupStack.empty() || g.OpenPopupStack.back().Window != w) return false;
    if (!ImGui::IsMouseClicked(ImGuiMouseButton_Left)) return false;
    ImVec2 m = ImGui::GetIO().MousePos;
    return m.x < w->Pos.x || m.y < w->Pos.y || m.x > w->Pos.x + w->Size.x || m.y > w->Pos.y + w->Size.y;
}

// Tall (portrait) phone screen?
inline bool portraitScreen() { const ImVec2 d = ImGui::GetIO().DisplaySize; return d.y > d.x; }
// A dialog width that still fits on a narrow phone screen.
inline float fitWidth(float want) { return std::min(want, ImGui::GetIO().DisplaySize.x - 24.0f); }


// --- The site's look (red and white, like website/app/polish.css) ---------------------
// (The namespace kept its old name, "Classic", so the pages didn't all have to change.)
namespace Classic {
// The colours change with the season (seasonal() below), so they aren't constants.
// kSky*: behind the page box (light grey, with a soft red glow at the top like the site).
inline ImU32  kSkyTop    = IM_COL32(246, 226, 229, 255);
inline ImU32  kSkyBottom = IM_COL32(242, 243, 245, 255);
// kNav*: the dark red strip with the page tabs; kBar*: the red bar with the logo.
inline ImU32  kNavTop    = IM_COL32(161, 15, 25, 255);
inline ImU32  kNavBottom = IM_COL32(143, 13, 22, 255);
inline ImU32  kNavLine   = IM_COL32(120, 10, 18, 255);
inline ImU32  kBarLeft   = IM_COL32(236, 42, 53, 255);
inline ImU32  kBarRight  = IM_COL32(161, 15, 25, 255);
inline ImU32  kStripeA   = IM_COL32(255, 255, 255, 255);   // the page box (white)
inline ImU32  kStripeB   = IM_COL32(255, 255, 255, 255);
inline ImU32  kLogo      = IM_COL32(222, 34, 28, 255);
inline const ImVec4 kInk       = Brand::kInk;
inline const ImVec4 kInkDim    = Brand::kMuted;
inline ImVec4 kLink      = Brand::kLink;
inline const ImVec4 kPlay      = Brand::kGreen;
// kBlue is the main button colour. It was blue on the 2011 site; now it's the site's red.
inline ImVec4 kBlue      = Brand::kRed;
inline ImVec4 kTitle     = Brand::kInk;
inline ImVec4 kTitleOn   = Brand::kRed;
// Window title bars: white, like the site's popups, so the dark text stays readable.
inline ImVec4 kTitleBar   = Brand::kPanel;
inline ImVec4 kTitleBarOn = Brand::kPanel;
inline ImVec4 kSoft       = Brand::kRedSoft;   // the active tab / selected row tint
inline bool   gutstober  = false;   // dressed up for Halloween right now

// Gutstober (October, like the website): orange and purple, unless turned off in Settings.
inline void seasonal(bool on) {
    if (on == gutstober) return;
    gutstober = on;
    if (on) {
        kSkyTop = IM_COL32(253, 230, 205, 255); kSkyBottom = IM_COL32(245, 240, 246, 255);
        kNavTop = IM_COL32(74, 26, 104, 255);   kNavBottom = IM_COL32(58, 18, 84, 255);
        kNavLine = IM_COL32(40, 10, 60, 255);
        kBarLeft = IM_COL32(255, 138, 28, 255); kBarRight = IM_COL32(201, 94, 5, 255);
        kLogo = IM_COL32(255, 138, 28, 255);
        kLink = {0.42f, 0.18f, 0.70f, 1.0f};    kBlue = Brand::rgb(234, 88, 12);
        kTitle = {0.29f, 0.11f, 0.41f, 1.0f};   kTitleOn = Brand::rgb(234, 88, 12);
        kSoft = Brand::rgb(234, 88, 12, 0.12f);
    } else {
        kSkyTop = IM_COL32(246, 226, 229, 255); kSkyBottom = IM_COL32(242, 243, 245, 255);
        kNavTop = IM_COL32(161, 15, 25, 255);   kNavBottom = IM_COL32(143, 13, 22, 255);
        kNavLine = IM_COL32(120, 10, 18, 255);
        kBarLeft = IM_COL32(236, 42, 53, 255);  kBarRight = IM_COL32(161, 15, 25, 255);
        kLogo = IM_COL32(222, 34, 28, 255);
        kLink = Brand::kLink;                    kBlue = Brand::kRed;
        kTitle = Brand::kInk;                    kTitleOn = Brand::kRed;
        kSoft = Brand::kRedSoft;
    }
}
// Is it Gutstober (October, your own clock)?
inline bool isOctober() {
    std::time_t t = std::time(nullptr);
    std::tm tm = *std::localtime(&t);
    return tm.tm_mon == 9;
}
// The logo picture showing right now (the season's, like the website: see website/seasons.js).
inline const char* logoId = Textures::kLogoPicture;
// The season by your own clock, like the website: Halloween all October, autumn all
// November, Christmas from 1 December to 6 January. `on` = the Settings switch.
inline void season(bool on) {
    std::time_t t = std::time(nullptr);
    std::tm tm = *std::localtime(&t);
    const int md = (tm.tm_mon + 1) * 100 + tm.tm_mday;
    const char* logo = Textures::kLogoPicture;
    if (on && md >= 1001 && md <= 1031) logo = Textures::kLogoHalloweenPicture;
    else if (on && md >= 1101 && md <= 1130) logo = Textures::kLogoAutumnPicture;
    else if (on && (md >= 1201 || md <= 106)) logo = Textures::kLogoChristmasPicture;
    logoId = logo;
    seasonal(logo == Textures::kLogoHalloweenPicture);   // Gutstober colours too
}

// A pumpkin (an orange ball with ridges, a stem and a glowing face), drawn, not a picture.
inline void pumpkin(ImDrawList* dl, ImVec2 c, float r) {
    dl->AddEllipseFilled(c, ImVec2(r * 1.25f, r), IM_COL32(227, 106, 5, 255), 0.0f, 28);
    for (float k : {-0.55f, 0.0f, 0.55f})
        dl->AddEllipse(ImVec2(c.x + k * r * 0.8f, c.y), ImVec2(r * 0.45f, r * 0.98f), IM_COL32(150, 60, 0, 200), 0.0f, 20, 1.5f);
    dl->AddEllipseFilled(ImVec2(c.x - r * 0.25f, c.y - r * 0.35f), ImVec2(r * 0.45f, r * 0.3f), IM_COL32(255, 170, 70, 90), 0.0f, 16);
    dl->AddRectFilled(ImVec2(c.x - r * 0.1f, c.y - r * 1.35f), ImVec2(c.x + r * 0.12f, c.y - r * 0.8f), IM_COL32(79, 122, 30, 255), 2.0f);
    const ImU32 glow = IM_COL32(255, 224, 102, 255);
    dl->AddTriangleFilled(ImVec2(c.x - r * 0.55f, c.y - r * 0.05f), ImVec2(c.x - r * 0.3f, c.y - r * 0.45f), ImVec2(c.x - r * 0.1f, c.y - r * 0.05f), glow);
    dl->AddTriangleFilled(ImVec2(c.x + r * 0.1f, c.y - r * 0.05f), ImVec2(c.x + r * 0.3f, c.y - r * 0.45f), ImVec2(c.x + r * 0.55f, c.y - r * 0.05f), glow);
    dl->PathArcTo(ImVec2(c.x, c.y + r * 0.05f), r * 0.6f, 0.35f, 2.8f, 12);
    dl->PathStroke(glow, 0, r * 0.16f);
}
// A bat, flapping (t = seconds).
inline void bat(ImDrawList* dl, ImVec2 c, float s, float t) {
    const float flap = 0.35f + 0.65f * (0.5f + 0.5f * std::sin(t * 9.0f));
    const ImU32 col = IM_COL32(20, 8, 28, 255);
    dl->AddCircleFilled(c, s * 0.18f, col);
    for (int side : {-1, 1}) {
        ImVec2 tip(c.x + side * s, c.y - s * 0.5f * flap), mid(c.x + side * s * 0.55f, c.y + s * 0.15f);
        dl->AddTriangleFilled(c, tip, mid, col);
        dl->AddTriangleFilled(mid, tip, ImVec2(c.x + side * s * 0.8f, c.y + s * 0.05f), col);
    }
}

// Dark text and light widgets for the white page box (the site's light look:
// white text boxes with a grey hairline, soft grey buttons, red ticks and sliders).
inline void pushLight() {
    ImGui::PushStyleColor(ImGuiCol_Text, kInk);
    ImGui::PushStyleColor(ImGuiCol_TextDisabled, kInkDim);
    ImGui::PushStyleColor(ImGuiCol_FrameBg, Brand::kPanel);
    ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, Brand::kPanel2);
    ImGui::PushStyleColor(ImGuiCol_FrameBgActive, Brand::kPanel);
    ImGui::PushStyleColor(ImGuiCol_Button, Brand::kPanel);
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, Brand::kPanel2);
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, Brand::rgb(234, 236, 240));
    ImGui::PushStyleColor(ImGuiCol_Border, Brand::kLineStrong);
    ImGui::PushStyleColor(ImGuiCol_Separator, Brand::kLine);
    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_CheckMark, kBlue);
#if IMGUI_VERSION_NUM >= 19301
    ImGui::PushStyleColor(ImGuiCol_CheckboxSelectedBg, Brand::kPanel);   // ticked boxes stay light too
#else
    ImGui::PushStyleColor(ImGuiCol_FrameBg, Brand::kPanel);   // (keeps the count the same on older ImGui)
#endif
    ImGui::PushStyleColor(ImGuiCol_ScrollbarBg, ImVec4(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_ScrollbarGrab, Brand::kLineStrong);
    // Popups, dropdowns and tooltips opened on the light pages are light too (the
    // dark default boxes with this dark text were unreadable).
    ImGui::PushStyleColor(ImGuiCol_PopupBg, ImVec4(1, 1, 1, 0.99f));
    ImGui::PushStyleColor(ImGuiCol_Header, kSoft);
    ImGui::PushStyleColor(ImGuiCol_HeaderHovered, Brand::kPanel2);
    ImGui::PushStyleColor(ImGuiCol_HeaderActive, ImVec4(kSoft.x, kSoft.y, kSoft.z, 0.2f));
    ImGui::PushStyleColor(ImGuiCol_TitleBg, kTitleBar);
    ImGui::PushStyleColor(ImGuiCol_TitleBgActive, kTitleBarOn);
    ImGui::PushStyleColor(ImGuiCol_TitleBgCollapsed, kTitleBar);
    ImGui::PushStyleColor(ImGuiCol_SliderGrab, kBlue);
    ImGui::PushStyleColor(ImGuiCol_ModalWindowDimBg, ImVec4(0.06f, 0.07f, 0.09f, 0.45f));
    // Windows opened from the light pages (the Terms window, the leaderboard menu)
    // get a white box too: dark text on the dark default window was unreadable.
    ImGui::PushStyleColor(ImGuiCol_WindowBg, Brand::kPanel);
    ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, Brand::kRadiusSm);
}
inline void popLight() {
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor(25);
}

// A coloured button (red, green...) with white text.
inline bool button(const char* label, ImVec4 col, ImVec2 size = ImVec2(0, 0)) {
    ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0.0f);
    bool r = bigButton(label, col, size);
    ImGui::PopStyleVar();
    return r;
}

// A tab like the site's .tabs .btn: a pill, red with white text for the one you're on,
// white with a hairline for the others.
inline bool tab(const char* label, bool on, ImVec2 size = ImVec2(0, 0)) {
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, Brand::kPill);
    const bool r = on ? button(label, kBlue, size) : ImGui::Button(label, size);
    ImGui::PopStyleVar();
    return r;
}

// "See all »" at the right end of a section title, like the site's h2 links: small,
// grey, red when you point at it. Call it right after the title.
inline bool seeAll(const char* id, const char* label = "See all \xC2\xBB") {
    const ImVec2 ts = ImGui::CalcTextSize(label);
    ImGui::SameLine(ImGui::GetContentRegionMax().x - ts.x);
    ImGui::PushID(id);
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const bool clicked = ImGui::InvisibleButton("##seeall", ts);
    const bool hover = ImGui::IsItemHovered();
    ImGui::GetWindowDrawList()->AddText(p, Brand::u32(hover ? kBlue : kInkDim), label);
    if (hover) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    ImGui::PopID();
    return clicked;
}

// A box on the page, like the site's .box with a title (.box > .boxhead): white,
// rounded, a hairline border, the title with its red bar on a strip across the top
// and a hairline under it. `seeAllClicked` (optional) adds a "See all »" link on the
// right of the title. Always pair with endBox().
inline void beginBox(const char* id, const char* title, bool* seeAllClicked = nullptr) {
    ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, Brand::kRadiusMd);
    ImGui::PushStyleVar(ImGuiStyleVar_ChildBorderSize, 1.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(20.0f, 0.0f));
    ImGui::PushStyleColor(ImGuiCol_ChildBg, Brand::kPanel);
    ImGui::PushStyleColor(ImGuiCol_Border, Brand::kLine);
    ImGui::BeginChild(id, ImVec2(0, 0), ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_AlwaysUseWindowPadding,
                      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    ImGui::SetCursorPosY(14.0f);
    Brand::sectionTitle(title, 1.05f);
    if (seeAllClicked) *seeAllClicked = seeAll(id);
    const float lineY = ImGui::GetCursorScreenPos().y + 6.0f;
    const ImVec2 wp = ImGui::GetWindowPos(), ws = ImGui::GetWindowSize();
    ImGui::GetWindowDrawList()->AddLine(ImVec2(wp.x + 1, lineY), ImVec2(wp.x + ws.x - 1, lineY), Brand::u32(Brand::kLine));
    ImGui::Dummy(ImVec2(0, 16.0f));
}
inline void endBox() {
    ImGui::Dummy(ImVec2(0, 10.0f));
    ImGui::EndChild();
    ImGui::PopStyleColor(2);
    ImGui::PopStyleVar(3);
    ImGui::Dummy(ImVec2(0, 4.0f));   // the site's 14px between boxes (with the item spacing)
}

// The dark see-through layer behind a popup, like the site's .modal backdrop. Call it
// just before the popup's window. Gives back true when it was clicked (close the popup).
inline bool dimBackdrop(const char* id) {
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(vp->Pos);
    ImGui::SetNextWindowSize(vp->Size);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(10 / 255.0f, 12 / 255.0f, 16 / 255.0f, 0.5f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::Begin(id, nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                                  ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoDocking);
    // (No "never bring to front" flag here: ImGui would then draw it under the page.)
    const bool clicked = ImGui::IsWindowHovered() && ImGui::IsMouseClicked(ImGuiMouseButton_Left);
    ImGui::End();
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor();
    return clicked;
}

// The page box: white, rounded, with a hairline border (it used to be striped).
inline void stripes(ImDrawList* dl, ImVec2 a, ImVec2 b) {
    dl->AddRectFilled(a, b, kStripeA, Brand::kRadiusLg);
    dl->AddRect(a, b, Brand::u32(Brand::kLine), Brand::kRadiusLg);
}

// Big chunky logo text with an outline, like the old logo.
inline void logo(ImDrawList* dl, ImVec2 p, float size, const char* text) {
    ImFont* f = ImGui::GetFont();
    for (int dx = -3; dx <= 3; ++dx)
        for (int dy = -3; dy <= 3; ++dy)
            if (dx * dx + dy * dy >= 4)
                dl->AddText(f, size, ImVec2(p.x + dx, p.y + dy + 2), IM_COL32(40, 10, 10, 255), text);
    for (int dx = -2; dx <= 2; ++dx)
        for (int dy = -2; dy <= 2; ++dy)
            dl->AddText(f, size, ImVec2(p.x + dx, p.y + dy), IM_COL32(255, 255, 255, 255), text);
    dl->AddText(f, size, p, kLogo, text);
}

// How wide the logo picture is when drawn `height` tall.
inline float logoPictureWidth(float height) {
    int w = 0, h = 0;
    if (!Textures::size(logoId, w, h) || h <= 0) return height * 3.0f;
    return height * (float)w / (float)h;
}

// The Guts & Bolts logo picture (assets/logo/logo.png, or the season's), `height` tall with its
// top-left corner at `p`. Gives back how wide it was. `alpha` fades it in.
inline float logoPicture(ImDrawList* dl, ImVec2 p, float height, float alpha = 1.0f) {
    const float w = logoPictureWidth(height);
    if (unsigned tex = Textures::get(logoId))
        dl->AddImage((ImTextureID)(intptr_t)tex, p, ImVec2(p.x + w, p.y + height), ImVec2(0, 1), ImVec2(1, 0),
                     IM_COL32(255, 255, 255, (int)(255 * std::clamp(alpha, 0.0f, 1.0f))));
    else   // (can't happen: it's baked in, but just in case) the old text logo
        logo(dl, p, height * 0.6f, "GUTS&BOLTS");
    return w;
}
} // namespace Classic
// An item's picture ("gb:<id>"): asks the server for it the first time (it shows
// up by itself once it has downloaded).
inline unsigned itemPicture(const std::string& image) {
    if (image.empty()) return 0;
    unsigned tex = Textures::get(image);
    static std::set<std::string> asked;
    if (!tex && image.rfind("gb:", 0) == 0 && asked.insert(image).second) Online::download(image.substr(3));
    return tex;
}

} // namespace Site
