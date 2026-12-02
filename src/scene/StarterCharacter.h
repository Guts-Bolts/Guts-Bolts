#pragma once
// Which body players spawn as, like Roblox's Avatar settings:
//   * R6  - the classic six-part body (the default, how every game worked before).
//   * R15 - fifteen parts: upper and lower arms and legs, hands, feet, two torso halves.
//   * Your own: a Model called "StarterCharacter" inside StarterPlayer. When there is one,
//     everybody spawns as a copy of it (and, like Roblox, their own avatar isn't put on it).
//
// In Studio the character isn't in the world while you build: it only appears when the
// game runs (Play), made from these settings. The classic R6 body is still kept behind the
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
// StarterCharacter if the game has one, otherwise the R15 or R6 body the game picked.
SceneNode* build(Scene& scene, const std::string& name, const glm::vec3& feet);

// Roblox's R15 joints (Motor6Ds: Root, Waist, Neck, LeftShoulder, LeftElbow...), each inside
// the part it moves, where the parts meet. (Also when a ragdolled R15 body gets new ones.)
void addR15Joints(Scene& scene, SceneNode* rig);

// The built-in R15 body (blocky, coloured like the classic one).
SceneNode* buildR15(Scene& scene, const std::string& name, const glm::vec3& feet);

// True when players don't spawn as the classic R6 body (R15 picked, or a StarterCharacter).
bool changesBody(Scene& scene);

// "R6", "R15" or "Custom": what players in this game spawn as right now.
const char* describe(Scene& scene);

// When a game starts: give this computer's player the body the game asks for. Nothing
// happens for the classic R6 body. Scripts inside the old character (StarterCharacterScripts)
// come along to the new one.
void useFor(Scene& scene, Player& player);

// Studio's "Make my own" button: puts a copy of the R6 or R15 body into StarterPlayer as
// "StarterCharacter", ready to change (an existing one is left alone and returned).
SceneNode* make(Scene& scene, bool r15);

}  // namespace StarterCharacter
