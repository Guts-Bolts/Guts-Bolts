// HOME > Avatar (and AVATAR > Avatar Settings): what players spawn as, what they may wear and
// how they move. Three tabs over a picture of the result: Body (B6, B15, the player's choice or
// the game's own StarterCharacter, sizes, body parts), Clothing and Movement (AvatarRules.h). Also: the character isn't in the world while you build.
#include "Editor.h"
#include "Thumbnailer.h"
#include "../core/Log.h"
#include "../core/Paths.h"
#include "../online/Protocol.h"
#include "../game/Profile.h"
#include "../scene/Player.h"
#include "../scene/Scene.h"
#include "../scene/SceneNode.h"
#include "../scene/Serializer.h"
#include "../scene/StarterCharacter.h"
#include "panels/ViewportPanel.h"
#include <nlohmann/json.hpp>
#include <cstdio>
#include <filesystem>
#include <glm/gtc/matrix_transform.hpp>
#include <fstream>
#include <sstream>

#include <imgui.h>
#include <misc/cpp/imgui_stdlib.h>
#include <algorithm>
#include <map>
#include <cctype>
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

using Pick = AvatarRules::Pick;

// The player's own / none / the game's, as three buttons in a row.
void pickRow(const char* id, Pick& pick, const char* none, const char* game) {
    ImGui::PushID(id);
    int v = (int)pick;
    ImGui::RadioButton("The player's own", &v, (int)Pick::Players);
    ImGui::SameLine();
    ImGui::RadioButton(none, &v, (int)Pick::Remove);
    ImGui::SameLine();
    ImGui::RadioButton(game, &v, (int)Pick::Game);
    pick = (Pick)v;
    ImGui::PopID();
}

// An item from the Library by its Asset ID (kept as "gb:<id>", "" = none).
bool itemId(const char* label, std::string& src) {
    std::string id = src.rfind("gb:", 0) == 0 ? src.substr(3) : std::string();
    ImGui::SetNextItemWidth(130);
    if (!ImGui::InputTextWithHint(label, "Asset ID", &id)) return false;
    id.erase(std::remove_if(id.begin(), id.end(), [](char c) { return !std::isalnum((unsigned char)c) && c != '-' && c != '_'; }), id.end());
    src = id.empty() || id.size() > 60 ? std::string() : "gb:" + id;
    return true;
}
void itemIds(std::map<std::string, std::string>& ids, std::initializer_list<std::pair<const char*, const char*>> slots) {
    for (const auto& [key, label] : slots) {
        std::string src = ids.contains(key) ? ids[key] : std::string();
        if (!itemId(label, src)) continue;
        if (src.empty()) ids.erase(key); else ids[key] = src;
    }
}

