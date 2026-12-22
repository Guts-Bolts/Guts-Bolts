#include "GuiDesign.h"
#include <algorithm>
#include <cmath>

namespace GuiDesign {

void handlePos(const Box& b, int h, float& x, float& y) {
    const float mx = (b.x0 + b.x1) * 0.5f, my = (b.y0 + b.y1) * 0.5f;
    static const int col[8] = {0, 1, 2, 2, 2, 1, 0, 0};   // 0 left, 1 middle, 2 right
    static const int row[8] = {0, 0, 0, 1, 2, 2, 2, 1};
    x = col[h] == 0 ? b.x0 : col[h] == 1 ? mx : b.x1;
    y = row[h] == 0 ? b.y0 : row[h] == 1 ? my : b.y1;
}

int handleAt(const Box& b, float px, float py, float r) {
    for (int h = 0; h < 8; ++h) {
        float x, y;
        handlePos(b, h, x, y);
        if (std::abs(px - x) <= r && std::abs(py - y) <= r) return h;
    }
    return -1;
}

namespace {

// The lines something can snap to: each target's start, middle and end on one axis.
void lines(const Box& t, bool xAxis, std::vector<float>& out) {
    const float a = xAxis ? t.x0 : t.y0, b = xAxis ? t.x1 : t.y1;
    out.push_back(a); out.push_back((a + b) * 0.5f); out.push_back(b);
}

// Best shift (smallest) that puts one of `mine` on one of `theirs`, within th. Returns
// false if none is close enough. `hit` is the line it snapped to.
bool best(const std::vector<float>& mine, const std::vector<float>& theirs, float th, float& shift, float& hit) {
    bool found = false;
    float bestD = th + 1e-4f;
    for (float m : mine)
        for (float t : theirs) {
            float d = std::abs(t - m);
            if (d < bestD) { bestD = d; shift = t - m; hit = t; found = true; }
        }
    return found;
}

Guide guideFor(bool vertical, float at, const Box& b, const Box& parent, const std::vector<Box>& others) {
    // From the box to whatever it lined up with (the parent's full height / width if that was it).
    Guide g;
    g.vertical = vertical;
    g.at = at;
    g.from = vertical ? b.y0 : b.x0;
    g.to = vertical ? b.y1 : b.x1;
    auto take = [&](const Box& t) {
        std::vector<float> ls;
        lines(t, vertical, ls);
        for (float l : ls)
            if (std::abs(l - at) < 0.01f) {
                g.from = std::min(g.from, vertical ? t.y0 : t.x0);
                g.to = std::max(g.to, vertical ? t.y1 : t.x1);
                return true;
            }
        return false;
    };
    for (const Box& o : others) take(o);
    take(parent);
    return g;
}

}  // namespace

Snapped snapMove(Box b, const Box& parent, const std::vector<Box>& others, float th) {
    Snapped out;
    for (int axis = 0; axis < 2; ++axis) {
        const bool xAxis = axis == 0;
        std::vector<float> theirs, mine;
        lines(parent, xAxis, theirs);
        for (const Box& o : others) lines(o, xAxis, theirs);
        lines(b, xAxis, mine);
        float shift = 0, hit = 0;
        if (!best(mine, theirs, th, shift, hit)) continue;
        if (xAxis) { b.x0 += shift; b.x1 += shift; }
        else       { b.y0 += shift; b.y1 += shift; }
        out.guides.push_back({xAxis, hit, 0, 0});
    }
    out.box = b;
    for (Guide& g : out.guides) g = guideFor(g.vertical, g.at, b, parent, others);
    return out;
}

Snapped resize(const Box& start, int h, float dx, float dy, const Box& parent,
               const std::vector<Box>& others, float th, bool keepAspect) {
    static const int col[8] = {0, 1, 2, 2, 2, 1, 0, 0};
    static const int row[8] = {0, 0, 0, 1, 2, 2, 2, 1};
    Snapped out;
    Box b = start;
    if (h < 0 || h > 7) { out.box = b; return out; }
    const int c = col[h], r = row[h];
    if (c == 0) b.x0 += dx; else if (c == 2) b.x1 += dx;
    if (r == 0) b.y0 += dy; else if (r == 2) b.y1 += dy;

    // Snap the edges that move.
    for (int axis = 0; axis < 2; ++axis) {
        const bool xAxis = axis == 0;
        const int side = xAxis ? c : r;
        if (side == 1) continue;
        std::vector<float> theirs;
        lines(parent, xAxis, theirs);
        for (const Box& o : others) lines(o, xAxis, theirs);
        float& edge = xAxis ? (side == 0 ? b.x0 : b.x1) : (side == 0 ? b.y0 : b.y1);
        float shift = 0, hit = 0;
        if (best({edge}, theirs, th, shift, hit)) { edge += shift; out.guides.push_back({xAxis, hit, 0, 0}); }
    }

    // Keep the shape (corner handles only): the bigger change wins.
    if (keepAspect && c != 1 && r != 1 && start.w() > 0 && start.h() > 0) {
        const float aspect = start.w() / start.h();
        const float sw = std::abs(b.w()) / start.w(), sh = std::abs(b.h()) / start.h();
        if (sw >= sh) { float nh = b.w() / aspect; if (r == 0) b.y0 = b.y1 - nh; else b.y1 = b.y0 + nh; }
        else          { float nw = b.h() * aspect; if (c == 0) b.x0 = b.x1 - nw; else b.x1 = b.x0 + nw; }
        out.guides.clear();
    }

    // Never smaller than 4 x 4 (and never inside out).
    const float minSize = 4.0f;
    if (b.w() < minSize) { if (c == 0) b.x0 = b.x1 - minSize; else b.x1 = b.x0 + minSize; }
    if (b.h() < minSize) { if (r == 0) b.y0 = b.y1 - minSize; else b.y1 = b.y0 + minSize; }

    out.box = b;
    for (Guide& g : out.guides) g = guideFor(g.vertical, g.at, b, parent, others);
    return out;
}

namespace {
float roundPx(float v) { return std::round(v); }
float roundScale(float v) { return std::round(v * 10000.0f) / 10000.0f; }
// One axis: change the size (written as scale or offset, as it already is).
void axis(float& posS, float& posO, float& sizeS, float& sizeO, float anchor,
          float from0, float from1, float to0, float to1, float parent) {
    const float dw = (to1 - to0) - (from1 - from0);
    // The anchor point moves by this much.
    const float dp = (to0 + anchor * (to1 - to0)) - (from0 + anchor * (from1 - from0));
    if (std::abs(dw) > 1e-4f) {
        if (sizeS != 0.0f && parent > 0) sizeS = roundScale(sizeS + dw / parent);
        else                             sizeO = roundPx(sizeO + dw);
    }
    if (std::abs(dp) > 1e-4f) {
        if (posS != 0.0f && parent > 0) posS = roundScale(posS + dp / parent);
        else                            posO = roundPx(posO + dp);
    }
}
}  // namespace

void place(UDim2& pos, UDim2& size, glm::vec2 anchor, const Box& from, const Box& to, float pw, float ph) {
    axis(pos.xs, pos.xo, size.xs, size.xo, anchor.x, from.x0, from.x1, to.x0, to.x1, pw);
    axis(pos.ys, pos.yo, size.ys, size.yo, anchor.y, from.y0, from.y1, to.y0, to.y1, ph);
}

void toScale(UDim2& pos, UDim2& size, float pw, float ph) {
    if (pw > 0) { pos.xs = roundScale(pos.xs + pos.xo / pw); pos.xo = 0; size.xs = roundScale(size.xs + size.xo / pw); size.xo = 0; }
    if (ph > 0) { pos.ys = roundScale(pos.ys + pos.yo / ph); pos.yo = 0; size.ys = roundScale(size.ys + size.yo / ph); size.yo = 0; }
}

void toPixels(UDim2& pos, UDim2& size, float pw, float ph) {
    pos.xo = roundPx(pos.xo + pos.xs * pw); pos.xs = 0; size.xo = roundPx(size.xo + size.xs * pw); size.xs = 0;
    pos.yo = roundPx(pos.yo + pos.ys * ph); pos.ys = 0; size.yo = roundPx(size.yo + size.ys * ph); size.ys = 0;
}

}  // namespace GuiDesign
