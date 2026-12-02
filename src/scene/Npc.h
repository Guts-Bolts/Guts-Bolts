#pragma once
#include <cstdint>
#include <memory>
#include <unordered_map>
#include <utility>
#include <vector>
#include <glm/glm.hpp>
#include "SceneNode.h"
#include "Player.h"
#include "Ragdoll.h"
#include "JointRagdoll.h"
#include "NavMesh.h"

class Scene;
class Physics;

// A computer-controlled character (a zombie, a shopkeeper, a guard...). Any
// Model in the world that is built like a character (HumanoidRootPart, Torso
// and Head inside) becomes one when the game starts, or as soon as a script
// puts one in the world. Scripts steer it through its Humanoid, like Roblox:
// humanoid:MoveTo(point), humanoid:Move(direction), humanoid.Jump = true.
struct Npc {
    uint64_t  rootId = 0;
    Humanoid  humanoid;
    glm::vec3 velocity{0.0f};
    bool      grounded = false;

    // Where it's walking to (MoveTo), or which way (Move).
    bool      hasTarget = false;
    glm::vec3 target{0.0f};
    float     targetTime = 0.0f;        // gives up after 8 seconds, like Roblox
    glm::vec3 moveDir{0.0f};
    bool      jump = false;             // Humanoid.Jump: jumps once, then goes back to false
    float     stuckTime = 0.0f;         // walking into a wall: hop

    // humanoid:PathfindTo(goal): walking a route on the navmesh, by itself. It jumps
    // where the route says, finds a new route when the world changes or it gets
    // stuck, and keeps up with a goal that moves (a part or a character).
    struct Route {
        enum State { Idle, Walking, Arrived, Failed } state = Idle;
        glm::vec3 goal{0.0f};
        uint64_t  goalNode = 0;         // following this object (0 = a fixed point)
        NavMesh::Agent agent;
        std::vector<NavMesh::Waypoint> waypoints;
        size_t    next = 0;
        bool      closest = false;      // the route only gets near the goal
        uint32_t  navVersion = 0;
        glm::vec3 plannedFor{0.0f};     // the goal when the route was worked out
        float     replan = 0.0f, stuck = 0.0f, toJump = 0.0f, lost = 0.0f;
        int       tries = 0;
    } route;

    // Walk cycle, like the player's.
    std::unordered_map<uint64_t, Transform> rest;
    float walkPhase = 0.0f, swing = 0.0f, air = 0.0f;
    float groundSpeed = 0.0f;           // how fast it really moves (drives the walk cycle)
    bool  zombie = false;               // arms stretched out in front

    float     lastHealth = 100.0f;
    Artery::Stagger stagger;          // bleeding out from an artery: lurching about (Artery.h)
    bool      dead = false;
    float     deadTime = 0.0f;
    float     pendingForce = 0.0f;
    glm::vec3 pendingImpulse{0.0f};
    Ragdoll   ragdoll;
    // Held down as a floppy ragdoll, alive: PlatformStand, humanoid:ChangeState(Ragdoll / Physics)
    // (heldState), or a script switched its Motor6Ds off (Roblox's ragdoll, JointRagdoll.h).
    // Let go, it stands back up where the body lies.
    std::string heldState;
    JointRagdoll::Watch joints;
    BloodyFeet feet;                    // stepped in blood: leaves footprints
    struct Impact { uint64_t partId = 0; glm::vec3 point{0.0f}, normal{0, 1, 0}, velocity{0.0f}; };
    std::vector<Impact> impacts;
    struct Debris { uint64_t id; glm::vec3 vel; glm::vec3 spin; };
    std::vector<Debris> debris;         // classic death: the pieces fly apart
};

// Every NPC in the game. Lives in the Scene; GameSession runs it while playing.
class NpcSystem {
public:
    void begin(Scene& scene);    // Play pressed: find every character-shaped Model
    void end();                  // Stop: forget them all
    bool active() const { return m_active; }

    // One step for every NPC. Died and MoveToFinished events pile up for the scripts.
    void update(float dt, Scene& scene, Physics& physics);
    // Start (or stop, with state Idle) a PathfindTo walk.
    static void startRoute(Npc& n, const glm::vec3& goal, uint64_t goalNode, const NavMesh::Agent& agent);

    // The NPC for this model. With `adopt`, a character-shaped Model that isn't
    // one yet (a script just made or cloned it) becomes one now.
    Npc* find(Scene& scene, uint64_t rootId, bool adopt = true);
    Npc* find(uint64_t rootId);
    void kill(uint64_t rootId, float force, const glm::vec3& impulse);
    void recordImpact(uint64_t rootId, uint64_t partId, const glm::vec3& point,
                      const glm::vec3& normal, const glm::vec3& projectileVelocity);
    const std::vector<std::unique_ptr<Npc>>& all() const { return m_npcs; }

    // Built like a character: a Model with HumanoidRootPart, Torso and Head,
    // out in the world (not hidden in storage), and not a player.
    static bool isRig(Scene& scene, const SceneNode* model);
    // Just the shape: a Model with HumanoidRootPart, Torso and Head parts (anywhere, also in
    // storage or while editing). It has a Humanoid (script.Parent.Humanoid, GetChildren...).
    static bool builtLikeRig(const SceneNode* model);
    // A rig's Humanoid settings live in the model's attributes (WalkSpeed, JumpHeight,
    // DisplayDistanceType...), so ones set while editing are saved and used when it plays.
    static void readSettings(const SceneNode* model, Humanoid& h);
    static void writeSettings(SceneNode* model, const Humanoid& h);

    std::vector<uint64_t>                  died;       // Humanoid.Died to fire
    std::vector<std::pair<uint64_t, bool>> finished;   // Humanoid.MoveToFinished (reached?)

private:
    Npc* adopt(Scene& scene, SceneNode* model);
    void step(Npc& npc, SceneNode* root, float dt, Scene& scene, Physics& physics);
    // PathfindTo: which way to walk this frame (length up to 1), and when to jump.
    glm::vec3 followRoute(Npc& npc, const glm::vec3& feet, float dt, Scene& scene, Physics& physics);
    void animate(Npc& npc, SceneNode* root, float dt, float groundSpeed);
    void startDeath(Npc& npc, SceneNode* root, Scene& scene);
    // Held down (see Npc::heldState): the body is a floppy ragdoll until let go, then stands up.
    void holdDown(Npc& npc, SceneNode* root, bool hold, float dt, Scene& scene, Physics& physics);
    void getUp(Npc& npc, SceneNode* root, Scene& scene);
    void updateDeath(Npc& npc, SceneNode* root, float dt, Scene& scene, Physics& physics);

    std::vector<std::unique_ptr<Npc>> m_npcs;
    bool  m_active = false;
    float m_scanTime = 0.0f;
};
