// Rigid-body physics for unanchored parts, plus constraints (ropes, rods,
// springs, welds, hinges with motors, ball sockets, sliders and slide-and-spin joints).
//
// How it works, in short:
//  * every unanchored part becomes a "body" with mass, velocity and spin;
//    anchored parts are bodies that never move
//  * boxes, balls and cylinders that overlap produce contact points (cylinders are
//    really round, so wheels, barrels and logs roll)
//  * a "sequential impulse" solver nudges velocities, over and over, until
//    contacts stop pushing into each other and constraints are satisfied
//  * movers (BodyVelocity, AlignPosition...) push whole welded assemblies
//  * finally positions and rotations move by the velocities
#include "Storms.h"
#include "Physics.h"
#include "SprungWheels.h"
#include "Shatter.h"
#include "Scene.h"
#include "SceneNode.h"
#include "Water.h"
#include "Movers.h"
#include "ConvexShapes.h"
#include "../core/IdMap.h"

#include <glm/gtc/quaternion.hpp>
#include <glm/gtx/euler_angles.hpp>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <functional>
#include <set>
#include <unordered_map>

#if GB_HAS_RUST
#include <gb_rust.h>
#endif

namespace {

struct Body {
    SceneNode* node = nullptr;
    bool       dynamic = false;
    bool       sphere = false;
    bool       cylinder = false; // round around its own Y axis: radius `radius`, half as tall as 2 * half.y
    std::shared_ptr<const Hull> hull;   // a mesh part's real shape (ConvexShapes.h); null = its box
    bool       solid = true;
    int        group = 0;       // collision group slot (the terrain is Default's)
    glm::vec3  pos{0.0f};
    glm::quat  rot{1, 0, 0, 0};
    glm::vec3  half{0.5f};
    glm::vec3  scale{1.0f};
    float      radius = 0.5f;
    glm::vec3  v{0.0f}, w{0.0f};
    float      invMass = 0.0f;
    glm::vec3  invInertiaLocal{0.0f};
    float      friction = 0.5f, elasticity = 0.3f;
    float      frictionWeight = 1.0f, elasticityWeight = 1.0f;   // CustomPhysicalProperties' weights
    bool       awake = true;
    glm::vec3  aabbMin{0.0f}, aabbMax{0.0f};