// Smallest and biggest for one of the body's sizes, in percent.
void sizeRow(const char* label, float& lo, float& hi, bool shape) {
    float a = lo * 100.0f, b = hi * 100.0f;
    ImGui::SetNextItemWidth(210);
    const float least = shape ? 0.0f : BodyScale::kSmallest * 100.0f, most = shape ? 100.0f : BodyScale::kBiggest * 100.0f;
    if (ImGui::DragFloatRange2(label, &a, &b, 0.5f, least, most, "%.0f%%", "%.0f%%", ImGuiSliderFlags_AlwaysClamp)) { lo = a / 100.0f; hi = b / 100.0f; }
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
    ImGui::SetNextWindowPos(ImVec2(vp->WorkPos.x + vp->WorkSize.x * 0.5f - 230, vp->WorkPos.y + 90), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSize(ImVec2(480, 760), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("Avatar Settings", &m_showAvatarSettings)) { ImGui::End(); return; }
    WorldSettings& w = m_scene->world();
    SceneNode* custom = StarterCharacter::find(*m_scene);
    SceneNode* editing = beingEdited(*m_scene);
    const bool building = !m_playing;

    AvatarRules& rules = w.avatar;

    ImGui::PushTextWrapPos(0);
    renderAvatarLineup();
    const std::string now = custom ? "Your own StarterCharacter" : std::string(StarterCharacter::describe(*m_scene));
    ImGui::Text("Players spawn as: %s", now.c_str());
    if (!building) ImGui::TextDisabled("(Stop the game to change these.)");
    if (ImGui::BeginTabBar("avatarTabs")) {
        const std::string go = std::move(m_avatarTab);   // (screenshot runs pick a tab)
        m_avatarTab.clear();
        auto tab = [&](const char* name) { return ImGui::BeginTabItem(name, nullptr, go == name ? ImGuiTabItemFlags_SetSelected : 0); };
        if (tab("Body")) { avatarBodyTab(custom, editing, building); ImGui::EndTabItem(); }
        if (tab("Clothing")) {
            ImGui::BeginDisabled(!building);
            avatarClothingTab(custom != nullptr);
            ImGui::EndDisabled();
            ImGui::EndTabItem();
        }
        if (tab("Movement")) {
            ImGui::BeginDisabled(!building);
            avatarMovementTab();
            ImGui::EndDisabled();
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
    }
    ImGui::BeginDisabled(!building || rules == AvatarRules{});
    ImGui::Spacing();
    if (ImGui::Button("Put everything back to normal")) rules = AvatarRules{};
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Players' own looks, sizes and animations, and the built-in walking.\nB6 or B15 and your StarterCharacter stay as they are.");
    ImGui::EndDisabled();
    ImGui::PopTextWrapPos();
    ImGui::End();
}

// A picture of who could turn up: you, the smallest and biggest the game allows, and the other
// body if players can choose. Dressed by the game's rules.
void Editor::renderAvatarLineup() {
    const WorldSettings& w = m_scene->world();
    const AvatarRules rules = w.avatar;
    const AvatarType type = w.avatarType;
    const nlohmann::json own = Profile::get().look();
    const SceneNode* custom = StarterCharacter::find(*m_scene);
    const std::string body = custom ? Serializer::nodeToString(*custom) : std::string();
    nlohmann::json look = rules.filter(own);
    // (Made again when anything here changes, or when clothes finish downloading.)
    const std::string key = rules.toJson().dump() + look.dump() + std::to_string((int)type) + std::to_string(Player::lookMissing(look)) +
                            std::to_string(std::hash<std::string>{}(body));
    const unsigned tex = m_thumbnailer->live("avatar lineup", key, [=](Scene& s) {
        s.world().avatarType = type;
        s.world().avatar = rules;
        if (!body.empty()) {
            if (auto copy = Serializer::nodeFromString(body, true)) { copy->transform.position = glm::vec3(0.0f); copy->editorHidden = false; s.insert(std::move(copy)); }
            return;
        }
        auto stand = [&](float x, const BodyScale& size, bool b15) {
            nlohmann::json l = look;
            l["scale"] = size.toJson();
            SceneNode* rig = StarterCharacter::build(s, "Character", glm::vec3(x, 0.0f, 0.0f), b15);
            Player::dressRig(s, rig, l);
        };
        const BodyScale mine = BodyScale::fromJson(look["scale"]);
        const float gap = 1.2f + rules.biggest.body().x + rules.smallest.body().x;
        const bool likesB15 = Profile::get().bodyType == "B15";
        stand(0.0f, mine, likesB15);
        if (rules.smallest != rules.biggest) {
            stand(-gap, rules.smallest, likesB15);
            stand(gap, rules.biggest, likesB15);
        }
        if (rules.playersChoice) stand(2.0f * gap, mine, !likesB15);
    }, 640, 72.0f, 10.0f);   // (nearly from the front)
    // A row of people is wide: only the middle of the square picture. One person needs all of it.
    const bool several = custom == nullptr && (rules.smallest != rules.biggest || rules.playersChoice);
    const float room = std::min(ImGui::GetContentRegionAvail().x, 420.0f), tall = 210.0f;
    const bool row = several && rules.biggest.body().y <= 2.0f * rules.biggest.body().x;   // (tall thin giants don't fit in the middle)
    const float wide = row ? room : tall;
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + (room - wide) * 0.5f);
    const float cut = row ? 0.5f * (1.0f - tall / room) : 0.0f;
    if (tex) ImGui::Image((ImTextureID)(intptr_t)tex, ImVec2(wide, tall), ImVec2(0.0f, 1.0f - cut), ImVec2(1.0f, cut));
    else ImGui::Dummy(ImVec2(wide, tall));
    const char* says = custom ? "Your StarterCharacter: everyone looks like this."
                     : rules.smallest == rules.biggest ? (rules.playersChoice ? "You, and the other body players can pick." : "You, in this game.")
                     : rules.playersChoice ? "The smallest allowed, you, the biggest allowed, and the other body players can pick."
                                           : "The smallest allowed, you, and the biggest allowed.";
    ImGui::TextDisabled("%s", says);
}

void Editor::avatarBodyTab(SceneNode* custom, SceneNode* editing, bool building) {
    WorldSettings& w = m_scene->world();
    AvatarRules& rules = w.avatar;
    ImGui::SeparatorText("Avatar type");
    ImGui::BeginDisabled(!building || custom != nullptr);
    int type = rules.playersChoice ? 2 : (int)w.avatarType;
    if (ImGui::RadioButton("B6 (classic)", &type, 0)) { w.avatarType = AvatarType::B6; rules.playersChoice = false; }
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Six parts: Head, Torso, two arms and two legs. Every game used this before,\n"
                          "and players' clothing, body bundles and Avatar page look fit it best.");
    if (ImGui::RadioButton("B15", &type, 1)) { w.avatarType = AvatarType::B15; rules.playersChoice = false; }
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Fifteen parts: upper and lower arms and legs, hands, feet and two torso halves,\n"
                          "with the usual joint names (Waist, LeftShoulder, RightKnee...).\n"
                          "Players keep their colours, face and hats. With Smooth bending on, their\n"
                          "shirts, pants and T-shirts show on it too.");
    if (ImGui::RadioButton("Player's choice", &type, 2)) rules.playersChoice = true;
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Everyone spawns as the body they picked on the website's Avatar page (B6 if they never did).\n"
                          "Scripts have to work with both: check humanoid.RigType.");
    if (w.avatarType == AvatarType::B15 || rules.playersChoice) {   // (B15 bodies, also when players pick them)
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
        ImGui::TextDisabled("Or something that isn't a person. These are ready to play, with a script inside to change:");
        static const struct { const char *kind, *label, *tip; } templates[] = {
            {"dog", "A dog", "Four legs, a waggy tail, and the usual walking and jumping."},
            {"ball", "A ball", "Rolls, bounces and jumps. Its own script moves it (your own controller)."},
            {"car", "A car", "Drives and steers where you push. Its own script moves it (your own controller)."}};
        for (const auto& t : templates) {
            if (&t != templates) ImGui::SameLine();
            if (ImGui::Button(t.label)) {
                StarterCharacter::makeTemplate(*m_scene, t.kind);
                Log::system(std::string(t.label) + " is in StarterPlayer: press Play to try it. Its script is inside StarterCharacter.");
            }
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", t.tip);
        }
    }
    ImGui::EndDisabled();

    ImGui::BeginDisabled(!building || custom != nullptr);
    ImGui::SeparatorText("Sizes");
    ImGui::TextDisabled("The smallest and biggest anyone can be here (100%% is normal). Players pick their own size on the "
                        "website; make both numbers the same and everyone is that size.");
    BodyScale &lo = rules.smallest, &hi = rules.biggest;
    sizeRow("Height", lo.height, hi.height, false);
    sizeRow("Width", lo.width, hi.width, false);
    sizeRow("Depth", lo.depth, hi.depth, false);
    sizeRow("Head", lo.head, hi.head, false);
    sizeRow("Body type", lo.bodyType, hi.bodyType, true);
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("0%% is the blocky classic shape, 100%% is taller and slimmer.");
    sizeRow("Proportions", lo.proportion, hi.proportion, true);
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("How much slimmer the body type makes you.");
    if (ImGui::Button("Everyone normal")) lo = hi = BodyScale{};
    ImGui::SameLine();
    if (ImGui::Button("Players' own sizes")) { lo = BodyScale::playerMin(); hi = BodyScale::playerMax(); }

    ImGui::SeparatorText("Body parts");
    pickRow("parts", rules.bodyParts, "Classic shapes", "The game's");
    if (rules.bodyParts == Pick::Game)
        itemIds(rules.gameBodyParts, {{"Head", "Head"}, {"Torso", "Torso"}, {"Left Arm", "Left arm"}, {"Right Arm", "Right arm"},
                                      {"Left Leg", "Left leg"}, {"Right Leg", "Right leg"}});
    ImGui::EndDisabled();

    ImGui::SeparatorText("Scripts");
    ImGui::TextDisabled("Scripts in the classic character (StarterPlayer in the Explorer) come along to the new "
                        "body. humanoid.RigType says B6 or B15.");
}

