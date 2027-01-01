#include "Adornments.h"

#include "../renderer/Mesh.h"
#include "../renderer/Textures.h"
#include "../scene/Physics.h"
#include "../scene/Scene.h"
#include "../scene/SceneNode.h"
#include "../scene/StandInEvents.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <string>
#include <vector>
#include <glm/gtc/matrix_transform.hpp>

namespace Adornments {
namespace {

namespace SE = StandInEvents;

struct View {
    ImVec2 min, max;
    glm::mat4 vp;
    glm::vec3 cam;
};

ImU32 rgba(const glm::vec3& c, float transparency) {
    const float a = std::clamp(1.0f - transparency, 0.0f, 1.0f);
    return IM_COL32((int)(std::clamp(c.r, 0.0f, 1.0f) * 255), (int)(std::clamp(c.g, 0.0f, 1.0f) * 255),
                    (int)(std::clamp(c.b, 0.0f, 1.0f) * 255), (int)(a * 255));
}

bool proj(const View& v, const glm::vec3& p, ImVec2& out, float* depth = nullptr) {
    const glm::vec4 c = v.vp * glm::vec4(p, 1.0f);
    if (c.w < 0.05f) return false;
    out = ImVec2(v.min.x + (c.x / c.w * 0.5f + 0.5f) * (v.max.x - v.min.x),
                 v.min.y + (0.5f - c.y / c.w * 0.5f) * (v.max.y - v.min.y));
    if (depth) *depth = c.w;
    return true;
}

// How many pixels one stud is at p (sideways to the camera).
float pixelsPerStud(const View& v, const glm::vec3& p) {
    glm::vec3 d = p - v.cam;
    if (glm::length(d) < 1e-4f) return 1.0f;
    glm::vec3 side = glm::cross(glm::normalize(d), glm::vec3(0, 1, 0));
    if (glm::length(side) < 1e-3f) side = glm::vec3(1, 0, 0);
    side = glm::normalize(side);
    ImVec2 a, b;
    if (!proj(v, p, a) || !proj(v, p + side, b)) return 1.0f;
    return std::max(0.01f, std::hypot(b.x - a.x, b.y - a.y));
}

// A line in the world, cut where it goes behind the camera.
void line3(ImDrawList* dl, const View& v, glm::vec3 a, glm::vec3 b, ImU32 col, float thick) {
    glm::vec4 ca = v.vp * glm::vec4(a, 1.0f), cb = v.vp * glm::vec4(b, 1.0f);
    const float nearW = 0.05f;
    if (ca.w < nearW && cb.w < nearW) return;
    if (ca.w < nearW) { const float t = (nearW - ca.w) / (cb.w - ca.w); a = a + (b - a) * t; }
    else if (cb.w < nearW) { const float t = (nearW - cb.w) / (ca.w - cb.w); b = b + (a - b) * t; }
    ImVec2 pa, pb;
    if (!proj(v, a, pa) || !proj(v, b, pb)) return;
    dl->AddLine(pa, pb, col, thick);
}

// A flat shape in the world (skipped if any corner is behind the camera).
void poly3(ImDrawList* dl, const View& v, const std::vector<glm::vec3>& pts, ImU32 col) {
    std::vector<ImVec2> sp(pts.size());
    for (size_t i = 0; i < pts.size(); ++i) if (!proj(v, pts[i], sp[i])) return;
    dl->AddConvexPolyFilled(sp.data(), (int)sp.size(), col);
}

// Faces of a solid, back faces left out and the far ones drawn first, lit from the camera.
struct Face { std::vector<glm::vec3> pts; glm::vec3 normal; float depth; };
void solid(ImDrawList* dl, const View& v, std::vector<Face> faces, const glm::vec3& color, float transparency) {
    if (transparency >= 1.0f) return;
    std::vector<Face*> shown;
    for (Face& f : faces) {
        glm::vec3 c(0.0f);
        for (const glm::vec3& p : f.pts) c += p;
        c /= (float)std::max<size_t>(1, f.pts.size());
        const glm::vec3 toCam = v.cam - c;
        if (glm::dot(f.normal, toCam) <= 0.0f) continue;
        f.depth = glm::length(toCam);
        shown.push_back(&f);
    }
    std::sort(shown.begin(), shown.end(), [](const Face* a, const Face* b) { return a->depth > b->depth; });
    for (Face* f : shown) {
        glm::vec3 c(0.0f);
        for (const glm::vec3& p : f->pts) c += p;
        c /= (float)f->pts.size();
        const float lit = 0.55f + 0.45f * std::max(0.0f, glm::dot(glm::normalize(f->normal), glm::normalize(v.cam - c)));
        poly3(dl, v, f->pts, rgba(color * lit, transparency));
    }
}

// Where it is and how big: a part's own box, or the box around a model's parts.
bool boxOf(const SceneNode* n, glm::mat4& frame, glm::vec3& size) {
    if (!n) return false;
    if (n->isPart()) {
        const glm::mat4 m = n->worldMatrix();
        size = glm::vec3(glm::length(glm::vec3(m[0])), glm::length(glm::vec3(m[1])), glm::length(glm::vec3(m[2])));
        frame = m;
        for (int i = 0; i < 3; ++i) frame[i] = glm::vec4(glm::vec3(m[i]) / std::max(size[i], 1e-6f), 0.0f);
        return true;
    }
    glm::vec3 lo(1e30f), hi(-1e30f);
    bool any = false;
    std::vector<const SceneNode*> stack{n};
    while (!stack.empty()) {
        const SceneNode* s = stack.back();
        stack.pop_back();
        for (const auto& c : s->children) stack.push_back(c.get());
        if (!s->isPart()) continue;
        const glm::mat4 m = s->worldMatrix();
        for (int i = 0; i < 8; ++i) {
            const glm::vec3 p = glm::vec3(m * glm::vec4((i & 1) ? 0.5f : -0.5f, (i & 2) ? 0.5f : -0.5f, (i & 4) ? 0.5f : -0.5f, 1.0f));
            lo = glm::min(lo, p);
            hi = glm::max(hi, p);
            any = true;
        }
    }
    if (!any) return false;
    size = hi - lo;
    frame = glm::translate(glm::mat4(1.0f), (lo + hi) * 0.5f);
    return true;
}

glm::vec3 at(const glm::mat4& f, glm::vec3 p) { return glm::vec3(f * glm::vec4(p, 1.0f)); }
glm::vec3 dir(const glm::mat4& f, glm::vec3 d) { return glm::vec3(f * glm::vec4(d, 0.0f)); }

const glm::vec3 kNormals[6] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}, {-1, 0, 0}, {0, -1, 0}, {0, 0, -1}};
const char* const kFaceNames[6] = {"Right", "Top", "Back", "Left", "Bottom", "Front"};
const char* const kAxisNames[3] = {"X", "Y", "Z"};

