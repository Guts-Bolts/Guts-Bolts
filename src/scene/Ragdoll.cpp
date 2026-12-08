#include "Ragdoll.h"
#include "Animation.h"
#include "Scene.h"
#include "SceneNode.h"
#include "Physics.h"

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtx/euler_angles.hpp>
#include <glm/gtx/norm.hpp>
#include <algorithm>
#include <functional>
#include <cmath>
#include <random>

namespace {

// Point indices.
enum { ShL, ShR, HipL, HipR, Chest, Head, HeadTop,
       LArm0, LArm1, RArm0, RArm1, LLeg0, LLeg1, RLeg0, RLeg1, kPointCount };

// Friction on a surface, per step (0.75 every 60th of a second, as it always was).
const float kSlide = std::pow(0.75f, Ragdoll::kStep * 60.0f);
// How fast (studs / second) a part that started inside something is eased out of it.
const float kEaseOut = 6.0f;
// Slower than this (studs / second) on a floor or a gentle slope, a part sticks instead of sliding.
const float kGrip = 1.5f;

const char* kLimbNames[4] = {"Left Arm", "Right Arm", "Left Leg", "Right Leg"};
const int   kLimbTop[4]   = {LArm0, RArm0, LLeg0, RLeg0};
// The B15 body (StarterCharacter.h): each limb is three parts, top to bottom.
const char* kB15Limbs[4][3] = {{"LeftUpperArm", "LeftLowerArm", "LeftHand"},
                               {"RightUpperArm", "RightLowerArm", "RightHand"},
                               {"LeftUpperLeg", "LeftLowerLeg", "LeftFoot"},
                               {"RightUpperLeg", "RightLowerLeg", "RightFoot"}};

float rnd(float a, float b) {
    static std::mt19937 r{4242u};
    return std::uniform_real_distribution<float>(a, b)(r);
}

glm::vec3 xf(const glm::mat4& m, glm::vec3 p) { return glm::vec3(m * glm::vec4(p, 1.0f)); }

// Rotation (columns right / up / forward) + position -> node transform.
void setNode(SceneNode* n, const glm::mat3& r, const glm::vec3& pos) {
    float z, y, x;
    glm::extractEulerAngleZYX(glm::mat4(r), z, y, x);
    n->transform.position = pos;
    n->transform.rotation = glm::degrees(glm::vec3(x, y, z));
}

glm::mat3 frameFrom(glm::vec3 up, glm::vec3 right) {
    up = glm::normalize(up);
    right = right - up * glm::dot(right, up);
    if (glm::length(right) < 1e-4f) right = glm::abs(up.x) < 0.9f ? glm::vec3(1, 0, 0) : glm::vec3(0, 0, 1);
    right = glm::normalize(right);
    glm::vec3 fwd = glm::cross(right, up);
    return glm::mat3(right, up, fwd);
}

} // namespace

glm::vec3 Ragdoll::center() const {
    if (m_points.size() < kPointCount) return glm::vec3(0.0f);
    return (m_points[ShL].pos + m_points[ShR].pos + m_points[HipL].pos + m_points[HipR].pos) * 0.25f;
}

glm::mat3 Ragdoll::torsoFrame() const {
    glm::vec3 right = m_points[ShR].pos - m_points[ShL].pos + m_points[HipR].pos - m_points[HipL].pos;
    glm::vec3 up    = (m_points[ShL].pos + m_points[ShR].pos) - (m_points[HipL].pos + m_points[HipR].pos);
    glm::mat3 f = frameFrom(up, right);
    // The chest point says which way is "front" (stops the torso flipping inside out).
    glm::vec3 c = center();
    if (glm::dot(m_points[Chest].pos - c, f[2]) < 0.0f) { f[0] = -f[0]; f[2] = -f[2]; }
    return f;
}

