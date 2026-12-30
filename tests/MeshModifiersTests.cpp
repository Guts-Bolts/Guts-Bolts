// Modifiers in Modeling mode (MeshModifiers.h): Mirror, Array, Subdivision Surface, Solidify and
// Weld change the shape a mesh part shows without changing the mesh as built; the part's box
// wraps the result; resizing, saving, copying, Modeling mode and Apply all keep them right.
//
//   MeshModifiersTests
#include "renderer/Mesh.h"
#include "scene/EditMesh.h"
#include "scene/MeshModifiers.h"
#include "scene/Scene.h"
#include "scene/SceneNode.h"
#include "scene/Serializer.h"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <memory>
#include <string>

namespace {
int failures = 0;
void check(bool ok, const std::string& what) {
    std::cout << (ok ? "ok    " : "FAIL  ") << what << "\n";
    if (!ok) ++failures;
}
bool near(float a, float b, float eps = 1e-3f) { return std::abs(a - b) <= eps; }
bool near(glm::vec3 a, glm::vec3 b, float eps = 1e-3f) { return glm::length(a - b) <= eps; }
void bounds(const EditMesh& m, glm::vec3& lo, glm::vec3& hi) {
    lo = glm::vec3(1e30f); hi = glm::vec3(-1e30f);
    for (auto& p : m.verts) { lo = glm::min(lo, p); hi = glm::max(hi, p); }
}
// A box from lo to hi (8 corners, 6 square faces facing out).
EditMesh box(glm::vec3 lo, glm::vec3 hi) {
    EditMesh m = *MeshEdit::fromPrimitive(PrimitiveType::Cube);
    for (auto& p : m.verts) p = lo + (p + glm::vec3(0.5f)) * (hi - lo);
    return m;
}
using namespace MeshModifiers;
} // namespace

