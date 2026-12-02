#include "JointRagdoll.h"
#include "LegacyJoints.h"
#include "Scene.h"
#include "SceneNode.h"
#include "StarterCharacter.h"

#include <vector>

namespace JointRagdoll {

namespace {
// (R6 names, then R15's: StarterCharacter.h)
const char* const kLimbs[] = {"Head", "Left Arm", "Right Arm", "Left Leg", "Right Leg",
                              "LeftUpperArm", "RightUpperArm", "LeftUpperLeg", "RightUpperLeg"};
const char* const kBody[]  = {"Torso", "HumanoidRootPart", "Head", "Left Arm", "Right Arm", "Left Leg", "Right Leg",
                              "UpperTorso", "LowerTorso", "LeftUpperArm", "RightUpperArm", "LeftUpperLeg", "RightUpperLeg"};

bool isBodyPart(const SceneNode* rig, uint64_t id) {
    if (!id) return false;
    for (const auto& c : rig->children) {
        if (c->id != id || !c->isPart()) continue;
        for (const char* name : kBody)
            if (c->name == name) return true;
    }
    return false;
}

// Holds two parts stiff (a turned-off one, or one that snapped, doesn't).
bool holdsStiff(const SceneNode* n) {
    return n->isConstraint() && n->enabled && !n->broken && n->constraintType == ConstraintType::Weld;
}
}  // namespace

int jointsOff(const SceneNode* rig, int* present) {
    if (present) *present = 0;
    if (!rig) return 0;
    // Every stiff joint inside the character (scripts put new ones anywhere in it).
    std::vector<const SceneNode*> joints, stack{rig};
    while (!stack.empty()) {
        const SceneNode* n = stack.back();
        stack.pop_back();
        if (holdsStiff(n)) joints.push_back(n);
        for (const auto& c : n->children) stack.push_back(c.get());
    }
    int off = 0, there = 0;
    for (const char* name : kLimbs) {
        const SceneNode* limb = nullptr;
        for (const auto& c : rig->children)
            if (c->isPart() && c->name == name) { limb = c.get(); break; }
        if (!limb) continue;
        ++there;
        bool held = false;
        for (const SceneNode* j : joints) {
            const uint64_t other = j->ref0 == limb->id ? j->ref1 : j->ref1 == limb->id ? j->ref0 : 0;
            if (other && other != limb->id && isBodyPart(rig, other)) { held = true; break; }
        }
        if (!held) ++off;
    }
    if (present) *present = there;
    return off;
}

bool Watch::update(const SceneNode* rig) {
    int there = 0;
    const int off = jointsOff(rig, &there);
    if (there >= 4 && there - off >= 3) joined = true;
    limp = joined && there >= 4 && off >= 3;
    return limp;
}

bool restore(Scene& scene, SceneNode* rig) {
    if (!rig || jointsOff(rig) == 0) return false;
    std::vector<SceneNode*> old, stack{rig};
    while (!stack.empty()) {
        SceneNode* n = stack.back();
        stack.pop_back();
        if (n->isConstraint() && n->characterJoint) old.push_back(n);
        for (const auto& c : n->children) stack.push_back(c.get());
    }
    for (SceneNode* n : old) scene.removeNode(n);
    if (rig->findChild("UpperTorso")) StarterCharacter::addR15Joints(scene, rig);
    else LegacyJoints::addCharacterJoints(scene, rig);
    return true;
}

}  // namespace JointRagdoll
