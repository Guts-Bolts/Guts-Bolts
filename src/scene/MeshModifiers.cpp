#include "MeshModifiers.h"
#include "EditMesh.h"
#include "SceneNode.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <nlohmann/json.hpp>

namespace MeshModifiers {

namespace {
using json = nlohmann::json;
constexpr size_t kMostCorners = 2000000;   // (a result bigger than this stops growing)

json vec(const glm::vec3& v) { return json::array({v.x, v.y, v.z}); }
glm::vec3 vec(const json& j, glm::vec3 fallback) {
    if (!j.is_array() || j.size() != 3) return fallback;
    for (const json& x : j) if (!x.is_number()) return fallback;
    return {j[0].get<float>(), j[1].get<float>(), j[2].get<float>()};
}
float finite(float v, float fallback) { return std::isfinite(v) ? v : fallback; }

void bounds(const EditMesh& m, glm::vec3& lo, glm::vec3& hi) {
    lo = glm::vec3(1e30f); hi = glm::vec3(-1e30f);
    for (const glm::vec3& p : m.verts) { lo = glm::min(lo, p); hi = glm::max(hi, p); }
    if (m.verts.empty()) lo = hi = glm::vec3(0.0f);
}

// Only the corners and faces survive a step that changes them (UVs, normals and colours were
// laid out for the mesh as built).
void plain(EditMesh& m) {
    m.uvs.clear(); m.normals.clear(); m.colors.clear(); m.tangents.clear(); m.seams.clear();
    m.bones.clear(); m.bind.clear(); m.weights.clear();
}

void mirror(EditMesh& m, int axis, bool merge) {
    glm::vec3 lo, hi;
    bounds(m, lo, hi);
    const float eps = 1e-4f * glm::length(hi - lo) + 1e-5f;
    const uint32_t n = (uint32_t)m.verts.size();
    std::vector<uint32_t> copyOf(n);
    for (uint32_t i = 0; i < n; ++i) {
        const glm::vec3 p = m.verts[i];
        if (merge && std::abs(p[axis]) <= eps) { copyOf[i] = i; m.verts[i][axis] = 0.0f; continue; }   // on the seam: shared
        glm::vec3 q = p;
        q[axis] = -q[axis];
        copyOf[i] = (uint32_t)m.verts.size();
        m.verts.push_back(q);
    }
    const size_t faces = m.faces.size();
    std::vector<std::vector<uint32_t>> keep;
    keep.reserve(faces * 2);
    for (size_t f = 0; f < faces; ++f) {
        const std::vector<uint32_t>& face = m.faces[f];
        bool onSeam = merge;   // a face lying on the seam would be there twice, back to back: drop both
        for (uint32_t v : face) if (copyOf[v] != v) { onSeam = false; break; }
        if (onSeam) continue;
        keep.push_back(face);
        std::vector<uint32_t> flipped(face.rbegin(), face.rend());   // (mirrored: wound the other way to face out)
        for (uint32_t& v : flipped) v = copyOf[v];
        keep.push_back(std::move(flipped));
    }
    m.faces = std::move(keep);
    MeshEdit::Selection sel;
    MeshEdit::compact(m, sel);
}

void array(EditMesh& m, int count, const glm::vec3& relative, const glm::vec3& gap) {
    glm::vec3 lo, hi;
    bounds(m, lo, hi);
    const glm::vec3 step = relative * (hi - lo) + gap;
    const size_t nv = m.verts.size(), nf = m.faces.size();
    count = std::clamp(count, 1, 64);
    if (nv == 0) return;
    count = (int)std::min<size_t>((size_t)count, std::max<size_t>(1, kMostCorners / nv));
    for (int c = 1; c < count; ++c) {
        const uint32_t base = (uint32_t)m.verts.size();
        for (size_t i = 0; i < nv; ++i) m.verts.push_back(m.verts[i] + step * (float)c);
        for (size_t f = 0; f < nf; ++f) {
            std::vector<uint32_t> face = m.faces[f];
            for (uint32_t& v : face) v += base;
            m.faces.push_back(std::move(face));
        }
    }
}

void solidify(EditMesh& m, float thickness) {
    const uint32_t n = (uint32_t)m.verts.size();
    if (n == 0 || std::abs(thickness) < 1e-6f) return;
    // Each corner's "out" (the faces around it, bigger ones counting more).
    std::vector<glm::vec3> normal(n, glm::vec3(0.0f));
    for (const auto& f : m.faces) {
        glm::vec3 nn(0.0f);
        for (size_t i = 0; i < f.size(); ++i) {   // (Newell's way: works for any flat-ish face)
            const glm::vec3& a = m.verts[f[i]]; const glm::vec3& b = m.verts[f[(i + 1) % f.size()]];
            nn += glm::vec3((a.y - b.y) * (a.z + b.z), (a.z - b.z) * (a.x + b.x), (a.x - b.x) * (a.y + b.y));
        }
        for (uint32_t v : f) normal[v] += nn;
    }
    for (glm::vec3& v : normal) v = glm::length(v) > 1e-12f ? glm::normalize(v) : glm::vec3(0, 1, 0);
    for (uint32_t i = 0; i < n; ++i) m.verts.push_back(m.verts[i] - normal[i] * thickness);   // the inside wall
    // Edges used by one face only: the open edges, which get a wall joining outside and inside.
    std::map<std::pair<uint32_t, uint32_t>, int> uses;
    for (const auto& f : m.faces)
        for (size_t i = 0; i < f.size(); ++i) {
            uint32_t a = f[i], b = f[(i + 1) % f.size()];
            ++uses[{std::min(a, b), std::max(a, b)}];
        }
    const size_t nf = m.faces.size();
    for (size_t fi = 0; fi < nf; ++fi) {
        const std::vector<uint32_t> f = m.faces[fi];
        std::vector<uint32_t> inner(f.rbegin(), f.rend());
        for (uint32_t& v : inner) v += n;
        m.faces.push_back(std::move(inner));
        for (size_t i = 0; i < f.size(); ++i) {
            const uint32_t a = f[i], b = f[(i + 1) % f.size()];
            if (uses[{std::min(a, b), std::max(a, b)}] == 1) m.faces.push_back({b, a, a + n, b + n});
        }
    }
}
} // namespace

Modifier make(Type type) {
    Modifier m;
    m.type = type;
    return m;
}

std::vector<Modifier> parse(const std::string& text) {
    std::vector<Modifier> out;
    json j = json::parse(text, nullptr, false);
    if (!j.is_array()) return out;
    for (const json& mj : j) {
        if (!mj.is_object() || out.size() >= 16) continue;
        const std::string id = mj.value("type", std::string());
        int t = -1;
        for (int i = 0; i < kTypeCount; ++i) if (id == kTypeIds[i]) t = i;
        if (t < 0) continue;
        Modifier m = make((Type)t);
        m.enabled = mj.value("on", true);
        if (mj.contains("axis") && mj["axis"].is_array() && mj["axis"].size() == 3)
            for (int i = 0; i < 3; ++i) m.axis[i] = mj["axis"][i].is_boolean() && mj["axis"][i].get<bool>();
        m.merge = mj.value("merge", true);
        m.count = std::clamp(mj.value("count", 3), 1, 64);
        m.relative = glm::clamp(vec(mj.value("relative", json()), m.relative), glm::vec3(-100.0f), glm::vec3(100.0f));
        m.gap = glm::clamp(vec(mj.value("gap", json()), m.gap), glm::vec3(-10000.0f), glm::vec3(10000.0f));
        m.levels = std::clamp(mj.value("levels", 1), 1, 3);
        m.thickness = std::clamp(finite(mj.value("thickness", 0.2f), 0.2f), -100.0f, 100.0f);
        m.distance = std::clamp(finite(mj.value("distance", 0.01f), 0.01f), 0.0f, 100.0f);
        out.push_back(m);
    }
    return out;
}

std::string dump(const std::vector<Modifier>& stack) {
    json out = json::array();
    for (const Modifier& m : stack) {
        json j = {{"type", kTypeIds[(int)m.type]}, {"on", m.enabled}};
        switch (m.type) {
            case Type::Mirror:      j["axis"] = {m.axis[0], m.axis[1], m.axis[2]}; j["merge"] = m.merge; break;
            case Type::Array:       j["count"] = m.count; j["relative"] = vec(m.relative); j["gap"] = vec(m.gap); break;
            case Type::Subdivision: j["levels"] = m.levels; break;
            case Type::Solidify:    j["thickness"] = m.thickness; break;
            case Type::Weld:        j["distance"] = m.distance; break;
        }
        out.push_back(j);
    }
    return out.dump();
}

EditMesh evaluate(const EditMesh& base, const std::vector<Modifier>& stack) {
    EditMesh m = base;
    bool changed = false;
    for (const Modifier& mod : stack) {
        if (!mod.enabled || m.verts.size() > kMostCorners) continue;
        if (!changed) { plain(m); changed = true; }
        switch (mod.type) {
            case Type::Mirror:
                for (int a = 0; a < 3; ++a) if (mod.axis[a]) mirror(m, a, mod.merge);
                break;
            case Type::Array:
                array(m, mod.count, mod.relative, mod.gap);
                break;
            case Type::Subdivision:
                for (int i = 0; i < mod.levels && m.verts.size() * 4 < kMostCorners; ++i) {
                    MeshEdit::Selection sel;
                    MeshEdit::subdivideSmooth(m, sel);
                }
                break;
            case Type::Solidify:
                solidify(m, mod.thickness);
                break;
            case Type::Weld: {
                MeshEdit::Selection sel;   // (none picked = all of it)
                MeshEdit::mergeByDistance(m, sel, mod.distance);
                break;
            }
        }
    }
    return m;
}

// ---- On a part -------------------------------------------------------------------------------

namespace {
// The part's box (-0.5..0.5) <-> the mesh-as-built's space (studs).
glm::vec3 toBox(const SceneNode& n, const glm::vec3& p) {
    const glm::vec3 s = glm::max(glm::abs(n.transform.scale), glm::vec3(1e-6f));
    return (p - n.modCenter) / s;
}
glm::vec3 fromBox(const SceneNode& n, const glm::vec3& p) { return n.modCenter + p * n.transform.scale; }

// A resize since the result was made: stretch the mesh as built about the part's middle to match.
void followResize(SceneNode& n) {
    const glm::vec3 s = n.transform.scale;
    if (n.modSize.x <= 0.0f || n.modSize.y <= 0.0f || n.modSize.z <= 0.0f) { n.modSize = s; return; }
    if (glm::length(s - n.modSize) <= 1e-5f * glm::length(s)) return;
    const glm::vec3 ratio = s / n.modSize;
    auto base = std::make_shared<EditMesh>(*n.modBase);
    for (glm::vec3& p : base->verts) p = n.modCenter + (p - n.modCenter) * ratio;
    n.modBase = std::move(base);
    n.modSize = s;
}
void show(SceneNode& n, EditMesh mesh) {
    for (glm::vec3& p : mesh.verts) p = toBox(n, p);
    n.editMesh = std::make_shared<EditMesh>(std::move(mesh));
    MeshEdit::fit(n);       // (moves modCenter and modSize along)
    MeshEdit::refresh(n);
}
} // namespace

bool has(const SceneNode& n) {
    return n.primitiveType == PrimitiveType::Mesh && n.editMesh && n.modBase && !n.modifiers.empty();
}

void showResult(SceneNode& n) {
    if (!has(n)) return;
    if (n.modShowingBase) { syncBase(n); n.modShowingBase = false; }
    followResize(n);
    show(n, evaluate(*n.modBase, parse(n.modifiers)));
}

void showBase(SceneNode& n) {
    if (!has(n) || n.modShowingBase) return;
    followResize(n);
    show(n, *n.modBase);
    n.modShowingBase = true;
}

void syncBase(SceneNode& n) {
    if (!has(n) || !n.modShowingBase) return;
    auto base = std::make_shared<EditMesh>(*n.editMesh);
    for (glm::vec3& p : base->verts) p = fromBox(n, p);
    n.modBase = std::move(base);
    n.modSize = n.transform.scale;
}

void setStack(SceneNode& n, const std::vector<Modifier>& stack) {
    if (n.primitiveType != PrimitiveType::Mesh || !n.editMesh || n.editMesh->skinned()) return;
    if (stack.empty()) {   // the stack goes: back to the mesh as built
        if (has(n)) {
            if (n.modShowingBase) syncBase(n);
            else { followResize(n); show(n, *n.modBase); }
        }
        n.modifiers.clear();
        n.modBase.reset();
        n.modCenter = n.modSize = glm::vec3(0.0f);
        n.modShowingBase = false;
        return;
    }
    if (!has(n)) {   // the first one: what's there now is the mesh as built
        auto base = std::make_shared<EditMesh>(*n.editMesh);
        for (glm::vec3& p : base->verts) p *= n.transform.scale;
        n.modBase = std::move(base);
        n.modCenter = glm::vec3(0.0f);
        n.modSize = n.transform.scale;
        n.modShowingBase = false;
    }
    n.modifiers = dump(stack);
    if (!n.modShowingBase) showResult(n);
}

void applyAll(SceneNode& n) {
    if (!has(n)) return;
    if (n.modShowingBase) showResult(n);
    n.modifiers.clear();
    n.modBase.reset();
    n.modCenter = n.modSize = glm::vec3(0.0f);
}

} // namespace MeshModifiers
