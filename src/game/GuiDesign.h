#pragma once
// The maths behind Studio's UI Designer (editor/EditorUiDesigner.cpp): snapping a box
// to its parent and the boxes next to it (with the guide lines to show), resizing from
// one of 8 handles, and writing a box on screen back into Position / Size the way the
// object already uses them (scale or pixels). No ImGui here, so tests can check it.
#include "../scene/SceneNode.h"
#include <vector>

namespace GuiDesign {

struct Box {
    float x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    float w() const { return x1 - x0; }
    float h() const { return y1 - y0; }
};

// A line to draw while something snaps: up and down (vertical) at x = at, or across at y = at.
struct Guide { bool vertical = true; float at = 0, from = 0, to = 0; };

struct Snapped { Box box; std::vector<Guide> guides; };

// Handles: 0 top-left, 1 top, 2 top-right, 3 right, 4 bottom-right, 5 bottom, 6 bottom-left, 7 left.
// Which handle is under (px, py) within r pixels, or -1.
int handleAt(const Box& b, float px, float py, float r = 6.0f);
// Where a handle sits.
void handlePos(const Box& b, int handle, float& x, float& y);

// Move: lines up the box's left / middle / right (and top / middle / bottom) with the
// parent's and the others' when they're within `th` pixels.
Snapped snapMove(Box b, const Box& parent, const std::vector<Box>& others, float th = 6.0f);

// Resize the `start` box by dragging `handle` by (dx, dy). The edges that move snap like
// snapMove. keepAspect (Shift) keeps its shape. Never smaller than 4 x 4.
Snapped resize(const Box& start, int handle, float dx, float dy, const Box& parent,
               const std::vector<Box>& others, float th = 6.0f, bool keepAspect = false);

// The object was at `from` (on screen) with `pos` / `size`; change pos / size so it's at
// `to`. Parts written as scale stay scale (so they still stretch with the screen),
// pixels stay pixels. parentW / parentH are the parent's size in pixels.
void place(UDim2& pos, UDim2& size, glm::vec2 anchor, const Box& from, const Box& to,
           float parentW, float parentH);

// "Fit every screen": the same spot and size on this screen, but written as scale, so
// on a phone or a big screen it takes the same share of the screen.
void toScale(UDim2& pos, UDim2& size, float parentW, float parentH);
// The other way: fixed pixels (it stays the same size on every screen).
void toPixels(UDim2& pos, UDim2& size, float parentW, float parentH);

}  // namespace GuiDesign
