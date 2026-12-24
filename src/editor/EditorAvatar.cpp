// HOME > Avatar (and AVATAR > Avatar Settings): what players spawn as, like Roblox's
// Game Settings > Avatar. B6 (the classic body), B15, or the game's own StarterCharacter
// (a Model in StarterPlayer). Also: the character isn't in the world while you build.
#include "Editor.h"
#include "../core/Log.h"
#include "../scene/Player.h"
#include "../scene/Scene.h"
#include "../scene/SceneNode.h"
#include "../scene/StarterCharacter.h"
#include "panels/ViewportPanel.h"
#include <nlohmann/json.hpp>
#include <cstdio>
#include <filesystem>
#include <glm/gtc/matrix_transform.hpp>
#include <fstream>
#include <sstream>

#include <imgui.h>
#include <string>
#include <vector>

namespace {
// A StarterCharacter taken out into the Workspace to be changed (Edit it below).
SceneNode* beingEdited(Scene& scene) {
    for (auto& c : scene.root()->children)
        if (c->name == "StarterCharacter" && c->kind == NodeKind::Model) return c.get();
    return nullptr;
}

// Where a StarterCharacter stands while you change it: on top of the SpawnLocation (so it
// isn't buried in the floor), or where the camera looks.
glm::vec3 editSpot(Scene& scene, const glm::vec3& fallback) {
    glm::vec3 at = fallback;
    Player::findSpawn(scene, true, glm::vec3(1.0f), at);
    return at;
}

int countParts(const SceneNode* n) {
    int k = n->isPart() ? 1 : 0;
    for (const auto& c : n->children) k += countParts(c.get());
    return k;
}
} // namespace

// Roblox never shows the player's character in Studio until someone playtests. Ours is
// still kept (it holds the game's character scripts and colours), but it stays out of
// sight while you build. Pick it in the Explorer (StarterPlayer) and it shows, so it
// can still be looked at and dressed.
void Editor::hideCharacterWhileBuilding() {
    Player* p = m_scene->player();
    SceneNode* r = p ? p->root() : nullptr;
    if (!r) return;
    if (m_playing) { r->editorHidden = false; return; }
    bool picked = false;
    for (SceneNode* n : m_scene->selection())
        if (n == r || r->isAncestorOf(n)) picked = true;
    r->editorHidden = !picked;
}

