// Heads look AT people standing near them (they used to turn away: the head took the
// back of the body for its front), and hats, hair and Roblox-style Accessories turn
// with the head instead of staying put. workspace.HeadLook = false switches it off.
//
//   HeadLookTests <a game file with a baseplate and a player>
#include "game/GameSession.h"
#include "renderer/Mesh.h"
#include "scene/Animation.h"
#include "scene/Player.h"
#include "scene/Realism.h"
#include "scene/Scene.h"
#include "scene/SceneNode.h"
#include "scene/Serializer.h"

#include <imgui.h>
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

void play(GameSession& session, float seconds) {
    for (int i = 0; i < (int)(seconds * 60.0f); ++i) {
        ImGui::NewFrame();
        session.update(1.0f / 60.0f, 0.0f, false);
        ImGui::EndFrame();
    }
}

bool run(GameSession& session, const std::string& code) {
    std::string err;
    const bool ok = session.scripts().runCommand(code, err);
    if (!ok) std::cerr << "script: " << err << "\n";
    return ok;
}

// Which way a part's face points, flat (a head faces its +Z, like the body).
glm::vec3 faceOf(const SceneNode* n) {
    glm::vec3 f(n->worldMatrix()[2]);
    f.y = 0.0f;
    return glm::length(f) > 1e-5f ? glm::normalize(f) : f;
}

// Where `n` sits in the head's own space (stays the same if it turns with the head).
glm::mat4 onHead(const SceneNode* head, const SceneNode* n) { return glm::inverse(head->worldMatrix()) * n->worldMatrix(); }
float apart(const glm::mat4& a, const glm::mat4& b) {
    float most = 0.0f;
    for (int c = 0; c < 4; ++c)
        for (int r = 0; r < 3; ++r) most = std::max(most, std::abs(a[c][r] - b[c][r]));
    return most;
}

SceneNode* named(Scene& scene, const std::string& name) {
    SceneNode* found = nullptr;
    scene.forEach([&](SceneNode* n) { if (!found && n->name == name) found = n; });
    return found;
}
} // namespace

