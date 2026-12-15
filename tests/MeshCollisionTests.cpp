// "Exact mesh collision": mesh parts bump into things with their real shape (a
// convex hull, like Roblox's CollisionFidelity Default / Hull), not the box round
// them. Loose parts, characters, raycasts and shapecasts all use it; CollisionFidelity
// "Box" turns it off, and a mesh that fills its box keeps the cheaper box.
//
//   MeshCollisionTests
#include "renderer/Mesh.h"
#include "renderer/MeshLibrary.h"
#include "scene/ConvexShapes.h"
#include "scene/EditMesh.h"
#include "scene/Physics.h"
#include "scene/Scene.h"
#include "scene/SceneNode.h"
#include "scripting/Shapecasts.h"

#include <glm/glm.hpp>
#include <cmath>
#include <iostream>
#include <string>
#include <vector>

namespace {
int failures = 0;
void check(bool ok, const std::string& what) {
    std::cout << (ok ? "ok    " : "FAIL  ") << what << "\n";
    if (!ok) ++failures;
}

SceneNode* addPart(Scene& scene, const std::string& name, PrimitiveType type, glm::vec3 at, glm::vec3 size, bool anchored) {
    SceneNode* p = scene.addNode(name, type, MeshLibrary::get(type));
    p->transform.position = at;
    p->transform.scale = size;
    p->anchored = anchored;
    return p;
}

// A part whose mesh is a ball (Modeling mode's sphere), `size` across.
SceneNode* addMeshBall(Scene& scene, const std::string& name, glm::vec3 at, float size, bool anchored) {
    SceneNode* p = addPart(scene, name, PrimitiveType::Cube, at, glm::vec3(size), anchored);
    MeshEdit::attach(*p, MeshEdit::fromPrimitive(PrimitiveType::Sphere));
    p->transform.position = at;
    p->transform.scale = glm::vec3(size);
    return p;
}

// A ramp: a wedge, high at -Z and down to nothing at +Z.
std::shared_ptr<EditMesh> wedge() {
    auto m = std::make_shared<EditMesh>();
    m->verts = {{-0.5f, -0.5f, -0.5f}, {0.5f, -0.5f, -0.5f}, {0.5f, 0.5f, -0.5f}, {-0.5f, 0.5f, -0.5f},
                {-0.5f, -0.5f, 0.5f},  {0.5f, -0.5f, 0.5f}};
    m->faces = {{0, 3, 2, 1}, {4, 5, 2, 3}, {0, 1, 5, 4}, {0, 4, 3}, {1, 2, 5}};
    return m;
}

void simulate(Scene& scene, float seconds) {
    Physics phys;
    std::vector<uint64_t> fallen;
    const int steps = (int)(seconds * 60.0f);
    for (int i = 0; i < steps; ++i) { phys.gather(scene); phys.stepParts(scene, 1.0f / 60.0f, fallen); }
}

Convex box(glm::vec3 c, glm::vec3 half) {
    Convex b;
    b.center = c;
    b.half = half;
    return b;
}
} // namespace

