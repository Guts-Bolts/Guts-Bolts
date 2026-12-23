#pragma once
#include <glm/glm.hpp>
#include <optional>
#include <string>

// How the engine's own game UI looks: the health bar, the player list (leaderboard), the
// hotbar and Backpack, script labels and messages, the "You died!" box, the chat box and the
// little tips. A game picks a ready-made theme and can change almost every bit of it. Set in
// Studio (Player panel > Game UI look, or the UI Designer's "Built-in UI" button) or by a
// LocalScript:
//   StarterGui:SetCore("CoreUiTheme", "Neon")
//   StarterGui:SetCore("CoreUiStyle", { AccentColor = Color3.fromRGB(255, 200, 0), PlayerListPosition = "TopLeft" })
// Saved with the place as world.coreUi (only what changed). Every setting's Lua name, saved
// name and range is in CoreTheme::fields() (game/CoreTheme.h), which the save file, SetCore /
// GetCore and the tests all go through. The maths is in game/CoreTheme.cpp.
//
// "The theme's" settings: a colour left empty, a number below 0, or a -1 on/off switch means
// "whatever the theme does".
struct CoreUiStyle {
    // Modern (the default), Classic (the old look, exactly), Glass, Neon, Light or Arcade.
    std::string theme = "Modern";

    // --- Colours (empty = the theme's) ---
    std::optional<glm::vec3> accent;      // highlights: your row in the player list, the picked tool, title lines
    std::optional<glm::vec3> panel;       // the boxes' background
    std::optional<glm::vec3> text;        // words
    std::optional<glm::vec3> title;       // titles (the player list's name, team headings)
    std::optional<glm::vec3> subtext;     // small grey words (column names, "+3 more")
    std::optional<glm::vec3> border;      // the boxes' edge
    std::optional<glm::vec3> healthColor; // the health bar when healthy
    std::optional<glm::vec3> healthMid;   // ... at half health
    std::optional<glm::vec3> healthLow;   // ... nearly dead (and "You died!")

    // --- Boxes and words ---
    float panelTransparency = -1.0f;   // 0 solid .. 1 invisible
    float cornerRadius      = -1.0f;   // pixels, 0 .. 30
    float borderThickness   = -1.0f;   // pixels, 0 (no edge) .. 6
    float textScale         = 1.0f;    // 0.75 .. 1.75 (bigger words, and boxes to fit)
    int   boldText          = -1;      // -1 = the theme's, 0 = off, 1 = on
    int   uppercaseTitles   = -1;      // titles in CAPITALS
    int   shadows           = -1;      // a soft shadow under boxes
    int   glow              = -1;      // edges glow (Neon)
    int   stripedRows       = -1;      // every other player list row a touch lighter
    bool  autoScale         = true;    // grow on big screens so words never look tiny
    bool  animations        = true;    // the health bar slides and pulses, badges bob
    float edgeMargin        = -1.0f;   // gap from the screen's edges in pixels, 0 .. 80

    // --- Health bar ---
    // TopRight, TopLeft, TopCenter, BottomCenter (just above the hotbar), BottomLeft or BottomRight.
    std::string healthPosition = "TopRight";
    bool  healthNumbers    = true;    // "85 / 100" on the bar
    float healthBarWidth   = 1.0f;    // 0.5 .. 2 (x the normal width)
    int   healthIcon       = -1;      // the heart
    bool  lowHealthWarning = true;    // the bar pulses red when nearly dead

    // --- Player list ---
    // TopRight, TopLeft, BottomRight or BottomLeft.
    std::string playerListPosition = "TopRight";
    int   playerListMaxRows = 10;     // more players scroll (0 = no limit)
    float playerListWidth   = 1.0f;   // 0.6 .. 2 (x the normal width)
    bool  showPlayerCount   = true;   // the number in the title bar
    bool  showColumnNames   = true;   // "Wins  Score" above the numbers
    bool  showBadges        = true;   // verified ticks, club badges, the creator's hammer
    bool  playerListOpen    = true;   // open when the game starts (Tab folds it)

    // --- Hotbar (tools) ---
    std::string hotbarPosition = "BottomCenter";   // BottomCenter, BottomLeft or BottomRight
    float hotbarSize        = 1.0f;   // 0.6 .. 1.6 (x the normal size)
    bool  showHotbarNumbers = true;   // the 1, 2, 3 key badges
    bool  showToolNames     = true;   // the tool's name along the bottom of its slot

    // --- Messages, labels and the death screen ---
    std::string messagePosition = "Top";   // Top, Middle or Bottom (the big centre message)
    float messageScale     = 1.0f;    // 0.6 .. 2 (x the normal size)
    bool  showDeathScreen  = true;    // the "You died!" box
    std::string deathText;            // instead of "You died!" (empty = "You died!")

    // --- Chat box ---
    // Default = bottom-left (top-left on phones). Or TopLeft, TopRight, BottomLeft, BottomRight.
    std::string chatPosition = "Default";
    float chatSize        = 1.0f;     // 0.6 .. 1.6 (x the normal size)
    bool  chatFadeWhenIdle = true;    // faint until you open it

    bool operator==(const CoreUiStyle&) const = default;
};
