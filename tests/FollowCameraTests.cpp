// The Follow camera (CameraType Follow, Studio's Player panel > Camera Type): it swings
// round behind whatever it follows as it moves, so players never have to drag to look;
// dragging still works and it waits a moment before swinging back; it doesn't spin round
// when you come back towards it, or after a teleport; games save the choice; scripts can
// pick it with workspace.CurrentCamera.CameraType = Enum.CameraType.Follow.
#include "core/Log.h"
#include "game/GameSession.h"
#include "game/PlayCamera.h"
#include "renderer/Camera.h"
#include "renderer/Mesh.h"
#include "scene/Player.h"
#include "scene/Scene.h"
#include "scene/Serializer.h"

#include <imgui.h>
#include <cmath>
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
bool has(const std::vector<Log::Entry>& lines, const std::string& text) {
    for (const Log::Entry& e : lines) if (e.text.find(text) != std::string::npos) return true;
    return false;
}
// How well the camera looks along a flat direction: 1 = straight that way.
float facing(const Camera& cam, glm::vec3 dir) {
    glm::vec3 f = cam.forward();
    f.y = 0.0f;
    return glm::dot(glm::normalize(f), glm::normalize(dir));
}
// Rolls a subject along `velocity` for `seconds` at 60 frames a second.
void roll(Camera& cam, glm::vec3& at, glm::vec3 velocity, float seconds) {
    const float dt = 1.0f / 60.0f;
    for (int i = 0; i < (int)(seconds * 60.0f); ++i) {
        at += velocity * dt;
        PlayCamera::autoAim(cam, at, dt);
    }
}
} // namespace

