#include "Physics.h"
#include "ConvexShapes.h"
#include "../core/Scratch.h"
#include "Scene.h"
#include "SceneNode.h"
#include "Player.h"

#include <algorithm>
#include <cstring>
#include <chrono>
#include <cmath>

namespace {

void localBounds(PrimitiveType type, glm::vec3& bmin, glm::vec3& bmax) {
    if (type == PrimitiveType::Plane) {
        bmin = {-0.5f, -0.02f, -0.5f};
        bmax = { 0.5f,  0.02f,  0.5f};
    } else {
        bmin = {-0.5f, -0.5f, -0.5f};
        bmax = { 0.5f,  0.5f,  0.5f};
    }
}

// Slab-method ray/AABB. Returns the nearest non-negative hit distance.
bool rayAABB(const glm::vec3& ro, const glm::vec3& rd,
             const glm::vec3& bmin, const glm::vec3& bmax, float& tHit) {
    float t0 = -1e30f, t1 = 1e30f;
    for (int i = 0; i < 3; ++i) {
        if (std::abs(rd[i]) < 1e-8f) {
            if (ro[i] < bmin[i] || ro[i] > bmax[i]) return false;
        } else {
            float inv = 1.0f / rd[i];
            float ta = (bmin[i] - ro[i]) * inv;
            float tb = (bmax[i] - ro[i]) * inv;
            if (ta > tb) std::swap(ta, tb);
            t0 = std::max(t0, ta);
            t1 = std::min(t1, tb);
            if (t0 > t1) return false;
        }
    }
    tHit = (t0 >= 0.0f) ? t0 : t1;
    return tHit >= 0.0f;
}

// Could the line through `ro` along `rd` (both ways, any length) pass through the box?
// Only a quick "no" for parts far off the ray: the box is grown a little first, so a
// part the exact test would hit is never turned away by rounding.
bool lineNearBox(const glm::vec3& ro, const glm::vec3& rd, const AABB& box) {
    const glm::vec3 pad = (box.max - box.min) * 1e-3f + glm::vec3(1e-3f);
    const glm::vec3 lo = box.min - pad, hi = box.max + pad;
    if (!(lo.x <= hi.x && lo.y <= hi.y && lo.z <= hi.z)) return true;   // (not a number: let the full test decide)
    float t0 = -INFINITY, t1 = INFINITY;
    for (int i = 0; i < 3; ++i) {
        if (rd[i] == 0.0f) {
            if (ro[i] < lo[i] || ro[i] > hi[i]) return false;
            continue;
        }
        float ta = (lo[i] - ro[i]) / rd[i], tb = (hi[i] - ro[i]) / rd[i];
        if (ta > tb) std::swap(ta, tb);
        t0 = std::max(t0, ta);
        t1 = std::min(t1, tb);
    }
    return !(t0 > t1);
}

// Round parts are round: a ray against a Ball (radius 0.5) or a Cylinder (radius 0.5
// across X and Z, 1 long along Y) in the part's own -0.5..0.5 space. Without this they
// were hit like the box round them: bullets hit the empty corners next to a ball, and a
// raycast onto a log stopped in mid-air beside it.
bool rayRound(PrimitiveType type, const glm::vec3& ro, const glm::vec3& rd, float& tHit) {
    float best = 1e30f;
    auto take = [&](float t) { if (t >= 0.0f && t < best) best = t; };
    if (type == PrimitiveType::Sphere) {
        const float a = glm::dot(rd, rd), b = glm::dot(ro, rd), c = glm::dot(ro, ro) - 0.25f;
        const float disc = b * b - a * c;
        if (a < 1e-12f || disc < 0.0f) return false;
        const float sq = std::sqrt(disc);
        take((-b - sq) / a);
        if (best > 1e29f) take((-b + sq) / a);   // (starting inside: where it comes out)
    } else {
        // The round side...
        const float a = rd.x * rd.x + rd.z * rd.z, b = ro.x * rd.x + ro.z * rd.z, c = ro.x * ro.x + ro.z * ro.z - 0.25f;
        if (a > 1e-12f) {
            const float disc = b * b - a * c;
            if (disc >= 0.0f) {
                const float sq = std::sqrt(disc);
                for (float t : {(-b - sq) / a, (-b + sq) / a})
                    if (std::abs(ro.y + rd.y * t) <= 0.5f) take(t);
            }
        }
        // ...and the flat ends.
        if (std::abs(rd.y) > 1e-12f)
            for (float y : {-0.5f, 0.5f}) {
                const float t = (y - ro.y) / rd.y;
                const float x = ro.x + rd.x * t, z = ro.z + rd.z * t;
                if (x * x + z * z <= 0.25f) take(t);
            }
    }
    if (best > 1e29f) return false;
    tHit = best;
    return true;
}

bool isRound(const SceneNode* n) {
    return n->primitiveType == PrimitiveType::Sphere || n->primitiveType == PrimitiveType::Cylinder;
}

// A ball of radius r (centre `local`, in a part's own frame with half-sizes `half`) against
// a round part: where it should be to just touch it (true if it was touching or inside)
// and which way out is. Balls and cylinders like RigidBodies sees them: a ball as big as
// its average half-size (stretched ones: an egg), a cylinder round across X and Z.
bool pushOutRound(PrimitiveType type, const glm::vec3& half, glm::vec3& local, float r, glm::vec3& nl) {
    if (type == PrimitiveType::Sphere) {
        const glm::vec3 q = local / glm::max(half, glm::vec3(1e-4f));
        const float len = glm::length(q);
        if (len < 1e-5f) { nl = {0, 1, 0}; local = {0, half.y + r, 0}; return true; }
        const glm::vec3 surface = local / len;                     // the shell, straight out from the middle
        const float out = (len - 1.0f) * glm::length(surface);     // how far outside it (negative: inside)
        if (out >= r) return false;
        nl = glm::normalize(local / glm::max(half * half, glm::vec3(1e-8f)));   // square to the shell
        local += nl * (r - out);
        return true;
    }
    const float R = (half.x + half.z) * 0.5f, H = half.y;
    glm::vec2 rad(local.x, local.z);
    const float rl = glm::length(rad);
    const glm::vec2 dir = rl > 1e-6f ? rad / rl : glm::vec2(1.0f, 0.0f);
    if (rl <= R && std::abs(local.y) <= H) {
        // Inside: out through the side or an end, whichever is nearer.
        const float side = R - rl, end = H - std::abs(local.y);
        if (side < end) { nl = {dir.x, 0.0f, dir.y}; local += nl * (side + r); }
        else { nl = {0.0f, local.y >= 0.0f ? 1.0f : -1.0f, 0.0f}; local.y = nl.y * (H + r); }
        return true;
    }
    const glm::vec2 cr = rl > R ? dir * R : rad;
    const glm::vec3 closest(cr.x, std::clamp(local.y, -H, H), cr.y);
    const glm::vec3 d = local - closest;
    const float dist = glm::length(d);
    if (dist >= r || dist < 1e-7f) return false;
    nl = d / dist;
    local = closest + nl * r;
    return true;
}

bool insideRound(PrimitiveType type, const glm::vec3& half, const glm::vec3& local) {
    if (type == PrimitiveType::Sphere) return glm::length(local / glm::max(half, glm::vec3(1e-4f))) < 1.0f;
    const float R = (half.x + half.z) * 0.5f;
    return std::abs(local.y) < half.y && local.x * local.x + local.z * local.z < R * R;
}

} // namespace

