#pragma once
#include <memory>
#include <string>
#include <nlohmann/json.hpp>

class Scene;
class SceneNode;
struct Environment;
struct GuiProps;
struct PromptProps;
struct ClickProps;
struct HighlightProps;
struct EffectProps;
struct PostEffectProps;
struct SkyProps;
struct BoneRig;
struct MaterialVariantProps;
struct JointProps;
struct CollisionGroups;
struct ParticleProps;

// Turns scenes and objects into JSON text and back. Used for:
//  * File > Save / Open (".gbscene" files)
//  * Undo / Redo (a snapshot of the scene before each change)
//  * Play mode (the world is snapshotted on Play and restored on Stop)
//  * Copy / Paste / Duplicate and script Clone()
namespace Serializer {

std::string saveScene(Scene& scene, bool pretty = false);
// For publishing and files: the same game, with every number that came from a float spelt
// as short as it can be (83.3 instead of 83.30000305175781). It reads back as exactly the
// same numbers, in this and every older version, and it's about a third smaller, so the
// biggest game you can publish has that many more parts. (Slower than saveScene: not for
// Undo snapshots taken every frame.)
std::string saveSceneShort(Scene& scene, bool pretty = false);
// The same for any JSON (a Library model): its float numbers spelt short, nothing else changed.
void        shortenNumbers(nlohmann::json& j);
// Leaves out part settings that equal what the loader fills in anyway (anchored, can
// collide, casts shadow, no transparency, Plastic). Used with shortenNumbers to publish.
void        trimDefaults(nlohmann::json& j);
bool        loadScene(Scene& scene, const std::string& text, std::string* error = nullptr);

std::string                nodeToString(const SceneNode& node);
// The collision groups (PhysicsService) and which collide: [{"name", "id", "mask"}, ...].
nlohmann::json             collisionGroupsToJson(const CollisionGroups& g);
CollisionGroups            collisionGroupsFromJson(const nlohmann::json& j);
// Game UI properties as JSON (saving, and multiplayer updates).
nlohmann::json             guiToJson(const GuiProps& g);
void                       guiFromJson(GuiProps& g, const nlohmann::json& j);
// A ProximityPrompt's settings (and whether it's on), the same way.
nlohmann::json             promptToJson(const PromptProps& p, bool enabled);
void                       promptFromJson(const nlohmann::json& j, PromptProps& p, bool& enabled);
// A ClickDetector's settings, the same way.
nlohmann::json             clickToJson(const ClickProps& c, bool enabled = true);
void                       clickFromJson(const nlohmann::json& j, ClickProps& c, bool& enabled);
// A Highlight's settings (and whether it's on), the same way.
nlohmann::json             highlightToJson(const HighlightProps& h, bool enabled);
void                       highlightFromJson(const nlohmann::json& j, HighlightProps& h, bool& enabled);
// A Trail's or Beam's settings (and whether it's on), the same way.
nlohmann::json             effectToJson(const EffectProps& e, bool enabled, bool beam);
void                       effectFromJson(const nlohmann::json& j, EffectProps& e, bool& enabled);
// A Sound's, SoundGroup's or sound effect's settings (multiplayer updates; null for anything else).
nlohmann::json             soundToJson(const SceneNode& n);
void                       soundFromJson(SceneNode& n, const nlohmann::json& j);
// A screen effect's settings (and whether it's on), and a Sky's, the same way.
nlohmann::json             postEffectToJson(const PostEffectProps& p, bool enabled);
void                       postEffectFromJson(const nlohmann::json& j, PostEffectProps& p, bool& enabled);
nlohmann::json             skyToJson(const SkyProps& s);
void                       skyFromJson(const nlohmann::json& j, SkyProps& s);
nlohmann::json             variantToJson(const MaterialVariantProps& v);
void                       variantFromJson(const nlohmann::json& j, MaterialVariantProps& v);
// A Bone's type and its settings (Jiggle / LookAt / IK), the same way.
nlohmann::json             boneRigToJson(const BoneRig& r);
void                       boneRigFromJson(const nlohmann::json& j, BoneRig& r);
// A ball-socket / prismatic / cylindrical joint's settings, the same way.
nlohmann::json             jointToJson(const JointProps& p);
void                       jointFromJson(const nlohmann::json& j, JointProps& p);
// A ParticleEmitter's / Fire's / Smoke's / Sparkles' settings, the same way. update = these are
// another player's changes to one we already have (so new Emit() / Clear() calls happen here too).
nlohmann::json             particleToJson(const ParticleProps& p, bool enabled);
void                       particleFromJson(const nlohmann::json& j, ParticleProps& p, bool& enabled, bool update = false);
// freshIds = true gives every object a brand-new id (needed for copies).
std::unique_ptr<SceneNode> nodeFromString(const std::string& text, bool freshIds);
std::unique_ptr<SceneNode> clone(const SceneNode& node);

// Everything except the object tree (lighting, rules, game info, character setup).
// withTerrain = false leaves the terrain out (it can be big; Terrain::version() says if it changed).
std::string settingsToString(Scene& scene, bool withTerrain = true);
void        settingsFromString(Scene& scene, const std::string& text);

// One object without its children (Team Create syncs objects one by one).
std::string                nodeShallowToString(const SceneNode& node);
std::unique_ptr<SceneNode> nodeShallowFromString(const std::string& text);
void                       applyNodeShallow(SceneNode& dst, const std::string& text);

std::string environmentToString(const Environment& env);
void        environmentFromString(Environment& env, const std::string& text);

bool writeFile(const std::string& path, const std::string& text);
bool readFile (const std::string& path, std::string& out);
// Open any game file: a .gbscene, or a Roblox place (.rbxl / .rbxlx).
bool loadGameFile(Scene& scene, const std::string& path, std::string* error = nullptr);

} // namespace Serializer
