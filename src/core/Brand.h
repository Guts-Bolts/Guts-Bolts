#pragma once
// The Guts&Bolts look in one place for the Player: the same colours, corners and
// spacing as the website. The shared values come from BrandTokens.h, which is made
// from design/tokens.json (the same file the website's tokens.css is made from), so
// the Player and the site always match. To change a shared colour, edit
// design/tokens.json and run `node tools/design/tokens.mjs` (docs/design-match.md).
// The Player-only shades below (hover, the red bar's gradient, dark menu frames) are
// worked out from those.
//
//   Site token        here
//   --gb-red #e11d2a  kRed        (buttons, the active tab, highlights)
//   --gb-red-2        kRedDark    (pressed buttons, the nav strip's bottom)
//   --link  #c8141f   kLink
//   --panel #ffffff   kPanel      (page boxes and cards)
//   --panel2          kPanel2     (hovered rows, soft buttons)
//   --bg    #f2f3f5   kPageBg     (behind the page box)
//   --text  #15171c   kInk
//   --muted #6b7280   kMuted
//   --line  #e5e7eb   kLine       (hairline borders)
//   --green #16a34a   kGreen      (Play, Claim, Join)
#include <imgui.h>
#include <imgui_internal.h>   // (ShadeVertsLinearColorGradientKeepAlpha: gradients on rounded boxes)
#include "BrandTokens.h"
#include "BrandFonts.h"