std::vector<Face> boxFaces(const glm::mat4& f, const glm::vec3& size) {
    std::vector<Face> out;
    const glm::vec3 h = size * 0.5f;
    for (int i = 0; i < 6; ++i) {
        const glm::vec3 n = kNormals[i];
        glm::vec3 u = std::abs(n.y) > 0.5f ? glm::vec3(1, 0, 0) : glm::vec3(0, 1, 0);
        glm::vec3 w = glm::cross(n, u);
        Face face;
        for (int k = 0; k < 4; ++k) {
            const float su = (k == 0 || k == 3) ? -1.0f : 1.0f, sw = (k < 2) ? -1.0f : 1.0f;
            face.pts.push_back(at(f, (n + u * su + w * sw) * h));
        }
        face.normal = dir(f, n);
        out.push_back(face);
    }
    return out;
}

// Every stand-in object in the world and in our PlayerGui whose class is in `names`.
void collect(Scene& scene, SceneNode* priv, std::vector<SceneNode*>& out) {
    auto visit = [&](SceneNode* n) {
        const char* c = SE::classOf(n);
        if (!c) return;
        static const char* const kinds[] = {"SelectionBox", "SelectionSphere", "SurfaceSelection", "BoxHandleAdornment",
            "SphereHandleAdornment", "CylinderHandleAdornment", "ConeHandleAdornment", "LineHandleAdornment",
            "ImageHandleAdornment", "PyramidHandleAdornment", "WireframeHandleAdornment", "Handles", "ArcHandles"};
        for (const char* k : kinds) if (std::strcmp(c, k) == 0) { out.push_back(n); return; }
    };
    scene.forEach(visit);
    if (priv) {
        std::vector<SceneNode*> stack{priv};
        while (!stack.empty()) {
            SceneNode* s = stack.back();
            stack.pop_back();
            visit(s);
            for (auto& c : s->children) stack.push_back(c.get());
        }
    }
}

