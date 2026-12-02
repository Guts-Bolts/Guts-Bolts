// B15 bodies go limp when they die (the "Down to the Last Bone" update).
//  * A B15 character (UpperTorso / LowerTorso, three parts to each arm and leg) that dies
//    with Ragdoll deaths now falls over and lies on the floor. Before, the ragdoll only
//    knew the classic B6 body (it looked for a "Torso"), so a B15 body stayed standing
//    frozen where it died.
//  * Its arms and legs stay in one piece (upper arm, lower arm and hand stay joined) and
//    the two torso halves stay together.
//  * A game's own StarterCharacter with other part names falls as one piece round its
//    HumanoidRootPart instead of freezing.
//  * The classic B6 body still works as before.
//
//   B15RagdollTests
#include "renderer/Mesh.h"
#include "renderer/MeshLibrary.h"
#include "scene/Physics.h"
#include "scene/Player.h"
#include "scene/Ragdoll.h"
#include "scene/Scene.h"
#include "scene/SceneNode.h"
#include "scene/StarterCharacter.h"

#include <cstdio>
#include <iostream>
#include <string>

namespace {
int failures = 0;
void check(bool ok, const std::string& what) {
    std::cout << (ok ? "ok    " : "FAIL  ") << what << "\n";
    if (!ok) ++failures;
}
std::string num(float v) { char b[32]; std::snprintf(b, sizeof(b), "%.2f", v); return b; }

void floor(Scene& s) {
    SceneNode* p = s.addNode("Floor", PrimitiveType::Cube, MeshLibrary::get(PrimitiveType::Cube));
    p->transform.position = {0, -0.5f, 0};
    p->transform.scale = {60, 1, 60};
    p->anchored = true;
}

glm::vec3 at(const SceneNode* n) { return glm::vec3(n->worldMatrix()[3]); }
float gap(SceneNode* r, const char* a, const char* b) {
    SceneNode* x = r->findChild(a);
    SceneNode* y = r->findChild(b);
    return x && y ? glm::length(at(x) - at(y)) : -1.0f;
}
float highest(SceneNode* r) {
    float top = -1e9f;
    for (auto& c : r->children) if (c->isPart() && c->visible) top = std::max(top, at(c.get()).y);
    return top;
}
void run(Scene& s, Physics& phys, Ragdoll& rd, float seconds) {
    for (int i = 0; i < (int)(seconds * 60.0f); ++i) rd.update(1.0f / 60.0f, s, phys);
}
}  // namespace

int main() {
    Mesh::headless = true;

    // --- 1. A B15 body dies and falls over --------------------------------------------
    {
        Scene s;
        floor(s);
        SceneNode* body = StarterCharacter::buildB15(s, "Dummy", {0, 0, 0});
        const float arm0 = gap(body, "LeftUpperArm", "LeftLowerArm"), hand0 = gap(body, "LeftLowerArm", "LeftHand");
        const float leg0 = gap(body, "RightUpperLeg", "RightLowerLeg"), torso0 = gap(body, "UpperTorso", "LowerTorso");
        Physics phys;
        phys.gather(s);
        Ragdoll rd;
        rd.start(s, body, {0, 0, 0}, {6, 0, 0}, 0.0f);   // shoved sideways
        check(rd.active(), "a B15 body goes limp when it dies (it used to stay standing, frozen)");
        run(s, phys, rd, 6.0f);
        const float top = highest(body);
        check(top < 1.3f, "it ends up lying on the floor (highest part at " + num(top) + ", it stood 2.65 tall)");
        check(at(body->findChild("Head")).y > -0.2f, "and not sunk through the floor");
        const float arm = gap(body, "LeftUpperArm", "LeftLowerArm"), hand = gap(body, "LeftLowerArm", "LeftHand");
        const float leg = gap(body, "RightUpperLeg", "RightLowerLeg"), torso = gap(body, "UpperTorso", "LowerTorso");
        check(std::abs(arm - arm0) < 0.12f && std::abs(hand - hand0) < 0.12f,
              "the upper arm, lower arm and hand stay joined (" + num(arm) + " / " + num(hand) + ")");
        check(std::abs(leg - leg0) < 0.12f, "the leg stays in one piece (" + num(leg) + ")");
        check(std::abs(torso - torso0) < 0.12f, "the two torso halves stay together (" + num(torso) + ")");
        check(rd.settled() || glm::length(rd.velocity()) < 2.5f, "and it comes to rest");
    }

    // --- 2. A game's own character with other part names --------------------------------
    {
        Scene s;
        floor(s);
        SceneNode* body = StarterCharacter::buildB15(s, "Robot", {0, 0, 0});
        // Rename everything but the Head and the HumanoidRootPart (a home-made body).
        int k = 0;
        for (auto& c : body->children)
            if (c->isPart() && c->name != "Head" && c->name != "HumanoidRootPart") c->name = "Chunk" + std::to_string(k++);
        Physics phys;
        phys.gather(s);
        Ragdoll rd;
        rd.start(s, body, {0, 0, 0}, {6, 0, 0}, 0.0f);
        check(rd.active(), "a home-made character (no Torso, no UpperTorso) still goes limp");
        run(s, phys, rd, 6.0f);
        check(highest(body) < 2.0f, "and falls over (highest part at " + num(highest(body)) + ")");
    }

    // --- 3. The classic body is the same as ever ----------------------------------------
    {
        Scene s;
        floor(s);
        SceneNode* body = Player::buildRig(s, "Dummy", {0, 0, 0});
        const float arm0 = gap(body, "Torso", "Left Arm");
        Physics phys;
        phys.gather(s);
        Ragdoll rd;
        rd.start(s, body, {0, 0, 0}, {6, 0, 0}, 0.0f);
        check(rd.active(), "the classic B6 body still goes limp");
        run(s, phys, rd, 6.0f);
        check(highest(body) < 1.3f, "and lies on the floor (highest part at " + num(highest(body)) + ")");
        check(std::abs(gap(body, "Torso", "Left Arm") - arm0) < 0.6f, "with its arm still on");
    }

    std::cout << (failures ? "\nSOME CHECKS FAILED\n" : "\nall good\n");
    return failures ? 1 : 0;
}
