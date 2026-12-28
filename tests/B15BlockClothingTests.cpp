// Shirts and pants on B15 bodies drawn as blocks (the "Dressed Head to Toe" update).
//  * A B15 body with smooth bending off (or a block StarterCharacter) wears the shirt and
//    pants on its blocks: each block gets its share of the B6 part's picture, top to bottom
//    (upper arm = top of the sleeve, lower arm = the middle, hand = the cuff).
//  * The blocks keep their shape (a box from -0.5 to 0.5).
//  * Taking the clothes off puts the plain blocks back.
//  * On a smooth B15 body the skin stays on over dressed blocks, and a limb that steps out
//    of the skin (cut off) still wears its sleeve.
//  * The T-shirt goes on the chest (UpperTorso).
//
//   B15BlockClothingTests
#include "renderer/Mesh.h"
#include "scene/BundleB15.h"
#include "scene/EditMesh.h"
#include "scene/Player.h"
#include "scene/Scene.h"
#include "scene/SceneNode.h"
#include "scene/SmoothBody.h"
#include "scene/StarterCharacter.h"

#include <algorithm>
#include <cstdio>
#include <iostream>
#include <string>

namespace {
int failures = 0;
void check(bool ok, const std::string& what) {
    std::cout << (ok ? "ok    " : "FAIL  ") << what << "\n";
    if (!ok) ++failures;
}
std::string num(float v) { char b[32]; std::snprintf(b, sizeof(b), "%.1f", v); return b; }

const char* kPieces[] = {"UpperTorso", "LowerTorso", "LeftUpperArm", "LeftLowerArm", "LeftHand", "RightUpperArm", "RightLowerArm",
                         "RightHand", "LeftUpperLeg", "LeftLowerLeg", "LeftFoot", "RightUpperLeg", "RightLowerLeg", "RightFoot"};

SceneNode* b15(Scene& s, bool smooth) {
    s.world().avatarType = AvatarType::B15;
    s.world().smoothB15 = smooth;
    return StarterCharacter::build(s, "Player", {0, 0, 0});
}

// The template rows (pixels, top = 0) that a block's front faces use.
void frontRows(const SceneNode* p, float& top, float& bottom) {
    top = 1e9f; bottom = -1e9f;
    const EditMesh& m = *p->editMesh;
    for (size_t f = 0; f < m.faces.size(); ++f) {
        if (MeshEdit::faceNormal(m, m.faces[f]).z < 0.9f) continue;
        for (const glm::vec2& uv : m.uvs[f]) {
            const float y = (1.0f - uv.y) * 559.0f;
            top = std::min(top, y); bottom = std::max(bottom, y);
        }
    }
}
} // namespace