// A HandleAdornment's own frame: on its Adornee, moved by SizeRelativeOffset (in halves of
// the Adornee's size), then by its CFrame.
bool handleFrame(Scene& scene, const SceneNode* a, glm::mat4& f, glm::vec3* adorneeSize = nullptr) {
    glm::mat4 base;
    glm::vec3 size;
    if (!boxOf(scene.findById(SE::ref(a, "Adornee")), base, size)) return false;
    const glm::vec3 rel = SE::vec(a, "SizeRelativeOffset", glm::vec3(0.0f));
    f = base * glm::translate(glm::mat4(1.0f), rel * size * 0.5f) * SE::cframe(a, "CFrame");
    if (adorneeSize) *adorneeSize = size;
    return true;
}

// Knobs of a Handles / ArcHandles object, where the mouse can grab them.
struct Knob { uint64_t id; int which; glm::vec3 pos, axis; float radiusStuds; bool arc; };
void knobsOf(Scene& scene, const SceneNode* h, std::vector<Knob>& out) {
    glm::mat4 f;
    glm::vec3 size;
    if (!SE::flag(h, "Visible", true) || !boxOf(scene.findById(SE::ref(h, "Adornee")), f, size)) return;
    const bool arc = SE::isClass(h, "ArcHandles");
    if (!arc) {
        for (int i = 0; i < 6; ++i) {
            const glm::vec3 n = kNormals[i];
            const float out_ = std::abs(glm::dot(n, size)) * 0.5f + 1.0f;
            out.push_back({h->id, i, at(f, n * out_), glm::normalize(dir(f, n)), 0.45f, false});
        }
        return;
    }
    const float r = std::max(size.x, std::max(size.y, size.z)) * 0.5f + 1.5f;
    for (int ax = 0; ax < 3; ++ax) {   // two knobs on each ring (sideways of the axis)
        glm::vec3 a(0.0f); a[ax] = 1.0f;
        glm::vec3 s(0.0f); s[(ax + 1) % 3] = 1.0f;
        for (float sign : {1.0f, -1.0f})
            out.push_back({h->id, ax, at(f, s * r * sign), glm::normalize(dir(f, glm::cross(a, s) * sign)), 0.4f, true});
    }
}

