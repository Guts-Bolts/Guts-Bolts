// Body bundles stand on the floor ("Solid Footing").
//  * A body made in Studio's Bundles window keeps each part's spot from the mannequin, so a
//    leg shorter than the normal one used to leave the character floating, and a longer one
//    sank its feet into the ground. Now the whole body moves up or down until the lowest
//    point of the legs is exactly on the floor (Player::bundleFootLift), on B6 and on B15.
//  * Changing body again (or taking the bundle off) puts the old move back first, so it
//    never adds up.
//  * Every built-in body bundle (assets/bundles/body-bundles.gbitems) already stands on the
//    floor, so it isn't moved at all.
//
//   BundleFeetTests <repository folder>
#include "renderer/Mesh.h"
#include "scene/BundleB15.h"
#include "scene/EditMesh.h"
#include "scene/Player.h"
#include "scene/Scene.h"
#include "scene/SceneNode.h"
#include "scene/StarterCharacter.h"

#include <nlohmann/json.hpp>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>

namespace {
int failures = 0;
void check(bool ok, const std::string& what) {
    std::cout << (ok ? "ok    " : "FAIL  ") << what << "\n";
    if (!ok) ++failures;
}
std::string num(float v) { char b[32]; std::snprintf(b, sizeof(b), "%.3f", v); return b; }

std::string writeBundle(const nlohmann::json& body, const std::string& name) {
    const auto path = std::filesystem::temp_directory_path() / name;
    std::ofstream(path) << nlohmann::json{{"format", "gbbundle"}, {"items", nlohmann::json::array()}, {"body", body}}.dump();
    return path.string();
}

// A box-shaped body part, the way Studio's Bundles window saves one: corners from -0.5 to 0.5,
// sized and placed by "size" and "pos".
nlohmann::json boxPart(glm::vec3 pos, glm::vec3 size) {
    nlohmann::json v = nlohmann::json::array();
    for (int i = 0; i < 8; ++i) { v.push_back(i & 1 ? 0.5 : -0.5); v.push_back(i & 2 ? 0.5 : -0.5); v.push_back(i & 4 ? 0.5 : -0.5); }
    const nlohmann::json f = {{0, 1, 3, 2}, {4, 6, 7, 5}, {0, 4, 5, 1}, {2, 3, 7, 6}, {0, 2, 6, 4}, {1, 5, 7, 3}};
    return {{"v", v}, {"f", f}, {"size", {size.x, size.y, size.z}}, {"pos", {pos.x, pos.y, pos.z}}};
}

// A body like one made in the Bundles window: chunky legs `legHeight` tall, still centred on the
// normal leg's middle (0.5 up), so their bottom is at 0.5 - legHeight / 2.
nlohmann::json studioBody(float legHeight, bool torso = true) {
    nlohmann::json b = nlohmann::json::object();
    b["Left Leg"] = boxPart({-0.25f, 0.5f, 0.0f}, {0.55f, legHeight, 0.55f});
    b["Right Leg"] = boxPart({0.25f, 0.5f, 0.0f}, {0.55f, legHeight, 0.55f});
    if (torso) b["Torso"] = boxPart({0.0f, 1.5f, 0.0f}, {1.3f, 1.1f, 0.7f});
    return b;
}

// The lowest point of a part's mesh, in the character's space (studs from the feet).
float bottomOf(const SceneNode* p) {
    if (!p) return 1e30f;
    float lo = 1e30f;
    if (p->editMesh)
        for (const glm::vec3& v : p->editMesh->verts) lo = std::min(lo, p->transform.position.y + v.y * p->transform.scale.y);
    else lo = p->transform.position.y - p->transform.scale.y * 0.5f;
    return lo;
}
float feetOf(SceneNode* r, std::initializer_list<const char*> legs) {
    float lo = 1e30f;
    for (const char* n : legs) lo = std::min(lo, bottomOf(r->findChild(n)));
    return lo;
}
const auto kB6Legs = {"Left Leg", "Right Leg"};
const auto kB15Feet = {"LeftFoot", "RightFoot"};
} // namespace