    glm::mat3 R() const { return glm::mat3_cast(rot); }
    glm::mat3 invInertia() const {
        glm::mat3 r = R();
        return r * glm::mat3(glm::vec3(invInertiaLocal.x, 0, 0), glm::vec3(0, invInertiaLocal.y, 0),
                             glm::vec3(0, 0, invInertiaLocal.z)) * glm::transpose(r);
    }
    OBB obb() const {
        OBB o;
        glm::mat3 r = R();
        o.center = pos;
        o.axis[0] = r[0]; o.axis[1] = r[1]; o.axis[2] = r[2];
        o.half = half;
        return o;
    }
    glm::vec3 velocityAt(const glm::vec3& p) const { return v + glm::cross(w, p - pos); }
    glm::vec3 axisY() const { return R()[1]; }   // a cylinder's middle line
    Convex convex() const {
        Convex c;
        c.center = pos;
        c.axes = R();
        c.half = half;
        c.radius = radius;
        if (hull)          { c.kind = Convex::HullShape; c.hull = hull.get(); }
        else if (sphere)   c.kind = Convex::Ball;
        else if (cylinder) c.kind = Convex::Cylinder;
        return c;
    }
};

struct Contact {
    int a, b;               // a is pushed along +n
    glm::vec3 p, n;
    float depth;
    glm::vec3 ra, rb, t1, t2;
    float kN, kT1, kT2, bias, jn = 0, jt1 = 0, jt2 = 0, mu;
};

void applyImpulse(Body& b, const glm::vec3& r, const glm::vec3& j) {
    if (!b.dynamic) return;
    b.v += j * b.invMass;
    b.w += b.invInertia() * glm::cross(r, j);
}

float effMass(const Body& a, const Body& b, const glm::vec3& ra, const glm::vec3& rb, const glm::vec3& d) {
    float k = a.invMass + b.invMass;
    if (a.dynamic) k += glm::dot(d, glm::cross(a.invInertia() * glm::cross(ra, d), ra));
    if (b.dynamic) k += glm::dot(d, glm::cross(b.invInertia() * glm::cross(rb, d), rb));
    return k > 1e-9f ? k : 1e-9f;
}

// Contacts are found afresh every step; this names a pair of touching parts, so
// how hard their contacts pushed last step can be found again.
// The broad phase: which bodies are near enough to maybe touch. With only a few bodies
// every pair is checked; with many, each body goes into the grid cells its box covers
// and only bodies sharing a cell are checked (huge ones, like a baseplate, are checked
// with everything). Either way the candidates come out in the same order, so the
// physics does exactly the same thing, just faster with lots of parts.
struct BroadPhase {
    static constexpr float kCell = 4.0f;
    static constexpr int   kGridFrom = 48;      // fewer bodies than this: check every pair
    static constexpr long long kMostCells = 64; // a body covering more cells than this is "huge"
    std::vector<std::pair<uint64_t, int>> entries;   // (cell, body), sorted by cell
    std::vector<int> huge;
    bool grid = false;
    static uint64_t key(long long x, long long y, long long z) {
        auto c = [](long long v) { return (uint64_t)(std::clamp(v, -(1LL << 20), (1LL << 20) - 1) + (1LL << 20)); };
        return (c(x) << 42) | (c(y) << 21) | c(z);
    }
    static void span(const Body& b, long long lo[3], long long hi[3]) {
        for (int a = 0; a < 3; ++a) {
            lo[a] = (long long)std::floor(std::clamp(b.aabbMin[a], -4e6f, 4e6f) / kCell);
            hi[a] = (long long)std::floor(std::clamp(b.aabbMax[a], -4e6f, 4e6f) / kCell);
        }
    }
    void build(const std::vector<Body>& bodies) {
        grid = bodies.size() >= (size_t)kGridFrom;
        entries.clear();
        huge.clear();
        if (!grid) return;
        for (int i = 0; i < (int)bodies.size(); ++i) {
            const Body& b = bodies[(size_t)i];
            if (!b.solid) continue;
            long long lo[3], hi[3];
            span(b, lo, hi);
            const long long cells = (hi[0] - lo[0] + 1) * (hi[1] - lo[1] + 1) * (hi[2] - lo[2] + 1);
            if (cells > kMostCells || cells <= 0) { huge.push_back(i); continue; }
            for (long long x = lo[0]; x <= hi[0]; ++x)
                for (long long y = lo[1]; y <= hi[1]; ++y)
                    for (long long z = lo[2]; z <= hi[2]; ++z) entries.push_back({key(x, y, z), i});
        }
        std::sort(entries.begin(), entries.end());
    }
    // Which bodies a search has already listed. Each thread searching at once has its own.
    struct Marks {
        std::vector<int> stamp;
        int now = 0;
        void ready(size_t bodies) {
            if (stamp.size() != bodies || now > (1 << 30)) { stamp.assign(bodies, -1); now = 0; }
        }
    };
    // The bodies that might touch body i, smallest number first. `marks` is the asking
    // thread's own (ready for this many bodies): nothing shared changes, so several threads
    // can ask at once.
    void near(const std::vector<Body>& bodies, int i, std::vector<int>& out, Marks& marks) const {
        out.clear();
        if (!grid) {
            for (int k = 0; k < (int)bodies.size(); ++k) out.push_back(k);
            return;
        }
        const int stampNow = ++marks.now;
        std::vector<int>& stamp = marks.stamp;
        auto add = [&](int k) { if (stamp[(size_t)k] != stampNow) { stamp[(size_t)k] = stampNow; out.push_back(k); } };
        for (int k : huge) add(k);
        long long lo[3], hi[3];
        span(bodies[(size_t)i], lo, hi);
        const long long cells = (hi[0] - lo[0] + 1) * (hi[1] - lo[1] + 1) * (hi[2] - lo[2] + 1);
        if (cells > kMostCells || cells <= 0) {   // (itself huge: everything)
            for (int k = 0; k < (int)bodies.size(); ++k) add(k);
        } else {
            for (long long x = lo[0]; x <= hi[0]; ++x)
                for (long long y = lo[1]; y <= hi[1]; ++y)
                    for (long long z = lo[2]; z <= hi[2]; ++z) {
                        const uint64_t c = key(x, y, z);
                        auto it = std::lower_bound(entries.begin(), entries.end(), std::make_pair(c, -1));
                        for (; it != entries.end() && it->first == c; ++it) add(it->second);
                    }
        }
        std::sort(out.begin(), out.end());
    }
};

uint64_t pairKey(const Body& A, const Body& B) {
    const uint64_t a = A.node ? A.node->id : 0, b = B.node ? B.node->id : 0;
    uint64_t k = a * 0x9E3779B97F4A7C15ull;
    return k ^ (b + 0x632BE59BD9B4E019ull + (k << 6) + (k >> 2));
}

// Where a ray from `from` along `dir` first enters a box grown by `grow` on every
// side (false if it starts inside, misses, or gets there after `maxT`).
bool rayIntoBox(const glm::vec3& from, const glm::vec3& dir, float maxT, const OBB& o, float grow,
                float& t, glm::vec3& normal) {
    const glm::vec3 rel = from - o.center;
    float enter = -1e30f, leave = 1e30f;
    int enterAxis = -1;
    float enterSign = 1.0f;
    for (int i = 0; i < 3; ++i) {
        const float p = glm::dot(rel, o.axis[i]), d = glm::dot(dir, o.axis[i]), h = o.half[i] + grow;
        if (std::abs(d) < 1e-8f) {
            if (std::abs(p) > h) return false;
            continue;
        }
        float t0 = (-h - p) / d, t1 = (h - p) / d;
        float sign = -1.0f;                         // (entering the -side face)
        if (t0 > t1) { std::swap(t0, t1); sign = 1.0f; }
        if (t0 > enter) { enter = t0; enterAxis = i; enterSign = sign; }
        leave = std::min(leave, t1);
        if (enter > leave) return false;
    }
    if (enterAxis < 0 || enter < 0.0f || enter > maxT) return false;
    t = enter;
    normal = o.axis[enterAxis] * enterSign;
    return true;
}

// --- contact generation -------------------------------------------------------

void boxCorners(const OBB& o, glm::vec3 out[8]) {
    for (int i = 0; i < 8; ++i)
        out[i] = o.center + o.axis[0] * o.half.x * ((i & 1) ? 1.f : -1.f) +
                 o.axis[1] * o.half.y * ((i & 2) ? 1.f : -1.f) + o.axis[2] * o.half.z * ((i & 4) ? 1.f : -1.f);
}

bool inside(const OBB& o, const glm::vec3& p, float tol) {
    glm::vec3 d = p - o.center;
    for (int i = 0; i < 3; ++i)
        if (std::abs(glm::dot(d, o.axis[i])) > o.half[i] + tol) return false;
    return true;
}

glm::vec3 support(const OBB& o, const glm::vec3& dir) {
    glm::vec3 p = o.center;
    for (int i = 0; i < 3; ++i) p += o.axis[i] * o.half[i] * (glm::dot(dir, o.axis[i]) >= 0 ? 1.f : -1.f);
    return p;
}

// Face against face (the usual case: a box lying on another, or on the floor): the
// touching patch is the other box's face cut down to fit inside this one's face,
// so the contacts are the patch's corners. Corners sitting right on an edge don't
// flicker in and out from step to step, which is what made stacks shuffle.
bool faceContacts(int ia, int ib, const OBB& a, const OBB& b, const glm::vec3& n, float depth,
                  std::vector<Contact>& out) {
    // The reference face is the one `n` comes straight out of: B's face towards A,
    // else A's face towards B.
    const OBB* ref = nullptr; const OBB* inc = nullptr;
    glm::vec3 rn; int axis = -1;
    for (int i = 0; i < 3 && axis < 0; ++i)
        if (std::abs(glm::dot(n, b.axis[i])) > 0.9999f) { ref = &b; inc = &a; rn = n; axis = i; }
    for (int i = 0; i < 3 && axis < 0; ++i)
        if (std::abs(glm::dot(n, a.axis[i])) > 0.9999f) { ref = &a; inc = &b; rn = -n; axis = i; }
    if (axis < 0) return false;                     // (edge against edge)
    const int u = (axis + 1) % 3, v = (axis + 2) % 3;
    const glm::vec3 refCenter = ref->center + rn * ref->half[axis];

    // The incident face: the other box's face that points most against `rn`.
    int k = 0;
    for (int i = 1; i < 3; ++i)
        if (std::abs(glm::dot(inc->axis[i], rn)) > std::abs(glm::dot(inc->axis[k], rn))) k = i;
    const float s = glm::dot(inc->axis[k], rn) > 0.0f ? -1.0f : 1.0f;
    const int ku = (k + 1) % 3, kv = (k + 2) % 3;
    const glm::vec3 fc = inc->center + inc->axis[k] * (inc->half[k] * s);
    const glm::vec3 eu = inc->axis[ku] * inc->half[ku], ev = inc->axis[kv] * inc->half[kv];
    // (Fixed-size lists, not std::vectors: this runs for every pair of touching boxes,
    // several times a frame. Cutting a 4-cornered face by 4 lines leaves at most 8.)
    struct Poly {
        glm::vec3 p[16];
        size_t n = 0;
        size_t size() const { return n; }
        bool empty() const { return n == 0; }
        void push_back(const glm::vec3& v) { if (n < 16) p[n++] = v; }
        const glm::vec3& operator[](size_t i) const { return p[i]; }
    };
    Poly polys[2];
    Poly* poly = &polys[0];
    Poly* next = &polys[1];
    for (const glm::vec3& c : {fc + eu + ev, fc - eu + ev, fc - eu - ev, fc + eu - ev}) poly->push_back(c);

    // Cut it by the four sides of the reference face.
    for (int side = 0; side < 4; ++side) {
        const glm::vec3 dir = ref->axis[side < 2 ? u : v] * (side % 2 ? -1.0f : 1.0f);
        const float lim = ref->half[side < 2 ? u : v] + glm::dot(ref->center, dir);
        next->n = 0;
        for (size_t i = 0; i < poly->size(); ++i) {
            const glm::vec3 &p = (*poly)[i], &q = (*poly)[(i + 1) % poly->size()];
            const float dp = glm::dot(p, dir) - lim, dq = glm::dot(q, dir) - lim;
            if (dp <= 0.0f) next->push_back(p);
            if ((dp < 0.0f) != (dq < 0.0f) && std::abs(dp - dq) > 1e-9f) next->push_back(p + (q - p) * (dp / (dp - dq)));
        }
        std::swap(poly, next);
        if (poly->empty()) return false;
    }
    const size_t before = out.size();
    for (size_t i = 0; i < poly->size(); ++i) {
        const float sep = glm::dot((*poly)[i] - refCenter, rn);
        if (sep > 0.0f) continue;                   // (that bit of the face isn't touching)
        bool twice = false;                         // (a corner the cut landed right on)
        for (size_t j = before; j < out.size(); ++j)
            if (glm::length(out[j].p - ((*poly)[i] - rn * (sep * 0.5f))) < 0.01f) twice = true;
        if (twice) continue;
        // On the reference face, halfway between the two surfaces.
        out.push_back({ia, ib, (*poly)[i] - rn * (sep * 0.5f), n, std::min(-sep, depth)});
    }
    return out.size() > before;
}

void boxBox(int ia, int ib, const Body& A, const Body& B, std::vector<Contact>& out) {
    OBB a = A.obb(), b = B.obb();
    glm::vec3 n; float depth;
    if (!Physics::obbOverlap(a, b, n, depth)) return;
    if (faceContacts(ia, ib, a, b, n, depth, out)) return;
    glm::vec3 ca[8], cb[8];
    boxCorners(a, ca);
    boxCorners(b, cb);
    size_t before = out.size();
    // Each corner is as deep as it really is (not all as deep as the deepest), so a
    // box tipped onto one corner isn't shoved off it, and a stack doesn't jiggle.
    const float topB = glm::dot(support(b, n), n), bottomA = glm::dot(support(a, -n), n);
    for (const glm::vec3& p : ca)
        if (inside(b, p, 0.02f)) out.push_back({ia, ib, p, n, std::clamp(topB - glm::dot(p, n), 0.0f, depth)});
    for (const glm::vec3& p : cb)
        if (inside(a, p, 0.02f)) out.push_back({ia, ib, p, n, std::clamp(glm::dot(p, n) - bottomA, 0.0f, depth)});
    if (out.size() == before) {                     // edge against edge
        glm::vec3 p = (support(a, -n) + support(b, n)) * 0.5f;
        out.push_back({ia, ib, p, n, depth});
    }
}

void sphereBox(int is, int ib, const Body& S, const Body& B, std::vector<Contact>& out, bool sphereIsA) {
    OBB o = B.obb();
    glm::vec3 rel = S.pos - o.center;
    glm::vec3 local(glm::dot(rel, o.axis[0]), glm::dot(rel, o.axis[1]), glm::dot(rel, o.axis[2]));
    glm::vec3 cl = glm::clamp(local, -o.half, o.half);
    glm::vec3 closest = o.center + o.axis[0] * cl.x + o.axis[1] * cl.y + o.axis[2] * cl.z;
    glm::vec3 d = S.pos - closest;
    float dist = glm::length(d);
    glm::vec3 n; float depth;
    if (dist > 1e-5f) {
        if (dist >= S.radius) return;
        n = d / dist;
        depth = S.radius - dist;
    } else {
        glm::vec3 room = o.half - glm::abs(local);
        int ax = room.x < room.y ? (room.x < room.z ? 0 : 2) : (room.y < room.z ? 1 : 2);
        n = o.axis[ax] * (local[ax] >= 0 ? 1.f : -1.f);
        depth = room[ax] + S.radius;
    }
    if (sphereIsA) out.push_back({is, ib, closest, n, depth});
    else           out.push_back({ib, is, closest, -n, depth});
}

void sphereSphere(int ia, int ib, const Body& A, const Body& B, std::vector<Contact>& out) {
    glm::vec3 d = A.pos - B.pos;
    float dist = glm::length(d);
    if (dist >= A.radius + B.radius) return;
    glm::vec3 n = dist > 1e-5f ? d / dist : glm::vec3(0, 1, 0);
    out.push_back({ia, ib, B.pos + n * B.radius, n, A.radius + B.radius - dist});
}

// --- cylinders -------------------------------------------------------------------
// A cylinder is round all the way round its middle line (its own Y axis), with flat
// ends. Treating it as a box (as before) made wheels square and logs that wouldn't
// roll; these find where the real round shape touches.

// How far a cylinder reaches out from its middle along the direction L (unit).
float cylReach(const Body& C, const glm::vec3& L) {
    const float d = std::abs(glm::dot(C.axisY(), L));
    return C.half.y * d + C.radius * std::sqrt(std::max(0.0f, 1.0f - d * d));
}

// The point of a cylinder furthest along `dir`.
glm::vec3 cylSupport(const Body& C, const glm::vec3& dir) {
    const glm::vec3 a = C.axisY();
    const float d = glm::dot(dir, a);
    const glm::vec3 radial = dir - a * d;
    const float l = glm::length(radial);
    glm::vec3 p = C.pos + a * (d >= 0.0f ? C.half.y : -C.half.y);
    if (l > 1e-6f) p += radial / l * C.radius;
    return p;
}

bool insideCylinder(const Body& C, const glm::vec3& p, float tol) {
    const glm::vec3 a = C.axisY(), d = p - C.pos;
    const float t = glm::dot(d, a);
    return std::abs(t) <= C.half.y + tol && glm::length(d - a * t) <= C.radius + tol;
}

// A cylinder against a box (or anything we treat as one). `n` points from the box to
// the cylinder. The touching points are the cylinder's lowest line (lying on its side:
// two ends of a line, so it rolls straight), its lowest rim (standing on an end), and
// any corner of the box poking into the cylinder.
void cylinderBox(int ic, int ib, const Body& C, const OBB& b, std::vector<Contact>& out, bool cylIsA) {
    const glm::vec3 a = C.axisY();
    const glm::vec3 rel = C.pos - b.center;
    float best = 1e30f;
    glm::vec3 n(0.0f, 1.0f, 0.0f);
    bool apart = false;
    auto test = [&](glm::vec3 L, float prefer) {
        const float len = glm::length(L);
        if (len < 1e-4f) return;
        L /= len;
        float reachB = 0.0f;
        for (int i = 0; i < 3; ++i) reachB += b.half[i] * std::abs(glm::dot(b.axis[i], L));
        const float dist = glm::dot(rel, L);
        const float overlap = reachB + cylReach(C, L) - std::abs(dist);
        if (overlap < 0.0f) { apart = true; return; }
        if (overlap * prefer < best) { best = overlap * prefer; n = dist >= 0.0f ? L : -L; }
    };
    for (int i = 0; i < 3 && !apart; ++i) test(b.axis[i], 1.0f);   // the box's sides (preferred: steadiest)
    if (!apart) test(a, 1.02f);                                    // the cylinder's flat ends
    for (int i = 0; i < 3 && !apart; ++i) test(glm::cross(a, b.axis[i]), 1.05f);   // edge against the round side
    if (!apart) {                                                  // the round side against the box's nearest corner or edge
        const glm::vec3 local(glm::dot(rel, b.axis[0]), glm::dot(rel, b.axis[1]), glm::dot(rel, b.axis[2]));
        const glm::vec3 cl = glm::clamp(local, -b.half, b.half);
        const glm::vec3 q = b.center + b.axis[0] * cl.x + b.axis[1] * cl.y + b.axis[2] * cl.z;
        glm::vec3 L = C.pos - q;
        L -= a * glm::dot(L, a);
        test(L, 1.05f);
    }
    if (apart) return;
    // (best has the preference folded in; the real depth is measured per point below)
    const float boxTop = glm::dot(support(b, n), n);
    const float cylBottom = glm::dot(cylSupport(C, -n), n);
    const float depth = std::max(0.0f, boxTop - cylBottom);
    if (depth <= 0.0f) return;
    const size_t before = out.size();
    auto add = [&](const glm::vec3& p, float d) {
        d = std::clamp(d, 0.0f, depth);
        for (size_t j = before; j < out.size(); ++j)
            if (glm::length(out[j].p - p) < 0.02f) return;
        if (cylIsA) out.push_back({ic, ib, p, n, d});
        else        out.push_back({ib, ic, p, -n, d});
    };
    // The cylinder's points that dig into the box.
    const float dn = glm::dot(a, n);
    glm::vec3 radial = -(n - a * dn);
    const float rl = glm::length(radial);
    std::vector<glm::vec3> pts;
    if (std::abs(dn) > 0.97f || rl < 1e-4f) {
        // Standing on an end: points round the rim of that end, and its middle.
        const glm::vec3 end = C.pos - a * (dn > 0.0f ? C.half.y : -C.half.y);
        glm::vec3 u = glm::normalize(glm::cross(a, std::abs(a.x) < 0.9f ? glm::vec3(1, 0, 0) : glm::vec3(0, 1, 0)));
        glm::vec3 v = glm::cross(a, u);
        pts.push_back(end);
        for (int k = 0; k < 8; ++k) {
            const float ang = (float)k * 0.785398f;
            pts.push_back(end + (u * std::cos(ang) + v * std::sin(ang)) * C.radius);
        }
    } else {
        // On its side (or tipped): the lowest line along it, from one end to the other.
        radial /= rl;
        for (int k = 0; k <= 4; ++k) {
            const float s = -1.0f + 0.5f * (float)k;
            pts.push_back(C.pos + a * (C.half.y * s) + radial * C.radius);
        }
    }
    for (const glm::vec3& p : pts) {
        const float d = boxTop - glm::dot(p, n);
        if (d > 0.0f && inside(b, p, 0.02f)) add(p + n * (d * 0.5f), d);
    }
    // Corners of the box poking into the cylinder (a box lying on a barrel's end...).
    glm::vec3 cb[8];
    boxCorners(b, cb);
    for (const glm::vec3& p : cb)
        if (insideCylinder(C, p, 0.02f)) add(p, glm::dot(p, n) - cylBottom);
    if (out.size() == before) {   // edge against the round side: one point between them
        const glm::vec3 p = (cylSupport(C, -n) + support(b, n)) * 0.5f;
        if (cylIsA) out.push_back({ic, ib, p, n, depth});
        else        out.push_back({ib, ic, p, -n, depth});
    }
}

// How big a part looks from `dir` (unit): the side the air hits when it moves that way.
float airArea(const Body& b, const glm::vec3& dir) {
    if (b.sphere) return 3.14159f * b.radius * b.radius;
    const glm::mat3 r = b.R();
    if (b.cylinder) {
        const float d = std::abs(glm::dot(r[1], dir));
        return 3.14159f * b.radius * b.radius * d + 4.0f * b.radius * b.half.y * std::sqrt(std::max(0.0f, 1.0f - d * d));
    }
    return 4.0f * (b.half.y * b.half.z * std::abs(glm::dot(r[0], dir)) + b.half.x * b.half.z * std::abs(glm::dot(r[1], dir)) +
                   b.half.x * b.half.y * std::abs(glm::dot(r[2], dir)));
}

// A ball against a cylinder: the cylinder's nearest point to the ball's middle.
void sphereCylinder(int is, int ic, const Body& S, const Body& C, std::vector<Contact>& out, bool sphereIsA) {
    const glm::vec3 a = C.axisY(), d = S.pos - C.pos;
    const float t = glm::dot(d, a);
    glm::vec3 radial = d - a * t;
    const float rl = glm::length(radial);
    glm::vec3 n, closest;
    float depth;
    if (std::abs(t) <= C.half.y && rl <= C.radius) {   // its middle is inside: out the nearest way
        const float capOut = C.half.y - std::abs(t), sideOut = C.radius - rl;
        if (capOut < sideOut || rl < 1e-5f) {
            n = a * (t >= 0.0f ? 1.0f : -1.0f);
            closest = S.pos + n * capOut;
            depth = capOut + S.radius;
        } else {
            n = radial / rl;
            closest = S.pos + n * sideOut;
            depth = sideOut + S.radius;
        }
    } else {
        const float tc = std::clamp(t, -C.half.y, C.half.y);
        if (rl > C.radius) radial *= C.radius / rl;
        closest = C.pos + a * tc + radial;
        const glm::vec3 diff = S.pos - closest;
        const float dist = glm::length(diff);
        if (dist >= S.radius || dist < 1e-6f) return;
        n = diff / dist;
        depth = S.radius - dist;
    }
    // (n points from the cylinder to the ball)
    if (sphereIsA) out.push_back({is, ic, closest, n, depth});
    else           out.push_back({ic, is, closest, -n, depth});
}

// A mesh part (its real shape) against anything: GJK/EPA for the push, then the
// touching patch's corners (ConvexShapes.h).
void hullPair(int ia, int ib, const Body& A, const Body& B, std::vector<Contact>& out) {
    const Convex a = A.convex(), b = B.convex();
    glm::vec3 n; float depth;
    if (!ConvexMath::penetrate(a, b, n, depth) || depth <= 0.0f) return;
    static thread_local std::vector<ConvexMath::Point> pts;
    pts.clear();
    ConvexMath::contactPoints(a, b, n, depth, pts);
    for (const auto& p : pts) out.push_back({ia, ib, p.p, n, p.depth});
}

// --- building bodies from the scene ---------------------------------------------

void localBoundsFor(PrimitiveType t, glm::vec3& mn, glm::vec3& mx) {
    if (t == PrimitiveType::Plane) { mn = {-0.5f, -0.02f, -0.5f}; mx = {0.5f, 0.02f, 0.5f}; }
    else                           { mn = glm::vec3(-0.5f); mx = glm::vec3(0.5f); }
}

Body makeBody(SceneNode* n, bool dynamic, const glm::mat4& m) {
    Body b;
    b.node = n;
    b.dynamic = dynamic;
    b.solid = n->canCollide;
    glm::vec3 mn, mx;
    localBoundsFor(n->primitiveType, mn, mx);
    glm::mat3 r;
    for (int i = 0; i < 3; ++i) {
        glm::vec3 c(m[i]);
        float len = glm::length(c);
        b.scale[i] = len;
        r[i] = len > 1e-8f ? c / len : glm::vec3(i == 0, i == 1, i == 2);
    }
    b.pos = glm::vec3(m[3]);
    b.rot = glm::normalize(glm::quat_cast(r));
    b.half = b.scale * (mx - mn) * 0.5f;
    b.sphere = n->primitiveType == PrimitiveType::Sphere;
    b.radius = b.sphere ? (b.half.x + b.half.y + b.half.z) / 3.0f : 0.0f;
    b.cylinder = n->primitiveType == PrimitiveType::Cylinder;
    if (b.cylinder) b.radius = (b.half.x + b.half.z) * 0.5f;   // (round across X and Z, tall along Y)
    b.hull = Hulls::of(n);   // (a mesh: its real shape, unless it's as good as a box)

    b.friction   = Physics::frictionOf(n);
    b.elasticity = Physics::elasticityOf(n);
    b.frictionWeight   = std::max(0.0f, n->frictionWeight);
    b.elasticityWeight = std::max(0.0f, n->elasticityWeight);
    if (dynamic) {
        float density = Physics::densityOf(n);
        glm::vec3 e = b.half * 2.0f;
        float mass, ix, iy, iz;
        if (b.sphere) {
            mass = density * 4.18879f * b.radius * b.radius * b.radius;
            ix = iy = iz = 0.4f * mass * b.radius * b.radius;
        } else if (b.cylinder) {   // (spins about its middle line more easily than a box would)
            const float r2 = b.radius * b.radius, len = e.y;
            mass = density * std::max(1e-4f, 3.14159f * r2 * len);
            iy = 0.5f * mass * r2;
            ix = iz = mass / 12.0f * (3.0f * r2 + len * len);
        } else {
            mass = density * std::max(1e-4f, e.x * e.y * e.z) * (b.hull ? b.hull->fill : 1.0f);
            ix = mass / 12.0f * (e.y * e.y + e.z * e.z);
            iy = mass / 12.0f * (e.x * e.x + e.z * e.z);
            iz = mass / 12.0f * (e.x * e.x + e.y * e.y);
        }
        b.invMass = 1.0f / mass;
        b.invInertiaLocal = {1.0f / std::max(ix, 1e-6f), 1.0f / std::max(iy, 1e-6f), 1.0f / std::max(iz, 1e-6f)};
        b.v = n->velocity;
        b.w = n->angularVelocity;
        b.awake = n->sleepTime < 0.6f;
    }
    // World-space bounding box for the broad phase.
    OBB o = b.obb();
    glm::vec3 ext(0.0f);
    for (int i = 0; i < 3; ++i) ext += glm::abs(o.axis[i]) * o.half[i];
    if (b.sphere) ext = glm::vec3(b.radius);
    b.aabbMin = b.pos - ext;
    b.aabbMax = b.pos + ext;
    return b;
}

void writeBack(Body& b) {
    SceneNode* n = b.node;
    n->velocity = b.v;
    n->angularVelocity = b.w;
    glm::mat4 world = glm::translate(glm::mat4(1.0f), b.pos) * glm::mat4_cast(b.rot);
    glm::mat4 local = n->parent ? glm::inverse(n->parent->worldMatrix()) * world : world;
    glm::mat3 r(local);
    for (int i = 0; i < 3; ++i) r[i] = glm::normalize(r[i]);
    float z, y, x;
    glm::extractEulerAngleZYX(glm::mat4(r), z, y, x);
    n->transform.position = glm::vec3(local[3]);
    n->transform.rotation = glm::degrees(glm::vec3(x, y, z));
}

// --- water ------------------------------------------------------------------------

// How heavy water is compared to Plastic (1.0). Wood, ice, plastic and neon
// float; glass, concrete and metal sink.
constexpr float kWaterDensity = Physics::kWaterDensity;
constexpr float kWaterDrag    = 0.6f;   // how much water slows anything moving through it (all round)
constexpr float kWaterPush    = 1.2f;   // how hard it pushes on a flat side moving through it (or a current on it)

// Floating: the body is checked at 27 points spread through it. Each point
// under the surface is pushed up by the weight of the water it pushes aside
// (Archimedes!) and slowed by the water. Because the pushes happen at the
// points, a lopsided object tips over until it floats the right way up, and
// waves rock boats.
//
// Water also pushes on the sides of things, the way it does on a paddle: a flat
// side moving through it (or facing a current) gets a big push, an edge slicing
// through gets very little. That's what turns a water wheel in a river and lets
// a paddle push a boat along. A water part's "Drag" makes it thicker or thinner.
void floatIn(Body& b, WaterSystem& water, float g, float h, Scene& scene) {
    if (!water.maybeWet(b.aabbMin, b.aabbMax)) return;

    constexpr int N = 3;
    glm::vec3 pts[N * N * N];
    int count = 0;
    for (int i = 0; i < N; ++i)
        for (int j = 0; j < N; ++j)
            for (int k = 0; k < N; ++k) {
                glm::vec3 f = (glm::vec3((float)i, (float)j, (float)k) + 0.5f) / (float)N * 2.0f - 1.0f;
                if (b.sphere) {
                    if (glm::length(f) > 1.0f) continue;
                    pts[count++] = f * b.radius;
                } else if (b.cylinder) {
                    if (glm::length(glm::vec2(f.x, f.z)) > 1.0f) continue;
                    pts[count++] = glm::vec3(f.x * b.radius, f.y * b.half.y, f.z * b.radius);
                } else if (b.hull) {   // a mesh: only the points inside its real shape
                    if (!b.hull->contains(f * 0.5f)) continue;
                    pts[count++] = f * b.half;
                } else {
                    pts[count++] = f * b.half;
                }
            }
    if (count == 0) pts[count++] = glm::vec3(0.0f);
    const float volume = b.sphere ? 4.18879f * b.radius * b.radius * b.radius
                       : b.cylinder ? 6.28318f * b.radius * b.radius * b.half.y
                       : 8.0f * b.half.x * b.half.y * b.half.z * (b.hull ? b.hull->fill : 1.0f);
    const float mass = 1.0f / b.invMass;
    const float layer = std::max(0.05f, (b.aabbMax.y - b.aabbMin.y) / N);   // how thick each point's slice is
    const glm::mat3 R = b.R();
    // The area of each pair of sides (facing x, y, z in the body's own space).
    const glm::vec3 area = b.sphere ? glm::vec3(3.14159f * b.radius * b.radius)
                                    : glm::vec3(4.0f * b.half.y * b.half.z, 4.0f * b.half.x * b.half.z, 4.0f * b.half.x * b.half.y);
    const float thick = water.dragAt(b.pos);
    float submerged = 0.0f;
    for (int n = 0; n < count; ++n) {
        glm::vec3 p = b.pos + R * pts[n];
        float surface;
        glm::vec3 flow;
        if (!water.at(p - glm::vec3(0.0f, layer * 0.5f, 0.0f), &surface, &flow)) continue;
        float frac = std::clamp((surface - p.y) / layer + 0.5f, 0.0f, 1.0f);
        if (frac <= 0.0f) continue;
        float share = frac / count;
        float waterMass = kWaterDensity * volume * share;
        glm::vec3 imp(0.0f, waterMass * g * h, 0.0f);
        glm::vec3 vrel = b.velocityAt(p) - flow;
        const float cap = 0.5f * mass / count;   // never more than it takes to stop this point (no wobbling)
        imp -= vrel * std::min(kWaterDrag * thick * h * waterMass, cap);
        // The push on its sides, in the body's own directions: big for a flat side, small for an edge.
        const glm::vec3 local = glm::transpose(R) * vrel;
        glm::vec3 side(0.0f);
        for (int i = 0; i < 3; ++i) {
            const float k = kWaterPush * thick * kWaterDensity * area[i] * frac / count * (0.5f + std::abs(local[i])) * h;
            side[i] = -local[i] * std::min(k, cap);
        }
        imp += R * side;
        applyImpulse(b, p - b.pos, imp);
        submerged += share;
    }
    if (submerged <= 0.0f) return;
    b.awake = true;
    b.w *= std::max(0.0f, 1.0f - 1.2f * h * submerged);
    glm::vec3 ext = b.aabbMax - b.aabbMin;
    water.touching(scene, b.node->id, b.pos, -b.v.y, std::cbrt(ext.x * ext.y * ext.z));
    // Bobbing at the surface, or moving along it, makes ripples.
    if (submerged < 0.95f) {
        float push = -b.v.y * h * 0.25f + glm::length(glm::vec2(b.v.x, b.v.z)) * h * 0.05f;
        if (std::abs(push) > 1e-4f) water.disturb(b.pos, std::clamp(push, -0.05f, 0.05f), std::max(ext.x, ext.z) * 0.6f);
    }
}

// --- joints ------------------------------------------------------------------------

struct Joint {
    SceneNode*     node;
    ConstraintType type;
    int            a = -1, b = -1;          // bodies
    glm::vec3      la{0.0f}, lb{0.0f};      // anchors in each body's own space
    glm::vec3      axisA{1, 0, 0}, axisB{1, 0, 0};   // hinge axes in body space
    glm::quat      rel{1, 0, 0, 0};         // weld / prismatic: B's rotation relative to A
    glm::quat      qa{1, 0, 0, 0}, qb{1, 0, 0, 0};   // each attachment's turn in its body's own space
    float          length = 0.0f;
    float          accMotor = 0.0f;
    glm::vec3      imp{0.0f};               // impulse it has given this substep (for BreakForce)
    float          peak = 0.0f;             // the hardest it was pulled this step (force)
    glm::vec3      angImp{0.0f};            // RigidConstraint: turning impulse this substep (DestructionTorque)
    float          peakTorque = 0.0f;       // the hardest it was twisted this step
    // Ball socket / prismatic / cylindrical: the impulse each limit or actuator row
    // has added up this substep (so limits only push, and actuators stay under
    // their force), and how fast a limit row bounces back (Restitution).
    enum Row { LinLow, LinHigh, LinMotor, AngLow, AngHigh, AngMotor, Cone, kRows };
    float          acc[kRows] = {};
    float          bounce[kRows] = {};
};

// --- rows of the ball-socket / prismatic / cylindrical joints ------------------------
// Each row nudges the two bodies' velocities so that one relative speed reaches
// `target`; the impulse it has added up (`acc`) stays between lo and hi.

constexpr float kFree = 1e30f;

void linearRow(Body& A, Body& B, const glm::vec3& ra, const glm::vec3& rb, const glm::vec3& dir,
               float target, float& acc, float lo, float hi) {
    const float cdot = glm::dot((B.v + glm::cross(B.w, rb)) - (A.v + glm::cross(A.w, ra)), dir);
    float lambda = (target - cdot) / effMass(A, B, ra, rb, dir);
    const float old = acc;
    acc = std::clamp(old + lambda, lo, hi);
    lambda = acc - old;
    applyImpulse(A, ra, -dir * lambda);
    applyImpulse(B, rb, dir * lambda);
}

void angularRow(Body& A, Body& B, const glm::vec3& u, float target, float& acc, float lo, float hi) {
    const glm::mat3 IA = A.dynamic ? A.invInertia() : glm::mat3(0.0f);
    const glm::mat3 IB = B.dynamic ? B.invInertia() : glm::mat3(0.0f);
    const float k = glm::dot(u, IA * u) + glm::dot(u, IB * u);
    if (k < 1e-9f) return;
    float lambda = (target - glm::dot(B.w - A.w, u)) / k;
    const float old = acc;
    acc = std::clamp(old + lambda, lo, hi);
    lambda = acc - old;
    if (A.dynamic) A.w -= IA * u * lambda;
    if (B.dynamic) B.w += IB * u * lambda;
}

// A turning row for a ball socket's limits. The bodies turn about the joint's point
// (which the point rows hold still), not about their own middles: a pendulum's bob
// is much harder to swing round the pivot than to spin in place, and solving it as
// a spin would barely slow the swing down.
glm::mat3 invInertiaAbout(const Body& b, const glm::vec3& r) {
    if (!b.dynamic) return glm::mat3(0.0f);
    const glm::mat3 R = b.R();
    const glm::vec3 il = 1.0f / glm::max(b.invInertiaLocal, glm::vec3(1e-12f));
    glm::mat3 I = R * glm::mat3(glm::vec3(il.x, 0, 0), glm::vec3(0, il.y, 0), glm::vec3(0, 0, il.z)) * glm::transpose(R);
    I += (1.0f / b.invMass) * (glm::dot(r, r) * glm::mat3(1.0f) - glm::outerProduct(r, r));
    return glm::inverse(I);
}

void pivotRow(Body& A, Body& B, const glm::vec3& ra, const glm::vec3& rb, const glm::vec3& u,
              float target, float& acc, float lo, float hi) {
    const glm::mat3 KA = invInertiaAbout(A, ra), KB = invInertiaAbout(B, rb);
    const float k = glm::dot(u, KA * u) + glm::dot(u, KB * u);
    if (k < 1e-9f) return;
    float lambda = (target - glm::dot(B.w - A.w, u)) / k;
    const float old = acc;
    acc = std::clamp(old + lambda, lo, hi);
    lambda = acc - old;
    if (A.dynamic) { const glm::vec3 dw = -(KA * u) * lambda; A.w += dw; A.v -= glm::cross(dw, ra); }
    if (B.dynamic) { const glm::vec3 dw = (KB * u) * lambda;  B.w += dw; B.v -= glm::cross(dw, rb); }
}

// The speed a one-sided limit row aims for, given how far inside the limit it is
// (gap > 0: inside; < 0: past it). Inside, it may close the gap in one step and no
// faster; past it, it's pushed back. `bounce` (from Restitution) kicks it back out.
float limitTarget(float gap, float h, float bounce) {
    const float t = gap >= 0.0f ? -gap / h : -0.2f / h * gap;
    return gap < 0.05f && bounce > 0.0f ? std::max(t, bounce) : t;
}

float wrapAngle(float a) {
    while (a > 3.14159265f) a -= 6.2831853f;
    while (a < -3.14159265f) a += 6.2831853f;
    return a;
}

// How far B's attachment has turned around the cylindrical joint's spin axis (radians).
glm::vec3 spinAxisLocal(const JointProps& p) {
    const float i = glm::radians(p.inclinationAngle);
    return {std::cos(i), std::sin(i), 0.0f};
}
float spinAngle(const glm::quat& fa, const glm::quat& fb, const JointProps& p) {
    const float i = glm::radians(p.inclinationAngle);
    const glm::vec3 ref(-std::sin(i), std::cos(i), 0.0f);   // (at right angles to the spin axis)
    const glm::vec3 axis = fa * spinAxisLocal(p), ra = fa * ref, rb = fb * ref;
    return std::atan2(glm::dot(glm::cross(ra, rb), axis), glm::dot(ra, rb));
}

// One solver pass over a ball-socket, prismatic or cylindrical joint.
void solveJointProps(Joint& j, Body& A, Body& B, float h, bool firstPass) {
    const JointProps& p = j.node->joint;
    const float beta = 0.2f / h;
    const glm::vec3 ra = A.rot * j.la, rb = B.rot * j.lb;
    const glm::vec3 pa = A.pos + ra, pb = B.pos + rb;
    const glm::quat fa = A.rot * j.qa, fb = B.rot * j.qb;   // the attachments' frames
    const glm::vec3 x = fa * glm::vec3(1, 0, 0);
    float dummy = 0.0f;
    // A limit row's bounce speed is worked out once per substep, from how fast it hit.
    auto bounceFor = [&](Joint::Row r, float approach) {
        if (firstPass) j.bounce[r] = approach < -0.5f ? -p.restitution * approach : 0.0f;
        return j.bounce[r];
    };

    // Attachment1's axis (X, or Y for a torsion spring) leans no further than `most` degrees from Attachment0's.
    auto coneLimit = [&](float most, bool aboutPoint, const glm::vec3& local) {
        const glm::vec3 xa = fa * local, xb = fb * local;
        const glm::vec3 c = glm::cross(xa, xb);
        const float s = glm::length(c);
        if (s < 1e-5f) return;
        const glm::vec3 u = -c / s;
        const float gap = glm::radians(std::clamp(most, 0.0f, 180.0f)) - std::atan2(s, glm::dot(xa, xb));
        const float b = bounceFor(Joint::Cone, glm::dot(B.w - A.w, u));
        if (aboutPoint) pivotRow(A, B, ra, rb, u, limitTarget(gap, h, b), j.acc[Joint::Cone], 0.0f, kFree);
        else angularRow(A, B, u, limitTarget(gap, h, b), j.acc[Joint::Cone], 0.0f, kFree);
    };
    auto holdPoints = [&]() {
        for (int ax = 0; ax < 3; ++ax) {
            glm::vec3 e(0.0f);
            e[ax] = 1.0f;
            dummy = 0.0f;
            linearRow(A, B, ra, rb, e, -beta * glm::dot(pb - pa, e), dummy, -kFree, kFree);
        }
    };
    switch (j.type) {
        case ConstraintType::Rigid: {   // a weld between two attachments: same place, same way round
            holdPoints();
            glm::quat err = B.rot * glm::inverse(A.rot * j.rel);
            if (err.w < 0) err = -err;
            const glm::vec3 e = 2.0f * glm::vec3(err.x, err.y, err.z);
            for (int ax = 0; ax < 3; ++ax) {
                glm::vec3 u(0.0f);
                u[ax] = 1.0f;
                dummy = 0.0f;
                const glm::vec3 w0 = B.w;
                angularRow(A, B, u, -beta * glm::dot(e, u), dummy, -kFree, kFree);
                if (B.dynamic) j.angImp += glm::inverse(B.invInertia()) * (B.w - w0);
            }
            return;
        }
        case ConstraintType::Plane: {   // B's point stays on the flat plane through A's point, facing A's X
            const glm::vec3 raB = pb - A.pos;
            dummy = 0.0f;
            linearRow(A, B, raB, rb, x, -beta * glm::dot(pb - pa, x), dummy, -kFree, kFree);
            return;
        }
        case ConstraintType::Universal: {   // a ball joint whose secondary axes (Y) stay at right angles
            holdPoints();
            const glm::vec3 ya = fa * glm::vec3(0, 1, 0), yb = fb * glm::vec3(0, 1, 0);
            glm::vec3 u = glm::cross(ya, yb);
            const float s = glm::length(u);
            if (s > 1e-5f) {
                u /= s;
                dummy = 0.0f;
                // dot(ya, yb) = 0 is the goal: turning B about u changes it by -|u|.
                pivotRow(A, B, ra, rb, u, beta * glm::dot(ya, yb) / s, dummy, -kFree, kFree);
            }
            if (p.limitsEnabled) coneLimit(p.maxAngle, true, glm::vec3(1, 0, 0));
            return;
        }
        case ConstraintType::TorsionSpring:   // its spring is a force (step 3); only the limit is solved here
            if (p.limitsEnabled) coneLimit(p.maxAngle, false, glm::vec3(0, 1, 0));
            return;
        case ConstraintType::LineForce:
            return;
        default: break;
    }

    if (j.type == ConstraintType::BallSocket) {
        // The two points stay together...
        for (int ax = 0; ax < 3; ++ax) {
            glm::vec3 e(0.0f);
            e[ax] = 1.0f;
            dummy = 0.0f;
            linearRow(A, B, ra, rb, e, -beta * glm::dot(pb - pa, e), dummy, -kFree, kFree);
        }
        // ...Attachment1's axis leans no further than UpperAngle from Attachment0's...
        const glm::vec3 xb = fb * glm::vec3(1, 0, 0);
        if (p.limitsEnabled) {
            const glm::vec3 c = glm::cross(x, xb);
            const float s = glm::length(c);
            if (s > 1e-5f) {
                const glm::vec3 u = -c / s;   // turning B this way leans it back in
                const float angle = std::atan2(s, glm::dot(x, xb));
                const float gap = glm::radians(std::clamp(p.upperAngle, 0.0f, 180.0f)) - angle;
                const float b = bounceFor(Joint::Cone, glm::dot(B.w - A.w, u));
                pivotRow(A, B, ra, rb, u, limitTarget(gap, h, b), j.acc[Joint::Cone], 0.0f, kFree);
            }
        }
        // ...and twists only between TwistLowerAngle and TwistUpperAngle.
        if (p.twistLimitsEnabled) {
            glm::quat q = glm::inverse(fa) * fb;
            if (q.w < 0.0f) q = -q;
            const float twist = 2.0f * std::atan2(q.x, q.w);
            glm::vec3 axis = x + xb;
            axis = glm::length(axis) > 1e-4f ? glm::normalize(axis) : xb;
            const float lo = glm::radians(p.twistLowerAngle), hi = glm::radians(p.twistUpperAngle);
            const float w = glm::dot(B.w - A.w, axis);
            pivotRow(A, B, ra, rb, axis, limitTarget(twist - lo, h, bounceFor(Joint::AngLow, w)), j.acc[Joint::AngLow], 0.0f, kFree);
            pivotRow(A, B, ra, rb, -axis, limitTarget(hi - twist, h, bounceFor(Joint::AngHigh, -w)), j.acc[Joint::AngHigh], 0.0f, kFree);
        }
        return;
    }

    // Prismatic / cylindrical: B's point stays on the line through A's point along
    // the axis (the rows act at B's point, so A's lever arm reaches over to it)...
    const glm::vec3 raB = pb - A.pos;
    const glm::vec3 d = pb - pa;
    const glm::vec3 y = fa * glm::vec3(0, 1, 0), z = fa * glm::vec3(0, 0, 1);
    for (const glm::vec3& e : {y, z}) {
        dummy = 0.0f;
        linearRow(A, B, raB, rb, e, -beta * glm::dot(d, e), dummy, -kFree, kFree);
    }
    // ...it slides only between LowerLimit and UpperLimit...
    const float s = glm::dot(d, x);
    const float slideV = glm::dot(B.velocityAt(pb) - A.velocityAt(pb), x);
    if (p.limitsEnabled) {
        const float lo = std::min(p.lowerLimit, p.upperLimit), hi = std::max(p.lowerLimit, p.upperLimit);
        linearRow(A, B, raB, rb, x, limitTarget(s - lo, h, bounceFor(Joint::LinLow, slideV)), j.acc[Joint::LinLow], 0.0f, kFree);
        linearRow(A, B, raB, rb, -x, limitTarget(hi - s, h, bounceFor(Joint::LinHigh, -slideV)), j.acc[Joint::LinHigh], 0.0f, kFree);
    }
    // ...pushed along by its motor or servo...
    if (p.actuator == Actuator::Motor && p.motorMaxForce > 0.0f) {
        const float most = p.motorMaxForce * h;
        linearRow(A, B, raB, rb, x, p.velocity, j.acc[Joint::LinMotor], -most, most);
    } else if (p.actuator == Actuator::Servo && p.servoMaxForce > 0.0f) {
        const float most = p.servoMaxForce * h;
        const float want = std::clamp((p.targetPosition - s) * 0.5f / h, -std::abs(p.speed), std::abs(p.speed));
        linearRow(A, B, raB, rb, x, want, j.acc[Joint::LinMotor], -most, most);
    }

    // ...and turning: a prismatic joint doesn't turn at all; a cylindrical one only
    // spins around its spin axis.
    if (j.type == ConstraintType::Prismatic) {
        glm::quat err = B.rot * glm::inverse(A.rot * j.rel);
        if (err.w < 0) err = -err;
        const glm::vec3 e = 2.0f * glm::vec3(err.x, err.y, err.z);
        for (int ax = 0; ax < 3; ++ax) {
            glm::vec3 u(0.0f);
            u[ax] = 1.0f;
            dummy = 0.0f;
            angularRow(A, B, u, -beta * glm::dot(e, u), dummy, -kFree, kFree);
        }
        return;
    }
    const glm::vec3 axA = fa * spinAxisLocal(p), axB = fb * spinAxisLocal(p);
    const glm::vec3 e = glm::cross(axA, axB);
    const glm::vec3 p1 = std::abs(axA.x) < 0.9f ? glm::normalize(glm::cross(axA, glm::vec3(1, 0, 0)))
                                                : glm::normalize(glm::cross(axA, glm::vec3(0, 1, 0)));
    const glm::vec3 p2 = glm::cross(axA, p1);
    for (const glm::vec3& u : {p1, p2}) {
        dummy = 0.0f;
        angularRow(A, B, u, -beta * glm::dot(e, u), dummy, -kFree, kFree);
    }
    const float angle = spinAngle(fa, fb, p);
    const float spinV = glm::dot(B.w - A.w, axA);
    if (p.angularLimitsEnabled) {
        const float lo = glm::radians(std::min(p.lowerAngle, p.upperAngle)), hi = glm::radians(std::max(p.lowerAngle, p.upperAngle));
        angularRow(A, B, axA, limitTarget(angle - lo, h, bounceFor(Joint::AngLow, spinV)), j.acc[Joint::AngLow], 0.0f, kFree);
        angularRow(A, B, -axA, limitTarget(hi - angle, h, bounceFor(Joint::AngHigh, -spinV)), j.acc[Joint::AngHigh], 0.0f, kFree);
    }
    if (p.angularActuator == Actuator::Motor && p.motorMaxTorque > 0.0f) {
        const float most = p.motorMaxTorque * h;
        angularRow(A, B, axA, p.angularVelocity, j.acc[Joint::AngMotor], -most, most);
    } else if (p.angularActuator == Actuator::Servo && p.servoMaxTorque > 0.0f) {
        const float most = p.servoMaxTorque * h;
        const float err = wrapAngle(glm::radians(p.targetAngle) - angle);
        const float want = std::clamp(err * 0.5f / h, -std::abs(p.angularSpeed), std::abs(p.angularSpeed));
        angularRow(A, B, axA, want, j.acc[Joint::AngMotor], -most, most);
    }
}

// A mover (BodyVelocity, AlignOrientation...) and the body it pushes.
struct ActiveMover {
    SceneNode* node;
    int        body;
    SceneNode* att0 = nullptr;   // constraint movers: Attachment0 / Attachment1
    SceneNode* att1 = nullptr;
};

// Parts welded together move as one: an "assembly". Movers push the whole thing.
struct Assembly {
    std::vector<int> bodies;
    float     mass = 0.0f;
    float     inertia = 0.0f;   // (one number: how hard it is to spin, roughly, any way round)
    glm::vec3 center{0.0f};
};

glm::vec3 assemblyVelocity(const std::vector<Body>& bodies, const Assembly& a) {
    glm::vec3 p(0.0f);
    for (int i : a.bodies) p += bodies[i].v / bodies[i].invMass;
    return a.mass > 0.0f ? p / a.mass : glm::vec3(0.0f);
}

void pushAssembly(std::vector<Body>& bodies, const Assembly& a, const glm::vec3& dv) {
    for (int i : a.bodies) bodies[i].v += dv;
}

void spinAssembly(std::vector<Body>& bodies, const Assembly& a, const glm::vec3& dw) {
    for (int i : a.bodies) {
        bodies[i].w += dw;
        bodies[i].v += glm::cross(dw, bodies[i].pos - a.center);   // (spinning about the middle)
    }
}

// One step (h seconds) of a mover on its assembly.
void applyMover(const ActiveMover& am, std::vector<Body>& bodies, const Assembly& a, float h) {
    using namespace Movers;
    const MoverProps& m = am.node->mover;
    Body& B = bodies[am.body];
    const float M = std::max(a.mass, 1e-4f), I = std::max(a.inertia, 1e-4f);
    const glm::quat attRot = am.att0 ? worldRot(am.att0) : B.rot;
    const glm::vec3 attPos = am.att0 ? glm::vec3(am.att0->worldMatrix()[3]) : B.pos;
    const float huge = 1e30f;
    switch (m.type) {
        case MoverType::BodyForce:
            pushAssembly(bodies, a, m.value * h / M);
            break;
        case MoverType::BodyThrust:   // pushes along the part's own directions, at Location
            applyImpulse(B, B.rot * m.location, (B.rot * m.value) * h);
            break;
        case MoverType::VectorForce: {
            const glm::vec3 f = m.relativeToAttachment ? attRot * m.value : m.value;
            applyImpulse(B, m.atCenterOfMass ? glm::vec3(0.0f) : attPos - B.pos, f * h);
            break;
        }
        case MoverType::Torque: {
            const glm::vec3 t = m.relativeToAttachment ? attRot * m.value : m.value;
            spinAssembly(bodies, a, t * h / I);
            break;
        }
        case MoverType::BodyVelocity: {   // reach Velocity on each axis it has force for
            const glm::vec3 dv = m.value - assemblyVelocity(bodies, a);
            pushAssembly(bodies, a, clampAxes(dv, m.maxAxes * h / M));
            break;
        }
        case MoverType::LinearVelocity: {
            const glm::vec3 want = m.relativeToAttachment ? attRot * m.value : m.value;
            pushAssembly(bodies, a, clampLength(want - assemblyVelocity(bodies, a), m.maxForce * h / M));
            break;
        }
        case MoverType::BodyPosition: {   // a spring to Position (P) with damping (D)
            const glm::vec3 v = assemblyVelocity(bodies, a), x = m.value - B.pos;
            glm::vec3 dv;
            for (int i = 0; i < 3; ++i) dv[i] = springDv(x[i], v[i], m.p, m.d, M, h);
            pushAssembly(bodies, a, clampAxes(dv, m.maxAxes * h / M));
            break;
        }
        case MoverType::AlignPosition: {   // head for the target, quicker the further away
            const glm::vec3 target = am.att1 ? glm::vec3(am.att1->worldMatrix()[3]) : m.value;
            const float resp = m.rigid ? 0.5f / h : m.responsiveness;
            glm::vec3 want = (target - attPos) * resp;
            if (m.maxVelocity > 0.0f && !m.rigid) want = clampLength(want, m.maxVelocity);
            const glm::vec3 dv = want - assemblyVelocity(bodies, a);
            pushAssembly(bodies, a, clampLength(dv, (m.rigid ? huge : m.maxForce) * h / M));
            break;
        }
        case MoverType::BodyAngularVelocity:
            spinAssembly(bodies, a, clampAxes(m.value - B.w, m.maxAxes * h / I));
            break;
        case MoverType::AngularVelocity: {
            const glm::vec3 want = m.relativeToAttachment ? attRot * m.value : m.value;
            spinAssembly(bodies, a, clampLength(want - B.w, m.maxForce * h / I));
            break;
        }
        case MoverType::BodyGyro: {   // a turning spring towards CFrame
            const glm::vec3 e = rotationError(B.rot, eulerQuat(m.rotation));
            glm::vec3 dw;
            for (int i = 0; i < 3; ++i) dw[i] = springDv(e[i], B.w[i], m.p, m.d, I, h);
            spinAssembly(bodies, a, clampAxes(dw, m.maxAxes * h / I));
            break;
        }
        case MoverType::AlignOrientation: {
            const glm::quat target = am.att1 ? worldRot(am.att1) : eulerQuat(m.rotation);
            const float resp = m.rigid ? 0.5f / h : m.responsiveness;
            glm::vec3 want = rotationError(attRot, target) * resp;
            if (m.maxVelocity > 0.0f && !m.rigid) want = clampLength(want, m.maxVelocity);
            spinAssembly(bodies, a, clampLength(want - B.w, (m.rigid ? huge : m.maxForce) * h / I));
            break;
        }
    }
}

// A part's id -> its place in `bodies` (an IdMap: filling it again each step asks for
// no memory once it's big enough). -1 = not a body.
class FlatIndex {
public:
    void clear() { m_map.clear(); }
    void set(uint64_t key, int value) { m_map.set(key, value); }
    int find(uint64_t key) const { const int* p = m_map.find(key); return p ? *p : -1; }
private:
    IdMap<int> m_map;
};

struct Zone { SceneNode* node; OBB box; };

// Everything a physics step works with, kept from step to step (one set per thread,
// so a server running several games at once doesn't mix them up): the lists are only
// emptied, never thrown away, so a step doesn't ask for memory once things settle.
struct StepScratch {
    std::vector<Body> bodies;
    FlatIndex index;
    std::vector<SceneNode*> constraintNodes, moverNodes, stack;
    std::vector<Zone> zones;
    std::vector<Joint> joints;
    std::vector<std::pair<int, int>> noCollide;   // sorted
    std::vector<ActiveMover> movers;
    std::vector<int> group;
    std::vector<char> breakableBody;
    std::vector<Contact> contacts;
    std::vector<int> near;
    BroadPhase broad;
    BroadPhase::Marks marks;
};
StepScratch& stepScratch() {
    thread_local StepScratch s;
    return s;
}
// The contacts of one step solved by Rust on every core (rust/src/contact_solver.rs): the
// same eight passes as the loop in stepParts, in the same order within each group of parts
// touching each other, so every part ends up exactly where the loop would put it
// (PhysicsCoresTests). The joints stay here: `jointPass(p)` runs after pass p's contacts,
// as in the loop. False (nothing changed) when it isn't built in or switched off; the
// loop then does it.
template <class JointPass>
bool solveContactsInRust(std::vector<Body>& bodies, std::vector<Contact>& contacts, const std::vector<Joint>& joints,
                         JointPass& jointPass) {
#if GB_HAS_RUST
    if (!Physics::useRustContactSolver() || contacts.empty()) return false;
    static thread_local std::vector<GbSolverBody> sb;
    static thread_local std::vector<GbSolverContact> sc;
    sb.resize(bodies.size());
    for (size_t i = 0; i < bodies.size(); ++i) {
        const Body& b = bodies[i];
        GbSolverBody& o = sb[i];
        std::memcpy(o.v, &b.v.x, sizeof o.v);
        std::memcpy(o.w, &b.w.x, sizeof o.w);
        o.inv_mass = b.invMass;
        if (b.dynamic) {
            const glm::mat3 I = b.invInertia();   // (what applyImpulse works out every time)
            for (int c = 0; c < 3; ++c)
                for (int r = 0; r < 3; ++r) o.inv_inertia[c * 3 + r] = I[c][r];
        } else {
            std::memset(o.inv_inertia, 0, sizeof o.inv_inertia);
        }
        o.dynamic = b.dynamic ? 1 : 0;
        o.in_joint = 0;
    }
    for (const Joint& j : joints) sb[j.a].in_joint = sb[j.b].in_joint = 1;
    sc.resize(contacts.size());
    for (size_t i = 0; i < contacts.size(); ++i) {
        const Contact& c = contacts[i];
        GbSolverContact& o = sc[i];
        o.a = c.a;
        o.b = c.b;
        std::memcpy(o.ra, &c.ra.x, 12);
        std::memcpy(o.rb, &c.rb.x, 12);
        std::memcpy(o.n, &c.n.x, 12);
        std::memcpy(o.t1, &c.t1.x, 12);
        std::memcpy(o.t2, &c.t2.x, 12);
        o.k_n = c.kN; o.k_t1 = c.kT1; o.k_t2 = c.kT2;
        o.bias = c.bias; o.mu = c.mu;
        o.jn = c.jn; o.jt1 = c.jt1; o.jt2 = c.jt2;
    }
    // Between passes the joints work on the real bodies: their parts' speeds go there and back.
    auto toBodies = [&](bool onlyJointed) {
        for (size_t i = 0; i < bodies.size(); ++i) {
            Body& b = bodies[i];
            if (!b.dynamic || (onlyJointed && !sb[i].in_joint)) continue;
            std::memcpy(&b.v.x, sb[i].v, sizeof sb[i].v);
            std::memcpy(&b.w.x, sb[i].w, sizeof sb[i].w);
        }
    };
    auto pass = [&](int p) {
        toBodies(true);
        jointPass(p);
        for (const Joint& j : joints)
            for (int i : {j.a, j.b}) {
                std::memcpy(sb[i].v, &bodies[i].v.x, sizeof sb[i].v);
                std::memcpy(sb[i].w, &bodies[i].w.x, sizeof sb[i].w);
            }
    };
    using Pass = decltype(pass);
    const GbJointPass thunk = [](void* ctx, int32_t p) {
        try { (*static_cast<Pass*>(ctx))(p); } catch (...) {}   // (nothing may be thrown into Rust)
    };
    // Below this many contacts, sharing them out costs more than it saves.
    constexpr size_t kThreadsFrom = 512;
    const int32_t r = gb_contact_solve(sb.data(), sb.size(), sc.data(), sc.size(), 8, kThreadsFrom,
                                       joints.empty() ? nullptr : thunk, &pass);
    if (r == GB_RUST_BAD_INPUT) return false;   // (nothing was touched: the loop does it)
    if (r != GB_RUST_OK) {
        // A bug in the Rust side: keep what it got to (a slightly weaker push for one step) and
        // use the loop from now on.
        std::fprintf(stderr, "[physics] the Rust contact solver failed (%d); using the C++ one from now on\n", r);
        Physics::useRustContactSolver() = false;
    }
    toBodies(false);
    for (size_t i = 0; i < contacts.size(); ++i) {
        contacts[i].jn = sc[i].jn;
        contacts[i].jt1 = sc[i].jt1;
        contacts[i].jt2 = sc[i].jt2;
    }
    return true;
#else
    (void)bodies; (void)contacts; (void)joints; (void)jointPass;
    return false;
#endif
}

// Finding which parts touch, shared between cores (rust/src/parallel_ffi.rs runs the tasks):
// the parts are split into runs, each core lists the touches of its runs in the usual order,
// and the lists are put back together in order, then the terrain's the same way. So the
// contacts come out exactly as from the plain loop. False (nothing done) when it isn't built
// in, is switched off, or there are too few parts to be worth it; the loop then does it.
template <class TouchesOf, class TerrainTouchesOf>
bool findTouchesOnCores(const std::vector<Body>& bodies, int terrainBody, std::vector<Contact>& contacts,
                        TouchesOf& touchesOf, TerrainTouchesOf& terrainTouchesOf) {
#if GB_HAS_RUST
    if (!Physics::useRustContactSolver()) return false;
    const int threads = gb_contact_solver_threads();
    if (threads < 2) return false;
    int moving = 0;
    for (const Body& b : bodies) moving += b.dynamic && b.solid;
    constexpr int kCoresFrom = 256;   // fewer loose parts than this: not worth sharing out
    if (moving < kCoresFrom) return false;
    struct Run {
        int from = 0, to = 0;
        std::vector<int> near;
        BroadPhase::Marks marks;
        std::vector<Contact> parts, terrain;
        bool failed = false;
    };
    static thread_local std::vector<Run> runs;
    // About four runs per core with the same number of loose parts each (some finish early).
    const int count = std::min(threads * 4, moving / 32);
    runs.resize((size_t)count);
    const int terrainEnd = terrainBody >= 0 ? terrainBody : 0;
    int seen = 0, at = 0;
    for (int r = 0; r < count; ++r) {
        Run& run = runs[(size_t)r];
        run.from = at;
        const int want = (int)((long long)moving * (r + 1) / count);
        while (at < (int)bodies.size() && (seen < want || r == count - 1)) {
            seen += bodies[(size_t)at].dynamic && bodies[(size_t)at].solid;
            ++at;
        }
        run.to = at;
    }
    struct Job { std::vector<Run>* runs; TouchesOf* touchesOf; TerrainTouchesOf* terrainTouchesOf; size_t bodies; int terrainEnd; };
    Job job{&runs, &touchesOf, &terrainTouchesOf, bodies.size(), terrainEnd};
    const GbTask task = [](void* ctx, size_t r) {
        Job& j = *static_cast<Job*>(ctx);
        Run& run = (*j.runs)[r];
        try {
            run.parts.clear();
            run.terrain.clear();
            run.failed = false;
            run.marks.ready(j.bodies);
            for (int i = run.from; i < run.to; ++i) (*j.touchesOf)(i, run.near, run.marks, run.parts);
            for (int i = run.from; i < run.to && i < j.terrainEnd; ++i) (*j.terrainTouchesOf)(i, run.terrain);
        } catch (...) {   // (nothing may be thrown into Rust: the loop does it again instead)
            run.failed = true;
        }
    };
    if (gb_parallel_for(runs.size(), task, &job) != GB_RUST_OK) return false;
    for (const Run& run : runs)
        if (run.failed) return false;
    for (const Run& run : runs) contacts.insert(contacts.end(), run.parts.begin(), run.parts.end());
    for (const Run& run : runs) contacts.insert(contacts.end(), run.terrain.begin(), run.terrain.end());
    return true;
#else
    (void)bodies; (void)terrainBody; (void)contacts; (void)touchesOf; (void)terrainTouchesOf;
    return false;
#endif
}

bool noCollision(const std::vector<std::pair<int, int>>& sorted, int a, int b) {
    return std::binary_search(sorted.begin(), sorted.end(), std::make_pair(std::min(a, b), std::max(a, b)));
}

} // namespace

