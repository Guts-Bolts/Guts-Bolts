#include "ChangeWatch.h"
#include "../scene/Scene.h"
#include "../scene/SceneNode.h"
#include "../scene/Serializer.h"
#include "../scene/EditMesh.h"
#include "../scene/Terrain.h"
#include "../core/Jobs.h"

#include <algorithm>
#include <cstring>
#include <functional>
#include <string_view>
#include <vector>

namespace {

// Mixing numbers into one sum (a 64-bit FNV-style mix, word at a time).
struct Sum {
    uint64_t h = 1469598103934665603ull;
    void add(uint64_t v) { h = (h ^ v) * 1099511628211ull; h ^= h >> 29; }
    void add(float f) { uint32_t b; std::memcpy(&b, &f, 4); add((uint64_t)b); }
    void add(double d) { uint64_t b; std::memcpy(&b, &d, 8); add(b); }
    void add(const glm::vec3& v) { add(v.x); add(v.y); add(v.z); }
    void add(const void* p) { add((uint64_t)(uintptr_t)p); }
    void add(const std::string& s) { add((uint64_t)std::hash<std::string_view>{}(s)); add((uint64_t)s.size()); }
};

void addNode(Sum& s, const SceneNode& n) {
    s.add(&n);
    s.add(n.id);
    s.add((uint64_t)n.kind);
    s.add((uint64_t)n.children.size());
    s.add(n.name);
    const Transform& t = n.restPose ? *n.restPose : n.transform;   // (saved where it really is)
    s.add(t.position); s.add(t.rotation); s.add(n.transform.scale);
    s.add(n.color);
    s.add(n.transparency);
    s.add((uint64_t)n.material);
    s.add((uint64_t)n.primitiveType);
    const uint64_t flags = (uint64_t)n.visible | (uint64_t)n.anchored << 1 | (uint64_t)n.canCollide << 2 |
        (uint64_t)n.canTouch << 3 | (uint64_t)n.canQuery << 4 | (uint64_t)n.castShadow << 5 | (uint64_t)n.locked << 6 |
        (uint64_t)n.enabled << 7 | (uint64_t)n.negated << 8 | (uint64_t)n.isModule << 9 | (uint64_t)n.isLocal << 10 |
        (uint64_t)n.bone << 11 | (uint64_t)n.internal << 12;
    s.add(flags);
    s.add(n.mesh.get());
    if (const EditMesh* m = n.editMesh.get()) {
        s.add(m); s.add((uint64_t)m->verts.size()); s.add((uint64_t)m->faces.size());
        if (!m->verts.empty()) { s.add(m->verts.front()); s.add(m->verts.back()); }
    }
    if (!n.modifiers.empty()) { s.add(n.modifiers); s.add(n.modBase.get()); }   // a mesh's modifier stack
    if (!n.source.empty()) s.add(n.source);            // scripts (and animations' keyframes)
    if (!n.texture.empty()) s.add(n.texture);
    if (!n.materialVariant.empty()) s.add(n.materialVariant);
    if (!n.collisionGroup.empty()) s.add(n.collisionGroup);
    s.add((uint64_t)n.attributes.size());
    for (const Attribute& a : n.attributes) {
        s.add(a.name); s.add((uint64_t)a.type); s.add((uint64_t)a.b); s.add(a.n); s.add(a.v);
        if (!a.s.empty()) s.add(a.s);
    }
    s.add((uint64_t)n.tags.size());
    for (const std::string& tag : n.tags) s.add(tag);
}

} // namespace

uint64_t ChangeWatch::fingerprint(Scene& scene) {
    // Every object, in the order they're saved (so moving one in the tree changes it too).
    // Listing them is quick; summing each one is the slow bit, so that's shared over every
    // core (each object's sum only reads that object), then the sums are added up in order.
    static std::vector<const SceneNode*> order, stack;
    static std::vector<uint64_t> sums;
    order.clear();
    stack.clear();
    if (const SceneNode* root = scene.root()) stack.push_back(root);
    while (!stack.empty()) {
        const SceneNode* n = stack.back();
        stack.pop_back();
        order.push_back(n);
        for (auto it = n->children.rbegin(); it != n->children.rend(); ++it) stack.push_back(it->get());
    }
    sums.resize(order.size());
    Jobs::forEach(order.size(), [&](size_t first, size_t last) {
        for (size_t i = first; i < last; ++i) { Sum one; addNode(one, *order[i]); sums[i] = one.h; }
    }, 256);
    Sum s;
    for (uint64_t v : sums) s.add(v);
    // The selected objects in full: the Properties panel edits them, and it can change
    // anything about them.
    const auto& sel = scene.selection();
    s.add((uint64_t)sel.size());
    for (size_t i = 0; i < sel.size() && i < (size_t)kMostSelected; ++i)
        if (sel[i]) s.add(Serializer::nodeShallowToString(*sel[i]));
    // The game's own settings (lighting, rules, game info, the character) and the terrain.
    s.add(Serializer::settingsToString(scene, false));
    s.add((uint64_t)scene.terrain().version());
    return s.h;
}

double ChangeWatch::safetyInterval(double costMs) {
    return std::clamp(costMs * 60.0 / 1000.0, 2.0, 30.0);
}

bool ChangeWatch::due(Scene& scene, double now, bool quiet) {
    m_havePending = false;
    if (!m_known || m_costMs < kCheapMs) return true;   // small games: every frame, as always
    m_pending = fingerprint(scene);
    m_havePending = true;
    if (m_pending != m_print) return true;               // something changed
    return quiet && now - m_lastFull >= safetyInterval(m_costMs);   // the safety net
}

void ChangeWatch::checked(Scene& scene, double now, double costMs) {
    // Remember the game as it is now. (When the check was cheap no fingerprint was made
    // this frame, and none is needed until the checks get slow.)
    m_costMs = costMs;
    m_lastFull = now;
    m_known = true;
    if (costMs >= kCheapMs) m_print = m_havePending ? m_pending : fingerprint(scene);
    m_havePending = false;
}