void Editor::avatarClothingTab(bool custom) {
    AvatarRules& rules = m_scene->world().avatar;
    if (custom) ImGui::TextDisabled("Your StarterCharacter is worn just as it is, so these don't change it.");
    bool plain = !rules.loadAppearance;
    if (ImGui::Checkbox("Everyone is a plain character", &plain)) rules.loadAppearance = !plain;
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Players' own avatars aren't loaded at all: no colours, face, clothes or hats of their own.\nWhat you set below still goes on.");
    ImGui::SeparatorText("Clothes");
    pickRow("clothes", rules.clothing, "No clothes", "The game's (a uniform)");
    if (rules.clothing == Pick::Game) {
        itemId("Shirt", rules.shirt);
        itemId("Pants", rules.pants);
        itemId("T-shirt", rules.tshirt);
        ImGui::TextDisabled("The Asset IDs are on the items' pages in the Library.");
    }
    ImGui::SeparatorText("Accessories");
    pickRow("accessories", rules.accessories, "No accessories", "The game's");
    if (rules.accessories == Pick::Game)
        itemIds(rules.gameAccessories, {{"hat", "Hat"}, {"hair", "Hair"}, {"faceacc", "Face"}, {"neck", "Neck"}, {"shoulder", "Shoulder"}, {"waist", "Waist"}});
    if (rules.accessories == Pick::Players) {
        bool limit = rules.biggestAccessory > 0.0f;
        if (ImGui::Checkbox("Leave out big ones", &limit)) rules.biggestAccessory = limit ? 3.0f : 0.0f;
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Huge hats and wings can block the view or give someone away.");
        if (limit) {
            ImGui::SameLine();
            ImGui::SetNextItemWidth(140);
            ImGui::DragFloat("biggest", &rules.biggestAccessory, 0.05f, 0.1f, 50.0f, "%.1f units", ImGuiSliderFlags_AlwaysClamp);
        }
    }
}

