#include "ConvexShapes.h"
#include "Npc.h"
#include "EditMesh.h"
#include "SceneNode.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <mutex>

// --- the hull of a mesh ------------------------------------------------------------

namespace {

// 48 directions spread evenly round a ball: an icosahedron's 12 corners, the middles
// of its 30 edges, and the 6 straight axes (so a mesh's flat bottom stays flat).
const std::vector<glm::vec3>& directions() {
    static const std::vector<glm::vec3> dirs = [] {
        const float g = (1.0f + std::sqrt(5.0f)) * 0.5f;
        std::vector<glm::vec3> ico;
        for (float a : {-1.0f, 1.0f})
            for (float b : {-g, g}) {
                ico.push_back({0.0f, a, b});
                ico.push_back({a, b, 0.0f});
                ico.push_back({b, 0.0f, a});
            }
        std::vector<glm::vec3> out;
        auto add = [&](glm::vec3 d) {
            d = glm::normalize(d);
            for (const glm::vec3& e : out)
                if (glm::dot(e, d) > 0.9999f) return;
            out.push_back(d);
        };
        for (int i = 0; i < 3; ++i)
            for (float s : {-1.0f, 1.0f}) { glm::vec3 d(0.0f); d[i] = s; add(d); }
        for (const glm::vec3& c : ico) add(c);
        for (size_t i = 0; i < ico.size(); ++i)
            for (size_t j = i + 1; j < ico.size(); ++j)
                if (std::abs(glm::length(ico[i] - ico[j]) - 2.0f) < 1e-3f) add(ico[i] + ico[j]);
        return out;
    }();
    return dirs;
}

} // namespace

bool Hull::contains(const glm::vec3& p, float tol) const {
    for (size_t i = 0; i < dirs.size(); ++i)
        if (glm::dot(p, dirs[i]) > reach[i] + tol) return false;
    return !dirs.empty();
}

const glm::vec3& Hull::furthest(const glm::vec3& d) const {
    size_t best = 0;
    float most = -1e30f;
    for (size_t i = 0; i < pts.size(); ++i) {
        const float v = glm::dot(pts[i], d);
        if (v > most) { most = v; best = i; }
    }
    return pts[best];
}

bool Hull::ray(const glm::vec3& from, const glm::vec3& dir, float& t, glm::vec3* normal) const {
    float enter = -1e30f, leave = 1e30f;
    int enterSide = -1;
    for (size_t i = 0; i < dirs.size(); ++i) {
        const float denom = glm::dot(dir, dirs[i]);
        const float room = reach[i] - glm::dot(from, dirs[i]);   // >= 0: on the inside of this side
        if (std::abs(denom) < 1e-12f) {
            if (room < 0.0f) return false;
            continue;
        }
        const float at = room / denom;
        if (denom < 0.0f) { if (at > enter) { enter = at; enterSide = (int)i; } }
        else leave = std::min(leave, at);
        if (enter > leave) return false;
    }
    if (enterSide < 0 || enter < 0.0f) {   // starts inside: where it comes out (like a box)
        if (leave < 0.0f || leave > 1e29f) return false;
        t = leave;
        if (normal) *normal = -dir;
        return true;
    }
    t = enter;
    if (normal) *normal = dirs[enterSide];
    return true;
}

