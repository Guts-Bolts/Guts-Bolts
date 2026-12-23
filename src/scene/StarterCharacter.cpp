#include "StarterCharacter.h"
#include "Player.h"
#include "Physics.h"
#include "Scene.h"
#include "SceneNode.h"
#include "Serializer.h"
#include "SmoothBody.h"
#include "../renderer/MeshLibrary.h"

#include <glm/gtc/matrix_transform.hpp>
#include <algorithm>
#include <limits>
#include <memory>
#include <vector>

namespace StarterCharacter {

namespace {
const glm::vec3 kYellow = {1.00f, 0.84f, 0.30f};
const glm::vec3 kBlue   = {0.20f, 0.45f, 0.85f};
const glm::vec3 kGreen  = {0.32f, 0.60f, 0.26f};

void collectParts(SceneNode* n, std::vector<SceneNode*>& out) {
    if (n->isPart()) out.push_back(n);
    for (auto& c : n->children) collectParts(c.get(), out);
}

} // namespace

void addB15Joints(Scene& scene, SceneNode* rig) {
    struct J { const char* name; const char* p0; const char* p1; };
    static const J joints[] = {
        {"Root", "HumanoidRootPart", "LowerTorso"}, {"Waist", "LowerTorso", "UpperTorso"}, {"Neck", "UpperTorso", "Head"},
        {"LeftShoulder", "UpperTorso", "LeftUpperArm"}, {"LeftElbow", "LeftUpperArm", "LeftLowerArm"},
        {"LeftWrist", "LeftLowerArm", "LeftHand"},
        {"RightShoulder", "UpperTorso", "RightUpperArm"}, {"RightElbow", "RightUpperArm", "RightLowerArm"},
        {"RightWrist", "RightLowerArm", "RightHand"},
        {"LeftHip", "LowerTorso", "LeftUpperLeg"}, {"LeftKnee", "LeftUpperLeg", "LeftLowerLeg"},
        {"LeftAnkle", "LeftLowerLeg", "LeftFoot"},
        {"RightHip", "LowerTorso", "RightUpperLeg"}, {"RightKnee", "RightUpperLeg", "RightLowerLeg"},
        {"RightAnkle", "RightLowerLeg", "RightFoot"},
    };
    for (const J& j : joints) {
        SceneNode* p0 = rig->findChild(j.p0);
        SceneNode* p1 = rig->findChild(j.p1);
        if (!p0 || !p1) continue;
        // The joint point: where the two parts meet (the top of Part1, or its middle for the root).
        const bool root = std::string(j.name) == "Root";
        const glm::vec3 point = p1->transform.position + glm::vec3(0.0f, root ? 0.0f : p1->transform.scale.y * 0.5f, 0.0f);
        auto n = std::make_unique<SceneNode>(j.name, NodeKind::Constraint);
        n->constraintType = ConstraintType::Weld;
        n->legacyJoint = 2;   // a Motor6D
        n->characterJoint = true;
        n->visible = false;
        n->ref0 = p0->id;
        n->ref1 = p1->id;
        n->jointC0 = n->jointC0Rest = glm::translate(glm::mat4(1.0f), point - p0->transform.position);
        n->jointC1 = n->jointC1Rest = glm::translate(glm::mat4(1.0f), point - p1->transform.position);
        scene.insert(std::move(n), p1);
    }
}

SceneNode* find(Scene& scene) {
    SceneNode* sp = scene.serviceFolder("StarterPlayer", false);
    if (!sp) return nullptr;
    for (auto& c : sp->children)
        if (c->name == "StarterCharacter" && c->kind == NodeKind::Model) return c.get();
    return nullptr;
}

bool changesBody(Scene& scene) {
    return find(scene) || scene.world().avatarType == AvatarType::B15 || scene.world().avatar.playersChoice;
}

const char* describe(Scene& scene) {
    if (find(scene)) return "Custom";
    if (scene.world().avatar.playersChoice) return "Player's choice";
    return scene.world().avatarType == AvatarType::B15 ? "B15" : "B6";
}

SceneNode* buildB15(Scene& scene, const std::string& name, const glm::vec3& feet) {
    auto model = std::make_unique<SceneNode>(name, NodeKind::Model);
    model->transform.position = feet;
    SceneNode* r = scene.insert(std::move(model));
    auto add = [&](const char* partName, PrimitiveType shape, glm::vec3 pos, glm::vec3 size, glm::vec3 col, bool visible = true) {
        auto n = std::make_unique<SceneNode>(partName);
        n->primitiveType = shape;
        n->mesh = MeshLibrary::get(shape);
        n->transform.position = pos;
        n->transform.scale = size;
        n->color = col;
        n->visible = visible;
        return r->addChild(std::move(n));
    };
    const auto Cube = PrimitiveType::Cube;
    // The same height as the classic body (feet at 0, head on top at about 2.65), split
    // into Roblox's fifteen parts. Upper parts are a little wider so the joints don't show gaps.
    add("HumanoidRootPart", Cube, {0.0f, 1.5f, 0.0f}, {1.0f, 1.0f, 0.5f}, kBlue, false);
    SceneNode* head = add("Head", PrimitiveType::Cylinder, {0.0f, 2.325f, 0.0f}, {0.72f, 0.65f, 0.72f}, kYellow);
    add("UpperTorso", Cube, {0.0f, 1.6f, 0.0f}, {1.0f, 0.8f, 0.5f}, kBlue);
    add("LowerTorso", Cube, {0.0f, 1.1f, 0.0f}, {1.0f, 0.2f, 0.5f}, kBlue);
    for (int s = -1; s <= 1; s += 2) {
        const bool left = s < 0;
        const float ax = 0.75f * (float)s, lx = 0.25f * (float)s;
        add(left ? "LeftUpperArm" : "RightUpperArm", Cube, {ax, 1.775f, 0.0f}, {0.5f, 0.45f, 0.5f}, kYellow);
        add(left ? "LeftLowerArm" : "RightLowerArm", Cube, {ax, 1.35f, 0.0f}, {0.48f, 0.4f, 0.48f}, kYellow);
        add(left ? "LeftHand" : "RightHand", Cube, {ax, 1.075f, 0.0f}, {0.46f, 0.15f, 0.46f}, kYellow);
        add(left ? "LeftUpperLeg" : "RightUpperLeg", Cube, {lx, 0.775f, 0.0f}, {0.5f, 0.45f, 0.5f}, kGreen);
        add(left ? "LeftLowerLeg" : "RightLowerLeg", Cube, {lx, 0.35f, 0.0f}, {0.48f, 0.4f, 0.48f}, kGreen);
        add(left ? "LeftFoot" : "RightFoot", Cube, {lx, 0.075f, 0.0f}, {0.5f, 0.15f, 0.5f}, kGreen);
    }
    Player::usePlayerModel(*head);   // the same round head as the classic body
    Player::addFace(head);
    addB15Joints(scene, r);
    scene.markDirty();
    return r;
}

SceneNode* build(Scene& scene, const std::string& name, const glm::vec3& feet, bool likesB15) {
    SceneNode* tpl = find(scene);
    if (!tpl) {
        const WorldSettings& w = scene.world();
        const bool b15 = w.avatar.playersChoice ? likesB15 : w.avatarType == AvatarType::B15;
        if (!b15) return Player::buildRig(scene, name, feet);
        SceneNode* r = buildB15(scene, name, feet);
        // Drawn as one smooth skin that bends at the joints (the parts are all still there).
        if (w.smoothB15) SmoothBody::add(scene, r);
        return r;
    }
    auto copy = Serializer::clone(*tpl);
    if (!copy) return Player::buildRig(scene, name, feet);
    copy->name = name;
    copy->visible = true;
    copy->transform.position = feet;
    SceneNode* r = scene.insert(std::move(copy));
    // A character always has a HumanoidRootPart (the camera and scripts look for it).
    std::vector<SceneNode*> parts;
    collectParts(r, parts);
    if (!r->findChild("HumanoidRootPart")) {
        auto hrp = std::make_unique<SceneNode>("HumanoidRootPart");
        hrp->primitiveType = PrimitiveType::Cube;
        hrp->mesh = MeshLibrary::get(PrimitiveType::Cube);
        hrp->transform.position = {0.0f, 1.5f, 0.0f};
        hrp->transform.scale = {1.0f, 1.0f, 0.5f};
        hrp->visible = false;
        hrp->canCollide = false;
        if (!parts.empty()) {   // in the middle of the body
            AABB box{glm::vec3(std::numeric_limits<float>::max()), glm::vec3(-std::numeric_limits<float>::max())};
            for (SceneNode* p : parts) {
                const AABB b = Physics::worldBounds(p);
                box.min = glm::min(box.min, b.min);
                box.max = glm::max(box.max, b.max);
            }
            hrp->transform.position = glm::vec3(glm::inverse(r->worldMatrix()) * glm::vec4((box.min + box.max) * 0.5f, 1.0f));
        }
        parts.push_back(r->addChild(std::move(hrp)));
    }
    // Stand it on the spawn: the lowest part touches `feet`, the HumanoidRootPart above it.
    if (!parts.empty()) {
        float low = std::numeric_limits<float>::max();
        for (SceneNode* p : parts) low = std::min(low, Physics::worldBounds(p).min.y);
        glm::vec3 shift(0.0f, feet.y - low, 0.0f);
        if (SceneNode* hrp = r->findChild("HumanoidRootPart")) {
            const glm::vec3 at = glm::vec3(hrp->worldMatrix()[3]);
            shift.x = feet.x - at.x;
            shift.z = feet.z - at.z;
        }
        r->transform.position += shift;
    }
    scene.markDirty();
    return r;
}

void useFor(Scene& scene, Player& player) {
    const bool custom = find(scene) != nullptr;
    const bool b15 = player.bodyChoice() == "B15";
    if (!changesBody(scene) || (scene.world().avatar.playersChoice && !custom && !b15)) return;   // the classic body: exactly as before
    SceneNode* old = player.root();
    const glm::vec3 feet = old ? old->transform.position : player.spawn();
    SceneNode* rig = build(scene, old ? old->name : std::string("Player"), feet, b15);
    // Like Roblox: your own avatar (colours, hats, face) goes on the B15 body, not on a
    // game's own StarterCharacter.
    player.useRig(rig, !custom);
}

SceneNode* make(Scene& scene, bool b15) {
    if (SceneNode* have = find(scene)) return have;
    SceneNode* sp = scene.serviceFolder("StarterPlayer", true);
    SceneNode* rig = b15 ? buildB15(scene, "StarterCharacter", glm::vec3(0.0f))
                         : Player::buildRig(scene, "StarterCharacter", glm::vec3(0.0f));
    Player::addAnimateScript(scene, rig);
    scene.reparent(rig, sp);
    rig->transform.position = glm::vec3(0.0f);
    scene.markDirty();
    return rig;
}

}  // namespace StarterCharacter
