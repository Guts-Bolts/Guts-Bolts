#include "PathTracer.h"
#include "../scene/LightShape.h"
#include "../scene/EditMesh.h"
#include "../scene/Environment.h"
#include "../scene/Scene.h"
#include "../scene/SceneNode.h"
#include "../scene/Terrain.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <thread>

namespace {

constexpr float kPi = 3.14159265f;
constexpr float kEps = 1e-3f;

glm::vec3 toLinear(const glm::vec3& c) { return glm::pow(glm::max(c, glm::vec3(0.0f)), glm::vec3(2.2f)); }

// A small, fast random number source per pixel and sample.
struct Rng {
    uint32_t s;
    explicit Rng(uint32_t seed) : s(seed * 747796405u + 2891336453u) { next(); }
    uint32_t next() {
        s ^= s << 13; s ^= s >> 17; s ^= s << 5;
        return s;
    }
    float f() { return (float)(next() >> 8) * (1.0f / 16777216.0f); }
};
uint32_t hash(uint32_t x) {
    x ^= x >> 16; x *= 0x7feb352d; x ^= x >> 15; x *= 0x846ca68b; x ^= x >> 16;
    return x;
}

// Light leaving a surface evenly in every direction (cosine-weighted) around `n`.
glm::vec3 cosineDir(const glm::vec3& n, Rng& r) {
    const float u = r.f(), v = r.f();
    const float rad = std::sqrt(u), phi = 2.0f * kPi * v;
    const glm::vec3 t = std::abs(n.x) > 0.5f ? glm::normalize(glm::cross(n, glm::vec3(0, 1, 0)))
                                             : glm::normalize(glm::cross(n, glm::vec3(1, 0, 0)));
    const glm::vec3 b = glm::cross(n, t);
    return glm::normalize(t * (rad * std::cos(phi)) + b * (rad * std::sin(phi)) + n * std::sqrt(std::max(0.0f, 1.0f - u)));
}
glm::vec3 inBall(Rng& r) {
    for (;;) {
        glm::vec3 p(r.f() * 2 - 1, r.f() * 2 - 1, r.f() * 2 - 1);
        if (glm::dot(p, p) <= 1.0f) return p;
    }
}

glm::vec3 aces(glm::vec3 x) {
    const float a = 2.51f, b = 0.03f, c = 2.43f, d = 0.59f, e = 0.14f;
    return glm::clamp((x * (a * x + b)) / (x * (c * x + d) + e), 0.0f, 1.0f);
}

} // namespace

// --- the copied world ----------------------------------------------------------------

struct PathTracer::World {
    struct Mat {
        glm::vec3 albedo{0.8f};
        glm::vec3 emit{0.0f};
        float metal = 0.0f, rough = 0.6f, spec = 0.04f;
        bool  glass = false;
        float opacity = 1.0f;
    };
    enum Kind : uint8_t { Box, Ball, Cyl, Tri };
    struct Prim {
        Kind kind = Box;
        int  mat = 0;
        glm::mat4 toLocal{1.0f};     // (shapes) world -> the shape's own -0.5..0.5 space
        glm::mat3 normalOut{1.0f};   // (shapes) its own normals -> the world's
        glm::vec3 a{0.0f}, b{0.0f}, c{0.0f};   // (triangles) corners in the world
        glm::vec3 lo{0.0f}, hi{0.0f};
        float halfY = 0.5f;          // (boxes) a Plane is thin
    };
    struct Node { glm::vec3 lo, hi; int first = 0, count = 0, left = -1; };
    // (A surface light: pos the middle of its glowing side, halfU / halfV half its width and
    // height, dir the way it shines; each sample comes from a random spot on it, so its
    // shadows are soft like a real lamp panel's.)
    struct Lamp { glm::vec3 pos, dir, color; float range, cosCone; bool spot; bool surface = false; glm::vec3 halfU{0.0f}, halfV{0.0f}; };

    std::vector<Mat>  mats;
    std::vector<Prim> prims;
    std::vector<Node> nodes;
    std::vector<Lamp> lamps;
    size_t            triangles = 0, parts = 0;
    std::unique_ptr<Terrain> terrain;   // a copy (null = none)
    // The sky and the sun.
    glm::vec3 sunDir{0, 1, 0}, sunLight{0.0f}, zenith{0.0f}, horizon{0.0f}, ground{0.0f};
    float     sunCos = 0.9999f;          // how wide the sun is (its shadows' softness)
    bool      showSky = true;

