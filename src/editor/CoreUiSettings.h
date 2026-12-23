#pragma once
// The "Game UI look" settings (scene/CoreUiStyle.h): theme, colours, sizes and where the
// health bar and player list go. Shown in the Player panel and in the UI Designer's
// "Built-in UI" box, so both change the same thing (saved with the place).
struct CoreUiStyle;

namespace CoreUiSettings {
// Draws the rows (Properties-style). Returns true when something changed.
bool draw(CoreUiStyle& ui);
// Just the theme picker: a row of little sample cards, one per theme.
bool themeCards(CoreUiStyle& ui, float width);
}