void Editor::renderAvatarSettings() {
    if (!m_showAvatarSettings) return;
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(ImVec2(vp->WorkPos.x + vp->WorkSize.x * 0.5f - 230, vp->WorkPos.y + 120), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSize(ImVec2(460, 520), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("Avatar Settings", &m_showAvatarSettings)) { ImGui::End(); return; }
    WorldSettings& w = m_scene->world();
    SceneNode* custom = StarterCharacter::find(*m_scene);
    SceneNode* editing = beingEdited(*m_scene);
    const bool building = !m_playing;

    ImGui::PushTextWrapPos(0);
    ImGui::TextDisabled("What everyone spawns as when the game runs. The character isn't in the world while you "
                        "build: press Play to see it.");
    ImGui::Spacing();
    const std::string now = custom ? "Your own StarterCharacter" : std::string(StarterCharacter::describe(*m_scene));
    ImGui::Text("Players spawn as: %s", now.c_str());

    ImGui::SeparatorText("Avatar type");
    ImGui::BeginDisabled(!building || custom != nullptr);
    int type = (int)w.avatarType;
    if (ImGui::RadioButton("B6 (classic)", &type, 0)) w.avatarType = AvatarType::B6;
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Six parts: Head, Torso, two arms and two legs. Every game used this before,\n"
                          "and players' clothing, body bundles and Avatar page look fit it best.");
    if (ImGui::RadioButton("B15", &type, 1)) w.avatarType = AvatarType::B15;
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Fifteen parts: upper and lower arms and legs, hands, feet and two torso halves,\n"
                          "with the usual joint names (Waist, LeftShoulder, RightKnee...).\n"
                          "Players keep their colours, face and hats. With Smooth bending on, their\n"
                          "shirts, pants and T-shirts show on it too.");
    if (w.avatarType == AvatarType::B15) {
        ImGui::Indent();
        ImGui::Checkbox("Smooth bending", &w.smoothB15);
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("Draw the B15 body as one smooth skin that bends at the elbows, knees,\n"
                              "wrists, ankles and waist, instead of fifteen separate blocks.\n"
                              "The fifteen parts are still there for scripts, joints and physics.\n"
                              "Players' shirts, pants and T-shirts are worn on the skin.");
        ImGui::Unindent();
    }
    ImGui::EndDisabled();
    if (custom) ImGui::TextDisabled("(Your StarterCharacter is used instead. Delete it to pick B6 or B15 again.)");

    ImGui::SeparatorText("Your own character (StarterCharacter)");
    ImGui::TextDisabled("Like Roblox: a Model called StarterCharacter inside StarterPlayer replaces the body. "
                        "Make it any shape you like; give it a HumanoidRootPart (one is added if it's missing). "
                        "Parts named like B6 or B15 limbs swing when walking. Players' own avatars aren't put on it.");
    ImGui::BeginDisabled(!building);
    if (editing) {
        ImGui::TextColored(ImVec4(1.0f, 0.75f, 0.3f, 1.0f),
                           "Your StarterCharacter is out in the Workspace so you can change it. Put it back in "
                           "StarterPlayer when you're done, or it'll be just a model in the world when you play.");
        if (ImGui::Button("Done: put it back in StarterPlayer")) {
            if (SceneNode* sp = m_scene->serviceFolder("StarterPlayer", true)) {
                if (custom && custom != editing) m_scene->removeNode(custom);   // (only one)
                m_scene->reparent(editing, sp);
                editing->transform.position = glm::vec3(0.0f);
                m_scene->deselect();
                Log::system("StarterCharacter is in StarterPlayer: everyone spawns as it.");
            }
        }
    } else if (custom) {
        ImGui::Text("StarterPlayer > StarterCharacter (%d parts)", countParts(custom));
        if (ImGui::Button("Take it out to change it")) {
            m_scene->reparent(custom, m_scene->root());
            custom->transform.position = editSpot(*m_scene, spawnPoint());
            m_scene->select(custom);
            Log::system("StarterCharacter is in the Workspace: change it, then press \"Done\" in Avatar Settings.");
        }
        ImGui::SameLine();
        if (ImGui::Button("Stop using it")) {
            m_scene->removeNode(custom);
            Log::system("Deleted the StarterCharacter: players spawn as " +
                        std::string(StarterCharacter::describe(*m_scene)) + " again (Ctrl+Z brings it back).");
        }
    } else {
        ImGui::TextDisabled("Start from a copy of a body and change it (resize, recolour, swap parts for MeshParts, add "
                            "a tail...). Or drag any Model into StarterPlayer and name it StarterCharacter.");
        for (int b15 = 0; b15 < 2; ++b15) {
            if (b15) ImGui::SameLine();
            if (ImGui::Button(b15 ? "Make one from B15" : "Make one from B6")) {
                SceneNode* made = StarterCharacter::make(*m_scene, b15 == 1);
                m_scene->reparent(made, m_scene->root());   // out where you can see it, to change it
                made->transform.position = editSpot(*m_scene, spawnPoint());
                m_scene->select(made);
                Log::system("Made a StarterCharacter. Change it, then press \"Done\" in Avatar Settings.");
            }
        }
    }
    ImGui::EndDisabled();
    if (!building) ImGui::TextDisabled("(Stop the game to change these.)");

    ImGui::SeparatorText("Scripts");
    ImGui::TextDisabled("Scripts in the classic character (StarterPlayer in the Explorer) come along to the new "
                        "body. humanoid.RigType says B6 or B15.");
    ImGui::PopTextWrapPos();
    ImGui::End();
}