AABB Physics::worldBounds(const SceneNode* node) { return boundsAt(node->primitiveType, node->worldMatrix()); }

AABB Physics::boundsAt(PrimitiveType type, const glm::mat4& m) {
    glm::vec3 bmin, bmax;
    localBounds(type, bmin, bmax);
    AABB box{glm::vec3(1e30f), glm::vec3(-1e30f)};
    for (int i = 0; i < 8; ++i) {
        glm::vec3 c{(i & 1) ? bmax.x : bmin.x, (i & 2) ? bmax.y : bmin.y, (i & 4) ? bmax.z : bmin.z};
        glm::vec3 w = glm::vec3(m * glm::vec4(c, 1.0f));
        box.min = glm::min(box.min, w);
        box.max = glm::max(box.max, w);
    }
    return box;
}

SceneNode* Physics::raycast(Scene& scene, const glm::vec3& ro, const glm::vec3& rd,
                            float* distance, const SceneNode* ignore) {
    return raycastIf(scene, ro, rd, distance, [ignore](const SceneNode* n) { return n != ignore; });
}

SceneNode* Physics::raycastIf(Scene& scene, const glm::vec3& ro, const glm::vec3& rd, float* distance,
                              const std::function<bool(const SceneNode*)>& counts) {
    SceneNode* hit = nullptr;
    float dist = 1e30f;
    raycastManyIf(scene, ro, &rd, 1, &hit, &dist, counts);
    if (distance) *distance = dist;
    return hit;
}

void Physics::raycastManyIf(Scene& scene, const glm::vec3& ro, const glm::vec3* dirs, int count,
                            SceneNode** hits, float* distances,
                            const std::function<bool(const SceneNode*)>& counts) {
    for (int r = 0; r < count; ++r) { hits[r] = nullptr; distances[r] = 1e30f; }
    if (count <= 0) return;
    // Each entry: an object and its parent's world matrix (worked out on the way down, so
    // nothing walks back up through the parents: with a big game that was most of the cost).
    struct Todo { SceneNode* node; glm::mat4 parentWorld; };
    Scratch<Todo> todo;   // (a list kept for reuse: rays are cast many times a frame)
    std::vector<Todo>& stack = *todo;
    if (SceneNode* root = scene.root()) stack.push_back({root, root->parent ? root->parentFrame() : glm::mat4(1.0f)});
    while (!stack.empty()) {
        const Todo here = stack.back();
        stack.pop_back();
        SceneNode* node = here.node;
        if (!node->shown() || !counts(node)) continue;
        if (node->isViewportFrame()) continue;   // (its parts are only a picture)
        const glm::mat4 world = node->parent ? node->worldMatrixUnder(here.parentWorld) : node->worldMatrix();
        for (auto& c : node->children) stack.push_back({c.get(), world});
        if (!node->isPart() || node->internal) continue;

        const AABB box = boundsAt(node->primitiveType, world);
        glm::mat4 inv;
        bool inverted = false;
        glm::vec3 bmin, bmax;
        localBounds(node->primitiveType, bmin, bmax);
        std::shared_ptr<const Hull> hull;
        bool hullLooked = false;
        for (int r = 0; r < count; ++r) {
            const glm::vec3& rd = dirs[r];
            // Nowhere near the line of the ray: skip the costly inverse (most parts of a big game).
            if (!lineNearBox(ro, rd, box)) continue;
            if (!inverted) { inv = glm::inverse(world); inverted = true; }
            glm::vec3 lro   = glm::vec3(inv * glm::vec4(ro, 1.0f));
            glm::vec3 lrd   = glm::vec3(inv * glm::vec4(rd, 0.0f));

            float tLocal;
            bool hitIt = rayAABB(lro, lrd, bmin, bmax, tLocal) && (!isRound(node) || rayRound(node->primitiveType, lro, lrd, tLocal));
            if (hitIt && node->primitiveType == PrimitiveType::Mesh) {   // a mesh: its real shape (ConvexShapes.h)
                if (!hullLooked) { hull = Hulls::of(node); hullLooked = true; }
                if (hull) hitIt = hull->ray(lro, lrd, tLocal);
            }
            if (hitIt) {
                // Compare in world space so objects of different scales are fair.
                glm::vec3 hit = glm::vec3(world * glm::vec4(lro + lrd * tLocal, 1.0f));
                float d = glm::dot(hit - ro, rd);
                if (d > 0.0f && d < distances[r]) { distances[r] = d; hits[r] = node; }
            }
        }
    }
    // The terrain (hills sculpted in Studio).
    const Terrain& terrain = scene.terrain();
    if (!terrain.empty() && counts(scene.terrainNode())) {
        for (int r = 0; r < count; ++r) {
            const glm::vec3& rd = dirs[r];
            const float len = glm::length(rd);
            float t;
            if (len > 1e-9f && terrain.raycast(ro, rd / len, std::min(distances[r] * len, 1e5f), t)) {
                float d = glm::dot(rd / len * t, rd);
                if (d > 0.0f && d < distances[r]) { distances[r] = d; hits[r] = scene.terrainNode(); }
            }
        }
    }
}

namespace {
bool isRotated(const glm::mat4& m) {
    for (int i = 0; i < 3; ++i) {
        glm::vec3 c = glm::vec3(m[i]);
        float len = glm::length(c);
        if (len < 1e-6f) continue;
        c /= len;
        float mx = std::max(std::abs(c.x), std::max(std::abs(c.y), std::abs(c.z)));
        if (mx < 0.9995f) return true;
    }
    return false;
}
} // namespace

