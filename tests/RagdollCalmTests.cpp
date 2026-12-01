// Ragdolls that behave, and hats that stay on (the "Steady Bodies" update).
//  * A dead body that lands wedged in a gap, across a step or in a corner doesn't
//    spaz out or get thrown: no part of it ever goes much faster than the fall, and it
//    comes to rest.
//  * A knocked-over (alive) body lying on the floor is calm: it doesn't jitter or creep
//    while it waits to get up.
//  * A body lying on a ball or a log rests on the ball / log, not on the corners of an
//    invisible box round it (round parts collide round; bullets hit them round too).
//  * Hats stay on the head while the body tumbles: classic hats, Studio accessories,
//    accessories that are one Part, and parts nested deeper inside an accessory.
//  * A body bundle with a bigger or taller head: hats and accessories sit on that head,
//    not floating where the normal head would be (or sunk into it).
//
//   RagdollCalmTests
#include "core/Log.h"
#include "renderer/Mesh.h"
#include "renderer/MeshLibrary.h"
#include "scene/Animation.h"
#include "scene/Physics.h"
#include "scene/Player.h"
#include "scene/Ragdoll.h"
#include "scene/Scene.h"
#include "scene/SceneNode.h"
#include "scene/Serializer.h"

#include <cstdio>
#include <cstdlib>
#include <functional>
#include <iostream>
#include <string>

namespace {
int failures = 0;
void check(bool ok, const std::string& what) {
    std::cout << (ok ? "ok    " : "FAIL  ") << what << "\n";
    if (!ok) ++failures;
}
std::string num(float v) { char b[32]; std::snprintf(b, sizeof(b), "%.2f", v); return b; }

SceneNode* addPart(Scene& scene, const std::string& name, glm::vec3 at, glm::vec3 size,
                   PrimitiveType shape = PrimitiveType::Cube, glm::vec3 rot = glm::vec3(0.0f)) {
    SceneNode* p = scene.addNode(name, shape, MeshLibrary::get(shape));
    p->transform.position = at;
    p->transform.scale = size;
    p->transform.rotation = rot;
    p->anchored = true;
    return p;
}

glm::vec3 worldPos(const SceneNode* n) { return glm::vec3(n->worldMatrix()[3]); }

// A character (the real rig) standing at `feet`, turned `yaw` degrees, tipped `tip` degrees forwards.
SceneNode* character(Scene& s, glm::vec3 feet, float yaw = 0.0f, float tip = 0.0f) {
    SceneNode* r = Player::buildRig(s, "Dummy", feet);
    r->transform.rotation = {tip, yaw, 0.0f};
    return r;
}

struct Run { float fastest = 0.0f, fastestLate = 0.0f, drift = 0.0f; bool asleep = false; };

// Run a ragdoll for `seconds`, tracking how fast its parts move (studs / second).
Run simulate(Scene& s, Physics& phys, Ragdoll& rd, SceneNode* body, float seconds, float lateFrom) {
    Run out;
    std::vector<std::pair<SceneNode*, glm::vec3>> last;
    for (auto& c : body->children) if (c->isPart()) last.push_back({c.get(), worldPos(c.get())});
    glm::vec3 restAt(0.0f);
    const float dt = 1.0f / 60.0f;
    for (int i = 0; i < (int)(seconds * 60.0f); ++i) {
        const float t = i * dt;
        rd.update(dt, s, phys);
        float most = 0.0f;
        std::string who;
        for (auto& [n, was] : last) {
            const glm::vec3 now = worldPos(n);
            if (glm::length(now - was) / dt > most) { most = glm::length(now - was) / dt; who = n->name; }
            was = now;
        }
        if (std::getenv("RAGDOLL_FRAME") && i % std::max(1, std::atoi(std::getenv("RAGDOLL_FRAME"))) == 0) {
            const glm::mat3 f = rd.bodyFrame();
            std::cout << "        t " << num(t) << " up " << num(f[1].x) << "," << num(f[1].y) << "," << num(f[1].z)
                      << " front " << num(f[2].x) << "," << num(f[2].y) << "," << num(f[2].z) << " c " << num(rd.center().x) << "," << num(rd.center().y) << "," << num(rd.center().z) << "\n";
        }
        if (i == 0) continue;   // (the first frame only lines the parts up on the skeleton)
        if (std::getenv("RAGDOLL_TRACE") && most > std::atof(std::getenv("RAGDOLL_TRACE"))) std::cout << "        t " << num(t) << " speed " << num(most) << " " << who << "\n";
        out.fastest = std::max(out.fastest, most);
        if (t >= lateFrom) {
            out.fastestLate = std::max(out.fastestLate, most);
            if (restAt == glm::vec3(0.0f)) restAt = rd.center();
        }
    }
    out.drift = glm::length(rd.center() - restAt);
    out.asleep = rd.asleep();
    return out;
}

// Distance from the hat to the head and how much it changed while tumbling.
struct Follow { float worst = 0.0f; };
} // namespace