void Ragdoll::start(Scene& scene, SceneNode* root, const glm::vec3& velocity,
                    const glm::vec3& impulse, float force, bool alive) {
    stop();
    // Which body is this? The classic B6 one has a Torso. A B15 body has an UpperTorso and
    // a LowerTorso, and three parts to each arm and leg (they go limp as one straight
    // limb each). Anything else (a game's own StarterCharacter with other part names)
    // falls as one piece round its HumanoidRootPart, instead of standing there frozen.
    SceneNode* torso = root->findChild("Torso");
    SceneNode* upper = torso ? nullptr : root->findChild("UpperTorso");
    SceneNode* lower = upper ? root->findChild("LowerTorso") : nullptr;
    if (!torso && !upper) torso = root->findChild("HumanoidRootPart");
    SceneNode* head  = root->findChild("Head");
    if ((!torso && !upper) || !head) return;
    const bool b15 = upper != nullptr;
    if (b15) torso = upper;   // (the frame for limbs that are missing, hats on the body, the wound...)

    m_look     = Gore::lookFor(scene, root);   // (a robot NPC can bleed oil, aliens green...)
    m_gore     = m_look.on && !alive;
    m_alive    = alive;
    m_time     = 0.0f;
    m_phase    = rnd(0.0f, 6.28f);
    // A violent death kills outright (limp almost at once); otherwise the body fights for a
    // moment. (Only a moment: a dead body that keeps thrashing about looks like a glitch.)
    m_throes   = force > 0.75f ? 0.4f : rnd(0.8f, 1.4f);
    m_protect  = glm::length(impulse) > 4.0f ? 0.8f : 0.0f;
    m_goreKind = m_look.kind;
    m_gravity  = scene.world().gravity;
    ParticleSystem::Look tint(scene.particles(), m_look.color, m_look.amount);
    removeCaps(scene);
    for (bool& c : m_cut) c = false;

    // --- Points, from where the body parts are right now ---
    glm::mat4 T = torso->worldMatrix();
    glm::mat4 H = head->worldMatrix();
    m_points.resize(kPointCount);
    auto set = [&](int i, glm::vec3 p, float r) { m_points[i] = {p, p, r}; };
    // (B15: the shoulders are the top of the UpperTorso, the hips the bottom of the LowerTorso.)
    const glm::mat4 B = lower ? lower->worldMatrix() : T;
    set(ShL,  xf(T, {-0.5f,  0.5f, 0.0f}), 0.22f);
    set(ShR,  xf(T, { 0.5f,  0.5f, 0.0f}), 0.22f);
    set(HipL, xf(B, {-0.5f, -0.5f, 0.0f}), 0.22f);
    set(HipR, xf(B, { 0.5f, -0.5f, 0.0f}), 0.22f);
    set(Chest, xf(T, {0.0f, 0.0f, 0.5f}), 0.12f);
    set(Head,    xf(H, {0.0f, 0.0f, 0.0f}), 0.32f);
    set(HeadTop, xf(H, {0.0f, 0.5f, 0.0f}), 0.2f);
    for (int i = 0; i < 4; ++i) {
        if (b15) {   // from the top of the upper arm / leg to the bottom of the hand / foot
            SceneNode* top = root->findChild(kB15Limbs[i][0]);
            SceneNode* bot = nullptr;
            for (int k = 2; k >= 0 && !bot; --k) bot = root->findChild(kB15Limbs[i][k]);
            if (top && bot) {
                set(kLimbTop[i],     xf(top->worldMatrix(), {0.0f,  0.5f, 0.0f}), 0.22f);
                set(kLimbTop[i] + 1, xf(bot->worldMatrix(), {0.0f, -0.5f, 0.0f}), 0.24f);
                continue;
            }
        }
        SceneNode* limb = b15 ? nullptr : root->findChild(kLimbNames[i]);
        glm::mat4 L = limb ? limb->worldMatrix() : T;
        set(kLimbTop[i],     xf(L, {0.0f,  0.5f, 0.0f}), 0.22f);
        set(kLimbTop[i] + 1, xf(L, {0.0f, -0.5f, 0.0f}), 0.24f);
    }

    // --- Sticks: every rest length comes from the starting pose ---
    auto stick = [&](int a, int b, int limb = -1) {
        m_sticks.push_back({a, b, glm::length(m_points[a].pos - m_points[b].pos), limb, true});
    };
    const int torsoPts[5] = {ShL, ShR, HipL, HipR, Chest};
    for (int i = 0; i < 5; ++i)
        for (int j = i + 1; j < 5; ++j) stick(torsoPts[i], torsoPts[j]);
    // Head hangs off the shoulders (it can nod and loll).
    stick(Head, HeadTop, 4);
    stick(Head, ShL, 4); stick(Head, ShR, 4); stick(HeadTop, ShL, 4); stick(HeadTop, ShR, 4);
    stick(Head, Chest, 4);
    for (int i = 0; i < 4; ++i) {
        int top = kLimbTop[i];
        for (int t : torsoPts) stick(top, t, i);   // shoulder / hip joint: pinned to the torso
        stick(top, top + 1);                       // the limb itself stays straight
    }

    // --- Starting motion: whatever the character was doing, plus the hit ---
    const float dt = kStep;
    m_accum = 0.0f;
    glm::vec3 c = center();
    for (auto& p : m_points) {
        glm::vec3 v = velocity + impulse;
        // A little spin so it tumbles instead of falling like a plank.
        v += glm::cross(glm::vec3(rnd(-1, 1), rnd(-1, 1), rnd(-1, 1)) * (1.0f + glm::length(impulse) * 0.2f), p.pos - c);
        p.prev = p.pos - v * dt;
    }

    // --- Bones: which scene node follows which points ---
    if (b15) {
        // The two torso halves ride on the body where they were; each limb's three parts
        // ride on that limb's line (so they stay joined at the elbow and knee).
        glm::mat4 body(torsoFrame());
        body[3] = glm::vec4(center(), 1.0f);
        for (SceneNode* t : {upper, lower})
            if (t) {
                Bone b{t->id, 4, 0, 0, {1, 0, 0}};
                b.offset = glm::inverse(body) * t->worldMatrix();
                m_bones.push_back(b);
            }
        if (SceneNode* hrp = root->findChild("HumanoidRootPart")) m_bones.push_back({hrp->id, 0, 0, 0, {1, 0, 0}});
        m_bones.push_back({head->id, 1, Head, HeadTop, {1, 0, 0}});
        for (int i = 0; i < 4; ++i) {
            const glm::vec3 top = m_points[kLimbTop[i]].pos, bot = m_points[kLimbTop[i] + 1].pos;
            glm::mat4 line(frameFrom(top - bot, glm::vec3(T[0])));
            line[3] = glm::vec4((top + bot) * 0.5f, 1.0f);
            for (const char* name : kB15Limbs[i])
                if (SceneNode* p = root->findChild(name)) {
                    Bone b{p->id, 5, kLimbTop[i], kLimbTop[i] + 1, glm::vec3(T[0])};
                    b.offset = glm::inverse(line) * p->worldMatrix();
                    m_bones.push_back(b);
                }
        }
    } else {
        m_bones.push_back({torso->id, 0, 0, 0, {1, 0, 0}});
        if (SceneNode* hrp = root->findChild("HumanoidRootPart"); hrp && hrp != torso) m_bones.push_back({hrp->id, 0, 0, 0, {1, 0, 0}});
        m_bones.push_back({head->id, 1, Head, HeadTop, {1, 0, 0}});
        for (int i = 0; i < 4; ++i)
            if (SceneNode* limb = root->findChild(kLimbNames[i]))
                m_bones.push_back({limb->id, 2, kLimbTop[i], kLimbTop[i] + 1, glm::vec3(T[0])});
    }

    // Hats and other accessories stick to the head.
    glm::mat3 hr = frameFrom(m_points[HeadTop].pos - m_points[Head].pos, glm::vec3(T[0]));
    glm::mat4 headFrame(hr);
    headFrame[3] = glm::vec4(m_points[Head].pos, 1.0f);
    glm::mat4 torsoFrame0(frameFrom(glm::vec3(T[1]), glm::vec3(T[0])));
    torsoFrame0[3] = T[3];
    if (b15) {   // (B15: the body's middle is between the two halves, where place() puts it)
        torsoFrame0 = glm::mat4(torsoFrame());
        torsoFrame0[3] = glm::vec4(center(), 1.0f);
    }
    for (auto& ch : root->children) {
        const std::string& n = ch->name;
        if (ch->isPart() && n.rfind("Hat", 0) == 0) {
            Bone b{ch->id, 3, 0, 0, {1, 0, 0}};
            b.offset = glm::inverse(headFrame) * ch->worldMatrix();
            m_bones.push_back(b);
        }
        // Accessories made in Studio's Accessory window: an "Accessory (<kind>)" model of
        // parts. Hats, hair and face ones go with the head; neck, shoulder and waist ones
        // with the body. Roblox-style Accessories (by their attachment, or welded to the
        // head: Anim::wornOn) too.
        std::string on;
        if (ch->kind == NodeKind::Model && n.rfind("Accessory (", 0) == 0) {
            const std::string kind = n.substr(11, n.size() > 12 ? n.size() - 12 : 0);
            on = kind == "neck" || kind == "shoulder" || kind == "waist" ? "body" : "head";
        } else if (ch->kind == NodeKind::Model) {
            std::function<SceneNode*(SceneNode*)> firstPart = [&](SceneNode* x) -> SceneNode* {
                for (auto& c : x->children) {
                    if (c->isPart()) return c.get();
                    if (SceneNode* p = firstPart(c.get())) return p;
                }
                return nullptr;
            };
            if (SceneNode* p = firstPart(ch.get())) on = Anim::wornOn(p, root);
        }
        if (!on.empty()) {
            const bool onBody = on != "head";
            std::function<void(SceneNode*)> add = [&](SceneNode* x) {
                for (auto& c : x->children) {
                    if (c->isPart()) {
                        Bone b{c->id, onBody ? 4 : 3, 0, 0, {1, 0, 0}};
                        b.offset = glm::inverse(onBody ? torsoFrame0 : headFrame) * c->worldMatrix();
                        b.nested = true;
                        b.restPos = c->transform.position;
                        b.restRot = c->transform.rotation;
                        m_bones.push_back(b);
                    }
                    add(c.get());
                }
            };
            add(ch.get());
        }
    }

    // Any other part straight in the character (a tail, wings, a bundle's extra bits, an
    // NPC built from its own shapes) rides along with the body instead of being left
    // behind, and bursts with it.
    std::vector<uint64_t> boned;
    for (const auto& b : m_bones) boned.push_back(b.id);
    for (auto& ch : root->children) {
        if (!ch->isPart() || ch.get() == torso || ch.get() == head || ch->name == "HumanoidRootPart" ||
            ch->name.rfind("Hat", 0) == 0 || std::find(std::begin(kLimbNames), std::end(kLimbNames), ch->name) != std::end(kLimbNames) ||
            std::find(boned.begin(), boned.end(), ch->id) != boned.end())
            continue;
        Bone b{ch->id, 4, 0, 0, {1, 0, 0}};
        b.offset = glm::inverse(torsoFrame0) * ch->worldMatrix();
        b.nested = true;   // (put back where it was when the body is put back together)
        b.restPos = ch->transform.position;
        b.restRot = ch->transform.rotation;
        m_bones.push_back(b);
    }

    // Where the hit landed (to clutch it): on the side it came from.
    m_hasWound = glm::length(impulse) > 0.5f;
    if (m_hasWound) m_wound = glm::transpose(torsoFrame()) * (-glm::normalize(impulse) * 0.7f);

    m_fresh = true;
    // The root becomes a plain container at the origin; parts move in world space.
    root->transform = Transform{};
    m_active = true;

    // Violent deaths tear limbs off.
    if (!alive && scene.world().dismemberment && m_gore && force > 0.25f) {
        for (int i = 0; i < 4; ++i)
            if (rnd(0, 1) < force * 0.8f) dismember(scene, i);
        if (force > 0.8f && rnd(0, 1) < force * 0.7f) dismember(scene, 4);
    }
    m_heartTime = 0.0f;
    m_beat = 0.15f;
    // Point blank: nothing left but pieces.
    if (scene.world().dismemberment && m_gore && force >= 0.9f) { place(scene); explode(scene, velocity + impulse, force); }
    if (m_gore) {
        glm::vec3 dir = glm::length(impulse) > 0.1f ? glm::normalize(impulse) : glm::vec3(0, 1, 0);
        scene.particles().spray(m_goreKind, c, dir, 25 + (int)(force * 40), 3.0f + force * 4.0f);
        if (m_goreKind == GoreKind::Oil) scene.particles().sparks(c, 15);
        // The wound that killed them: on the side the hit came from. It keeps bleeding
        // with the heartbeat, so the body ends up lying in a pool. (Not if there's no body left.)
        glm::vec3 hitFrom = glm::length(impulse) > 0.1f ? -dir : glm::normalize(glm::vec3(T[2]));
        int wound = glm::dot(hitFrom, glm::vec3(T[2])) >= 0.0f ? (int)Chest : (glm::dot(hitFrom, glm::vec3(T[0])) >= 0.0f ? (int)ShR : (int)ShL);
        if (m_hidden.empty()) {
            m_stumps.push_back({wound, wound, -1, -1, 0.35f + force * 0.5f, true});
            m_points[wound].blood = 1.0f;
            scene.particles().stain(m_goreKind, torso, c + hitFrom * 0.6f, 0.7f + force * 0.6f);
            if (force > 0.5f) scene.particles().stain(m_goreKind, torso, c - hitFrom * 0.6f, 0.5f);   // came out the other side
        }
    }
    place(scene);
}

