#pragma once
// Modifiers, like Blender's: a stack of steps on a mesh part (Mirror, Array, Subdivision
// Surface, Solidify, Weld) that change the shape it shows without changing the mesh you
// built. Turn each on or off, change its numbers, reorder them, or Apply them to make the
// result the real mesh.
//
// The part keeps two meshes (SceneNode::modBase and editMesh): modBase is what you built,
// in studs, and editMesh is the stack's result, fitted into the part's box like every mesh
// (so drawing, physics, picking and exports use the result with no special cases). The stack
// is JSON text in SceneNode::modifiers, so saving, undo, copies and Team Create carry it.
//
// Modeling mode edits modBase (showBase), then shows the result again when you leave
// (showResult). Everything runs on the part's own computer; nothing here is sent anywhere.
#include <string>
#include <vector>
#include <glm/glm.hpp>

struct EditMesh;
class SceneNode;

namespace MeshModifiers {

enum class Type { Mirror, Array, Subdivision, Solidify, Weld };
inline constexpr int kTypeCount = 5;
inline const char* const kTypeNames[kTypeCount] = {"Mirror", "Array", "Subdivision Surface", "Solidify", "Weld"};
inline const char* const kTypeIds[kTypeCount]   = {"mirror", "array", "subdivision", "solidify", "weld"};

struct Modifier {
    Type      type = Type::Mirror;
    bool      enabled = true;
    // Mirror: which axes (across the middle of the mesh as built); merge = join the corners on the seam.
    bool      axis[3] = {true, false, false};
    bool      merge = true;
    // Array: how many copies in all, and how far apart: `relative` sizes of the mesh plus `gap` studs.
    int       count = 3;
    glm::vec3 relative{1.0f, 0.0f, 0.0f};
    glm::vec3 gap{0.0f};
    // Subdivision Surface: how many times (1 to 3), rounder each time.
    int       levels = 1;
    // Solidify: wall thickness in studs (walls on every open edge).
    float     thickness = 0.2f;
    // Weld: corners closer than this many studs become one.
    float     distance = 0.01f;
};

std::vector<Modifier> parse(const std::string& json);
std::string           dump(const std::vector<Modifier>& stack);
Modifier              make(Type type);   // a new one with sensible numbers

// The stack's result for `base` (both in studs). Steps that are off are skipped. Big
// results are capped (about 2 million corners) so a typo can't freeze Studio.
EditMesh evaluate(const EditMesh& base, const std::vector<Modifier>& stack);

// ---- On a part -----------------------------------------------------------------------------

bool has(const SceneNode& n);   // a mesh part with a stack
// Give a mesh part a stack (or change it): its current mesh becomes modBase if it had no stack
// yet, then the result is shown. An empty stack takes the stack off (keeping the mesh as built).
void setStack(SceneNode& n, const std::vector<Modifier>& stack);
// Show the result again (after a change to modBase or the stack, or a resize).
void showResult(SceneNode& n);
// Modeling mode: show (and edit) the mesh as built.
void showBase(SceneNode& n);
// modBase from the mesh Modeling mode is editing (so saving mid-edit keeps the edits).
void syncBase(SceneNode& n);
// Apply: the result becomes the real mesh and the stack goes away.
void applyAll(SceneNode& n);

} // namespace MeshModifiers