OBB Physics::worldOBB(const SceneNode* node) { return obbAt(node->primitiveType, node->worldMatrix()); }

OBB Physics::obbAt(PrimitiveType type, const glm::mat4& m) {
    glm::vec3 bmin, bmax;
    localBounds(type, bmin, bmax);
    OBB o;
    o.center = glm::vec3(m * glm::vec4((bmin + bmax) * 0.5f, 1.0f));
    for (int i = 0; i < 3; ++i) {
        glm::vec3 col = glm::vec3(m[i]);
        float len = glm::length(col);
        o.axis[i] = len > 1e-8f ? col / len : glm::vec3(i == 0, i == 1, i == 2);
        o.half[i] = len * (bmax[i] - bmin[i]) * 0.5f;
    }
    return o;
}

bool Physics::obbOverlap(const OBB& a, const OBB& b, glm::vec3& normal, float& depth) {
    glm::vec3 axes[15];
    int n = 0;
    for (int i = 0; i < 3; ++i) axes[n++] = a.axis[i];
    for (int i = 0; i < 3; ++i) axes[n++] = b.axis[i];
    int faceAxes = n;
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) {
            glm::vec3 c = glm::cross(a.axis[i], b.axis[j]);
            float l = glm::length(c);
            if (l > 1e-3f) axes[n++] = c / l;
        }
    glm::vec3 d = b.center - a.center;
    depth = 1e30f;
    for (int k = 0; k < n; ++k) {
        const glm::vec3& L = axes[k];
        float ra = 0.0f, rb = 0.0f;
        for (int i = 0; i < 3; ++i) {
            ra += a.half[i] * std::abs(glm::dot(a.axis[i], L));
            rb += b.half[i] * std::abs(glm::dot(b.axis[i], L));
        }
        float proj = glm::dot(d, L);
        float overlap = ra + rb - std::abs(proj);
        if (overlap <= 0.0f) return false;
        // Prefer face directions a little: they give steadier pushes than edges.
        float score = k < faceAxes ? overlap : overlap * 1.05f;
        if (score < depth) {
            depth = overlap;
            normal = proj > 0.0f ? -L : L;
        }
    }
    return true;
}

glm::vec3 Physics::bodyOf(const SceneNode* root) {
    glm::vec3 body = classicBody();
    if (!root) return body;
    if (const Attribute* a = root->findAttribute(kBodyBox); a && a->type == Attribute::Vector3)
        body = glm::clamp(glm::vec3(a->v.x * 0.5f, a->v.y, a->v.z * 0.5f), glm::vec3(0.05f), glm::vec3(100.0f));
    return body * BodyScale::of(root).body();
}

OBB Physics::charOBB(const glm::vec3& f, float yaw, const glm::vec3& body) {
    OBB o;
    o.center = f + glm::vec3(0.0f, body.y * 0.5f, 0.0f);
    o.half = {body.x, body.y * 0.5f, body.z};
    const float a = glm::radians(yaw);
    o.axis[0] = {std::cos(a), 0.0f, -std::sin(a)};   // the shoulders' direction
    o.axis[2] = {std::sin(a), 0.0f, std::cos(a)};    // facing
    return o;
}

std::vector<Physics::Shove> Physics::shoves(const glm::vec3& feet, float yaw, float charMass, int group, const glm::vec3& body) const {
    std::vector<Shove> out;
    OBB me = charOBB(feet, yaw, body);
    me.half += glm::vec3(0.06f);
    AABB mine = bounds(me);
    for (const auto& c : m_colliders) {
        if (!c.dynamic || !c.solid || !m_groups.collides(group, c.group) || !mine.overlaps(c.box)) continue;
        glm::vec3 n; float d;
        if (!obbOverlap(me, c.rotated ? c.obb : OBB::fromAABB(c.box), n, d)) continue;
        float approach = glm::dot(c.node->velocity, n);   // how fast it's coming at us
        if (approach < 1.0f) continue;
        glm::vec3 size = c.box.max - c.box.min;
        float density = densityOf(c.node);
        float mass = density * size.x * size.y * size.z;
        out.push_back({n, approach * mass / (mass + charMass)});
    }
    return out;
}

float Physics::densityOf(const SceneNode* n) {
    if (n->density >= 0.0f) return std::max(0.01f, n->density);
    return materialPhysics(n->material).density;
}
float Physics::frictionOf(const SceneNode* n) { return n->friction >= 0.0f ? n->friction : materialPhysics(n->material).friction; }
float Physics::elasticityOf(const SceneNode* n) { return n->elasticity >= 0.0f ? n->elasticity : materialPhysics(n->material).elasticity; }

AABB Physics::bounds(const OBB& o) {
    glm::vec3 e(0.0f);
    for (int i = 0; i < 3; ++i) e += glm::abs(o.axis[i]) * o.half[i];
    return {o.center - e, o.center + e};
}

AABB Physics::characterBox(const glm::vec3& f, const glm::vec3& body) {
    const float w = std::max(body.x, body.z);
    return {{f.x - w, f.y, f.z - w}, {f.x + w, f.y + body.y, f.z + w}};
}

void Physics::reset() {
    m_colliders.clear();
    m_terrain = nullptr;
    m_bodies.clear();
    m_touching.clear();
}

const std::string& Physics::characterGroup(const SceneNode* root) {
    static const std::string kDefault = CollisionGroups::kDefault;
    if (!root) return kDefault;
    for (const char* name : {"HumanoidRootPart", "Torso", "UpperTorso"})
        if (const SceneNode* p = root->findChild(name); p && p->isPart()) return p->collisionGroup;
    return root->isPart() ? root->collisionGroup : kDefault;
}

static_assert(sizeof(Transform) == 3 * sizeof(glm::vec3), "GatherMemo::local copies a Transform");