    glm::vec3 sky(const glm::vec3& d) const {
        if (d.y >= 0.0f) return glm::mix(horizon, zenith, std::sqrt(std::min(1.0f, d.y)));
        return glm::mix(horizon, ground, std::sqrt(std::min(1.0f, -d.y)));
    }

    void buildBvh() {
        nodes.clear();
        if (prims.empty()) return;
        nodes.reserve(prims.size() * 2);
        std::vector<glm::vec3> mid(prims.size());
        for (size_t i = 0; i < prims.size(); ++i) mid[i] = (prims[i].lo + prims[i].hi) * 0.5f;
        std::vector<int> order(prims.size());
        for (size_t i = 0; i < order.size(); ++i) order[i] = (int)i;
        struct Job { int node, first, count; };
        std::vector<Job> jobs;
        nodes.push_back({});
        jobs.push_back({0, 0, (int)prims.size()});
        while (!jobs.empty()) {
            const Job j = jobs.back();
            jobs.pop_back();
            glm::vec3 lo(1e30f), hi(-1e30f), mlo(1e30f), mhi(-1e30f);
            for (int i = j.first; i < j.first + j.count; ++i) {
                const Prim& p = prims[order[i]];
                lo = glm::min(lo, p.lo); hi = glm::max(hi, p.hi);
                mlo = glm::min(mlo, mid[order[i]]); mhi = glm::max(mhi, mid[order[i]]);
            }
            nodes[j.node].lo = lo;
            nodes[j.node].hi = hi;
            const glm::vec3 ext = mhi - mlo;
            const int axis = ext.x > ext.y ? (ext.x > ext.z ? 0 : 2) : (ext.y > ext.z ? 1 : 2);
            if (j.count <= 4 || ext[axis] < 1e-6f) {
                nodes[j.node].first = j.first;
                nodes[j.node].count = j.count;
                continue;
            }
            const int half = j.count / 2;
            std::nth_element(order.begin() + j.first, order.begin() + j.first + half, order.begin() + j.first + j.count,
                             [&](int a, int b) { return mid[a][axis] < mid[b][axis]; });
            const int left = (int)nodes.size();
            nodes.push_back({});
            nodes.push_back({});
            nodes[j.node].left = left;
            jobs.push_back({left, j.first, half});
            jobs.push_back({left + 1, j.first + half, j.count - half});
        }
        std::vector<Prim> sorted(prims.size());
        for (size_t i = 0; i < order.size(); ++i) sorted[i] = prims[order[i]];
        prims.swap(sorted);
    }

    static bool boxHit(const glm::vec3& o, const glm::vec3& inv, const glm::vec3& lo, const glm::vec3& hi, float maxT) {
        const glm::vec3 t0 = (lo - o) * inv, t1 = (hi - o) * inv;
        const glm::vec3 a = glm::min(t0, t1), b = glm::max(t0, t1);
        const float enter = std::max(std::max(a.x, a.y), std::max(a.z, 0.0f));
        const float leave = std::min(std::min(b.x, b.y), std::min(b.z, maxT));
        return enter <= leave;
    }