void Ragdoll::dismember(Scene& scene, int limb) {
    if (limb < 0 || limb > 4 || m_cut[limb]) return;
    ParticleSystem::Look tint(scene.particles(), m_look.color, m_look.amount);
    m_cut[limb] = true;
    m_asleep = false;
    m_still = 0.0f;
    if (limb == 4) m_throes = 0.0f;   // no head, no fight
    for (auto& s : m_sticks)
        if (s.limb == limb && !(limb == 4 && ((s.a == Head && s.b == HeadTop) || (s.a == HeadTop && s.b == Head))))
            s.alive = false;

    int joint = limb == 4 ? Head : kLimbTop[limb];
    glm::vec3 at = m_points[joint].pos;
    glm::vec3 out = glm::normalize(at - center() + glm::vec3(0, 0.3f, 0));
    // Give the loose piece a kick.
    for (int p : {joint, limb == 4 ? (int)HeadTop : joint + 1}) m_points[p].prev -= out * 0.04f;

    if (m_gore) {
        scene.particles().gibs(m_goreKind, at, out * 3.0f, 5);
        scene.particles().spray(m_goreKind, at, out, 20, 4.0f);
        if (m_goreKind == GoreKind::Oil) scene.particles().sparks(at, 20);
        // The loose piece drains from its cut end...
        if (limb == 4) m_stumps.push_back({Head, Head, HeadTop, HeadTop, 0.8f, false});
        else           m_stumps.push_back({joint, joint, joint + 1, joint + 1, 0.8f, false});
        // ...and the body pumps blood out where it came off, with every heartbeat.
        switch (limb) {
            case 0:  m_stumps.push_back({ShL, ShL, ShR, ShR, 1.0f, true}); break;
            case 1:  m_stumps.push_back({ShR, ShR, ShL, ShL, 1.0f, true}); break;
            case 2:  m_stumps.push_back({HipL, HipL, ShL, ShL, 1.0f, true}); break;
            case 3:  m_stumps.push_back({HipR, HipR, ShR, ShR, 1.0f, true}); break;
            default: m_stumps.push_back({ShL, ShR, HipL, HipR, 1.2f, true}); break;   // the neck
        }
        // Both cut ends are soaked.
        // The loose piece (B15: the upper arm / leg, where it came off) and the body it came
        // off (B15: the UpperTorso for arms and the head, the LowerTorso for legs).
        SceneNode* piece = nullptr;
        SceneNode* torso = nullptr;
        SceneNode* firstBody = nullptr;
        const char* bodyName = limb >= 2 && limb <= 3 ? "LowerTorso" : "UpperTorso";
        for (auto& b : m_bones) {
            SceneNode* n = scene.findById(b.id);
            if (!n) continue;
            if (!piece && (limb == 4 ? b.kind == 1 : (b.kind == 2 || b.kind == 5) && b.a == joint)) piece = n;
            if (n->name == "Torso" || n->name == bodyName) torso = n;
            if (!firstBody && b.kind == 0) firstBody = n;
        }
        if (!torso) torso = firstBody;
        scene.particles().stain(m_goreKind, piece, at, 0.9f);
        scene.particles().stain(m_goreKind, torso, at, 0.8f);
        m_points[joint].blood = 1.0f;
        // Clean cuts: both ends show meat and bone (or metal and wires), fitted to the
        // part's real shape. The loose piece's cut is at its top (a head's at its bottom);
        // the body's is the shoulder, hip or neck it came off.
        const glm::vec3 pieceEnd = limb == 4 ? glm::vec3(0.0f, -0.5f, 0.0f) : glm::vec3(0.0f, 0.5f, 0.0f);
        const glm::vec3 bodyEnd[5] = {{-0.5f, 0.2f, 0.0f}, {0.5f, 0.2f, 0.0f}, {-0.25f, -0.5f, 0.0f},
                                      {0.25f, -0.5f, 0.0f}, {0.0f, 0.5f, 0.0f}};
        const float bodySize[5] = {0.55f, 0.55f, 0.5f, 0.5f, 0.45f};
        if (SceneNode* c = Gore::cutEnd(scene, piece, pieceEnd, 1.0f, m_goreKind, m_look.color)) m_caps.push_back(c->id);
        if (SceneNode* c = Gore::cutEnd(scene, torso, bodyEnd[limb], bodySize[limb], m_goreKind, m_look.color)) m_caps.push_back(c->id);
    }
}