int main(int argc, char** argv) {
    if (argc < 2) { std::cerr << "usage: HeadLookTests <game file>\n"; return 2; }
    Mesh::headless = true;
    ImGui::CreateContext();
    ImGui::GetIO().DisplaySize = ImVec2(1280, 720);
    unsigned char* pixels = nullptr;
    int pw = 0, ph = 0;
    ImGui::GetIO().Fonts->GetTexDataAsRGBA32(&pixels, &pw, &ph);

    // --- The maths: which way the turn goes ---
    {
        Realism::Gaze g;
        // Body faces +Z; someone on its left (+X).
        g.aim(glm::vec3(0, 5, 0), glm::vec3(0, 0, 1), glm::vec3(5, 5, 5), true);
        for (int i = 0; i < 120; ++i) g.step(1.0f / 60.0f);
        const glm::vec3 face = g.turn() * glm::vec3(0, 0, 1);
        check(g.yaw > 30.0f && face.x > 0.5f, "a head facing +Z turns its face toward someone on its left (+X)");
        g.aim(glm::vec3(0, 5, 0), glm::vec3(0, 0, 1), glm::vec3(-5, 5, 5), true);
        for (int i = 0; i < 120; ++i) g.step(1.0f / 60.0f);
        check((g.turn() * glm::vec3(0, 0, 1)).x < -0.5f, "...and toward someone on its right (-X)");
        g.aim(glm::vec3(0, 5, 0), glm::vec3(0, 0, 1), glm::vec3(0, 9, 4), true);
        for (int i = 0; i < 120; ++i) g.step(1.0f / 60.0f);
        check((g.turn() * glm::vec3(0, 0, 1)).y > 0.3f, "it looks up at someone taller, not down");
        g.aim(glm::vec3(0, 5, 0), glm::vec3(0, 0, 1), glm::vec3(0, 5, -10), true);
        check(g.wantYaw == 0.0f, "it doesn't twist round to look behind");
    }

    // --- A real player and someone standing beside them ---
    Scene scene;
    GameSession session(&scene);
    std::string err;
    if (!Serializer::loadGameFile(scene, argv[1], &err)) { std::cerr << "couldn't load: " << err << "\n"; return 1; }
    scene.world().spawnForceField = 0.0f;
    session.start();
    Player* p = scene.player();
    if (!p || !p->root()) { std::cerr << "no player in that game\n"; return 1; }
    check(scene.world().headLook, "heads look at people by default");

    run(session, "local f = Instance.new('Part') f.Name = 'LookFloor' f.Anchored = true f.Size = Vector3.new(120, 2, 120) "
                 "f.Position = Vector3.new(500, 99, 500) f.Parent = workspace");
    SceneNode* r = p->root();
    r->transform.position = glm::vec3(500.0f, 100.2f, 500.0f);
    r->transform.rotation = glm::vec3(0.0f);   // facing +Z
    play(session, 1.0f);
    SceneNode* head = r->findChild("Head");
    check(head != nullptr, "the player has a head");
    if (!head) return 1;

    // Hats on: one from Studio's Accessory window, and a Roblox-style Accessory (a Handle
    // with a HatAttachment, held on by a weld to the head).
    const glm::vec3 headAt(head->worldMatrix()[3]);
    char code[2048];
    std::snprintf(code, sizeof(code),
                  "local char = workspace:FindFirstChild('%s') "
                  "local a = Instance.new('Model') a.Name = 'Accessory (hat)' "
                  "local brim = Instance.new('Part') brim.Name = 'Brim' brim.Anchored = true brim.CanCollide = false "
                  "brim.Size = Vector3.new(2.4, 0.2, 2.4) brim.Position = Vector3.new(%g, %g, %g) brim.Parent = a a.Parent = char "
                  "local acc = Instance.new('Accessory') acc.Name = 'CoolHat' "
                  "local h = Instance.new('Part') h.Name = 'Handle' h.Anchored = true h.CanCollide = false "
                  "h.Size = Vector3.new(1, 1, 1) h.Position = Vector3.new(%g, %g, %g) "
                  "local at = Instance.new('Attachment') at.Name = 'HatAttachment' at.Parent = h "
                  "h.Parent = acc acc.Parent = char",
                  r->name.c_str(), headAt.x, headAt.y + 0.7f, headAt.z, headAt.x, headAt.y + 1.4f, headAt.z + 0.4f);
    check(run(session, code), "hats can be put on from a script");
    play(session, 0.2f);
    SceneNode* brim = named(scene, "Brim");
    SceneNode* handle = named(scene, "Handle");
    check(brim && handle, "both hats are on the character");
    if (!brim || !handle) return 1;
    check(Anim::wornOn(brim, r) == "head" && Anim::wornOn(handle, r) == "head",
          "a Roblox-style Accessory with a HatAttachment counts as worn on the head");
    const glm::mat4 brimOnHead = onHead(head, brim), handleOnHead = onHead(head, handle);

    // Someone on the player's right (the player faces +Z, so their right is -X).
    run(session, "local m = Instance.new('Model') m.Name = 'Buddy' "
                 "local function part(n, size, pos) local q = Instance.new('Part') q.Name = n q.Anchored = true "
                 "q.Size = size q.Position = pos q.Parent = m end "
                 "part('HumanoidRootPart', Vector3.new(2, 2, 1), Vector3.new(496, 103, 501)) "
                 "part('Torso', Vector3.new(2, 2, 1), Vector3.new(496, 103, 501)) "
                 "part('Head', Vector3.new(2, 1, 1), Vector3.new(496, 104.5, 501)) "
                 "m.Parent = workspace");
    const glm::vec3 body = faceOf(r);
    play(session, 2.0f);
    SceneNode* buddyHead = named(scene, "Buddy") ? named(scene, "Buddy")->findChild("Head") : nullptr;
    check(buddyHead != nullptr, "the other character is in the world");
    if (!buddyHead) return 1;
    glm::vec3 to = glm::vec3(buddyHead->worldMatrix()[3]) - glm::vec3(head->worldMatrix()[3]);
    to.y = 0.0f;
    to = glm::normalize(to);
    const glm::vec3 face = faceOf(head);
    std::printf("      body faces (%.2f, %.2f), head faces (%.2f, %.2f), buddy is toward (%.2f, %.2f)\n",
                body.x, body.z, face.x, face.z, to.x, to.z);
    check(glm::dot(face, to) > glm::dot(body, to) + 0.3f, "the head turns TO the person beside you, not away");
    check(face.x < -0.3f, "(the person is on the right, so it turns right)");
    check(apart(onHead(head, brim), brimOnHead) < 0.02f, "the hat turns with the head (it stays on it)");
    check(apart(onHead(head, handle), handleOnHead) < 0.02f, "the Roblox-style Accessory turns with the head too");

    // Other players see it: the turned hat travels in the pose like the head does.
    const CharacterPose pose = Player::capturePose(r);
    bool sendsHead = false, sendsHat = false;
    for (const auto& [name, t] : pose.parts) {
        if (name == "Head") sendsHead = std::abs(t.rotation.y - 0.0f) > 5.0f || std::abs(t.rotation.x) > 5.0f;
        if (name == "CoolHat/Handle") sendsHat = true;
    }
    check(sendsHead, "the turned head is in the pose sent to other players");
    check(sendsHat, "and so is the Roblox-style Accessory on it");

    // Games can switch it off.
    run(session, "workspace.HeadLook = false");
    check(!scene.world().headLook, "workspace.HeadLook = false switches it off");
    play(session, 2.0f);
    check(glm::dot(faceOf(head), body) > 0.98f, "with it off, the head looks straight ahead again");
    check(apart(onHead(head, brim), brimOnHead) < 0.02f, "and the hat is still on it");
    run(session, "workspace.HeadLook = true");

    // Someone behind you: no owl heads.
    run(session, "local b = workspace:FindFirstChild('Buddy') "
                 "for _, q in ipairs(b:GetChildren()) do if q:IsA('BasePart') then q.Position = q.Position + Vector3.new(4, 0, -9) end end");
    play(session, 2.0f);
    check(glm::dot(faceOf(head), body) > 0.9f, "it doesn't twist round to look at someone behind you");

    std::cout << (failures ? "FAILED: " : "all passed") << (failures ? std::to_string(failures) : "") << "\n";
    return failures ? 1 : 0;
}