void Physics::gather(Scene& scene) {
    m_colliders.clear();
    m_terrain = scene.terrain().empty() ? nullptr : &scene.terrain();
    if (m_groups != scene.world().collisionGroups) m_groups = scene.world().collisionGroups;
    const bool groups = !m_groups.onlyDefault();
    uint64_t hash = 1469598103934665603ull;
    // Manual walk so whole subtrees (hidden models, the character) can be skipped.
    // Each entry: an object, its parent's world matrix and whether a loose (unanchored) part
    // is above it, all worked out on the way down: with tens of thousands of parts, walking
    // back up through the parents for each one took most of the step.
    struct Todo { SceneNode* node; glm::mat4 parentWorld; bool looseAbove; };
    Scratch<Todo> todo;   // (kept for reuse: this runs every frame)
    std::vector<Todo>& stack = *todo;
    if (SceneNode* root = scene.root()) stack.push_back({root, glm::mat4(1.0f), false});
    if (m_memoScene != &scene) { m_memo.clear(); m_memoScene = &scene; }
    size_t memoAt = 0;
    while (!stack.empty()) {
        const Todo here = stack.back();
        stack.pop_back();
        SceneNode* n = here.node;
        if (!n->visible || n->isViewportFrame()) continue;   // (a ViewportFrame's parts are only a picture)
        if (scene.isCharacterRoot(n->id)) continue;           // (the character: none of it is walked)
        // Most objects are exactly where they were last frame: then the world matrix, box
        // and turned box from last time are used again (the same inputs give the very same
        // numbers), instead of working them out for every part of a big game each frame.
        const bool part = n->isPart() && !n->internal;
        const size_t slot = memoAt++;
        const bool memoable = n->parent && !n->bone;
        if (slot >= m_memo.size()) m_memo.resize(slot + 1);
        GatherMemo& mem = m_memo[slot];
        const bool same = memoable && mem.node == n && mem.part == part && mem.type == n->primitiveType &&
                          std::memcmp(mem.local, &n->transform, sizeof(Transform)) == 0 &&
                          std::memcmp(&mem.parentWorld, &here.parentWorld, sizeof(glm::mat4)) == 0;
        if (!same) {
            mem.node = memoable ? n : nullptr;
            mem.part = part;
            mem.type = n->primitiveType;
            std::memcpy(mem.local, &n->transform, sizeof(Transform));
            mem.parentWorld = here.parentWorld;
            mem.world = n->parent ? n->worldMatrixUnder(here.parentWorld) : n->worldMatrix();
            if (part) {
                mem.rotated = isRotated(mem.world);
                mem.box = boundsAt(n->primitiveType, mem.world);
                mem.obb = mem.rotated || n->primitiveType == PrimitiveType::Mesh || isRound(n) ? obbAt(n->primitiveType, mem.world) : OBB{};
            }
        }
        const glm::mat4& m = mem.world;
        if (part)
        {
            bool rot = mem.rotated;
            std::shared_ptr<const Hull> hull = n->primitiveType == PrimitiveType::Mesh ? Hulls::of(n) : nullptr;
            if (hull) rot = true;   // (so everything goes through the exact test)
            m_colliders.push_back({n, mem.box, n->canCollide,
                                   !n->anchored && !here.looseAbove, rot,
                                   rot || isRound(n) ? mem.obb : OBB{}, groups ? m_groups.slotOf(n->collisionGroup) : 0,
                                   std::move(hull)});
            m_colliders.back().carried = here.looseAbove || !n->anchored;
            const Collider& c = m_colliders.back();
            if (c.solid && !c.dynamic) {   // the navmesh only cares about these
                auto mix = [&](float f) { uint32_t u; std::memcpy(&u, &f, 4); hash = (hash ^ u) * 1099511628211ull; };
                mix(c.box.min.x); mix(c.box.min.y); mix(c.box.min.z); mix(c.box.max.x); mix(c.box.max.y); mix(c.box.max.z);
                hash = (hash ^ n->id) * 1099511628211ull;
            }
        }
        const bool loose = here.looseAbove || (n->isPart() && !n->anchored);
        for (auto& c : n->children) stack.push_back({c.get(), m, loose});
    }
    if (m_memo.size() > memoAt) m_memo.resize(memoAt);
    if (m_terrain) hash = (hash ^ m_terrain->version()) * 1099511628211ull;   // (reshaping the terrain rebakes it too)
    m_staticHash = hash;
    m_gathered = &scene;
    m_gatheredEdits = SceneNode::treeEdits();
    m_gatheredStill = std::none_of(m_colliders.begin(), m_colliders.end(), [](const Collider& c) { return c.dynamic; });

    // Characters as solid bodies, so players (and NPCs) bump into each other
    // instead of walking through. Only the character movement uses these.
    m_bodies.clear();
    if (!scene.world().playerCollisions) return;
    auto addBody = [&](SceneNode* root) {
        if (!root || !root->visible) return;
        OBB o = charOBB(root->transform.position, root->transform.rotation.y, bodyOf(root));
        m_bodies.push_back({root, bounds(o), true, false, true, o, groups ? groupOf(root) : 0});
    };
    if (Player* p = scene.player(); p && !p->isDead()) addBody(p->root());
    for (const RemoteCharacter& rc : scene.remotes())
        if (rc.alive) addBody(scene.findById(rc.rootId));
}

bool Physics::gatheredFor(const Scene& scene) const {
    return m_gathered == &scene && m_gatheredEdits == SceneNode::treeEdits();
}

namespace {
Convex boxConvex(const OBB& o) {
    Convex c;
    c.center = o.center;
    c.axes = glm::mat3(o.axis[0], o.axis[1], o.axis[2]);
    c.half = o.half;
    return c;
}
} // namespace

bool Physics::overlaps(const OBB& box, const Collider& c, glm::vec3& normal, float& depth) {
    if (!c.hull) return obbOverlap(box, c.rotated ? c.obb : OBB::fromAABB(c.box), normal, depth);
    Convex h = boxConvex(c.obb);
    h.kind = Convex::HullShape;
    h.hull = c.hull.get();
    return ConvexMath::penetrate(boxConvex(box), h, normal, depth) && depth > 1e-5f;
}

bool Physics::blocked(const AABB& box) const {
    float ground;
    if (m_terrain && m_terrain->highestUnder(box.min.x, box.min.z, box.max.x, box.max.z, ground) && ground > box.min.y + 0.01f)
        return true;
    OBB ob = OBB::fromAABB(box);
    for (const auto& c : m_colliders) {
        if (!c.solid || !box.overlaps(c.box)) continue;
        if (!c.rotated) return true;
        glm::vec3 n; float d;
        if (overlaps(ob, c, n, d)) return true;
    }
    return false;
}

