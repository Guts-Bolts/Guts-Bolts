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
        l.healthHigh = rgb(80, 200, 90); l.healthMid = rgb(230, 190, 50); l.healthLow = rgb(220, 60, 60);   // (the old bar's)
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

    // The finer settings (these win over the player list's old colours).
    if (s.title) l.title = *s.title;
    if (s.subtext) l.muted = *s.subtext;
    if (s.border) l.border = glm::vec4(*s.border, l.border.a > 0.0f ? std::max(l.border.a, 0.6f) : 1.0f);
    if (s.borderThickness >= 0.0f) {
        l.borderWidth = std::clamp(s.borderThickness, 0.0f, 6.0f);
        if (l.borderWidth <= 0.0f) l.border.a = 0.0f;
        else if (l.border.a <= 0.0f) l.border = glm::vec4(glm::vec3(l.border) == glm::vec3(0.0f) ? glm::vec3(1.0f) : glm::vec3(l.border), 0.6f);
    }
    if (s.healthColor) l.healthHigh = *s.healthColor;
    if (s.healthMid) l.healthMid = *s.healthMid;
    if (s.healthLow) l.healthLow = *s.healthLow;
    if (s.uppercaseTitles >= 0) l.upper = s.uppercaseTitles != 0;
    if (s.shadows >= 0) l.shadow = s.shadows != 0;
    if (s.glow >= 0) {
        l.glow = s.glow != 0;
        if (l.glow && l.border.a < 0.5f) l.border = glm::vec4(s.border ? *s.border : l.accent, 0.9f);   // (a glow needs an edge to glow)
    }
    if (s.stripedRows >= 0) l.zebra = s.stripedRows != 0;
    if (s.healthIcon >= 0) l.heart = s.healthIcon != 0;
    l.animations = s.animations;
    l.hotbar = std::clamp(s.hotbarSize, 0.6f, 1.6f);
    if (s.edgeMargin >= 0.0f) l.margin = std::clamp(s.edgeMargin, 0.0f, 80.0f);
    else l.margin = l.classic ? 12.0f : 16.0f;

    // Size: Classic stays as it always was. The others grow on big screens (a 1080p window
    // is 1.5x) so the words never look tiny, and never shrink below the normal size.
    float scale = 1.0f;
    if (!l.classic && s.autoScale && screenH > 0.0f && screenW > 0.0f)
        scale = std::clamp(std::min(screenH / 720.0f, screenW / 1000.0f), 1.0f, 1.6f);
    l.scale = scale * std::clamp(s.textScale, 0.75f, 1.75f);
    return l;
}

namespace {
Field color(const char* lua, const char* json, std::optional<glm::vec3> CoreUiStyle::* m, glm::vec3 (*look)(const Look&), const char* help) {
    Field f{lua, json, Field::Color};
    f.color = m; f.lookColor = look; f.help = help;
    return f;
}
Field number(const char* lua, const char* json, float CoreUiStyle::* m, float lo, float hi, bool themed, float (*look)(const Look&), const char* help) {
    Field f{lua, json, Field::Number, lo, hi};
    f.number = m; f.themeDefault = themed; f.lookNumber = look; f.help = help;
    return f;
}
Field integer(const char* lua, const char* json, int CoreUiStyle::* m, float lo, float hi, const char* help) {
    Field f{lua, json, Field::Integer, lo, hi};
    f.integer = m; f.help = help;
    return f;
}
Field toggle(const char* lua, const char* json, bool CoreUiStyle::* m, const char* help) {
    Field f{lua, json, Field::Toggle};
    f.toggle = m; f.help = help;
    return f;
}
Field tri(const char* lua, const char* json, int CoreUiStyle::* m, bool (*look)(const Look&), const char* help) {
    Field f{lua, json, Field::Tri};
    f.integer = m; f.lookTri = look; f.help = help;
    return f;
}
Field choice(const char* lua, const char* json, std::string CoreUiStyle::* m, const char* const* items, int n, const char* help) {
    Field f{lua, json, Field::Choice};
    f.word = m; f.choices = items; f.choiceCount = n; f.help = help;
    return f;
}
Field text(const char* lua, const char* json, std::string CoreUiStyle::* m, const char* help) {
    Field f{lua, json, Field::Text};
    f.word = m; f.help = help;
    return f;
}
}  // namespace