int main() {
    // --- The swing itself ---
    {
        Camera cam;
        cam.yaw = 0.0f;     // looking along -X
        cam.pitch = 40.0f;
        glm::vec3 at(0.0f);
        PlayCamera::autoAim(cam, at, 1.0f / 60.0f);
        roll(cam, at, {0, 0, 12}, 3.0f);   // rolling along +Z
        check(facing(cam, {0, 0, 1}) > 0.95f, "rolling along: the camera swings round behind the ball by itself");
        check(std::fabs(cam.pitch - 18.0f) < 8.0f, "and settles to a gentle look down");
    }
    {
        Camera cam;
        cam.yaw = 0.0f;
        glm::vec3 at(0.0f);
        PlayCamera::autoAim(cam, at, 1.0f / 60.0f);
        roll(cam, at, {0, 0, 0}, 2.0f);
        check(std::fabs(cam.yaw) < 0.001f, "standing still: the camera stays where you left it");
    }
    {
        // Rolling slowly turns it slowly; fast turns it fast (but never snaps).
        Camera slow, fast;
        slow.yaw = fast.yaw = 0.0f;
        glm::vec3 a(0.0f), b(0.0f);
        PlayCamera::autoAim(slow, a, 1.0f / 60.0f);
        PlayCamera::autoAim(fast, b, 1.0f / 60.0f);
        roll(slow, a, {0, 0, 3}, 0.5f);
        roll(fast, b, {0, 0, 25}, 0.5f);
        check(facing(fast, {0, 0, 1}) > facing(slow, {0, 0, 1}), "faster rolling swings it round sooner");
        Camera one;
        one.yaw = 0.0f;
        glm::vec3 c(0.0f);
        PlayCamera::autoAim(one, c, 1.0f / 60.0f);
        roll(one, c, {0, 0, 30}, 1.0f / 60.0f);
        check(std::fabs(one.yaw) < 10.0f, "it never snaps round in a single frame");
    }
    {
        // The player drags: it waits before swinging back, then swings back.
        Camera cam;
        cam.yaw = -90.0f;   // already behind a ball rolling along +Z
        glm::vec3 at(0.0f);
        PlayCamera::autoAim(cam, at, 1.0f / 60.0f);
        roll(cam, at, {0, 0, 12}, 0.5f);
        cam.yaw += 70.0f;   // the player turns it with the mouse (or the touch screen, or a stick)
        const float turned = cam.yaw;
        roll(cam, at, {0, 0, 12}, 0.8f);
        check(std::fabs(cam.yaw - turned) < 0.001f, "after you drag, it leaves your view alone for a moment");
        roll(cam, at, {0, 0, 12}, 3.0f);
        check(facing(cam, {0, 0, 1}) > 0.95f, "then it swings back behind the ball");
    }
    {
        // Rolling back towards the camera: it keeps watching, it doesn't spin round.
        Camera cam;
        cam.yaw = -90.0f;   // looking along +Z
        glm::vec3 at(0.0f);
        PlayCamera::autoAim(cam, at, 1.0f / 60.0f);
        roll(cam, at, {0, 0, -12}, 2.0f);
        check(facing(cam, {0, 0, 1}) > 0.95f, "rolling back towards the camera doesn't spin it round");
    }
    {
        // A teleport (respawn) isn't rolling: no swing.
        Camera cam;
        cam.yaw = 0.0f;
        glm::vec3 at(0.0f);
        PlayCamera::autoAim(cam, at, 1.0f / 60.0f);
        at += glm::vec3(0, 0, 500);
        PlayCamera::autoAim(cam, at, 1.0f / 60.0f);
        roll(cam, at, {0, 0, 0}, 1.0f);
        check(std::fabs(cam.yaw) < 0.001f, "a teleport doesn't swing the camera");
    }

    // --- Games save it, scripts pick it, and the play camera uses it ---
    Mesh::headless = true;
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.DisplaySize = ImVec2(1280, 720);
    io.IniFilename = nullptr;
    unsigned char* pixels = nullptr;
    int fw = 0, fh = 0;
    io.Fonts->GetTexDataAsRGBA32(&pixels, &fw, &fh);
    {
        Scene a;
        check(Serializer::saveScene(a).find("cameraType") == std::string::npos, "games that don't pick it save nothing new");
        a.world().startCamera = CameraType::Follow;
        Scene b;
        check(Serializer::loadScene(b, Serializer::saveScene(a)) && b.world().startCamera == CameraType::Follow,
              "a game set to Follow in Studio keeps it when saved and opened again");
    }

    std::vector<Log::Entry> lines;
    Log::setCapture(&lines);
    {
        // A game set to Follow starts with a Follow camera, and the play camera swings with it.
        Scene scene;
        scene.world().startCamera = CameraType::Follow;
        auto ball = std::make_unique<SceneNode>("Ball", NodeKind::Part);
        ball->transform.position = {0, 3, 0};
        ball->transform.scale = {2, 2, 2};
        ball->anchored = true;
        ball->canCollide = false;
        SceneNode* b = scene.insert(std::move(ball), nullptr);
        auto s = std::make_unique<SceneNode>("Check", NodeKind::Script);
        s->source = R"(
local cam = workspace.CurrentCamera
print("TEST starts " .. tostring(cam.CameraType))
cam.CameraType = Enum.CameraType.Custom
print("TEST set " .. tostring(cam.CameraType))
cam.CameraType = Enum.CameraType.Follow
print("TEST back " .. tostring(cam.CameraType))
)";
        scene.insert(std::move(s), nullptr);
        GameSession session(&scene);
        session.start();
        check(scene.camera().type == CameraType::Follow, "a game set to Follow starts with the Follow camera");
        for (int i = 0; i < 30; ++i) {
            ImGui::NewFrame();
            session.update(1.0f / 60.0f, 0.0f, false);
            ImGui::EndFrame();
        }
        check(scene.camera().type == CameraType::Follow, "a script can pick Follow (and Custom) with Enum.CameraType");
        if (Player* p = scene.player()) {
            // Watch the ball (CameraSubject) and roll it along +Z.
            scene.camera().subject = b->id;
            scene.camera().subjectIsHumanoid = false;
            Camera cam;
            cam.yaw = 0.0f;
            cam.distance = 12.0f;
            for (int i = 0; i < 4 * 60; ++i) {
                b->transform.position += glm::vec3(0, 0, 12.0f / 60.0f);
                PlayCamera::follow(cam, *p, 1.0f / 60.0f);
            }
            check(facing(cam, {0, 0, 1}) > 0.9f, "playing: the camera ends up behind the rolling ball without any dragging");
            check(glm::length(cam.pivot - glm::vec3(b->worldMatrix()[3])) < 4.0f, "and keeps up with it");
        } else {
            check(false, "the game has a player to follow");
        }
        session.stop();
    }
    Log::setCapture(nullptr);
    for (const Log::Entry& e : lines)
        if (e.text.rfind("TEST", 0) == 0 || e.level == Log::Level::Error) std::cout << "      " << e.text << "\n";
    check(has(lines, "TEST starts Follow"), "scripts read Follow at the start");
    check(has(lines, "TEST set Custom"), "scripts can switch back to Custom");
    check(has(lines, "TEST back Follow"), "and to Follow again");
    bool errors = false;
    for (const Log::Entry& e : lines) if (e.level == Log::Level::Error) errors = true;
    check(!errors, "no script errors");
    std::cout << (failures ? "FAILED: " + std::to_string(failures) : std::string("all passed")) << "\n";
    return failures ? 1 : 0;
}
