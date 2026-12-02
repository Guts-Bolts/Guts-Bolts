// Avatar Settings (src/scene/StarterCharacter.h): players spawn as R6 (unchanged), R15
// (fifteen parts that walk) or the game's own StarterCharacter model; the setting is
// saved with the game, and scripts in the classic character come along to the new body.
//
//   StarterCharacterTests <a game file with a baseplate and a player>
#include "game/GameSession.h"
#include "renderer/Mesh.h"
#include "renderer/MeshLibrary.h"
#include "scene/Player.h"
#include "scene/Scene.h"
#include "scene/SceneNode.h"
#include "scene/Serializer.h"
#include "scene/StarterCharacter.h"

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

bool loadGame(Scene& scene, const char* file) {
    std::string err;
    if (!Serializer::loadGameFile(scene, file, &err)) { std::cerr << "couldn't load: " << err << "\n"; return false; }
    scene.world().spawnForceField = 0.0f;
    return scene.player() && scene.player()->root();
}

// A floor of our own away from the game's obstacles, with the character on it.
void standOnFloor(GameSession& session, Scene& scene, Player& p) {
    std::string err;
    session.scripts().runCommand("local f = Instance.new('Part') f.Name = 'TestFloor' f.Anchored = true "
                                 "f.Size = Vector3.new(200, 2, 200) f.Position = Vector3.new(500, 99, 500) f.Parent = workspace", err);
    p.root()->transform.position = glm::vec3(500.0f, 100.2f, 500.0f);
    play(session, 1.0f);
}

int r15PartCount(const SceneNode* rig) {
    static const char* names[] = {"Head", "UpperTorso", "LowerTorso", "LeftUpperArm", "LeftLowerArm", "LeftHand",
                                  "RightUpperArm", "RightLowerArm", "RightHand", "LeftUpperLeg", "LeftLowerLeg", "LeftFoot",
                                  "RightUpperLeg", "RightLowerLeg", "RightFoot"};
    int n = 0;
    for (const char* name : names) if (SceneNode* c = rig->findChild(name); c && c->isPart()) ++n;
    return n;
}
} // namespace