void drawHandles(ImDrawList* dl, const View& v, Scene& scene, const SceneNode* h) {
    const glm::vec3 color = SE::vec(h, "Color3", glm::vec3(13, 105, 172) / 255.0f);
    std::vector<Knob> knobs;
    knobsOf(scene, h, knobs);
    if (knobs.empty()) return;
    if (SE::isClass(h, "ArcHandles")) {
        glm::mat4 f;
        glm::vec3 size;
        boxOf(scene.findById(SE::ref(h, "Adornee")), f, size);
        const float r = std::max(size.x, std::max(size.y, size.z)) * 0.5f + 1.5f;
        const glm::vec3 axisColor[3] = {{0.9f, 0.2f, 0.2f}, {0.2f, 0.85f, 0.25f}, {0.25f, 0.45f, 1.0f}};
        for (int ax = 0; ax < 3; ++ax) {
            glm::vec3 s(0.0f), t(0.0f);
            s[(ax + 1) % 3] = 1.0f; t[(ax + 2) % 3] = 1.0f;
            for (int i = 0; i < 48; ++i) {
                const float a0 = 6.2831853f * i / 48.0f, a1 = 6.2831853f * (i + 1) / 48.0f;
                line3(dl, v, at(f, (s * std::cos(a0) + t * std::sin(a0)) * r), at(f, (s * std::cos(a1) + t * std::sin(a1)) * r),
                      rgba(axisColor[ax], 0.2f), 2.0f);
            }
        }
        for (const Knob& k : knobs) {
            ImVec2 p;
            if (!proj(v, k.pos, p)) continue;
            dl->AddCircleFilled(p, std::max(6.0f, k.radiusStuds * pixelsPerStud(v, k.pos)), rgba(axisColor[k.which], 0.0f));
        }
        return;
    }
    const bool movement = SE::str(h, "Style", "Resize") == "Movement";
    for (const Knob& k : knobs) {
        ImVec2 p;
        if (!proj(v, k.pos, p)) continue;
        const float r = std::max(6.0f, k.radiusStuds * pixelsPerStud(v, k.pos));
        if (!movement) { dl->AddCircleFilled(p, r, rgba(color, 0.0f)); dl->AddCircle(p, r, IM_COL32(0, 0, 0, 120), 0, 1.0f); continue; }
        ImVec2 tip;   // an arrow pointing out of the face
        if (!proj(v, k.pos + k.axis * 0.8f, tip)) continue;
        ImVec2 d(tip.x - p.x, tip.y - p.y);
        const float len = std::max(1.0f, std::hypot(d.x, d.y));
        d = ImVec2(d.x / len, d.y / len);
        const ImVec2 side(-d.y * r, d.x * r);
        dl->AddTriangleFilled(ImVec2(p.x + side.x, p.y + side.y), ImVec2(p.x - side.x, p.y - side.y),
                              ImVec2(p.x + d.x * r * 2.2f, p.y + d.y * r * 2.2f), rgba(color, 0.0f));
    }
}