Hull Hulls::build(const std::vector<glm::vec3>& points, bool* boxy) {
    Hull h;
    if (points.empty()) { if (boxy) *boxy = true; return h; }
    for (const glm::vec3& d : directions()) {
        size_t best = 0;
        float most = -1e30f;
        for (size_t i = 0; i < points.size(); ++i) {
            const float v = glm::dot(points[i], d);
            if (v > most) { most = v; best = i; }
        }
        h.dirs.push_back(d);
        h.reach.push_back(most);
        const glm::vec3& p = points[best];
        if (std::none_of(h.pts.begin(), h.pts.end(), [&](const glm::vec3& q) { return glm::length(q - p) < 1e-4f; }))
            h.pts.push_back(p);
    }
    // How much of its box it fills: sample a grid through the box.
    glm::vec3 lo(1e30f), hi(-1e30f);
    for (const glm::vec3& p : points) { lo = glm::min(lo, p); hi = glm::max(hi, p); }
    int in = 0, total = 0;
    for (int x = 0; x < 8; ++x)
        for (int y = 0; y < 8; ++y)
            for (int z = 0; z < 8; ++z) {
                const glm::vec3 f((x + 0.5f) / 8.0f, (y + 0.5f) / 8.0f, (z + 0.5f) / 8.0f);
                ++total;
                if (h.contains(lo + (hi - lo) * f, 1e-4f)) ++in;
            }
    h.fill = std::clamp((float)in / (float)total, 0.05f, 1.0f);
    if (boxy) {
        // Every corner of its box is (nearly) on it: the box is the same shape.
        bool all = true;
        for (int i = 0; i < 8 && all; ++i) {
            const glm::vec3 c((i & 1) ? hi.x : lo.x, (i & 2) ? hi.y : lo.y, (i & 4) ? hi.z : lo.z);
            const float size = std::max(1e-4f, std::max(hi.x - lo.x, std::max(hi.y - lo.y, hi.z - lo.z)));
            if (!h.contains(c, size * 0.02f)) all = false;
        }
        // ...or nearly fills it (a box with rounded edges, like the default body's parts):
        // the box stacks and lies just as well, and costs less.
        *boxy = all || h.fill >= 0.88f;
    }
    return h;
}

bool Hulls::wantsBox(const SceneNode* n) {
    const Attribute* a = n ? n->findAttribute("CollisionFidelity") : nullptr;
    return a && a->type == Attribute::String && a->s == "Box";
}

std::shared_ptr<const Hull> Hulls::of(const SceneNode* n) {
    if (!n || n->primitiveType != PrimitiveType::Mesh || !n->editMesh || n->editMesh->verts.size() < 4 || wantsBox(n))
        return nullptr;
    // Body parts of a character (or a dummy built like one) keep their box: ragdolls and
    // walking are tuned for it, and a rounded limb wedged between walls only jitters.
    if (n->parent && NpcSystem::builtLikeRig(n->parent)) return nullptr;
    const EditMesh* m = n->editMesh.get();
    // Remembered by mesh (copies of one mesh share it). The points' storage and count tell
    // whether the mesh was changed since (Modeling mode always reallocates or resizes...
    // and a moved vertex changes the checksum of a few of them).
    struct Entry { const void* data; size_t count; float check; std::shared_ptr<const Hull> hull; };
    static std::mutex lock;
    static std::map<const EditMesh*, Entry> cache;
    float check = 0.0f;
    const size_t step = std::max<size_t>(1, m->verts.size() / 16);
    for (size_t i = 0; i < m->verts.size(); i += step) check += m->verts[i].x * 1.3f + m->verts[i].y * 2.7f + m->verts[i].z * 0.7f;
    std::lock_guard<std::mutex> g(lock);
    auto it = cache.find(m);
    if (it != cache.end() && it->second.data == m->verts.data() && it->second.count == m->verts.size() && it->second.check == check)
        return it->second.hull;
    if (cache.size() > 4096) cache.clear();   // (meshes come and go: don't grow forever)
    bool boxy = false;
    auto hull = std::make_shared<Hull>(Hulls::build(m->verts, &boxy));
    std::shared_ptr<const Hull> use = boxy ? nullptr : hull;
    cache[m] = {m->verts.data(), m->verts.size(), check, use};
    return use;
}

// --- shapes in the world ---------------------------------------------------------------

glm::vec3 Convex::support(const glm::vec3& d) const {
    switch (kind) {
    case Ball: {
        const float l = glm::length(d);
        return center + (l > 1e-12f ? d / l : glm::vec3(0, 1, 0)) * radius;
    }
    case Cylinder: {
        const glm::vec3 a = axes[1];
        const float along = glm::dot(d, a);
        const glm::vec3 radial = d - a * along;
        const float l = glm::length(radial);
        glm::vec3 p = center + a * (along >= 0.0f ? half.y : -half.y);
        if (l > 1e-9f) p += radial / l * radius;
        return p;
    }
    case HullShape: {
        const glm::vec3 size = half * 2.0f;
        const glm::vec3 local = glm::transpose(axes) * d * size;
        return center + axes * (hull->furthest(local) * size);
    }
    case Box:
    default: {
        glm::vec3 p = center;
        for (int i = 0; i < 3; ++i) p += axes[i] * (half[i] * (glm::dot(d, axes[i]) >= 0.0f ? 1.0f : -1.0f));
        return p;
    }
    }
}