int main(int argc, char** argv) {
    if (argc < 2) { std::cerr << "usage: StarterCharacterTests <game file>\n"; return 2; }
    Mesh::headless = true;
    ImGui::CreateContext();
    ImGui::GetIO().DisplaySize = ImVec2(1280, 720);
    unsigned char* pixels = nullptr;
    int pw = 0, ph = 0;
    ImGui::GetIO().Fonts->GetTexDataAsRGBA32(&pixels, &pw, &ph);

    // 1. R6 (the default): nothing changes, the same character as before.
    {
        Scene scene;
        GameSession session(&scene);
        if (!loadGame(scene, argv[1])) return 1;
        check(scene.world().avatarType == AvatarType::R6, "games start out as R6");
        check(std::string(StarterCharacter::describe(scene)) == "R6", "describe() says R6");
        const uint64_t before = scene.player()->rootId();
        session.start();
        check(scene.player()->rootId() == before, "R6: the same classic character is used (old games unchanged)");
        check(scene.player()->root()->findChild("Torso") != nullptr, "R6: it has a Torso");
        session.stop();
    }

    // 2. R15: fifteen parts with Roblox's joints, the classic character's scripts come along,
    //    the limbs swing as one piece when walking, and the setting is saved with the game.
    {
        Scene scene;
        GameSession session(&scene);
        if (!loadGame(scene, argv[1])) return 1;
        scene.world().avatarType = AvatarType::R15;
        // A script in the classic character (StarterCharacterScripts) ...
        auto s = std::make_unique<SceneNode>("SpeedBoost", NodeKind::Script);
        s->source = "-- hello";
        scene.player()->root()->addChild(std::move(s));
        const std::string oldName = scene.player()->root()->name;

        const std::string saved = Serializer::saveScene(scene);
        Scene reloaded;
        Serializer::loadScene(reloaded, saved);
        check(reloaded.world().avatarType == AvatarType::R15, "the R15 choice is saved with the game");

        session.start();
        Player& p = *scene.player();
        SceneNode* rig = p.root();
        check(rig && r15PartCount(rig) == 15, "R15: the character has all fifteen body parts");
        check(rig && rig->findChild("HumanoidRootPart") && !rig->findChild("Torso"), "R15: a HumanoidRootPart and no R6 Torso");
        check(rig && rig->findChild("LeftUpperArm") && rig->findChild("LeftUpperArm")->findChild("LeftShoulder"),
              "R15: joints are named like Roblox's (LeftUpperArm.LeftShoulder)");
        check(rig && rig->findChild("SpeedBoost") && rig->findChild("SpeedBoost")->isScript(),
              "scripts in the classic character come along to the R15 body");
        check(rig && rig->findChild("Animate"), "the R15 body has an Animate script");
        check(rig && rig->name == oldName, "the new body keeps the character's name");
        int rigs = 0;
        scene.forEach([&](SceneNode* n) { if (n->findChild("HumanoidRootPart") && n->name == oldName) ++rigs; });
        check(rigs == 1, "the old R6 body is gone (only one character)");

        standOnFloor(session, scene, p);
        check(p.root() && p.root()->transform.position.y > 98.0f, "R15: the character stands on the floor");
        SceneNode* upper = p.root()->findChild("LeftUpperLeg");
        SceneNode* lower = p.root()->findChild("LeftLowerLeg");
        const auto& rest = p.restPose();
        float most = 0.0f, lowerMoved = 0.0f;
        p.scriptMove(glm::vec3(0.0f, 0.0f, 1.0f));
        for (int i = 0; i < 90; ++i) {
            play(session, 1.0f / 60.0f);
            if (upper) most = std::max(most, std::abs(upper->transform.rotation.x - rest.at(upper->id).rotation.x));
            if (lower) lowerMoved = std::max(lowerMoved, glm::length(lower->transform.position - rest.at(lower->id).position));
        }
        p.scriptMove(glm::vec3(0.0f));
        check(most > 10.0f, "R15: the upper leg swings when walking (" + std::to_string(most) + " degrees)");
        check(lowerMoved > 0.05f, "R15: the lower leg swings along with it");
        // humanoid.RigType from a script.
        std::string err;
        session.scripts().runCommand("workspace:SetAttribute('Rig', tostring(workspace['" + oldName + "'].Humanoid.RigType))", err);
        std::string rigType;
        for (const auto& a : scene.root()->attributes) if (a.name == "Rig") rigType = a.s;
        check(rigType.find("R15") != std::string::npos, "humanoid.RigType says R15 (got \"" + rigType + "\" " + err + ")");
        session.stop();
    }

    // 3. The game's own StarterCharacter: everyone spawns as a copy of it.
    {
        Scene scene;
        GameSession session(&scene);
        if (!loadGame(scene, argv[1])) return 1;
        SceneNode* made = StarterCharacter::make(scene, false);
        check(made && made->parent && made->parent->name == "StarterPlayer", "Make puts a StarterCharacter in StarterPlayer");
        check(StarterCharacter::find(scene) == made, "find() finds it");
        check(std::string(StarterCharacter::describe(scene)) == "Custom", "describe() says Custom");
        // Make it special: a purple head and a tail.
        made->findChild("Head")->color = glm::vec3(0.6f, 0.1f, 0.8f);
        auto tail = std::make_unique<SceneNode>("Tail");
        tail->primitiveType = PrimitiveType::Cube;
        tail->mesh = MeshLibrary::get(PrimitiveType::Cube);
        tail->transform.position = glm::vec3(0.0f, 1.0f, -0.5f);
        tail->transform.scale = glm::vec3(0.2f, 0.2f, 1.0f);
        made->addChild(std::move(tail));
        session.start();
        SceneNode* rig = scene.player()->root();
        check(rig && rig->findChild("Tail"), "the player spawns as the StarterCharacter (it has the tail)");
        check(rig && rig->findChild("Head") && glm::length(rig->findChild("Head")->color - glm::vec3(0.6f, 0.1f, 0.8f)) < 0.01f,
              "its own colours are kept (no avatar put on it)");
        check(rig && rig != made && made->parent && made->parent->name == "StarterPlayer",
              "it's a copy: the StarterCharacter stays in StarterPlayer");
        Player& p = *scene.player();
        standOnFloor(session, scene, p);
        check(p.root() && std::abs(p.root()->transform.position.y - 100.0f) < 1.5f, "the custom character stands on the floor");
        session.stop();
    }

    // 4. A model with no HumanoidRootPart gets one, and is stood on the spawn by its lowest part.
    {
        Scene scene;
        if (!loadGame(scene, argv[1])) return 1;
        SceneNode* sp = scene.serviceFolder("StarterPlayer", true);
        auto model = std::make_unique<SceneNode>("StarterCharacter", NodeKind::Model);
        auto blob = std::make_unique<SceneNode>("Blob");
        blob->primitiveType = PrimitiveType::Cube;
        blob->mesh = MeshLibrary::get(PrimitiveType::Cube);
        blob->transform.position = glm::vec3(3.0f, 10.0f, 3.0f);   // floating somewhere odd
        blob->transform.scale = glm::vec3(2.0f, 2.0f, 2.0f);
        model->addChild(std::move(blob));
        scene.insert(std::move(model), sp);
        SceneNode* rig = StarterCharacter::build(scene, "Tester", glm::vec3(0.0f, 5.0f, 0.0f));
        SceneNode* b = rig ? rig->findChild("Blob") : nullptr;
        check(rig && rig->findChild("HumanoidRootPart"), "a HumanoidRootPart is added when the model has none");
        check(b && std::abs(glm::vec3(b->worldMatrix()[3]).y - 6.0f) < 0.05f, "its lowest part stands on the spawn");
        check(b && std::abs(glm::vec3(b->worldMatrix()[3]).x) < 0.05f, "it's centred over the spawn");
    }

    std::cout << (failures ? "FAILED" : "all passed") << " (" << failures << " failures)\n";
    return failures ? 1 : 0;
}
