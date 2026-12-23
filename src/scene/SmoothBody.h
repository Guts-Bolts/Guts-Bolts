#pragma once
// Smooth B15 bodies: instead of fifteen separate blocks, the body is drawn as one skin
// that bends smoothly at the elbows, knees, wrists, ankles and waist (like a skinned mesh
// in Blender, or Roblox's skinned bodies).
//
// The fifteen parts stay exactly as they were: scripts find them, joints (Motor6Ds) hold
// them, physics, ragdolls, gore, tools and animations move them. They just aren't drawn;
// the skin is, and every frame each corner of the skin follows the parts it belongs to
// (a corner near the elbow follows the upper and lower arm half each, so the arm bends
// round instead of snapping).
//
// The Head is left as its own part (the face, hats and hair sit on it as before), and so is
// the hidden HumanoidRootPart.
//
// If the parts stop looking like a normal body (a limb cut off or thrown away, a part
// resized, made see-through, given another material, texture or mesh), the skin steps aside
// and the parts are drawn again as they are, so nothing a game does to them is hidden.
#include <glm/glm.hpp>
#include <string>
#include <vector>

class Scene;
class SceneNode;

namespace SmoothBody {

// The name of the (hidden from the Explorer and scripts) skin part inside the character
// (the torso piece; the arm and leg pieces are named after it, "SmoothSkinLeftArm"...).
inline constexpr const char* kSkinName = "SmoothSkin";

// The B15 body parts the skin covers (everything but the Head and HumanoidRootPart).
const std::vector<std::string>& coveredParts();

// Put a skin on a B15 body (as StarterCharacter::buildB15 makes it). Returns the skin part,
// or null when the rig isn't a B15 body standing as built (missing parts, turned parts).
SceneNode* add(Scene& scene, SceneNode* rig);

// The skin part on a rig (null if it has none): its torso piece. The skin is drawn as five
// pieces that meet edge to edge (torso, two arms, two legs), so each can wear its own
// clothing picture like a B6 body's parts; skins() gives all five (torso first, then left
// arm, right arm, left leg, right leg).
SceneNode* skinOf(SceneNode* rig);
std::vector<SceneNode*> skins(SceneNode* rig);
bool isSkin(const SceneNode* node);   // one of the skin pieces (or a stray copy of one)

// Put clothing on the skin, the same way a B6 body wears it: the shirt on the torso and
// arms, pants on the legs (and on the torso when there's no shirt), the T-shirt on the
// front of the torso. Returns false if the rig has no smooth skin.
bool dress(SceneNode* rig, const std::string& shirt, const std::string& pants, const std::string& tshirt);

// Every frame, before drawing: bend each skin to where its parts are now (only redone when
// they moved), or step aside when its parts no longer look like a body.
void update(Scene& scene);

// For tests: whether a skin is drawn right now (its parts hidden), and how many of its
// corners have more than one part pulling them (the smooth bends).
bool active(const SceneNode* skin);
int blendedCorners(const SceneNode* skin);
// Where the skin's corners were put last (in the character's own space), and their colours.
std::vector<glm::vec3> corners(const SceneNode* skin);
std::vector<glm::vec3> cornerColours(const SceneNode* skin);

}  // namespace SmoothBody
