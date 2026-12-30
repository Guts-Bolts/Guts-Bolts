// Putting parts down in Studio (scene/Placement.h): which side of a part a spot is on, how
// far a turned part reaches, turning a part's top to face a surface, and resting on it.
#include "scene/Placement.h"

#include <glm/gtc/matrix_transform.hpp>

#include <cmath>
#include <iostream>
#include <string>

namespace {
int failures = 0;
void check(bool ok, const std::string& what) {
    std::cout << (ok ? "ok    " : "FAIL  ") << what << "\n";
    if (!ok) ++failures;
}
bool near(glm::vec3 a, glm::vec3 b, float e = 1e-3f) { return glm::length(a - b) < e; }
bool near(float a, float b, float e = 1e-3f) { return std::fabs(a - b) < e; }
} // namespace

int main() {
    OBB wall;
    wall.center = {0, 5, 0};
    wall.half = {1, 5, 10};
    check(near(Placement::sideAt(wall, {1, 6, 3}), {1, 0, 0}), "a spot on a wall's side faces out of that side");
    check(near(Placement::sideAt(wall, {0.2f, 10, -2}), {0, 1, 0}), "a spot on its top faces up");
    check(near(Placement::sideAt(wall, {0, 4, -10}), {0, 0, -1}), "and on its end faces out of the end");

    OBB flat;
    flat.half = {2, 0.5f, 3};
    check(near(Placement::reach(flat, {0, 1, 0}), 0.5f) && near(Placement::reach(flat, {1, 0, 0}), 2.0f), "how far a box reaches");
    check(near(Placement::reach(flat, glm::normalize(glm::vec3(1, 1, 0))), 2.5f / std::sqrt(2.0f)), "...along a slant too");

    check(near(Placement::topTo({0, 1, 0}) * glm::vec3(0, 1, 0), {0, 1, 0}), "on the ground a part isn't turned");
    check(near(Placement::topTo({1, 0, 0}) * glm::vec3(0, 1, 0), {1, 0, 0}), "on a wall its top faces out of the wall");
    const glm::vec3 slope = glm::normalize(glm::vec3(0, 1, 1));
    check(near(Placement::topTo(slope) * glm::vec3(0, 1, 0), slope), "on a ramp its top faces up the ramp's way");
    check(near(Placement::topTo({0, -1, 0}) * glm::vec3(0, 1, 0), {0, -1, 0}), "under a ceiling it hangs upside down");

    const glm::vec3 size(4, 1, 2);
    check(near(Placement::restOn({3, 0, 0}, {0, 1, 0}, size, glm::quat(1, 0, 0, 0)), {3, 0.5f, 0}), "a 1-stud-tall part sits on the floor");
    const glm::quat turn = Placement::topTo({1, 0, 0});
    check(near(Placement::restOn({1, 6, 3}, {1, 0, 0}, size, turn), {1.5f, 6, 3}), "on a wall it sits out from the wall by half its height");

    AABB b{{0, 2, 0}, {10, 4, 20}};
    glm::vec3 s[5];
    Placement::bottomSpots(b, s);
    bool bottom = true;
    for (const glm::vec3& p : s) bottom = bottom && near(p.y, 2.0f) && p.x > 0 && p.x < 10 && p.z > 0 && p.z < 20;
    check(bottom && near(s[0], {5, 2, 10}), "Drop looks down from the middle and four corners of the bottom");

    std::cout << (failures ? "FAILED: " + std::to_string(failures) : std::string("all passed")) << "\n";
    return failures ? 1 : 0;
}
