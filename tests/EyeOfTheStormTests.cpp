// Eye of the Storm: two things Script saw on 2026-12-08.
//  * Pools full of white spikes (Mega Water Slide's Splash Pool): see the water part.
//  * Characters standing near each other turned their heads AWAY from each other.
//
//   EyeOfTheStormTests <Mega Water Slide game file>
#include "game/GameSession.h"
#include "renderer/Mesh.h"
#include "scene/Player.h"
#include "scene/Realism.h"
#include "scene/Scene.h"
#include "scene/SceneNode.h"
#include "scene/Serializer.h"
#include "scene/Water.h"

#include <imgui.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <iostream>
#include <string>

namespace {
int failures = 0;
void check(bool ok, const std::string& what) {
    std::cout << (ok ? "ok    " : "FAIL  ") << what << "\n";
    if (!ok) ++failures;
}
void frame(GameSession& session, float dt) {
    ImGui::NewFrame();
    session.update(dt, 0.0f, false);
    ImGui::EndFrame();
}

// Where a head's face points: a body turned `bodyYaw` (degrees, like Player sets
// rotation.y), its head turned by the gaze, the face on the head's +Z side.
glm::vec3 facePointing(float bodyYaw, const Realism::Gaze& g) {
    Transform body, head;
    body.rotation.y = bodyYaw;
    head.rotation = g.headTurn();
    const glm::mat4 m = body.matrix() * head.matrix();
    return glm::normalize(glm::vec3(m[2]));
}

// How a pool's surface looks.
struct Look {
    float tallest = 0.0f;   // highest / lowest point
    float foamy = 0.0f;     // share of the surface drawn white (moving faster than 0.4 a second)
    float jagged = 0.0f;    // typical step from one grid point to the average of its neighbours (spikes)
};
Look look(const WaterSystem::Body& b) {
    Look l;
    double rough = 0.0;
    int n = 0, foam = 0;
    for (int k = 1; k + 1 < b.nz; ++k)
        for (int i = 1; i + 1 < b.nx; ++i) {
            const size_t id = (size_t)k * b.nx + i;
            const float h = b.h[id];
            const float avg = 0.25f * (b.h[id - 1] + b.h[id + 1] + b.h[id - b.nx] + b.h[id + b.nx]);
            rough += (h - avg) * (h - avg);
            l.tallest = std::max(l.tallest, std::abs(h));
            if (std::abs(b.v[id]) > 0.4f) ++foam;
            ++n;
        }
    l.foamy = n ? (float)foam / n : 0.0f;
    l.jagged = n ? (float)std::sqrt(rough / n) : 0.0f;
    return l;
}
} // namespace