void Ragdoll::removeCaps(Scene& scene) {
    for (uint64_t id : m_caps)
        if (SceneNode* c = scene.findById(id)) {
            // The cap and its inner ring (bone / wires), next to it in the same part.
            SceneNode* in = c->parent;
            scene.removeNode(c);
            if (in) {
                std::vector<SceneNode*> rings;
                for (auto& k : in->children) if (k->internal && k->name.rfind(Gore::kCutEndName, 0) == 0) rings.push_back(k.get());
                for (SceneNode* r : rings) scene.removeNode(r);
            }
        }
    m_caps.clear();
}

void Ragdoll::solve(const Physics& physics) {
    // How fast each point was going before the sticks, joints, floor and walls had their
    // say. Those only put the body right (keep it in one piece, push it out of things):
    // they mustn't make it go faster. Without this, a hand or foot that ended up deep in
    // a part (a body falling onto a corner, a leg wedged in a gap) came out with all that
    // distance as speed, dragging the rest along: the body was flung across the map or
    // kept twitching.
    float before[kPointCount];
    for (size_t i = 0; i < kPointCount && i < m_points.size(); ++i) {
        before[i] = glm::length(m_points[i].pos - m_points[i].prev);
        m_points[i].eased = 0.0f;
    }
    for (int iter = 0; iter < 10; ++iter) {
        for (const auto& s : m_sticks) {
            if (!s.alive) continue;
            glm::vec3 d = m_points[s.b].pos - m_points[s.a].pos;
            float len = glm::length(d);
            if (len < 1e-6f) continue;
            glm::vec3 corr = d * (0.5f * (len - s.length) / len);
            m_points[s.a].pos += corr;
            m_points[s.b].pos -= corr;
        }
        jointLimits();
        for (size_t i = 0; i < m_points.size(); ++i) {
            Point& p = m_points[i];
            glm::vec3 n;
            if (iter == 0) p.touching = false;
            glm::vec3 was = p.pos;
            bool hit = physics.resolveSphere(p.pos, p.radius, &n, m_clearNode);
            if (p.stuck) {
                // Started inside something (an arm through a wall the body was leaning on):
                // it comes out gently, not shot out in one go.
                const float d = glm::length(p.pos - was), room = std::max(0.0f, kEaseOut * kStep - p.eased);
                if (d > room) p.pos = was + (p.pos - was) * (room / d);
                p.eased += std::min(d, room);
                if (iter == 9 && !hit) p.stuck = false;
            }
            if (hit) { p.touching = true; p.contactN = n; }
            if (hit && iter == 9) {
                // Friction: slow sliding along the surface.
                glm::vec3 v = p.pos - p.prev;
                glm::vec3 vn = n * glm::dot(v, n);
                glm::vec3 vt = v - vn;
                // Grip: lying on something not too steep and hardly sliding, it stops (real
                // friction holds a resting body still). With only the slowing-down above, a
                // body on a slope or across the edges of some stairs never quite stopped: it
                // crept downhill for ever, and woke itself up again whenever it tried to rest.
                const bool grip = n.y > 0.45f && glm::length(vt) < kGrip * kStep;
                p.prev = p.pos - ((grip ? glm::vec3(0.0f) : vt * kSlide) + (glm::dot(v, n) < 0.0f ? -vn * 0.2f : vn));
            }
        }
    }
    // No faster than before (plus a little: a limb can still swing).
    float energyBefore = 0.0f, energyNow = 0.0f;
    for (size_t i = 0; i < kPointCount && i < m_points.size(); ++i) {
        Point& p = m_points[i];
        const glm::vec3 v = p.pos - p.prev;
        const float now = glm::length(v), most = before[i] + 2.0f * kStep;
        if (now > most) p.prev = p.pos - v * (most / now);
        energyBefore += before[i] * before[i];
        energyNow += glm::length2(p.pos - p.prev);
    }
    // ...and the body as a whole never gains energy from being put right. One point may
    // speed up (a swinging arm that the shoulder stops whips its hand round), but only by
    // taking it from the rest. The "+ a little" above, given every step, used to add up:
    // a body lying in an awkward heap (head down at the bottom of some stairs, wedged in a
    // V) kept pushing itself round in slow circles for ever and never came to rest.
    if (energyNow > energyBefore + 1e-12f) {
        const float scale = std::sqrt(energyBefore / energyNow);
        for (size_t i = 0; i < kPointCount && i < m_points.size(); ++i) {
            Point& p = m_points[i];
            p.prev = p.pos - (p.pos - p.prev) * scale;
        }
    }
}

