#pragma once
// Which body players spawn as, like Roblox's Avatar settings:
//   * B6  - the classic six-part body (the default, how every game worked before).
//   * B15 - fifteen parts: upper and lower arms and legs, hands, feet, two torso halves.
//   * Your own: a Model called "StarterCharacter" inside StarterPlayer. When there is one,
//     everybody spawns as a copy of it (and, like Roblox, their own avatar isn't put on it).
//
// In Studio the character isn't in the world while you build: it only appears when the
// game runs (Play), made from these settings. The classic B6 body is still kept behind the
// scenes so older games (its colours, the scripts inside it) keep working as they did.
#include <glm/glm.hpp>
#include <string>

class Scene;
class SceneNode;
class Player;

namespace StarterCharacter {

// StarterPlayer > StarterCharacter (a Model), or null when the game has none.
SceneNode* find(Scene& scene);

// Builds a new character called `name` with its feet at `feet`: a copy of the
// StarterCharacter if the game has one, otherwise the B15 or B6 body the game picked.
// `likesB15`: the player picked the B15 body (only counts in games that let players choose).
SceneNode* build(Scene& scene, const std::string& name, const glm::vec3& feet, bool likesB15 = false);

// The B15 joints, named like Roblox's (Motor6Ds: Root, Waist, Neck, LeftShoulder, LeftElbow...), each inside
// the part it moves, where the parts meet. (Also when a ragdolled B15 body gets new ones.)
void addB15Joints(Scene& scene, SceneNode* rig);

// The built-in B15 body (blocky, coloured like the classic one).
SceneNode* buildB15(Scene& scene, const std::string& name, const glm::vec3& feet);

// True when players don't spawn as the classic B6 body (B15 picked, or a StarterCharacter).
bool changesBody(Scene& scene);

// "B6", "B15" or "Custom": what players in this game spawn as right now.
const char* describe(Scene& scene);

// When a game starts: give this computer's player the body the game asks for. Nothing
// happens for the classic B6 body. Scripts inside the old character (StarterCharacterScripts)
// come along to the new one.
void useFor(Scene& scene, Player& player);

// Studio's "Make my own" button: puts a copy of the B6 or B15 body into StarterPlayer as
// "StarterCharacter", ready to change (an existing one is left alone and returned).
SceneNode* make(Scene& scene, bool b15);

// Ready-made characters that aren't people (StarterTemplates.cpp): "dog", "ball" or "car".
// Each comes with its own controller script (ControlScript), which the game's Avatar Settings
// are switched over to. Null for a name there isn't one for.
SceneNode* makeTemplate(Scene& scene, const std::string& kind);

}  // namespace StarterCharacter
