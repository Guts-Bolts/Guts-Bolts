#pragma once
// Laying things out in Studio: spreading picked things out evenly (next to Align) and
// measuring between two spots. Just the sums, so they can be tested without a window.
#include "Physics.h"

#include <glm/glm.hpp>

#include <algorithm>
#include <numeric>
#include <vector>

namespace Arrange {

// How far to move each box along `axis` (0 X, 1 Y, 2 Z) so they're spread out evenly,
// in the order they already are along it. The first and last stay put. gaps = true: the
// same space between each box and the next (boxes of different sizes); false: their
// middles the same distance apart. Fewer than 3 boxes: nothing moves.
inline std::vector<float> spreadEvenly(const std::vector<AABB>& boxes, int axis, bool gaps) {
    std::vector<float> move(boxes.size(), 0.0f);
    const size_t n = boxes.size();
    if (n < 3 || axis < 0 || axis > 2) return move;
    std::vector<size_t> order(n);
    std::iota(order.begin(), order.end(), size_t(0));
    auto mid = [&](size_t i) { return (boxes[i].min[axis] + boxes[i].max[axis]) * 0.5f; };
    std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) { return mid(a) < mid(b); });
    const size_t first = order.front(), last = order.back();
    if (gaps) {
        float sizes = 0.0f;
        for (size_t i : order) sizes += boxes[i].max[axis] - boxes[i].min[axis];
        const float span = boxes[last].max[axis] - boxes[first].min[axis];
        const float gap = (span - sizes) / (float)(n - 1);   // (can be below 0: they overlap evenly)
        float at = boxes[first].max[axis] + gap;
        for (size_t k = 1; k + 1 < n; ++k) {
            const size_t i = order[k];
            move[i] = at - boxes[i].min[axis];
            at += (boxes[i].max[axis] - boxes[i].min[axis]) + gap;
        }
    } else {
        const float a = mid(first), b = mid(last);
        for (size_t k = 1; k + 1 < n; ++k) {
            const size_t i = order[k];
            move[i] = a + (b - a) * (float)k / (float)(n - 1) - mid(i);
        }
    }
    return move;
}

// Measuring: the straight distance between two spots, and how far apart they are along
// each axis (all in studs).
struct Measure {
    float     distance = 0.0f;
    glm::vec3 along{0.0f};   // |b - a| per axis
};
inline Measure measure(const glm::vec3& a, const glm::vec3& b) {
    return {glm::length(b - a), glm::abs(b - a)};
}

} // namespace Arrange
