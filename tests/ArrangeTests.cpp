// Studio's layout helpers (scene/Arrange.h): Spread spaces picked things out evenly,
// Measure gives the distance between two spots.
#include "scene/Arrange.h"

#include <cmath>
#include <iostream>
#include <string>

namespace {
int failures = 0;
void check(bool ok, const std::string& what) {
    std::cout << (ok ? "ok    " : "FAIL  ") << what << "\n";
    if (!ok) ++failures;
}
bool near(float a, float b) { return std::fabs(a - b) < 1e-4f; }
AABB box(float x0, float x1) { return {{x0, 0, 0}, {x1, 1, 1}}; }
} // namespace

int main() {
    // Four boxes along X, out of order and badly spaced: 0-2, 3-4, 9-10 and 11-13.
    std::vector<AABB> b = {box(11, 13), box(0, 2), box(9, 10), box(3, 4)};
    std::vector<float> m = Arrange::spreadEvenly(b, 0, true);
    check(near(m[0], 0.0f) && near(m[1], 0.0f), "the first and last stay put");
    // Sizes 2 + 1 + 1 + 2 = 6 over a span of 13: 3 gaps of 7/3.
    const float gap = 7.0f / 3.0f;
    check(near(b[3].min.x + m[3], 2.0f + gap), "the second one sits one gap after the first");
    check(near(b[2].min.x + m[2], 2.0f + gap + 1.0f + gap), "the third one sits one gap after the second");
    check(near(11.0f - (b[2].max.x + m[2]), gap), "and the last gap is the same");
    m = Arrange::spreadEvenly(b, 0, false);
    check(near((b[3].min.x + b[3].max.x) * 0.5f + m[3], 1.0f + 11.0f / 3.0f), "spreading the middles: evenly between the ends");
    check(near(m[0], 0.0f) && near(m[1], 0.0f), "with the ends staying put too");
    std::vector<AABB> two = {box(0, 1), box(5, 6)};
    m = Arrange::spreadEvenly(two, 0, true);
    check(near(m[0], 0.0f) && near(m[1], 0.0f), "two things: nothing to spread");
    m = Arrange::spreadEvenly(b, 1, true);
    bool none = true;
    for (float v : m) none = none && near(v, 0.0f);
    check(none, "along Y they're already even (all at the same height)");

    const Arrange::Measure mm = Arrange::measure({1, 2, 3}, {4, 6, 3});
    check(near(mm.distance, 5.0f), "measuring: 3 across and 4 up is 5 studs");
    check(near(mm.along.x, 3.0f) && near(mm.along.y, 4.0f) && near(mm.along.z, 0.0f), "and how far along each axis");

    std::cout << (failures ? "FAILED: " + std::to_string(failures) : std::string("all passed")) << "\n";
    return failures ? 1 : 0;
}