bool Convex::contains(const glm::vec3& p, float tol) const {
    const glm::vec3 l = toLocal(p);
    switch (kind) {
    case Ball: return glm::length(p - center) <= radius + tol;
    case Cylinder: return std::abs(l.y) <= half.y + tol && glm::length(glm::vec2(l.x, l.z)) <= radius + tol;
    case HullShape: {
        const glm::vec3 size = glm::max(half * 2.0f, glm::vec3(1e-4f));
        return hull->contains(l / size, tol / std::max(size.x, std::max(size.y, size.z)));
    }
    case Box:
    default:
        return std::abs(l.x) <= half.x + tol && std::abs(l.y) <= half.y + tol && std::abs(l.z) <= half.z + tol;
    }
}

void Convex::points(std::vector<glm::vec3>& out) const {
    switch (kind) {
    case Ball: out.push_back(center); return;
    case Cylinder: {
        const glm::vec3 a = axes[1], u = axes[0], v = axes[2];
        for (float s : {-1.0f, 1.0f}) {
            const glm::vec3 end = center + a * (half.y * s);
            for (int k = 0; k < 8; ++k) {
                const float ang = (float)k * 0.785398f;
                out.push_back(end + (u * std::cos(ang) + v * std::sin(ang)) * radius);
            }
        }
        return;
    }
    case HullShape: {
        const glm::vec3 size = half * 2.0f;
        for (const glm::vec3& p : hull->pts) out.push_back(center + axes * (p * size));
        return;
    }
    case Box:
    default:
        for (int i = 0; i < 8; ++i)
            out.push_back(center + axes[0] * (half.x * ((i & 1) ? 1.f : -1.f)) + axes[1] * (half.y * ((i & 2) ? 1.f : -1.f)) +
                          axes[2] * (half.z * ((i & 4) ? 1.f : -1.f)));
        return;
    }
}

// --- GJK and EPA -----------------------------------------------------------------------

