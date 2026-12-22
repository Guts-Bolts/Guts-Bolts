#pragma once
// Exact mesh collision: a mesh part bumps into things with its real (convex) shape
// instead of the box round it, like Roblox's CollisionFidelity "Hull" / "Default".
//
//  * Hull: the mesh's outline, worked out once per mesh. Its corner points (the
//    furthest point of the mesh in 48 directions) and the 48 flat sides those make
//    (a "k-DOP"), all in the part's own -0.5..0.5 box, so it stretches with the part.
//  * Convex: any shape the physics knows (a box, a ball, a cylinder or a hull) placed
//    in the world, with a "support" function: its furthest point in a direction.
//  * gap(): how far apart two shapes are (GJK), and penetrate(): how deep they overlap
//    and which way to push them apart (EPA). Everything else (loose parts, characters,
//    raycasts, shapecasts) is built on those.
//
// Cheap on purpose (phones): a mesh that fills its box anyway keeps using the box, and
// a hull never has more than 48 corners however detailed the mesh is.
// CollisionFidelity "Box" (an attribute, kept on MeshParts from Roblox) turns it off.
#include <glm/glm.hpp>
#include <memory>
#include <vector>

class SceneNode;

struct Hull {
    std::vector<glm::vec3> pts;     // corner points, in the part's -0.5..0.5 box
    std::vector<glm::vec3> dirs;    // the flat sides' outward directions...
    std::vector<float>     reach;   // ...and how far out each one is (dot(p, dir) <= reach)
    float fill = 1.0f;              // how much of the box it fills (0..1): its weight
    // Is this point (in the -0.5..0.5 box) inside (`tol` = this much bigger all round)?
    bool contains(const glm::vec3& p, float tol = 0.0f) const;
    // The furthest corner along `d` (in the box's space).
    const glm::vec3& furthest(const glm::vec3& d) const;
    // Where a ray (in the box's space) first enters it (starting inside: where it comes
    // out, like a box). False: it misses.
    bool ray(const glm::vec3& from, const glm::vec3& dir, float& t, glm::vec3* normal = nullptr) const;
};

namespace Hulls {
// The outline of these points (any number). `boxy` is set when it fills its box (so
// the box is just as good and cheaper).
Hull build(const std::vector<glm::vec3>& points, bool* boxy = nullptr);
// The hull a part collides with, or null for "use the box" (not a mesh, CollisionFidelity
// Box, or a mesh that fills its box). Worked out once per mesh and remembered.
std::shared_ptr<const Hull> of(const SceneNode* n);
// Does this part ask for its box (CollisionFidelity = Box)?
bool wantsBox(const SceneNode* n);
}

// A solid convex shape in the world.
struct Convex {
    enum Kind { Box, Ball, Cylinder, HullShape } kind = Box;
    glm::vec3 center{0.0f};
    glm::mat3 axes{1.0f};       // its own X, Y, Z directions (unit, in columns)
    glm::vec3 half{0.5f};       // box: half its size; hull: half the part's size
    float     radius = 0.0f;    // ball / cylinder (a cylinder is round about its Y axis, half.y tall each way)
    const Hull* hull = nullptr;

    glm::vec3 support(const glm::vec3& d) const;          // the furthest point along d
    bool      contains(const glm::vec3& p, float tol) const;
    // Its corners (box, hull), rim points (cylinder) or middle (ball), in the world.
    void      points(std::vector<glm::vec3>& out) const;
    glm::vec3 toLocal(const glm::vec3& p) const { return glm::transpose(axes) * (p - center); }
};

namespace ConvexMath {
// The gap between two shapes (GJK) and the nearest point on each. 0 = touching or
// overlapping (then use penetrate()).
float gap(const Convex& a, const Convex& b, glm::vec3& pa, glm::vec3& pb);
// Do they overlap? If so, `n` is the way to push `a` out of `b` and `depth` how far (EPA).
bool  penetrate(const Convex& a, const Convex& b, glm::vec3& n, float& depth);
// Where `a` and `b` touch, pushing `a` along `n` by up to `depth`: the touching patch's
// corners (at most 8), each with how deep it is.
struct Point { glm::vec3 p; float depth; };
void  contactPoints(const Convex& a, const Convex& b, const glm::vec3& n, float depth, std::vector<Point>& out);
}