int main(int argc, char** argv) {
    Mesh::headless = true;   // (no window: no GPU copies)
    const std::filesystem::path repo = argc > 1 ? argv[1] : ".";

    // How far: short legs (0.6 tall, bottom 0.2 up) move the body 0.2 down; long legs (1.6 tall,
    // bottom 0.3 under the floor) move it 0.3 up; normal legs and no legs don't move it.
    check(std::abs(Player::bundleFootLift(studioBody(0.6f)) + 0.2f) < 1e-4f, "short legs: the body moves 0.2 down (" +
          num(Player::bundleFootLift(studioBody(0.6f))) + ")");
    check(std::abs(Player::bundleFootLift(studioBody(1.6f)) - 0.3f) < 1e-4f, "long legs: the body moves 0.3 up (" +
          num(Player::bundleFootLift(studioBody(1.6f))) + ")");
    check(Player::bundleFootLift(studioBody(1.0f)) == 0.0f, "normal-length legs: not moved");
    nlohmann::json torsoOnly = nlohmann::json::object();
    torsoOnly["Torso"] = boxPart({0.0f, 1.5f, 0.0f}, {1.3f, 1.1f, 0.7f});
    check(Player::bundleFootLift(torsoOnly) == 0.0f, "a bundle that doesn't change the legs: not moved");
    nlohmann::json oneLeg = nlohmann::json::object();
    oneLeg["Left Leg"] = boxPart({-0.25f, 0.5f, 0.0f}, {0.55f, 1.4f, 0.55f});
    check(std::abs(Player::bundleFootLift(oneLeg) - 0.2f) < 1e-4f, "one long leg (the other normal): lifted so neither goes under the floor");

    // On a B6 character.
    for (float legs : {0.6f, 1.6f}) {
        const std::string what = legs < 1.0f ? "short legs" : "long legs";
        Scene s;
        SceneNode* r = Player::buildRig(s, "Tester", glm::vec3(0.0f));
        const float torsoWas = r->findChild("Torso")->transform.position.y, headWas = r->findChild("Head")->transform.position.y;
        const std::string file = writeBundle(studioBody(legs), "gb-bundle-feet-b6.json");
        Player::applyBody(s, r, file);
        const float lift = Player::bundleFootLift(studioBody(legs));
        check(std::abs(feetOf(r, kB6Legs)) < 1e-3f, "B6, " + what + ": the feet are on the floor (" + num(feetOf(r, kB6Legs)) + ")");
        check(std::abs(r->findChild("Head")->transform.position.y - (headWas + lift)) < 1e-3f,
              "B6, " + what + ": the head moves with the body (it isn't left behind)");
        check(std::abs(r->findChild("Torso")->transform.position.y - (1.5f + lift)) < 1e-3f, "B6, " + what + ": so does the torso");
        // Again (a respawn, a new outfit with the same bundle): the same spot, not twice the move.
        Player::applyBody(s, r, file);
        check(std::abs(feetOf(r, kB6Legs)) < 1e-3f, "B6, " + what + ": wearing it again doesn't move it twice");
        // Off: everything back where it was.
        Player::applyBody(s, r, "");
        check(std::abs(feetOf(r, kB6Legs)) < 1e-3f && std::abs(r->findChild("Torso")->transform.position.y - torsoWas) < 1e-3f &&
                  std::abs(r->findChild("Head")->transform.position.y - headWas) < 1e-3f,
              "B6, " + what + ": taking it off puts the normal body back on the floor");
    }

    // The same while animating: the rest spots move too, so the walk cycle doesn't pull it back.
    {
        Scene s;
        SceneNode* r = Player::buildRig(s, "Rest", glm::vec3(0.0f));
        std::unordered_map<uint64_t, Transform> rest;
        for (auto& c : r->children) rest[c->id] = c->transform;
        Player::applyBody(s, r, writeBundle(studioBody(0.6f), "gb-bundle-feet-rest.json"), {}, &rest);
        SceneNode* head = r->findChild("Head");
        check(std::abs(rest[head->id].position.y - head->transform.position.y) < 1e-3f, "the head's rest spot moves with it");
    }

    // On a B15 character: the bundle's legs are cut into feet, lower and upper legs; the feet land on the floor.
    for (float legs : {0.6f, 1.6f}) {
        const std::string what = legs < 1.0f ? "short legs" : "long legs";
        Scene s;
        SceneNode* r = StarterCharacter::buildB15(s, "Tester", glm::vec3(0.0f));
        const float upperWas = r->findChild("UpperTorso")->transform.position.y;
        // (Just the legs: the plain torso, arms and head have to come along too.)
        const std::string file = writeBundle(studioBody(legs, false), "gb-bundle-feet-b15.json");
        Player::applyBody(s, r, file);
        check(std::abs(feetOf(r, kB15Feet)) < 0.035f, "B15, " + what + ": the feet are on the floor (" + num(feetOf(r, kB15Feet)) + ")");
        const float lift = Player::bundleFootLift(studioBody(legs, false));
        check(std::abs(r->findChild("UpperTorso")->transform.position.y - (upperWas + lift)) < 1e-3f, "B15, " + what + ": the rest of the body moves with them");
        Player::applyBody(s, r, file);
        Player::applyBody(s, r, "");
        check(std::abs(r->findChild("UpperTorso")->transform.position.y - upperWas) < 1e-3f, "B15, " + what + ": off again, back where it was");
    }

    // The built-in body bundles already stand on the floor: they aren't moved.
    std::ifstream in(repo / "assets/bundles/body-bundles.gbitems");
    std::stringstream ss; ss << in.rdbuf();
    const nlohmann::json file = nlohmann::json::parse(ss.str(), nullptr, false);
    check(file.is_object() && file.contains("items") && !file["items"].empty(), "the body bundles file loads");
    int still = 0, onFloor = 0, total = 0;
    if (file.is_object() && file.contains("items"))
        for (const auto& it : file["items"]) {
            if (!it.contains("bundle") || !it["bundle"].contains("body")) continue;
            ++total;
            if (Player::bundleFootLift(it["bundle"]["body"]) == 0.0f) ++still;
            Scene s;
            SceneNode* r = Player::buildRig(s, "Tester", glm::vec3(0.0f));
            Player::applyBody(s, r, writeBundle(it["bundle"]["body"], "gb-bundle-feet-each.json"));
            const float feet = feetOf(r, kB6Legs);
            if (std::abs(feet) < 0.02f) ++onFloor;
            else std::cout << "      " << it.value("name", std::string()) << ": feet at " << num(feet) << "\n";
        }
    check(total > 0 && still == total, "every built-in body bundle stays where it was (" + std::to_string(still) + " of " + std::to_string(total) + ")");
    check(total > 0 && onFloor == total, "and stands on the floor (" + std::to_string(onFloor) + " of " + std::to_string(total) + ")");

    std::cout << (failures ? "FAILED: " + std::to_string(failures) : std::string("all passed")) << "\n";
    return failures ? 1 : 0;
}
