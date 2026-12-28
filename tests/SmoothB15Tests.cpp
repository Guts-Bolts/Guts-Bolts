// Smooth B15 bodies and B15 emotes (the "Bend It Like B15" update).
//  * A B15 body is drawn as one smooth skin that bends at the elbows, knees, wrists, ankles
//    and waist, instead of fifteen separate blocks. The fifteen parts are all still there.
//  * The skin follows its parts when they bend, and steps aside (the parts are drawn again)
//    when a part is cut off, pulled away or made see-through by itself.
//  * Emotes and animations made for B6 ("Left Arm", "Torso") play on B15 bodies: the upper
//    arm turns and the lower arm and hand come along on their joints. B15 animations on B6
//    bodies turn the matching B6 parts.
//  * Games can turn the smooth skin off (world.smoothB15 = false), and old saves load as before.
//
//   SmoothB15Tests
#include "renderer/Mesh.h"
#include "renderer/MeshLibrary.h"
#include "scene/Animation.h"
#include "scene/EditMesh.h"
#include "scene/Emotes.h"
#include "scene/Physics.h"
#include "scene/Player.h"
#include "scene/Ragdoll.h"
#include "scene/Scene.h"
#include "scene/SceneNode.h"
#include "scene/Serializer.h"
#include "scene/SmoothBody.h"
#include "scene/StarterCharacter.h"

#include <glm/gtc/matrix_transform.hpp>
#include <cstdio>
#include <iostream>
#include <string>

namespace {
int failures = 0;
void check(bool ok, const std::string& what) {
    std::cout << (ok ? "ok    " : "FAIL  ") << what << "\n";
    if (!ok) ++failures;
}
std::string num(float v) { char b[32]; std::snprintf(b, sizeof(b), "%.3f", v); return b; }

glm::vec3 at(const SceneNode* n) { return glm::vec3(n->worldMatrix()[3]); }

// The rig-space corner of a part (its own -0.5..0.5 space).
glm::vec3 cornerOf(const SceneNode* p, glm::vec3 local) {
    glm::mat4 m = glm::translate(glm::mat4(1.0f), p->transform.position);
    m = glm::rotate(m, glm::radians(p->transform.rotation.z), {0, 0, 1});
    m = glm::rotate(m, glm::radians(p->transform.rotation.y), {0, 1, 0});
    m = glm::rotate(m, glm::radians(p->transform.rotation.x), {1, 0, 0});
    return glm::vec3(m * glm::vec4(local * p->transform.scale, 1.0f));
}

// How far a point is from the nearest of the body's parts (0 inside one).
float awayFromBody(SceneNode* rig, const glm::vec3& p) {
    float best = 1e9f;
    for (const std::string& name : SmoothBody::coveredParts()) {
        SceneNode* n = rig->findChild(name);
        if (!n) continue;
        glm::mat4 m = glm::translate(glm::mat4(1.0f), n->transform.position);
        m = glm::rotate(m, glm::radians(n->transform.rotation.z), {0, 0, 1});
        m = glm::rotate(m, glm::radians(n->transform.rotation.y), {0, 1, 0});
        m = glm::rotate(m, glm::radians(n->transform.rotation.x), {1, 0, 0});
        const glm::vec3 local = glm::vec3(glm::inverse(m) * glm::vec4(p, 1.0f));
        const glm::vec3 h = n->transform.scale * 0.5f;
        const glm::vec3 out = glm::max(glm::abs(local) - h, glm::vec3(0.0f));
        best = std::min(best, glm::length(out));
    }
    return best;
}
float worstCorner(SceneNode* rig, SceneNode* skin) {
    float worst = 0.0f;
    for (const glm::vec3& c : SmoothBody::corners(skin)) worst = std::max(worst, awayFromBody(rig, c));
    return worst;
}

// Turn a part (and the ones below it in the list) about a point, like the walk cycle does.
void turnAbout(std::initializer_list<SceneNode*> parts, glm::vec3 pivot, float degrees) {
    const glm::mat4 t = glm::translate(glm::mat4(1.0f), pivot) * glm::rotate(glm::mat4(1.0f), glm::radians(degrees), {1, 0, 0}) *
                        glm::translate(glm::mat4(1.0f), -pivot);
    for (SceneNode* p : parts) {
        p->transform.position = glm::vec3(t * glm::vec4(p->transform.position, 1.0f));
        p->transform.rotation.x += degrees;
    }
}

float elbowGap(SceneNode* rig, const char* upper, const char* lower) {
    SceneNode* u = rig->findChild(upper);
    SceneNode* l = rig->findChild(lower);
    return glm::length(cornerOf(u, {0, -0.5f, 0}) - cornerOf(l, {0, 0.5f, 0}));
}

SceneNode* b15(Scene& s, const char* name = "Player") {
    s.world().avatarType = AvatarType::B15;
    return StarterCharacter::build(s, name, {0, 0, 0});
}
}  // namespace

