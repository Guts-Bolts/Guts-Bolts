#pragma once
// Body bundles on B15 characters. Bundles are made for the six-part B6 body (Torso, two
// arms, two legs, Head). A B15 character has fifteen parts instead, so each B6 part of a
// bundle is cut across at the B15 joints (the waist, elbows, wrists, knees and ankles) and
// each slice goes on its B15 part: the bundle's arm becomes an upper arm, a lower arm and a
// hand that bend where the character's joints are. The slices keep the bundle's clothing
// UV map, so shirts and pants fit them like they fit the B6 body.
#include <memory>
#include <string>
#include <unordered_map>
#include <glm/glm.hpp>

struct EditMesh;
class SceneNode;
struct Transform;

namespace BundleB15 {

// A B15 piece and the B6 part it comes from ("LeftLowerArm" -> "Left Arm"); nullptr for
// anything else (the Head and HumanoidRootPart are the same on both bodies).
const char* sourceOf(const std::string& b15Part);
// Is this one of the fourteen B15 body pieces (not the Head or HumanoidRootPart)?
bool isPiece(const std::string& name);
// Does this character have the B15 body (an UpperTorso)?
bool isB15(const SceneNode* rig);

// The slice of `whole` (a B6 bundle part's mesh, laid out in its unit box and placed with
// `wholePos` / `wholeSize` in the character's space) between heights `lo` and `hi` (studs,
// in the character's space), re-measured into a part placed at `piecePos` / `pieceSize`.
// Faces crossing a cut are cut too (their corners and UVs worked out on the cut).
std::shared_ptr<EditMesh> slice(const EditMesh& whole, const glm::vec3& wholePos, const glm::vec3& wholeSize, float lo, float hi,
                                const glm::vec3& piecePos, const glm::vec3& pieceSize);

// Put a B6 bundle part (its mesh in its unit box, at pos / size) on a B15 character:
// cuts it for each of that part's B15 pieces (`b6Part` = "Left Arm" -> LeftUpperArm,
// LeftLowerArm, LeftHand). `rest` = where the pieces stand at rest (in Play, mid-animation).
// Returns how many pieces got a slice.
int wear(SceneNode* rig, const std::string& b6Part, const EditMesh& whole, const glm::vec3& pos, const glm::vec3& size,
         const std::unordered_map<uint64_t, Transform>* rest = nullptr);
// Put the plain block back on the B15 pieces that have a bundle slice on them: only the
// pieces of `b6Part` ("Left Arm"), or all of them for "". Returns how many it changed back.
int takeOff(SceneNode* rig, const std::string& b6Part = "");
// Does this B15 piece have a bundle slice on it (so it has a clothing UV map)?
bool hasSlice(const SceneNode& part);

// Shirts and pants on the plain B15 blocks (no bundle): a plain block becomes the same
// block with the clothing template laid over it, its share of the B6 part's picture (the
// upper arm gets the top of the sleeve, the hand the cuff, the lower torso the belt line),
// so a B15 body wears clothes like a B6 one even where the smooth skin isn't drawn (smooth
// bending off, a cut-off limb, a custom StarterCharacter made of blocks). Only plain cube
// pieces change; false for anything else. The block's shape doesn't change.
bool dressBlock(SceneNode* rig, SceneNode& piece);
// Back to the plain block (no clothing layout). False if it wasn't a dressed block.
bool undressBlock(SceneNode& piece);
// Is this piece a plain block wearing the clothing layout (dressBlock)? It still counts as
// the plain body (the smooth skin stays on over it), not a bundle slice.
bool isDressedBlock(const SceneNode& part);

} // namespace BundleB15