void Ragdoll::step(float h, const Physics& physics) {
    glm::vec3 g(0.0f, -m_gravity * h * h, 0.0f);
    const float drag = std::pow(0.995f, h * 60.0f);   // a touch of air drag
    for (auto& p : m_points) {
        glm::vec3 v = (p.pos - p.prev) * drag;
        p.prev = p.pos;
        p.pos += v + g;
    }
    m_time += h;
    const glm::vec3 before = bodyVelocity();
    m_pulled = false;
    muscles(h, physics);
    solve(physics);
    // (A living body: a dying one only fights for a moment, then rests where it fell.)
    if (m_pulled && m_alive) noPushingOff(before);
}

glm::vec3 Ragdoll::bodyVelocity() const {
    glm::vec3 v(0.0f);
    int n = 0;
    for (int i = 0; i < kPointCount && i < (int)m_points.size(); ++i) {
        if ((m_cut[4] && (i == Head || i == HeadTop))) continue;
        bool loose = false;
        for (int l = 0; l < 4; ++l) if (m_cut[l] && (i == kLimbTop[l] || i == kLimbTop[l] + 1)) loose = true;
        if (loose) continue;
        v += m_points[i].pos - m_points[i].prev;
        ++n;
    }
    return n ? v / (float)n : v;
}

// Muscles only bend the body: they can't make it go anywhere. In the air that's already so
// (whatever they push one way, the rest of the body is pushed back), but on the floor a
// pushing hand or knee that grips the floor turned that push back into motion: a body
// knocked over (thrown out of a crashing car, say) skated along the ground on its hands and
// knees faster and faster, flipping over and over, and never slowed down enough to get up.
// So, taken as a whole, a body touching something leaves a step no faster than it started it
// (after gravity): only slowed or turned by what it hits, and no faster along the ground than
// before (except what a slope turns its fall into).
void Ragdoll::noPushingOff(const glm::vec3& before) {
    float slope = 0.0f;
    bool touching = false;
    for (const auto& p : m_points)
        if (p.touching) { touching = true; slope = std::max(slope, std::sqrt(std::max(0.0f, 1.0f - p.contactN.y * p.contactN.y))); }
    if (!touching) return;
    const glm::vec3 now = bodyVelocity();
    glm::vec3 want = now;
    // Along the ground: no faster than before, plus what falling onto a slope turns sideways.
    const glm::vec2 hBefore(before.x, before.z), hNow(now.x, now.z);
    const float fallStopped = std::max(0.0f, std::min(now.y, 0.0f) - std::min(before.y, 0.0f));
    const float hMost = glm::length(hBefore) + fallStopped * slope;
    if (glm::length(hNow) > hMost && glm::length(hNow) > 1e-9f) {
        const glm::vec2 h = hNow * (hMost / glm::length(hNow));
        want.x = h.x; want.z = h.y;
    }
    // And no faster overall.
    const float most = glm::length(before);
    if (glm::length(want) > most && glm::length(want) > 1e-9f) want *= most / glm::length(want);
    const glm::vec3 take = now - want;
    if (glm::length2(take) < 1e-14f) return;
    for (int i = 0; i < kPointCount && i < (int)m_points.size(); ++i) {
        if ((m_cut[4] && (i == Head || i == HeadTop))) continue;
        bool loose = false;
        for (int l = 0; l < 4; ++l) if (m_cut[l] && (i == kLimbTop[l] || i == kLimbTop[l] + 1)) loose = true;
        if (!loose) m_points[i].prev += take;
    }
}

void Ragdoll::clearOf(Scene& scene, const SceneNode* model, float seconds) {
    m_clearOf = model ? model->id : 0;
    m_clearTime = seconds;
    m_clearNode = model ? scene.findById(m_clearOf) : nullptr;
}

void Ragdoll::update(float dt, Scene& scene, const Physics& physics) {
    if (!m_active) return;
    m_clearNode = nullptr;
    if (m_clearOf && (m_clearTime -= dt) > 0.0f) m_clearNode = scene.findById(m_clearOf);
    else m_clearOf = 0;
    // Small, fixed steps: a body thrown hard doesn't pass through the floor, and it
    // moves the same however fast the computer is.
    sleepCheck(dt, physics);
    if (m_fresh) {
        // Which parts of the body start inside something (the character's box is only as
        // wide as the torso, so arms often poke into a wall it stands against).
        m_fresh = false;
        for (auto& p : m_points) {
            glm::vec3 q = p.pos;
            p.stuck = physics.resolveSphere(q, p.radius * 0.9f, nullptr, m_clearNode) && glm::length(q - p.pos) > p.radius * 0.35f;
        }
    }
    if (!m_asleep) {
        m_accum += std::min(dt, 1.0f / 15.0f);
        int steps = 0;
        while (m_accum >= kStep && steps < 8) { m_accum -= kStep; step(kStep, physics); ++steps; }
        if (steps == 8) m_accum = 0.0f;
    }
    if (m_gore && m_hidden.empty()) {   // (blown to pieces: the chunks do the bleeding)
        ParticleSystem::Look tint(scene.particles(), m_look.color, m_look.amount);
        bleed(scene, dt);
        smearAll(scene, dt);
    }
    place(scene);
}

glm::vec3 Ragdoll::stumpPos(const Stump& s) const {
    return (m_points[s.a].pos + m_points[s.a2].pos) * 0.5f;
}

glm::vec3 Ragdoll::stumpDir(const Stump& s) const {
    glm::vec3 from = s.f < 0 ? center() : (m_points[s.f].pos + m_points[s.f2].pos) * 0.5f;
    glm::vec3 d = stumpPos(s) - from;
    return glm::length(d) > 1e-4f ? glm::normalize(d) : glm::vec3(0, 1, 0);
}

// Wounds bleed like a real body: while the heart still beats, the ones joined to it
// spurt with each beat (the heart slowing and weakening as they die), and every wound
// keeps dripping in between. Loose pieces just drain.
void Ragdoll::bleed(Scene& scene, float dt) {
    if (m_stumps.empty()) return;
    ParticleSystem& ps = scene.particles();
    m_heartTime += dt;
    const float pressure = std::exp(-m_heartTime / 5.0f);        // blood pressure falls as blood runs out
    const bool  beating  = pressure > 0.12f;                      // ...until the heart stops (about 10 s)
    auto velAt = [&](const Stump& s) {
        glm::vec3 now = stumpPos(s);
        glm::vec3 was = (m_points[s.a].prev + m_points[s.a2].prev) * 0.5f;
        return (now - was) / kStep;   // (prev is one small step back)
    };
    if (beating) {
        m_beat -= dt;
        if (m_beat <= 0.0f) {
            float bpm = 40.0f + 80.0f * pressure;                    // racing at first, then slower
            m_beat = 60.0f / bpm;
            for (auto& s : m_stumps)
                if (s.pumped && s.bleed > 0.0f)
                    ps.spurt(m_goreKind, stumpPos(s), stumpDir(s), velAt(s), pressure * s.bleed);
        }
    }
    m_stumpTimer += dt;
    if (m_stumpTimer > 0.12f) {
        m_stumpTimer = 0.0f;
        for (auto& s : m_stumps) {
            if (s.bleed <= 0.02f) continue;
            ps.ooze(m_goreKind, stumpPos(s) + stumpDir(s) * 0.05f, velAt(s));
            m_points[s.a].blood = 1.0f;
            m_points[s.a2].blood = 1.0f;
        }
    }
    for (auto& s : m_stumps)   // wounds slowly stop (clots; the heart stops; no blood left)
        s.bleed = std::max(0.0f, s.bleed - dt * (s.pumped ? (beating ? 0.03f : 0.12f) : 0.2f));
}

