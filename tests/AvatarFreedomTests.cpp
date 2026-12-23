// Character freedom: sizes, whole outfits in scripts, characters moved by their own controller,
// the dog / ball / car templates and Avatar Settings' rules (scene/AvatarRules.h,
// scene/StarterTemplates.cpp, scripting/AvatarScript.cpp).
//
//   AvatarFreedomTests <a game file with a baseplate and a player>
#include "core/Log.h"
#include "game/GameSession.h"
#include "renderer/Mesh.h"
#include "scene/Physics.h"
#include "scene/Player.h"
#include "scene/Scene.h"
#include "scene/SceneNode.h"
#include "scene/Serializer.h"
#include "scene/StarterCharacter.h"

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
void play(GameSession& session, float seconds, ImGuiKey hold = ImGuiKey_None) {
    if (hold != ImGuiKey_None) ImGui::GetIO().AddKeyEvent(hold, true);
    for (int i = 0; i < (int)(seconds * 60.0f); ++i) {
        ImGui::NewFrame();
        session.update(1.0f / 60.0f, 90.0f, true);   // (looking along -Z)
        ImGui::EndFrame();
    }
    if (hold != ImGuiKey_None) ImGui::GetIO().AddKeyEvent(hold, false);
}
bool loadGame(Scene& scene, const char* file) {
    std::string err;
    if (!Serializer::loadGameFile(scene, file, &err)) { std::cerr << "couldn't load: " << err << "\n"; return false; }
    scene.world().spawnForceField = 0.0f;
    return scene.player() && scene.player()->root();
}
void floorUnder(GameSession& session, Scene& scene) {   // (a floor away from the game's obstacles)
    run(session, "local f = Instance.new('Part') f.Name = 'TestFloor' f.Anchored = true "
                 "f.Size = Vector3.new(400, 2, 400) f.Position = Vector3.new(900, 99, 900) f.Parent = workspace");
    scene.player()->root()->transform.position = glm::vec3(900.0f, 100.2f, 900.0f);
    play(session, 1.0f);
}
bool near(float a, float b, float by = 0.02f) { return std::abs(a - b) <= by; }
float topOf(const SceneNode* rig, const char* part) {
    const SceneNode* p = rig ? rig->findChild(part) : nullptr;
    return p ? Physics::worldBounds(p).max.y : 0.0f;
}
const char* kMe = "local me = game:GetService('Players').LocalPlayer local hum = me.Character.Humanoid ";
} // namespace