void drawOne(ImDrawList* dl, const View& v, Scene& scene, const SceneNode* a) {
    if (!SE::flag(a, "Visible", true)) return;
    const char* cls = SE::classOf(a);
    if (std::strcmp(cls, "Handles") == 0 || std::strcmp(cls, "ArcHandles") == 0) { drawHandles(dl, v, scene, a); return; }
    const glm::vec3 color = SE::vec(a, "Color3", glm::vec3(13, 105, 172) / 255.0f);
    const float transparency = std::clamp(SE::num(a, "Transparency", 0.0f), 0.0f, 1.0f);
    const SceneNode* adornee = scene.findById(SE::ref(a, "Adornee"));
    if (std::strcmp(cls, "SelectionBox") == 0 || std::strcmp(cls, "SelectionSphere") == 0 ||
        std::strcmp(cls, "SurfaceSelection") == 0) {
        glm::mat4 f;
        glm::vec3 size;
        if (!boxOf(adornee, f, size)) return;
        const float surfaceT = SE::num(a, "SurfaceTransparency", 1.0f);
        const glm::vec3 surface = SE::vec(a, "SurfaceColor3", color);
        if (std::strcmp(cls, "SurfaceSelection") == 0) {
            const std::string side = SE::str(a, "TargetSurface", "Right");
            for (int i = 0; i < 6; ++i)
                if (side == kFaceNames[i]) {
                    std::vector<Face> faces = boxFaces(f, size * 1.002f);
                    poly3(dl, v, faces[i].pts, rgba(color, std::max(transparency, 0.25f)));
                }
            return;
        }
        if (std::strcmp(cls, "SelectionSphere") == 0) {
            ImVec2 c;
            const glm::vec3 centre = at(f, glm::vec3(0.0f));
            if (!proj(v, centre, c)) return;
            const float r = glm::length(size) * 0.5f * pixelsPerStud(v, centre);
            if (surfaceT < 1.0f) dl->AddCircleFilled(c, r, rgba(surface, surfaceT), 48);
            if (transparency < 1.0f) dl->AddCircle(c, r, rgba(color, transparency), 48, 2.0f);
            return;
        }
        const glm::vec3 big = size + glm::vec3(0.02f);
        if (surfaceT < 1.0f)
            for (const Face& face : boxFaces(f, big)) poly3(dl, v, face.pts, rgba(surface, surfaceT));
        if (transparency >= 1.0f) return;
        const glm::vec3 centre = at(f, glm::vec3(0.0f));
        const float thick = std::max(1.0f, SE::num(a, "LineThickness", 0.15f) * pixelsPerStud(v, centre));
        const glm::vec3 h = big * 0.5f;
        for (int i = 0; i < 12; ++i) {   // the 12 edges
            const int ax = i / 4, s1 = (i & 1) ? 1 : -1, s2 = (i & 2) ? 1 : -1;
            glm::vec3 p0(0.0f), p1(0.0f);
            p0[ax] = -h[ax]; p1[ax] = h[ax];
            p0[(ax + 1) % 3] = p1[(ax + 1) % 3] = s1 * h[(ax + 1) % 3];
            p0[(ax + 2) % 3] = p1[(ax + 2) % 3] = s2 * h[(ax + 2) % 3];
            line3(dl, v, at(f, p0), at(f, p1), rgba(color, transparency), thick);
        }
        return;
    }
    // --- HandleAdornments ---
    glm::mat4 f;
    if (!handleFrame(scene, a, f)) return;
    const glm::vec3 origin = at(f, glm::vec3(0.0f));
    if (!SE::flag(a, "AlwaysOnTop", false)) {   // hidden behind walls unless AlwaysOnTop
        const glm::vec3 d = origin - v.cam;
        const float len = glm::length(d);
        float hit = 0.0f;
        if (len > 0.05f && Physics::raycastIf(scene, v.cam, d / len, &hit, [&](const SceneNode* n) {
                return n->id != SE::ref(a, "Adornee") && !scene.isCharacterPart(n); }) && hit < len - 0.5f)
            return;
    }
    const float ring = 6.2831853f;
    if (std::strcmp(cls, "BoxHandleAdornment") == 0) {
        solid(dl, v, boxFaces(f, SE::vec(a, "Size", glm::vec3(1.0f))), color, transparency);
    } else if (std::strcmp(cls, "SphereHandleAdornment") == 0) {
        ImVec2 c;
        if (!proj(v, origin, c)) return;
        const float r = SE::num(a, "Radius", 1.0f) * pixelsPerStud(v, origin);
        dl->AddCircleFilled(c, r, rgba(color, transparency), 48);
        dl->AddCircleFilled(ImVec2(c.x - r * 0.3f, c.y - r * 0.3f), r * 0.35f, rgba(glm::min(color * 1.35f, glm::vec3(1.0f)), std::max(transparency, 0.55f)), 24);
    } else if (std::strcmp(cls, "CylinderHandleAdornment") == 0 || std::strcmp(cls, "ConeHandleAdornment") == 0 ||
               std::strcmp(cls, "PyramidHandleAdornment") == 0) {
        const bool cylinder = cls[1] == 'y';
        const bool pyramid = cls[0] == 'P';
        const float height = SE::num(a, "Height", cylinder ? 1.0f : 2.0f);
        const float radius = pyramid ? SE::num(a, "Size", 1.0f) * 0.5f : SE::num(a, "Radius", cylinder ? 1.0f : 0.5f);
        const int sides = pyramid ? std::clamp((int)SE::num(a, "Sides", 4.0f), 3, 32) : 24;
        const float angle = cylinder ? std::clamp(SE::num(a, "Angle", 360.0f), 1.0f, 360.0f) / 360.0f * ring : ring;
        // Cylinders stand along Z around their middle; cones and pyramids point along LookVector (-Z).
        const float z0 = cylinder ? height * 0.5f : 0.0f, z1 = cylinder ? -height * 0.5f : -height;
        std::vector<Face> faces;
        Face capA, capB;
        for (int i = 0; i < sides; ++i) {
            const float t0 = angle * i / sides, t1 = angle * (i + 1) / sides;
            const glm::vec3 r0(std::cos(t0) * radius, std::sin(t0) * radius, 0.0f), r1(std::cos(t1) * radius, std::sin(t1) * radius, 0.0f);
            Face side;
            if (cylinder) side.pts = {at(f, r0 + glm::vec3(0, 0, z0)), at(f, r1 + glm::vec3(0, 0, z0)), at(f, r1 + glm::vec3(0, 0, z1)), at(f, r0 + glm::vec3(0, 0, z1))};
            else side.pts = {at(f, r0 + glm::vec3(0, 0, z0)), at(f, r1 + glm::vec3(0, 0, z0)), at(f, glm::vec3(0, 0, z1))};
            const glm::vec3 mid = glm::normalize(r0 + r1 + glm::vec3(1e-6f));
            side.normal = dir(f, cylinder ? mid : glm::normalize(mid * height + glm::vec3(0, 0, -radius)));
            faces.push_back(side);
            capA.pts.push_back(at(f, r0 + glm::vec3(0, 0, z0)));
            if (cylinder) capB.pts.insert(capB.pts.begin(), at(f, r0 + glm::vec3(0, 0, z1)));
        }
        if (angle >= ring - 1e-3f) {
            capA.normal = dir(f, glm::vec3(0, 0, 1));
            faces.push_back(capA);
            if (cylinder) { capB.normal = dir(f, glm::vec3(0, 0, -1)); faces.push_back(capB); }
        }
        solid(dl, v, faces, color, transparency);
    } else if (std::strcmp(cls, "LineHandleAdornment") == 0) {
        line3(dl, v, origin, at(f, glm::vec3(0, 0, -SE::num(a, "Length", 5.0f))), rgba(color, transparency),
              std::max(1.0f, SE::num(a, "Thickness", 1.0f)));
    } else if (std::strcmp(cls, "WireframeHandleAdornment") == 0) {
        const std::string text = SE::str(a, "__gbLines");
        const float thick = std::max(1.0f, SE::num(a, "Thickness", 1.0f));
        const char* c = text.c_str();
        while (*c) {
            float p[6];
            int got = 0;
            for (; got < 6; ++got) {
                char* end = nullptr;
                p[got] = std::strtof(c, &end);
                if (end == c) break;
                c = end;
            }
            if (got < 6) break;
            line3(dl, v, at(f, glm::vec3(p[0], p[1], p[2])), at(f, glm::vec3(p[3], p[4], p[5])), rgba(color, transparency), thick);
            while (*c == ' ' || *c == ';') ++c;
        }
    } else if (std::strcmp(cls, "ImageHandleAdornment") == 0) {
        const glm::vec3 s = SE::vec(a, "Size", glm::vec3(1.0f, 1.0f, 0.0f)) * 0.5f;
        ImVec2 q[4];
        const glm::vec3 corners[4] = {{-s.x, s.y, 0}, {s.x, s.y, 0}, {s.x, -s.y, 0}, {-s.x, -s.y, 0}};
        for (int i = 0; i < 4; ++i) if (!proj(v, at(f, corners[i]), q[i])) return;
        const std::string image = SE::str(a, "Image");
        unsigned tex = image.empty() || Mesh::headless ? 0u : Textures::get(image);
        if (tex) dl->AddImageQuad((ImTextureID)(intptr_t)tex, q[0], q[1], q[2], q[3], ImVec2(0, 1), ImVec2(1, 1), ImVec2(1, 0), ImVec2(0, 0), rgba(glm::vec3(1.0f), transparency));
        else dl->AddQuadFilled(q[0], q[1], q[2], q[3], rgba(color, transparency));
    }
}