    // One shape. `t` comes back shorter when it's hit nearer.
    static bool hitPrim(const Prim& p, const glm::vec3& o, const glm::vec3& d, float& t, glm::vec3& n) {
        if (p.kind == Tri) {
            const glm::vec3 e1 = p.b - p.a, e2 = p.c - p.a, q = glm::cross(d, e2);
            const float det = glm::dot(e1, q);
            if (std::abs(det) < 1e-12f) return false;
            const float inv = 1.0f / det;
            const glm::vec3 s = o - p.a;
            const float u = glm::dot(s, q) * inv;
            if (u < 0.0f || u > 1.0f) return false;
            const glm::vec3 r = glm::cross(s, e1);
            const float v = glm::dot(d, r) * inv;
            if (v < 0.0f || u + v > 1.0f) return false;
            const float tt = glm::dot(e2, r) * inv;
            if (tt < kEps || tt >= t) return false;
            t = tt;
            n = glm::normalize(glm::cross(e1, e2));
            return true;
        }
        const glm::vec3 lo = glm::vec3(p.toLocal * glm::vec4(o, 1.0f)), ld = glm::vec3(p.toLocal * glm::vec4(d, 0.0f));
        glm::vec3 nl;
        float tt = 1e30f;
        if (p.kind == Box) {
            const glm::vec3 half(0.5f, p.halfY, 0.5f);
            float enter = -1e30f, leave = 1e30f;
            int ax = -1; float sign = 1.0f;
            for (int i = 0; i < 3; ++i) {
                if (std::abs(ld[i]) < 1e-12f) { if (std::abs(lo[i]) > half[i]) return false; continue; }
                float a = (-half[i] - lo[i]) / ld[i], b = (half[i] - lo[i]) / ld[i];
                float s = -1.0f;
                if (a > b) { std::swap(a, b); s = 1.0f; }
                if (a > enter) { enter = a; ax = i; sign = s; }
                leave = std::min(leave, b);
                if (enter > leave) return false;
            }
            if (ax < 0) return false;
            if (enter > kEps) { tt = enter; nl = glm::vec3(0.0f); nl[ax] = sign; }
            else return false;   // (inside a box: the rays that start there are leaving)
        } else if (p.kind == Ball) {
            const float A = glm::dot(ld, ld), B = glm::dot(lo, ld), C = glm::dot(lo, lo) - 0.25f;
            const float disc = B * B - A * C;
            if (disc < 0.0f) return false;
            const float sq = std::sqrt(disc);
            tt = (-B - sq) / A;
            if (tt <= kEps) tt = (-B + sq) / A;
            if (tt <= kEps) return false;
            nl = lo + ld * tt;
        } else {   // a cylinder, round about its Y axis
            const float A = ld.x * ld.x + ld.z * ld.z, B = lo.x * ld.x + lo.z * ld.z, C = lo.x * lo.x + lo.z * lo.z - 0.25f;
            if (A > 1e-12f) {
                const float disc = B * B - A * C;
                if (disc >= 0.0f) {
                    const float sq = std::sqrt(disc);
                    for (float c : {(-B - sq) / A, (-B + sq) / A}) {
                        if (c <= kEps || c >= tt) continue;
                        const float y = lo.y + ld.y * c;
                        if (std::abs(y) <= 0.5f) { tt = c; nl = glm::vec3(lo.x + ld.x * c, 0.0f, lo.z + ld.z * c); break; }
                    }
                }
            }
            if (std::abs(ld.y) > 1e-12f)
                for (float cap : {-0.5f, 0.5f}) {
                    const float c = (cap - lo.y) / ld.y;
                    if (c <= kEps || c >= tt) continue;
                    const float x = lo.x + ld.x * c, z = lo.z + ld.z * c;
                    if (x * x + z * z <= 0.25f) { tt = c; nl = glm::vec3(0.0f, cap, 0.0f); }
                }
            if (tt >= 1e29f) return false;
        }
        if (tt >= t) return false;
        t = tt;
        n = glm::normalize(p.normalOut * nl);
        return true;
    }

    bool trace(const glm::vec3& o, const glm::vec3& d, float maxT, float& t, glm::vec3& n, int& mat, bool& onTerrain) const {
        t = maxT;
        mat = -1;
        onTerrain = false;
        if (!nodes.empty()) {
            const glm::vec3 inv(1.0f / (std::abs(d.x) > 1e-12f ? d.x : 1e-12f), 1.0f / (std::abs(d.y) > 1e-12f ? d.y : 1e-12f),
                                1.0f / (std::abs(d.z) > 1e-12f ? d.z : 1e-12f));
            int stack[64];
            int top = 0;
            stack[top++] = 0;
            while (top > 0) {
                const Node& nd = nodes[stack[--top]];
                if (!boxHit(o, inv, nd.lo, nd.hi, t)) continue;
                if (nd.left < 0) {
                    for (int i = nd.first; i < nd.first + nd.count; ++i)
                        if (hitPrim(prims[i], o, d, t, n)) mat = prims[i].mat;
                } else if (top < 62) {
                    stack[top++] = nd.left;
                    stack[top++] = nd.left + 1;
                }
            }
        }
        if (terrain) {
            float tt;
            glm::vec3 tn;
            if (terrain->raycast(o, d, std::min(t, 1e5f), tt, &tn) && tt > kEps && tt < t) {
                t = tt;
                n = tn;
                mat = -1;
                onTerrain = true;
            }
        }
        return mat >= 0 || onTerrain;
    }

