// The player bodies are called B6 and B15 (not Roblox's names). Old games saved with
// "R15", and scripts made for Roblox that say Enum.HumanoidRigType.R6 / R15, keep working.
//
//   BodyNameTests <a game file with a baseplate and a player>
#include "game/GameSession.h"
#include "renderer/Mesh.h"
#include "scene/Player.h"
#include "scene/Scene.h"
#include "scene/SceneNode.h"
#include "scene/Serializer.h"
#include "scene/StarterCharacter.h"

#include <imgui.h>
#include <nlohmann/json.hpp>
#include <iostream>
#include <string>

namespace {
int failures = 0;
void check(bool ok, const std::string& what) {
    std::cout << (ok ? "ok    " : "FAIL  ") << what << "\n";
    if (!ok) ++failures;
}

std::string attr(Scene& scene, const std::string& name) {
    for (const auto& a : scene.root()->attributes) if (a.name == name) return a.s;
    return "";
}
} // namespace

int main(int argc, char** argv) {
    if (argc < 2) { std::cerr << "usage: BodyNameTests <game file>\n"; return 2; }
    Mesh::headless = true;
    ImGui::CreateContext();
    ImGui::GetIO().DisplaySize = ImVec2(1280, 720);
    unsigned char* pixels = nullptr;
    int pw = 0, ph = 0;
    ImGui::GetIO().Fonts->GetTexDataAsRGBA32(&pixels, &pw, &ph);

    // 1. Saving and loading.
    {
        Scene scene;
        std::string err;
        if (!Serializer::loadGameFile(scene, argv[1], &err)) { std::cerr << "couldn't load: " << err << "\n"; return 1; }
        check(std::string(StarterCharacter::describe(scene)) == "B6", "games start out as B6");
        scene.world().avatarType = AvatarType::B15;
        check(std::string(StarterCharacter::describe(scene)) == "B15", "describe() says B15");
        nlohmann::json j = nlohmann::json::parse(Serializer::saveScene(scene));
        check(j["world"].value("avatarType", "") == "B15", "new saves say \"B15\"");

        j["world"]["avatarType"] = "R15";   // a game saved before the rename
        Scene old;
        Serializer::loadScene(old, j.dump());
        check(old.world().avatarType == AvatarType::B15, "an old save that says \"R15\" loads as B15");
        j["world"].erase("avatarType");
        Scene plain;
        Serializer::loadScene(plain, j.dump());
        check(plain.world().avatarType == AvatarType::B6, "a save without it is B6");
    }

    // 2. Scripts: RigType says B15, and Roblox's names still match it.
    {
        Scene scene;
        GameSession session(&scene);
        std::string err;
        if (!Serializer::loadGameFile(scene, argv[1], &err)) { std::cerr << "couldn't load: " << err << "\n"; return 1; }
        scene.world().spawnForceField = 0.0f;
        scene.world().avatarType = AvatarType::B15;
        session.start();
        const std::string who = scene.player()->root()->name;
        session.scripts().runCommand(
            "local h = workspace['" + who + "'].Humanoid "
            "workspace:SetAttribute('Rig', tostring(h.RigType)) "
            "workspace:SetAttribute('Old', tostring(h.RigType == Enum.HumanoidRigType.R15)) "
            "workspace:SetAttribute('New', tostring(h.RigType == Enum.HumanoidRigType.B15)) "
            "workspace:SetAttribute('Six', tostring(Enum.HumanoidRigType.R6 == Enum.HumanoidRigType.B6))", err);
        check(attr(scene, "Rig") == "B15", "humanoid.RigType says B15 (got \"" + attr(scene, "Rig") + "\" " + err + ")");
        check(attr(scene, "Old") == "true", "Roblox scripts' Enum.HumanoidRigType.R15 still matches");
        check(attr(scene, "New") == "true", "Enum.HumanoidRigType.B15 matches");
        check(attr(scene, "Six") == "true", "Enum.HumanoidRigType.R6 is B6");
        session.stop();
    }

    std::cout << (failures ? "FAILED: " : "all passed") << (failures ? std::to_string(failures) : "") << "\n";
    return failures ? 1 : 0;
}