int main() {
    Mesh::headless = true;

    // --- 1. A B15 body gets a smooth skin ----------------------------------------------
    {
        Scene s;
        SceneNode* rig = b15(s);
        SceneNode* skin = SmoothBody::skinOf(rig);
        check(skin != nullptr, "a B15 body gets a smooth skin");
        check(skin && skin->internal && !skin->canCollide && !skin->canQuery,
              "the skin is hidden from the Explorer, scripts, physics and raycasts");
        check(SmoothBody::active(skin), "the skin is drawn");
        bool allCovered = true;
        for (const std::string& n : SmoothBody::coveredParts())
            allCovered = allCovered && rig->findChild(n) && rig->findChild(n)->skinCovered;
        check(allCovered, "all 14 body parts are still there (only their blocks aren't drawn)");
        check(rig->findChild("Head") && !rig->findChild("Head")->skinCovered, "the head (face, hats) is drawn as before");
        const int blended = SmoothBody::blendedCorners(skin);
        check(blended > 100, "corners near the joints are pulled by both parts (" + std::to_string(blended) + ")");
        check(worstCorner(rig, skin) < 0.02f, "standing still, the skin sits on the parts (" + num(worstCorner(rig, skin)) + ")");

        // Bend the left elbow 100 degrees and the right knee 80.
        SceneNode* la = rig->findChild("LeftLowerArm");
        SceneNode* lh = rig->findChild("LeftHand");
        turnAbout({la, lh}, cornerOf(la, {0, 0.5f, 0}), -100.0f);
        SceneNode* rl = rig->findChild("RightLowerLeg");
        SceneNode* rf = rig->findChild("RightFoot");
        turnAbout({rl, rf}, cornerOf(rl, {0, 0.5f, 0}), 80.0f);
        SmoothBody::update(s);
        check(SmoothBody::active(skin), "bent elbows and knees keep the skin on");
        const float worst = worstCorner(rig, skin);
        check(worst < 0.15f, "bent, every corner of the skin stays on the arm and leg (furthest " + num(worst) + " studs off)");
        // The skin reached where the hand went.
        float nearHand = 1e9f;
        const glm::vec3 handAt = lh->transform.position;
        for (const glm::vec3& c : SmoothBody::corners(skin)) nearHand = std::min(nearHand, glm::length(c - handAt));
        check(nearHand < 0.3f, "the skin follows the hand round (" + num(nearHand) + " from it)");

        // Colours: the upper arm turns red, so do its corners.
        rig->findChild("LeftUpperArm")->color = {1, 0, 0};
        SmoothBody::update(s);
        int red = 0;
        for (const glm::vec3& c : SmoothBody::cornerColours(skin)) if (c == glm::vec3(1, 0, 0)) ++red;
        check(red > 20, "a part's colour shows on its stretch of the skin (" + std::to_string(red) + " red corners)");
    }

    // --- 1b. Clothes on the smooth skin (the "Dressed to Bend" follow-up) --------------
    {
        Scene s;
        SceneNode* rig = b15(s);
        std::vector<SceneNode*> pieces = SmoothBody::skins(rig);
        check(pieces.size() == 5, "the skin is five pieces meeting edge to edge (torso, arms, legs)");
        check(pieces.size() == 5 && pieces[0] == SmoothBody::skinOf(rig), "the torso piece is the skin scripts and tests find");
        bool allSkins = true;
        for (SceneNode* p : pieces) allSkins = allSkins && SmoothBody::isSkin(p) && p->internal;
        check(allSkins, "every piece is a hidden skin part");
        Player::applyClothing(rig, "shirt.png", "pants.png", "tee.png");
        SmoothBody::update(s);
        if (pieces.size() == 5) {
            check(pieces[0]->texture == "shirt.png" && pieces[0]->tshirt == "tee.png", "the shirt and T-shirt go on the torso");
            check(pieces[1]->texture == "shirt.png" && pieces[2]->texture == "shirt.png", "the shirt goes on both arms");
            check(pieces[3]->texture == "pants.png" && pieces[4]->texture == "pants.png", "the pants go on both legs");
            bool laid = true;
            for (SceneNode* p : pieces) {
                const EditMesh& m = *p->editMesh;
                laid = laid && m.uvs.size() == m.faces.size();
                for (size_t f = 0; laid && f < m.uvs.size(); ++f) {
                    laid = m.uvs[f].size() == m.faces[f].size();
                    for (const glm::vec2& uv : m.uvs[f]) laid = laid && uv.x >= 0 && uv.x <= 1 && uv.y >= 0 && uv.y <= 1;
                }
            }
            check(laid, "every piece is laid out on the classic shirt / pants picture");
            glm::vec3 lo(1e9f), hi(-1e9f);
            for (const glm::vec3& v : pieces[0]->editMesh->verts) { lo = glm::min(lo, v); hi = glm::max(hi, v); }
            check(lo.x < -0.45f && hi.x > 0.45f && lo.y < -0.45f && hi.y > 0.45f && hi.x < 0.51f && hi.y < 0.51f,
                  "the torso piece fills its own box, so a T-shirt covers the chest");
        }
        // (the parts under the skin get the clothes laid out for blocks, for when the skin
        // steps aside: they still count as the plain body, so the skin stays on)
        SmoothBody::update(s);
        bool hidden = true;
        for (const std::string& n : SmoothBody::coveredParts()) hidden = hidden && rig->findChild(n)->skinCovered;
        check(hidden && SmoothBody::active(SmoothBody::skinOf(rig)), "dressed, the parts stay hidden and the skin stays on");
        // Lean the chest: the torso piece (and its T-shirt) turn with it.
        SceneNode* ut = rig->findChild("UpperTorso");
        ut->transform.rotation = {20, 0, 0};
        SmoothBody::update(s);
        check(pieces.size() == 5 && glm::length(pieces[0]->transform.rotation - ut->transform.rotation) < 1e-4f,
              "the T-shirt turns with the chest");
        check(worstCorner(rig, pieces[0]) < 0.15f, "leaning, the dressed skin stays on the parts (" + num(worstCorner(rig, pieces[0])) + ")");
        // A body without a smooth skin is left alone.
        Scene b6s;
        b6s.world().smoothB15 = false;
        SceneNode* plain = b15(b6s);
        Player::applyClothing(plain, "shirt.png", "pants.png", "");
        check(!SmoothBody::dress(plain, "shirt.png", "pants.png", "") && plain->findChild("LeftUpperArm")->texture == "shirt.png",
              "with smooth bending off, the blocks wear the shirt themselves");
    }

    // --- 2. The skin steps aside when the parts stop looking like a body ----------------
    {
        Scene s;
        SceneNode* rig = b15(s);
        SceneNode* skin = SmoothBody::skinOf(rig);
        SceneNode* hand = rig->findChild("RightHand");
        const glm::vec3 was = hand->transform.position;
        hand->transform.position += glm::vec3(3, 0, 0);   // cut off and thrown
        SmoothBody::update(s);
        check(!SmoothBody::active(skin) && !hand->skinCovered, "a hand torn off: the parts are drawn again (gore shows)");
        hand->transform.position = was;
        SmoothBody::update(s);
        check(SmoothBody::active(skin), "put back (respawn): the skin comes back");
        rig->findChild("LeftUpperLeg")->transparency = 1.0f;   // a script hides one leg
        SmoothBody::update(s);
        check(!SmoothBody::active(skin), "one part made see-through by a script: the parts show (it isn't hidden away)");
        rig->findChild("LeftUpperLeg")->transparency = 0.0f;
        for (const std::string& n : SmoothBody::coveredParts()) rig->findChild(n)->transparency = 0.4f;
        SmoothBody::update(s);
        check(SmoothBody::active(skin) && std::abs(skin->transparency - 0.4f) < 1e-4f, "the whole body see-through: the skin is too");
        s.removeNode(rig->findChild("LeftFoot"));
        SmoothBody::update(s);
        check(!SmoothBody::active(skin), "a part deleted: the rest are drawn as parts");
    }

    // --- 3. Ragdolls keep the skin ------------------------------------------------------
    {
        Scene s;
        SceneNode* fl = s.addNode("Floor", PrimitiveType::Cube, MeshLibrary::get(PrimitiveType::Cube));
        fl->transform.position = {0, -0.5f, 0};
        fl->transform.scale = {60, 1, 60};
        SceneNode* rig = b15(s, "Dummy");
        SceneNode* skin = SmoothBody::skinOf(rig);
        Physics phys;
        phys.gather(s);
        Ragdoll rd;
        rd.start(s, rig, {0, 0, 0}, {6, 0, 0}, 0.0f);
        int on = 0, frames = 0;
        for (int i = 0; i < 240; ++i) {
            rd.update(1.0f / 60.0f, s, phys);
            SmoothBody::update(s);
            ++frames;
            if (SmoothBody::active(skin)) ++on;
        }
        check(on == frames, "a B15 ragdoll falls over in its smooth skin (" + std::to_string(on) + "/" + std::to_string(frames) + " frames)");
    }

    // --- 4. Turned off, and saved -------------------------------------------------------
    {
        Scene s;
        s.world().smoothB15 = false;
        SceneNode* rig = b15(s);
        check(!SmoothBody::skinOf(rig), "a game that turned smooth bending off gets the fifteen blocks");
        check(!rig->findChild("LeftUpperArm")->skinCovered, "(and they are drawn)");
        Scene old;
        const std::string dflt = Serializer::saveScene(old);
        check(dflt.find("smoothB15") == std::string::npos, "games that didn't change it don't save anything new");
        const std::string text = Serializer::saveScene(s);
        Scene back;
        Serializer::loadScene(back, text);
        check(!back.world().smoothB15, "turned off is saved and loaded");
        Scene fresh;
        Serializer::loadScene(fresh, dflt);
        check(fresh.world().smoothB15, "older games load with it on");
    }

    // --- 5. B6 emotes and animations play on B15 ----------------------------------------
    {
        Scene s;
        SceneNode* rig = b15(s);
        Anim::RestPose rest;
        Anim::captureRest(rig, rest);
        SceneNode* ua = rig->findChild("LeftUpperArm");
        check(Anim::findPart(rig, "Left Arm") == ua, "\"Left Arm\" on a B15 body is its LeftUpperArm");
        check(Anim::findPart(rig, "Torso") == rig->findChild("LowerTorso"), "\"Torso\" on a B15 body is its LowerTorso");
        const float elbow0 = elbowGap(rig, "LeftUpperArm", "LeftLowerArm");
        std::map<std::string, Anim::Sample> poses;
        poses["Left Arm"].rot = Anim::eulerToQuat({-90, 0, 0});   // arm straight forward
        Anim::applyPoses(rig, rest, poses);
        check(std::abs(ua->transform.rotation.x + 90.0f) < 1.0f, "a B6 pose for \"Left Arm\" turns the B15 upper arm (" +
              num(ua->transform.rotation.x) + " degrees)");
        const float elbow = elbowGap(rig, "LeftUpperArm", "LeftLowerArm");
        check(std::abs(elbow - elbow0) < 0.02f, "and the lower arm comes along on its elbow (" + num(elbow) + ")");
        const float fore = rig->findChild("LeftLowerArm")->transform.rotation.x;
        check(fore < -100.0f && fore > -130.0f, "and the elbow gives a little as the arm lifts (" + num(fore) + " degrees)");
        check(std::abs(rig->findChild("LeftHand")->transform.rotation.x - fore) < 1.0f, "and the hand stays on the lower arm");
        Anim::restore(rig, rest);

        // The walk swings the whole arm (all three pieces), then an emote turns the upper arm:
        // the lower arm must not get the swing twice.
        SceneNode* la = rig->findChild("LeftLowerArm");
        SceneNode* lh = rig->findChild("LeftHand");
        turnAbout({ua, la, lh}, cornerOf(ua, {0, 0.5f, 0}), 30.0f);
        Anim::applyPoses(rig, rest, poses);
        const float after = elbowGap(rig, "LeftUpperArm", "LeftLowerArm");
        check(std::abs(after - elbow0) < 0.02f, "mid-walk, an emote's arm stays joined at the elbow (" + num(after) + ")");
        Anim::restore(rig, rest);

        // A real built-in emote moves the B15 arms.
        const Emotes::Emote* wave = Emotes::findBuiltIn("wave");
        bool moved = false;
        if (wave && wave->clip) {
            Emotes::poseRig(rig, *wave->clip, wave->clip->length() * 0.4f);
            for (const char* n : {"LeftUpperArm", "RightUpperArm"})
                if (glm::length(rig->findChild(n)->transform.rotation) > 5.0f) moved = true;
        }
        check(moved, "the built-in Wave emote moves a B15 body's arms (before, only B6 bodies moved)");
    }

    // --- 6. B15 animations on B6 -------------------------------------------------------
    {
        Scene s;
        SceneNode* rig = Player::buildRig(s, "Player", {0, 0, 0});
        check(Anim::findPart(rig, "LeftUpperArm") == rig->findChild("Left Arm"), "\"LeftUpperArm\" on a B6 body is its Left Arm");
        Anim::RestPose rest;
        Anim::captureRest(rig, rest);
        std::map<std::string, Anim::Sample> poses;
        poses["RightUpperArm"].rot = Anim::eulerToQuat({-60, 0, 0});
        poses["UpperTorso"].rot = Anim::eulerToQuat({0, 30, 0});
        Anim::applyPoses(rig, rest, poses);
        SceneNode* ra = rig->findChild("Right Arm");
        SceneNode* torso = rig->findChild("Torso");
        check(ra && glm::length(ra->transform.rotation - rest[ra->id].rotation) > 20.0f, "a B15 pose for the upper arm turns the B6 arm");
        check(torso && glm::length(torso->transform.rotation - rest[torso->id].rotation) > 20.0f, "and the torso halves turn the B6 Torso");
    }

    std::cout << (failures ? "\nSOME CHECKS FAILED\n" : "\nall checks passed\n");
    return failures ? 1 : 0;
}
