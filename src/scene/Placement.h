#pragma once
// Putting parts down on things in Studio: a new part lands on whatever is in the middle of
// the view, sitting on it and turned to match it; Drop (End) lets picked things fall
// straight down onto whatever is below them. Just the sums, so they can be tested.
#include "Physics.h"

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <cmath>

namespace Placement {

// Which side of a box a spot on it is on: the way out of that side.
inline glm::vec3 sideAt(const OBB& box, const glm::vec3& p) {
    const glm::vec3 d = p - box.center;
    int best = 1;
    float most = -1.0f;
    float sign = 1.0f;
    for (int i = 0; i < 3; ++i) {
        const float h = std::max(box.half[i], 1e-4f);
        const float t = glm::dot(d, box.axis[i]) / h;   // -1..1 across the box
        if (std::fabs(t) > most) { most = std::fabs(t); best = i; sign = t >= 0.0f ? 1.0f : -1.0f; }
    }
    return glm::normalize(box.axis[best]) * sign;
}

// How far a box reaches out from its middle the way `n` points.
inline float reach(const OBB& box, const glm::vec3& n) {
    float r = 0.0f;
    for (int i = 0; i < 3; ++i) r += std::fabs(glm::dot(glm::normalize(box.axis[i]), n)) * box.half[i];
    return r;
}

// The turn that points a part's top (+Y) the way `n` points (none for ground that's flat
// enough, so parts put on floors stay square).
inline glm::quat topTo(const glm::vec3& n) {
    const glm::vec3 up(0.0f, 1.0f, 0.0f);
    const glm::vec3 to = glm::normalize(n);
    const float c = glm::dot(up, to);
    if (c > 0.995f) return glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
    if (c < -0.995f) return glm::angleAxis(glm::pi<float>(), glm::vec3(1.0f, 0.0f, 0.0f));
    const glm::vec3 axis = glm::normalize(glm::cross(up, to));
    return glm::angleAxis(std::acos(std::clamp(c, -1.0f, 1.0f)), axis);
}

// Where a part of this size (studs) and turn sits on a surface at `hit` facing `n`: its
// middle, out from the surface just far enough that its closest point touches it.
inline glm::vec3 restOn(const glm::vec3& hit, const glm::vec3& n, const glm::vec3& size, const glm::quat& turn) {
    OBB b;
    b.center = glm::vec3(0.0f);
    const glm::mat3 m = glm::mat3_cast(turn);
    for (int i = 0; i < 3; ++i) b.axis[i] = m[i];
    b.half = size * 0.5f;
    return hit + glm::normalize(n) * reach(b, glm::normalize(n));
}

// Spots across the bottom of a box (its four corners pulled in a little, and its middle),
// to look straight down from.
inline void bottomSpots(const AABB& b, glm::vec3 out[5]) {
    const glm::vec3 lo = b.min, hi = b.max;
    const float ix = (hi.x - lo.x) * 0.05f, iz = (hi.z - lo.z) * 0.05f;
    out[0] = {(lo.x + hi.x) * 0.5f, lo.y, (lo.z + hi.z) * 0.5f};
    out[1] = {lo.x + ix, lo.y, lo.z + iz};
    out[2] = {hi.x - ix, lo.y, lo.z + iz};
    out[3] = {lo.x + ix, lo.y, hi.z - iz};
    out[4] = {hi.x - ix, lo.y, hi.z - iz};
}

} // namespace Placement