    // How much light gets from `o` to `maxT` along `d` (glass and see-through parts let some by).
    float through(glm::vec3 o, const glm::vec3& d, float maxT) const {
        float keep = 1.0f;
        for (int i = 0; i < 4 && keep > 0.01f; ++i) {
            float t; glm::vec3 n; int m; bool ter;
            if (!trace(o, d, maxT, t, n, m, ter)) return keep;
            if (ter) return 0.0f;
            const Mat& mt = mats[m];
            const float pass = mt.glass ? 0.85f * (1.0f - mt.opacity * 0.2f) : 1.0f - mt.opacity;
            keep *= pass;
            o += d * (t + kEps);
            maxT -= t + kEps;
            if (maxT <= 0.0f) break;
        }
        return keep;
    }

    glm::vec3 terrainColor(const glm::vec3& p) const {
        switch (terrain->materialAt(p.x, p.z)) {
        case TerrainMaterial::Grass: return {0.20f, 0.36f, 0.12f};
        case TerrainMaterial::Dirt:  return {0.33f, 0.24f, 0.15f};
        case TerrainMaterial::Sand:  return {0.75f, 0.66f, 0.46f};
        case TerrainMaterial::Rock:  return {0.38f, 0.37f, 0.36f};
        case TerrainMaterial::Snow:  return {0.90f, 0.92f, 0.95f};
        case TerrainMaterial::Mud:   return {0.22f, 0.17f, 0.12f};
        }
        return glm::vec3(0.4f);
    }

    // The light coming back along a camera ray.
    glm::vec3 radiance(glm::vec3 o, glm::vec3 d, int bounces, Rng& rng) const {
        glm::vec3 sum(0.0f), keep(1.0f);
        bool sharp = true;   // (the camera, a mirror or glass: the sun's disc and lamps show)
        int skips = 0;       // see-through parts passed straight through
        for (int depth = 0; depth <= bounces + 4; ++depth) {
            float t; glm::vec3 n; int m; bool ter;
            if (!trace(o, d, 1e30f, t, n, m, ter)) {
                glm::vec3 s = sky(d);
                if (sharp && glm::dot(d, sunDir) > sunCos) s += sunLight * 40.0f;
                sum += keep * s;
                break;
            }
            const glm::vec3 p = o + d * t;
            Mat mt;
            if (ter) { mt.albedo = terrainColor(p); mt.rough = 0.9f; }
            else mt = mats[m];
            // See-through parts (Transparency): some rays carry straight on.
            if (!mt.glass && mt.opacity < 1.0f && rng.f() > mt.opacity) {
                o = p + d * kEps;
                if (++skips < 16) --depth;
                continue;
            }
            sum += keep * mt.emit;
            if (depth >= bounces) break;
            const bool front = glm::dot(n, d) < 0.0f;
            const glm::vec3 nf = front ? n : -n;
            const float cosI = std::max(0.0f, -glm::dot(d, nf));
            // Glass: reflect or go through, as real glass does at that angle.
            if (mt.glass) {
                const float eta = front ? 1.0f / 1.5f : 1.5f;
                const float f0 = 0.04f, F = f0 + (1.0f - f0) * std::pow(1.0f - cosI, 5.0f);
                const glm::vec3 refr = glm::refract(d, nf, eta);
                if (rng.f() < F || glm::dot(refr, refr) < 1e-6f) {
                    d = glm::reflect(d, nf);
                    o = p + nf * kEps;
                } else {
                    d = glm::normalize(refr);
                    o = p - nf * kEps;
                    keep *= glm::mix(glm::vec3(1.0f), mt.albedo, 0.5f);
                }
                sharp = true;
                continue;
            }
            // Shiny (metal, or the shine on top of paint) or flat (diffuse)?
            const float F = mt.spec + (1.0f - mt.spec) * std::pow(1.0f - cosI, 5.0f);
            const float pSpec = mt.metal > 0.5f ? 1.0f : F * (1.0f - mt.rough * 0.5f);
            if (rng.f() < pSpec) {
                const glm::vec3 r = glm::reflect(d, nf);
                glm::vec3 nd = glm::normalize(r + inBall(rng) * (mt.rough * mt.rough));
                if (glm::dot(nd, nf) <= 0.0f) nd = r;
                if (mt.metal > 0.5f) keep *= mt.albedo;
                d = nd;
                o = p + nf * kEps;
                sharp = mt.rough < 0.25f;
            } else {
                keep *= mt.albedo;
                o = p + nf * kEps;
                // Light straight from the sun and the lamps (with their shadows)...
                const float sunCosN = glm::dot(nf, sunDir);
                if (sunCosN > 0.0f && glm::dot(sunLight, sunLight) > 0.0f) {
                    // (a random point on the sun's disc: soft shadow edges)
                    const glm::vec3 jitter = inBall(rng) * std::sqrt(std::max(0.0f, 1.0f - sunCos * sunCos));
                    const glm::vec3 L = glm::normalize(sunDir + jitter);
                    const float c = glm::dot(nf, L);
                    if (c > 0.0f) sum += keep * sunLight * c * through(o, L, 1e30f);
                }
                for (const Lamp& l : lamps) {
                    glm::vec3 from = l.pos;
                    if (l.surface) {
                        if (glm::dot(o - l.pos, l.dir) <= 0.0f) continue;   // (behind the glowing side)
                        from += l.halfU * (rng.f() * 2.0f - 1.0f) + l.halfV * (rng.f() * 2.0f - 1.0f);
                    }
                    glm::vec3 L = from - o;
                    const float dist = glm::length(L);
                    if (dist >= l.range || dist < 1e-4f) continue;
                    L /= dist;
                    const float c = glm::dot(nf, L);
                    if (c <= 0.0f) continue;
                    if ((l.spot || l.surface) && glm::dot(-L, l.dir) < l.cosCone) continue;
                    const float fall = (1.0f - dist / l.range) * (1.0f - dist / l.range);
                    sum += keep * l.color * (c * fall) * through(o, L, dist - kEps);
                }
                // ...then bounce on for the light from everything else.
                d = cosineDir(nf, rng);
                sharp = false;
            }
            if (depth >= 3) {   // (Russian roulette: dim paths stop early, the rest count for more)
                const float q = std::clamp(std::max(keep.x, std::max(keep.y, keep.z)), 0.05f, 0.95f);
                if (rng.f() > q) break;
                keep /= q;
            }
        }
        return sum;
    }
};

