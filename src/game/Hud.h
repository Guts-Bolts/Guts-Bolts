#pragma once
#include <imgui.h>

class Scene;
struct GuiState;

// In-game overlay: health bar, script labels / messages and the death screen.
#include <glm/glm.hpp>
#include <string>
#include <unordered_map>
#include <vector>
#include "PlayerEntry.h"
#include "../scene/PlayerListStyle.h"
#include "../scene/CoreUiStyle.h"
#include "CoreTheme.h"

namespace Hud {
// `topOffset` pushes the top-left labels down (under the touch buttons).
// `character`: false hides the health bar (Studio's Run mode has no character).
void draw(ImDrawList* dl, ImVec2 min, ImVec2 max, Scene& scene, const GuiState& gui, float topOffset = 0.0f,
          bool character = true);

// Speech bubbles over characters' heads. `bubbles` maps a character's name to its text.
void drawBubbles(ImDrawList* dl, ImVec2 min, ImVec2 max, Scene& scene, const glm::mat4& viewProj,
                 const std::unordered_map<std::string, std::pair<std::string, float>>& bubbles);
// Names over characters' heads, like Roblox: every player (you too, until the
// camera gets close) and NPCs. Others show a small health bar when they're hurt.
void drawNameTags(ImDrawList* dl, ImVec2 min, ImVec2 max, Scene& scene, const glm::mat4& viewProj,
                  const glm::vec3& cameraPos);
// Everyone in the game (top-right, under the health bar). Administrators get
// a little floating badge next to their name.
// The player list (leaderboard), top right. Like old Roblox it folds away: click
// the little arrow on its title bar (or press Tab - the caller handles the key).
// Returns the name of a player whose row was clicked ("" if none), and where.
// With teams (and `style.teams` on), players are listed under their team's name in its
// colour, with the team's totals; the first stat (a number) puts the best at the top.
// `style`: the game's colours and title, and whether it's shown at all. `ui`: the game's
// built-in UI theme and where the list goes (CoreUiStyle.h; nullptr = the default Modern look).
// `muteToggle`: set to the name of someone whose speaker icon was clicked (voice chat: mute or
// unmute them); that click doesn't also open their menu.
std::string drawPlayerList(ImDrawList* dl, ImVec2 min, ImVec2 max, const std::vector<PlayerEntry>& players,
                           bool& open, ImVec2* clickedAt = nullptr, const ImVec2* tap = nullptr,
                           const PlayerListStyle* style = nullptr, const CoreUiStyle* ui = nullptr,
                           std::string* muteToggle = nullptr);
// The player list's groups: one per team (Neutral last), each player's index in `players`,
// sorted by their first stat. (Without teams, or `teams` off: one group named "".)
struct PlayerListGroup { std::string team; std::vector<size_t> rows; float color[3] = {1.0f, 1.0f, 1.0f}; };
std::vector<PlayerListGroup> groupPlayers(const std::vector<PlayerEntry>& players, bool teams);
// The tool hotbar along the bottom (slots 1-9 and 0). Returns the selected slot or -1.
// Extra tools can be selected from the Roblox-style Backpack panel; returned indices are absolute tool slots.
int  drawHotbar(ImDrawList* dl, ImVec2 min, ImVec2 max, Scene& scene, const ImVec2* tap = nullptr);
int  drawBackpack(ImDrawList* dl, ImVec2 min, ImVec2 max, Scene& scene, const ImVec2* tap = nullptr);
// Voice chat's speaker icon: sound waves when `talking`, a red line through it when `muted`.
// `alpha` (1..0) fades the whole icon.
void drawSpeaker(ImDrawList* dl, ImVec2 center, float size, bool talking, bool muted = false, float alpha = 1.0f);
// The speaker icon with its green glow (VoiceTag.h): the glow grows and brightens with how
// loud they are (`level` 0..1, smoothed per `who`). Greyed with a red line when muted.
// `hover`: a ring round it, for "click to mute". `disc`: a dark round backing (over heads).
void drawVoiceBadge(ImDrawList* dl, ImVec2 center, float size, const std::string& who, float level, bool talking,
                    bool muted, float fade = 1.0f, bool hover = false, bool disc = false);
// A glowing speaker over the head of everyone talking (voice chat), lingering a moment after
// they stop. `pointer`: the mouse or a finger (for the "Mute" / "Unmute" label on hover).
void drawVoiceTags(ImDrawList* dl, ImVec2 min, ImVec2 max, const glm::mat4& viewProj, const ImVec2* pointer = nullptr);
// Whose speaker icon (over their head) is at `p`, or "" if none. Click it to mute them.
std::string voiceTagAt(ImVec2 min, ImVec2 max, const glm::mat4& viewProj, ImVec2 p);
// Captions (Settings > Accessibility): the sounds you just heard, as words above the hotbar,
// with an arrow when it came from your left or right.
void drawCaptions(ImDrawList* dl, ImVec2 min, ImVec2 max);
// Where the health bar and player list were last drawn (empty = not shown), so other things
// (the phone chat box) can keep clear of them.
CoreTheme::Rect listArea();
CoreTheme::Rect healthArea();
// Studio's UI Designer: a stand-in health bar, player list (four made-up players) and
// hotbar in the game's theme, so game makers can see where the built-in UI sits on each
// screen. Gives back the three boxes (to warn when the game's own UI is under them).
struct PreviewBoxes { CoreTheme::Rect health, list, hotbar; };
PreviewBoxes drawBuiltInPreview(ImDrawList* dl, ImVec2 min, ImVec2 max, const CoreUiStyle& ui, const PlayerListStyle& list);
// Is `p` on the hotbar? (so clicking a slot doesn't also swing the tool)
bool overHotbar(ImVec2 min, ImVec2 max, Scene& scene, ImVec2 p);
}