int main() {
    Mesh::headless = true;

    // --- 1. Blocks (smooth bending off) wear the clothes --------------------------------
    {
        Scene s;
        SceneNode* rig = b15(s, false);
        Player::applyClothing(rig, "shirt.png", "pants.png", "tee.png");
        int dressed = 0;
        bool shaped = true;
        for (const char* n : kPieces) {
            SceneNode* p = rig->findChild(n);
            if (!p || !BundleB15::isDressedBlock(*p)) continue;
            ++dressed;
            for (const glm::vec3& v : p->editMesh->verts) shaped = shaped && std::abs(std::abs(v.x) - 0.5f) < 1e-4f && std::abs(std::abs(v.y) - 0.5f) < 1e-4f;
        }
        check(dressed == 14, "all 14 blocks get the clothing layout (" + std::to_string(dressed) + ")");
        check(shaped, "the blocks keep their box shape");
        check(!BundleB15::hasSlice(*rig->findChild("LeftUpperArm")), "a dressed block isn't taken for a bundle slice");
        check(rig->findChild("LeftLowerArm")->texture == "shirt.png" && rig->findChild("RightHand")->texture == "shirt.png",
              "the shirt goes on the arm blocks");
        check(rig->findChild("LeftFoot")->texture == "pants.png" && rig->findChild("RightUpperLeg")->texture == "pants.png",
              "the pants go on the leg blocks");
        check(rig->findChild("UpperTorso")->texture == "shirt.png" && rig->findChild("LowerTorso")->texture == "shirt.png",
              "the shirt goes on the torso blocks");
        check(rig->findChild("UpperTorso")->tshirt == "tee.png", "the T-shirt goes on the chest");

        // Each block has its share of the sleeve, top to bottom, and together they fill it.
        float t[3], b[3];
        const char* arm[3] = {"LeftUpperArm", "LeftLowerArm", "LeftHand"};
        for (int i = 0; i < 3; ++i) frontRows(rig->findChild(arm[i]), t[i], b[i]);
        check(t[0] < 357.0f && b[2] > 481.0f, "the arm's blocks reach from the top of the sleeve to the cuff (" + num(t[0]) + ".." + num(b[2]) + ")");
        check(std::abs(b[0] - t[1]) < 1.5f && std::abs(b[1] - t[2]) < 1.5f, "the blocks' shares meet without a gap or an overlap");
        check(b[0] - t[0] > b[1] - t[1] && b[1] - t[1] > b[2] - t[2], "the upper arm gets the most of the sleeve, the hand the least");
        const char* leg[3] = {"RightUpperLeg", "RightLowerLeg", "RightFoot"};
        for (int i = 0; i < 3; ++i) frontRows(rig->findChild(leg[i]), t[i], b[i]);
        check(t[0] < 357.0f && b[2] > 481.0f && std::abs(b[0] - t[1]) < 1.5f && std::abs(b[1] - t[2]) < 1.5f,
              "the leg's blocks share the trouser leg the same way, the foot at the bottom (" + num(t[2]) + ".." + num(b[2]) + ")");
        float ut, ub, lt, lb;
        frontRows(rig->findChild("UpperTorso"), ut, ub);
        frontRows(rig->findChild("LowerTorso"), lt, lb);
        check(ut < 76.0f && lb > 200.0f && std::abs(ub - lt) < 1.5f, "the torso's two blocks share the shirt's front, chest on top");

        // Every character with this body shares the same dressed blocks.
        Scene s2;
        SceneNode* other = b15(s2, false);
        Player::applyClothing(other, "shirt.png", "pants.png", "");
        check(other->findChild("LeftHand")->editMesh == rig->findChild("LeftHand")->editMesh, "dressed blocks are shared between characters");

        // Clothes off: plain blocks again.
        Player::applyClothing(rig, "", "", "");
        int plain = 0;
        for (const char* n : kPieces)
            if (SceneNode* p = rig->findChild(n)) plain += p->primitiveType == PrimitiveType::Cube && !p->editMesh && p->texture.empty();
        check(plain == 14, "taking the clothes off puts the plain blocks back (" + std::to_string(plain) + ")");
        check(rig->findChild("UpperTorso")->tshirt.empty(), "and the T-shirt comes off");

        // Only the shirt: the legs stay plain, the torso wears the shirt.
        Player::applyClothing(rig, "shirt.png", "", "");
        check(BundleB15::isDressedBlock(*rig->findChild("LeftUpperArm")) && !BundleB15::isDressedBlock(*rig->findChild("LeftUpperLeg")) &&
                  rig->findChild("LeftUpperLeg")->texture.empty(),
              "only a shirt: the arms are dressed, the legs stay plain");
    }

    // --- 2. A smooth B15 body: the skin stays on, and a cut-off limb keeps its sleeve -----
    {
        Scene s;
        SceneNode* rig = b15(s, true);
        SceneNode* skin = SmoothBody::skinOf(rig);
        check(skin != nullptr, "a smooth B15 body has its skin");
        Player::applyClothing(rig, "shirt.png", "pants.png", "");
        SmoothBody::update(s);
        check(SmoothBody::active(skin), "dressed blocks under it: the skin stays on");
        check(rig->findChild("LeftLowerArm")->skinCovered, "and the blocks under it aren't drawn");
        // Cut the left arm off (moved well away from its shoulder): the skin steps aside and
        // the arm's blocks are drawn, still in their sleeve.
        for (const char* n : {"LeftUpperArm", "LeftLowerArm", "LeftHand"}) rig->findChild(n)->transform.position.x -= 3.0f;
        SmoothBody::update(s);
        SceneNode* hand = rig->findChild("LeftHand");
        check(!hand->skinCovered && hand->texture == "shirt.png" && BundleB15::isDressedBlock(*hand), "a cut-off arm still wears its sleeve");
    }

    std::cout << (failures ? "FAILED: " : "All passed") << (failures ? std::to_string(failures) : "") << "\n";
    return failures ? 1 : 0;
}