// --- building it from the scene ------------------------------------------------------

PathTracer::PathTracer() : m_world(std::make_unique<World>()) {}
PathTracer::~PathTracer() = default;

size_t PathTracer::triangles() const { return m_world->triangles; }
size_t PathTracer::parts() const { return m_world->parts; }

void PathTracer::build(Scene& scene) {
    auto w = std::make_unique<World>();
    const Environment& env = scene.environment();
    w->sunDir = env.sunDirection();
    w->sunLight = toLinear(env.sunColor) * env.sunIntensity * (env.sunElevation > -2.0f ? 1.0f : 0.0f);
    const float sunAngle = glm::radians(0.5f * std::max(0.2f, env.sunSize) * (1.0f + env.shadowSoftness));
    w->sunCos = std::cos(sunAngle);
    const float skyLight = std::max(0.05f, env.ambientIntensity * 1.4f) * env.skyBrightness;
    w->showSky = env.showSky;
    if (env.showSky) {
        w->zenith = toLinear(env.skyZenith) * skyLight;
        w->horizon = toLinear(env.skyHorizon) * skyLight;
        w->ground = toLinear(env.skyGround) * skyLight;
    } else {
        w->zenith = w->horizon = toLinear(env.ambientColor) * skyLight;
        w->ground = toLinear(env.groundAmbient) * skyLight;
    }
    if (!scene.terrain().empty()) w->terrain = std::make_unique<Terrain>(scene.terrain());

    std::vector<SceneNode*> stack{scene.root()};
    while (!stack.empty()) {
        SceneNode* n = stack.back();
        stack.pop_back();
        if (!n->shown() || n->isViewportFrame()) continue;
        for (auto& c : n->children) stack.push_back(c.get());
        const glm::mat4 M = n->worldMatrix();
        if (n->isLight()) {
            // (Where it shines from and which way: the same as the live view, LightShape.h.
            // Spot lights used to aim down their -Z here and down their -Y there.)
            const LightShape sh = lightShape(*n, M);
            World::Lamp l;
            l.pos = sh.pos;
            l.dir = sh.dir;
            l.color = toLinear(n->color) * std::max(0.0f, n->brightness);
            l.range = std::max(0.1f, n->range);
            l.spot = n->lightType == LightType::Spot;
            l.surface = sh.surface;
            l.halfU = sh.halfU;
            l.halfV = sh.halfV;
            l.cosCone = std::cos(glm::radians(std::clamp(n->spotAngle, 0.0f, lightAngleMax(*n)) * 0.5f));
            w->lamps.push_back(l);
            continue;
        }
        if (!n->isPart() || n->internal || n->shownTransparency() >= 0.99f) continue;
        World::Mat mt;
        mt.albedo = toLinear(n->color);
        mt.opacity = 1.0f - n->transparency;
        switch (n->material) {
        case Material::Metal: case Material::Foil: case Material::DiamondPlate:
            mt.metal = 1.0f; mt.rough = n->material == Material::Foil ? 0.12f : 0.35f; break;
        case Material::Neon: mt.emit = mt.albedo * 4.0f; break;
        case Material::Glass: mt.glass = true; mt.rough = 0.0f; break;
        case Material::Ice: mt.rough = 0.1f; mt.spec = 0.06f; break;
        case Material::SmoothPlastic: mt.rough = 0.25f; break;
        case Material::Marble: mt.rough = 0.2f; break;
        default: mt.rough = 0.7f; break;
        }
        if (n->transparency > 0.05f && n->material == Material::Glass) mt.opacity = 1.0f - n->transparency;
        const int matIndex = (int)w->mats.size();
        w->mats.push_back(mt);
        ++w->parts;

        if (n->primitiveType == PrimitiveType::Mesh && n->editMesh) {
            const EditMesh& em = *n->editMesh;
            std::vector<glm::vec3> wv(em.verts.size());
            for (size_t i = 0; i < em.verts.size(); ++i) wv[i] = glm::vec3(M * glm::vec4(em.verts[i], 1.0f));
            for (const auto& f : em.faces)
                for (size_t k = 1; k + 1 < f.size(); ++k) {
                    if (f[0] >= wv.size() || f[k] >= wv.size() || f[k + 1] >= wv.size()) continue;
                    World::Prim p;
                    p.kind = World::Tri;
                    p.mat = matIndex;
                    p.a = wv[f[0]]; p.b = wv[f[k]]; p.c = wv[f[k + 1]];
                    p.lo = glm::min(p.a, glm::min(p.b, p.c)) - glm::vec3(1e-4f);
                    p.hi = glm::max(p.a, glm::max(p.b, p.c)) + glm::vec3(1e-4f);
                    w->prims.push_back(p);
                    ++w->triangles;
                }
            continue;
        }
        World::Prim p;
        p.mat = matIndex;
        p.kind = n->primitiveType == PrimitiveType::Sphere ? World::Ball
               : n->primitiveType == PrimitiveType::Cylinder ? World::Cyl : World::Box;
        if (n->primitiveType == PrimitiveType::Plane) p.halfY = 0.02f;
        if (std::abs(glm::determinant(glm::mat3(M))) < 1e-12f) continue;
        p.toLocal = glm::inverse(M);
        p.normalOut = glm::transpose(glm::mat3(p.toLocal));
        p.lo = glm::vec3(1e30f); p.hi = glm::vec3(-1e30f);
        for (int i = 0; i < 8; ++i) {
            const glm::vec3 c((i & 1) ? 0.5f : -0.5f, (i & 2) ? p.halfY : -p.halfY, (i & 4) ? 0.5f : -0.5f);
            const glm::vec3 wc = glm::vec3(M * glm::vec4(c, 1.0f));
            p.lo = glm::min(p.lo, wc); p.hi = glm::max(p.hi, wc);
        }
        w->prims.push_back(p);
    }
    w->buildBvh();
    m_world = std::move(w);
    restart();
}