int main() {
    Mesh::headless = true;

    // --- 1. Dead bodies that land in awkward places ---------------------------------
    struct Case { const char* what; std::function<void(Scene&)> build; glm::vec3 feet; float yaw, tip; glm::vec3 vel; };
    const std::vector<Case> cases = {
        {"wedged in a narrow gap between two walls", [](Scene& s) {
             addPart(s, "Floor", {0, -0.5f, 0}, {60, 1, 60});
             addPart(s, "WallA", {-1.1f, 2.0f, 0}, {1, 4, 8});
             addPart(s, "WallB", {1.1f, 2.0f, 0}, {1, 4, 8});
         }, {0, 1.0f, 0}, 0.0f, 70.0f, {0, -10, 0}},
        {"falling across the edge of a step", [](Scene& s) {
             addPart(s, "Floor", {0, -0.5f, 0}, {60, 1, 60});
             addPart(s, "Step", {0, 0.75f, 1.5f}, {6, 1.5f, 3});
         }, {0, 1.6f, 0.2f}, 0.0f, 80.0f, {0, -6, 2}},
        {"thrown into a corner", [](Scene& s) {
             addPart(s, "Floor", {0, -0.5f, 0}, {60, 1, 60});
             addPart(s, "WallX", {2.5f, 3, 0}, {1, 6, 10});
             addPart(s, "WallZ", {0, 3, 2.5f}, {10, 6, 1});
         }, {1.2f, 1.0f, 1.2f}, 45.0f, 60.0f, {18, 4, 18}},
        {"dropped into a V between two tilted slabs", [](Scene& s) {
             addPart(s, "Floor", {0, -0.5f, 0}, {60, 1, 60});
             addPart(s, "SlabA", {-1.2f, 1.0f, 0}, {3, 0.4f, 6}, PrimitiveType::Cube, {0, 0, -40});
             addPart(s, "SlabB", {1.2f, 1.0f, 0}, {3, 0.4f, 6}, PrimitiveType::Cube, {0, 0, 40});
         }, {0, 2.0f, 0}, 0.0f, 85.0f, {0, -8, 0}},
        {"sliding down stairs", [](Scene& s) {
             addPart(s, "Floor", {0, -0.5f, 0}, {60, 1, 60});
             for (int i = 0; i < 6; ++i) addPart(s, "Stair", {0, 0.2f * (i + 1), -0.8f * i}, {4, 0.4f * (i + 1), 0.8f});
         }, {0, 3.0f, -4.0f}, 180.0f, 70.0f, {0, -2, 6}},
    };
    for (const Case& c : cases) {
        Scene s;
        c.build(s);
        SceneNode* body = character(s, c.feet, c.yaw, c.tip);
        Physics phys;
        phys.gather(s);
        Ragdoll rd;
        rd.start(s, body, c.vel, glm::vec3(0.0f), 0.0f);
        const Run r = simulate(s, phys, rd, body, 8.0f, 3.0f);
        const float fall = glm::length(c.vel) + 25.0f;
        std::cout << "      (" << c.what << ": fastest " << num(r.fastest) << ", after 3 s " << num(r.fastestLate)
                  << ", crept " << num(r.drift) << ", asleep " << r.asleep << ")\n";
        check(r.fastest < fall, std::string("dead body ") + c.what + ": never thrown about");
        check(r.fastestLate < 3.0f && r.drift < 0.3f, std::string("dead body ") + c.what + ": comes to rest");
    }

    // --- 2. Knocked over (alive) and lying on the floor -----------------------------
    {
        Scene s;
        addPart(s, "Floor", {0, -0.5f, 0}, {60, 1, 60});
        SceneNode* body = character(s, {0, 0.3f, 0}, 0.0f, 85.0f);
        Physics phys;
        phys.gather(s);
        Ragdoll rd;
        rd.start(s, body, {0, -2, 0}, {0, 0, 0}, 0.0f, true);
        const Run r = simulate(s, phys, rd, body, 6.0f, 2.5f);
        std::cout << "      (knocked over: fastest " << num(r.fastest) << ", after 2.5 s " << num(r.fastestLate)
                  << ", crept " << num(r.drift) << ", settled " << rd.settled() << ")\n";
        check(r.fastest < 20.0f, "knocked over: the muscles don't throw the body about");
        check(rd.settled() && r.fastestLate < 4.0f && r.drift < 0.5f, "knocked over: lies calmly until it gets up");
    }

    // --- 2b. Round parts collide (and get hit) round ---------------------------------
    {
        Scene s;
        addPart(s, "Floor", {0, -0.5f, 0}, {60, 1, 60});
        SceneNode* ball = addPart(s, "Ball", {0, 2.0f, 0}, {4, 4, 4}, PrimitiveType::Sphere);
        SceneNode* log = addPart(s, "Log", {10, 1.0f, 0}, {2, 6, 2}, PrimitiveType::Cylinder, {0, 0, 90});
        Physics phys;
        phys.gather(s);
        // A point just off the ball's corner (inside its box, well outside the ball) is free.
        glm::vec3 corner(1.7f, 3.7f, 1.7f);
        check(!phys.solidAt(corner) && !phys.resolveSphere(corner, 0.2f), "the empty corner of a ball's box is empty");
        glm::vec3 onTop(0.0f, 4.1f, 0.0f), side(10.0f, 1.0f, 1.05f);
        check(phys.resolveSphere(onTop, 0.2f) && std::abs(onTop.y - 4.2f) < 1e-3f, "something on top of a ball rests on the ball");
        check(phys.resolveSphere(side, 0.2f) && std::abs(side.z - 1.2f) < 1e-3f, "a lying log is round across");
        float d = 0.0f;
        SceneNode* hit = Physics::raycast(s, {1.8f, 10.0f, 1.8f}, {0, -1, 0}, &d);
        check(hit != ball, "a shot past the edge of a ball misses it (it used to hit the box corner)");
        hit = Physics::raycast(s, {0.0f, 10.0f, 0.0f}, {0, -1, 0}, &d);
        check(hit == ball && std::abs(d - 6.0f) < 1e-3f, "a shot at the top of a ball hits the ball's surface");
        hit = Physics::raycast(s, {10.0f, 10.0f, 0.9f}, {0, -1, 0}, &d);
        check(hit == log && std::abs(d - (10.0f - (1.0f + std::sqrt(1.0f - 0.81f)))) < 1e-3f, "...and the curve of a log");
        (void)log;

        // A dead body dropped onto the ball ends up lying on it or slid off, never resting
        // on thin air at the box's corners.
        SceneNode* body = character(s, {0.6f, 4.2f, 0}, 0.0f, 80.0f);
        Ragdoll rd;
        rd.start(s, body, {0, -2, 0}, glm::vec3(0.0f), 0.0f);
        simulate(s, phys, rd, body, 5.0f, 4.0f);
        float floating = 0.0f;   // the biggest gap between a body part and anything under it
        for (auto& c : body->children) {
            if (!c->isPart() || c->name == "HumanoidRootPart") continue;
            const glm::vec3 at = worldPos(c.get());
            float down = 0.0f;
            Physics::raycastIf(s, at, {0, -1, 0}, &down, [&](const SceneNode* n) { return !body->isAncestorOf(n) && n != body; });
            floating = std::max(floating, down);
        }
        std::cout << "      (lying on a ball: biggest gap under a body part " << num(floating) << ")\n";
        check(floating < 1.2f, "a body that falls on a ball lies on it, not on air");
    }

    // --- 3. Hats stay on the head while the body tumbles ----------------------------
    // An accessory file (what the catalog hands out) holding `node`.
    auto accessoryFile = [](const SceneNode& node) {
        return std::string("{\"format\":\"gbaccessory\",\"node\":") + Serializer::nodeToString(node) + "}";
    };
    auto wear = [&](Scene& s, SceneNode* rig, const std::string& kind, const SceneNode& node) {
        auto n = Player::accessoryFrom(accessoryFile(node));
        if (!n) return (SceneNode*)nullptr;
        n->name = "Accessory (" + kind + ")";
        SceneNode* worn = rig->addChild(std::move(n));
        SceneNode* head = rig->findChild("Head");
        Player::fitWorn(rig, "head", Player::standardPlace("Head"), head->transform,
                        [worn](const SceneNode* p) { return worn->isAncestorOf(p); });
        return worn;
    };
    const float headTop = Player::standardPlace("Head").position.y + Player::standardPlace("Head").scale.y * 0.5f;
    {
        Scene s;
        addPart(s, "Floor", {0, -0.5f, 0}, {60, 1, 60});
        SceneNode* body = character(s, {0, 0.5f, 0}, 30.0f, 40.0f);
        Player::applyHat(s, body, HatStyle::TopHat);
        // A Studio accessory with a group inside it (a feather on a band)...
        Scene shop;
        SceneNode* model = shop.addNode("Feathered Cap", PrimitiveType::Cube, nullptr);
        model->kind = NodeKind::Model;
        SceneNode* band = addPart(shop, "Band", {0, headTop + 0.05f, 0}, {0.8f, 0.1f, 0.8f});
        shop.reparent(band, model);
        SceneNode* group = shop.addNode("Feather", PrimitiveType::Cube, nullptr);
        group->kind = NodeKind::Model;
        shop.reparent(group, model);
        SceneNode* quill = addPart(shop, "Quill", {0.3f, headTop + 0.4f, 0}, {0.05f, 0.6f, 0.05f});
        shop.reparent(quill, group);
        wear(s, body, "hat", *model);
        // ...and one that is a single Part (an imported mesh hat).
        SceneNode* glasses = addPart(shop, "Glasses", {0, headTop - 0.3f, 0.38f}, {0.6f, 0.12f, 0.1f});
        SceneNode* worn = wear(s, body, "faceacc", *glasses);
        check(worn && worn->kind == NodeKind::Model && worn->children.size() == 1, "an accessory that is one Part is worn inside a Model");

        std::vector<SceneNode*> hats;
        for (SceneNode* p : Anim::wornParts(body)) hats.push_back(p);
        check(hats.size() >= 5, "every hat piece is known as worn on the head (" + std::to_string(hats.size()) + ")");
        SceneNode* head = body->findChild("Head");
        // Where each piece is in the head's own space, before and while it tumbles.
        auto inHead = [&](SceneNode* p) { return glm::vec3(glm::inverse(head->worldMatrix()) * glm::vec4(worldPos(p), 1.0f)); };
        std::vector<glm::vec3> was;
        for (SceneNode* p : hats) was.push_back(inHead(p));
        Physics phys;
        phys.gather(s);
        Ragdoll rd;
        rd.start(s, body, {6, 2, 0}, {3, 4, 0}, 0.0f);
        float worst = 0.0f;
        for (int i = 0; i < 180; ++i) {
            rd.update(1.0f / 60.0f, s, phys);
            for (size_t k = 0; k < hats.size(); ++k) worst = std::max(worst, glm::length(inHead(hats[k]) - was[k]));
        }
        std::cout << "      (furthest a hat piece moved off its spot on the head: " << num(worst) << " head-widths)\n";
        check(worst < 0.05f, "while the body tumbles, every hat piece stays on the head");

        // Everyone else sees the deep pieces too (they're sent with the pose).
        const CharacterPose pose = Player::capturePose(body);
        bool sent = false;
        for (const auto& [name, t] : pose.parts) if (name == "Accessory (hat)/Feather/Quill") sent = true;
        check(sent, "a piece deep inside an accessory is sent to other players");
        SceneNode* q = body->findChild("Accessory (hat)")->findChild("Feather")->findChild("Quill");
        const Transform keep = q->transform;
        q->transform.position += glm::vec3(5.0f);
        Player::applyPose(body, pose);
        check(glm::length(q->transform.position - keep.position) < 1e-4f, "...and put back where it was sent");
    }

    // --- 4. A bundle head that's bigger and higher up --------------------------------
    {
        Scene s;
        SceneNode* body = character(s, {0, 0, 0});
        Player::applyHat(s, body, HatStyle::TopHat);
        Scene shop;
        SceneNode* model = shop.addNode("Beanie", PrimitiveType::Cube, nullptr);
        model->kind = NodeKind::Model;
        SceneNode* beanie = addPart(shop, "Knit", {0, headTop + 0.1f, 0}, {0.76f, 0.3f, 0.76f});
        shop.reparent(beanie, model);
        wear(s, body, "hat", *model);
        SceneNode* head = body->findChild("Head");
        auto gapAbove = [&](const char* path) {   // from the top of the head to the bottom of the piece
            SceneNode* p = body;
            std::string rest = path;
            while (p && !rest.empty()) {
                const size_t sl = rest.find('/');
                p = p->findChild(rest.substr(0, sl));
                rest = sl == std::string::npos ? "" : rest.substr(sl + 1);
            }
            const float top = head->transform.position.y + head->transform.scale.y * 0.5f;
            return p ? (p->transform.position.y - p->transform.scale.y * 0.5f) - top : 99.0f;
        };
        const float brim0 = gapAbove("Hat Brim"), knit0 = gapAbove("Accessory (hat)/Knit");
        // The bundle: a head half as big again, sitting higher (a long neck).
        Transform before = head->transform;
        head->transform.position.y += 0.4f;
        head->transform.scale *= 1.5f;
        Player::fitWorn(body, "head", before, head->transform);
        std::cout << "      (gap over the head, normal / bundle head: brim " << num(brim0) << " / " << num(gapAbove("Hat Brim"))
                  << ", beanie " << num(knit0) << " / " << num(gapAbove("Accessory (hat)/Knit")) << ")\n";
        check(std::abs(gapAbove("Hat Brim") - brim0 * 1.5f) < 0.02f, "a bigger bundle head: the top hat sits on top of it, not sunk in");
        check(std::abs(gapAbove("Accessory (hat)/Knit") - knit0 * 1.5f) < 0.02f, "...and so does a catalog beanie");
        SceneNode* brim = body->findChild("Hat Brim");
        check(std::abs(brim->transform.scale.x - 1.5f * Player::standardPlace("Head").scale.x / 0.72f) < 0.02f,
              "...grown to fit the bigger head");
        // Put on after the bundle: fitted to it straight away.
        Player::applyHat(s, body, HatStyle::Cap);
        SceneNode* cap = body->findChild("Hat");
        check(cap && std::abs(cap->transform.position.x - head->transform.position.x) < 1e-3f &&
              cap->transform.position.y > head->transform.position.y, "a hat put on after the bundle goes on the bundle's head");
        // And back to the normal head: back where it was.
        before = head->transform;
        head->transform.position.y -= 0.4f;
        head->transform.scale /= 1.5f;
        Player::fitWorn(body, "head", before, head->transform);
        check(std::abs(gapAbove("Accessory (hat)/Knit") - knit0) < 0.01f, "back to the normal head: the beanie goes back too");
    }

    return failures == 0 ? 0 : 1;
}
