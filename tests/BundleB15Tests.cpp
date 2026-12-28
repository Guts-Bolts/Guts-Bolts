// Body bundles on B15 characters (the "Cut to Fit" update).
//  * A body bundle (made for the six-part B6 body) worn on a B15 character: each B6 part is
//    cut at the B15 joints, and each slice goes on its B15 piece (an arm becomes an upper
//    arm, lower arm and hand), so the bundle's shape bends where the character bends.
//  * The slices keep the bundle's clothing layout: shirts and pants go on them. The plain
//    B15 blocks (no bundle) don't get a squashed shirt.
//  * Taking the bundle off puts the plain blocks back. B6 characters wear bundles as before.
//  * Every built-in body bundle (assets/bundles/body-bundles.gbitems) fits B15 this way.
//  * On a smooth B15 body (SmoothBody.h), only the limbs wearing bundle slices step out of
//    the smooth skin; the rest of the body stays smooth, and the skin comes back when the
//    bundle comes off.
//
//   BundleB15Tests <repository folder>
#include "renderer/Mesh.h"
#include "renderer/MeshLibrary.h"
#include "scene/BundleB15.h"
#include "scene/EditMesh.h"
#include "scene/Player.h"
#include "scene/Scene.h"
#include "scene/SceneNode.h"
#include "scene/SmoothBody.h"
#include "scene/StarterCharacter.h"

#include <nlohmann/json.hpp>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

namespace {
int failures = 0;
void check(bool ok, const std::string& what) {
    std::cout << (ok ? "ok    " : "FAIL  ") << what << "\n";
    if (!ok) ++failures;
}
std::string num(float v) { char b[32]; std::snprintf(b, sizeof(b), "%.3f", v); return b; }

const char* kPieces[] = {"UpperTorso", "LowerTorso", "LeftUpperArm", "LeftLowerArm", "LeftHand", "RightUpperArm", "RightLowerArm",
                         "RightHand", "LeftUpperLeg", "LeftLowerLeg", "LeftFoot", "RightUpperLeg", "RightLowerLeg", "RightFoot"};

// A slice's corners in the character's space: their lowest and highest.
void heights(const SceneNode& p, float& lo, float& hi) {
    lo = 1e30f; hi = -1e30f;
    for (const glm::vec3& v : p.editMesh->verts) {
        const float y = p.transform.position.y + v.y * p.transform.scale.y;
        lo = std::min(lo, y); hi = std::max(hi, y);
    }
}

float area(const EditMesh& m, const glm::vec3& size, const glm::vec3& pos) {
    float a = 0.0f;
    for (const auto& f : m.faces)
        for (size_t i = 1; i + 1 < f.size(); ++i) {
            const glm::vec3 p0 = pos + m.verts[f[0]] * size, p1 = pos + m.verts[f[i]] * size, p2 = pos + m.verts[f[i + 1]] * size;
            a += 0.5f * glm::length(glm::cross(p1 - p0, p2 - p0));
        }
    return a;
}

std::string writeBundle(const nlohmann::json& body, const std::string& name) {
    const auto path = std::filesystem::temp_directory_path() / name;
    std::ofstream(path) << nlohmann::json{{"format", "gbbundle"}, {"items", nlohmann::json::array()}, {"body", body}}.dump();
    return path.string();
}
} // namespace

