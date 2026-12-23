#pragma once
#include <glm/glm.hpp>
#include <optional>
#include <string>

// How the engine's own game UI looks: the health bar, the player list (leaderboard), the
// hotbar and Backpack, script labels and messages, the chat box and the little tips.
// A game picks a ready-made theme and can change bits of it. Set in Studio (Player panel >
// Game UI look, or the UI Designer's "Built-in UI" button) or by a LocalScript:
//   StarterGui:SetCore("CoreUiTheme", "Neon")
//   StarterGui:SetCore("CoreUiStyle", { AccentColor = Color3.fromRGB(255, 200, 0), PlayerListPosition = "TopLeft" })
// Saved with the place as world.coreUi (only when changed). The maths is in game/CoreTheme.h.
struct CoreUiStyle {
    // Modern (the default), Classic (the old look, exactly), Glass, Neon, Light or Arcade.
    std::string theme = "Modern";

    // The game's own colours on top of the theme (empty = the theme's).
    std::optional<glm::vec3> accent;   // highlights: your row, the picked tool, the health bar's edge
    std::optional<glm::vec3> panel;    // the boxes' background
    std::optional<glm::vec3> text;     // words
    float panelTransparency = -1.0f;   // 0 solid .. 1 invisible (below 0 = the theme's)
    float cornerRadius      = -1.0f;   // pixels (below 0 = the theme's)
    float textScale         = 1.0f;    // 0.75 .. 1.75 (bigger words, and boxes to fit)
    int   boldText          = -1;      // -1 = the theme's, 0 = off, 1 = on
    bool  autoScale         = true;    // grow on big screens so words never look tiny

    // Where things go. Player list: TopRight, TopLeft or BottomRight.
    // Health bar: TopRight, TopLeft, BottomCenter (just above the hotbar) or BottomRight.
    std::string playerListPosition = "TopRight";
    std::string healthPosition     = "TopRight";
    bool        healthNumbers      = true;   // "85 / 100" on the bar
    int         playerListMaxRows  = 10;     // more players scroll (0 = no limit)

    bool operator==(const CoreUiStyle&) const = default;
};
