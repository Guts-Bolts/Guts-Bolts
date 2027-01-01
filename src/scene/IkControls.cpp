#include "IkControls.h"
#include "Scene.h"
#include "SceneNode.h"

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtx/euler_angles.hpp>
#include <glm/gtx/quaternion.hpp>
#include <algorithm>
#include <cmath>
#include <unordered_map>
#include <vector>

namespace IkControls {
namespace {

bool g_made = false;
// What each IKControl turned by last frame (for SmoothTime).
std::unordered_map<uint64_t, glm::quat> g_last;
// Where each multi-joint IKControl was aiming last frame (for SmoothTime).
std::unordered_map<uint64_t, glm::vec3> g_lastAim;

// The part something is in (itself, if it's a part).
SceneNode* partOf(SceneNode* n) {
    while (n && !n->isPart()) n = n->parent;
    return n;
}

bool finite(const glm::vec3& v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); }

// Where a limb turns (in the limb's own unit-cube space): the top of an arm or leg (its
// shoulder / hip), the bottom of the head (its neck). B15 bodies bend at every joint: the
// top of each upper arm / leg (shoulder, hip), lower arm / leg (elbow, knee) and hand / foot
// (wrist, ankle). Other parts don't bend.
bool jointOf(const SceneNode* limb, glm::vec3& pivot, glm::vec3& tip) {
    const std::string& n = limb->name;
    if (n == "Head") {
        pivot = {0.0f, -0.5f, 0.0f};
        tip = {0.0f, 0.0f, 0.0f};
        return true;
    }
    static const char* const kLimbs[] = {"Left Arm", "Right Arm", "Left Leg", "Right Leg",
                                         "LeftUpperArm", "LeftLowerArm", "LeftHand", "RightUpperArm", "RightLowerArm", "RightHand",
                                         "LeftUpperLeg", "LeftLowerLeg", "LeftFoot", "RightUpperLeg", "RightLowerLeg", "RightFoot"};
    for (const char* l : kLimbs)
        if (n == l) {
            pivot = {0.0f, 0.5f, 0.0f};
            tip = {0.0f, -0.5f, 0.0f};
            return true;
        }
    return false;
}

// What a B15 limb part hangs off (its Motor6D's other end), for chains that bend at
// more than one joint. nullptr: the top of the chain (or not a B15 limb).
const char* limbAbove(const std::string& n) {
    static const char* const kPairs[][2] = {
        {"LeftLowerArm", "LeftUpperArm"}, {"LeftHand", "LeftLowerArm"}, {"RightLowerArm", "RightUpperArm"}, {"RightHand", "RightLowerArm"},
        {"LeftLowerLeg", "LeftUpperLeg"}, {"LeftFoot", "LeftLowerLeg"}, {"RightLowerLeg", "RightUpperLeg"}, {"RightFoot", "RightLowerLeg"}};
    for (const auto& p : kPairs) if (n == p[0]) return p[1];
    return nullptr;
}

SceneNode* sibling(SceneNode* part, const char* name) {
    if (!part || !part->parent) return nullptr;
    for (auto& c : part->parent->children) if (c->name == name && c->isPart()) return c.get();
    return nullptr;
}

// The parts that move, from the end (the effector's part) up to the ChainRoot. Without a
// ChainRoot a B15 hand or foot moves the whole arm or leg, and a lower arm / leg bends from
// the shoulder / hip; everything else turns at its own joint.
std::vector<SceneNode*> chainOf(Scene& scene, SceneNode* limb, uint64_t rootId) {
    std::vector<SceneNode*> chain{limb};
    SceneNode* root = rootId ? partOf(scene.findById(rootId)) : nullptr;
    if (root == limb) return chain;
    for (int i = 0; i < 4; ++i) {
        const char* up = limbAbove(chain.back()->name);
        SceneNode* above = up ? sibling(chain.back(), up) : nullptr;
        if (!above) break;
        chain.push_back(above);
        if (above == root) break;
    }
    return chain;
}
glm::quat rotationOf(const glm::mat4& m) {
    glm::mat3 r(m);
    for (int i = 0; i < 3; ++i) {
        const float l = glm::length(r[i]);
        if (l > 1e-6f) r[i] /= l;
    }
    return glm::quat_cast(r);
}

// Turn `limb` by q (a world rotation) about the world point `pivot`.
void turn(SceneNode* limb, const glm::quat& q, const glm::vec3& pivot) {
    const glm::mat4 world = limb->worldMatrix();
    const glm::mat4 turned = glm::translate(glm::mat4(1.0f), pivot) * glm::mat4_cast(q) *
                             glm::translate(glm::mat4(1.0f), -pivot) * world;
    const glm::mat4 parent = limb->parent ? limb->parent->worldMatrix() : glm::mat4(1.0f);
    glm::mat4 local = glm::inverse(parent) * turned;
    if (!finite(glm::vec3(local[3]))) return;
    for (int i = 0; i < 3; ++i) {
        const float l = glm::length(glm::vec3(local[i]));
        if (l > 1e-6f) local[i] /= l;
    }
    float z = 0, y = 0, x = 0;
    glm::extractEulerAngleZYX(local, z, y, x);
    const glm::vec3 deg = glm::degrees(glm::vec3(x, y, z));
    if (!finite(deg)) return;
    limb->transform.position = glm::vec3(local[3]);
    limb->transform.rotation = deg;
}

glm::vec3 pivotOf(SceneNode* part) {
    glm::vec3 p, t;
    jointOf(part, p, t);
    return glm::vec3(part->worldMatrix() * glm::vec4(p, 1.0f));
}

// Turn every part in chain[0..upto] (the ones below a joint) by q about pivot.
void turnBelow(const std::vector<SceneNode*>& chain, size_t upto, const glm::quat& q, const glm::vec3& pivot) {
    for (size_t i = 0; i <= upto && i < chain.size(); ++i) turn(chain[i], q, pivot);
}

void solve(Scene& scene, SceneNode* control, float dt) {
    const IkProps& k = control->ik;
    SceneNode* effector = k.endEffector ? scene.findById(k.endEffector) : nullptr;
    SceneNode* target = k.target ? scene.findById(k.target) : nullptr;
    SceneNode* limb = partOf(effector);
    if (!effector || !target || !limb || target == effector) return;
    glm::vec3 pivotLocal, tipLocal;
    if (!jointOf(limb, pivotLocal, tipLocal)) return;
    const float weight = std::clamp(k.weight, 0.0f, 1.0f);
    const glm::vec3 aim(target->worldMatrix()[3]);
    if (!finite(aim)) return;

    // The end that reaches: an attachment / bone's own spot, or the limb's far end (hand, foot).
    auto endNow = [&]() {
        if (effector != limb) return glm::vec3(effector->worldMatrix()[3]);
        return glm::vec3(limb->worldMatrix() * glm::vec4(tipLocal, 1.0f));
    };

    // Reaching with an arm or leg that bends at more than one joint (B15): turn each joint in
    // turn, from the wrist up to the shoulder, a few times over (cyclic coordinate descent),
    // then swing the elbow / knee towards the Pole if there is one.
    const std::vector<SceneNode*> chain = (k.type == IkType::Position || k.type == IkType::Transform)
                                              ? chainOf(scene, limb, k.chainRoot) : std::vector<SceneNode*>{limb};
    if (chain.size() > 1) {
        // (Weight and SmoothTime: aim at a point part-way from where the hand is to the target.)
        glm::vec3 goal = aim;
        const glm::vec3 start = endNow();
        auto [it, fresh] = g_lastAim.try_emplace(control->id, aim);
        if (!fresh && k.smoothTime > 0.0f && dt > 0.0f) {
            const float f = 1.0f - std::exp(-dt / std::max(k.smoothTime, 1e-3f) * 3.0f);
            goal = glm::mix(it->second, aim, f);
        }
        it->second = goal;
        goal = glm::mix(start, goal, weight);
        // (No ChainRoot: a hand / foot leaves its own wrist / ankle alone and the elbow and
        // shoulder do the reaching, so the hand keeps the animation's angle.)
        const size_t firstJoint = !k.chainRoot && chain.size() == 3 ? 1 : 0;
        for (int pass = 0; pass < 16; ++pass) {
            for (size_t j = firstJoint; j < chain.size(); ++j) {
                const glm::vec3 pivot = pivotOf(chain[j]);
                const glm::vec3 from = endNow() - pivot, to = goal - pivot;
                if (glm::length(from) < 1e-4f || glm::length(to) < 1e-4f) continue;
                const glm::quat q = glm::rotation(glm::normalize(from), glm::normalize(to));
                if (!std::isfinite(q.w)) continue;
                turnBelow(chain, j, q, pivot);
            }
            if (glm::length(endNow() - goal) < 0.02f) break;
        }
        SceneNode* pole = k.pole ? scene.findById(k.pole) : nullptr;
        if (pole && chain.size() >= 2) {
            const glm::vec3 root = pivotOf(chain.back()), end = endNow(), bend = pivotOf(chain[chain.size() - 2]);
            const glm::vec3 axis = end - root;
            if (glm::length(axis) > 1e-4f) {
                const glm::vec3 a = glm::normalize(axis);
                glm::vec3 e = bend - root, p = glm::vec3(pole->worldMatrix()[3]) - root;
                e -= a * glm::dot(e, a);
                p -= a * glm::dot(p, a);
                if (glm::length(e) > 1e-4f && glm::length(p) > 1e-4f) {
                    const glm::quat q = glm::rotation(glm::normalize(e), glm::normalize(p));
                    if (std::isfinite(q.w)) turnBelow(chain, chain.size() - 1, glm::slerp(glm::quat(1, 0, 0, 0), q, weight), root);
                }
            }
        }
        return;
    }

    const glm::mat4 lw = limb->worldMatrix();
    const glm::vec3 pivot(lw * glm::vec4(pivotLocal, 1.0f));
    const glm::mat4 ew = effector->worldMatrix();
    const glm::vec3 end = endNow();
    if (!finite(pivot) || !finite(end)) return;

    glm::quat q(1.0f, 0.0f, 0.0f, 0.0f);
    switch (k.type) {
        case IkType::Position:
        case IkType::Transform: {
            const glm::vec3 from = end - pivot, to = aim - pivot;
            if (glm::length(from) < 1e-4f || glm::length(to) < 1e-4f) return;
            q = glm::rotation(glm::normalize(from), glm::normalize(to));
            break;
        }
        case IkType::LookAt: {
            const glm::vec3 front = -glm::vec3(ew[2]), to = aim - glm::vec3(ew[3]);
            if (glm::length(front) < 1e-6f || glm::length(to) < 1e-4f) return;
            q = glm::rotation(glm::normalize(front), glm::normalize(to));
            break;
        }
        case IkType::Rotation:
            q = rotationOf(target->worldMatrix()) * glm::inverse(rotationOf(ew));
            break;
    }
    // Catch up with a moving target over SmoothTime, then blend by Weight.
    auto [it, fresh] = g_last.try_emplace(control->id, q);
    if (!fresh && k.smoothTime > 0.0f && dt > 0.0f) {
        const float f = 1.0f - std::exp(-dt / std::max(k.smoothTime, 1e-3f) * 3.0f);
        q = glm::slerp(it->second, q, f);
    }
    it->second = q;
    q = glm::slerp(glm::quat(1.0f, 0.0f, 0.0f, 0.0f), q, weight);
    if (!std::isfinite(q.w)) return;
    turn(limb, q, pivot);
}

} // namespace

void noteMade() { g_made = true; }
bool anyMade() { return g_made; }

void apply(Scene& scene, float dt) {
    if (!g_made) return;
    std::vector<SceneNode*> controls;
    scene.forEach([&](SceneNode* n) {
        if (n->isIkControl() && n->enabled && n->ik.weight > 0.0f) controls.push_back(n);
    });
    if (controls.empty()) { g_last.clear(); g_lastAim.clear(); return; }
    std::stable_sort(controls.begin(), controls.end(), [](const SceneNode* a, const SceneNode* b) { return a->ik.priority < b->ik.priority; });
    for (SceneNode* c : controls) solve(scene, c, dt);
    if (g_last.size() > controls.size() * 2 + 64) g_last.clear();
    if (g_lastAim.size() > controls.size() * 2 + 64) g_lastAim.clear();   // (forget removed ones now and then)
}

} // namespace IkControls