float Physics::pushUp(const AABB& box) const {
    float push = 0.0f;
    float h = box.max.y - box.min.y;
    float ground;
    if (m_terrain && m_terrain->highestUnder(box.min.x, box.min.z, box.max.x, box.max.z, ground)) {
        float d = ground - box.min.y;
        if (d > 0.0f && d <= h + 0.05f) push = std::max(push, d);
    }
    OBB ob = OBB::fromAABB(box);
    for (const auto& c : m_colliders) {
        if (!c.solid || !box.overlaps(c.box)) continue;
        if (c.rotated) {
            glm::vec3 n; float d;
            if (overlaps(ob, c, n, d) && n.y > 0.4f) push = std::max(push, std::min(d / n.y, h + 0.05f));
            continue;
        }
        float d = c.box.max.y - box.min.y;
        if (d > 0.0f && d <= h + 0.05f) push = std::max(push, d);
    }
    return push;
}

bool Physics::solidAt(const glm::vec3& p) const {
    if (m_terrain && m_terrain->solidAt(p)) return true;
    for (const auto& c : m_colliders) {
        if (!(c.solid && p.x > c.box.min.x && p.x < c.box.max.x && p.y > c.box.min.y &&
              p.y < c.box.max.y && p.z > c.box.min.z && p.z < c.box.max.z))
            continue;
        if (isRound(c.node)) {
            const OBB& o = c.obb;   // (always filled in for round parts: a log turned 90 degrees too)
            const glm::vec3 d = p - o.center;
            if (insideRound(c.node->primitiveType, o.half, {glm::dot(d, o.axis[0]), glm::dot(d, o.axis[1]), glm::dot(d, o.axis[2])}))
                return true;
            continue;
        }
        if (!c.rotated) return true;
        if (c.hull) {   // a mesh: its real shape
            Convex h = boxConvex(c.obb);
            h.kind = Convex::HullShape;
            h.hull = c.hull.get();
            if (h.contains(p, 0.0f)) return true;
            continue;
        }
        glm::vec3 d = p - c.obb.center;
        bool inside = true;
        for (int i = 0; i < 3; ++i)
            if (std::abs(glm::dot(d, c.obb.axis[i])) > c.obb.half[i]) inside = false;
        if (inside) return true;
    }
    return false;
}

bool Physics::resolveSphere(glm::vec3& c, float r, glm::vec3* normal, const SceneNode* ignore) const {
    bool hit = false;
    float ground;
    if (m_terrain && m_terrain->heightAt(c.x, c.z, ground)) {
        // Close enough to a flat-ish plane under the ball.
        const glm::vec3 n = m_terrain->normalAt(c.x, c.z);
        const float dist = (c.y - ground) * n.y;
        if (dist < r) {
            c += n * (r - dist);
            if (normal) *normal = n;
            hit = true;
        }
    }
    for (const auto& col : m_colliders) {
        if (!col.solid) continue;
        if (ignore && col.node && ignore->isAncestorOf(col.node)) continue;
        if (isRound(col.node)) {
            // Balls and cylinders: round, not the box round them (a body lying on a ball
            // rested on thin air at the box's corners).
            if (c.x < col.box.min.x - r || c.x > col.box.max.x + r || c.y < col.box.min.y - r ||
                c.y > col.box.max.y + r || c.z < col.box.min.z - r || c.z > col.box.max.z + r)
                continue;
            const OBB& o = col.obb;
            const glm::vec3 rel = c - o.center;
            glm::vec3 local(glm::dot(rel, o.axis[0]), glm::dot(rel, o.axis[1]), glm::dot(rel, o.axis[2])), nl;
            if (!pushOutRound(col.node->primitiveType, o.half, local, r, nl)) continue;
            c = o.center + o.axis[0] * local.x + o.axis[1] * local.y + o.axis[2] * local.z;
            if (normal) *normal = o.axis[0] * nl.x + o.axis[1] * nl.y + o.axis[2] * nl.z;
            hit = true;
            continue;
        }
        if (col.hull) {   // a mesh: its real shape
            if (c.x < col.box.min.x - r || c.x > col.box.max.x + r || c.y < col.box.min.y - r ||
                c.y > col.box.max.y + r || c.z < col.box.min.z - r || c.z > col.box.max.z + r)
                continue;
            Convex ball;
            ball.kind = Convex::Ball;
            ball.center = c;
            ball.radius = r;
            Convex h = boxConvex(col.obb);
            h.kind = Convex::HullShape;
            h.hull = col.hull.get();
            glm::vec3 n; float d;
            if (!ConvexMath::penetrate(ball, h, n, d)) continue;
            c += n * d;
            if (normal) *normal = n;
            hit = true;
            continue;
        }
        if (col.rotated) {
            // Work in the box's own coordinates.
            const OBB& o = col.obb;
            glm::vec3 rel = c - o.center;
            glm::vec3 local(glm::dot(rel, o.axis[0]), glm::dot(rel, o.axis[1]), glm::dot(rel, o.axis[2]));
            glm::vec3 cl = glm::clamp(local, -o.half, o.half);
            glm::vec3 dl = local - cl;
            float dist2 = glm::dot(dl, dl);
            if (dist2 > r * r) continue;
            glm::vec3 nl;
            if (dist2 > 1e-10f) {
                float dist = std::sqrt(dist2);
                nl = dl / dist;
                local = cl + nl * r;
            } else {
                glm::vec3 room = o.half - glm::abs(local);
                int ax = room.x < room.y ? (room.x < room.z ? 0 : 2) : (room.y < room.z ? 1 : 2);
                nl = glm::vec3(0.0f);
                nl[ax] = local[ax] >= 0.0f ? 1.0f : -1.0f;
                local[ax] = nl[ax] * (o.half[ax] + r);
            }
            glm::vec3 n = o.axis[0] * nl.x + o.axis[1] * nl.y + o.axis[2] * nl.z;
            c = o.center + o.axis[0] * local.x + o.axis[1] * local.y + o.axis[2] * local.z;
            if (normal) *normal = n;
            hit = true;
            continue;
        }
        glm::vec3 closest = glm::clamp(c, col.box.min, col.box.max);
        glm::vec3 d = c - closest;
        float dist2 = glm::dot(d, d);
        if (dist2 > r * r) continue;
        glm::vec3 n;
        if (dist2 > 1e-10f) {
            float dist = std::sqrt(dist2);
            n = d / dist;
            c += n * (r - dist);
        } else {
            // Centre is inside the box: leave through the nearest face.
            glm::vec3 toMin = c - col.box.min, toMax = col.box.max - c;
            float best = toMax.y; n = {0, 1, 0};
            if (toMin.y < best) { best = toMin.y; n = {0, -1, 0}; }
            if (toMax.x < best) { best = toMax.x; n = {1, 0, 0}; }
            if (toMin.x < best) { best = toMin.x; n = {-1, 0, 0}; }
            if (toMax.z < best) { best = toMax.z; n = {0, 0, 1}; }
            if (toMin.z < best) { best = toMin.z; n = {0, 0, -1}; }
            c += n * (best + r);
        }
        if (normal) *normal = n;
        hit = true;
    }
    return hit;
}

