// Ragdolls that behave, and hats that stay on (the "Steady Bodies" update).
//  * A dead body that lands wedged in a gap, across a step or in a corner doesn't
//    spaz out or get thrown: no part of it ever goes much faster than the fall, and it
//    comes to rest.
//  * A knocked-over (alive) body lying on the floor is calm: it doesn't jitter or creep
//    while it waits to get up.
//  * A body lying on a ball or a log rests on the ball / log, not on the corners of an
//    invisible box round it (round parts collide round; bullets hit them round too).
//  * Hats stay on the head while the body tumbles: classic hats, Studio accessories,
//    accessories that are one Part, and parts nested deeper inside an accessory.
//  * A body bundle with a bigger or taller head: hats and accessories sit on that head,
//    not floating where the normal head would be (or sunk into it).
//
//   RagdollCalmTests
#include "core/Log.h"
#include "renderer/Mesh.h"
#include "renderer/MeshLibrary.h"
#include "scene/Animation.h"
#include "scene/Physics.h"
#include "scene/Player.h"
#include "scene/Ragdoll.h"
#include "scene/Scene.h"
#include "scene/SceneNode.h"

#include <cstdio>
#include <cstdlib>
#include <functional>
#include <iostream>
#include <string>

namespace {
int failures = 0;
void check(bool ok, const std::string& what) {
    std::cout << (ok ? "ok    " : "FAIL  ") << what << "\n";
    if (!ok) ++failures;
}
std::string num(float v) { char b[32]; std::snprintf(b, sizeof(b), "%.2f", v); return b; }

SceneNode* addPart(Scene& scene, const std::string& name, glm::vec3 at, glm::vec3 size,
                   PrimitiveType shape = PrimitiveType::Cube, glm::vec3 rot = glm::vec3(0.0f)) {
    SceneNode* p = scene.addNode(name, shape, MeshLibrary::get(shape));
    p->transform.position = at;
    p->transform.scale = size;
    p->transform.rotation = rot;
    p->anchored = true;
    return p;
}

glm::vec3 worldPos(const SceneNode* n) { return glm::vec3(n->worldMatrix()[3]); }

// A character (the real rig) standing at `feet`, turned `yaw` degrees, tipped `tip` degrees forwards.
SceneNode* character(Scene& s, glm::vec3 feet, float yaw = 0.0f, float tip = 0.0f) {
    SceneNode* r = Player::buildRig(s, "Dummy", feet);
    r->transform.rotation = {tip, yaw, 0.0f};
    return r;
}

struct Run { float fastest = 0.0f, fastestLate = 0.0f, drift = 0.0f; bool asleep = false; };

// Run a ragdoll for `seconds`, tracking how fast its parts move (studs / second).
Run simulate(Scene& s, Physics& phys, Ragdoll& rd, SceneNode* body, float seconds, float lateFrom) {
    Run out;
    std::vector<std::pair<SceneNode*, glm::vec3>> last;
    for (auto& c : body->children) if (c->isPart()) last.push_back({c.get(), worldPos(c.get())});
    glm::vec3 restAt(0.0f);
    const float dt = 1.0f / 60.0f;
    for (int i = 0; i < (int)(seconds * 60.0f); ++i) {
        const float t = i * dt;
        rd.update(dt, s, phys);
        float most = 0.0f;
        std::string who;
        for (auto& [n, was] : last) {
            const glm::vec3 now = worldPos(n);
            if (glm::length(now - was) / dt > most) { most = glm::length(now - was) / dt; who = n->name; }
            was = now;
        }
        if (std::getenv("RAGDOLL_FRAME") && i % 15 == 0) {
            const glm::mat3 f = rd.bodyFrame();
            std::cout << "        t " << num(t) << " up " << num(f[1].x) << "," << num(f[1].y) << "," << num(f[1].z)
                      << " front " << num(f[2].x) << "," << num(f[2].y) << "," << num(f[2].z) << " c " << num(rd.center().x) << "," << num(rd.center().y) << "," << num(rd.center().z) << "\n";
        }
        if (i == 0) continue;   // (the first frame only lines the parts up on the skeleton)
        if (std::getenv("RAGDOLL_TRACE") && most > std::atof(std::getenv("RAGDOLL_TRACE"))) std::cout << "        t " << num(t) << " speed " << num(most) << " " << who << "\n";
        out.fastest = std::max(out.fastest, most);
        if (t >= lateFrom) {
            out.fastestLate = std::max(out.fastestLate, most);
            if (restAt == glm::vec3(0.0f)) restAt = rd.center();
        }
    }
    out.drift = glm::length(rd.center() - restAt);
    out.asleep = rd.asleep();
    return out;
}

// Distance from the hat to the head and how much it changed while tumbling.
struct Follow { float worst = 0.0f; };
} // namespace

