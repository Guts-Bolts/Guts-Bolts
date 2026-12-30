// Sculpting mesh parts (scene/MeshSculpt.h): the brush's soft edge, finding where the mouse
// touches the mesh, and what each brush does to a flat sheet and a ball.
#include "scene/MeshSculpt.h"

#include <glm/gtc/matrix_transform.hpp>

#include <cmath>
#include <iostream>
#include <string>

namespace {
int failures = 0;
void check(bool ok, const std::string& what) {
    std::cout << (ok ? "ok    " : "FAIL  ") << what << "\n";
    if (!ok) ++failures;
}
bool near(float a, float b, float e = 1e-3f) { return std::fabs(a - b) < e; }

// A flat sheet, 1 by 1 in its own space, cut up so there's something to sculpt.
EditMesh sheet(int cuts) {
    EditMesh m = *MeshEdit::fromPrimitive(PrimitiveType::Plane);
    MeshEdit::Selection sel(m.verts.size(), 0);
    for (int i = 0; i < cuts; ++i) { sel.assign(m.verts.size(), 0); MeshEdit::subdivide(m, sel); }
    return m;
}
float topY(const EditMesh& m, const glm::mat4& M) {
    float y = -1e9f;
    for (auto& v : m.verts) y = std::max(y, (M * glm::vec4(v, 1.0f)).y);
    return y;
}
float bumpiness(const EditMesh& m) {   // how far the corners are from flat
    float mean = 0.0f;
    for (auto& v : m.verts) mean += v.y;
    mean /= (float)m.verts.size();
    float s = 0.0f;
    for (auto& v : m.verts) s += (v.y - mean) * (v.y - mean);
    return std::sqrt(s / (float)m.verts.size());
}
} // namespace

int main() {
    check(near(Sculpt::falloff(0.0f), 1.0f) && near(Sculpt::falloff(1.0f), 0.0f) && Sculpt::falloff(0.5f) > Sculpt::falloff(0.8f),
          "the brush is strongest in the middle and fades to nothing at its edge");

    EditMesh m = sheet(3);
    check(m.verts.size() > 50, "Add Detail cuts a sheet into plenty of corners (" + std::to_string(m.verts.size()) + ")");
    const glm::mat4 M = glm::scale(glm::translate(glm::mat4(1.0f), {0, 2, 0}), {10, 1, 10});   // a 10x10 sheet, 2 up
    auto vn = Sculpt::vertexNormals(m);
    bool up = true;
    for (auto& n : vn) up = up && n.y > 0.99f;
    check(up, "every corner of a flat sheet faces up");
    auto nb = Sculpt::neighbours(m);
    check(!nb.empty() && nb[0].size() >= 2, "corners know their neighbours");

    glm::vec3 p, n;
    float d = 0.0f;
    check(Sculpt::rayHit(m, M, {1, 10, 1}, {0, -1, 0}, p, n, &d) && near(p.y, 2.0f) && n.y > 0.99f && near(d, 8.0f),
          "the mouse's ray finds the sheet's top");
    check(!Sculpt::rayHit(m, M, {20, 10, 1}, {0, -1, 0}, p, n), "and misses past its edge");

    Sculpt::Dab dab;
    dab.center = {0, 2, 0};
    dab.normal = {0, 1, 0};
    dab.radius = 3.0f;
    dab.amount = 0.5f;
    EditMesh drawn = m;
    int moved = Sculpt::apply(drawn, M, dab);
    check(moved > 0 && near(topY(drawn, M), 2.5f, 0.02f), "Draw pushes the middle out by the amount");
    bool edgeStill = true;
    for (size_t i = 0; i < m.verts.size(); ++i) {
        glm::vec3 w(M * glm::vec4(m.verts[i], 1.0f));
        if (glm::length(w - dab.center) > 3.0f) edgeStill = edgeStill && near(drawn.verts[i].y, m.verts[i].y);
    }
    check(edgeStill, "...and leaves everything outside the brush alone");
    dab.invert = true;
    EditMesh dented = m;
    Sculpt::apply(dented, M, dab);
    float low = 1e9f;
    for (auto& v : dented.verts) low = std::min(low, (M * glm::vec4(v, 1.0f)).y);
    check(near(low, 1.5f, 0.02f), "with Ctrl it pushes in instead");
    dab.invert = false;

    std::vector<char> hidden(m.verts.size(), 1);
    EditMesh kept = m;
    check(Sculpt::apply(kept, M, dab, &hidden) == 0, "hidden corners (H) aren't sculpted");

    dab.brush = Sculpt::Brush::Smooth;
    dab.amount = 1.0f;
    dab.radius = 6.0f;
    EditMesh smoothed = drawn;
    const float before = bumpiness(smoothed);
    for (int i = 0; i < 6; ++i) Sculpt::apply(smoothed, M, dab);
    check(bumpiness(smoothed) < before * 0.8f, "Smooth evens out the bump");

    dab.brush = Sculpt::Brush::Flatten;
    dab.center = {0, 2, 0};
    EditMesh flat = drawn;
    for (int i = 0; i < 4; ++i) Sculpt::apply(flat, M, dab);
    check(topY(flat, M) < topY(drawn, M) - 0.2f, "Flatten presses the bump back toward flat");

    dab.brush = Sculpt::Brush::Pinch;
    dab.amount = 0.5f;
    dab.radius = 3.0f;
    EditMesh pinched = m;
    Sculpt::apply(pinched, M, dab);
    bool inward = true, flatStill = true;
    for (size_t i = 0; i < m.verts.size(); ++i) {
        glm::vec3 a(M * glm::vec4(m.verts[i], 1.0f)), b(M * glm::vec4(pinched.verts[i], 1.0f));
        inward = inward && glm::length(glm::vec2(b.x, b.z)) <= glm::length(glm::vec2(a.x, a.z)) + 1e-4f;
        flatStill = flatStill && near(a.y, b.y);
    }
    check(inward && flatStill, "Pinch pulls corners toward the middle along the surface");

    dab.brush = Sculpt::Brush::Grab;
    dab.grab = {0, 1, 0};
    auto fixed = Sculpt::weights(m, M, dab.center, dab.radius);
    EditMesh grabbed = m;
    Sculpt::apply(grabbed, M, dab, nullptr, &fixed);
    Sculpt::apply(grabbed, M, dab, nullptr, &fixed);
    check(near(topY(grabbed, M), 4.0f, 0.02f), "Grab drags the bit it grabbed along with the mouse");

    EditMesh ball = *MeshEdit::fromPrimitive(PrimitiveType::Sphere);
    const glm::mat4 B = glm::scale(glm::mat4(1.0f), {4, 4, 4});
    float r0 = 0.0f;
    for (auto& v : ball.verts) r0 = std::max(r0, glm::length(glm::vec3(B * glm::vec4(v, 1.0f))));
    Sculpt::Dab puff;
    puff.brush = Sculpt::Brush::Inflate;
    puff.center = {0, 0, 0};
    puff.radius = 10.0f;
    puff.amount = 0.5f;
    Sculpt::apply(ball, B, puff);
    float r1 = 0.0f;
    for (auto& v : ball.verts) r1 = std::max(r1, glm::length(glm::vec3(B * glm::vec4(v, 1.0f))));
    check(r1 > r0 + 0.2f, "Inflate puffs a ball up all round");

    std::cout << (failures ? "FAILED: " + std::to_string(failures) : std::string("all passed")) << "\n";
    return failures ? 1 : 0;
}
