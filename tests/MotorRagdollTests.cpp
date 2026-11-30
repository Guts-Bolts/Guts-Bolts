// Roblox-style ragdolls ("Cut the Strings"): a script switches a character's Motor6Ds off
// (usually swapping each for a BallSocketConstraint) and the body goes floppy; it switches
// them back on and the character stands up again.
//  * The classic Roblox ragdoll script works on the player's character: Enabled = false,
//    :Destroy() or Part1 = nil all count; GetState() says "Physics".
//  * Switching them back on gets the character up; respawning gives it fresh joints.
//  * One dangling arm doesn't knock the whole body over.
//  * NPCs: the same script, PlatformStand and ChangeState(Ragdoll / GettingUp) work on them.
//  * A rig that never had joints (an old saved NPC) isn't mistaken for a ragdoll.
//  * Multiplayer: when the server holds a player's body down, their computer drops it.
//
//   MotorRagdollTests <a game file with a baseplate>
#include "core/Log.h"
#include "game/GameSession.h"
#include "renderer/Mesh.h"
#include "scene/JointRagdoll.h"
#include "scene/Npc.h"
#include "scene/Player.h"
#include "scene/Scene.h"
#include "scene/Serializer.h"

#include <imgui.h>
#include <iostream>
#include <string>
#include <vector>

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

void frames(GameSession& session, int n) {
    for (int i = 0; i < n; ++i) session.update(1.0f / 60.0f, 0.0f, false);
}

// The ragdoll script half of Roblox's games use, for the character `who` (a Lua expression).
std::string ragdollScript(const std::string& who, const std::string& how = "m.Enabled = false") {
    return "local ch = " + who + R"(
        ch:FindFirstChildOfClass("Humanoid").BreakJointsOnDeath = false
        for _, m in ipairs(ch:GetDescendants()) do
            if m:IsA("Motor6D") and m.Name ~= "RootJoint" then
                local a0 = Instance.new("Attachment") a0.Name = "RagA0" a0.CFrame = m.C0 a0.Parent = m.Part0
                local a1 = Instance.new("Attachment") a1.Name = "RagA1" a1.CFrame = m.C1 a1.Parent = m.Part1
                local s = Instance.new("BallSocketConstraint") s.Name = "RagSocket"
                s.Attachment0 = a0 s.Attachment1 = a1 s.LimitsEnabled = true s.TwistLimitsEnabled = true
                s.Parent = m.Parent
                )" + how + R"(
            end
        end
    )";
}
std::string unragdollScript(const std::string& who) {
    return "local ch = " + who + R"(
        for _, d in ipairs(ch:GetDescendants()) do
            if d:IsA("Motor6D") then d.Enabled = true
            elseif d.Name == "RagSocket" or d.Name == "RagA0" or d.Name == "RagA1" then d:Destroy() end
        end
        ch:FindFirstChildOfClass("Humanoid"):ChangeState(Enum.HumanoidStateType.GettingUp)
    )";
}

// How upright a body is (1 = standing, 0 = lying flat).
float upright(SceneNode* rig) {
    SceneNode* torso = rig ? rig->findChild("Torso") : nullptr;
    if (!torso) return -1.0f;
    return glm::normalize(glm::vec3(torso->worldMatrix()[1])).y;
}
}  // namespace