void PathTracer::setCamera(const glm::mat4& view, const glm::mat4& proj, int width, int height) {
    width = std::clamp(width, 1, 4096);
    height = std::clamp(height, 1, 4096);
    if (view == m_view && proj == m_proj && width == m_w && height == m_h) return;
    m_view = view;
    m_proj = proj;
    m_invViewProj = glm::inverse(proj * view);
    m_eye = glm::vec3(glm::inverse(view)[3]);
    m_w = width;
    m_h = height;
    restart();
}

void PathTracer::restart() {
    m_samples = 0;
    m_row = 0;
    m_sum.assign((size_t)m_w * m_h, glm::vec3(0.0f));
    m_image.assign((size_t)m_w * m_h * 4, 0);
    m_imageDirty = true;
}

bool PathTracer::trace(const glm::vec3& from, const glm::vec3& dir, Hit& hit, float maxT) const {
    float t; glm::vec3 n; int m; bool ter;
    if (!m_world->trace(from, glm::normalize(dir), maxT, t, n, m, ter)) return false;
    hit.t = t;
    hit.n = n;
    hit.material = m;
    hit.terrain = ter;
    return true;
}

void PathTracer::renderRows(int y0, int y1) {
    const World& w = *m_world;
    for (int y = y0; y < y1; ++y)
        for (int x = 0; x < m_w; ++x) {
            Rng rng(hash((uint32_t)(y * m_w + x) * 9781u + (uint32_t)m_samples * 6271u + 1u));
            const float nx = ((float)x + rng.f()) / (float)m_w * 2.0f - 1.0f;
            const float ny = 1.0f - ((float)y + rng.f()) / (float)m_h * 2.0f;
            glm::vec4 a = m_invViewProj * glm::vec4(nx, ny, -1.0f, 1.0f);
            glm::vec4 b = m_invViewProj * glm::vec4(nx, ny, 1.0f, 1.0f);
            const glm::vec3 from = glm::vec3(a) / a.w, to = glm::vec3(b) / b.w;
            glm::vec3 c = w.radiance(from, glm::normalize(to - from), std::max(0, maxBounces), rng);
            if (!std::isfinite(c.x) || !std::isfinite(c.y) || !std::isfinite(c.z)) c = glm::vec3(0.0f);
            c = glm::min(c, glm::vec3(50.0f));   // (one lucky ray straight at the sun doesn't leave a white speck)
            m_sum[(size_t)y * m_w + x] += c;
        }
}