void Editor::avatarMovementTab() {
    AvatarRules& rules = m_scene->world().avatar;
    ImGui::SeparatorText("Who moves the character");
    int own = rules.ownController ? 1 : 0;
    if (ImGui::RadioButton("The built-in walking", &own, 0)) rules.ownController = false;
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Walking, jumping, climbing, swimming and the animations, ready to use.");
    if (ImGui::RadioButton("My own controller", &own, 1)) rules.ownController = true;
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("The character does nothing by itself: no walking, no gravity, no animations.\n"
                          "A LocalScript moves it. humanoid.MoveDirection and humanoid.Jump say what the player is\n"
                          "pressing; set HumanoidRootPart.AssemblyLinearVelocity to move (it still bumps into things).\n"
                          "The ball and the car on the Body tab show how.");
    if (rules.ownController)
        ImGui::TextDisabled("This is humanoid.EvaluateStateMachine = false. Start from the ball or the car on the Body tab.");
    ImGui::BeginDisabled(rules.ownController);
    ImGui::Checkbox("Auto jump", &rules.autoJump);
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Hop over low things by walking into them. Handy on phones.");
    ImGui::EndDisabled();

    ImGui::SeparatorText("Collision box");
    int shape = (int)rules.collision;
    if (ImGui::RadioButton("The same for everyone", &shape, 0)) rules.collision = AvatarRules::Shape::Standard;
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("The classic body's box (bigger or smaller with the body's size), whatever they wear. Fair, and best for obbies.");
    if (ImGui::RadioButton("Fit it round the body", &shape, 1)) rules.collision = AvatarRules::Shape::FitBody;
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Measured from the character's parts when it spawns. Best for characters that aren't people.");

    ImGui::BeginDisabled(rules.ownController);
    ImGui::SeparatorText("Animations");
    int moves = (int)rules.animations;
    ImGui::RadioButton("The player's own", &moves, 0);
    ImGui::SameLine();
    ImGui::RadioButton("Classic", &moves, 1);
    ImGui::SameLine();
    ImGui::RadioButton("The game's", &moves, 2);
    rules.animations = (AvatarRules::Moves)moves;
    if (rules.animations == AvatarRules::Moves::Game) {
        std::vector<SceneNode*> clips;
        m_scene->forEach([&](SceneNode* n) {
            if (n->isAnimation() && !(n->parent && n->parent->parent && n->parent->parent->name == "Animate")) clips.push_back(n);
        });
        if (clips.empty()) ImGui::TextDisabled("There are no Animations in this game yet. Make one in the Animation Editor, then pick it here.");
        static const std::pair<const char*, const char*> states[] = {{"idle", "Standing"}, {"walk", "Walking"}, {"run", "Running"},
            {"jump", "Jumping"}, {"fall", "Falling"}, {"climb", "Climbing"}, {"swim", "Swimming"}, {"sit", "Sitting"}};
        for (const auto& [state, label] : states) {
            auto it = rules.gameAnimations.find(state);
            const SceneNode* cur = it != rules.gameAnimations.end() ? m_scene->findById(it->second) : nullptr;
            ImGui::SetNextItemWidth(210);
            if (!ImGui::BeginCombo(label, cur ? cur->name.c_str() : "Classic")) continue;
            if (ImGui::Selectable("Classic", !cur)) rules.gameAnimations.erase(state);
            for (SceneNode* n : clips) {
                ImGui::PushID((int)n->id);
                if (ImGui::Selectable(n->name.c_str(), cur == n)) rules.gameAnimations[state] = n->id;
                ImGui::PopID();
            }
            ImGui::EndCombo();
        }
    }
    ImGui::EndDisabled();
}