int main(int argc, char** argv) {
    Mesh::headless = true;   // (no window: no GPU copies)
    const std::filesystem::path repo = argc > 1 ? argv[1] : ".";

    // The cut itself: a 1-stud block from 0 to 1 up, cut at 0.5, keeps all its surface.
    {
        auto cube = MeshEdit::fromPrimitive(PrimitiveType::Cube);
        const glm::vec3 pos(0.0f, 0.5f, 0.0f), size(1.0f);
        auto top = BundleB15::slice(*cube, pos, size, 0.5f, 1e30f, {0, 0.75f, 0}, {1, 0.5f, 1});
        auto bottom = BundleB15::slice(*cube, pos, size, -1e30f, 0.5f, {0, 0.25f, 0}, {1, 0.5f, 1});
        check(top && bottom, "a block cut in two gives two pieces");
        if (top && bottom) {
            const float whole = area(*cube, size, pos);
            const float halves = area(*top, {1, 0.5f, 1}, {0, 0.75f, 0}) + area(*bottom, {1, 0.5f, 1}, {0, 0.25f, 0});
            // (plus the cut, closed on each half: 1 x 1 twice)
            check(std::abs(whole + 2.0f - halves) < 1e-3f, "the halves have all its surface, and each cut is closed: " + num(halves) + " of " + num(whole) + " + 2");
            bool inBox = true;
            for (const glm::vec3& v : top->verts) inBox = inBox && std::abs(v.y) <= 0.5001f;
            check(inBox, "each half is measured into its own part's box");
        }
    }

    // A built-in bundle, worn on B15.
    std::ifstream in(repo / "assets/bundles/body-bundles.gbitems");
    std::stringstream ss; ss << in.rdbuf();
    const nlohmann::json file = nlohmann::json::parse(ss.str(), nullptr, false);
    check(file.is_object() && file.contains("items") && file["items"].size() == 8, "the body bundles file has 8 bundles");
    if (!file.is_object() || !file.contains("items")) return 1;

    Scene s;
    SceneNode* b15 = StarterCharacter::buildB15(s, "Tester", glm::vec3(0.0f));
    check(BundleB15::isB15(b15), "a B15 character is B15");
    const nlohmann::json& dog = file["items"][0];
    const std::string dogFile = writeBundle(dog["bundle"]["body"], "gb-bundle-b15-test.json");
    Player::applyBody(s, b15, dogFile);
    int sliced = 0;
    for (const char* n : kPieces) if (SceneNode* p = b15->findChild(n); p && BundleB15::hasSlice(*p)) ++sliced;
    check(sliced == 14, dog.value("name", std::string()) + " on B15: all 14 pieces got a slice (" + std::to_string(sliced) + ")");

    // Each slice stays between its joints (with a little overlap so bends don't open gaps).
    struct Band { const char* piece; float lo, hi; };
    const Band bands[] = {{"LeftHand", -1, 1.15f}, {"LeftLowerArm", 1.15f, 1.55f}, {"LeftUpperArm", 1.55f, 9}, {"LowerTorso", -1, 1.2f},
                          {"UpperTorso", 1.2f, 9}, {"RightLowerLeg", 0.15f, 0.55f}, {"RightFoot", -1, 0.15f}};
    for (const Band& b : bands) {
        SceneNode* p = b15->findChild(b.piece);
        if (!p || !p->editMesh) { check(false, std::string(b.piece) + " has a slice"); continue; }
        float lo, hi; heights(*p, lo, hi);
        check(lo >= b.lo - 0.031f && hi <= b.hi + 0.031f, std::string(b.piece) + " stays between its joints: " + num(lo) + " to " + num(hi));
    }
    SceneNode* peg = b15->findChild("LeftLowerLeg");
    SceneNode* hand = b15->findChild("RightHand");
    check(peg && peg->editMesh && peg->editMesh->uvs.size() == peg->editMesh->faces.size(), "slices keep the clothing layout");
    check(hand && hand->transform.scale == glm::vec3(0.46f, 0.15f, 0.46f), "pieces keep their size and spot (the joints still fit)");

    // Shirts and pants go on the slices.
    Player::applyClothing(b15, "shirt.png", "pants.png", "");
    check(b15->findChild("LeftLowerArm")->texture == "shirt.png", "the shirt goes on a sliced arm");
    check(b15->findChild("RightFoot")->texture == "pants.png", "the pants go on a sliced leg");
    check(b15->findChild("LowerTorso")->texture == "shirt.png", "the shirt goes on the sliced torso");

    // Off again: the plain blocks, wearing the clothes laid out for blocks (not a squashed
    // picture on every side, see B15BlockClothingTests).
    Player::applyBody(s, b15, "");
    Player::applyClothing(b15, "shirt.png", "pants.png", "");
    int blocks = 0, dressed = 0;
    for (const char* n : kPieces)
        if (SceneNode* p = b15->findChild(n)) {
            if (!BundleB15::hasSlice(*p) && BundleB15::isDressedBlock(*p)) ++blocks;
            if (!p->texture.empty()) ++dressed;
        }
    check(blocks == 14, "taking it off puts the 14 blocks back (" + std::to_string(blocks) + ")");
    check(dressed == 14, "the blocks wear the shirt and pants laid out for blocks");
    Player::applyClothing(b15, "", "", "");
    blocks = 0;
    for (const char* n : kPieces)
        if (SceneNode* p = b15->findChild(n)) blocks += p->primitiveType == PrimitiveType::Cube && !p->editMesh && p->texture.empty();
    check(blocks == 14, "with no clothes, the 14 plain blocks (" + std::to_string(blocks) + ")");

    // One piece of a bundle (just its left leg) on B15: only that leg changes.
    Player::applyBody(s, b15, "", {{"Left Leg", dogFile}});
    check(BundleB15::hasSlice(*b15->findChild("LeftFoot")) && !BundleB15::hasSlice(*b15->findChild("RightFoot")) &&
              !BundleB15::hasSlice(*b15->findChild("UpperTorso")),
          "wearing just the bundle's left leg changes only the left leg's pieces");

    // B6 is as before.
    SceneNode* b6 = Player::buildRig(s, "Classic", glm::vec3(5, 0, 0));
    Player::applyBody(s, b6, dogFile);
    SceneNode* torso = b6->findChild("Torso");
    check(!BundleB15::isB15(b6) && torso && torso->editMesh && torso->editMesh->verts.size() > 200, "a B6 character wears the bundle as before");

    // Every built-in body bundle fits B15.
    int fit = 0;
    for (const auto& it : file["items"]) {
        Scene s2;
        SceneNode* r = StarterCharacter::buildB15(s2, "Tester", glm::vec3(0.0f));
        Player::applyBody(s2, r, writeBundle(it["bundle"]["body"], "gb-bundle-b15-each.json"));
        int n = 0;
        for (const char* p : kPieces) if (SceneNode* q = r->findChild(p); q && BundleB15::hasSlice(*q)) ++n;
        if (n == 14) ++fit;
        else std::cout << "      " << it.value("name", std::string()) << ": " << n << " pieces\n";
    }
    check(fit == (int)file["items"].size(), "every body bundle fits B15 (" + std::to_string(fit) + ")");

    // A smooth B15 body: a bundle's left leg steps out of the skin, the rest stays smooth.
    {
        Scene s3;
        s3.world().avatarType = AvatarType::B15;
        SceneNode* r = StarterCharacter::build(s3, "Smooth", glm::vec3(0.0f));
        std::vector<SceneNode*> skin = SmoothBody::skins(r);
        check(skin.size() == 5 && SmoothBody::active(skin[0]), "a B15 body starts with its smooth skin");
        if (skin.size() == 5) {
            Player::applyBody(s3, r, "", {{"Left Leg", dogFile}});
            Player::applyClothing(r, "shirt.png", "pants.png", "");
            SmoothBody::update(s3);
            SceneNode* foot = r->findChild("LeftFoot");
            SceneNode* arm = r->findChild("RightLowerArm");
            check(SmoothBody::active(skin[0]), "with a bundle leg on, the smooth skin stays on");
            check(!skin[3]->visible && skin[0]->visible && skin[1]->visible && skin[4]->visible,
                  "only the left leg's skin steps aside");
            check(foot && !foot->skinCovered && foot->texture == "pants.png", "the bundle's leg pieces are drawn, wearing the pants");
            check(arm && arm->skinCovered, "the arms are still under the smooth skin");

            // The whole bundle: every limb steps aside, the parts all drawn.
            Player::applyBody(s3, r, dogFile);
            Player::applyClothing(r, "shirt.png", "pants.png", "");
            SmoothBody::update(s3);
            int drawn = 0;
            for (const char* n : kPieces) if (SceneNode* q = r->findChild(n); q && !q->skinCovered) ++drawn;
            int skinShown = 0;
            for (SceneNode* k : skin) if (k->visible) ++skinShown;
            check(drawn == 14 && skinShown == 0, "a whole bundle: all 14 bundle pieces drawn, no skin (" + std::to_string(drawn) + ", " +
                                                     std::to_string(skinShown) + ")");

            // Off again: back to one smooth skin.
            Player::applyBody(s3, r, "");
            Player::applyClothing(r, "shirt.png", "pants.png", "");
            SmoothBody::update(s3);
            int covered = 0;
            for (const char* n : kPieces) if (SceneNode* q = r->findChild(n); q && q->skinCovered) ++covered;
            skinShown = 0;
            for (SceneNode* k : skin) if (k->visible) ++skinShown;
            check(SmoothBody::active(skin[0]) && covered == 14 && skinShown == 5, "taking the bundle off brings the smooth skin back");
            check(skin[1]->texture == "shirt.png" && skin[3]->texture == "pants.png", "the skin wears the shirt and pants");
        }
    }

    std::cout << (failures ? "FAILED" : "all passed") << "\n";
    return failures ? 1 : 0;
}