int main(int argc, char** argv) {
    // ---- Looking at each other -----------------------------------------------------
    // Characters face +Z (Player: facing = (sin yaw, 0, cos yaw); the face is painted on
    // the head's +Z side). The gaze took the body's forward as -Z, the back of the head.
    {
        Transform body;
        body.rotation.y = 30.0f;
        const glm::vec3 fwd = Realism::bodyFacing(body.matrix());
        const float yaw = glm::radians(30.0f);
        check(glm::dot(fwd, glm::vec3(std::sin(yaw), 0.0f, std::cos(yaw))) > 0.999f, "a body faces the way it walks (+Z turned by its yaw)");
        for (float bodyYaw : {0.0f, 90.0f, -135.0f}) {
            Transform b;
            b.rotation.y = bodyYaw;
            const glm::mat4 m = b.matrix();
            const glm::vec3 head(0.0f, 4.5f, 0.0f);
            const glm::vec3 f = Realism::bodyFacing(m);
            const glm::vec3 right = glm::cross(f, glm::vec3(0, 1, 0));
            struct Case { glm::vec3 at; const char* what; };
            for (const Case& c : {Case{head + f * 4.0f + right * 3.0f, "front-right"}, Case{head + f * 4.0f - right * 3.0f, "front-left"},
                                  Case{head + f * 5.0f + glm::vec3(0, 2.5f, 0), "in front, taller"},
                                  Case{head + f * 5.0f - glm::vec3(0, 2.0f, 0), "in front, shorter"}}) {
                Realism::Gaze g;
                g.aim(head, f, c.at, true);
                for (int i = 0; i < 240; ++i) g.step(1.0f / 60.0f);
                const glm::vec3 face = facePointing(bodyYaw, g);
                const glm::vec3 want = glm::normalize(c.at - head);
                check(glm::dot(face, want) > 0.95f, std::string("someone ") + c.what + " (body turned " + std::to_string((int)bodyYaw) +
                                                         "): the face turns to them (" + std::to_string(glm::dot(face, want)) + ")");
            }
        }
    }

    if (argc < 2) { std::cerr << "usage: EyeOfTheStormTests <game file>\n"; return 2; }
    Mesh::headless = true;
    ImGui::CreateContext();
    ImGui::GetIO().DisplaySize = ImVec2(1280, 720);
    unsigned char* pixels = nullptr;
    int pw = 0, ph = 0;
    ImGui::GetIO().Fonts->GetTexDataAsRGBA32(&pixels, &pw, &ph);

    Scene scene;
    GameSession session(&scene);
    std::string err;
    if (!Serializer::loadGameFile(scene, argv[1], &err)) { std::cerr << "couldn't load: " << err << "\n"; return 1; }
    scene.world().spawnForceField = 0.0f;
    session.start();
    Player* p = scene.player();
    if (!p || !p->root()) { std::cerr << "no player in that game\n"; return 1; }

    auto splashPool = [&]() -> const WaterSystem::Body* {
        for (const WaterSystem::Body& w : scene.water().bodies())
            if (w.min.x < 44.0f && w.max.x > 44.0f && w.min.z < -32.0f && w.max.z > -32.0f) return &w;
        return nullptr;
    };
    check(splashPool() != nullptr, "(found the Splash Pool)");

    // ---- The spiky pool ------------------------------------------------------------
    // The slide pours a steady stream of drops into the Splash Pool (the graphics card's
    // liquid reports up to 64 landing a frame). Each drop pushed a sharp dent into one
    // grid point; the little zigzags rang on for seconds and the stream never let them
    // stop, so half the pool was always jittering. Fast-moving water is drawn as foam:
    // a pool of white spikes. Worse on a fast computer (more frames = more drops told).
    // Before: 37% of the pool white at 60 FPS, 56% at 144 FPS.
    p->root()->transform.position = glm::vec3(80.0f, 0.2f, 80.0f);   // (out of the way)
    uint32_t seed = 7;
    auto rnd = [&]() { seed = seed * 1664525u + 1013904223u; return (float)(seed >> 8) / 16777216.0f; };
    auto inPool = [&]() { return glm::vec3(30.0f + rnd() * 28.0f, 3.0f, -46.0f + rnd() * 28.0f); };
    auto pour = [&](float fps, float seconds, bool sharp) {
        Look worst;
        for (int i = 0; i < (int)(fps * seconds); ++i) {
            for (int d = 0; d < 64; ++d) {
                if (sharp) scene.water().disturb(inPool(), 0.02f, 0.7f);   // (a dent like the old drops made)
                else scene.water().drop(inPool(), 20.0f);
            }
            frame(session, 1.0f / fps);
            if (i > (int)(fps * 5) && i % 10 == 0)
                if (const WaterSystem::Body* pool = splashPool()) {
                    const Look l = look(*pool);
                    worst.tallest = std::max(worst.tallest, l.tallest);
                    worst.foamy = std::max(worst.foamy, l.foamy);
                    worst.jagged = std::max(worst.jagged, l.jagged);
                }
        }
        return worst;
    };
    auto settle = [&](float seconds) { for (int i = 0; i < (int)(60 * seconds); ++i) frame(session, 1.0f / 60.0f); };
    for (float fps : {60.0f, 144.0f}) {
        const Look l = pour(fps, 20.0f, false);
        std::printf("      (stream at %.0f FPS: tallest %.3f, %.1f%% white, jagged %.4f)\n", fps, l.tallest, l.foamy * 100.0f, l.jagged);
        check(l.foamy < 0.05f, "a stream pouring into the pool at " + std::to_string((int)fps) + " FPS doesn't turn it white (" +
                                   std::to_string((int)std::lround(l.foamy * 100.0f)) + "% white)");
        check(l.jagged < 0.004f, "...or jagged");
        settle(5.0f);
    }
    {
        const Look l = pour(144.0f, 20.0f, true);
        std::printf("      (sharp dents at 144 FPS: tallest %.3f, %.1f%% white, jagged %.4f)\n", l.tallest, l.foamy * 100.0f, l.jagged);
        check(l.foamy < 0.3f, "even the old sharp dents leave half the foam they did (56%): short ripples die fast");
        settle(10.0f);
    }

    // ---- Real splashes still splash ------------------------------------------------------
    {
        const WaterSystem::Body* pool = splashPool();
        const float before = pool ? look(*pool).tallest : 1.0f;
        scene.water().splash(scene, glm::vec3(44.0f, 3.0f, -32.0f), 18.0f, 1.2f);   // someone jumping in
        for (int i = 0; i < 6; ++i) frame(session, 1.0f / 60.0f);
        pool = splashPool();
        const Look l = pool ? look(*pool) : Look{};
        std::printf("      (just after a jump: tallest %.3f, %.1f%% white)\n", l.tallest, l.foamy * 100.0f);
        check(before < 0.06f && l.tallest > 0.1f && l.foamy > 0.002f, "someone jumping in still makes a splash, rings and foam");
        // ...and the rings spread out across the pool: 3 studs away a moment later.
        float ringH = 0.0f;
        for (int i = 0; i < 30; ++i) {
            frame(session, 1.0f / 60.0f);
            if (const WaterSystem::Body* w = splashPool()) ringH = std::max(ringH, std::abs(w->max.y - scene.water().rippleSurface(*w, 47.0f, -32.0f)));
        }
        check(ringH > 0.02f, "...and its rings spread out (" + std::to_string(ringH) + " studs high, 3 studs away)");
        settle(10.0f);
        pool = splashPool();
        check(pool && look(*pool).tallest < 0.05f && look(*pool).foamy < 0.01f, "...then the pool calms down again");
    }

    session.stop();
    ImGui::DestroyContext();
    std::cout << (failures ? "eye of the storm tests FAILED\n" : "all passed\n");
    return failures ? 1 : 0;
}
