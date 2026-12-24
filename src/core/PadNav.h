#pragma once
#include <imgui.h>

// Menus with a game controller (Pad.h reads the pad). Dear ImGui already moves the
// selection with the D-pad / left stick, presses with A and backs out with B; this
// adds what makes that pleasant on a couch:
//  - a big, bright ring around whatever is selected, so you can see it from across
//    the room (ImGui's own is a thin line),
//  - LB / RB to flip through a menu's tabs,
//  - little round button pictures ("A Select", "B Back") for hints that show only
//    while you're playing with a controller.
namespace PadNav {

// The buttons a hint can show. (Labels follow the common A/B/X/Y layout.)
enum class Button { A, B, X, Y, LB, RB, LT, RT, Menu, View, DpadUp, DpadDown, DpadLeft, DpadRight, LStick, RStick };

// Its short label ("A", "LB", "Menu"...).
const char* label(Button b);
// Round (face buttons, D-pad, sticks) or a pill (shoulders, triggers, Menu, View)?
bool round(Button b);

// LB / RB (or the triggers) pressed this frame: the tab number after stepping
// (wraps around). Returns true if it changed. Only reacts while a pad is plugged in.
bool tabStep(int& tab, int count);
// The tab after stepping `dir` (-1 / +1) through `count` tabs, wrapping around.
int nextTab(int tab, int count, int dir);

// Draws one button picture at `pos` (its top-left), `size` tall, and the hint text
// after it. Returns how wide it all was.
float drawHint(ImDrawList* dl, ImVec2 pos, Button b, const char* text, float size = 0.0f, float alpha = 1.0f);
// How wide drawHint would be.
float hintWidth(Button b, const char* text, float size = 0.0f);

// A row of hints, like "A Select   B Back   LB/RB Tabs", centred in [min.x, max.x] at y.
struct Hint { Button b; const char* text; };
void drawHintRow(ImDrawList* dl, float minX, float maxX, float y, const Hint* hints, int n, float size = 0.0f);

// The ring around the selected button or field: once a frame, just before
// ImGui::Render (AppWindow::endFrame). Draws nothing unless the controller is the
// thing being used and something is selected.
void drawFocusRing();
// Where the ring goes for an item at [min, max]: a little outside it, growing and
// shrinking a touch with `pulse` (0..1).
void ringRect(ImVec2 min, ImVec2 max, float pulse, ImVec2* outMin, ImVec2* outMax);

} // namespace PadNav