namespace {

struct SV { glm::vec3 w, a, b; };   // a point of a - b, and the two it came from

// A ball is its middle point plus its radius: GJK works on the point, which is exact.
Convex core(const Convex& c) {
    if (c.kind != Convex::Ball) return c;
    Convex p = c;
    p.radius = 0.0f;
    return p;
}

SV supportOf(const Convex& A, const Convex& B, const glm::vec3& d) {
    const glm::vec3 a = A.support(d), b = B.support(-d);
    return {a - b, a, b};
}

struct Simplex {
    SV v[4];
    float l[4] = {1, 0, 0, 0};   // how much of each makes the nearest point
    int n = 0;
};

// The nearest point of the simplex to the origin; drops the corners that don't help.
glm::vec3 nearest(Simplex& s) {
    auto keep = [&](std::initializer_list<int> idx, std::initializer_list<float> w) {
        SV nv[4]; float nl[4]; int k = 0;
        auto wi = w.begin();
        for (int i : idx) { nv[k] = s.v[i]; nl[k] = *wi++; ++k; }
        for (int i = 0; i < k; ++i) { s.v[i] = nv[i]; s.l[i] = nl[i]; }
        s.n = k;
        glm::vec3 p(0.0f);
        for (int i = 0; i < k; ++i) p += s.v[i].w * s.l[i];
        return p;
    };
    auto segment = [&](int i0, int i1) {
        const glm::vec3 a = s.v[i0].w, b = s.v[i1].w, ab = b - a;
        const float len = glm::dot(ab, ab);
        const float t = len > 1e-20f ? std::clamp(-glm::dot(a, ab) / len, 0.0f, 1.0f) : 0.0f;
        if (t <= 0.0f) return keep({i0}, {1.0f});
        if (t >= 1.0f) return keep({i1}, {1.0f});
        return keep({i0, i1}, {1.0f - t, t});
    };
    // Ericson's closest point on a triangle to the origin.
    auto triangle = [&](int i0, int i1, int i2) {
        const glm::vec3 a = s.v[i0].w, b = s.v[i1].w, c = s.v[i2].w;
        const glm::vec3 ab = b - a, ac = c - a, ap = -a;
        const float d1 = glm::dot(ab, ap), d2 = glm::dot(ac, ap);
        if (d1 <= 0.0f && d2 <= 0.0f) return keep({i0}, {1.0f});
        const glm::vec3 bp = -b;
        const float d3 = glm::dot(ab, bp), d4 = glm::dot(ac, bp);
        if (d3 >= 0.0f && d4 <= d3) return keep({i1}, {1.0f});
        const float vc = d1 * d4 - d3 * d2;
        if (vc <= 0.0f && d1 >= 0.0f && d3 <= 0.0f) {
            const float v = d1 / (d1 - d3);
            return keep({i0, i1}, {1.0f - v, v});
        }
        const glm::vec3 cp = -c;
        const float d5 = glm::dot(ab, cp), d6 = glm::dot(ac, cp);
        if (d6 >= 0.0f && d5 <= d6) return keep({i2}, {1.0f});
        const float vb = d5 * d2 - d1 * d6;
        if (vb <= 0.0f && d2 >= 0.0f && d6 <= 0.0f) {
            const float w = d2 / (d2 - d6);
            return keep({i0, i2}, {1.0f - w, w});
        }
        const float va = d3 * d6 - d5 * d4;
        if (va <= 0.0f && (d4 - d3) >= 0.0f && (d5 - d6) >= 0.0f) {
            const float w = (d4 - d3) / ((d4 - d3) + (d5 - d6));
            return keep({i1, i2}, {1.0f - w, w});
        }
        const float sum = va + vb + vc;
        if (std::abs(sum) < 1e-30f) return keep({i0}, {1.0f});
        const float v = vb / sum, w = vc / sum;
        return keep({i0, i1, i2}, {1.0f - v - w, v, w});
    };
    switch (s.n) {
    case 1: s.l[0] = 1.0f; return s.v[0].w;
    case 2: return segment(0, 1);
    case 3: return triangle(0, 1, 2);
    default: {
        // A tetrahedron: is the origin inside? If not, the nearest of the faces it's outside of.
        static const int faces[4][4] = {{0, 1, 2, 3}, {0, 1, 3, 2}, {0, 2, 3, 1}, {1, 2, 3, 0}};
        bool outside = false;
        float best = 1e30f;
        Simplex bestS;
        glm::vec3 bestP(0.0f);
        const Simplex orig = s;
        for (const auto& f : faces) {
            const glm::vec3 a = orig.v[f[0]].w, b = orig.v[f[1]].w, c = orig.v[f[2]].w, d = orig.v[f[3]].w;
            const glm::vec3 n = glm::cross(b - a, c - a);
            const float so = glm::dot(-a, n), sd = glm::dot(d - a, n);
            if (so * sd >= 0.0f && std::abs(sd) > 1e-20f) continue;   // the origin is on the inside of this face
            outside = true;
            Simplex t = orig;
            t.v[0] = orig.v[f[0]]; t.v[1] = orig.v[f[1]]; t.v[2] = orig.v[f[2]]; t.n = 3;
            s = t;
            const glm::vec3 p = triangle(0, 1, 2);
            if (glm::dot(p, p) < best) { best = glm::dot(p, p); bestS = s; bestP = p; }
        }
        if (!outside) { s = orig; return glm::vec3(0.0f); }   // (contains the origin)
        s = bestS;
        return bestP;
    }
    }
}

// GJK. Returns the nearest point of a - b to the origin (zero if they overlap) and fills
// `s` with the simplex it ended on.
glm::vec3 gjk(const Convex& A, const Convex& B, Simplex& s, bool& overlap) {
    overlap = false;
    glm::vec3 v = A.center - B.center;
    if (glm::dot(v, v) < 1e-12f) v = glm::vec3(1.0f, 0.0f, 0.0f);
    s.n = 0;
    SV first = supportOf(A, B, -v);
    s.v[0] = first; s.l[0] = 1.0f; s.n = 1;
    v = first.w;
    for (int iter = 0; iter < 64; ++iter) {
        const float vv = glm::dot(v, v);
        if (vv < 1e-12f) { overlap = true; return glm::vec3(0.0f); }
        const SV p = supportOf(A, B, -v);
        // Not getting any closer: v is the answer.
        if (vv - glm::dot(v, p.w) <= 1e-6f * std::max(1.0f, vv)) return v;
        bool seen = false;
        for (int i = 0; i < s.n; ++i)
            if (glm::length(s.v[i].w - p.w) < 1e-7f) seen = true;
        if (seen) return v;
        s.v[s.n++] = p;
        v = nearest(s);
        if (s.n == 4) { overlap = true; return glm::vec3(0.0f); }
    }
    return v;
}

// EPA: grow a polytope inside a - b out to its surface, to the face nearest the origin.
bool epa(const Convex& A, const Convex& B, Simplex s, glm::vec3& n, float& depth) {
    // Make it a full tetrahedron round the origin first.
    static const glm::vec3 axes[6] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
    std::vector<SV> v(s.v, s.v + s.n);
    for (int i = 0; v.size() < 4 && i < 6; ++i) {
        const SV p = supportOf(A, B, axes[i]);
        bool ok = true;
        for (const SV& q : v)
            if (glm::length(q.w - p.w) < 1e-6f) ok = false;
        if (ok && v.size() == 2 && glm::length(glm::cross(v[1].w - v[0].w, p.w - v[0].w)) < 1e-9f) ok = false;
        if (ok && v.size() == 3 && std::abs(glm::dot(glm::cross(v[1].w - v[0].w, v[2].w - v[0].w), p.w - v[0].w)) < 1e-9f) ok = false;
        if (ok) v.push_back(p);
    }
    if (v.size() < 4) return false;   // (flat: no depth to speak of)

    struct Face { int a, b, c; glm::vec3 n; float d; };
    std::vector<Face> faces;
    auto make = [&](int a, int b, int c) {
        glm::vec3 nn = glm::cross(v[b].w - v[a].w, v[c].w - v[a].w);
        const float l = glm::length(nn);
        if (l < 1e-12f) return false;
        nn /= l;
        float d = glm::dot(nn, v[a].w);
        if (d < 0.0f) { std::swap(b, c); nn = -nn; d = -d; }
        faces.push_back({a, b, c, nn, d});
        return true;
    };
    make(0, 1, 2); make(0, 3, 1); make(0, 2, 3); make(1, 3, 2);
    if (faces.size() < 4) return false;

    for (int iter = 0; iter < 64; ++iter) {
        size_t best = 0;
        for (size_t i = 1; i < faces.size(); ++i)
            if (faces[i].d < faces[best].d) best = i;
        const Face f = faces[best];
        const SV p = supportOf(A, B, f.n);
        const float far = glm::dot(p.w, f.n);
        if (far - f.d < 1e-4f || faces.size() > 256) { n = f.n; depth = f.d; return true; }
        v.push_back(p);
        const int pi = (int)v.size() - 1;
        // Remove the faces the new point can see; keep their outline.
        std::vector<std::pair<int, int>> edges;
        auto edge = [&](int a, int b) {
            for (size_t i = 0; i < edges.size(); ++i)
                if (edges[i].first == b && edges[i].second == a) { edges.erase(edges.begin() + (long)i); return; }
            edges.push_back({a, b});
        };
        for (size_t i = 0; i < faces.size();) {
            if (glm::dot(faces[i].n, p.w - v[faces[i].a].w) > 1e-7f) {
                edge(faces[i].a, faces[i].b); edge(faces[i].b, faces[i].c); edge(faces[i].c, faces[i].a);
                faces[i] = faces.back();
                faces.pop_back();
            } else ++i;
        }
        for (const auto& e : edges) make(e.first, e.second, pi);
        if (faces.empty()) { n = f.n; depth = f.d; return true; }
    }
    size_t best = 0;
    for (size_t i = 1; i < faces.size(); ++i)
        if (faces[i].d < faces[best].d) best = i;
    n = faces[best].n;
    depth = faces[best].d;
    return true;
}

} // namespace