// Bloody bits of the body sliding along the floor leave smears, and bits that land
// in a pool get bloody.
void Ragdoll::smearAll(Scene& scene, float dt) {
    ParticleSystem& ps = scene.particles();
    for (auto& p : m_points) {
        if (!p.touching) continue;
        glm::vec3 at = p.pos - p.contactN * p.radius;
        if (p.blood < 0.9f) {
            float soak = ps.wetBloodAt(at, p.radius, 0.0f);
            if (soak > p.blood) p.blood = soak;
        }
        if (p.blood < 0.05f) continue;
        glm::vec3 v = (p.pos - p.prev) / kStep;
        glm::vec3 along = v - p.contactN * glm::dot(v, p.contactN);
        float speed = glm::length(along);
        if (speed < 0.3f) continue;
        p.slid += speed * dt;
        if (p.slid < 0.22f) continue;
        p.slid = 0.0f;
        ps.smear(m_goreKind, at, along, p.contactN, p.radius * 1.5f, p.blood);
        p.blood *= 0.88f;
    }
}

void Ragdoll::place(Scene& scene) {
    glm::mat3 tf = torsoFrame();
    glm::mat3 headR(1.0f);
    glm::vec3 headPos(0.0f);

    for (auto& b : m_bones) {
        SceneNode* n = scene.findById(b.id);
        if (!n) continue;
        switch (b.kind) {
            case 0:   // torso
                setNode(n, tf, center());
                break;
            case 1: { // head: up = centre -> top of the head
                glm::vec3 up = m_points[b.b].pos - m_points[b.a].pos;
                if (!m_cut[4]) b.right = tf[0];
                headR = frameFrom(up, b.right);
                b.right = headR[0];
                headPos = m_points[b.a].pos;
                setNode(n, headR, headPos);
                break;
            }
            case 2:   // limb: from the top point to the bottom point
            case 5: { // a piece of a B15 limb: rides on that line where it was
                glm::vec3 top = m_points[b.a].pos, bot = m_points[b.b].pos;
                int limb = (int)(std::find(std::begin(kLimbTop), std::end(kLimbTop), b.a) - std::begin(kLimbTop));
                if (limb < 4 && !m_cut[limb]) b.right = tf[0];
                glm::mat3 r = frameFrom(top - bot, b.right);
                b.right = r[0];
                if (b.kind == 2) { setNode(n, r, (top + bot) * 0.5f); break; }
                glm::mat4 m(r);
                m[3] = glm::vec4((top + bot) * 0.5f, 1.0f);
                m = m * b.offset;
                glm::mat3 pr(m);
                for (int i = 0; i < 3; ++i) pr[i] = glm::normalize(pr[i]);
                setNode(n, pr, glm::vec3(m[3]));
                break;
            }
            default: break;
        }
    }
    // Accessories last, once the head is placed.
    glm::mat4 headFrame(headR);
    headFrame[3] = glm::vec4(headPos, 1.0f);
    glm::mat4 bodyFrame(tf);
    bodyFrame[3] = glm::vec4(center(), 1.0f);
    for (auto& b : m_bones) {
        if (b.kind != 3 && b.kind != 4) continue;
        SceneNode* n = scene.findById(b.id);
        if (!n) continue;
        glm::mat4 m = (b.kind == 3 ? headFrame : bodyFrame) * b.offset;
        // (Inside an accessory model: in that model's space.)
        if (b.nested && n->parent) m = glm::inverse(n->parent->worldMatrix()) * m;
        glm::mat3 r(m);
        for (int i = 0; i < 3; ++i) r[i] = glm::normalize(r[i]);
        setNode(n, r, glm::vec3(m[3]));
    }
}

void Ragdoll::explode(Scene& scene, const glm::vec3& velocity, float force) {
    ParticleSystem::Look tint(scene.particles(), m_look.color, m_look.amount);
    for (auto& b : m_bones) {
        SceneNode* n = scene.findById(b.id);
        if (!n || !n->visible) continue;
        if (b.kind != 3 && n->name != "HumanoidRootPart")
            scene.particles().burst(m_goreKind, n, velocity * 0.6f, force);
        n->visible = false;
        m_hidden.push_back(n->id);
    }
    for (int i = 0; i < 5; ++i) m_cut[i] = true;   // (nothing holds together any more)
    m_asleep = false;
    for (auto& s : m_sticks) s.alive = s.limb < 0;
    m_stumps.clear();
}

void Ragdoll::unhide(Scene& scene) {
    removeCaps(scene);
    for (uint64_t id : m_hidden)
        if (SceneNode* n = scene.findById(id)) n->visible = true;
    m_hidden.clear();
}

void Ragdoll::release(Scene& scene) {
    removeCaps(scene);
    for (auto& b : m_bones)
        if (b.nested)
            if (SceneNode* n = scene.findById(b.id)) {
                n->transform.position = b.restPos;
                n->transform.rotation = b.restRot;
            }
    stop();
}

// --- Muscles ------------------------------------------------------------------------
// Like Euphoria-style "active ragdolls": the body is still floppy physics, but each
// limb has a muscle pulling it towards where the character would put it right now.

glm::vec3 Ragdoll::velocity() const {
    if (m_points.size() < kPointCount) return glm::vec3(0.0f);
    glm::vec3 v(0.0f);
    for (int i : {ShL, ShR, HipL, HipR}) v += m_points[i].pos - m_points[i].prev;
    return v * 0.25f / kStep;
}

bool Ragdoll::settled() const {
    return m_active && m_onGround >= 3 && glm::length(velocity()) < 2.5f;
}