// --- the mouse ---
struct Grab {
    uint64_t id = 0;
    int which = -1;
    bool arc = false;
    ImVec2 from;
    ImVec2 axisPx;        // one stud along the knob's axis, in pixels
    glm::vec3 pos{0.0f}, centre{0.0f};
    double last = 0.0;
};
Grab g_grab;
uint64_t g_hoverId = 0;
int g_hoverWhich = -1;
uint64_t g_pressedAdornment = 0;

std::string whichName(const Knob& k) { return k.arc ? kAxisNames[k.which] : kFaceNames[k.which]; }

} // namespace

void draw(ImDrawList* dl, ImVec2 min, ImVec2 max, Scene& scene, SceneNode* privateRoot,
          const glm::mat4& viewProj, const glm::vec3& camPos) {
    std::vector<SceneNode*> list;
    collect(scene, privateRoot, list);
    if (list.empty()) return;
    const View v{min, max, viewProj, camPos};
    dl->PushClipRect(min, max, true);
    std::stable_sort(list.begin(), list.end(), [](const SceneNode* a, const SceneNode* b) {
        return SE::num(a, "ZIndex", 0.0f) < SE::num(b, "ZIndex", 0.0f);
    });
    for (SceneNode* a : list) drawOne(dl, v, scene, a);
    dl->PopClipRect();
}