float ConvexMath::gap(const Convex& a0, const Convex& b0, glm::vec3& pa, glm::vec3& pb) {
    const Convex a = core(a0), b = core(b0);
    Simplex s;
    bool overlap = false;
    const glm::vec3 v = gjk(a, b, s, overlap);
    glm::vec3 wa(0.0f), wb(0.0f);
    for (int i = 0; i < s.n; ++i) { wa += s.v[i].a * s.l[i]; wb += s.v[i].b * s.l[i]; }
    if (overlap) { pa = wa; pb = wb; return 0.0f; }
    float dist = glm::length(v);
    const glm::vec3 dir = dist > 1e-9f ? -v / dist : glm::vec3(0, 1, 0);   // from a towards b
    const float ra = a0.kind == Convex::Ball ? a0.radius : 0.0f, rb = b0.kind == Convex::Ball ? b0.radius : 0.0f;
    pa = wa + dir * ra;
    pb = wb - dir * rb;
    return std::max(0.0f, dist - ra - rb);
}

bool ConvexMath::penetrate(const Convex& a0, const Convex& b0, glm::vec3& n, float& depth) {
    const Convex a = core(a0), b = core(b0);
    const float ra = a0.kind == Convex::Ball ? a0.radius : 0.0f, rb = b0.kind == Convex::Ball ? b0.radius : 0.0f;
    Simplex s;
    bool overlap = false;
    const glm::vec3 v = gjk(a, b, s, overlap);
    if (!overlap) {
        // Apart at the core, but a ball's radius may still reach.
        const float dist = glm::length(v);
        if (dist >= ra + rb || dist < 1e-9f) return false;
        n = v / dist;   // (v = a - b nearest: pointing from b to a)
        depth = ra + rb - dist;
        return true;
    }
    glm::vec3 en; float ed;
    if (!epa(a, b, s, en, ed)) {
        // Touching flat-on (no volume to the overlap): push along the centres.
        glm::vec3 d = a0.center - b0.center;
        const float l = glm::length(d);
        n = l > 1e-6f ? d / l : glm::vec3(0, 1, 0);
        depth = ra + rb + 1e-4f;
        return true;
    }
    // en points out of a - b at the origin's nearest exit: moving a by -en * ed separates them.
    n = -en;
    depth = ed + ra + rb;
    return true;
}