void Ragdoll::muscles(float dt, const Physics& physics) {
    if (m_points.size() < kPointCount) return;
    // Which points are resting on something (hands, feet, back...)?
    m_onGround = 0;
    for (const auto& p : m_points)
        if (physics.solidAt(p.pos - glm::vec3(0, p.radius + 0.1f, 0))) ++m_onGround;
    m_protect = std::max(0.0f, m_protect - dt);

    // A knocked-over character keeps its strength; a dying one weakens, then goes limp.
    float strength = m_alive ? 1.0f : std::clamp(1.0f - m_time / std::max(m_throes, 1e-3f), 0.0f, 1.0f);
    if (m_held) strength = 0.2f;   // held down: floppy, just enough to keep the limbs from folding up
    if (m_alive && m_fading) strength = 0.55f;   // bleeding out: weak, and too far gone to get up
    if (strength <= 0.01f) return;
    m_pulled = true;
    if (!m_alive) strength = strength * strength * (3.0f - 2.0f * strength);   // (fades out smoothly)

    const glm::mat3 F = torsoFrame();
    const glm::mat3 toLocal = glm::transpose(F);
    const glm::vec3 vel = velocity();
    const bool airborne = m_onGround == 0;
    const bool flung = airborne && (vel.y < -2.0f || glm::length(vel) > 6.0f);
    const float t = m_time;

    // Where each limb wants to point, in the torso's frame (x right, y up to the
    // shoulders, z out of the chest). 0 left arm, 1 right arm, 2 left leg, 3 right leg.
    glm::vec3 want[4] = {{-0.3f, -0.85f, 0.4f}, {0.3f, -0.85f, 0.4f},      // arms up a little, on guard
                         {-0.12f, -1.0f, 0.15f}, {0.12f, -1.0f, 0.15f}};   // legs under the body
    float pull[4] = {1.0f, 1.0f, 1.0f, 1.0f};

    if (m_protect > 0.0f && !flung) {
        // Just hit: hands up over the face.
        want[0] = {0.3f, 0.75f, 0.6f};
        want[1] = {-0.3f, 0.75f, 0.6f};
    } else if (flung) {
        // Flying or falling: arms reach out to catch the fall, where the body is heading...
        glm::vec3 reach = glm::normalize(glm::vec3(vel.x * 0.35f, -std::max(4.0f, std::abs(vel.y)), vel.z * 0.35f));
        glm::vec3 l = toLocal * reach;
        want[0] = l + glm::vec3(-0.35f, 0.0f, 0.0f);
        want[1] = l + glm::vec3(0.35f, 0.0f, 0.0f);
        // ...and the legs scramble, one forward and one back.
        float swing = std::sin(t * 9.0f + m_phase) * 0.6f;
        want[2] = {-0.15f, -1.0f, swing};
        want[3] = {0.15f, -1.0f, -swing};
    } else if (m_held) {
        // Held down: just lying there, limbs relaxed (no pushing up off the floor).
    } else if (!airborne && m_alive && !m_fading) {
        // Down on the floor and about to get up: hands push against it, knees come in.
        glm::vec3 down = toLocal * glm::vec3(0, -1, 0);
        want[0] = down + glm::vec3(-0.4f, 0.0f, 0.3f);
        want[1] = down + glm::vec3(0.4f, 0.0f, 0.3f);
        want[2] = {-0.15f, -0.75f, 0.6f};
        want[3] = {0.15f, -0.75f, 0.6f};
    } else if (!airborne) {
        // Dying on the floor: the legs draw up and push weakly, the arms paw about...
        // (bleeding out: slowly, curling up round the wound)
        const float slow = m_fading ? 0.55f : 1.0f, size = m_fading ? 0.3f : 0.5f;
        float w = std::sin(t * 2.6f * slow + m_phase), w2 = std::sin(t * 3.4f * slow + m_phase * 1.7f);
        want[2] = {-0.12f, -0.9f, 0.25f + size * w + (m_fading ? 0.35f : 0.0f)};
        want[3] = {0.12f, -0.9f, 0.25f - size * w2 + (m_fading ? 0.35f : 0.0f)};
        want[0] = {-0.5f, -0.6f + 0.4f * w2, 0.5f};
        want[1] = {0.5f, -0.6f + 0.4f * w, 0.5f};
        // ...and one hand clutches the wound (the hand from the other side reaches across).
        if (m_hasWound) {
            int hand = m_wound.x > 0.0f ? 0 : 1;
            glm::vec3 woundAt = center() + F * m_wound;
            glm::vec3 d = woundAt - m_points[kLimbTop[hand]].pos;
            if (glm::length(d) > 1e-3f) { want[hand] = toLocal * glm::normalize(d); pull[hand] = 1.5f; }
        }
    }

    const float k = 1.0f - std::exp(-(m_alive ? 14.0f : 10.0f) * strength * dt);
    // How fast every point was going before the muscles pulled (to take back any spin they add).
    glm::vec3 before[kPointCount];
    for (int i = 0; i < kPointCount; ++i) before[i] = m_points[i].pos - m_points[i].prev;
    // Muscles only move the body's parts against each other: whatever they push one
    // way, the rest of the body gets pushed back (otherwise reaching out could fly).
    glm::vec3 moved(0.0f), sped(0.0f);
    for (int i = 0; i < 4; ++i) {
        if (m_cut[i]) continue;
        Point& top = m_points[kLimbTop[i]];
        Point& bot = m_points[kLimbTop[i] + 1];
        float len = glm::length(bot.pos - top.pos);
        glm::vec3 d = glm::length(want[i]) > 1e-4f ? glm::normalize(want[i]) : glm::vec3(0, -1, 0);
        glm::vec3 corr = (top.pos + F * d * len - bot.pos) * std::min(1.0f, k * pull[i]);
        bot.pos  += corr;
        bot.prev += corr * 0.6f;   // muscles also hold back the swing (no endless flailing)
        moved += corr;
        sped  += corr * 0.4f;
    }
    // The neck holds the head up.
    if (!m_cut[4]) {
        Point& h = m_points[Head];
        Point& top = m_points[HeadTop];
        float len = glm::length(top.pos - h.pos);
        glm::vec3 corr = (h.pos + F[1] * len - top.pos) * (k * 0.8f);
        top.pos  += corr;
        top.prev += corr * 0.6f;
        moved += corr;
        sped  += corr * 0.4f;
    }
    // The push back goes to the parts still joined to the body (not a leg lying over there).
    bool joined[kPointCount];
    int count = 0;
    for (int i = 0; i < kPointCount; ++i) {
        joined[i] = !(m_cut[4] && (i == Head || i == HeadTop));
        for (int l = 0; l < 4; ++l)
            if (m_cut[l] && (i == kLimbTop[l] || i == kLimbTop[l] + 1)) joined[i] = false;
        count += joined[i];
    }
    const float n = (float)std::max(count, 1);
    for (int i = 0; i < kPointCount; ++i) {
        if (!joined[i]) continue;
        m_points[i].pos  -= moved / n;
        m_points[i].prev -= moved / n - sped / n;
    }
    // ...and the same for turning: muscles can't spin the body round. Pulling a limb one
    // way turns the rest of the body a little the other way, so taken together it doesn't
    // start (or keep) turning. Without this, every pull added a little spin that nothing
    // took away: a body lying face down on the floor, pushing to get up, slowly started
    // turning, then spun round and round on its belly like a breakdancer (two turns a
    // second), and a dying one thrashed and rolled about instead of going still.
    removeSpin(before, joined);
}