namespace Brand {

constexpr ImVec4 rgb(int r, int g, int b, float a = 1.0f) { return ImVec4(r / 255.0f, g / 255.0f, b / 255.0f, a); }
constexpr ImVec4 rgb(BrandTokens::Rgba c) { return rgb(c.r, c.g, c.b, c.a); }   // a shared site token
inline ImU32 u32(const ImVec4& c) { return ImGui::ColorConvertFloat4ToU32(c); }

// --- Light pages (the site's default look) -----------------------------------------
inline constexpr ImVec4 kRed       = rgb(BrandTokens::gbRed);
inline constexpr ImVec4 kRedHover  = rgb(BrandTokens::darkBlue);   // the lighter red (the site's dark-mode red)
inline constexpr ImVec4 kRedDark   = rgb(BrandTokens::gbRed2);
inline constexpr ImVec4 kRedSoft   = rgb(BrandTokens::gbRedSoft);
inline constexpr ImVec4 kLink      = rgb(BrandTokens::link);
inline constexpr ImVec4 kGreen     = rgb(BrandTokens::green);
inline constexpr ImVec4 kGreenHover= rgb(43, 200, 102);
inline constexpr ImVec4 kGold      = rgb(BrandTokens::gold);
inline constexpr ImVec4 kPanel     = rgb(BrandTokens::panel);
inline constexpr ImVec4 kPanel2    = rgb(BrandTokens::panel2);
inline constexpr ImVec4 kPageBg    = rgb(BrandTokens::bg);
inline constexpr ImVec4 kInk       = rgb(BrandTokens::text);
inline constexpr ImVec4 kMuted     = rgb(BrandTokens::muted);
inline constexpr ImVec4 kLine      = rgb(BrandTokens::line);
inline constexpr ImVec4 kLineStrong= rgb(BrandTokens::lineStrong);

// The red top bar and the darker nav strip under it (like the site's header).
inline constexpr ImVec4 kBarLeft   = rgb(BrandTokens::bar1);   // the site's .topbar gradient: --bar-1
inline constexpr ImVec4 kBarRight  = rgb(BrandTokens::bar3);   // ...to --bar-3
inline constexpr ImVec4 kNavTop    = rgb(BrandTokens::nav1);   // the .nav strip: --nav-1
inline constexpr ImVec4 kNavBottom = rgb(BrandTokens::nav2);   // ...to --nav-2

// --- Dark (in-game menus, chat and overlays, drawn over the 3D world) ---------------
inline constexpr ImVec4 kDarkRed     = rgb(BrandTokens::darkBlue);
inline constexpr ImVec4 kDarkRedHover= rgb(255, 92, 102);
inline constexpr ImVec4 kDarkBg      = rgb(BrandTokens::darkPanel);    // --panel (dark)
inline constexpr ImVec4 kDarkBg2     = rgb(BrandTokens::darkPanel2);   // --panel2 (dark)
inline constexpr ImVec4 kDarkDeep    = rgb(BrandTokens::darkBg);       // --bg (dark)
inline constexpr ImVec4 kDarkFrame   = rgb(38, 43, 53);
inline constexpr ImVec4 kDarkFrameHi = rgb(48, 54, 66);
inline constexpr ImVec4 kDarkFrameOn = rgb(BrandTokens::darkLineStrong);   // --line-strong (dark)
inline constexpr ImVec4 kDarkText    = rgb(BrandTokens::darkText);
inline constexpr ImVec4 kDarkMuted   = rgb(BrandTokens::darkMuted);
inline constexpr ImVec4 kDarkLine    = rgb(BrandTokens::darkLine);

// --- Shapes (site: --r-lg 20, --r-md 14, --r-sm 10, pills 999) ----------------------
inline constexpr float kRadiusLg = BrandTokens::radiusLg;
inline constexpr float kRadiusMd = BrandTokens::radiusMd;
inline constexpr float kRadiusSm = BrandTokens::radiusSm;
inline constexpr float kPill     = 999.0f;   // ImGui clamps it to half the height: a pill

// A soft drop shadow under a rounded box (the site's --sh-sm / --sh-md).
inline void shadow(ImDrawList* dl, ImVec2 a, ImVec2 b, float rounding, float size = 10.0f, float strength = 0.10f) {
    const int steps = 4;
    for (int i = steps; i >= 1; --i) {
        const float k = (float)i / steps, grow = size * k;
        const float alpha = strength * (1.0f - k * 0.75f) / steps * 2.0f;
        dl->AddRectFilled(ImVec2(a.x - grow * 0.5f, a.y - grow * 0.25f + size * 0.25f),
                          ImVec2(b.x + grow * 0.5f, b.y + grow * 0.75f + size * 0.15f),
                          IM_COL32(16, 24, 40, (int)(255 * alpha)), rounding + grow * 0.5f);
    }
}

// A rounded box with a smooth gradient: top to bottom (`vertical`) or left to right.
inline void gradientRect(ImDrawList* dl, ImVec2 a, ImVec2 b, ImU32 from, ImU32 to, float rounding, bool vertical,
                         ImDrawFlags flags = 0) {
    const int start = dl->VtxBuffer.Size;
    dl->AddRectFilled(a, b, IM_COL32_WHITE, rounding, flags);
    const ImVec2 g1 = vertical ? ImVec2(a.x, b.y) : ImVec2(b.x, a.y);
    // Keeps each corner's own alpha (anti-aliased edges), colours it by position, and
    // multiplies in the colours' alpha too.
    ImGui::ShadeVertsLinearColorGradientKeepAlpha(dl, start, dl->VtxBuffer.Size, a, g1, from, to);
    const float fa = ((from >> IM_COL32_A_SHIFT) & 0xFF) / 255.0f;
    if (fa < 1.0f)
        for (int i = start; i < dl->VtxBuffer.Size; ++i) {
            ImU32& c = dl->VtxBuffer[i].col;
            c = (c & ~IM_COL32_A_MASK) | ((ImU32)(((c >> IM_COL32_A_SHIFT) & 0xFF) * fa) << IM_COL32_A_SHIFT);
        }
}

// A section title like the site's h2: a short red bar on the left, then the text.
inline void sectionTitle(const char* text, float scale = 1.2f) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImVec2 p = ImGui::GetCursorScreenPos();
    ImGui::SetCursorScreenPos(ImVec2(p.x + 12, p.y));
    if (headFont) ImGui::PushFont(headFont, 0.0f);   // the site's heading font (BrandFonts.h)
    ImGui::SetWindowFontScale(scale);
    const float h = ImGui::GetTextLineHeight();
    ImGui::TextUnformatted(text);
    ImGui::SetWindowFontScale(1.0f);
    if (headFont) ImGui::PopFont();
    dl->AddRectFilled(ImVec2(p.x, p.y + h * 0.15f), ImVec2(p.x + 4, p.y + h * 0.85f), u32(kRed), 2.0f);
}

} // namespace Brand
