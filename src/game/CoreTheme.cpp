#include "CoreTheme.h"

#include <algorithm>
#include <cmath>

namespace CoreTheme {

namespace {
glm::vec3 rgb(int r, int g, int b) { return glm::vec3(r / 255.0f, g / 255.0f, b / 255.0f); }
glm::vec4 rgba(int r, int g, int b, float a) { return glm::vec4(r / 255.0f, g / 255.0f, b / 255.0f, a); }

Look preset(const std::string& name) {
    Look l;
    l.theme = name;
    if (name == "Classic") {
        // The look from before themes: see-through black, gold title, small corners.
        l.classic = true;
        l.panel = glm::vec4(0, 0, 0, 0.5f);
        l.panelHi = glm::vec4(0, 0, 0, 0.55f);
        l.accent = l.title = glm::vec3(1.0f, 0.784f, 0.47f);
        l.text = glm::vec3(1.0f);
        l.muted = glm::vec3(0.75f);
        l.radius = 6.0f;
        return l;
    }
    if (name == "Glass") {
        // Frosted glass: bright, see-through boxes with a white edge.
        l.panel = rgba(255, 255, 255, 0.16f);
        l.panelHi = rgba(255, 255, 255, 0.26f);
        l.border = rgba(255, 255, 255, 0.45f);
        l.accent = rgb(125, 211, 252);
        l.title = rgb(255, 255, 255);
        l.text = rgb(255, 255, 255);
        l.muted = rgb(226, 232, 240);
        l.healthHigh = rgb(110, 231, 183); l.healthMid = rgb(253, 224, 71); l.healthLow = rgb(251, 113, 133);
        l.radius = 16.0f;
        l.shadow = true;
        l.heart = true;
        l.bold = true;
        return l;
    }
    if (name == "Neon") {
        // Dark boxes with glowing bright edges, like an arcade at night.
        l.panel = rgba(8, 6, 22, 0.86f);
        l.panelHi = rgba(22, 14, 48, 0.92f);
        l.accent = rgb(0, 255, 204);
        l.border = glm::vec4(l.accent, 0.9f);
        l.title = rgb(0, 255, 204);
        l.text = rgb(232, 255, 250);
        l.muted = rgb(160, 150, 210);
        l.healthHigh = rgb(0, 255, 160); l.healthMid = rgb(255, 230, 0); l.healthLow = rgb(255, 40, 120);
        l.radius = 4.0f;
        l.glow = true;
        l.zebra = true;
        l.heart = true;
        l.bold = true;
        return l;
    }
    if (name == "Light") {
        // White cards with dark words, like the website.
        l.panel = rgba(255, 255, 255, 0.94f);
        l.panelHi = rgba(246, 247, 249, 0.98f);
        l.border = rgba(229, 231, 235, 1.0f);
        l.accent = rgb(225, 29, 42);
        l.title = rgb(21, 23, 28);
        l.text = rgb(21, 23, 28);
        l.muted = rgb(107, 114, 128);
        l.healthHigh = rgb(22, 163, 74); l.healthMid = rgb(217, 119, 6); l.healthLow = rgb(225, 29, 42);
        l.radius = 12.0f;
        l.shadow = true;
        l.zebra = true;
        l.heart = true;
        l.bold = true;
        return l;
    }
    if (name == "Arcade") {
        // Chunky retro: square boxes, thick white edges, yellow, CAPITAL titles.
        l.panel = rgba(24, 22, 78, 0.92f);
        l.panelHi = rgba(44, 40, 130, 0.96f);
        l.border = rgba(255, 255, 255, 0.95f);
        l.borderWidth = 2.0f;
        l.accent = rgb(255, 214, 0);
        l.title = rgb(255, 214, 0);
        l.text = rgb(255, 255, 255);
        l.muted = rgb(190, 190, 255);
        l.healthHigh = rgb(64, 224, 64); l.healthMid = rgb(255, 214, 0); l.healthLow = rgb(255, 64, 64);
        l.radius = 0.0f;
        l.bold = true;
        l.upper = true;
        l.zebra = true;
        return l;
    }
    // Modern (the default): the Guts&Bolts dark panels with the red accent, soft shadows,
    // rounder corners and words that grow on big screens.
    l.theme = "Modern";
    l.panel = rgba(22, 25, 31, 0.80f);
    l.panelHi = rgba(29, 33, 41, 0.92f);
    l.border = rgba(255, 255, 255, 0.08f);
    l.accent = rgb(240, 65, 76);
    l.title = rgb(236, 238, 242);
    l.text = rgb(236, 238, 242);
    l.muted = rgb(155, 163, 175);
    l.healthHigh = rgb(74, 222, 128); l.healthMid = rgb(250, 204, 21); l.healthLow = rgb(248, 80, 80);
    l.radius = 12.0f;
    l.shadow = true;
    l.zebra = true;
    l.heart = true;
    l.bold = true;
    return l;
}
}  // namespace

bool known(const std::string& theme) {
    for (const char* t : kThemes) if (theme == t) return true;
    return false;
}

const char* describe(const std::string& theme) {
    if (theme == "Classic") return "The old look: see-through black boxes and a gold title.";
    if (theme == "Glass") return "Frosted glass: bright see-through boxes with a white edge.";
    if (theme == "Neon") return "Dark boxes with glowing bright edges.";
    if (theme == "Light") return "White cards with dark words, like the website.";
    if (theme == "Arcade") return "Chunky retro boxes, thick white edges, CAPITAL titles.";
    return "Dark rounded panels with the red accent. Words grow on big screens.";
}

bool knownListPosition(const std::string& p) {
    for (const char* t : kListPositions) if (p == t) return true;
    return false;
}
bool knownHealthPosition(const std::string& p) {
    for (const char* t : kHealthPositions) if (p == t) return true;
    return false;
}

Look resolve(const CoreUiStyle& s, float screenW, float screenH, const PlayerListStyle* list) {
    Look l = preset(known(s.theme) ? s.theme : "Modern");
    if (s.accent) l.accent = *s.accent;
    if (s.panel) { l.panel = glm::vec4(*s.panel, l.panel.a); l.panelHi = glm::vec4(glm::mix(*s.panel, glm::vec3(1.0f), 0.08f), l.panelHi.a); }
    if (s.text) { l.text = *s.text; if (!l.classic) l.title = *s.text; }
    if (s.panelTransparency >= 0.0f) {
        const float a = 1.0f - std::clamp(s.panelTransparency, 0.0f, 1.0f);
        l.panel.a = a;
        l.panelHi.a = std::min(1.0f, a + 0.1f);
    }
    if (s.cornerRadius >= 0.0f) l.radius = std::clamp(s.cornerRadius, 0.0f, 30.0f);
    if (s.boldText >= 0) l.bold = s.boldText != 0;
    if (l.classic && s.accent) l.title = *s.accent;

    // The old player list colours, from games made before themes: only what they changed.
    if (list) {
        const PlayerListStyle def;
        if (list->background != def.background) {
            l.panel = glm::vec4(list->background, l.panel.a);
            l.panelHi = glm::vec4(list->background, l.panelHi.a);
        }
        if (list->transparency != def.transparency) {
            const float a = 1.0f - std::clamp(list->transparency, 0.0f, 1.0f);
            l.panel.a = a;
            l.panelHi.a = std::min(1.0f, a + 0.05f);
        }
        if (list->titleColor != def.titleColor) l.title = list->titleColor;
        if (list->textColor != def.textColor) l.text = list->textColor;
    }

    // Size: Classic stays as it always was. The others grow on big screens (a 1080p window
    // is 1.5x) so the words never look tiny, and never shrink below the normal size.
    float scale = 1.0f;
    if (!l.classic && s.autoScale && screenH > 0.0f && screenW > 0.0f)
        scale = std::clamp(std::min(screenH / 720.0f, screenW / 1000.0f), 1.0f, 1.6f);
    l.scale = scale * std::clamp(s.textScale, 0.75f, 1.75f);
    return l;
}

float hotbarTop(const Look& look, const Rect& screen, bool hotbar) {
    if (!hotbar) return screen.y1;
    return screen.y1 - (58.0f * (look.classic ? 1.0f : look.scale) + 14.0f);
}

Rect healthRect(const Look& look, const CoreUiStyle& style, const Rect& screen, bool hotbar) {
    if (look.classic && style.healthPosition == "TopRight") {   // exactly where it always was
        return {screen.x1 - 180.0f - 16.0f, screen.y0 + 16.0f, screen.x1 - 16.0f, screen.y0 + 32.0f};
    }
    const float s = look.classic ? 1.0f : look.scale;
    const float w = std::min(screen.w() * 0.6f, 230.0f * s), h = std::max(16.0f, 24.0f * s), m = 16.0f;
    const std::string& p = style.healthPosition;
    if (p == "TopLeft") return {screen.x0 + m, screen.y0 + m, screen.x0 + m + w, screen.y0 + m + h};
    if (p == "BottomCenter") {
        const float cx = std::floor((screen.x0 + screen.x1) * 0.5f);
        // Above the hotbar, and above the Backpack button that sits just over it.
        const float bottom = hotbarTop(look, screen, hotbar) - (hotbar ? 40.0f * s : m);
        return {cx - w * 0.5f, bottom - h, cx + w * 0.5f, bottom};
    }
    if (p == "BottomRight") return {screen.x1 - m - w, screen.y1 - m - h, screen.x1 - m, screen.y1 - m};
    return {screen.x1 - m - w, screen.y0 + m, screen.x1 - m, screen.y0 + m + h};   // TopRight
}

Rect listRect(const Look& look, const CoreUiStyle& style, const Rect& screen, float w, float h, const Rect& health) {
    const float m = look.classic ? 12.0f : 16.0f, gap = look.classic ? 14.0f : 12.0f;
    const std::string& p = style.playerListPosition;
    const bool healthHere = !health.empty() && ((p == "TopRight" && style.healthPosition == "TopRight") ||
                                                (p == "TopLeft" && style.healthPosition == "TopLeft") ||
                                                (p == "BottomRight" && style.healthPosition == "BottomRight"));
    if (p == "TopLeft") {
        const float top = healthHere ? health.y1 + gap : screen.y0 + m;
        return {screen.x0 + m, top, screen.x0 + m + w, top + h};
    }
    if (p == "BottomRight") {
        const float bottom = healthHere ? health.y0 - gap : screen.y1 - m;
        return {screen.x1 - m - w, bottom - h, screen.x1 - m, bottom};
    }
    // TopRight. (Classic: 46 from the top as before, which clears the health bar.)
    float top = look.classic ? screen.y0 + 46.0f : screen.y0 + m;
    if (healthHere) top = std::max(top, health.y1 + gap);
    return {screen.x1 - m - w, top, screen.x1 - m, top + h};
}

Rect messageRect(const Rect& screen, float w, float h, float wantY, const std::vector<Rect>& avoid) {
    const float cx = (screen.x0 + screen.x1) * 0.5f;
    Rect r{cx - w * 0.5f, wantY - h * 0.5f, cx + w * 0.5f, wantY + h * 0.5f};
    const float lowest = screen.y0 + screen.h() * 0.62f;   // don't push it down past here
    for (int pass = 0; pass < 4; ++pass) {
        bool moved = false;
        for (const Rect& a : avoid) {
            if (!r.overlaps(a)) continue;
            const float top = a.y1 + 10.0f;
            if (top + h > lowest + h * 0.5f) continue;   // would go too low: leave it
            r.y0 = top;
            r.y1 = top + h;
            moved = true;
        }
        if (!moved) break;
    }
    return r;
}

float labelsTop(const Rect& screen, float topOffset, const std::vector<Rect>& leftThings) {
    float y = screen.y0 + 14.0f + topOffset;
    for (const Rect& r : leftThings)
        if (!r.empty() && r.x0 < screen.x0 + screen.w() * 0.5f && r.y0 < y + 40.0f) y = std::max(y, r.y1 + 12.0f);
    return y;
}

int visibleRows(int rows, int maxRows, float rowH, float spaceH) {
    int n = rows;
    if (maxRows > 0) n = std::min(n, maxRows);
    if (rowH > 0.0f && spaceH > 0.0f) n = std::min(n, std::max(1, (int)std::floor(spaceH / rowH)));
    return std::max(0, n);
}

}  // namespace CoreTheme