int main() {
    Mesh::headless = true;

    // --- the maths: GJK gaps and EPA depths match what we know ---
    {
        glm::vec3 pa, pb;
        const float g = ConvexMath::gap(box({0, 0, 0}, glm::vec3(1)), box({5, 0, 0}, glm::vec3(1)), pa, pb);
        check(std::abs(g - 3.0f) < 1e-3f, "two boxes 3 studs apart: gap 3 (got " + std::to_string(g) + ")");
        check(std::abs(pa.x - 1.0f) < 1e-3f && std::abs(pb.x - 4.0f) < 1e-3f, "...nearest points on their facing sides");

        glm::vec3 n; float depth = 0.0f;
        const bool hit = ConvexMath::penetrate(box({0, 1.5f, 0}, glm::vec3(1)), box({0, 0, 0}, glm::vec3(1)), n, depth);
        check(hit && std::abs(depth - 0.5f) < 1e-3f && n.y > 0.99f, "box sunk 0.5 into another: pushed up by 0.5");

        Convex ball;
        ball.kind = Convex::Ball;
        ball.center = {0, 1.8f, 0};
        ball.radius = 1.0f;
        const bool bh = ConvexMath::penetrate(ball, box({0, 0, 0}, glm::vec3(1)), n, depth);
        check(bh && std::abs(depth - 0.2f) < 1e-3f && n.y > 0.99f, "ball 0.2 into a box: pushed up by 0.2");
    }

    // --- the hull of a mesh ---
    {
        bool boxy = false;
        const auto cubeMesh = MeshEdit::fromPrimitive(PrimitiveType::Cube);
        Hulls::build(cubeMesh->verts, &boxy);
        check(boxy, "a cube mesh fills its box (keeps the cheaper box)");
        const auto ballMesh = MeshEdit::fromPrimitive(PrimitiveType::Sphere);
        const Hull ballHull = Hulls::build(ballMesh->verts, &boxy);
        check(!boxy, "a ball mesh doesn't");
        check(ballHull.pts.size() <= 48, "its hull has at most 48 corners (" + std::to_string(ballHull.pts.size()) + ")");
        check(ballHull.fill > 0.4f && ballHull.fill < 0.65f, "it fills about half its box (" + std::to_string(ballHull.fill) + ")");
        check(ballHull.contains({0, 0, 0}) && !ballHull.contains({0.45f, 0.45f, 0.45f}), "the box's corner is outside it");
        const Hull w = Hulls::build(wedge()->verts, &boxy);
        check(!boxy && w.contains({0, -0.4f, 0.4f}) && !w.contains({0, 0.4f, 0.4f}), "a wedge: solid low down, empty above its slope");
    }

    // --- loose parts land on (and roll off) the real shape ---
    {
        Scene scene;
        addPart(scene, "Floor", PrimitiveType::Cube, {0, -0.5f, 0}, {200, 1, 200}, true);
        SceneNode* rock = addMeshBall(scene, "Rock", {0, 5, 0}, 10.0f, true);
        check(Hulls::of(rock) != nullptr, "a mesh ball part collides as a hull");
        // Dropped where the rock's box has a corner but the rock itself is empty.
        SceneNode* crate = addPart(scene, "Crate", PrimitiveType::Cube, {4.4f, 14.0f, 4.4f}, {1, 1, 1}, false);
        simulate(scene, 4.0f);
        check(crate->transform.position.y < 2.0f,
              "a crate dropped by the rock's empty corner falls past it (y " + std::to_string(crate->transform.position.y) + ")");

        // The same with CollisionFidelity Box: it sits on the box's top.
        Scene boxScene;
        addPart(boxScene, "Floor", PrimitiveType::Cube, {0, -0.5f, 0}, {200, 1, 200}, true);
        SceneNode* boxRock = addMeshBall(boxScene, "Rock", {0, 5, 0}, 10.0f, true);
        Attribute fid;
        fid.name = "CollisionFidelity";
        fid.type = Attribute::String;
        fid.s = "Box";
        boxRock->attributes.push_back(fid);
        check(Hulls::of(boxRock) == nullptr, "CollisionFidelity Box: back to the box");
        SceneNode* crate2 = addPart(boxScene, "Crate", PrimitiveType::Cube, {4.4f, 14.0f, 4.4f}, {1, 1, 1}, false);
        simulate(boxScene, 3.0f);
        check(crate2->transform.position.y > 9.5f, "...and the crate stops on top of the box (y " + std::to_string(crate2->transform.position.y) + ")");
    }
    {
        // A loose mesh ball rolls on the floor: it rests on its bottom point, at its radius.
        Scene scene;
        addPart(scene, "Floor", PrimitiveType::Cube, {0, -0.5f, 0}, {200, 1, 200}, true);
        SceneNode* ball = addMeshBall(scene, "Ball", {0, 6, 0}, 4.0f, false);
        simulate(scene, 4.0f);
        const float y = ball->transform.position.y;
        check(y > 1.6f && y < 2.3f, "a loose mesh ball comes to rest on the floor at its radius (y " + std::to_string(y) + ")");
    }
    {
        // A crate dropped on a ramp mesh slides down its slope instead of sitting on the box top.
        Scene scene;
        addPart(scene, "Floor", PrimitiveType::Cube, {0, -0.5f, 0}, {200, 1, 200}, true);
        SceneNode* ramp = addPart(scene, "Ramp", PrimitiveType::Cube, {0, 3, 0}, {6, 6, 12}, true);
        MeshEdit::attach(*ramp, wedge());
        ramp->transform.position = {0, 3, 0};
        ramp->transform.scale = {6, 6, 12};
        SceneNode* crate = addPart(scene, "Crate", PrimitiveType::Cube, {0, 6.5f, 4.0f}, {1, 1, 1}, false);
        simulate(scene, 4.0f);
        check(crate->transform.position.y < 4.5f, "a crate dropped over a ramp's low end lands on the slope, not the box top (y " +
                                                      std::to_string(crate->transform.position.y) + ")");
    }

    // --- raycasts, shapecasts and characters ---
    {
        Scene scene;
        addPart(scene, "Floor", PrimitiveType::Cube, {0, -0.5f, 0}, {200, 1, 200}, true);
        SceneNode* rock = addMeshBall(scene, "Rock", {0, 5, 0}, 10.0f, true);
        float dist = 0.0f;
        SceneNode* hit = Physics::raycast(scene, {4.4f, 30, 4.4f}, {0, -1, 0}, &dist);
        check(hit && hit->name == "Floor", "a ray past the rock's empty corner hits the floor");
        hit = Physics::raycast(scene, {0, 30, 0}, {0, -1, 0}, &dist);
        check(hit == rock && std::abs(dist - 20.0f) < 0.6f, "a ray onto its top hits the rock at its real top (" + std::to_string(dist) + ")");

        Shapecasts::Shape ball;
        ball.ball = true;
        ball.radius = 0.5f;
        ball.box.center = {4.4f, 30, 4.4f};
        ball.box.half = glm::vec3(0.5f);
        Shapecasts::Hit sh;
        const bool cast = Shapecasts::cast(scene, ball, {0, -1, 0}, 100.0f, [](const SceneNode*) { return true; }, sh);
        check(cast && sh.part && sh.part->name == "Floor", "a spherecast past the empty corner reaches the floor");
        ball.box.center = {0, 30, 0};
        const bool cast2 = Shapecasts::cast(scene, ball, {0, -1, 0}, 100.0f, [](const SceneNode*) { return true; }, sh);
        check(cast2 && sh.part == rock && std::abs(sh.distance - 19.5f) < 0.7f,
              "a spherecast onto the rock stops on its top (" + std::to_string(sh.distance) + ")");

        Physics phys;
        phys.gather(scene);
        check(!phys.solidAt({4.4f, 9.0f, 4.4f}) && phys.solidAt({0, 5, 0}), "solidAt: empty corner, solid middle");
        // A character walks into the rock's empty corner region without being blocked by the box.
        Physics::MoveResult r = phys.moveCharacter({7.0f, 0.0f, 7.0f}, {-2.4f, 0.0f, -2.4f}, true);
        check(r.position.x < 5.0f, "a character walks into the empty space by the rock (x " + std::to_string(r.position.x) + ")");
        Physics::MoveResult r2 = phys.moveCharacter({0.0f, 0.0f, 9.0f}, {0.0f, 0.0f, -6.0f}, true);
        check(r2.position.z > 4.0f, "...but not through the rock itself (z " + std::to_string(r2.position.z) + ")");
    }

    std::cout << (failures ? "FAILED" : "all passed") << "\n";
    return failures ? 1 : 0;
}