// --test-mesh "avatar:open|b15|b6|choice|smoothoff|sizes|make|make15|dog|ball|car|tab-Movement|done|report|bundles6:...|wear6:...|wear15:...|shot:..."
// (screenshot runs).
void Editor::testAvatar(const std::string& step) {
    if (step == "open") m_showAvatarSettings = true;
    else if (step == "b15" || step == "r15") m_scene->world().avatarType = AvatarType::B15;   // (old step names still work)
    else if (step == "b6" || step == "r6") m_scene->world().avatarType = AvatarType::B6;
    else if (step == "choice") m_scene->world().avatar.playersChoice = true;
    else if (step == "smoothoff") m_scene->world().smoothB15 = false;   // (B15 bodies after this are drawn as their blocks)
    else if (step == "sizes") { m_scene->world().avatar.smallest = {0.6f, 0.6f, 0.6f, 0.8f, 0.0f, 0.0f}; m_scene->world().avatar.biggest = {1.6f, 1.4f, 1.4f, 1.1f, 1.0f, 0.0f}; }
    else if (step.rfind("tab-", 0) == 0) m_avatarTab = step.substr(4);
    else if (step == "dog" || step == "ball" || step == "car") StarterCharacter::makeTemplate(*m_scene, step);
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
        // ("plain" for the file: one character with no bundle, just the clothes)
        nlohmann::json file;
        if (bits[0] == "plain") file = {{"items", {{{"name", "Plain"}, {"bundle", {{"body", nlohmann::json::object()}}}}}}};
        else {
            std::ifstream in(bits[0]);
            std::stringstream ss; ss << in.rdbuf();
            file = nlohmann::json::parse(ss.str(), nullptr, false);
        }
        if (!file.is_object() || !file.contains("items")) { Log::warn("avatar: can't read " + bits[0]); return; }
        int n = 0;
        int count = 0;
        for (const auto& it : file["items"]) count += it.contains("bundle") && it["bundle"].contains("body");
        for (const auto& it : file["items"]) {
            if (!it.contains("bundle") || !it["bundle"].contains("body")) continue;
            const auto path = std::filesystem::temp_directory_path() / ("gb-bundle-look-" + std::to_string(n) + ".json");
            std::ofstream(path) << nlohmann::json{{"format", "gbbundle"}, {"body", it["bundle"]["body"]}}.dump();
            glm::vec3 feet((float)n * 2.2f - (float)(count - 1) * 1.1f, 0.0f, 0.0f);
            if (bits[0] == "plain") {   // (on top of the spawn pad, not sunk into it)
                feet = editSpot(*m_scene, feet);
                Log::info("avatar: plain character at y " + std::to_string(feet.y));
            }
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
    } else if (step.rfind("wear6:", 0) == 0 || step.rfind("wear15:", 0) == 0) {
        // wear6:<.gbitems file>:<outfits> (or wear15:...): a row of B6 (or B15) characters,
        // each wearing one outfit of the file's items: "id+id+id", outfits split by "/". Gear
        // is held in the right hand with the arm out. (For checking catalog items fit, by eye.)
        const bool b15 = step.rfind("wear15:", 0) == 0;
        const size_t a = step.find(':'), b = step.find(':', a + 1);
        if (b == std::string::npos) return;
        std::ifstream in(step.substr(a + 1, b - a - 1));
        std::stringstream ss; ss << in.rdbuf();
        const nlohmann::json file = nlohmann::json::parse(ss.str(), nullptr, false);
        if (!file.is_object() || !file.contains("items")) { Log::warn("avatar: can't read the items file"); return; }
        // The textures and accessories go where downloads go, so their "gb:<id>" finds them.
        std::filesystem::create_directories(Paths::downloadsFolder());
        for (const auto& d : file.value("decals", nlohmann::json::array())) {
            std::string bytes;
            if (!Online::base64Decode(d.value("data", std::string()), bytes)) continue;
            const bool jpg = !bytes.empty() && (unsigned char)bytes[0] == 0xff;
            std::ofstream(Paths::downloadsFolder() / (d.value("id", std::string()) + (jpg ? ".jpg" : ".png")), std::ios::binary) << bytes;
        }
        std::map<std::string, nlohmann::json> items;
        for (const auto& it : file["items"]) items[it.value("id", std::string())] = it;
        std::vector<std::vector<std::string>> outfits(1);
        for (char c : step.substr(b + 1)) {
            if (c == '/') outfits.emplace_back();
            else if (c == '+') outfits.back().emplace_back();
            else { if (outfits.back().empty()) outfits.back().emplace_back(); outfits.back().back() += c; }
        }
        const int count = (int)outfits.size();
        for (int n = 0; n < count; ++n) {
            // (in a row on the ground in front of the spawn pad)
            const glm::vec3 feet((float)n * 2.2f - (float)(count - 1) * 1.1f, 0.0f, 6.0f);
            SceneNode* r = b15 ? StarterCharacter::buildB15(*m_scene, "Wearing", feet) : Player::buildRig(*m_scene, "Wearing", feet);
            const glm::vec3 skin(0.96f, 0.8f, 0.65f);
            Player::applyColors(r, {skin, {0.85f, 0.1f, 0.12f}, skin, skin, {0.2f, 0.22f, 0.3f}, {0.2f, 0.22f, 0.3f}});
            Player::Accessories acc;
            std::vector<SceneNode*> gear;
            for (const std::string& id : outfits[n]) {
                auto found = items.find(id);
                if (found == items.end()) { Log::warn("avatar: no item " + id); continue; }
                const nlohmann::json& it = found->second;
                if (it.value("kind", std::string()) == "gear" && it.contains("gear")) {
                    if (auto tool = Serializer::nodeFromString(it["gear"]["nodes"][0].dump(), true)) gear.push_back(r->addChild(std::move(tool)));
                } else if (it.contains("accessory")) {
                    std::ofstream(Paths::downloadsFolder() / (id + ".json"), std::ios::binary) << it["accessory"].dump();
                    acc[it.value("kind", std::string())] = "gb:" + id;
                }
            }
            Player::applyAccessories(*m_scene, r, acc);
            if (!gear.empty()) {
                // The right arm held out in front (how Roblox holds a tool), then the tool in the hand.
                const glm::mat4 R = glm::rotate(glm::mat4(1.0f), glm::radians(-90.0f), glm::vec3(1, 0, 0));
                const char* const b6[] = {"Right Arm"};
                const char* const b15arm[] = {"RightUpperArm", "RightLowerArm", "RightHand"};
                SceneNode* top = r->findChild(b15 ? "RightUpperArm" : "Right Arm");
                if (top) {
                    const glm::vec3 pivot = glm::vec3(top->transform.matrix() * glm::vec4(0, 0.5f, 0, 1));
                    for (int k = 0; k < (b15 ? 3 : 1); ++k)
                        if (SceneNode* q = r->findChild(b15 ? b15arm[k] : b6[k])) {
                            q->transform.position = pivot + glm::vec3(R * glm::vec4(q->transform.position - pivot, 0.0f));
                            q->transform.rotation.x -= 90.0f;
                        }
                }
                Player::placeInHand(r, gear[0]);
                for (size_t k = 1; k < gear.size(); ++k) gear[k]->visible = false;
            }
        }
        Log::info("avatar: " + std::to_string(count) + " outfits on " + (b15 ? "B15" : "B6"));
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
