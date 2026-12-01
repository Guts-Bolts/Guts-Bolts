// Crashing a car: drive the Buggy in Suspension Proving Ground flat out over the ramp; it
// flips and the driver is thrown out. The body should fly on with the car's speed (it used
// to stop dead in the air), and once down it shouldn't skate along the road on its hands and
// knees, flipping over and over (the muscles pushing against the floor drove it along): it
// comes to rest and gets back up.
//
//   RagdollCrashTests <Suspension Proving Ground.gbscene>
#include "core/Log.h"
#include "game/GameSession.h"
#include "renderer/Mesh.h"
#include "scene/Player.h"
#include "scene/Scene.h"
#include "scene/SceneNode.h"
#include "scene/Serializer.h"
#include "scene/Vehicles.h"

#include <imgui.h>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <string>

namespace {
int failures = 0;
void check(bool ok, const std::string& what) {
    std::cout << (ok ? "ok    " : "FAIL  ") << what << "\n";
    if (!ok) ++failures;
}
std::string num(float v) { char b[32]; std::snprintf(b, sizeof(b), "%.2f", v); return b; }
std::string v3(glm::vec3 v) { return num(v.x) + "," + num(v.y) + "," + num(v.z); }
glm::vec3 pos(const SceneNode* n) { return glm::vec3(n->worldMatrix()[3]); }
} // namespace

int main(int argc, char** argv) {
    if (argc < 2) { std::cerr << "usage: RagdollCrashTests <game file>\n"; return 2; }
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
    session.start();
    Player* p = scene.player();
    if (!p || !p->root()) { std::cerr << "no player\n"; return 1; }

    // The Buggy on the bumpy road, driven flat out over the ramp: it flips, and the driver
    // is thrown out.
    SceneNode* seat = nullptr;
    scene.forEach([&](SceneNode* n) {
        if (!seat && n->name == "VehicleSeat" && n->parent && n->parent->parent && n->parent->parent->name == "Buggy") seat = n;
    });
    if (!seat) { std::cerr << "no Buggy\n"; return 1; }
    auto frame = [&](bool drive, float throttle = 1.0f) {
        if (drive) scene.vehicles().drive(seat->id, p->rootId(), throttle, 0.0f);
        ImGui::NewFrame();
        session.update(1.0f / 60.0f, 0.0f, false);
        ImGui::EndFrame();
    };
    p->root()->transform.position = pos(seat) + glm::vec3(0.0f, 1.0f, 0.0f);
    for (int i = 0; i < 60; ++i) frame(false);
    p->sit(seat);
    for (int i = 0; i < 30; ++i) frame(true, 0.0f);
    check(p->seatId() == seat->id, "the driver sits in the Buggy");

    SceneNode* torso = p->root()->findChild("Torso");
    float tDown = -1.0f, tUp = -1.0f, skating = 0.0f, carSpeed = 0.0f, flewOn = -1.0f;
    glm::vec3 lastSeat = pos(seat), windowFrom(0.0f), carDir(0.0f), thrownFrom(0.0f);
    for (int i = 0; i < 12 * 60; ++i) {
        const float t = i / 60.0f;
        const bool sitting = p->seatId() != 0;
        frame(sitting);
        const glm::vec3 at = pos(torso), seatAt = pos(seat);
        if (sitting) {   // the car's speed along the ground, and which way
            carDir = glm::vec3(seatAt.x - lastSeat.x, 0.0f, seatAt.z - lastSeat.z) * 60.0f;
            carSpeed = glm::length(carDir);
            if (carSpeed > 1e-3f) carDir /= carSpeed;
        }
        lastSeat = seatAt;
        if (p->ragdolled() && tDown < 0.0f) { tDown = t; thrownFrom = at; }
        // Just thrown: how fast does the body carry on the way the car was going?
        if (tDown >= 0.0f && flewOn < 0.0f && t >= tDown + 0.25f) {
            flewOn = glm::dot(at - thrownFrom, carDir) / (t - tDown);
            std::cout << "      (thrown out: the car was going " << num(carSpeed) << ", the body flew on at " << num(flewOn) << " studs / s)\n";
        }
        if (tDown >= 0.0f && !p->ragdolled() && tUp < 0.0f) tUp = t;
        // Lying on the ground: how fast does it go along it (over half a second at a time)?
        if (p->ragdolled() && t >= tDown + 1.0f) {
            const int k = (int)std::round((t - tDown - 1.0f) * 60.0f);
            if (k % 30 == 0) {
                if (k > 0) skating = std::max(skating, glm::length(glm::vec2(at.x - windowFrom.x, at.z - windowFrom.z)) * 2.0f);
                windowFrom = at;
            }
        }
        if (std::getenv("TRACE") && i % 3 == 0)
            std::cout << "        t " << num(t) << (sitting ? " seat" : "") << (p->ragdolled() ? " ragdoll" : "")
                      << " torso " << v3(at) << " car " << v3(seatAt) << "\n";
    }
    std::cout << "      (down " << num(tDown) << " s, up again " << num(tUp) << " s, fastest along the ground after 1 s "
              << num(skating) << " studs / s)\n";
    check(tDown > 0.0f, "flipping the Buggy over the ramp throws the driver out");
    check(flewOn > carSpeed * 0.5f, "the driver flies on with the car's speed (not stopping dead in the air)");
    check(skating < 6.0f, "lying on the road, the body doesn't skate along on its hands and knees");
    check(tUp > 0.0f && tUp - tDown < 3.0f, "the driver gets back up a moment after landing");
    session.stop();
    std::cout << (failures ? "FAILED: " : "all passed") << (failures ? std::to_string(failures) : "") << "\n";
    return failures ? 1 : 0;
}