// The character is a box shaped like the classic B6 body (as wide as the torso,
// half as deep, feet to the top of the head) that turns with the character.
// Every solid part is tested against it with the separating-axis test, so it
// fits through gaps sideways, brushes past corners and stands on ramps.
Physics::MoveResult Physics::moveCharacter(const glm::vec3& feet, const glm::vec3& delta,
                                           bool wasGrounded, float yaw, uint64_t self, int group,
                                           const Footing& foot) const {
    MoveResult r;
    glm::vec3 pos = feet;
    // Parts, then the other characters' bodies (never our own); only the ones our
    // collision group bumps into. The terrain is in the Default group.
    // Numbered in that order: the parts first, then the bodies. (nullptr = not solid to us)
    const size_t partCount = m_colliders.size(), total = partCount + m_bodies.size();
    auto solid = [&](size_t i) -> const Collider* {
        if (i < partCount) {
            const Collider& c = m_colliders[i];
            return c.solid && m_groups.collides(group, c.group) ? &c : nullptr;
        }
        const Collider& c = m_bodies[i - partCount];
        return c.node->id != self && m_groups.collides(group, c.group) ? &c : nullptr;
    };
    // A big game has thousands of parts, nearly all far away. The ones near this move
    // (where it starts and ends, plus room to step up, slide along and drop down) are
    // picked out once, in the same order; while the body stays inside that space only
    // they are looked at. Should it get pushed out of it, everything is looked at again
    // from where it got to, so the result is the same as checking every part.
    const float stepRoom = std::max(0.4f, foot.stepHeight);
    AABB around = bounds(charOBB(feet, yaw));
    {
        const AABB to = bounds(charOBB(feet + delta, yaw));
        around = AABB{glm::min(around.min, to.min), glm::max(around.max, to.max)}.inflated(1.0f + 2.0f * stepRoom);
    }
    static thread_local std::vector<uint32_t> nearby;
    nearby.clear();
    for (size_t i = 0; i < total; ++i)
        if (const Collider* c = solid(i); c && c->box.overlaps(around)) nearby.push_back((uint32_t)i);
    const std::vector<uint32_t>& near = nearby;
    auto within = [&](const AABB& b) {
        return b.min.x >= around.min.x && b.min.y >= around.min.y && b.min.z >= around.min.z &&
               b.max.x <= around.max.x && b.max.y <= around.max.y && b.max.z <= around.max.z;
    };
    // Every solid that a body box `mine` could touch, in order, until `f` says stop.
    auto each = [&](const AABB& mine, auto&& f) {
        if (within(mine)) {
            for (uint32_t i : near) if (!f(*solid(i))) return;
            return;
        }
        for (size_t i = 0; i < total; ++i)
            if (const Collider* c = solid(i); c && !f(*c)) return;
    };
    const bool useTerrain = m_terrain && m_groups.collides(group, 0);
    auto fits = [&](const glm::vec3& p) {
        OBB me = charOBB(p, yaw, foot.body);
        AABB mine = bounds(me);
        bool ok = true;
        each(mine, [&](const Collider& c) {
            if (!mine.overlaps(c.box)) return true;
            glm::vec3 n; float d;
            if (overlaps(me, c, n, d)) { ok = false; return false; }
            return true;
        });
        return ok;
    };

    const float minY = std::clamp(foot.minGroundY, 0.0f, 1.0f);
    // Could the character stand here: is there a walkable surface right under its feet?
    auto standable = [&](const glm::vec3& p) {
        OBB me = charOBB(p - glm::vec3(0.0f, 0.04f, 0.0f), yaw, foot.body);
        AABB mine = bounds(me);
        bool found = false;
        each(mine, [&](const Collider& c) {
            if (!mine.overlaps(c.box)) return true;
            glm::vec3 n; float d;
            if (overlaps(me, c, n, d) && n.y > minY) { found = true; return false; }
            return true;
        });
        return found;
    };
    // The legs pass through whatever we walked into: if it's lower than the step height
    // (and flat enough on top to stand on), the body rides up onto it, like a Roblox
    // Humanoid floating HipHeight over a stair. `to` = the lowest height that fits.
    auto climb = [&](float& to) {
        const float H = foot.stepHeight;
        if (H <= 0.0f) return false;
        float lo = pos.y, hi = -1e30f;
        for (int i = 1; i <= 12; ++i) {
            const float y = pos.y + H * (float)i / 12.0f;
            if (fits({pos.x, y, pos.z})) { hi = y; break; }
            lo = y;
        }
        if (hi < -1e29f) return false;
        for (int i = 0; i < 6; ++i) {
            const float m = (lo + hi) * 0.5f;
            if (fits({pos.x, m, pos.z})) hi = m; else lo = m;
        }
        if (!standable({pos.x, hi, pos.z})) return false;
        to = hi;
        return true;
    };

    // Push the body out of everything solid it's inside. `stepUp`: walking into
    // something low (a stair, a curb) climbs on top of it instead of stopping.
    auto resolve = [&](bool stepUp, bool falling) {
        for (int iter = 0; iter < 4; ++iter) {
            bool any = false;
            auto push = [&](const Collider& c) {
                OBB me = charOBB(pos, yaw, foot.body);
                if (!bounds(me).overlaps(c.box)) return;
                glm::vec3 n; float d;
                if (!overlaps(me, c, n, d)) return;
                any = true;
                if (stepUp && n.y <= minY && n.y >= -minY) {   // a wall... or just a step?
                    float to;
                    if (climb(to)) {
                        r.stepped += to - pos.y;
                        pos.y = to;
                        if (!wasGrounded) { r.grounded = true; r.groundId = c.node->id; }
                        return;
                    }
                }
                if (n.y > minY) {                        // something to stand on
                    pos.y += std::min(d / n.y, 1.0f);
                    r.grounded = true;
                    r.groundId = c.node->id;
                } else if (n.y < -minY) {                // bumped our head
                    pos += n * d;
                    r.hitCeiling = true;
                } else {                                  // a wall: slide along it
                    glm::vec3 h(n.x, 0.0f, n.z);
                    float l = glm::length(h);
                    if (l > 1e-4f) pos += h / l * std::min(d / l, 1.0f);
                    if (c.dynamic && !falling) r.pushed.push_back({c.node, -h / std::max(l, 1e-4f)});
                }
            };
            // The nearby parts in order; pushed out of their space, every part from there on.
            auto restFrom = [&](size_t from) {
                for (size_t i = from; i < total; ++i) if (const Collider* c = solid(i)) push(*c);
            };
            size_t next = 0;   // (the first part not yet looked at)
            bool spilled = false;
            for (uint32_t i : near) {
                if (!within(bounds(charOBB(pos, yaw)))) { restFrom(next); spilled = true; break; }
                push(*solid(i));
                next = (size_t)i + 1;
            }
            if (!spilled && !within(bounds(charOBB(pos, yaw)))) restFrom(next);
            if (!any) break;
        }
    };

    // Something moved into us (a door, a pusher, turning around next to a wall).
    resolve(false, false);

    // The terrain under us: climb gentle slopes, stop at cliffs.
    auto onTerrain = [&](const glm::vec3& before) {
        float g;
        if (!useTerrain || !terrainGround(pos, yaw, foot.body, g) || g <= pos.y) return;
        const glm::vec3 n = m_terrain->normalAt(pos.x, pos.z);
        if (n.y < 0.6f && g - before.y > 0.05f) {   // too steep to walk up (over about 53 degrees)
            pos.x = before.x;
            pos.z = before.z;
            if (terrainGround(pos, yaw, foot.body, g) && g > pos.y) pos.y = g;
            return;
        }
        pos.y = g;
        r.grounded = true;
        r.groundId = 0;
    };
    onTerrain(pos);

    // Walk, in small steps so fast movement can't pass through thin walls.
    glm::vec2 h(delta.x, delta.z);
    int steps = std::max(1, (int)std::ceil(glm::length(h) / 0.2f));
    for (int s = 0; s < steps; ++s) {
        const glm::vec3 before = pos;
        pos.x += h.x / steps;
        pos.z += h.y / steps;
        resolve(true, false);
        if (useTerrain) onTerrain(before);
    }

    // Fall / jump, in small steps too: with Roblox-strength gravity a long fall
    // moves several units a frame, which could skip right through a thin floor.
    bool wasGround = r.grounded;
    r.grounded = false;
    {
        const int vsteps = std::max(1, (int)std::ceil(std::abs(delta.y) / 0.4f));
        for (int s = 0; s < vsteps; ++s) {
            pos.y += delta.y / vsteps;
            resolve(false, true);
            if ((delta.y < 0.0f && r.grounded) || (delta.y > 0.0f && r.hitCeiling)) break;   // landed / bumped our head
        }
    }
    if (useTerrain) {
        float g;
        if (terrainGround(pos, yaw, foot.body, g) && g >= pos.y) { pos.y = g; r.grounded = true; r.groundId = 0; }
    }
    if (delta.y > 0.0f && r.grounded && !wasGround) r.grounded = false;   // brushing a ledge on the way up isn't landing
    if (wasGround && delta.y <= 0.0f) r.grounded = true;

    // Stick to the ground when walking down slopes and steps (instead of
    // flying off every little edge).
    if (wasGrounded && delta.y <= 0.0f && !r.grounded) {
        // (as far down as we could step up: walking down stairs follows them)
        const float reach = std::max(0.4f, foot.stepHeight);
        glm::vec3 probe = pos - glm::vec3(0.0f, reach, 0.0f);
        OBB me = charOBB(probe, yaw, foot.body);
        float bestY = -1e30f;
        uint64_t bestId = 0;
        each(bounds(me), [&](const Collider& c) {
            glm::vec3 n; float d;
            if (!bounds(me).overlaps(c.box) || !overlaps(me, c, n, d) || n.y <= minY) return true;
            float y = probe.y + d / n.y;
            if (y <= pos.y + 0.01f && y > bestY) { bestY = y; bestId = c.node->id; }
            return true;
        });
        float g;
        if (useTerrain && terrainGround(pos, yaw, foot.body, g) && g <= pos.y + 0.01f && g >= pos.y - std::max(0.6f, reach) && g > bestY) { bestY = g; bestId = 0; }
        if (bestY > -1e29f) {
            r.dropped += pos.y - bestY;
            pos.y = bestY;
            r.grounded = true;
            r.groundId = bestId;
        }
    }

    r.position = pos;
    return r;
}