bool handle(Scene& scene, ImVec2 min, ImVec2 max, SceneNode* privateRoot, const glm::mat4& viewProj,
            const glm::vec3& camPos, ImVec2 pointer, bool inside, bool down, bool up) {
    const View v{min, max, viewProj, camPos};
    std::vector<SceneNode*> list;
    collect(scene, privateRoot, list);
    if (list.empty() && !g_grab.id) return false;
    // Pulling a knob: how far along its axis (Handles) or round its ring (ArcHandles).
    if (g_grab.id) {
        if (!ImGui::IsMouseDown(ImGuiMouseButton_Left) || up) {
            StandInEvents::push(g_grab.id, "MouseButton1Up", g_grab.arc ? kAxisNames[g_grab.which] : kFaceNames[g_grab.which]);
            g_grab = Grab{};
            return true;
        }
        const ImVec2 d(pointer.x - g_grab.from.x, pointer.y - g_grab.from.y);
        const float len2 = g_grab.axisPx.x * g_grab.axisPx.x + g_grab.axisPx.y * g_grab.axisPx.y;
        double value = 0.0;
        if (g_grab.arc) {   // the angle the pointer went round the middle
            ImVec2 c, p0;
            if (proj(v, g_grab.centre, c) && proj(v, g_grab.pos, p0)) {
                const float a0 = std::atan2(g_grab.from.y - c.y, g_grab.from.x - c.x);
                const float a1 = std::atan2(pointer.y - c.y, pointer.x - c.x);
                float da = a1 - a0;
                while (da > 3.14159265f) da -= 6.2831853f;
                while (da < -3.14159265f) da += 6.2831853f;
                value = -da;
            }
        } else if (len2 > 1e-6f) {
            value = (d.x * g_grab.axisPx.x + d.y * g_grab.axisPx.y) / len2;   // studs along the axis
        }
        if (std::abs(value - g_grab.last) > 1e-4) {
            const char* which = g_grab.arc ? kAxisNames[g_grab.which] : kFaceNames[g_grab.which];
            StandInEvents::push(g_grab.id, "MouseDrag", which, value, 0.0);
            g_grab.last = value;
        }
        return true;
    }
    // Which knob (or adornment) is under the pointer?
    std::vector<Knob> knobs;
    for (SceneNode* a : list)
        if (SE::isClass(a, "Handles") || SE::isClass(a, "ArcHandles")) knobsOf(scene, a, knobs);
    const Knob* over = nullptr;
    float best = 1e30f;
    for (const Knob& k : knobs) {
        ImVec2 p;
        if (!inside || !proj(v, k.pos, p)) continue;
        const float r = std::max(8.0f, k.radiusStuds * pixelsPerStud(v, k.pos) + 3.0f);
        const float dd = std::hypot(pointer.x - p.x, pointer.y - p.y);
        if (dd <= r && dd < best) { best = dd; over = &k; }
    }
    const uint64_t hoverId = over ? over->id : 0;
    const int hoverWhich = over ? over->which : -1;
    if (hoverId != g_hoverId || hoverWhich != g_hoverWhich) {
        if (g_hoverId) {
            SceneNode* old = scene.findById(g_hoverId);
            const bool arc = old && SE::isClass(old, "ArcHandles");
            StandInEvents::push(g_hoverId, "MouseLeave", g_hoverWhich < 0 ? std::string() : (arc ? kAxisNames[g_hoverWhich % 3] : kFaceNames[g_hoverWhich % 6]));
        }
        if (over) StandInEvents::push(over->id, "MouseEnter", whichName(*over));
        g_hoverId = hoverId;
        g_hoverWhich = hoverWhich;
    }
    if (over && down) {
        g_grab.id = over->id;
        g_grab.which = over->which;
        g_grab.arc = over->arc;
        g_grab.from = pointer;
        g_grab.pos = over->pos;
        g_grab.last = 0.0;
        ImVec2 p0, p1;
        g_grab.axisPx = proj(v, over->pos, p0) && proj(v, over->pos + over->axis, p1) ? ImVec2(p1.x - p0.x, p1.y - p0.y) : ImVec2(0, 0);
        glm::mat4 f;
        glm::vec3 size;
        if (boxOf(scene.findById(SE::ref(scene.findById(over->id), "Adornee")), f, size)) g_grab.centre = at(f, glm::vec3(0.0f));
        StandInEvents::push(over->id, "MouseButton1Down", whichName(*over));
        return true;
    }
    if (over) return true;
    // HandleAdornments: pressed when the pointer is on them (roughly: a circle round them).
    uint64_t on = 0;
    for (SceneNode* a : list) {
        const char* c = SE::classOf(a);
        if (!std::strstr(c, "HandleAdornment") || !SE::flag(a, "Visible", true) || !inside) continue;
        glm::mat4 f;
        if (!handleFrame(scene, a, f)) continue;
        const glm::vec3 o = at(f, glm::vec3(0.0f));
        ImVec2 p;
        if (!proj(v, o, p)) continue;
        float r = SE::num(a, "Radius", 0.0f);
        r = std::max(r, glm::length(SE::vec(a, "Size", glm::vec3(0.0f))) * 0.5f);
        r = std::max(r, SE::num(a, "Height", 0.0f) * 0.5f);
        if (r <= 0.0f) r = 0.5f;
        if (std::hypot(pointer.x - p.x, pointer.y - p.y) <= std::max(6.0f, r * pixelsPerStud(v, o))) on = a->id;
    }
    static uint64_t s_hoverAdornment = 0;
    if (on != s_hoverAdornment) {
        if (s_hoverAdornment) StandInEvents::push(s_hoverAdornment, "MouseLeave");
        if (on) StandInEvents::push(on, "MouseEnter");
        s_hoverAdornment = on;
    }
    if (on && down) { g_pressedAdornment = on; StandInEvents::push(on, "MouseButton1Down"); }
    if (up && g_pressedAdornment) { StandInEvents::push(g_pressedAdornment, "MouseButton1Up"); g_pressedAdornment = 0; }
    return false;
}

} // namespace Adornments