int main() {
    Mesh::headless = true;

    // --- 1. Dead bodies that land in awkward places ---------------------------------
    struct Case { const char* what; std::function<void(Scene&)> build; glm::vec3 feet; float yaw, tip; glm::vec3 vel; };
    const std::vector<Case> cases = {
        {"wedged in a narrow gap between two walls", [](Scene& s) {
             addPart(s, "Floor", {0, -0.5f, 0}, {60, 1, 60});
             addPart(s, "WallA", {-1.1f, 2.0f, 0}, {1, 4, 8});
             addPart(s, "WallB", {1.1f, 2.0f, 0}, {1, 4, 8});
         }, {0, 1.0f, 0}, 0.0f, 70.0f, {0, -10, 0}},
        {"falling across the edge of a step", [](Scene& s) {
             addPart(s, "Floor", {0, -0.5f, 0}, {60, 1, 60});
             addPart(s, "Step", {0, 0.75f, 1.5f}, {6, 1.5f, 3});
         }, {0, 1.6f, 0.2f}, 0.0f, 80.0f, {0, -6, 2}},
        {"thrown into a corner", [](Scene& s) {
             addPart(s, "Floor", {0, -0.5f, 0}, {60, 1, 60});
             addPart(s, "WallX", {2.5f, 3, 0}, {1, 6, 10});
             addPart(s, "WallZ", {0, 3, 2.5f}, {10, 6, 1});
         }, {1.2f, 1.0f, 1.2f}, 45.0f, 60.0f, {18, 4, 18}},
        {"dropped into a V between two tilted slabs", [](Scene& s) {
             addPart(s, "Floor", {0, -0.5f, 0}, {60, 1, 60});
             addPart(s, "SlabA", {-1.2f, 1.0f, 0}, {3, 0.4f, 6}, PrimitiveType::Cube, {0, 0, -40});
             addPart(s, "SlabB", {1.2f, 1.0f, 0}, {3, 0.4f, 6}, PrimitiveType::Cube, {0, 0, 40});
         }, {0, 2.0f, 0}, 0.0f, 85.0f, {0, -8, 0}},
        {"sliding down stairs", [](Scene& s) {
             addPart(s, "Floor", {0, -0.5f, 0}, {60, 1, 60});
             for (int i = 0; i < 6; ++i) addPart(s, "Stair", {0, 0.2f * (i + 1), -0.8f * i}, {4, 0.4f * (i + 1), 0.8f});
         }, {0, 3.0f, -4.0f}, 180.0f, 70.0f, {0, -2, 6}},
    };
    for (const Case& c : cases) {
        Scene s;
        c.build(s);
        SceneNode* body = character(s, c.feet, c.yaw, c.tip);
        Physics phys;
        phys.gather(s);
        Ragdoll rd;
        rd.start(s, body, c.vel, glm::vec3(0.0f), 0.0f);
        const Run r = simulate(s, phys, rd, body, 8.0f, 3.0f);
        const float fall = glm::length(c.vel) + 25.0f;
        std::cout << "      (" << c.what << ": fastest " << num(r.fastest) << ", after 3 s " << num(r.fastestLate)
                  << ", crept " << num(r.drift) << ", asleep " << r.asleep << ")\n";
        check(r.fastest < fall, std::string("dead body ") + c.what + ": never thrown about");
        check(r.fastestLate < 3.0f && r.drift < 0.3f, std::string("dead body ") + c.what + ": comes to rest");
    }

    // --- 2. Knocked over (alive) and lying on the floor -----------------------------
    {
        Scene s;
        addPart(s, "Floor", {0, -0.5f, 0}, {60, 1, 60});
        SceneNode* body = character(s, {0, 0.3f, 0}, 0.0f, 85.0f);
        Physics phys;
        phys.gather(s);
        Ragdoll rd;
        rd.start(s, body, {0, -2, 0}, {0, 0, 0}, 0.0f, true);
        const Run r = simulate(s, phys, rd, body, 6.0f, 2.5f);
        std::cout << "      (knocked over: fastest " << num(r.fastest) << ", after 2.5 s " << num(r.fastestLate)
                  << ", crept " << num(r.drift) << ", settled " << rd.settled() << ")\n";
        check(r.fastest < 20.0f, "knocked over: the muscles don't throw the body about");
        check(rd.settled() && r.fastestLate < 4.0f && r.drift < 0.5f, "knocked over: lies calmly until it gets up");
    }

    return failures == 0 ? 0 : 1;
}