// ============================================================================

void Physics::stepParts(Scene& scene, float dt, std::vector<uint64_t>& fallen) {
    // ---- 1. Bodies ------------------------------------------------------------
    const CollisionGroups& groups = scene.world().collisionGroups;
    const bool useGroups = !groups.onlyDefault() || !groups.collides(0, 0);
    StepScratch& S = stepScratch();
    // Last step's contacts between two parts (m_contactMemory is sorted by pair).
    auto rememberedRange = [this](uint64_t pair) {
        const auto lo = std::lower_bound(m_contactMemory.begin(), m_contactMemory.end(), pair,
                                         [](const ContactMemory& m, uint64_t p) { return m.pair < p; });
        auto hi = lo;
        while (hi != m_contactMemory.end() && hi->pair == pair) ++hi;
        return std::make_pair(m_contactMemory.data() + (lo - m_contactMemory.begin()), m_contactMemory.data() + (hi - m_contactMemory.begin()));
    };
    auto rememberedPair = [&](uint64_t pair) { const auto r = rememberedRange(pair); return r.first != r.second; };
    std::vector<Body>& bodies = S.bodies;
    FlatIndex& index = S.index;
    std::vector<SceneNode*>& constraintNodes = S.constraintNodes;
    std::vector<SceneNode*>& moverNodes = S.moverNodes;
    std::vector<Zone>& zones = S.zones;
    bodies.clear(); index.clear(); constraintNodes.clear(); moverNodes.clear(); zones.clear();
    SprungWheels& sprung = scene.vehicles().sprung();
    // The gather just before this found no loose part (it walks everything this walk does,
    // and more, and calls a part loose the same way), and nothing has gone into or out of the
    // game since: nothing to move, like the "nothing dynamic" stop below, without walking
    // every part again. (Once only: a second step without a new gather walks as usual.)
    const bool stillAfterGather = m_gatheredStill && gatheredFor(scene);
    m_gatheredStill = false;
    if (stillAfterGather) { sprung.prepare(scene, dt); return; }
    // What could be a body: found first, and only made into bodies if something can move
    // (a map where every part is anchored, like most imported ones, has nothing to step).
    // Each entry carries its parent's world matrix and whether a loose part is above it,
    // worked out on the way down instead of walking back up for every part.
    struct Todo { SceneNode* node; glm::mat4 parentWorld; bool looseAbove; };
    struct Candidate { SceneNode* node; glm::mat4 world; bool dynamic; };
    static thread_local std::vector<Todo> stack;
    static thread_local std::vector<Candidate> candidates;
    stack.clear();
    candidates.clear();
    if (SceneNode* root = scene.root()) stack.push_back({root, glm::mat4(1.0f), false});
    bool anyDynamic = false;
    while (!stack.empty()) {
        const Todo here = stack.back();
        stack.pop_back();
        SceneNode* n = here.node;
        // "Visible" only hides drawing for constraints; hidden parts are switched off.
        if (n->isConstraint()) { if (n->enabled) constraintNodes.push_back(n); continue; }
        if (n->isMover()) { if (n->enabled) moverNodes.push_back(n); continue; }
        if (!n->visible || n->isViewportFrame()) continue;   // (a ViewportFrame's parts don't fall)
        if (scene.isCharacterRoot(n->id)) continue;           // (the character: none of it is walked)
        if (sprung.isWheel(scene, n)) continue;   // (wheels on springs: SprungWheels moves them)
        const glm::mat4 world = n->parent ? n->worldMatrixUnder(here.parentWorld) : n->worldMatrix();
        const bool loose = here.looseAbove || (n->isPart() && !n->anchored);
        for (auto& c : n->children) stack.push_back({c.get(), world, loose});
        if (!n->isPart() || n->internal) continue;
        if (n->isForceZone() && n->enabled) zones.push_back({n, Physics::obbAt(n->primitiveType, world)});
        bool dynamic = !n->anchored && !here.looseAbove;
        if (dynamic && mayMove && !mayMove(n)) dynamic = false;   // (someone else moves it: network ownership)
        if (!dynamic && !n->canCollide) {
            // Only matters as an anchor for constraints.
            bool used = false;
            for (auto& c : n->children) if (c->isAttachment()) used = true;
            if (!used) continue;
        }
        candidates.push_back({n, world, dynamic});
        anyDynamic = anyDynamic || dynamic;
    }
    if (!anyDynamic) { sprung.prepare(scene, dt); return; }   // (forgets this frame's wheels)
    for (const Candidate& c : candidates) {
        index.set(c.node->id, (int)bodies.size());
        bodies.push_back(makeBody(c.node, c.dynamic, c.world));
        if (useGroups) bodies.back().group = groups.slotOf(c.node->collisionGroup);
    }
    // The terrain is one more body that never moves (it isn't in `index`, so no
    // joint uses it, and it's not "solid" so the part-vs-part loop skips it: its
    // contacts are made separately below).
    const Terrain& terrain = scene.terrain();
    const int terrainBody = terrain.empty() ? -1 : (int)bodies.size();
    if (terrainBody >= 0) {
        Body t;
        t.solid = false;
        t.friction = 0.6f;
        t.elasticity = 0.1f;
        bodies.push_back(t);
    }

    // ---- 2. Joints --------------------------------------------------------------
    auto bodyOfAttachment = [&](uint64_t attId, glm::vec3& worldPos, glm::vec3& worldAxis, glm::quat* worldTurn = nullptr) -> int {
        SceneNode* att = scene.findById(attId);
        if (!att || !att->parent) return -1;
        glm::mat4 m = att->worldMatrix();
        worldPos = glm::vec3(m[3]);
        worldAxis = glm::normalize(glm::vec3(m[0]) + glm::vec3(1e-9f));
        if (worldTurn) *worldTurn = Movers::worldRot(att);
        return index.find(att->parent->id);
    };
    std::vector<Joint>& joints = S.joints;
    std::vector<std::pair<int, int>>& noCollide = S.noCollide;
    joints.clear(); noCollide.clear();
    // A part riding inside a loose part (a car's seat, its bonnet) doesn't bump into the part
    // carrying it: it only moves with it after the step, so in the middle of one it'd be in
    // the way (a car's springs couldn't lift it).
    for (int i = 0; i < (int)bodies.size(); ++i) {
        if (bodies[i].dynamic || !bodies[i].node) continue;
        for (const SceneNode* p = bodies[i].node->parent; p; p = p->parent)
            if (p->isPart() && !p->anchored) {
                const int k = index.find(p->id);
                if (k >= 0 && bodies[k].dynamic) noCollide.push_back({std::min(i, k), std::max(i, k)});
                break;
            }
    }
    for (SceneNode* cn : constraintNodes) {
        Joint j;
        j.node = cn;
        j.type = cn->constraintType;
        glm::vec3 pa, pb, axa, axb;
        if (j.type == ConstraintType::NoCollision) {   // two parts that pass through each other, nothing more
            const int ia = index.find(cn->ref0), ib = index.find(cn->ref1);
            if (ia >= 0 && ib >= 0 && ia != ib) noCollide.push_back({std::min(ia, ib), std::max(ia, ib)});
            continue;
        }
        if (j.type == ConstraintType::Weld) {
            const int ia = index.find(cn->ref0), ib = index.find(cn->ref1);
            if (ia < 0 || ib < 0 || ia == ib) continue;
            j.a = ia; j.b = ib;
            Body &A = bodies[j.a], &B = bodies[j.b];
            if (cn->legacyJoint) {
                // Weld / Motor6D: where C0 and C1 say, not where they happen to be.
                const glm::mat4 a = cn->jointC0 * (cn->legacyJoint >= 2 && cn->currentAngle != 0.0f
                                                       ? glm::rotate(glm::mat4(1.0f), cn->currentAngle, glm::vec3(0, 0, 1))
                                                       : glm::mat4(1.0f)) * cn->jointXform;
                auto rotOf = [](const glm::mat4& m) {
                    glm::mat3 r(m);
                    for (int i = 0; i < 3; ++i) r[i] = glm::normalize(r[i]);
                    return glm::quat_cast(r);
                };
                cn->jointA = glm::vec3(a[3]);
                cn->jointB = glm::vec3(cn->jointC1[3]);
                const glm::quat q = rotOf(a) * glm::inverse(rotOf(cn->jointC1));
                cn->jointRot = {q.x, q.y, q.z, q.w};
                cn->jointReady = true;
            } else if (!cn->jointReady) {
                // Remember how the two parts sit relative to each other right now.
                glm::vec3 mid = (A.pos + B.pos) * 0.5f;
                cn->jointA = glm::inverse(A.rot) * (mid - A.pos);
                cn->jointB = glm::inverse(B.rot) * (mid - B.pos);
                glm::quat q = glm::inverse(A.rot) * B.rot;
                cn->jointRot = {q.x, q.y, q.z, q.w};
                cn->jointReady = true;
            }
            j.la = cn->jointA; j.lb = cn->jointB;
            j.rel = glm::quat(cn->jointRot.w, cn->jointRot.x, cn->jointRot.y, cn->jointRot.z);
        } else {
            glm::quat ta, tb;
            j.a = bodyOfAttachment(cn->ref0, pa, axa, &ta);
            j.b = bodyOfAttachment(cn->ref1, pb, axb, &tb);
            if (j.a < 0 || j.b < 0 || j.a == j.b) continue;
            Body &A = bodies[j.a], &B = bodies[j.b];
            j.la = glm::inverse(A.rot) * (pa - A.pos);
            j.lb = glm::inverse(B.rot) * (pb - B.pos);
            j.axisA = glm::inverse(A.rot) * axa;
            j.axisB = glm::inverse(B.rot) * axb;
            j.qa = glm::inverse(A.rot) * ta;
            j.qb = glm::inverse(B.rot) * tb;
            // A prismatic joint keeps the two attachments turned the same way.
            j.rel = j.qa * glm::inverse(j.qb);
            if (!usesJointProps(j.type)) {
                if (cn->length < 0.0f) cn->length = glm::length(pb - pa);   // "as placed"
                j.length = cn->length;
            }
        }
        if (!bodies[j.a].dynamic && !bodies[j.b].dynamic) continue;
        // (a plane, a torsion spring or a line force don't stop their parts bumping, like Roblox)
        if (j.type == ConstraintType::Weld || j.type == ConstraintType::Hinge ||
            (usesJointProps(j.type) && j.type != ConstraintType::Plane && j.type != ConstraintType::TorsionSpring &&
             j.type != ConstraintType::LineForce))
            noCollide.push_back({std::min(j.a, j.b), std::max(j.a, j.b)});
        // A running motor keeps things awake; a connected body wakes its partner.
        const JointProps& jp = cn->joint;
        bool motorOn = (j.type == ConstraintType::Hinge && cn->motorTorque > 0.0f && cn->motorSpeed != 0.0f) ||
                       (jointSlides(j.type) && jp.actuator == Actuator::Motor && jp.motorMaxForce > 0.0f && jp.velocity != 0.0f) ||
                       (j.type == ConstraintType::Cylindrical && jp.angularActuator == Actuator::Motor &&
                        jp.motorMaxTorque > 0.0f && jp.angularVelocity != 0.0f) ||
                       // (a servo that hasn't got there yet: a script may have just moved its target)
                       (jointSlides(j.type) && jp.actuator == Actuator::Servo && jp.servoMaxForce > 0.0f &&
                        std::abs(jp.targetPosition - jp.currentPosition) > 0.01f) ||
                       (j.type == ConstraintType::Cylindrical && jp.angularActuator == Actuator::Servo &&
                        jp.servoMaxTorque > 0.0f && std::abs(wrapAngle(glm::radians(jp.targetAngle - jp.currentAngle))) > 0.01f) ||
                       (j.type == ConstraintType::LineForce && jp.lineMagnitude != 0.0f) ||
                       (j.type == ConstraintType::Rope && jp.winchEnabled && std::abs(cn->length - jp.winchTarget) > 0.01f);
        if (motorOn || bodies[j.a].awake || bodies[j.b].awake) {
            bodies[j.a].awake = bodies[j.b].awake = true;
        }
        joints.push_back(j);
    }
    std::sort(noCollide.begin(), noCollide.end());   // (looked up below with noCollision)

    // ---- 2b. Movers, and the welded assemblies they push ---------------------------
    std::vector<ActiveMover>& movers = S.movers;
    movers.clear();
    for (SceneNode* mn : moverNodes) {
        ActiveMover am{mn, -1};
        SceneNode* part = mn->parent;
        if (!isBodyMover(mn->mover.type)) {
            am.att0 = mn->ref0 ? scene.findById(mn->ref0) : nullptr;
            am.att1 = mn->ref1 ? scene.findById(mn->ref1) : nullptr;
            if (am.att0 && !am.att0->isAttachment()) am.att0 = nullptr;
            if (am.att1 && !am.att1->isAttachment()) am.att1 = nullptr;
            if (am.att0) part = am.att0->parent;   // (no Attachment0: the part it's in)
        }
        // Parts inside a loose part ride along with it: push that one.
        for (; part; part = part->parent) {
            if (const int k = index.find(part->id); k >= 0) { am.body = k; break; }
        }
        if (am.body < 0 || !bodies[am.body].dynamic) continue;
        movers.push_back(am);
    }
    std::vector<int>& group = S.group;
    group.assign(bodies.size(), -1);
    std::vector<Assembly> assemblies;
    if (!movers.empty()) {
        std::vector<int> link(bodies.size());
        for (int i = 0; i < (int)link.size(); ++i) link[i] = i;
        std::function<int(int)> top = [&](int i) { return link[i] == i ? i : link[i] = top(link[i]); };
        for (const Joint& j : joints)
            if (j.type == ConstraintType::Weld && bodies[j.a].dynamic && bodies[j.b].dynamic) link[top(j.a)] = top(j.b);
        std::unordered_map<int, int> which;
        for (const ActiveMover& am : movers) {
            const int t = top(am.body);
            if (which.count(t)) continue;
            which[t] = (int)assemblies.size();
            assemblies.emplace_back();
        }
        for (int i = 0; i < (int)bodies.size(); ++i) {
            if (!bodies[i].dynamic) continue;
            auto it = which.find(top(i));
            if (it == which.end()) continue;
            group[i] = it->second;
            Assembly& a = assemblies[it->second];
            a.bodies.push_back(i);
            const float m = 1.0f / bodies[i].invMass;
            a.mass += m;
            a.center += bodies[i].pos * m;
        }
        for (Assembly& a : assemblies) {
            if (a.mass > 0.0f) a.center /= a.mass;
            for (int i : a.bodies) {
                const Body& b = bodies[i];
                const glm::vec3 il = 1.0f / b.invInertiaLocal;
                a.inertia += (il.x + il.y + il.z) / 3.0f + glm::dot(b.pos - a.center, b.pos - a.center) / b.invMass;
            }
            for (int i : a.bodies) { bodies[i].awake = true; bodies[i].node->sleepTime = 0.0f; }   // (pushed things don't nod off)
        }
    }

    const float g = scene.world().gravity;
    const float air = std::clamp(scene.world().airDensity, 0.0f, 10.0f);
    const glm::vec3 wind = scene.world().globalWind;
    // A tornado or a downburst (Storms.h): the wind is different at every spot, and
    // the air in it (thick with rain, dust and flying bits) hits much harder.
    const bool storm = Storms::active(scene);
    const float stormAir = storm ? std::max(air, 0.0012f) : air;
    // Keep rigid-body integration close to 240 Hz even when a frame is slow.
    // The former eight-step ceiling dropped the simulation rate below 240 Hz
    // whenever a frame took longer than 1/30 s, making fast impacts and stacked
    // bodies noticeably less stable. The bounded twelve-step ceiling covers
    // frames down to roughly 20 FPS without allowing an unbounded catch-up spiral.
    const int   substeps = std::clamp((int)std::ceil(dt * 240.0f - 0.01f), 2, 12);
    const float h = dt / substeps;

    smashes.clear();
    knocks.clear();
    std::vector<char>& breakableBody = S.breakableBody;
    breakableBody.assign(bodies.size(), 0);
    for (size_t i = 0; i < bodies.size(); ++i) breakableBody[i] = bodies[i].node && Shatter::breakable(*bodies[i].node);
    BroadPhase& broad = S.broad;

    // Cars with wheels on springs (SprungWheels.h): the ground under each wheel, once a frame.
    std::vector<std::pair<SprungWheels::Car*, int>> cars;
    for (SprungWheels::Car* car : sprung.prepare(scene, dt)) {
        const int k = index.find(car->chassis->id);
        if (k < 0 || !bodies[k].dynamic) continue;
        if (car->throttle != 0.0f || car->steer != 0.0f) { bodies[k].awake = true; car->chassis->sleepTime = 0.0f; }
        cars.push_back({car, k});
    }

    for (int step = 0; step < substeps; ++step) {
        // ---- 3. Gravity + springs ----------------------------------------------
        // Water first: it wakes up what's in it, so gravity below pulls those too.
        if (scene.water().active())
            for (auto& b : bodies)
                if (b.dynamic) floatIn(b, scene.water(), g, h, scene);
        for (auto& b : bodies)
            if (b.dynamic && b.awake) {
                b.v.y -= g * h;
                b.w *= std::max(0.0f, 1.0f - 0.05f * h);        // a little rolling resistance
            }
        // Air (workspace.AirDensity, like Roblox's): a part moving through the air, or
        // standing in the wind (workspace.GlobalWind), is pushed by it, more the faster
        // it goes and the bigger its side facing the air. Real-world strength, so a
        // brick hardly notices, but a light, wide thing (a foam sheet, a balloon, a
        // leaf) drifts down slowly and gets blown about.
        if (stormAir > 0.0f)
            for (auto& b : bodies) {
                if (!b.dynamic || !b.solid) continue;
                const glm::vec3 vrel = b.v - (storm ? Storms::windAt(scene, b.pos) : wind);
                const float speed = glm::length(vrel);
                if (speed < 0.5f) continue;
                const glm::vec3 dir = vrel / speed;
                const float area = airArea(b, dir);
                // 0.5 x air density x drag (about 1 for a blunt shape) x area x speed²
                const float push = 0.5f * (storm ? stormAir * Storms::airBoost(scene, b.pos) : air) * area * speed * speed * h * b.invMass;
                if (push < 1e-4f) continue;
                if (!b.awake) {   // (only wind strong enough to really move it wakes a resting part)
                    if (push < g * h * 0.3f) continue;
                    b.awake = true; b.node->sleepTime = 0.0f;
                }
                b.v -= dir * std::min(push, speed * 0.5f);   // (never more than halves the speed in a step: no flipping back)
            }
        // An earthquake (Storms.h): the ground is thrown about under everything loose.
        // Seen from the ground, that is everything being pushed the other way.
        if (storm && (scene.storms().quake > 0.0f || Disasters::any(scene))) {
            for (auto& b : bodies) {
                if (!b.dynamic || glm::length(b.v) > 30.0f) continue;   // (things flying through the air don't feel the ground)
                const glm::vec3 jolt = -Storms::groundJolt(scene, b.pos);   // (with the Disasters service's quakes)
                if (glm::length(jolt) < 1e-3f) continue;
                const bool strong = glm::length(jolt) > g * 0.25f;
                if (!b.awake) {
                    if (!strong) continue;
                    b.awake = true; b.node->sleepTime = 0.0f;
                }
                b.v += jolt * h;
            }
        }
        // Force zones: wind, push and pull on whatever loose part is inside one.
        for (const Zone& z : zones)
            for (auto& b : bodies) {
                if (!b.dynamic || !inside(z.box, b.pos, 0.0f)) continue;
                if (!b.awake) { b.awake = true; b.node->sleepTime = 0.0f; }
                b.v += Physics::zonePush(z.node, z.box, b.pos) * h;
            }
        for (const ActiveMover& am : movers)
            if (group[am.body] >= 0) applyMover(am, bodies, assemblies[group[am.body]], h);
        for (auto& [car, k] : cars) {   // springs and tyres push each car's chassis
            Body& B = bodies[k];
            if (!B.awake) continue;
            SprungWheels::Body cb{B.pos, B.rot, B.v, B.w, B.invMass, B.invInertia()};
            SprungWheels::step(*car, cb, h, g);
            B.v = cb.v;
            B.w = cb.w;
        }
        for (auto& j : joints) {
            if (j.type != ConstraintType::Spring) continue;
            Body &A = bodies[j.a], &B = bodies[j.b];
            glm::vec3 ra = A.rot * j.la, rb = B.rot * j.lb;
            glm::vec3 d = (B.pos + rb) - (A.pos + ra);
            float len = glm::length(d);
            if (len < 1e-5f) continue;
            glm::vec3 dir = d / len;
            float relV = glm::dot(B.velocityAt(B.pos + rb) - A.velocityAt(A.pos + ra), dir);
            float f = j.node->stiffness * (len - j.length) + j.node->damping * relV;
            glm::vec3 imp = dir * f * h;
            applyImpulse(A, ra, imp);
            applyImpulse(B, rb, -imp);
            j.imp += imp;
        }
        for (auto& j : joints) {
            const JointProps& p = j.node->joint;
            Body &A = bodies[j.a], &B = bodies[j.b];
            if (j.type == ConstraintType::Rope && p.winchEnabled) {
                // The winch reels the rope towards WinchTarget, WinchSpeed studs a second at most.
                const float step = std::max(0.0f, p.winchSpeed) * h;
                j.length += std::clamp(std::max(0.0f, p.winchTarget) - j.length, -step, step);
                j.node->length = j.length;
            } else if (j.type == ConstraintType::LineForce) {
                // Along the line between the two attachments: Attachment0 is pulled towards
                // Attachment1 (a negative Magnitude pushes it away).
                const glm::vec3 ra = A.rot * j.la, rb = B.rot * j.lb;
                const glm::vec3 d = (B.pos + rb) - (A.pos + ra);
                const float len = glm::length(d);
                if (len < 1e-4f) continue;
                float f = p.lineMagnitude;
                if (p.inverseSquareLaw) f /= std::max(len * len, 1e-2f);
                f = std::clamp(f, -p.lineMaxForce, p.lineMaxForce);
                const glm::vec3 imp = d / len * f * h;
                applyImpulse(A, p.applyAtCenterOfMass ? glm::vec3(0.0f) : ra, imp);
                if (p.reactionForceEnabled) applyImpulse(B, p.applyAtCenterOfMass ? glm::vec3(0.0f) : rb, -imp);
                if (A.dynamic) A.awake = true;
            } else if (j.type == ConstraintType::TorsionSpring) {
                // Turns the two secondary axes (Y) back into line: Stiffness x angle, less Damping x spin.
                const glm::vec3 ya = (A.rot * j.qa) * glm::vec3(0, 1, 0), yb = (B.rot * j.qb) * glm::vec3(0, 1, 0);
                const glm::vec3 c = glm::cross(yb, ya);
                const float sn = glm::length(c);
                if (sn < 1e-5f) continue;
                const glm::vec3 u = c / sn;
                const float angle = std::atan2(sn, glm::dot(ya, yb));
                const glm::mat3 IA = A.dynamic ? A.invInertia() : glm::mat3(0.0f);
                const glm::mat3 IB = B.dynamic ? B.invInertia() : glm::mat3(0.0f);
                const float k = glm::dot(u, IA * u) + glm::dot(u, IB * u);
                if (k < 1e-9f) continue;
                const float most = std::max(0.0f, p.maxTorque) * h;
                const float lambda = std::clamp(Movers::springDv(angle, glm::dot(B.w - A.w, u), std::max(0.0f, j.node->stiffness),
                                                                 std::max(0.0f, j.node->damping), 1.0f / k, h) / k, -most, most);
                if (A.dynamic) A.w -= IA * u * lambda;
                if (B.dynamic) B.w += IB * u * lambda;
            }
        }

        // ---- 4. Contacts ----------------------------------------------------------
        std::vector<Contact>& contacts = S.contacts;
        contacts.clear();
        // Which bodies might touch (only those near each other: see BroadPhase), then
        // the same checks in the same order as checking every pair.
        broad.build(bodies);
        // The touches between part i and the parts after it (and every anchored one), in
        // the order checking every pair would find them.
        auto touchesOf = [&](int i, std::vector<int>& near, BroadPhase::Marks& marks, std::vector<Contact>& out) {
            if (!bodies[i].dynamic || !bodies[i].solid) return;
            broad.near(bodies, i, near, marks);
            for (int k : near) {
                if (k == i || !bodies[k].solid) continue;
                if (bodies[k].dynamic && k < i) continue;              // each dynamic pair once
                const Body &A = bodies[i], &B = bodies[k];
                if (!A.awake && (!B.dynamic || !B.awake)) continue;
                if (A.aabbMax.x < B.aabbMin.x || A.aabbMin.x > B.aabbMax.x || A.aabbMax.y < B.aabbMin.y ||
                    A.aabbMin.y > B.aabbMax.y || A.aabbMax.z < B.aabbMin.z || A.aabbMin.z > B.aabbMax.z)
                    continue;
                if (noCollision(noCollide, i, k)) continue;
                if (useGroups && !groups.collides(A.group, B.group)) continue;   // collision groups that pass through
                if (A.hull || B.hull)          hullPair(i, k, A, B, out);
                else if (A.sphere && B.sphere) sphereSphere(i, k, A, B, out);
                else if (A.sphere && B.cylinder) sphereCylinder(i, k, A, B, out, true);
                else if (B.sphere && A.cylinder) sphereCylinder(k, i, B, A, out, false);
                else if (A.sphere)             sphereBox(i, k, A, B, out, true);
                else if (B.sphere)             sphereBox(k, i, B, A, out, false);
                else if (A.cylinder)           cylinderBox(i, k, A, B.obb(), out, true);   // (two cylinders: the other one as a box)
                else if (B.cylinder)           cylinderBox(k, i, B, A.obb(), out, false);
                else                           boxBox(i, k, A, B, out);
            }
        };
        // Against the terrain: a ball touches where it dips under the ground, a box
        // wherever its corners (and the middles of its bottom edges) do.
        auto terrainTouchesOf = [&](int i, std::vector<Contact>& out) {
            const Body& A = bodies[i];
            if (!A.dynamic || !A.solid || !A.awake) return;
            if (useGroups && !groups.collides(A.group, 0)) return;   // its group passes through the terrain (Default)
            float top;
            if (!terrain.highestUnder(A.aabbMin.x, A.aabbMin.z, A.aabbMax.x, A.aabbMax.z, top) || top < A.aabbMin.y) return;
            auto touch = [&](const glm::vec3& p) {
                float g;
                if (!terrain.heightAt(p.x, p.z, g) || p.y >= g) return;
                const glm::vec3 n = terrain.normalAt(p.x, p.z);
                out.push_back({i, terrainBody, p, n, (g - p.y) * n.y});
            };
            if (A.sphere) {
                float g;
                if (!terrain.heightAt(A.pos.x, A.pos.z, g)) return;
                const glm::vec3 n = terrain.normalAt(A.pos.x, A.pos.z);
                const float dist = (A.pos.y - g) * n.y;
                if (dist < A.radius) out.push_back({i, terrainBody, A.pos - n * A.radius, n, A.radius - dist});
                return;
            }
            if (A.cylinder) {
                // Its lowest point at each end (exactly: so it rolls smoothly downhill),
                // and round both rims (standing on an end).
                const glm::vec3 ax = A.axisY(), up = terrain.normalAt(A.pos.x, A.pos.z);
                glm::vec3 down = -(up - ax * glm::dot(up, ax));
                const float dl = glm::length(down);
                glm::vec3 u = glm::normalize(glm::cross(ax, std::abs(ax.x) < 0.9f ? glm::vec3(1, 0, 0) : glm::vec3(0, 1, 0)));
                glm::vec3 v = glm::cross(ax, u);
                for (float s : {-1.0f, 1.0f}) {
                    const glm::vec3 end = A.pos + ax * (A.half.y * s);
                    if (dl > 0.2f) touch(end + down / dl * A.radius);
                    for (int k = 0; k < 8; ++k) {
                        const float ang = (float)k * 0.785398f;
                        touch(end + (u * std::cos(ang) + v * std::sin(ang)) * A.radius);
                    }
                }
                return;
            }
            if (A.hull) {   // a mesh: its real corners
                static thread_local std::vector<glm::vec3> pts;
                pts.clear();
                A.convex().points(pts);
                for (const glm::vec3& p : pts) touch(p);
                return;
            }
            glm::vec3 corners[8];
            boxCorners(A.obb(), corners);
            for (const glm::vec3& p : corners) touch(p);
        };
        // Every part in turn (shared between cores when there are many: rust/src/parallel_ffi.rs,
        // each core listing a run of parts, put back together in order, so the contacts come out
        // exactly as from the plain loop).
        if (!findTouchesOnCores(bodies, terrainBody, contacts, touchesOf, terrainTouchesOf)) {
            BroadPhase::Marks& marks = S.marks;
            marks.ready(bodies.size());
            for (int i = 0; i < (int)bodies.size(); ++i) touchesOf(i, S.near, marks, contacts);
            if (terrainBody >= 0)
                for (int i = 0; i < terrainBody; ++i) terrainTouchesOf(i, contacts);
        }

        for (auto& c : contacts) {
            Body &A = bodies[c.a], &B = bodies[c.b];
            // Hit hard enough to break (Breakable parts, Shatter.h)?
            if (A.node && B.node && (breakableBody[c.a] || breakableBody[c.b])) {
                const float hitSpeed = -glm::dot(A.velocityAt(c.p) - B.velocityAt(c.p), c.n);
                for (int side = 0; side < 2; ++side) {
                    const int bi = side == 0 ? c.a : c.b;
                    if (!breakableBody[bi]) continue;
                    SceneNode* bn = bodies[bi].node;
                    if (hitSpeed < Shatter::breakSpeed(*bn)) continue;
                    if (std::none_of(smashes.begin(), smashes.end(), [&](const Smash& x) { return x.id == bn->id; }))
                        smashes.push_back({bn->id, c.p, hitSpeed});
                }
            }
            // A new knock (they weren't touching a moment ago): something to hear.
            if (A.node && knocks.size() < 64) {
                const float hitSpeed = -glm::dot(A.velocityAt(c.p) - B.velocityAt(c.p), c.n);
                if (hitSpeed > 3.0f && !rememberedPair(pairKey(A, B)) &&
                    std::none_of(knocks.begin(), knocks.end(), [&](const Knock& k) { return k.a == A.node->id && k.b == (B.node ? B.node->id : 0); }))
                    knocks.push_back({A.node->id, B.node ? B.node->id : 0, c.p, hitSpeed, A.invMass > 0.0f ? 1.0f / A.invMass : 0.0f});
            }
            if (B.dynamic && !B.awake && A.awake) B.awake = true;   // bumped: wake up
            if (A.dynamic && !A.awake && B.awake && B.dynamic) A.awake = true;
            c.ra = c.p - A.pos;
            c.rb = c.p - B.pos;
            c.t1 = std::abs(c.n.x) < 0.9f ? glm::normalize(glm::cross(c.n, glm::vec3(1, 0, 0)))
                                          : glm::normalize(glm::cross(c.n, glm::vec3(0, 1, 0)));
            c.t2 = glm::cross(c.n, c.t1);
            c.kN  = effMass(A, B, c.ra, c.rb, c.n);
            c.kT1 = effMass(A, B, c.ra, c.rb, c.t1);
            c.kT2 = effMass(A, B, c.ra, c.rb, c.t2);
            c.mu  = std::sqrt(A.friction * B.friction);
            float vn = glm::dot(A.velocityAt(c.p) - B.velocityAt(c.p), c.n);
            float e = std::max(A.elasticity, B.elasticity);
            // Weights (CustomPhysicalProperties): a weighted mix instead, like Roblox's.
            if (A.frictionWeight != 1.0f || B.frictionWeight != 1.0f) {
                const float w = A.frictionWeight + B.frictionWeight;
                if (w > 1e-6f) c.mu = (A.friction * A.frictionWeight + B.friction * B.frictionWeight) / w;
            }
            if (A.elasticityWeight != 1.0f || B.elasticityWeight != 1.0f) {
                const float w = A.elasticityWeight + B.elasticityWeight;
                if (w > 1e-6f) e = (A.elasticity * A.elasticityWeight + B.elasticity * B.elasticityWeight) / w;
            }
            c.bias = 0.25f / h * std::max(c.depth - 0.01f, 0.0f);
            if (vn < -1.5f) c.bias = std::max(c.bias, -e * vn);
        }
        // Warm start: each contact begins pushing as hard as it did last step, so
        // the solver only has to fix what changed. Without it a tall stack never
        // quite settles (it shuffles and slowly topples) and boxes creep down slopes.
        for (auto& c : contacts) {
            Body &A = bodies[c.a], &B = bodies[c.b];
            const auto [from, to] = rememberedRange(pairKey(A, B));
            if (from == to) continue;
            // The one from last step in (nearly) the same spot on the part.
            const glm::vec3 local = glm::inverse(A.rot) * c.ra;
            const Physics::ContactMemory* was = nullptr;
            float best = 0.15f * 0.15f;
            for (const Physics::ContactMemory* mp = from; mp != to; ++mp) {
                const Physics::ContactMemory& m = *mp;
                const glm::vec3 d = m.local - local;
                if (glm::dot(d, d) < best && glm::dot(m.n, c.n) > 0.95f) { best = glm::dot(d, d); was = &m; }
            }
            if (!was) continue;
            c.jn = was->jn;
            const float maxF = c.mu * c.jn;
            c.jt1 = std::clamp(was->jt1, -maxF, maxF);
            c.jt2 = std::clamp(was->jt2, -maxF, maxF);
            const glm::vec3 j = c.n * c.jn + c.t1 * c.jt1 + c.t2 * c.jt2;
            applyImpulse(A, c.ra, j);
            applyImpulse(B, c.rb, -j);
        }

        // ---- 5. Solve (sequential impulses) ------------------------------------
        // One pass over the joints (the same whichever code does the contacts).
        auto jointPass = [&](int iter) {
            for (auto& j : joints) {
                Body &A = bodies[j.a], &B = bodies[j.b];
                // How much this joint pushes B (or A) this pass, whichever way it leaves the loop below.
                struct Measure {
                    Joint& j; const Body &A, &B; glm::vec3 va, vb;
                    ~Measure() {
                        if (B.dynamic) j.imp += (B.v - vb) / B.invMass;
                        else if (A.dynamic) j.imp -= (A.v - va) / A.invMass;
                    }
                } measure{j, A, B, A.v, B.v};
                glm::vec3 ra = A.rot * j.la, rb = B.rot * j.lb;
                glm::vec3 pa = A.pos + ra, pb = B.pos + rb;
                const float beta = 0.2f / h;

                if (j.type == ConstraintType::Rope || j.type == ConstraintType::Rod) {
                    glm::vec3 d = pb - pa;
                    float len = glm::length(d);
                    if (len < 1e-5f) continue;
                    glm::vec3 dir = d / len;
                    float C = len - j.length;
                    if (j.type == ConstraintType::Rope && C <= 0.0f) continue;   // slack rope does nothing
                    float cdot = glm::dot(B.velocityAt(pb) - A.velocityAt(pa), dir);
                    float lambda = -(cdot + beta * C) / effMass(A, B, ra, rb, dir);
                    if (j.type == ConstraintType::Rope) lambda = std::min(lambda, 0.0f);   // ropes only pull
                    if (j.type == ConstraintType::Rope && j.node->joint.winchEnabled)       // (a winch pulls no harder than WinchForce)
                        lambda = std::max(lambda, -std::max(0.0f, j.node->joint.winchForce) * h);
                    applyImpulse(A, ra, -dir * lambda);
                    applyImpulse(B, rb, dir * lambda);
                    continue;
                }
                if (j.type == ConstraintType::Spring) continue;
                if (usesJointProps(j.type)) { solveJointProps(j, A, B, h, iter == 0); continue; }

                // Weld & hinge: the two anchor points stay together (a ball joint)...
                for (int ax = 0; ax < 3; ++ax) {
                    glm::vec3 e(0.0f);
                    e[ax] = 1.0f;
                    float C = glm::dot(pb - pa, e);
                    float cdot = glm::dot(B.velocityAt(pb) - A.velocityAt(pa), e);
                    float lambda = -(cdot + beta * C) / effMass(A, B, ra, rb, e);
                    applyImpulse(A, ra, -e * lambda);
                    applyImpulse(B, rb, e * lambda);
                }

                // ...and their rotation is locked (weld) or free around one axis (hinge).
                glm::mat3 IA = A.dynamic ? A.invInertia() : glm::mat3(0.0f);
                glm::mat3 IB = B.dynamic ? B.invInertia() : glm::mat3(0.0f);
                auto angularRow = [&](const glm::vec3& u, float error) {
                    float k = glm::dot(u, IA * u) + glm::dot(u, IB * u);
                    if (k < 1e-9f) return;
                    float cdot = glm::dot(B.w - A.w, u);
                    float lambda = -(cdot + beta * error) / k;
                    if (A.dynamic) A.w -= IA * u * lambda;
                    if (B.dynamic) B.w += IB * u * lambda;
                };
                if (j.type == ConstraintType::Weld) {
                    glm::quat target = A.rot * j.rel;
                    glm::quat err = B.rot * glm::inverse(target);
                    if (err.w < 0) err = -err;
                    glm::vec3 e = 2.0f * glm::vec3(err.x, err.y, err.z);
                    for (int ax = 0; ax < 3; ++ax) {
                        glm::vec3 u(0.0f);
                        u[ax] = 1.0f;
                        angularRow(u, glm::dot(e, u));
                    }
                } else {   // hinge
                    glm::vec3 axA = glm::normalize(A.rot * j.axisA);
                    glm::vec3 axB = glm::normalize(B.rot * j.axisB);
                    glm::vec3 e = glm::cross(axA, axB);
                    glm::vec3 p1 = std::abs(axA.x) < 0.9f ? glm::normalize(glm::cross(axA, glm::vec3(1, 0, 0)))
                                                          : glm::normalize(glm::cross(axA, glm::vec3(0, 1, 0)));
                    glm::vec3 p2 = glm::cross(axA, p1);
                    angularRow(p1, glm::dot(e, p1));
                    angularRow(p2, glm::dot(e, p2));

                    // LimitsEnabled: it only swings between LowerAngle and UpperAngle (a door, a knee).
                    if (j.node->joint.angularLimitsEnabled) {
                        JointProps hp;   // (a hinge turns around its attachments' X)
                        const float ang = spinAngle(A.rot * j.qa, B.rot * j.qb, hp);
                        const float lo = glm::radians(std::min(j.node->joint.lowerAngle, j.node->joint.upperAngle));
                        const float hi = glm::radians(std::max(j.node->joint.lowerAngle, j.node->joint.upperAngle));
                        const float spin = glm::dot(B.w - A.w, axA);
                        if (ang < lo && spin < 0.0f) angularRow(axA, ang - lo);
                        else if (ang < lo) angularRow(axA, (ang - lo) * 0.5f);
                        if (ang > hi && spin > 0.0f) angularRow(axA, ang - hi);
                        else if (ang > hi) angularRow(axA, (ang - hi) * 0.5f);
                    }

                    // Motor: spin B around the axis at the chosen speed.
                    if (j.node->motorTorque > 0.0f) {
                        float k = glm::dot(axA, IA * axA) + glm::dot(axA, IB * axA);
                        if (k > 1e-9f) {
                            float cdot = glm::dot(B.w - A.w, axA) - j.node->motorSpeed;
                            float lambda = -cdot / k;
                            float maxImp = j.node->motorTorque * h;
                            float old = j.accMotor;
                            j.accMotor = std::clamp(old + lambda, -maxImp, maxImp);
                            lambda = j.accMotor - old;
                            if (A.dynamic) A.w -= IA * axA * lambda;
                            if (B.dynamic) B.w += IB * axA * lambda;
                        }
                    }
                }
            }
        };
        // The contacts: on every core in Rust (rust/src/contact_solver.rs, exactly the same
        // answer), or here on one.
        if (!solveContactsInRust(bodies, contacts, joints, jointPass))
            for (int iter = 0; iter < 8; ++iter) {
                for (auto& c : contacts) {
                    Body &A = bodies[c.a], &B = bodies[c.b];
                    glm::vec3 vrel = A.velocityAt(c.p) - B.velocityAt(c.p);
                    float vn = glm::dot(vrel, c.n);
                    float dj = (c.bias - vn) / c.kN;
                    float old = c.jn;
                    c.jn = std::max(old + dj, 0.0f);
                    dj = c.jn - old;
                    applyImpulse(A, c.ra, c.n * dj);
                    applyImpulse(B, c.rb, -c.n * dj);

                    float maxF = c.mu * c.jn;
                    for (int t = 0; t < 2; ++t) {
                        glm::vec3 tn = t == 0 ? c.t1 : c.t2;
                        float& acc = t == 0 ? c.jt1 : c.jt2;
                        float k = t == 0 ? c.kT1 : c.kT2;
                        vrel = A.velocityAt(c.p) - B.velocityAt(c.p);
                        float djt = -glm::dot(vrel, tn) / k;
                        float o2 = acc;
                        acc = std::clamp(o2 + djt, -maxF, maxF);
                        djt = acc - o2;
                        applyImpulse(A, c.ra, tn * djt);
                        applyImpulse(B, c.rb, -tn * djt);
                    }
                }

                jointPass(iter);
            }
        for (auto& j : joints) {
            j.accMotor = 0.0f;
            for (float& a : j.acc) a = 0.0f;
            j.peak = std::max(j.peak, glm::length(j.imp) / h);
            j.imp = glm::vec3(0.0f);
            j.peakTorque = std::max(j.peakTorque, glm::length(j.angImp) / h);
            j.angImp = glm::vec3(0.0f);
        }
        if (Physics::debugOn() && step == substeps - 1) {
            auto& dbg = Physics::debugView().contacts;
            dbg.clear();
            for (const auto& c : contacts) if (dbg.size() < 4000) dbg.push_back({c.p, c.n});
        }
        m_contactMemory.clear();
        for (const auto& c : contacts)
            if (c.jn > 0.0f)
                m_contactMemory.push_back({pairKey(bodies[c.a], bodies[c.b]), (uint32_t)m_contactMemory.size(),
                                           glm::inverse(bodies[c.a].rot) * c.ra, c.n, c.jn, c.jt1, c.jt2});
        std::sort(m_contactMemory.begin(), m_contactMemory.end(), [](const Physics::ContactMemory& x, const Physics::ContactMemory& y) {
            return x.pair != y.pair ? x.pair < y.pair : x.order < y.order;
        });

        // ---- 6. Move ------------------------------------------------------------------
        for (int bi = 0; bi < (int)bodies.size(); ++bi) {
            Body& b = bodies[bi];
            if (!b.dynamic || !b.awake) continue;
            // Keep things sane even if a script launches something at warp speed.
            float sp = glm::length(b.v);
            if (sp > 200.0f) b.v *= 200.0f / sp;
            float ws = glm::length(b.w);
            if (ws > 60.0f) b.w *= 60.0f / ws;
            // Fast and small (a bullet, a thrown brick): something it would jump right
            // over in one step stops it instead, so it can't pass through a wall.
            const float thin = b.sphere ? b.radius : std::min(b.half.x, std::min(b.half.y, b.half.z));
            const float travel = glm::length(b.v) * h;
            bool stopped = false;
            if (b.solid && travel > thin) {
                const glm::vec3 dir = b.v * (h / travel);
                const glm::vec3 lo = glm::min(b.pos, b.pos + b.v * h) - glm::vec3(thin);
                const glm::vec3 hi = glm::max(b.pos, b.pos + b.v * h) + glm::vec3(thin);
                float best = travel;
                int hit = -1;
                glm::vec3 hitN(0.0f);
                for (int k = 0; k < (int)bodies.size(); ++k) {
                    const Body& o = bodies[k];
                    if (k == bi || !o.solid) continue;
                    if (o.aabbMax.x < lo.x || o.aabbMin.x > hi.x || o.aabbMax.y < lo.y || o.aabbMin.y > hi.y ||
                        o.aabbMax.z < lo.z || o.aabbMin.z > hi.z)
                        continue;
                    if (noCollision(noCollide, bi, k)) continue;
                    if (useGroups && !groups.collides(b.group, o.group)) continue;
                    OBB box = o.obb();
                    if (o.sphere) box.half = glm::vec3(o.radius);
                    float t;
                    glm::vec3 n;
                    if (rayIntoBox(b.pos, dir, best, box, thin, t, n)) { best = t; hit = k; hitN = n; }
                }
                if (hit >= 0) {
                    Body& o = bodies[hit];
                    b.pos += dir * std::max(0.0f, best - 0.01f);
                    const float vn = glm::dot(b.v - (o.dynamic ? o.v : glm::vec3(0.0f)), hitN);
                    if (vn < 0.0f) {
                        const float e = std::max(b.elasticity, o.elasticity);
                        const float j = -(1.0f + e) * vn / (b.invMass + (o.dynamic ? o.invMass : 0.0f));
                        b.v += hitN * (j * b.invMass);
                        if (o.dynamic) { o.v -= hitN * (j * o.invMass); o.awake = true; }
                    }
                    // The rest of the step it slides along what it hit (no stutter skimming a floor).
                    const glm::vec3 slide = b.v - hitN * std::max(0.0f, glm::dot(b.v, hitN));
                    b.pos += slide * (h * (1.0f - best / travel));
                    stopped = true;
                }
            }
            if (!stopped) b.pos += b.v * h;
            glm::quat spin(0.0f, b.w.x, b.w.y, b.w.z);
            b.rot = glm::normalize(b.rot + (spin * b.rot) * (0.5f * h));
            // Update the broad-phase box.
            OBB o = b.obb();
            glm::vec3 ext(0.0f);
            for (int i = 0; i < 3; ++i) ext += glm::abs(o.axis[i]) * o.half[i];
            if (b.sphere) ext = glm::vec3(b.radius);
            b.aabbMin = b.pos - ext;
            b.aabbMax = b.pos + ext;
        }
    }

    // Breakable joints: pulled harder than BreakForce, they snap (and switch themselves off).
    for (const Joint& j : joints) {
        j.node->jointForce = j.peak;
        const JointProps& jp = j.node->joint;
        const bool destroyed = j.type == ConstraintType::Rigid && jp.destructionEnabled &&
                               (j.peak > jp.destructionForce || j.peakTorque > jp.destructionTorque);
        if (destroyed || (j.node->breakForce > 0.0f && j.peak > j.node->breakForce)) {
            j.node->enabled = false;
            j.node->broken = true;
            bodies[j.a].node->sleepTime = 0.0f;
            bodies[j.b].node->sleepTime = 0.0f;
        }
    }
    if (Physics::debugOn()) {
        Physics::DebugView& dbg = Physics::debugView();
        dbg.joints.clear();
        for (const Joint& j : joints) {
            const Body &A = bodies[j.a], &B = bodies[j.b];
            // (a weld's two anchors are the same point: draw it from part to part instead)
            if (j.type == ConstraintType::Weld) dbg.joints.push_back({A.pos, B.pos, j.peak, j.node->breakForce});
            else dbg.joints.push_back({A.pos + A.rot * j.la, B.pos + B.rot * j.lb, j.peak, j.node->breakForce});
        }
        ++dbg.steps;
    }

    // Where sliders and spinners are now (CurrentPosition / CurrentAngle), and how far
    // apart each pair of attachments is (CurrentDistance / CurrentLength).
    for (const Joint& j : joints) {
        const Body &A = bodies[j.a], &B = bodies[j.b];
        JointProps& p = j.node->joint;
        p.currentDistance = glm::length((B.pos + B.rot * j.lb) - (A.pos + A.rot * j.la));
        if (j.type == ConstraintType::TorsionSpring || j.type == ConstraintType::Universal) {
            const glm::vec3 axis = j.type == ConstraintType::TorsionSpring ? glm::vec3(0, 1, 0) : glm::vec3(1, 0, 0);
            const glm::vec3 a = (A.rot * j.qa) * axis, b = (B.rot * j.qb) * axis;
            p.currentAngle = glm::degrees(std::atan2(glm::length(glm::cross(a, b)), glm::dot(a, b)));
        }
    }
    for (const Joint& j : joints) {
        if (!jointSlides(j.type)) continue;
        const Body &A = bodies[j.a], &B = bodies[j.b];
        const glm::quat fa = A.rot * j.qa, fb = B.rot * j.qb;
        JointProps& p = j.node->joint;
        p.currentPosition = glm::dot((B.pos + B.rot * j.lb) - (A.pos + A.rot * j.la), fa * glm::vec3(1, 0, 0));
        if (j.type == ConstraintType::Cylindrical) p.currentAngle = glm::degrees(spinAngle(fa, fb, p));
    }

    // ---- 7. Back into the scene (and fall asleep when still) --------------------
    for (auto& b : bodies) {
        if (!b.dynamic) continue;
        SceneNode* n = b.node;
        bool still = glm::length(b.v) < 0.08f && glm::length(b.w) < 0.1f;
        n->sleepTime = (b.awake && still) ? n->sleepTime + dt : (b.awake ? 0.0f : n->sleepTime);
        if (!b.awake) continue;
        if (n->sleepTime > 0.6f) { b.v = glm::vec3(0.0f); b.w = glm::vec3(0.0f); }
        writeBack(b);
        if (b.pos.y < scene.world().fallenPartsHeight) fallen.push_back(n->id);
    }
    sprung.pose(dt);   // (the wheels go where their springs are)
}