int main(int argc, char** argv) {
    if (argc < 2) { std::cerr << "usage: MotorRagdollTests <game file>\n"; return 2; }
    Mesh::headless = true;
    ImGui::CreateContext();
    ImGui::GetIO().DisplaySize = ImVec2(1280, 720);
    unsigned char* pixels = nullptr;
    int pw = 0, ph = 0;
    ImGui::GetIO().Fonts->GetTexDataAsRGBA32(&pixels, &pw, &ph);

    // --- Counting joints, without a game running ---
    {
        Scene s;
        SceneNode* rig = Player::buildRig(s, "Rig", glm::vec3(0.0f));
        JointRagdoll::Watch w;
        int there = 0;
        check(JointRagdoll::jointsOff(rig, &there) == 0 && there == 5 && !w.update(rig), "a fresh rig: all 5 joints on, not limp");
        std::vector<SceneNode*> motors;
        s.forEach([&](SceneNode* n) { if (n->isConstraint() && n->characterJoint && n->name != "RootJoint" && rig->isAncestorOf(n)) motors.push_back(n); });
        check(motors.size() == 5, "the rig has Neck, both shoulders and both hips (" + std::to_string(motors.size()) + ")");
        for (SceneNode* m : motors) if (m->name == "Right Shoulder") m->enabled = false;
        check(JointRagdoll::jointsOff(rig) == 1 && !w.update(rig), "one arm off: it dangles, the body stays up");
        for (SceneNode* m : motors) if (m->name != "Neck") m->enabled = false;
        check(JointRagdoll::jointsOff(rig) == 4 && w.update(rig), "both shoulders and hips off (Neck kept): limp");
        // A WeldConstraint holds a limb stiff too.
        auto weld = std::make_unique<SceneNode>("Stiff", NodeKind::Constraint);
        weld->constraintType = ConstraintType::Weld;
        weld->ref0 = rig->findChild("Torso")->id;
        weld->ref1 = rig->findChild("Left Leg")->id;
        s.insert(std::move(weld), rig);
        check(JointRagdoll::jointsOff(rig) == 3 && w.update(rig), "a WeldConstraint holds the leg; 3 still off = still limp");
        check(JointRagdoll::restore(s, rig) && JointRagdoll::jointsOff(rig) == 0 && !w.update(rig), "restore puts fresh joints in");

        // An old rig saved before characters had joints: never limp.
        SceneNode* old = Player::buildRig(s, "Old", glm::vec3(10.0f, 0.0f, 0.0f));
        std::vector<SceneNode*> gone;
        s.forEach([&](SceneNode* n) { if (n->isConstraint() && old->isAncestorOf(n)) gone.push_back(n); });
        for (SceneNode* n : gone) s.removeNode(n);
        JointRagdoll::Watch w2;
        check(JointRagdoll::jointsOff(old) == 5 && !w2.update(old), "a rig that never had joints isn't a ragdoll");
    }

    Scene scene;
    GameSession session(&scene);
    std::string err;
    if (!Serializer::loadGameFile(scene, argv[1], &err)) { std::cerr << "couldn't load: " << err << "\n"; return 1; }
    session.start();
    frames(session, 30);
    Player* me = scene.player();
    if (!me) { std::cerr << "no player\n"; return 1; }
    SceneNode* body = scene.findById(me->rootId());
    const std::string mine = "game:GetService(\"Players\").LocalPlayer.Character";
    run(session, "local ff = " + mine + ":FindFirstChildOfClass('ForceField') if ff then ff:Destroy() end");

    // --- The player: Enabled = false ---
    check(!me->ragdolled() && upright(body) > 0.9f, "standing to begin with");
    std::string out = run(session, ragdollScript(mine));
    check(out.find("ERROR") == std::string::npos, "the Roblox ragdoll script runs (" + out + ")");
    frames(session, 120);
    out = run(session, "print('state', " + mine + ".Humanoid:GetState())");
    check(me->jointsLimp() && me->ragdolled(), "Motor6D.Enabled = false: the body goes floppy");
    check(out.find("state Physics") != std::string::npos, "GetState() says Physics (" + out + ")");
    check(upright(body) < 0.6f, "and it falls over (upright " + std::to_string(upright(body)) + ")");
    check(!me->isDead(), "it's still alive (the Neck was switched off too)");
    out = run(session, unragdollScript(mine));
    frames(session, 90);
    check(!me->ragdolled() && !me->jointsLimp(), "switched back on: it gets up (" + out + ")");
    check(upright(body) > 0.9f, "standing again (upright " + std::to_string(upright(body)) + ")");

    // --- The player: :Destroy() and Part1 = nil, then respawning ---
    run(session, ragdollScript(mine, "m:Destroy()"));
    frames(session, 30);
    check(me->ragdolled(), "motor:Destroy(): floppy too");
    me->loadCharacter();
    frames(session, 30);
    check(JointRagdoll::jointsOff(body) == 0 && !me->ragdolled(), "respawning gives the body fresh joints");
    run(session, ragdollScript(mine, "m.Part1 = nil"));
    frames(session, 30);
    check(me->ragdolled(), "motor.Part1 = nil: floppy too");
    me->loadCharacter();
    frames(session, 30);

    // --- Only one arm ---
    run(session, "local ch = " + mine + " ch.Torso['Right Shoulder'].Enabled = false");
    frames(session, 30);
    check(!me->ragdolled(), "one shoulder off doesn't knock the body over");
    run(session, "local ch = " + mine + " ch.Torso['Right Shoulder'].Enabled = true");

    // --- Multiplayer: the host says the server holds this body down ---
    me->humanoid().heldByHost = true;
    frames(session, 60);
    check(me->ragdolled(), "held down by the host: floppy");
    me->humanoid().heldByHost = false;
    frames(session, 60);
    check(!me->ragdolled(), "let go by the host: it gets up");

    // --- An NPC ---
    SceneNode* dummy = Player::buildRig(scene, "Dummy", glm::vec3(8.0f, 0.0f, 8.0f));
    frames(session, 40);   // (the NPC system adopts it on its next look round)
    Npc* npc = scene.npcs().find(dummy->id);
    check(npc != nullptr, "the dummy is an NPC");
    if (npc) {
        out = run(session, ragdollScript("workspace.Dummy"));
        frames(session, 120);
        out += run(session, "print('state', workspace.Dummy.Humanoid:GetState())");
        check(npc->ragdoll.active() && upright(dummy) < 0.6f, "NPC: Motor6Ds off, it flops over (upright " + std::to_string(upright(dummy)) + ")");
        check(out.find("state Physics") != std::string::npos, "NPC GetState() says Physics (" + out + ")");
        run(session, unragdollScript("workspace.Dummy"));
        frames(session, 30);
        check(!npc->ragdoll.active() && upright(dummy) > 0.9f && npc->humanoid.health > 0.0f, "NPC: switched back on, it stands up");

        run(session, "workspace.Dummy.Humanoid:ChangeState(Enum.HumanoidStateType.Ragdoll)");
        frames(session, 60);
        out = run(session, "print('state', workspace.Dummy.Humanoid:GetState())");
        check(npc->ragdoll.active() && out.find("state Ragdoll") != std::string::npos, "NPC: ChangeState(Ragdoll) (" + out + ")");
        run(session, "workspace.Dummy.Humanoid:ChangeState(Enum.HumanoidStateType.GettingUp)");
        frames(session, 10);
        check(!npc->ragdoll.active(), "NPC: ChangeState(GettingUp) stands it up");

        run(session, "workspace.Dummy.Humanoid.PlatformStand = true");
        frames(session, 60);
        check(npc->ragdoll.active(), "NPC: PlatformStand");
        run(session, "workspace.Dummy.Humanoid.PlatformStand = false");
        frames(session, 10);
        check(!npc->ragdoll.active(), "NPC: PlatformStand off");

        // Killed while floppy: it dies as a ragdoll (no getting up).
        run(session, ragdollScript("workspace.Dummy"));
        frames(session, 30);
        run(session, "workspace.Dummy.Humanoid.Health = 0");
        frames(session, 60);
        check(npc->dead && npc->ragdoll.active(), "NPC: killed while floppy, it stays down dead");
    }

    std::cout << (failures ? "FAILED: " : "all passed: ") << failures << "\n";
    return failures ? 1 : 0;
}
