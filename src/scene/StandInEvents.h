#pragma once
// Events that the engine's C++ side (the game UI, 3D handles) raises on Roblox stand-in
// objects (scripting/StandIns.h): a UIDragDetector being dragged, a Handles knob pulled,
// a HandleAdornment clicked. The scripts' side (scripting/StandInsLive.cpp) takes them
// every frame and fires the object's own Lua signals (drag.DragStart:Connect...).
//
// Also small helpers for reading a stand-in's kept properties from C++ (they live in the
// object's attributes, see scripting/StandIns.h).
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#include <glm/glm.hpp>

#include "SceneNode.h"

namespace StandInEvents {

struct Event {
    uint64_t    id = 0;        // the stand-in object
    std::string name;          // "DragStart", "MouseDrag", "MouseButton1Down"...
    std::string text;          // a NormalId / Axis name when the event has one ("Top", "X")
    double      a = 0, b = 0, c = 0;   // numbers (a position, a distance, an angle)
};

inline std::vector<Event>& queue() { static std::vector<Event> q; return q; }
inline void push(uint64_t id, const char* name, const std::string& text = {}, double a = 0, double b = 0, double c = 0) {
    if (queue().size() < 4096) queue().push_back(Event{id, name, text, a, b, c});
}
inline std::vector<Event> take() { std::vector<Event> out; out.swap(queue()); return out; }

// --- reading a stand-in from C++ ---
inline const char* classOf(const SceneNode* n) {
    if (!n) return nullptr;
    for (const Attribute& a : n->attributes)
        if (a.name == "RobloxClass") return a.type == Attribute::String ? a.s.c_str() : nullptr;
    return nullptr;
}
inline bool isClass(const SceneNode* n, const char* cls) {
    const char* c = classOf(n);
    return c && std::strcmp(c, cls) == 0;
}
inline const SceneNode* child(const SceneNode* n, const char* cls) {
    if (!n) return nullptr;
    for (const auto& c : n->children)
        if (isClass(c.get(), cls)) return c.get();
    return nullptr;
}
inline float num(const SceneNode* n, const char* k, float d) {
    const Attribute* a = n->findAttribute(k);
    return a && a->type == Attribute::Number && std::isfinite(a->n) ? (float)a->n : d;
}
inline bool flag(const SceneNode* n, const char* k, bool d) {
    const Attribute* a = n->findAttribute(k);
    return a && a->type == Attribute::Bool ? a->b : d;
}
inline glm::vec3 vec(const SceneNode* n, const char* k, glm::vec3 d) {
    const Attribute* a = n->findAttribute(k);
    return a && (a->type == Attribute::Vector3 || a->type == Attribute::Color3) ? a->v : d;
}
inline std::string str(const SceneNode* n, const char* k, const char* d = "") {
    const Attribute* a = n->findAttribute(k);
    return a && a->type == Attribute::String ? a->s : std::string(d);
}
inline uint64_t ref(const SceneNode* n, const char* k) {
    const Attribute* a = n->findAttribute(k);
    return a && a->type == Attribute::Number && a->n > 0 ? (uint64_t)a->n : 0;
}
inline void setNum(SceneNode* n, const char* k, double v) {
    for (Attribute& a : n->attributes)
        if (a.name == k) { a.type = Attribute::Number; a.n = v; return; }
    Attribute a; a.name = k; a.type = Attribute::Number; a.n = v;
    n->attributes.push_back(a);
}
// A CFrame kept as text (the 16 numbers of the matrix; "" = CFrame.new()), as LuaInstance keeps it.
inline glm::mat4 cframe(const SceneNode* n, const char* k) {
    glm::mat4 m(1.0f);
    const Attribute* a = n->findAttribute(k);
    if (!a || a->type != Attribute::String || a->s.empty()) return m;
    const char* p = a->s.c_str();
    for (int i = 0; i < 16; ++i) {
        char* end = nullptr;
        float v = std::strtof(p, &end);
        if (end == p) return glm::mat4(1.0f);
        m[i / 4][i % 4] = v;
        p = end;
    }
    return m;
}

} // namespace StandInEvents
