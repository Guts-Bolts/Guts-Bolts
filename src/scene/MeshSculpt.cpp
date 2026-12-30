#include "MeshSculpt.h"

#include <algorithm>
#include <cmath>

namespace Sculpt {

float falloff(float d) {
    if (d >= 1.0f) return 0.0f;
    if (d <= 0.0f) return 1.0f;
    const float t = 1.0f - d * d;
    return t * t;   // round in the middle, soft at the edge
}

std::vector<glm::vec3> vertexNormals(const EditMesh& m) {
    std::vector<glm::vec3> n(m.verts.size(), glm::vec3(0.0f));
    for (const auto& face : m.faces) {
        if (face.size() < 3) continue;
        glm::vec3 fn(0.0f);   // Newell's way: works for any flat-ish polygon, bigger faces count more
        for (size_t i = 0; i < face.size(); ++i) {
            const glm::vec3& a = m.verts[face[i]];
            const glm::vec3& b = m.verts[face[(i + 1) % face.size()]];
            fn.x += (a.y - b.y) * (a.z + b.z);
            fn.y += (a.z - b.z) * (a.x + b.x);
            fn.z += (a.x - b.x) * (a.y + b.y);
        }
        for (uint32_t v : face) if (v < n.size()) n[v] += fn;
    }
    for (auto& v : n) {
        const float l = glm::length(v);
        v = l > 1e-12f ? v / l : glm::vec3(0, 1, 0);
    }
    return n;
}

std::vector<std::vector<uint32_t>> neighbours(const EditMesh& m) {
    std::vector<std::vector<uint32_t>> nb(m.verts.size());
    for (const auto& face : m.faces)
        for (size_t i = 0; i < face.size(); ++i) {
            const uint32_t a = face[i], b = face[(i + 1) % face.size()];
            if (a >= nb.size() || b >= nb.size() || a == b) continue;
            nb[a].push_back(b);
            nb[b].push_back(a);
        }
    for (auto& l : nb) {
        std::sort(l.begin(), l.end());
        l.erase(std::unique(l.begin(), l.end()), l.end());
    }
    return nb;
}

namespace {
bool rayTri(const glm::vec3& ro, const glm::vec3& rd, const glm::vec3& a, const glm::vec3& b, const glm::vec3& c, float& t) {
    const glm::vec3 e1 = b - a, e2 = c - a;
    const glm::vec3 p = glm::cross(rd, e2);
    const float det = glm::dot(e1, p);
    if (std::fabs(det) < 1e-9f) return false;
    const float inv = 1.0f / det;
    const glm::vec3 s = ro - a;
    const float u = glm::dot(s, p) * inv;
    if (u < 0.0f || u > 1.0f) return false;
    const glm::vec3 q = glm::cross(s, e1);
    const float v = glm::dot(rd, q) * inv;
    if (v < 0.0f || u + v > 1.0f) return false;
    t = glm::dot(e2, q) * inv;
    return t > 0.0f;
}
} // namespace

bool rayHit(const EditMesh& m, const glm::mat4& M, const glm::vec3& ro, const glm::vec3& rd,
            glm::vec3& point, glm::vec3& normal, float* dist) {
    std::vector<glm::vec3> w(m.verts.size());
    for (size_t i = 0; i < w.size(); ++i) w[i] = glm::vec3(M * glm::vec4(m.verts[i], 1.0f));
    float best = 1e30f;
    bool hit = false;
    for (const auto& face : m.faces) {
        if (face.size() < 3) continue;
        for (size_t k = 1; k + 1 < face.size(); ++k) {
            float t;
            const glm::vec3 &a = w[face[0]], &b = w[face[k]], &c = w[face[k + 1]];
            if (rayTri(ro, rd, a, b, c, t) && t < best) {
                best = t;
                glm::vec3 n = glm::cross(b - a, c - a);
                normal = glm::length(n) > 1e-12f ? glm::normalize(n) : glm::vec3(0, 1, 0);
                hit = true;
            }
        }
    }
    if (!hit) return false;
    point = ro + rd * best;
    if (glm::dot(normal, rd) > 0.0f) normal = -normal;   // (the side facing the ray)
    if (dist) *dist = best;
    return true;
}

std::vector<float> weights(const EditMesh& m, const glm::mat4& M, const glm::vec3& center, float radius,
                           const std::vector<char>* hidden) {
    std::vector<float> w(m.verts.size(), 0.0f);
    const float r = std::max(radius, 1e-4f);
    for (size_t i = 0; i < w.size(); ++i) {
        if (hidden && i < hidden->size() && (*hidden)[i]) continue;
        const glm::vec3 p(M * glm::vec4(m.verts[i], 1.0f));
        w[i] = falloff(glm::length(p - center) / r);
    }
    return w;
}

int apply(EditMesh& m, const glm::mat4& M, const Dab& dab, const std::vector<char>* hidden,
          const std::vector<float>* fixed) {
    const size_t nv = m.verts.size();
    if (nv == 0) return 0;
    const std::vector<float> w = (fixed && fixed->size() == nv) ? *fixed : weights(m, M, dab.center, dab.radius, hidden);
    const glm::mat4 toLocal = glm::inverse(M);
    std::vector<glm::vec3> world(nv);
    for (size_t i = 0; i < nv; ++i) world[i] = glm::vec3(M * glm::vec4(m.verts[i], 1.0f));
    const float sign = dab.invert ? -1.0f : 1.0f;
    const glm::vec3 n = glm::length(dab.normal) > 1e-6f ? glm::normalize(dab.normal) : glm::vec3(0, 1, 0);

    std::vector<glm::vec3> out = world;
    switch (dab.brush) {
        case Brush::Draw: {
            // Push along the brush's own way out (the average of the corners under it, so
            // a stroke over a bend doesn't tear).
            glm::vec3 avg(0.0f);
            const auto vn = vertexNormals(m);
            for (size_t i = 0; i < nv; ++i)
                if (w[i] > 0.0f) avg += glm::normalize(glm::mat3(M) * vn[i]) * w[i];
            const glm::vec3 way = glm::length(avg) > 1e-6f ? glm::normalize(avg) : n;
            for (size_t i = 0; i < nv; ++i) out[i] += way * (w[i] * dab.amount * sign);
            break;
        }
        case Brush::Inflate: {
            const auto vn = vertexNormals(m);
            for (size_t i = 0; i < nv; ++i)
                if (w[i] > 0.0f) out[i] += glm::normalize(glm::mat3(M) * vn[i]) * (w[i] * dab.amount * sign);
            break;
        }
        case Brush::Smooth: {
            const auto nb = neighbours(m);
            const float k = std::clamp(dab.amount, 0.0f, 1.0f);
            for (size_t i = 0; i < nv; ++i) {
                if (w[i] <= 0.0f || nb[i].empty()) continue;
                glm::vec3 c(0.0f);
                for (uint32_t j : nb[i]) c += world[j];
                c /= (float)nb[i].size();
                out[i] = glm::mix(world[i], c, w[i] * k);
            }
            break;
        }
        case Brush::Pinch: {
            const float k = std::clamp(dab.amount, 0.0f, 1.0f) * sign;
            for (size_t i = 0; i < nv; ++i) {
                if (w[i] <= 0.0f) continue;
                glm::vec3 to = dab.center - world[i];
                to -= n * glm::dot(to, n);   // along the surface only
                out[i] += to * (w[i] * k);
            }
            break;
        }
        case Brush::Flatten: {
            // Toward the flat plane through the middle of the brush, facing the brush's way.
            const float k = std::clamp(dab.amount, 0.0f, 1.0f) * sign;
            for (size_t i = 0; i < nv; ++i) {
                if (w[i] <= 0.0f) continue;
                const float off = glm::dot(world[i] - dab.center, n);
                out[i] -= n * (off * w[i] * k);
            }
            break;
        }
        case Brush::Grab:
            for (size_t i = 0; i < nv; ++i) out[i] += dab.grab * w[i];
            break;
    }

    int moved = 0;
    for (size_t i = 0; i < nv; ++i) {
        if (hidden && i < hidden->size() && (*hidden)[i]) continue;
        if (glm::length(out[i] - world[i]) < 1e-7f) continue;
        m.verts[i] = glm::vec3(toLocal * glm::vec4(out[i], 1.0f));
        ++moved;
    }
    if (moved) m.normals.clear();   // (imported normals no longer fit the shape)
    return moved;
}

} // namespace Sculpt
