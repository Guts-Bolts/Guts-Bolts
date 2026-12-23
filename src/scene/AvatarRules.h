#pragma once
// A game's say over what players look like and how they move (Studio's Avatar Settings,
// like Roblox's), and the sizes a body can have (Roblox's BodyHeightScale and friends).
//
// How a size works: the whole character model is scaled (its root's scale), with the head
// kept at its own size, so it fits every body (B6, B15, a bundle's, your own shapes) and
// goes over the network with everything else. The numbers are kept on the character model
// as attributes (BodyHeightScale, BodyWidthScale, BodyDepthScale, HeadScale,
// BodyTypeScale, BodyProportionScale), so an NPC dressed in Studio is saved with them.
#include <glm/glm.hpp>
#include <nlohmann/json.hpp>
#include <cstdint>
#include <map>
#include <string>
#include <unordered_map>

class Scene;
class SceneNode;
class Player;
struct Transform;

// How big a body is: 1 = normal. bodyType (0..1) goes from the blocky classic shape to a
// taller, slimmer one; proportion (0..1) makes that shape slimmer still.
struct BodyScale {
    float height = 1.0f, width = 1.0f, depth = 1.0f, head = 1.0f;
    float bodyType = 0.0f, proportion = 0.0f;
    bool operator==(const BodyScale&) const = default;
    bool normal() const { return *this == BodyScale{}; }
    // What the whole model is stretched by (x = shoulders, y = up, z = front to back).
    glm::vec3 body() const {
        return {width * (1.0f - 0.08f * bodyType - 0.10f * bodyType * proportion), height * (1.0f + 0.15f * bodyType),
                depth * (1.0f - 0.08f * bodyType - 0.10f * bodyType * proportion)};
    }
    // How big the head really ends up (the same in every direction, so it stays round).
    float headSize() const { return head * (1.0f - 0.05f * bodyType); }

    // The sizes scripts and Studio may use (a giant boss, a tiny mouse).
    static constexpr float kSmallest = 0.1f, kBiggest = 10.0f;
    BodyScale clamped() const;                                     // inside kSmallest..kBiggest
    BodyScale within(const BodyScale& lo, const BodyScale& hi) const;
    // The sizes players can pick for themselves on the website (both servers check the same).
    static BodyScale playerMin();
    static BodyScale playerMax();

    nlohmann::json toJson() const;                                 // only what isn't normal
    static BodyScale fromJson(const nlohmann::json& j);

    static BodyScale of(const SceneNode* rig);                     // what a character has now
    // Give a character these sizes (from whatever it had). `rest`: its rest pose in Play,
    // kept in step. `rootRest`: the root's own spot to respawn with (scale changed too).
    // `limp`: it's a ragdoll right now (its root isn't where it was): only the rests change.
    static void apply(SceneNode* rig, const BodyScale& s, std::unordered_map<uint64_t, Transform>* rest = nullptr,
                      Transform* rootRest = nullptr, bool limp = false);
};

// Studio's Avatar Settings, saved with the game (WorldSettings::avatar). Everything starts as
// "the player's own", which is how every game worked before.
struct AvatarRules {
    enum class Pick { Players, Remove, Game };                     // the player's own, none, or the game's
    enum class Moves { Players, Classic, Game };                   // whose animations play
    enum class Shape { Standard, FitBody };                        // the box that bumps into things

    bool ownController = false;    // the built-in walking is off: your scripts move the character
    bool playersChoice = false;    // each player spawns as the body they picked (B6 or B15)
    bool loadAppearance = true;    // off = everyone is a plain classic character

    Pick        clothing = Pick::Players;
    std::string shirt, pants, tshirt;                              // "gb:<id>" for Pick::Game
    Pick        accessories = Pick::Players;
    std::map<std::string, std::string> gameAccessories;            // kind -> "gb:<id>"
    float       biggestAccessory = 0.0f;                           // studs; anything bigger isn't worn (0 = any size)
    Pick        bodyParts = Pick::Players;                         // Remove = the classic shapes
    std::map<std::string, std::string> gameBodyParts;              // "Head", "Torso"... -> "gb:<id>"

    BodyScale   smallest = BodyScale::playerMin(), biggest = BodyScale::playerMax();   // same = everyone is that size

    Shape       collision = Shape::Standard;
    Moves       animations = Moves::Players;
    std::map<std::string, uint64_t> gameAnimations;                // "walk" -> an Animation in the game
    bool        autoJump = false;                                  // hop over low things you walk into

    bool operator==(const AvatarRules&) const = default;
    nlohmann::json toJson() const;                                 // only what was changed
    static AvatarRules fromJson(const nlohmann::json& j);

    // A player's look as this game lets them wear it (the same JSON as Player::lookOf).
    nlohmann::json filter(const nlohmann::json& look) const;
    bool changesLooks() const;                                     // filter() could change something

    // This computer's player is entering the game: their look and animations by the rules.
    static void enter(Scene& scene, Player& player);
    // The rest of the rules, for a character that's dressed already (this computer's player or
    // one who joined): no huge accessories, the box it bumps with, the game's own animations.
    static void settle(Scene& scene, SceneNode* rig);
    // Take off accessories bigger than the game allows (after they're put on).
    static void dropBigAccessories(Scene& scene, SceneNode* rig, float biggest);
    // Give a character the box it bumps into things with, fitted round its parts.
    static void fitCollision(SceneNode* rig);
};