const std::vector<Field>& fields() {
    using S = CoreUiStyle;
    static const std::vector<Field> all = {
        choice("Theme", "theme", &S::theme, kThemes, kThemeCount, "The ready-made look: Modern, Classic (the old look), Glass, Neon, Light or Arcade."),
        // Colours
        color("AccentColor", "accent", &S::accent, [](const Look& l) { return l.accent; }, "Highlights: your row in the player list, the picked tool, title lines."),
        color("PanelColor", "panel", &S::panel, [](const Look& l) { return glm::vec3(l.panel); }, "The boxes' background."),
        color("TextColor", "text", &S::text, [](const Look& l) { return l.text; }, "Words on the boxes."),
        color("TitleColor", "title", &S::title, [](const Look& l) { return l.title; }, "Titles: the player list's name and the team headings."),
        color("SubtextColor", "subtext", &S::subtext, [](const Look& l) { return l.muted; }, "Small grey words: column names, \"+3 more\"."),
        color("BorderColor", "border", &S::border, [](const Look& l) { return glm::vec3(l.border); }, "The boxes' edge (turn it on with BorderThickness)."),
        color("HealthColor", "healthColor", &S::healthColor, [](const Look& l) { return l.healthHigh; }, "The health bar when healthy."),
        color("HealthMidColor", "healthMid", &S::healthMid, [](const Look& l) { return l.healthMid; }, "The health bar at half health."),
        color("LowHealthColor", "healthLow", &S::healthLow, [](const Look& l) { return l.healthLow; }, "The health bar when nearly dead, and \"You died!\"."),
        // Boxes and words
        number("PanelTransparency", "panelTransparency", &S::panelTransparency, 0, 1, true, [](const Look& l) { return 1.0f - l.panel.a; }, "0 = solid boxes, 1 = invisible boxes (words only)."),
        number("CornerRadius", "cornerRadius", &S::cornerRadius, 0, 30, true, [](const Look& l) { return l.radius; }, "How round the boxes' corners are, in pixels."),
        number("BorderThickness", "borderThickness", &S::borderThickness, 0, 6, true, [](const Look& l) { return l.border.a > 0.0f ? l.borderWidth : 0.0f; }, "The boxes' edge, in pixels (0 = no edge)."),
        number("TextScale", "textScale", &S::textScale, 0.75f, 1.75f, false, nullptr, "Bigger words (and boxes to fit). 1 = normal."),
        tri("BoldText", "bold", &S::boldText, [](const Look& l) { return l.bold; }, "Thicker words."),
        tri("UppercaseTitles", "uppercaseTitles", &S::uppercaseTitles, [](const Look& l) { return l.upper; }, "Titles in CAPITALS."),
        tri("Shadows", "shadows", &S::shadows, [](const Look& l) { return l.shadow; }, "A soft shadow under the boxes."),
        tri("Glow", "glow", &S::glow, [](const Look& l) { return l.glow; }, "The boxes' edges glow."),
        tri("StripedRows", "stripedRows", &S::stripedRows, [](const Look& l) { return l.zebra; }, "Every other player list row a touch lighter."),
        toggle("AutoScale", "autoScale", &S::autoScale, "Words and boxes grow on big screens so they never look tiny (not Classic)."),
        toggle("Animations", "animations", &S::animations, "The health bar slides and pulses, badges bob. Off = everything stays still."),
        number("EdgeMargin", "edgeMargin", &S::edgeMargin, 0, 80, true, [](const Look& l) { return l.margin; }, "The gap between the built-in UI and the screen's edges, in pixels."),
        // Health bar
        choice("HealthBarPosition", "healthPosition", &S::healthPosition, kHealthPositions, kHealthPositionCount, "Where the health bar goes. BottomCenter = just above the hotbar."),
        toggle("ShowHealthNumbers", "healthNumbers", &S::healthNumbers, "\"85 / 100\" on the health bar."),
        number("HealthBarWidth", "healthWidth", &S::healthBarWidth, 0.5f, 2.0f, false, nullptr, "How wide the health bar is. 1 = normal."),
        tri("HealthIcon", "healthIcon", &S::healthIcon, [](const Look& l) { return l.heart; }, "The heart on the health bar."),
        toggle("LowHealthWarning", "lowHealthWarning", &S::lowHealthWarning, "The health bar pulses red when nearly dead."),
        // Player list
        choice("PlayerListPosition", "listPosition", &S::playerListPosition, kListPositions, kListPositionCount, "Which corner the player list (leaderboard) sits in."),
        integer("PlayerListMaxRows", "listMaxRows", &S::playerListMaxRows, 0, 100, "How many rows show before the list scrolls (0 = all that fit)."),
        number("PlayerListWidth", "listWidth", &S::playerListWidth, 0.6f, 2.0f, false, nullptr, "How wide the player list is. 1 = normal."),
        toggle("ShowPlayerCount", "listCount", &S::showPlayerCount, "How many players, in the list's title bar."),
        toggle("ShowColumnNames", "listColumns", &S::showColumnNames, "The stat names above the numbers."),
        toggle("ShowBadges", "listBadges", &S::showBadges, "Verified ticks, club badges and the creator's hammer next to names."),
        toggle("PlayerListOpen", "listOpen", &S::playerListOpen, "Open when the game starts (players fold it with Tab)."),
        // Hotbar
        choice("HotbarPosition", "hotbarPosition", &S::hotbarPosition, kHotbarPositions, kHotbarPositionCount, "Where the tool hotbar sits along the bottom."),
        number("HotbarSize", "hotbarSize", &S::hotbarSize, 0.6f, 1.6f, false, nullptr, "How big the hotbar's slots are. 1 = normal."),
        toggle("ShowHotbarNumbers", "hotbarNumbers", &S::showHotbarNumbers, "The 1, 2, 3 key badges on the slots."),
        toggle("ShowToolNames", "toolNames", &S::showToolNames, "The tool's name along the bottom of its slot."),
        // Messages and death
        choice("MessagePosition", "messagePosition", &S::messagePosition, kMessagePositions, kMessagePositionCount, "Where the big message in the middle goes."),
        number("MessageScale", "messageScale", &S::messageScale, 0.6f, 2.0f, false, nullptr, "How big the big message is. 1 = normal."),
        toggle("ShowDeathScreen", "deathScreen", &S::showDeathScreen, "The \"You died!\" box while waiting to respawn."),
        text("DeathText", "deathText", &S::deathText, "Words instead of \"You died!\" (empty = \"You died!\")."),
        // Chat
        choice("ChatPosition", "chatPosition", &S::chatPosition, kChatPositions, kChatPositionCount, "Where the chat box goes. Default = bottom-left (top-left on phones)."),
        number("ChatSize", "chatSize", &S::chatSize, 0.6f, 1.6f, false, nullptr, "How big the chat box is. 1 = normal."),
        toggle("ChatFadeWhenIdle", "chatFade", &S::chatFadeWhenIdle, "The chat box is faint until you open it."),
    };
    return all;
}