int main(int argc, char** argv) {
    if (argc < 2) { std::cerr << "usage: AvatarFreedomTests <game file>\n"; return 2; }
    Mesh::headless = true;
    ImGui::CreateContext();
    ImGui::GetIO().DisplaySize = ImVec2(1280, 720);
    unsigned char* pixels = nullptr;
    int pw = 0, ph = 0;
    ImGui::GetIO().Fonts->GetTexDataAsRGBA32(&pixels, &pw, &ph);
    const std::string me = kMe;

    // 1. Sizes, from scripts.
    {
        Scene scene;
        GameSession session(&scene);
        if (!loadGame(scene, argv[1])) return 1;
        session.start();
        floorUnder(session, scene);
        Player& p = *scene.player();
        const float feet = p.root()->transform.position.y, tall = topOf(p.root(), "Head") - feet;
        const glm::vec3 head = Physics::worldBounds(p.root()->findChild("Head")).max - Physics::worldBounds(p.root()->findChild("Head")).min;
        std::string out = run(session, me + "local d = hum:GetAppliedDescription() d.HeightScale = 2 d.WidthScale = 2 d.DepthScale = 2 "
                                            "hum:ApplyDescription(d) print(hum:GetAppliedDescription().HeightScale, hum.BodyHeightScale.Value)");
        check(out.find("2") != std::string::npos && out.find("ERROR") == std::string::npos, "a description makes you twice as big: " + out);
        play(session, 0.5f);
        check(near(p.root()->transform.position.y, feet, 0.05f), "a giant still stands on the floor");
        const AABB big = Physics::worldBounds(p.root()->findChild("Head"));
        check(near(big.max.x - big.min.x, head.x, 0.05f), "its head keeps its own size");
        check(topOf(p.root(), "Head") - feet > tall * 1.6f, "it's much taller");
        check(near(Physics::bodyOf(p.root()).y, Physics::kCharHeight * 2.0f), "and so is the box it bumps into things with");
        // A gap a normal character fits under and the giant doesn't.
        run(session, "local w = Instance.new('Part') w.Name = 'Beam' w.Anchored = true w.Size = Vector3.new(20, 1, 1) "
                     "w.Position = Vector3.new(900, 104.5, 896) w.Parent = workspace");
        const float zWas = p.root()->transform.position.z;
        play(session, 1.6f, ImGuiKey_W);
        const float bigWent = std::abs(p.root()->transform.position.z - zWas);
        out = run(session, me + "hum:ApplyDescription(Instance.new('HumanoidDescription')) print(hum.BodyHeightScale.Value, hum:FindFirstChild('HeadScale').Value)");
        check(out.rfind("1", 0) == 0, "a plain description is the normal size again: " + out);
        p.root()->transform.position = glm::vec3(900.0f, 100.2f, zWas);
        play(session, 1.6f, ImGuiKey_W);
        const float smallWent = std::abs(p.root()->transform.position.z - zWas);
        check(bigWent < 4.0f && smallWent > 5.0f, "the giant is stopped by a low beam, a normal character walks under it (" +
                                                       std::to_string(bigWent) + ", " + std::to_string(smallWent) + ")");
        out = run(session, me + "hum.BodyWidthScale.Value = 0.5 print(hum:GetAppliedDescription().WidthScale) "
                                "hum.AutomaticScalingEnabled = false hum:ApplyDescription(Instance.new('HumanoidDescription')) print(hum.BodyWidthScale.Value)");
        check(out == "0.50.5", "BodyWidthScale.Value sets it, AutomaticScalingEnabled = false keeps it: " + out);
        // Dying and coming back keeps the size.
        run(session, me + "hum.Health = 0");
        play(session, 1.0f);
        run(session, "game.Players.LocalPlayer:LoadCharacter()");
        play(session, 0.5f);
        check(near(p.root()->transform.scale.x, 0.5f), "the size is kept after a respawn");
        session.stop();
    }

    // 2. Whole outfits.
    {
        Scene scene;
        GameSession session(&scene);
        if (!loadGame(scene, argv[1])) return 1;
        session.start();
        std::string out = run(session, me + R"(
            local d = hum:GetAppliedDescription()
            d.Torso, d.LeftArm, d.WalkAnimation, d.IdleAnimation = 77, "gb:78", 90, 91
            d:SetAccessories({ { AssetId = 12, AccessoryType = Enum.AccessoryType.Hat }, { AssetId = 13, AccessoryType = Enum.AccessoryType.Waist } })
            hum:ApplyDescription(d)
            local e = hum:GetAppliedDescription()
            local list = e:GetAccessories()
            print(e.Torso, e.LeftArm, e.RightArm, e.WalkAnimation, e.RunAnimation, #list, list[1].AssetId, list[2].AssetId)
        )");
        check(out == "77 78 0 90 0 2 12 13", "body parts, animations and SetAccessories: " + out);
        const auto look = Player::lookOf(scene, scene.player()->root());
        check(look["bodyParts"].value("Left Arm", std::string()) == "gb:78" && look["animations"].value("walk", std::string()) == "gb:90",
              "they're in the look everyone gets");
        out = run(session, R"(
            local Players = game:GetService("Players")
            local d = Instance.new("HumanoidDescription")
            d.TorsoColor = Color3.new(1, 0, 0) d.HeightScale = 1.5
            local a = Players:CreateHumanoidModelFromDescription(d, Enum.HumanoidRigType.B6)
            local b = Players:CreateHumanoidModelFromDescription(d, Enum.HumanoidRigType.B15)
            print(a.Parent, a.Torso.Color.R, a.Humanoid.RigType == Enum.HumanoidRigType.B6, b.Humanoid.RigType == Enum.HumanoidRigType.B15, b.UpperTorso.Color.R)
            a.Name = "Guard" a.Parent = workspace a:PivotTo(CFrame.new(20, 30, 20))
            print(a.Humanoid.BodyHeightScale.Value, a.Humanoid.Health > 0)
        )");
        check(out == "nil 1.0 true true 1.01.5 true" || out == "nil 1 true true 11.5 true", "CreateHumanoidModelFromDescription, B6 and B15: " + out);
        // A B15 one is alive too: it walks, swings its arms and dies.
        floorUnder(session, scene);
        run(session, "local g = game.Players:CreateHumanoidModelFromDescription(Instance.new('HumanoidDescription'), Enum.HumanoidRigType.B15) "
                     "g.Name = 'Walker' g.Parent = workspace g:PivotTo(CFrame.new(910, 101.5, 900)) g.Humanoid:MoveTo(Vector3.new(910, 100, 920))");
        SceneNode* walker = nullptr;
        scene.forEach([&](SceneNode* n) { if (n->name == "Walker") walker = n; });
        const glm::vec3 from = walker ? walker->transform.position : glm::vec3(0.0f);
        play(session, 0.8f);
        check(walker && walker->transform.position.z > from.z + 3.0f && near(walker->transform.position.y, 100.0f, 0.1f), "a B15 character nobody plays walks on the floor");
        check(walker && std::abs(walker->findChild("LeftLowerArm")->transform.position.z) > 0.02f, "and swings its arms");
        out = run(session, "workspace.Walker.Humanoid.Health = 0");
        play(session, 0.5f);
        check(out.empty(), "and can die: " + out);
        out = run(session, "local p = game.Players.LocalPlayer local d = Instance.new('HumanoidDescription') d.HeadColor = Color3.new(0, 1, 0) "
                           "p:LoadCharacterWithHumanoidDescription(d) print(p.Character.Head.Color.G)");
        check(out == "1.0" || out == "1", "LoadCharacterWithHumanoidDescription: " + out);
        out = run(session, "print(pcall(function() return game.Players:GetHumanoidDescriptionFromUserId(-5) end))");
        check(out.rfind("false", 0) == 0, "GetHumanoidDescriptionFromUserId says when there's nobody: " + out);
        session.stop();
    }

    // 3. Your own controller, and BreakJointsOnDeath / RequiresNeck.
    {
        Scene scene;
        GameSession session(&scene);
        if (!loadGame(scene, argv[1])) return 1;
        session.start();
        floorUnder(session, scene);
        Player& p = *scene.player();
        run(session, me + "hum.EvaluateStateMachine = false me.Character:PivotTo(CFrame.new(900, 110, 900))");
        const float up = p.root()->transform.position.y;
        play(session, 0.5f, ImGuiKey_W);
        const glm::vec3 at = p.root()->transform.position;
        check(up > 105.0f && near(at.y, up, 0.05f) && near(at.z, 900.0f, 0.05f), "EvaluateStateMachine = false: no falling and no walking (" + std::to_string(at.x) + ", " + std::to_string(at.y) + ", " + std::to_string(at.z) + ")");
        run(session, me + "me.Character.HumanoidRootPart.AssemblyLinearVelocity = Vector3.new(6, 0, 0)");
        play(session, 0.5f);
        check(near(p.root()->transform.position.x - at.x, 3.0f, 0.4f), "a script's speed carries it");
        run(session, me + "me.Character.HumanoidRootPart.AssemblyLinearVelocity = Vector3.new(0, -30, 0)");
        play(session, 1.0f);
        check(p.root()->transform.position.y > 99.9f, "it still stops at the floor");
        run(session, me + "hum.EvaluateStateMachine = true");
        play(session, 0.6f, ImGuiKey_W);
        check(p.root()->transform.position.z < 899.0f, "back on: it walks again");
        std::string out = run(session, me + "hum.CameraOffset = Vector3.new(0, 3, 0) print(hum.CameraOffset.Y, hum.BreakJointsOnDeath, hum.RequiresNeck)");
        check(out == "3.0 true true" || out == "3 true true", "CameraOffset, BreakJointsOnDeath, RequiresNeck: " + out);
        run(session, me + "hum.BreakJointsOnDeath = false hum.Health = 0");
        play(session, 1.0f);
        check(p.isDead() && p.root() && p.root()->findChild("Torso") && p.root()->findChild("Left Arm"), "dead in one piece");
        const glm::vec3 torso(p.root()->findChild("Torso")->worldMatrix()[3]), arm(p.root()->findChild("Left Arm")->worldMatrix()[3]);
        check(glm::length(torso - arm) < 1.6f, "the arm is still on (" + std::to_string(glm::length(torso - arm)) + ")");
        run(session, "game.Players.LocalPlayer:LoadCharacter()");
        play(session, 0.5f);
        run(session, me + "hum.RequiresNeck = false me.Character.Head:Destroy()");
        play(session, 0.3f);
        check(!p.isDead(), "RequiresNeck = false: alive without a head");
        run(session, me + "hum.RequiresNeck = true");
        play(session, 0.3f);
        check(p.isDead(), "RequiresNeck: no head, no life");
        session.stop();
    }

    // 4. The templates: each is made, saved, and moves when you hold forward.
    for (const char* kind : {"dog", "ball", "car"}) {
        Scene scene;
        GameSession session(&scene);
        if (!loadGame(scene, argv[1])) return 1;
        const std::string name = kind;
        check(StarterCharacter::makeTemplate(scene, kind) != nullptr, name + ": made");
        check(scene.world().avatar.ownController == (name != "dog"), name + ": the right controller setting");
        session.start();
        floorUnder(session, scene);
        Player& p = *scene.player();
        const glm::vec3 at = p.root()->transform.position;
        const glm::vec3 body = Physics::bodyOf(p.root());
        check(!near(body.y, Physics::kCharHeight) && near(at.y, 100.0f, 0.1f), name + ": its own collision box, standing on the floor (" +
                                                                                  std::to_string(body.y) + " tall, at " + std::to_string(at.y) + ")");
        play(session, 1.5f, ImGuiKey_W);
        const glm::vec3 went = p.root()->transform.position - at;
        check(-went.z > 4.0f, name + ": drives forward (" + std::to_string(went.x) + ", " + std::to_string(went.z) + ")");
        play(session, 3.0f);
        const glm::vec3 rest = p.root()->transform.position;
        play(session, 0.5f);
        check(glm::length(p.root()->transform.position - rest) < 0.1f, name + ": stops when you let go");
        check(!p.isDead(), name + ": alive");
        session.stop();
    }

    // 5. Avatar Settings' rules: saved with the game, used on entering it, and undone on Stop.
    {
        Scene scene;
        GameSession session(&scene);
        if (!loadGame(scene, argv[1])) return 1;
        AvatarRules& rules = scene.world().avatar;
        check(Serializer::saveScene(scene).find("\"avatar\":") == std::string::npos, "a game that changed nothing saves nothing new");
        rules.clothing = AvatarRules::Pick::Game;
        rules.shirt = "gb:55";
        rules.accessories = AvatarRules::Pick::Remove;
        rules.smallest = rules.biggest = BodyScale{1.4f, 1.2f, 1.2f, 1.0f, 0.0f, 0.0f};
        rules.autoJump = true;
        Scene again;
        Serializer::loadScene(again, Serializer::saveScene(scene));
        check(again.world().avatar == rules, "the rules are saved with the game");
        scene.player()->setAccessories({{"hat", "gb:9"}});
        const auto own = Player::lookOf(scene, scene.player()->root());
        session.start();
        const auto look = Player::lookOf(scene, scene.player()->root());
        check(look["shirtImage"] == "gb:55" && look["accessories"].empty(), "the game's shirt, and no accessories");
        check(near(scene.player()->root()->transform.scale.y, 1.4f), "everyone is the size the game says");
        // Auto jump: walk into a low block and end up past it.
        floorUnder(session, scene);
        run(session, "local w = Instance.new('Part') w.Anchored = true w.Size = Vector3.new(20, 1.6, 1.5) "
                     "w.Position = Vector3.new(900, 100.8, 895) w.Parent = workspace");
        play(session, 3.0f, ImGuiKey_W);
        check(scene.player()->root()->transform.position.z < 893.0f, "auto jump hops over a low block");
        session.stop();
        check(Player::lookOf(scene, scene.player()->root())["accessories"] == own["accessories"], "Stop gives you your own look back");

        rules = AvatarRules{};
        rules.playersChoice = true;
        scene.player()->setBodyChoice("B15");
        session.start();
        check(scene.player()->root()->findChild("UpperTorso") != nullptr, "player's choice: someone who picked B15 is B15");
        session.stop();
    }

    // 6. StarterPlayer's settings.
    {
        Scene scene;
        GameSession session(&scene);
        if (!loadGame(scene, argv[1])) return 1;
        session.start();
        std::string out = run(session, me + R"(
            local sp = game:GetService("StarterPlayer")
            sp.CharacterWalkSpeed = 11 sp.CharacterMaxSlopeAngle = 30 sp.AutoJumpEnabled = true
            sp.CharacterUseJumpPower = false sp.CharacterJumpHeight = 5
            sp.CameraMode = Enum.CameraMode.LockFirstPerson
            print(sp.CharacterWalkSpeed, hum.WalkSpeed, hum.MaxSlopeAngle, hum.AutoJumpEnabled, hum.JumpHeight, hum.UseJumpPower, me.CameraMode == Enum.CameraMode.LockFirstPerson)
        )");
        check(out.find("11") == 0 && out.find("true") != std::string::npos && out.find("false true") != std::string::npos, "StarterPlayer sets how everyone starts: " + out);
        play(session, 3.0f);
        run(session, "game:GetService('StarterPlayer').CharacterWalkSpeed = 4");
        out = run(session, me + "print(hum.WalkSpeed)");
        check(out.rfind("11", 0) == 0, "changed later, it waits for the next spawn: " + out);
        run(session, "game.Players.LocalPlayer:LoadCharacter()");
        play(session, 0.5f);
        out = run(session, me + "print(hum.WalkSpeed)");
        check(out.rfind("4", 0) == 0, "and then counts: " + out);
        out = run(session, "print(game:GetService('StarterPlayer').LoadCharacterAppearance)");
        check(out == "true", "LoadCharacterAppearance: " + out);
        session.stop();
    }

    std::cout << (failures ? std::to_string(failures) + " failed\n" : "all good\n");
    return failures ? 1 : 0;
}
