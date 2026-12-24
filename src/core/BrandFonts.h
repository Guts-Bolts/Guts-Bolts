#pragma once
// The website's heading font in the Player: Plus Jakarta Sans ExtraBold, the same
// font the site uses for its titles (website/fonts, `--gb-display`). The body text is
// Inter on both. EditorTheme::loadFonts() loads it and sets Brand::headFont.
#include <imgui.h>

namespace Brand {

inline ImFont* headFont = nullptr;   // nullptr until the fonts are loaded (then the normal font is used)

// A title in the heading font, `scale` times the normal text size (like the site's
// h1 at about 1.6, h2 at about 1.25). `colour` is optional (the current text colour).
inline void heading(const char* text, float scale = 1.5f, const ImVec4* colour = nullptr) {
    if (headFont) ImGui::PushFont(headFont, 0.0f);   // 0: keep the current size
    ImGui::SetWindowFontScale(scale);
    if (colour) ImGui::TextColored(*colour, "%s", text);
    else ImGui::TextUnformatted(text);
    ImGui::SetWindowFontScale(1.0f);
    if (headFont) ImGui::PopFont();
}

} // namespace Brand