const Field* field(const std::string& name) {
    static const std::pair<const char*, const char*> kOld[] = {
        {"AccentColor3", "AccentColor"}, {"BackgroundColor", "PanelColor"}, {"BackgroundColor3", "PanelColor"},
        {"TextColor3", "TextColor"}, {"BackgroundTransparency", "PanelTransparency"}, {"TextSize", "TextScale"},
        {"HealthPosition", "HealthBarPosition"}, {"StrokeColor", "BorderColor"}, {"StrokeThickness", "BorderThickness"}};
    std::string n = name;
    for (const auto& [o, to] : kOld) if (n == o) n = to;
    for (const Field& f : fields()) if (n == f.lua) return &f;
    return nullptr;
}

void resetLook(CoreUiStyle& s) {
    const CoreUiStyle d;
    s.accent = d.accent; s.panel = d.panel; s.text = d.text; s.title = d.title; s.subtext = d.subtext;
    s.border = d.border; s.healthColor = d.healthColor; s.healthMid = d.healthMid; s.healthLow = d.healthLow;
    s.panelTransparency = d.panelTransparency; s.cornerRadius = d.cornerRadius; s.borderThickness = d.borderThickness;
    s.boldText = d.boldText; s.uppercaseTitles = d.uppercaseTitles; s.shadows = d.shadows; s.glow = d.glow;
    s.stripedRows = d.stripedRows; s.healthIcon = d.healthIcon;
}

float hotbarTop(const Look& look, const Rect& screen, bool hotbar) {
    if (!hotbar) return screen.y1;
    return screen.y1 - (58.0f * (look.classic ? 1.0f : look.scale) * look.hotbar + 14.0f);
}

