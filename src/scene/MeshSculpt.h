#pragma once
// Sculpting a mesh part (Modeling mode's SCULPT brushes, like Blender's Sculpt Mode):
// drag over the surface to push it out, smooth it, puff it up, pinch it, flatten it or
// pull it along. Works on the corners of an EditMesh; more corners = finer detail
// (the "Add Detail" button cuts every face into four).
#include "EditMesh.h"

#include <glm/glm.hpp>

#include <cstdint>
#include <vector>

namespace Sculpt {

enum class Brush { Draw, Smooth, Inflate, Pinch, Flatten, Grab };
constexpr int kBrushCount = 6;
inline const char* const kBrushNames[kBrushCount] = {"Draw", "Smooth", "Inflate", "Pinch", "Flatten", "Grab"};
inline const char* const kBrushTips[kBrushCount] = {
    "Push the surface out (Ctrl: in)",
    "Even out bumps and dents",
    "Puff the surface up, each spot along its own way out (Ctrl: shrink)",
    "Pull the surface in toward the middle of the brush (Ctrl: push apart)",
    "Press the surface flat (Ctrl: push it away from flat)",
    "Grab the surface and drag it along with the mouse",
};

// How much the brush moves a spot `d` of the way from its middle to its edge (0..1):
// all of it in the middle, fading smoothly to nothing at the edge.
float falloff(float d);

// Each corner's way out: the faces round it, added up (unit length; up if it has none).
std::vector<glm::vec3> vertexNormals(const EditMesh& m);
// Each corner's neighbours: the corners it shares an edge with.
std::vector<std::vector<uint32_t>> neighbours(const EditMesh& m);

// Where a ray (world space) first hits the mesh, and the face's way out there (world).
// `M` is the part's world matrix.
bool rayHit(const EditMesh& m, const glm::mat4& M, const glm::vec3& ro, const glm::vec3& rd,
            glm::vec3& point, glm::vec3& normal, float* dist = nullptr);

// How much each corner is inside a brush of `radius` studs at `center` (world), 0 for
// the ones outside it or `hidden`.
std::vector<float> weights(const EditMesh& m, const glm::mat4& M, const glm::vec3& center, float radius,
                           const std::vector<char>* hidden = nullptr);

struct Dab {
    Brush     brush = Brush::Draw;
    glm::vec3 center{0.0f};   // world: where the brush touches the surface
    glm::vec3 normal{0, 1, 0};  // world: the surface's way out there
    float     radius = 1.0f;    // studs
    float     amount = 0.1f;    // how far this dab moves things (studs for Draw/Inflate; 0..1 for the others)
    bool      invert = false;   // Ctrl held
    glm::vec3 grab{0.0f};       // Grab: how far the mouse moved since the last dab (world)
};

// One dab of the brush (a few each second while the mouse is held). `fixed` (Grab only):
// the weights from when the stroke started, so the grabbed bit stays grabbed. Changes
// `m.verts` (in the part's own space) and returns how many corners moved.
int apply(EditMesh& m, const glm::mat4& M, const Dab& dab, const std::vector<char>* hidden = nullptr,
          const std::vector<float>* fixed = nullptr);

} // namespace Sculpt
