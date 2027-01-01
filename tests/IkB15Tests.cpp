// IKControl on a B15 body: the hand reaches for a part by bending at the shoulder AND the
// elbow (the B6 test only turns whole arms), ChainRoot picks how much bends and the elbow
// points at the Pole (scene/IkControls.cpp).
//
//   IkB15Tests <a game file with a player>
#include "core/Log.h"
#include "game/GameSession.h"
#include "renderer/Mesh.h"
#include "scene/Player.h"
#include "scene/Scene.h"
#include "scene/SceneNode.h"
#include "scene/Serializer.h"

#include <imgui.h>
#include <cmath>
#include <iostream>
#include <string>

namespace {
int failures = 0;
void check(bool ok, const std::string& what) {
    std::cout << (ok ? "ok    " : "FAIL  ") << what << "\n";
    if (!ok) ++failures;
}

std::string run(GameSession& session, const std::string& code) {
    std::vector<Log::Entry> lines;
    Log::setCapture(&lines);
    std::string err;
    const bool ok = session.scripts().runCommand(code, err);
    Log::setCapture(nullptr);
    std::string out = ok ? "" : "ERROR " + err;
    for (const Log::Entry& e : lines) {
        if (e.level == Log::Level::Error) out += "ERROR " + e.text;
        else if (e.text.rfind("> ", 0) != 0) out += e.text;
    }
    return out;
}

void play(GameSession& session, float seconds) {
    for (int i = 0; i < (int)(seconds * 60.0f); ++i) {
        ImGui::NewFrame();
        session.update(1.0f / 60.0f, 0.0f, false);
        ImGui::EndFrame();
    }
}

glm::vec3 at(const SceneNode* n, glm::vec3 local) { return glm::vec3(n->worldMatrix() * glm::vec4(local, 1.0f)); }

} // namespace


glm::vec3 handTip(const SceneNode* hand) { return at(hand, {0, -0.5f, 0}); }

int main(int argc, char** argv) {
    if (argc < 2) { std::cerr << "usage: IkB15Tests <game file>\n"; return 2; }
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
    scene.world().avatarType = AvatarType::B15;
    session.start();
    Player* me = scene.player();
    if (!me || !me->root()) { std::cerr << "no player\n"; return 1; }
    play(session, 1.0f);
    SceneNode* upper = me->root()->findChild("RightUpperArm");
    SceneNode* lower = me->root()->findChild("RightLowerArm");
    SceneNode* hand = me->root()->findChild("RightHand");
    if (!upper || !lower || !hand) { std::cerr << "not a B15 body\n"; return 1; }

    // A ball just in front of the shoulder, closer than a straight arm reaches: only a bent
    // elbow gets there.
    std::string out = run(session, R"(
        local char = game:GetService("Players").LocalPlayer.Character
        local up = char.RightUpperArm
        local ball = Instance.new("Part") ball.Name = "Ball" ball.Anchored = true ball.CanCollide = false
        ball.Size = Vector3.new(0.5, 0.5, 0.5)
        local shoulder = up.CFrame * Vector3.new(0, up.Size.Y / 2, 0)
        ball.Position = shoulder + Vector3.new(0, -0.25, 0) + char.HumanoidRootPart.CFrame.LookVector * 0.6
        ball.Parent = workspace
        local ik = Instance.new("IKControl")
        ik.Name = "Reach"
        ik.Type = Enum.IKControlType.Position
        ik.EndEffector = char.RightHand
        ik.Target = ball
        ik.Parent = char.Humanoid
    )");
    check(out.empty(), "made the IKControl " + out);
    SceneNode* ball = nullptr;
    scene.forEach([&](SceneNode* n) { if (n->name == "Ball") ball = n; });
    if (!ball) { std::cerr << "no ball\n"; return 1; }
    const glm::vec3 spot(ball->worldMatrix()[3]);
    const float before = glm::length(handTip(hand) - spot);
    play(session, 0.5f);
    const float after = glm::length(handTip(hand) - spot);
    check(before > 0.4f && after < 0.05f, "the hand reaches the ball (" + std::to_string(before) + " -> " + std::to_string(after) + " studs away)");
    // The elbow really bends: the upper and lower arm no longer point the same way.
    auto dir = [](const SceneNode* p) { return glm::normalize(at(p, {0, -0.5f, 0}) - at(p, {0, 0.5f, 0})); };
    const float bend = glm::degrees(std::acos(std::clamp(glm::dot(dir(upper), dir(lower)), -1.0f, 1.0f)));
    check(bend > 20.0f, "the elbow bends (" + std::to_string(bend) + " degrees)");
    const glm::vec3 shoulder = at(upper, {0, 0.5f, 0});
    play(session, 0.2f);
    check(glm::length(at(upper, {0, 0.5f, 0}) - shoulder) < 0.05f, "the shoulder stays put");

    // ChainRoot = the lower arm: only the elbow (and below) turn, the upper arm keeps the animation.
    run(session, R"(local c = game:GetService("Players").LocalPlayer.Character c.Reach.ChainRoot = c.RightLowerArm)");
    play(session, 0.3f);
    run(session, R"(game:GetService("Players").LocalPlayer.Character.Reach.Enabled = false)");
    play(session, 1.0f / 60.0f);
    const glm::vec3 animDir = dir(upper);   // (where the animation has the upper arm)
    run(session, R"(game:GetService("Players").LocalPlayer.Character.Reach.Enabled = true)");
    play(session, 1.0f / 60.0f);
    check(glm::length(dir(upper) - animDir) < 0.03f, "ChainRoot = RightLowerArm: the upper arm is left to the animation");

    // A Pole above the shoulder: the elbow swings up towards it.
    run(session, R"(game:GetService("Players").LocalPlayer.Character.Reach.ChainRoot = nil)");
    play(session, 0.3f);
    const float elbowBefore = at(lower, {0, 0.5f, 0}).y;
    out = run(session, R"(
        local c = game:GetService("Players").LocalPlayer.Character
        local ik = c.Reach
        ik.ChainRoot = nil
        local pole = Instance.new("Part") pole.Name = "Pole" pole.Anchored = true pole.CanCollide = false
        pole.Position = c.RightUpperArm.Position + Vector3.new(0, 8, 0)
        pole.Parent = workspace
        ik.Pole = pole
    )");
    play(session, 0.5f);
    const glm::vec3 elbow = at(lower, {0, 0.5f, 0});
    check(out.empty() && elbow.y > elbowBefore + 0.1f && glm::length(handTip(hand) - spot) < 0.05f,
          "Pole: the elbow swings up towards it (" + std::to_string(elbowBefore) + " -> " + std::to_string(elbow.y) + ") and the hand still reaches " + out);

    std::cout << (failures ? "FAILED" : "all passed") << "\n";
    return failures ? 1 : 0;
}