Rect healthRect(const Look& look, const CoreUiStyle& style, const Rect& screen, bool hotbar, const Rect& hotbarBox) {
    const std::string& p = style.healthPosition;
    const float m = look.margin;
    if (look.classic && p == "TopRight" && style.healthBarWidth == 1.0f && style.edgeMargin < 0.0f)   // exactly where it always was
        return {screen.x1 - 180.0f - 16.0f, screen.y0 + 16.0f, screen.x1 - 16.0f, screen.y0 + 32.0f};
    const float s = look.classic ? 1.0f : look.scale;
    const float baseW = (look.classic ? 180.0f : 230.0f * s) * std::clamp(style.healthBarWidth, 0.5f, 2.0f);
    const float w = std::min(screen.w() * 0.6f, baseW), h = look.classic ? 16.0f : std::max(16.0f, 24.0f * s);
    const float cx = std::floor((screen.x0 + screen.x1) * 0.5f);
    if (p == "TopLeft") return {screen.x0 + m, screen.y0 + m, screen.x0 + m + w, screen.y0 + m + h};
    if (p == "TopCenter") return {cx - w * 0.5f, screen.y0 + m, cx + w * 0.5f, screen.y0 + m + h};
    if (p == "BottomCenter") {
        // Above the hotbar, and above the Backpack button that sits just over it.
        const bool under = hotbar && style.hotbarPosition == "BottomCenter";
        const float bottom = under ? hotbarTop(look, screen, true) - 40.0f * s : (hotbar ? hotbarTop(look, screen, true) - 8.0f : screen.y1 - m);
        return {cx - w * 0.5f, bottom - h, cx + w * 0.5f, bottom};
    }
    if (p == "BottomLeft" || p == "BottomRight") {
        // (Above the hotbar when the game put it in the same corner.)
        const float bottom = hotbar && style.hotbarPosition == p ? hotbarTop(look, screen, true) - 10.0f : screen.y1 - m;
        const float x0 = p == "BottomLeft" ? screen.x0 + m : screen.x1 - m - w;
        Rect r{x0, bottom - h, x0 + w, bottom};
        if (r.overlaps(hotbarBox)) { r.y1 = hotbarBox.y0 - 10.0f; r.y0 = r.y1 - h; }   // (a long hotbar reaching this corner)
        return r;
    }
    return {screen.x1 - m - w, screen.y0 + m, screen.x1 - m, screen.y0 + m + h};   // TopRight
}

float hotbarLeft(const CoreUiStyle& style, const Rect& screen, int n, float slot, float gap, float margin) {
    const float w = n * slot + std::max(0, n - 1) * gap;
    if (style.hotbarPosition == "BottomLeft") return std::floor(screen.x0 + margin);
    if (style.hotbarPosition == "BottomRight") return std::floor(screen.x1 - margin - w);
    return std::floor((screen.x0 + screen.x1 - w) * 0.5f);
}

float messageY(const CoreUiStyle& style, const Rect& screen, bool touch) {
    const float f = style.messagePosition == "Middle" ? 0.45f : style.messagePosition == "Bottom" ? 0.62f : (touch ? 0.34f : 0.22f);
    return screen.y0 + screen.h() * f;
}

Rect listRect(const Look& look, const CoreUiStyle& style, const Rect& screen, float w, float h, const Rect& health,
              const Rect& hotbar) {
    const float m = look.margin, gap = look.classic ? 14.0f : 12.0f;
    const std::string& p = style.playerListPosition;
    const bool healthHere = !health.empty() && p == style.healthPosition;
    const bool top = p == "TopRight" || p == "TopLeft";
    Rect r;
    if (p == "TopLeft") {
        const float y = healthHere ? health.y1 + gap : screen.y0 + m;
        r = {screen.x0 + m, y, screen.x0 + m + w, y + h};
    } else if (p == "BottomRight" || p == "BottomLeft") {
        const float bottom = healthHere ? health.y0 - gap : screen.y1 - m;
        const float x0 = p == "BottomLeft" ? screen.x0 + m : screen.x1 - m - w;
        r = {x0, bottom - h, x0 + w, bottom};
    } else {
        // TopRight. (Classic: 46 from the top as before, which clears the health bar.)
        float y = look.classic && style.edgeMargin < 0.0f ? screen.y0 + 46.0f : screen.y0 + m;
        if (healthHere) y = std::max(y, health.y1 + gap);
        r = {screen.x1 - m - w, y, screen.x1 - m, y + h};
    }
    // Something else on the same edge (a health bar in the middle, the hotbar): go past it.
    for (int pass = 0; pass < 2; ++pass)
        for (const Rect* o : {&health, &hotbar}) {
            if (!r.overlaps(*o)) continue;
            if (top) { r.y0 = o->y1 + gap; r.y1 = r.y0 + h; }
            else { r.y1 = o->y0 - gap; r.y0 = r.y1 - h; }
        }
    return r;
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