// --test-mesh "avatar:open|b15|b6|make|make15|done|report" (screenshot runs).
void Editor::testAvatar(const std::string& step) {
    if (step == "open") m_showAvatarSettings = true;
    else if (step == "b15" || step == "r15") m_scene->world().avatarType = AvatarType::B15;   // (old step names still work)
    else if (step == "b6" || step == "r6") m_scene->world().avatarType = AvatarType::B6;
    else if (step == "make" || step == "make15") {
        SceneNode* made = StarterCharacter::make(*m_scene, step == "make15");
        m_scene->reparent(made, m_scene->root());
        made->transform.position = editSpot(*m_scene, spawnPoint());
        m_scene->select(made);
    } else if (step == "done") {
        if (SceneNode* out = beingEdited(*m_scene))
            if (SceneNode* sp = m_scene->serviceFolder("StarterPlayer", true)) { m_scene->reparent(out, sp); m_scene->deselect(); }
    } else if (step.rfind("bundles", 0) == 0) {
        // bundles6:<.gbitems file>:<shirt picture>:<pants picture> (or bundles15:...): every body
        // bundle in the file on a row of B6 (or B15) characters, wearing that shirt and pants,
        // and the camera on them (for checking the shapes and how clothing fits, by eye).
        const bool b15 = step.rfind("bundles15:", 0) == 0;
        std::vector<std::string> bits;
        for (size_t at = step.find(':') + 1, end; at <= step.size(); at = end + 1) {
            end = step.find(':', at);
            if (end == std::string::npos) end = step.size();
            bits.push_back(step.substr(at, end - at));
        }
        if (bits.size() < 3) return;
        std::ifstream in(bits[0]);
        std::stringstream ss; ss << in.rdbuf();
        const nlohmann::json file = nlohmann::json::parse(ss.str(), nullptr, false);
        if (!file.is_object() || !file.contains("items")) { Log::warn("avatar: can't read " + bits[0]); return; }
        int n = 0;
        int count = 0;
        for (const auto& it : file["items"]) count += it.contains("bundle") && it["bundle"].contains("body");
        for (const auto& it : file["items"]) {
            if (!it.contains("bundle") || !it["bundle"].contains("body")) continue;
            const auto path = std::filesystem::temp_directory_path() / ("gb-bundle-look-" + std::to_string(n) + ".json");
            std::ofstream(path) << nlohmann::json{{"format", "gbbundle"}, {"body", it["bundle"]["body"]}}.dump();
            const glm::vec3 feet((float)n * 2.2f - (float)(count - 1) * 1.1f, 0.0f, 0.0f);
            SceneNode* r = b15 ? StarterCharacter::buildB15(*m_scene, it.value("name", std::string("Bundle")), feet)
                               : Player::buildRig(*m_scene, it.value("name", std::string("Bundle")), feet);
            Player::applyColors(r, {{0.96f, 0.8f, 0.65f}, {0.96f, 0.8f, 0.65f}, {0.96f, 0.8f, 0.65f}, {0.96f, 0.8f, 0.65f},
                                    {0.96f, 0.8f, 0.65f}, {0.96f, 0.8f, 0.65f}});
            Player::applyBody(*m_scene, r, path.string());
            Player::applyClothing(r, bits[1], bits[2], "");
            if (b15 && bits.size() > 3 && bits[3] == "bend") {
                // Bent at the joints, to show the bundle's slices bend with them: an arm up
                // with the elbow bent, and a knee lifted (turns about X: negative = forwards).
                auto turn = [&](std::initializer_list<const char*> names, glm::vec3 pivot, float deg) {
                    const glm::mat4 R = glm::rotate(glm::mat4(1.0f), glm::radians(deg), glm::vec3(1, 0, 0));
                    for (const char* nm : names)
                        if (SceneNode* q = r->findChild(nm)) {
                            q->transform.position = pivot + glm::vec3(R * glm::vec4(q->transform.position - pivot, 0.0f));
                            q->transform.rotation.x += deg;
                        }
                };
                auto at = [&](const char* nm, float dy) {   // the top (dy = 0.5) of a part, where it is now
                    SceneNode* q = r->findChild(nm);
                    return q ? glm::vec3(q->transform.matrix() * glm::vec4(0, dy, 0, 1)) : glm::vec3(0.0f);
                };
                turn({"RightUpperArm", "RightLowerArm", "RightHand"}, at("RightUpperArm", 0.5f), -50.0f);
                turn({"RightLowerArm", "RightHand"}, at("RightLowerArm", 0.5f), -70.0f);
                turn({"LeftUpperLeg", "LeftLowerLeg", "LeftFoot"}, at("LeftUpperLeg", 0.5f), -45.0f);
                turn({"LeftLowerLeg", "LeftFoot"}, at("LeftLowerLeg", 0.5f), 70.0f);
            }
            ++n;
        }
        Log::info("avatar: " + std::to_string(n) + " body bundles on " + (b15 ? "B15" : "B6"));
    } else if (step.rfind("shot:", 0) == 0) {
        // shot:<png file>:<x>:<y>:<z>:<look x>:<look y>:<look z>:<width>:<height>: a picture of
        // the world (no Studio around it) from there.
        float v[6] = {0, 2, 10, 0, 1.3f, 0};
        int w = 1600, h = 700;
        const size_t a = step.find(':', 5);
        const std::string out = step.substr(5, a - 5);
        if (a != std::string::npos) std::sscanf(step.c_str() + a + 1, "%f:%f:%f:%f:%f:%f:%d:%d", &v[0], &v[1], &v[2], &v[3], &v[4], &v[5], &w, &h);
        Camera cam;
        cam.useCFrame = true;
        cam.cframe = glm::inverse(glm::lookAt(glm::vec3(v[0], v[1], v[2]), glm::vec3(v[3], v[4], v[5]), glm::vec3(0, 1, 0)));
        cam.fov = 30.0f;
        const std::string png = m_viewport->snapshotPngFrom(cam, w, h);
        std::ofstream(out, std::ios::binary) << png;
        Log::info("avatar: picture " + out + (png.empty() ? " FAILED" : ""));
    } else if (step == "report") {
        Player* p = m_scene->player();
        SceneNode* r = p ? p->root() : nullptr;
        Log::info(std::string("avatar: ") + StarterCharacter::describe(*m_scene) + "; character " +
                  (!r ? "missing" : r->shown() ? "shown" : "hidden") + (m_playing ? " (playing)" : " (building)"));
    }
}