bool Physics::terrainGround(const glm::vec3& feet, float yaw, const glm::vec3& body, float& y) const {
    if (!m_terrain) return false;
    AABB b = bounds(charOBB(feet, yaw, body));
    // (a little smaller than the body, so brushing past a hill doesn't climb it)
    const float in = std::min(0.15f, std::min(body.x, body.z) * 0.6f);
    return m_terrain->highestUnder(b.min.x + in, b.min.z + in, b.max.x - in, b.max.z - in, y);
}

// stepParts (rigid bodies + constraints) lives in RigidBodies.cpp.

void Physics::collectTouches(Scene& scene, std::vector<TouchEvent>& out, std::vector<TouchEvent>* ended) {
    // Every touch found goes in a list (in the order found, maybe twice); afterwards
    // it's sorted into this frame's set, and the new ones are reported in that order.
    // (Flat lists kept from frame to frame: no memory asked for once they're big enough.)
    std::vector<std::pair<uint64_t, uint64_t>>& found = m_touchFound;
    found.clear();
    auto report = [&](uint64_t part, uint64_t pairKey, uint64_t /*other: the same as pairKey*/) {
        found.push_back({part, pairKey});
    };

    // Character vs parts (every part, even non-collidable ones like coins). Like
    // Roblox, each body part that really touches something fires Touched on its
    // own: the arm that brushes the wall, the leg on the button, the head that
    // bumps the ceiling. Both sides hear about it (part.Touched and limb.Touched).
    Player* player = scene.player();
    SceneNode* charRoot = player ? player->root() : nullptr;
    if (charRoot && !player->isDead()) {
        AABB body = characterBox(player->position(), bodyOf(charRoot)).inflated(1.2f);   // everything the limbs could reach
        static thread_local std::vector<std::pair<SceneNode*, OBB>> limbs;
        limbs.clear();
        for (auto& ch : charRoot->children) {
            if (!ch->isPart() || ch->internal) continue;
            OBB o = worldOBB(ch.get());
            o.half += glm::vec3(0.05f);   // resting on something counts as touching it
            limbs.push_back({ch.get(), o});
        }
        for (const auto& c : m_colliders) {
            if (!body.overlaps(c.box)) continue;
            OBB other = c.rotated ? c.obb : OBB::fromAABB(c.box);
            for (auto& [limb, o] : limbs) {
                if (!bounds(o).overlaps(c.box)) continue;
                glm::vec3 nrm; float depth;
                if (!obbOverlap(o, other, nrm, depth)) continue;
                report(c.node->id, limb->id, limb->id);
                report(limb->id, c.node->id, c.node->id);
            }
        }
    }

    // The tool in each character's hand vs everything it swings through (a sword's
    // Handle.Touched fires on what it hits; the thing hit gets Touched too). That's
    // yours, and (hosting) the ones held by people who joined.
    static thread_local std::vector<SceneNode*> held, stack;
    held.clear();
    if (charRoot && !player->isDead())
        if (SceneNode* tool = player->equippedTool()) held.push_back(tool);
    for (const RemoteCharacter& rc : scene.remotes())
        if (rc.alive)
            if (SceneNode* tool = Player::heldTool(scene.findById(rc.rootId))) held.push_back(tool);
    for (SceneNode* tool : held) {
        stack.clear();
        stack.push_back(tool);
        while (!stack.empty()) {
            SceneNode* p = stack.back(); stack.pop_back();
            for (auto& ch : p->children) stack.push_back(ch.get());
            if (!p->isPart()) continue;
            AABB box = worldBounds(p).inflated(0.02f);
            for (const auto& c : m_colliders) {
                if (!box.overlaps(c.box)) continue;
                report(p->id, c.node->id, c.node->id);
                report(c.node->id, p->id, p->id);
            }
        }
    }

    // Unanchored parts vs everything they bump into.
    for (size_t i = 0; i < m_colliders.size(); ++i) {
        if (!m_colliders[i].dynamic) continue;
        AABB a = m_colliders[i].box.inflated(0.02f);
        for (size_t j = 0; j < m_colliders.size(); ++j) {
            if (i == j || !a.overlaps(m_colliders[j].box)) continue;
            uint64_t idA = m_colliders[i].node->id, idB = m_colliders[j].node->id;
            report(idA, idB, idB);
            report(idB, idA, idA);
        }
    }

    // Fast unanchored parts (bullets, thrown things) can move further in one frame than
    // they are long, and jump right past a thin wall or a character without ever
    // overlapping it. Check the path they took since last frame too. (Only movement their
    // speed explains: a script teleporting a part doesn't touch everything on the way.)
    {
        IdMap<glm::vec3>& centers = m_centers;
        centers.clear();
        for (size_t i = 0; i < m_colliders.size(); ++i) {
            const Collider& ci = m_colliders[i];
            if (!ci.dynamic) continue;
            const glm::vec3 c = (ci.box.min + ci.box.max) * 0.5f;
            const glm::vec3 half = (ci.box.max - ci.box.min) * 0.5f;
            centers.set(ci.node->id, c);
            const glm::vec3* was = m_lastCenter.find(ci.node->id);
            if (!was) continue;
            const glm::vec3 from = *was, d = c - from;
            const float dist = glm::length(d), speed = glm::length(ci.node->velocity);
            if (dist <= std::min(half.x, std::min(half.y, half.z)) || dist > speed * 0.25f + 0.5f) continue;
            for (size_t j = 0; j < m_colliders.size(); ++j) {
                if (i == j) continue;
                const AABB big{m_colliders[j].box.min - half, m_colliders[j].box.max + half};
                // The segment from -> c against the box (slab test).
                float t0 = 0.0f, t1 = 1.0f;
                bool hit = true;
                for (int k = 0; k < 3 && hit; ++k) {
                    if (std::fabs(d[k]) < 1e-6f) { hit = from[k] >= big.min[k] && from[k] <= big.max[k]; continue; }
                    float a = (big.min[k] - from[k]) / d[k], b = (big.max[k] - from[k]) / d[k];
                    if (a > b) std::swap(a, b);
                    t0 = std::max(t0, a); t1 = std::min(t1, b);
                    hit = t0 <= t1;
                }
                if (!hit) continue;
                const uint64_t idA = ci.node->id, idB = m_colliders[j].node->id;
                report(idA, idB, idB);
                report(idB, idA, idA);
            }
        }
        m_lastCenter.swap(centers);
    }

    std::vector<std::pair<uint64_t, uint64_t>>& now = m_touchingNow;
    now.assign(found.begin(), found.end());
    std::sort(now.begin(), now.end());
    now.erase(std::unique(now.begin(), now.end()), now.end());
    // New touches (not touching last frame), each once, in the order they were found.
    m_touchSent.assign(now.size(), 0);
    for (const auto& key : found) {
        const size_t at = (size_t)(std::lower_bound(now.begin(), now.end(), key) - now.begin());
        if (m_touchSent[at]) continue;
        m_touchSent[at] = 1;
        if (!std::binary_search(m_touching.begin(), m_touching.end(), key)) out.push_back({key.first, key.second});
    }
    if (ended)
        for (const auto& key : m_touching)
            if (!std::binary_search(now.begin(), now.end(), key)) ended->push_back({key.first, key.second});
    m_touching.swap(now);
}

std::vector<uint64_t> Physics::touching(uint64_t part) const {
    std::vector<uint64_t> out;
    for (auto it = std::lower_bound(m_touching.begin(), m_touching.end(), std::make_pair(part, (uint64_t)0));
         it != m_touching.end() && it->first == part; ++it)
        out.push_back(it->second);
    return out;
}

const NavMesh& Physics::navMesh() const {
    using namespace std::chrono;
    const double now = duration<double>(steady_clock::now().time_since_epoch()).count();
    // Rebuilt when the anchored parts changed - but not more than about once a second,
    // so moving platforms don't make every path search rebake the whole world.
    if (!m_nav.baked() || (m_navHash != m_staticHash && now - m_navTime > 1.0)) rebakeNavMesh();
    return m_nav;
}

void Physics::rebakeNavMesh() const {
    using namespace std::chrono;
    m_nav.bake(*this, m_navSettings);
    m_navHash = m_staticHash;
    m_navTime = duration<double>(steady_clock::now().time_since_epoch()).count();
}