int main() {
    Mesh::headless = true;   // (no graphics card needed)
    glm::vec3 lo, hi;

    // ---- The steps on their own ---------------------------------------------------------------
    {   // Mirror: half a box (x from 0 to 1) becomes a whole one, the seam joined.
        EditMesh half = box({0, 0, 0}, {1, 1, 1});
        Modifier m = make(Type::Mirror);
        EditMesh r = evaluate(half, {m});
        bounds(r, lo, hi);
        check(near(lo, {-1, 0, 0}) && near(hi, {1, 1, 1}), "Mirror X makes both halves");
        check(r.verts.size() == 12, "the seam's corners are shared (12, not 16)");
        check(r.faces.size() == 10, "the faces on the seam are gone (10 outside faces, none inside)");
        m.merge = false;
        EditMesh apart = evaluate(half, {m});
        check(apart.verts.size() == 16 && apart.faces.size() == 12, "without joining, two separate halves");
        Modifier xyz = make(Type::Mirror);
        xyz.axis[1] = xyz.axis[2] = true;
        bounds(evaluate(box({0, 0, 0}, {1, 1, 1}), {xyz}), lo, hi);
        check(near(lo, {-1, -1, -1}) && near(hi, {1, 1, 1}), "Mirror on all three axes makes eight");
    }
    {   // Array: copies side by side.
        Modifier m = make(Type::Array);
        m.count = 3;
        EditMesh r = evaluate(box({0, 0, 0}, {2, 1, 1}), {m});
        bounds(r, lo, hi);
        check(near(hi.x - lo.x, 6.0f) && r.verts.size() == 24 && r.faces.size() == 18, "Array x3 puts three in a row");
        m.relative = {0, 0, 0};
        m.gap = {0, 5, 0};
        bounds(evaluate(box({0, 0, 0}, {1, 1, 1}), {m}), lo, hi);
        check(near(hi.y, 11.0f), "a gap in studs works too (two 5-stud steps up)");
        m.count = 1000;
        check(parse(dump({m})).front().count == 64, "at most 64 copies");
    }
    {   // Subdivision Surface: a box gets rounder.
        Modifier m = make(Type::Subdivision);
        EditMesh r = evaluate(box({-1, -1, -1}, {1, 1, 1}), {m});
        check(r.faces.size() == 24 && r.verts.size() == 26, "one level: 24 smaller faces");
        float corner = 0.0f;   // the far corners (1, 1, 1) pull in: rounder
        for (auto& v : r.verts) corner = std::max(corner, std::abs(v.x) + std::abs(v.y) + std::abs(v.z));
        check(corner < 2.0f && corner > 1.0f, "and the corners pull in (rounder)");
        m.levels = 2;
        check(evaluate(box({-1, -1, -1}, {1, 1, 1}), {m}).faces.size() == 96, "two levels: 96 faces");
    }
    {   // Solidify: a flat square gets walls.
        EditMesh sheet;
        sheet.verts = {{0, 0, 0}, {1, 0, 0}, {1, 0, 1}, {0, 0, 1}};
        sheet.faces = {{0, 3, 2, 1}};   // facing up
        Modifier m = make(Type::Solidify);
        m.thickness = 0.5f;
        EditMesh r = evaluate(sheet, {m});
        bounds(r, lo, hi);
        check(r.verts.size() == 8 && r.faces.size() == 6, "a square becomes a closed slab (top, bottom, 4 walls)");
        check(near(lo.y, -0.5f) && near(hi.y, 0.0f), "the wall goes inward by the thickness");
    }
    {   // Weld: corners closer than the distance become one.
        EditMesh m = box({0, 0, 0}, {1, 1, 1});
        EditMesh twice = m;
        for (auto f : m.faces) { for (auto& v : f) v += 8; twice.faces.push_back(f); }
        for (auto p : m.verts) twice.verts.push_back(p + glm::vec3(0.0001f));
        Modifier w = make(Type::Weld);
        EditMesh r = evaluate(twice, {w});
        check(r.verts.size() == 8, "two copies 0.0001 apart weld into one box");
    }
    {   // Off steps, order, and odd input.
        Modifier a = make(Type::Array);
        a.count = 2;
        a.enabled = false;
        check(evaluate(box({0, 0, 0}, {1, 1, 1}), {a}).verts.size() == 8, "a step that's off is skipped");
        check(parse("not json").empty() && parse("[{\"type\":\"nope\"},5]").empty(), "a broken stack reads as none");
        const auto back = parse(dump({make(Type::Mirror), make(Type::Weld)}));
        check(back.size() == 2 && back[0].type == Type::Mirror && back[1].type == Type::Weld, "the stack keeps its order");
    }

    // ---- On a part ----------------------------------------------------------------------------
    Scene scene;
    SceneNode* p = scene.insert(std::make_unique<SceneNode>("Wall", NodeKind::Part), nullptr);
    MeshEdit::attach(*p, MeshEdit::fromPrimitive(PrimitiveType::Cube));
    p->transform.position = {10, 0, 0};
    p->transform.scale = {2, 2, 2};
    Modifier arr = make(Type::Array);
    arr.count = 2;
    setStack(*p, {arr});
    check(has(*p), "the part has a stack");
    check(near(p->transform.scale, {4, 2, 2}), "its box wraps the result (two side by side: 4 wide)");
    check(near(p->transform.position, {11, 0, 0}), "and the first copy stays where the part was");
    bounds(*p->editMesh, lo, hi);
    check(near(lo, glm::vec3(-0.5f)) && near(hi, glm::vec3(0.5f)), "the result fits the part's box like every mesh");
    check(p->modBase && p->modBase->verts.size() == 8, "the mesh as built is kept (8 corners)");

    // Resizing the part stretches the mesh as built, so the result keeps its look.
    p->transform.scale = {8, 2, 2};
    showResult(*p);
    check(near(p->transform.scale, {8, 2, 2}) && near(p->transform.position, {11, 0, 0}), "a resize keeps its new size");
    bounds(*p->modBase, lo, hi);
    check(near(hi.x - lo.x, 4.0f), "and the mesh as built got wider to match");
    p->transform.scale = {4, 2, 2};
    showResult(*p);

    // Saving and loading keeps the stack and the mesh as built.
    {
        const std::string text = Serializer::nodeToString(*p);
        auto copy = Serializer::nodeFromString(text, true);
        check(copy && has(*copy) && copy->modifiers == p->modifiers, "a saved copy keeps the stack");
        check(copy && copy->modBase && copy->modBase->verts.size() == 8 && copy->editMesh->verts.size() == 16,
              "and both meshes (as built, and the result)");
        check(copy && near(copy->transform.scale, p->transform.scale), "and the same size");
    }

    // Modeling mode edits the mesh as built, then shows the result again.
    showBase(*p);
    check(p->modShowingBase && p->editMesh->verts.size() == 8 && near(p->transform.scale, {2, 2, 2}),
          "Modeling shows the mesh as built (one box)");
    {   // Saved mid-edit: loading works the result out again.
        const std::string text = Serializer::nodeToString(*p);
        auto copy = Serializer::nodeFromString(text, true);
        check(copy && !copy->modShowingBase && copy->editMesh->verts.size() == 16 && near(copy->transform.scale, {4, 2, 2}),
              "a copy saved mid-edit loads showing the result");
    }
    // An edit: make the box taller (as Modeling's tools would), then leave.
    for (auto& v : MeshEdit::own(*p).verts) if (v.y > 0.0f) v.y += 1.0f;   // the top goes up one box
    MeshEdit::fit(*p);
    showResult(*p);
    check(!p->modShowingBase && near(p->transform.scale, {4, 4, 2}), "leaving Modeling shows the edit, still in a row of two");

    // Apply makes the result real; taking the stack off goes back to the mesh as built.
    {
        auto copy = Serializer::nodeFromString(Serializer::nodeToString(*p), true);
        applyAll(*copy);
        check(!has(*copy) && copy->editMesh->verts.size() == 16, "Apply keeps the result as the real mesh");
    }
    setStack(*p, {});
    check(!has(*p) && p->editMesh->verts.size() == 8 && near(p->transform.scale, {2, 4, 2}),
          "an empty stack goes back to the mesh as built");

    // Mirror's middle line stays put while you model one half (like Blender: add Mirror to a box,
    // then cut the box in half in Modeling mode).
    {
        SceneNode* q = scene.insert(std::make_unique<SceneNode>("Car", NodeKind::Part), nullptr);
        MeshEdit::attach(*q, MeshEdit::fromPrimitive(PrimitiveType::Cube));
        q->transform.position = {0, 5, 0};
        q->transform.scale = {4, 2, 2};
        setStack(*q, {make(Type::Mirror)});
        showBase(*q);
        for (auto& v : MeshEdit::own(*q).verts) if (v.x < 0.0f) v.x = 0.0f;   // keep only the right half
        MeshEdit::fit(*q);
        check(near(q->transform.scale, {2, 2, 2}) && near(q->transform.position, {1, 5, 0}), "Modeling shows the right half only");
        showResult(*q);
        check(near(q->transform.scale, {4, 2, 2}) && near(q->transform.position, {0, 5, 0}),
              "the mirror puts the left half back across the same middle line");
        check(q->editMesh->verts.size() == 12 && q->editMesh->faces.size() == 10, "joined on the seam: one closed piece (12 corners, no face inside)");
    }

    std::cout << (failures ? "FAILED: " + std::to_string(failures) : std::string("all passed")) << "\n";
    return failures ? 1 : 0;
}