void ConvexMath::contactPoints(const Convex& a, const Convex& b, const glm::vec3& n, float depth, std::vector<Point>& out) {
    const size_t start = out.size();
    const float topB = glm::dot(b.support(n), n);       // b's furthest along n
    const float bottomA = glm::dot(a.support(-n), n);   // a's deepest
    auto add = [&](const glm::vec3& p, float d) {
        d = std::clamp(d, 0.0f, depth);
        for (size_t j = start; j < out.size(); ++j)
            if (glm::length(out[j].p - p) < 0.02f) { out[j].depth = std::max(out[j].depth, d); return; }
        out.push_back({p, d});
    };
    if (a.kind == Convex::Ball || b.kind == Convex::Ball) {
        // A ball touches at one point: its own lowest point along the push.
        const glm::vec3 p = a.kind == Convex::Ball ? a.center - n * a.radius : b.center + n * b.radius;
        add(p, depth);
        return;
    }
    const float slab = std::max(0.05f, depth * 1.5f);
    std::vector<glm::vec3> pts;
    a.points(pts);
    for (const glm::vec3& p : pts) {
        const float along = glm::dot(p, n);
        if (along > bottomA + slab) continue;   // (not on the touching side)
        if (b.contains(p, 0.02f)) add(p, topB - along);
    }
    pts.clear();
    b.points(pts);
    for (const glm::vec3& p : pts) {
        const float along = glm::dot(p, n);
        if (along < topB - slab) continue;
        if (a.contains(p, 0.02f)) add(p, along - bottomA);
    }
    if (out.size() == start) {   // edge against edge: one point between them
        add((a.support(-n) + b.support(n)) * 0.5f, depth);
        return;
    }
    // Too many (a detailed hull lying flat): keep the four that span the patch best.
    if (out.size() - start > 8) {
        std::vector<Point> all(out.begin() + (long)start, out.end());
        out.resize(start);
        size_t deep = 0;
        for (size_t i = 1; i < all.size(); ++i) if (all[i].depth > all[deep].depth) deep = i;
        out.push_back(all[deep]);
        auto farthest = [&](auto score) {
            size_t bi = 0; float bs = -1e30f;
            for (size_t i = 0; i < all.size(); ++i) { const float sc = score(all[i].p); if (sc > bs) { bs = sc; bi = i; } }
            return all[bi];
        };
        const Point p1 = farthest([&](const glm::vec3& p) { return glm::length(p - out[start].p); });
        out.push_back(p1);
        const glm::vec3 line = p1.p - out[start].p;
        const Point p2 = farthest([&](const glm::vec3& p) { return glm::dot(glm::cross(line, p - out[start].p), n); });
        const Point p3 = farthest([&](const glm::vec3& p) { return -glm::dot(glm::cross(line, p - out[start].p), n); });
        out.push_back(p2);
        if (glm::length(p3.p - p2.p) > 0.02f) out.push_back(p3);
    }
}