bool PathTracer::work(float ms) {
    if (m_w <= 0 || m_h <= 0 || m_sum.empty()) return false;
    const auto start = std::chrono::steady_clock::now();
    const int threads = std::clamp((int)std::thread::hardware_concurrency(), 1, 16);
    bool changed = false;
    for (;;) {
        // A band of rows, one per thread (a few each), all at once.
        const int band = std::min(m_h - m_row, threads * 2);
        std::vector<std::thread> pool;
        const int per = (band + threads - 1) / threads;
        for (int t = 0; t < threads; ++t) {
            const int a = m_row + t * per, b = std::min(m_row + band, a + per);
            if (a >= b) break;
            if (t == threads - 1 || b == m_row + band) { renderRows(a, b); continue; }
            pool.emplace_back([this, a, b] { renderRows(a, b); });
        }
        for (auto& th : pool) th.join();
        m_row += band;
        changed = true;
        if (m_row >= m_h) { m_row = 0; ++m_samples; }
        const float spent = std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - start).count();
        if (spent >= ms) break;
    }
    m_imageDirty = m_imageDirty || changed;
    return changed;
}

glm::vec3 PathTracer::pixel(int x, int y) const {
    if (x < 0 || y < 0 || x >= m_w || y >= m_h) return glm::vec3(0.0f);
    const int n = m_samples + (y < m_row ? 1 : 0);
    return n > 0 ? m_sum[(size_t)y * m_w + x] / (float)n : glm::vec3(0.0f);
}

const std::vector<uint8_t>& PathTracer::image() {
    if (!m_imageDirty) return m_image;
    m_imageDirty = false;
    for (int y = 0; y < m_h; ++y)
        for (int x = 0; x < m_w; ++x) {
            const glm::vec3 c = glm::pow(aces(pixel(x, y) * exposure), glm::vec3(1.0f / 2.2f));
            uint8_t* o = &m_image[((size_t)y * m_w + x) * 4];
            o[0] = (uint8_t)std::lround(c.r * 255.0f);
            o[1] = (uint8_t)std::lround(c.g * 255.0f);
            o[2] = (uint8_t)std::lround(c.b * 255.0f);
            o[3] = 255;
        }
    return m_image;
}