void Physics::wake(SceneNode* n) { if (n) n->sleepTime = 0.0f; }

bool& Physics::debugOn() {
    static bool on = false;
    return on;
}

Physics::DebugView& Physics::debugView() {
    static DebugView view;
    return view;
}

glm::vec3 Physics::zonePush(const SceneNode* zone, const OBB& box, const glm::vec3& p) {
    std::string mode = "Wind";
    float strength = 250.0f;
    glm::vec3 dir(0.0f, 1.0f, 0.0f);
    for (const Attribute& a : zone->attributes) {
        if (a.name == "Mode" && a.type == Attribute::String) mode = a.s;
        else if (a.name == "Strength" && a.type == Attribute::Number) strength = (float)a.n;
        else if (a.name == "Direction" && a.type == Attribute::Vector3 && glm::length(a.v) > 1e-4f) dir = glm::normalize(a.v);
    }
    if (mode == "Push" || mode == "Pull") {
        glm::vec3 out = p - box.center;
        const float len = glm::length(out);
        if (len < 1e-3f) return glm::vec3(0.0f);
        return out / len * (mode == "Push" ? strength : -strength);
    }
    // Wind: Direction is in the zone's own space, so turning the zone turns the wind.
    return glm::normalize(box.axis[0] * dir.x + box.axis[1] * dir.y + box.axis[2] * dir.z) * strength;
}

bool& Physics::useRustContactSolver() {
    static bool on = rustContactSolverBuiltIn();   // (on whenever it's built in)
    return on;
}
bool Physics::rustContactSolverBuiltIn() {
#if GB_HAS_RUST
    return true;
#else
    return false;
#endif
}
int Physics::rustContactSolverThreads() {
#if GB_HAS_RUST
    return gb_contact_solver_threads();
#else
    return 1;
#endif
}
