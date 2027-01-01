// Physics on several cores (rust/src/contact_solver.rs): the part that pushes touching
// parts apart can run on every core, and must move every part exactly as the old
// one-core solver did.
//
// It builds three big test games in memory and plays each for a few seconds twice, once
// with the old C++ solver and once with the new one, then checks that every part ended
// up in exactly the same place (bit for bit) and spinning exactly the same way:
//   - towers: 48 towers of 25 crates on a baseplate (lots of separate stacks),
//   - pile:   600 crates dropped into one heap (all touching: one big group),
//   - mix:    balls, rolling logs, welded pairs, ropes and hinges falling together,
//   - hills:  400 crates, balls and logs tumbling down generated terrain (enough loose
//             parts that finding the touches is shared between cores too).
//
//   PhysicsCoresTests [--bench] [--frames N]
// --bench also prints how long a frame of physics takes with each solver.
#include "renderer/Mesh.h"
#include "renderer/MeshLibrary.h"
#include "scene/Physics.h"
#include "scene/Scene.h"
#include "scene/SceneNode.h"
#include "scene/Terrain.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <iostream>
#include <memory>
#include <string>
#include <vector>

namespace {

int failures = 0;
void check(bool ok, const std::string& what) {
    std::cout << (ok ? "ok    " : "FAIL  ") << what << "\n";
    if (!ok) ++failures;
}

SceneNode* addPart(Scene& scene, const std::string& name, glm::vec3 at, glm::vec3 size, bool anchored,
                   PrimitiveType type = PrimitiveType::Cube) {
    auto node = std::make_unique<SceneNode>(name);
    node->primitiveType = type;
    node->mesh = MeshLibrary::get(type);
    node->transform.position = at;
    node->transform.scale = size;
    node->anchored = anchored;
    return scene.insert(std::move(node));
}

SceneNode* addJoint(Scene& scene, ConstraintType type, SceneNode* a, SceneNode* b) {
    auto j = std::make_unique<SceneNode>("Joint", NodeKind::Constraint);
    j->constraintType = type;
    j->ref0 = a->id;
    j->ref1 = b->id;
    return scene.insert(std::move(j));
}

SceneNode* addAttachment(Scene& scene, SceneNode* part, glm::vec3 local) {
    auto a = std::make_unique<SceneNode>("Attachment", NodeKind::Attachment);
    a->transform.position = local;
    return scene.insert(std::move(a), part);
}

// A rope or a hinge between two attachments.
void addLink(Scene& scene, ConstraintType type, SceneNode* a, glm::vec3 la, SceneNode* b, glm::vec3 lb) {
    SceneNode* aa = addAttachment(scene, a, la);
    SceneNode* ab = addAttachment(scene, b, lb);
    SceneNode* j = addJoint(scene, type, aa, ab);
    j->ref0 = aa->id;
    j->ref1 = ab->id;
}

void buildTowers(Scene& s) {
    addPart(s, "Ground", {0, -0.5f, 0}, {400, 1, 400}, true);
    for (int t = 0; t < 48; ++t) {
        const float x = (float)(t % 8) * 9.0f - 32.0f, z = (float)(t / 8) * 9.0f - 24.0f;
        for (int k = 0; k < 25; ++k) {
            // A little off-centre now and then, so some towers lean and some fall.
            const float wob = (k % 7 == 3 && t % 3 == 0) ? 0.35f : 0.0f;
            addPart(s, "Crate", {x + wob, 1.0f + (float)k * 2.02f, z}, {2, 2, 2}, false);
        }
    }
}

void buildPile(Scene& s) {
    addPart(s, "Ground", {0, -0.5f, 0}, {400, 1, 400}, true);
    for (int i = 0; i < 600; ++i) {
        const int x = i % 10, z = (i / 10) % 10, y = i / 100;
        addPart(s, "Crate", {(float)x * 2.3f + (y % 2) * 0.9f, 2.0f + (float)y * 2.6f, (float)z * 2.3f - (y % 2) * 0.7f},
                {2, 2, 2}, false);
    }
}

void buildMix(Scene& s) {
    addPart(s, "Ground", {0, -0.5f, 0}, {400, 1, 400}, true);
    SceneNode* ramp = addPart(s, "Ramp", {0, 4, 0}, {40, 1, 20}, true);
    ramp->transform.rotation = {0, 0, 12};
    for (int i = 0; i < 120; ++i)
        addPart(s, "Ball", {-15.0f + (float)(i % 12) * 2.6f, 9.0f + (float)(i / 12) * 2.5f, -6.0f + (float)(i % 5) * 3.0f},
                {2, 2, 2}, false, PrimitiveType::Sphere);
    for (int i = 0; i < 60; ++i) {
        SceneNode* log = addPart(s, "Log", {-14.0f + (float)(i % 10) * 3.0f, 14.0f + (float)(i / 10) * 3.0f, 4.0f},
                                 {1.6f, 5, 1.6f}, false, PrimitiveType::Cylinder);
        log->transform.rotation = {90, 0, 0};
    }
    for (int i = 0; i < 40; ++i) {   // welded pairs
        SceneNode* a = addPart(s, "PairA", {40.0f + (float)(i % 8) * 4.0f, 3.0f + (float)(i / 8) * 4.0f, 0}, {2, 1, 2}, false);
        SceneNode* b = addPart(s, "PairB", {40.0f + (float)(i % 8) * 4.0f, 4.1f + (float)(i / 8) * 4.0f, 0.4f}, {1, 1, 1}, false);
        addJoint(s, ConstraintType::Weld, a, b);
    }
    // Swings: a crate on a rope from a bar, and doors on hinges.
    SceneNode* bar = addPart(s, "Bar", {0, 30, 30}, {60, 1, 1}, true);
    for (int i = 0; i < 20; ++i) {
        SceneNode* c = addPart(s, "Swing", {-28.0f + (float)i * 3.0f + 2.0f, 22, 30}, {1.5f, 1.5f, 1.5f}, false);
        addLink(s, ConstraintType::Rope, bar, {-28.0f + (float)i * 3.0f, -0.5f, 0}, c, {0, 0.75f, 0});
    }
    for (int i = 0; i < 20; ++i) {
        SceneNode* post = addPart(s, "Post", {-30.0f + (float)i * 3.2f, 3, -30}, {0.5f, 6, 0.5f}, true);
        SceneNode* door = addPart(s, "Door", {-29.0f + (float)i * 3.2f, 3, -30}, {1.5f, 5, 0.2f}, false);
        addLink(s, ConstraintType::Hinge, post, {0.25f, 0, 0}, door, {-0.75f, 0, 0});
    }
    // And a crate stack for the balls to knock over.
    for (int k = 0; k < 30; ++k) addPart(s, "Crate", {22, 1.0f + (float)k * 2.02f, 0}, {2, 2, 2}, false);
}

void buildHills(Scene& s) {
    s.terrain().generate(48, Terrain::kDefaultCell, 7, 14.0f);
    for (int i = 0; i < 400; ++i) {
        const glm::vec3 at{-40.0f + (float)(i % 20) * 4.0f, 40.0f + (float)(i / 100) * 4.0f, -40.0f + (float)((i / 20) % 5) * 16.0f};
        const PrimitiveType type = i % 3 == 0 ? PrimitiveType::Sphere : i % 3 == 1 ? PrimitiveType::Cube : PrimitiveType::Cylinder;
        addPart(s, "Tumble", at, type == PrimitiveType::Cylinder ? glm::vec3(1.5f, 3, 1.5f) : glm::vec3(2, 2, 2), false, type);
    }
}

// Every loose part's place and turn, as raw bits (so "the same" means exactly the same).
std::vector<uint32_t> snapshot(Scene& s) {
    std::vector<uint32_t> out;
    s.forEach([&](SceneNode* n) {
        if (!n->isPart() || n->anchored) return;
        const float f[6] = {n->transform.position.x, n->transform.position.y, n->transform.position.z,
                            n->transform.rotation.x, n->transform.rotation.y, n->transform.rotation.z};
        for (float v : f) { uint32_t u; std::memcpy(&u, &v, 4); out.push_back(u); }
    });
    return out;
}

struct Run { std::vector<uint32_t> end; double msPerFrame = 0; int contactsSeen = 0; };

Run play(const std::function<void(Scene&)>& build, bool rust, int frames) {
    Physics::useRustContactSolver() = rust;
    Scene scene;
    build(scene);
    Physics phys;
    std::vector<uint64_t> fallen;
    using Clock = std::chrono::steady_clock;
    double ms = 0;
    for (int i = 0; i < frames; ++i) {
        phys.gather(scene);
        const auto t0 = Clock::now();
        phys.stepParts(scene, 1.0f / 60.0f, fallen);
        ms += std::chrono::duration<double, std::milli>(Clock::now() - t0).count();
    }
    Run r;
    r.end = snapshot(scene);
    r.msPerFrame = ms / frames;
    Physics::useRustContactSolver() = false;
    return r;
}

} // namespace