// Take away whatever turning the body as a whole picked up since `before` (each point's
// speed then), round its middle, among the `joined` points.
void Ragdoll::removeSpin(const glm::vec3* before, const bool* joined) {
    glm::vec3 mid(0.0f);
    int count = 0;
    for (int i = 0; i < kPointCount; ++i) if (joined[i]) { mid += m_points[i].pos; ++count; }
    if (count < 3) return;
    mid /= (float)count;
    glm::vec3 spin(0.0f);   // angular momentum gained (every point weighs the same)
    glm::mat3 inertia(0.0f);
    for (int i = 0; i < kPointCount; ++i) {
        if (!joined[i]) continue;
        const glm::vec3 r = m_points[i].pos - mid;
        const glm::vec3 dv = (m_points[i].pos - m_points[i].prev) - before[i];
        spin += glm::cross(r, dv);
        inertia += glm::mat3(glm::dot(r, r)) - glm::outerProduct(r, r);
    }
    if (std::abs(glm::determinant(inertia)) < 1e-8f) return;
    const glm::vec3 w = glm::inverse(inertia) * spin;
    for (int i = 0; i < kPointCount; ++i)
        if (joined[i]) m_points[i].prev += glm::cross(w, m_points[i].pos - mid);
}

// Joints only bend the ways a body can, and limbs can't pass through the torso.
void Ragdoll::jointLimits() {
    if (m_points.size() < kPointCount) return;
    const glm::mat3 F = torsoFrame();
    const glm::mat3 toLocal = glm::transpose(F);
    const glm::vec3 c = center();
    const float halfW = glm::length(m_points[ShR].pos - m_points[ShL].pos) * 0.5f;
    const float halfH = glm::length((m_points[ShL].pos + m_points[ShR].pos) - (m_points[HipL].pos + m_points[HipR].pos)) * 0.25f;
    const glm::vec3 half(halfW, halfH, 0.5f);
    for (int i = 0; i < 4; ++i) {
        if (m_cut[i]) continue;
        Point& top = m_points[kLimbTop[i]];
        Point& bot = m_points[kLimbTop[i] + 1];
        if (i >= 2) {
            // Hips: a leg can't swing up past the waist, far behind, or across the other leg.
            glm::vec3 d = bot.pos - top.pos;
            float len = glm::length(d);
            if (len > 1e-4f) {
                glm::vec3 l = toLocal * (d / len), lim = l;
                lim.y = std::min(lim.y, 0.35f);
                lim.z = std::max(lim.z, -0.55f);
                lim.x = i == 2 ? std::clamp(lim.x, -0.75f, 0.15f) : std::clamp(lim.x, -0.15f, 0.75f);
                if (lim != l && glm::length(lim) > 1e-4f) {
                    const glm::vec3 to = top.pos + F * glm::normalize(lim) * len;
                    bot.prev += (to - bot.pos) * 0.8f;   // (a stop, not a kick: the joint doesn't spring back)
                    bot.pos = to;
                }
            }
        }
        // Out of the torso, the shortest way.
        glm::vec3 l = toLocal * (bot.pos - c);
        glm::vec3 pen = half + glm::vec3(bot.radius * 0.8f) - glm::abs(l);
        if (pen.x > 0.0f && pen.y > 0.0f && pen.z > 0.0f) {
            int ax = pen.x < pen.y ? (pen.x < pen.z ? 0 : 2) : (pen.y < pen.z ? 1 : 2);
            glm::vec3 push(0.0f);
            push[ax] = (l[ax] >= 0.0f ? 1.0f : -1.0f) * pen[ax];
            bot.pos += F * push;
            bot.prev += F * push * 0.8f;   // (same: pushed out of the body, not thrown out of it)
        }
    }
}

void Ragdoll::setBleeding(const glm::vec3& wound) {
    if (!m_active || m_points.size() < kPointCount) return;
    m_fading = true;
    m_hasWound = true;
    m_wound = glm::transpose(torsoFrame()) * (wound - center());
    // (Clutching a wound on the arm you'd clutch with: the other hand does it.)
    if (glm::length(m_wound) > 1.6f) m_wound *= 1.6f / glm::length(m_wound);
}

// Dead bodies come to rest and stay there. Once the throes are over and it has hardly moved
// for a moment, the body stops being simulated (it can't creep, jitter or twitch any more);
// if what it lies on goes away (a floor deleted, a car driving off), it wakes up and falls.
void Ragdoll::sleepCheck(float dt, const Physics& physics) {
    if (m_points.size() < kPointCount) return;
    if (m_alive) { m_asleep = false; m_still = 0.0f; return; }
    if (m_asleep) {
        if ((m_wakeCheck -= dt) > 0.0f) return;
        m_wakeCheck = 0.25f;
        int n = 0;
        for (const auto& p : m_points)
            if (physics.solidAt(p.pos - glm::vec3(0, p.radius + 0.12f, 0))) ++n;
        if (n + 2 < m_sleepGround || n == 0) {   // the ground went away under it
            m_asleep = false;
            m_still = 0.0f;
            for (auto& p : m_points) p.prev = p.pos;
        }
        return;
    }
    if (m_time < m_throes + 0.3f || m_onGround < 3) { m_still = 0.0f; return; }
    float fastest = 0.0f;
    for (const auto& p : m_points) fastest = std::max(fastest, glm::length(p.pos - p.prev) / kStep);
    m_still = fastest < 0.9f ? m_still + dt : 0.0f;
    // Nearly still: help it settle (soak up the last little rocking), then stop.
    if (m_still > 0.0f)
        for (auto& p : m_points) p.prev = glm::mix(p.prev, p.pos, std::min(1.0f, dt * 6.0f));
    if (m_still > 0.45f) {
        m_asleep = true;
        m_wakeCheck = 0.25f;
        m_sleepGround = 0;
        for (const auto& p : m_points)
            if (physics.solidAt(p.pos - glm::vec3(0, p.radius + 0.12f, 0))) ++m_sleepGround;
        for (auto& p : m_points) p.prev = p.pos;
    }
}
