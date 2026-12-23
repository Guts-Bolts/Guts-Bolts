#pragma once
// The engine's own game UI themes (scene/CoreUiStyle.h): the ready-made looks, turning a
// game's settings into the colours and sizes to draw with, and where the health bar,
// player list and big messages go so they never sit on top of each other. No ImGui here,
// so tests can check it (CoreUiThemeTests). Hud.cpp and the Player's chat draw with it.
#include "../scene/CoreUiStyle.h"
#include "../scene/PlayerListStyle.h"
#include <glm/glm.hpp>
#include <optional>
#include <string>
#include <vector>

namespace CoreTheme {

// The ready-made themes, in the order Studio lists them.
inline constexpr const char* kThemes[] = {"Modern", "Classic", "Glass", "Neon", "Light", "Arcade"};
inline constexpr int kThemeCount = 6;
bool known(const std::string& theme);
// One line about each, for Studio's picker.
const char* describe(const std::string& theme);

inline constexpr const char* kListPositions[] = {"TopRight", "TopLeft", "BottomRight", "BottomLeft"};
inline constexpr int kListPositionCount = 4;
inline constexpr const char* kHealthPositions[] = {"TopRight", "TopLeft", "TopCenter", "BottomCenter", "BottomLeft", "BottomRight"};
inline constexpr int kHealthPositionCount = 6;
inline constexpr const char* kHotbarPositions[] = {"BottomCenter", "BottomLeft", "BottomRight"};
inline constexpr int kHotbarPositionCount = 3;
inline constexpr const char* kMessagePositions[] = {"Top", "Middle", "Bottom"};
inline constexpr int kMessagePositionCount = 3;
inline constexpr const char* kChatPositions[] = {"Default", "TopLeft", "TopRight", "BottomLeft", "BottomRight"};
inline constexpr int kChatPositionCount = 5;
bool knownListPosition(const std::string& p);
bool knownHealthPosition(const std::string& p);

// Everything a piece of built-in UI needs to draw itself.
struct Look {
    std::string theme;
    glm::vec4 panel{0, 0, 0, 0.5f};      // box background (alpha = 1 - transparency)
    glm::vec4 panelHi{0, 0, 0, 0.6f};    // title bars, hovered rows
    glm::vec4 border{0, 0, 0, 0};        // thin outline (alpha 0 = none)
    float     borderWidth = 1.0f;
    glm::vec3 accent{1, 0.784f, 0.47f};  // highlights
    glm::vec3 title{1, 0.784f, 0.47f};   // titles and column names
    glm::vec3 text{1, 1, 1};
    glm::vec3 muted{0.7f, 0.7f, 0.7f};   // small grey words
    glm::vec3 healthHigh{0.31f, 0.78f, 0.35f}, healthMid{0.9f, 0.75f, 0.2f}, healthLow{0.86f, 0.24f, 0.24f};
    float radius = 6.0f;
    float scale = 1.0f;                  // words and boxes (1 = the normal size)
    bool  bold = false;
    bool  shadow = false;                // a soft shadow under boxes
    bool  zebra = false;                 // every other row a touch lighter
    bool  glow = false;                  // Neon: outlines glow
    bool  upper = false;                 // Arcade: titles in CAPITALS
    bool  heart = false;                 // a heart on the health bar
    bool  classic = false;               // exactly the old drawing
    bool  animations = true;             // slides, pulses and bobbing
    float margin = 16.0f;                // gap from the screen's edges
    float hotbar = 1.0f;                 // the hotbar's size (x the theme's)
};

// The theme with the game's changes on top. `list` (if given) adds the player list's own
// colours, for games that set them before themes existed (only the ones it changed).
// screenW / screenH: the game's screen, for autoScale.
Look resolve(const CoreUiStyle& style, float screenW, float screenH, const PlayerListStyle* list = nullptr);

// --- Every setting, for the save file, SetCore / GetCore, Studio and the tests ----------
struct Field {
    enum Kind { Color, Number, Integer, Toggle, Tri, Choice, Text };
    const char* lua;     // the SetCore("CoreUiStyle") name, e.g. "AccentColor"
    const char* json;    // the name in the saved place, e.g. "accent"
    Kind kind;
    float lo = 0, hi = 1;                          // Number / Integer range
    const char* const* choices = nullptr;          // Choice
    int choiceCount = 0;
    std::optional<glm::vec3> CoreUiStyle::* color = nullptr;
    float CoreUiStyle::* number = nullptr;         // (Number: below 0 = the theme's when themeDefault)
    int CoreUiStyle::* integer = nullptr;          // Integer and Tri (-1 = the theme's)
    bool CoreUiStyle::* toggle = nullptr;
    std::string CoreUiStyle::* word = nullptr;     // Choice and Text
    bool themeDefault = false;                     // Number: -1 means "the theme's"
    // What the theme actually uses, for GetCore and Studio (Color, Tri, themed Numbers).
    glm::vec3 (*lookColor)(const Look&) = nullptr;
    float (*lookNumber)(const Look&) = nullptr;
    bool (*lookTri)(const Look&) = nullptr;
    const char* help = "";
};
const std::vector<Field>& fields();
const Field* field(const std::string& luaName);   // (also takes the old names, like BackgroundColor)
// Puts every setting back to the theme's (colours, sizes, on/off switches), keeping places and sizes.
void resetLook(CoreUiStyle& s);

// --- Where things go ------------------------------------------------------------
struct Rect {
    float x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    float w() const { return x1 - x0; }
    float h() const { return y1 - y0; }
    bool empty() const { return x1 <= x0 || y1 <= y0; }
    bool overlaps(const Rect& o) const { return !empty() && !o.empty() && x0 < o.x1 && o.x0 < x1 && y0 < o.y1 && o.y0 < y1; }
};

// How tall the hotbar is from the bottom of the screen (0 = no hotbar), for things that sit above it.
float hotbarTop(const Look& look, const Rect& screen, bool hotbar);
// The health bar's box.
// `hotbarBox` (if known): where the hotbar is, so a bar at the bottom goes above it.
Rect healthRect(const Look& look, const CoreUiStyle& style, const Rect& screen, bool hotbar, const Rect& hotbarBox = Rect{});
// Where the hotbar's slots start (left x), for `n` slots `slot` wide with `gap` between.
float hotbarLeft(const CoreUiStyle& style, const Rect& screen, int n, float slot, float gap, float margin);
// Where the big message's middle wants to be (y). `touch`: a bit lower on phones.
float messageY(const CoreUiStyle& style, const Rect& screen, bool touch);
// The player list's box (w x h), in its corner. When the health bar is in the same corner it
// goes under it (or above it, at the bottom); `health` empty = no health bar.
// It also moves out of the way of a health bar in the middle and of the hotbar (`hotbar` empty = none).
Rect listRect(const Look& look, const CoreUiStyle& style, const Rect& screen, float w, float h, const Rect& health,
              const Rect& hotbar = Rect{});
// A centred box (w x h) whose middle wants to be at `wantY`, moved down below anything in
// `avoid` it would cover (but never off the bottom of the screen).
Rect messageRect(const Rect& screen, float w, float h, float wantY, const std::vector<Rect>& avoid);
// Where script labels start on the left (under a health bar or player list there).
float labelsTop(const Rect& screen, float topOffset, const std::vector<Rect>& leftThings);

// How many rows the player list shows (the rest scroll). 0 maxRows = all.
int visibleRows(int rows, int maxRows, float rowH, float spaceH);

}  // namespace CoreTheme