int main(int argc, char** argv) {
    Mesh::headless = true;   // (no window: nothing is drawn)
    bool bench = false;
    int frames = 120;
    for (int i = 1; i < argc; ++i) {
        if (!std::strcmp(argv[i], "--bench")) bench = true;
        else if (!std::strcmp(argv[i], "--frames") && i + 1 < argc) frames = std::atoi(argv[++i]);
    }

    struct Game { const char* name; std::function<void(Scene&)> build; };
    const Game games[] = {{"towers", buildTowers}, {"pile", buildPile}, {"mix", buildMix}, {"hills", buildHills}};

    if (!Physics::rustContactSolverBuiltIn()) {
        std::cout << "ok    built without Rust: only the old solver to check\n";
        for (const Game& g : games) {
            const Run a = play(g.build, false, 60);
            check(!a.end.empty(), std::string(g.name) + ": plays");
        }
        return failures ? 1 : 0;
    }

    std::printf("ok    the new solver uses %d threads here\n", Physics::rustContactSolverThreads());
    for (const Game& g : games) {
        const Run cpp = play(g.build, false, frames);
        const Run rust = play(g.build, true, frames);
        size_t differ = 0;
        for (size_t i = 0; i < cpp.end.size() && i < rust.end.size(); ++i) differ += cpp.end[i] != rust.end[i];
        check(cpp.end.size() == rust.end.size() && differ == 0,
              std::string(g.name) + ": every part ends up exactly where the old solver put it (" +
                  std::to_string(cpp.end.size() / 6) + " parts, " + std::to_string(frames) + " frames" +
                  (differ ? ", " + std::to_string(differ) + " numbers differ" : "") + ")");
        if (std::string(g.name) == "hills") {   // (they really did land on the hills)
            int resting = 0;
            for (size_t i = 1; i < rust.end.size(); i += 6) {
                float y;
                std::memcpy(&y, &rust.end[i], 4);
                resting += y > -20.0f && y < 30.0f;
            }
            check(resting > 300, "hills: the parts came to rest on the terrain (" + std::to_string(resting) + " of 400)");
        }
        if (bench)
            std::printf("bench %-7s old %7.2f ms a frame, new %7.2f ms a frame (%.2fx)\n", g.name, cpp.msPerFrame,
                        rust.msPerFrame, cpp.msPerFrame / rust.msPerFrame);
    }
    return failures ? 1 : 0;
}
