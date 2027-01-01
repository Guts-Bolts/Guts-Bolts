#pragma once
#include "../core/IdMap.h"
#include <functional>
#include <memory>
#include <cstdint>
#include <set>
#include <unordered_map>
#include <utility>
#include <vector>
#include <glm/glm.hpp>
#include "NavMesh.h"
#include "CollisionGroups.h"

class Scene;
class SceneNode;
enum class PrimitiveType;   // (SceneNode.h)
class Terrain;
struct Hull;
enum class Material;   // (SceneNode.h)

struct AABB {
    glm::vec3 min{0.0f}, max{0.0f};
    bool overlaps(const AABB& o, float eps = 1e-4f) const {
        return min.x < o.max.x - eps && max.x > o.min.x + eps &&
               min.y < o.max.y - eps && max.y > o.min.y + eps &&
               min.z < o.max.z - eps && max.z > o.min.z + eps;
    }
    AABB inflated(float d) const { return {min - glm::vec3(d), max + glm::vec3(d)}; }
};

// A box that can be rotated any way (used for tilted parts, ramps, etc.).
struct OBB {
    glm::vec3 center{0.0f};
    glm::vec3 axis[3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
    glm::vec3 half{0.5f};
    static OBB fromAABB(const AABB& b) {
        OBB o;
        o.center = (b.min + b.max) * 0.5f;
        o.half = (b.max - b.min) * 0.5f;
        return o;
    }
};

// "part was touched by other" — fed to the Touched event in scripts.
struct TouchEvent {
    uint64_t partId;
    uint64_t otherId;
};

// How a character gets over things, like Roblox's Humanoid. Its legs never bump
// into anything: the body floats on them HipHeight above the ground, so whatever
// is lower than `stepHeight` (a stair, a curb, the seam between two tilted parts,
// turned or not) just passes under it and the character is lifted on top, on the
// ground or in the air. It only stands on surfaces flatter than MaxSlopeAngle
// (`minGroundY` = its cosine), so it can't step its way up a wall or a steep wedge.
struct CharacterStep {
    float stepHeight = 0.75f;      // Physics::kStepHeight
    float minGroundY = 0.55f;    // about 57 degrees
    // The body's box: half its width, its height, half its depth (Physics::bodyOf).
    glm::vec3 body{0.5f, 2.65f, 0.25f};
};

// Very small physics world used in Play mode:
//  * the character is a box that walks, climbs small steps and lands on parts
//  * unanchored parts fall with gravity and rest on whatever is below them
//  * overlaps are reported as Touched events
// Parts are treated as axis-aligned boxes (rotated parts use their bounding box).
class Physics {
public:
    struct MoveResult {
        glm::vec3 position;
        bool      grounded   = false;
        bool      hitCeiling = false;
        uint64_t  groundId   = 0;    // the part we are standing on
        float     stepped    = 0.0f; // how far we were lifted onto a step this move (to smooth it out on screen)
        float     dropped    = 0.0f; // ...and how far we were pulled down onto a lower step
        std::vector<std::pair<SceneNode*, glm::vec3>> pushed;   // loose parts we walked into
    };

    // The character's body, like the classic B6 body: 2 studs wide and 1 deep (the torso;
    // arms and legs don't collide), from the feet to the top of the head.
    static constexpr float kCharHalfWidth = 0.5f;
    static constexpr float kCharHalfDepth = 0.25f;
    static constexpr float kCharHeight    = 2.65f;
    static constexpr float kStepHeight    = 0.75f;   // what HipHeight 1 (the legs) steps over

    using Footing = CharacterStep;   // (see CharacterStep above)

    static AABB worldBounds(const SceneNode* node);
    static OBB  worldOBB(const SceneNode* node);
    // The same, from a part's shape and its world matrix (when that's already worked out).
    static AABB boundsAt(PrimitiveType type, const glm::mat4& world);
    static OBB  obbAt(PrimitiveType type, const glm::mat4& world);
    // Separating-axis test. On overlap, `normal` is the direction to push `a`
    // out of `b` and `depth` how far.
    static bool obbOverlap(const OBB& a, const OBB& b, glm::vec3& normal, float& depth);
    // First visible part hit by a ray (skipping `ignore` and everything inside it).
    // Hitting the terrain returns scene.terrainNode().
    static SceneNode* raycast(Scene& scene, const glm::vec3& origin, const glm::vec3& dir,
                              float* distance = nullptr, const SceneNode* ignore = nullptr);
    // The same, but only parts `counts` says yes to (and not the ones inside a skipped model).
    static SceneNode* raycastIf(Scene& scene, const glm::vec3& origin, const glm::vec3& dir, float* distance,
                                const std::function<bool(const SceneNode*)>& counts);
    // A character's box: half its width, its height, half its depth. The classic body's, unless
    // the character has a size (BodyScale) or its own box (the kBodyBox attribute, a Vector3 of
    // width, height and depth: AvatarRules::fitCollision).
    static constexpr const char* kBodyBox = "CollisionBox";
    static glm::vec3 classicBody() { return {kCharHalfWidth, kCharHeight, kCharHalfDepth}; }
    static glm::vec3 bodyOf(const SceneNode* characterRoot);
    // Several rays from one place at once (an echo check sends 18): the game is walked
    // once for all of them. hits[i] and distances[i] are what raycastIf would give ray i.
    static void raycastManyIf(Scene& scene, const glm::vec3& origin, const glm::vec3* dirs, int count,
                              SceneNode** hits, float* distances,
                              const std::function<bool(const SceneNode*)>& counts);
    static AABB characterBox(const glm::vec3& feet, const glm::vec3& body = classicBody());

    void reset();                       // forget touch state (on Play / Stop)
    void gather(Scene& scene);          // collect this frame's parts

    // `yaw` (degrees) = which way the character faces: its box turns with it.
    // `self`: the moving character's root id, so it doesn't bump into itself
    // (other characters are solid when the game has Player Collisions on).
    // `group`: the character's collision group slot (groupOf): it walks through parts,
    // characters and the terrain its group doesn't collide with.
    MoveResult moveCharacter(const glm::vec3& feet, const glm::vec3& delta, bool wasGrounded, float yaw = 0.0f,
                             uint64_t self = 0, int group = 0, const Footing& foot = Footing()) const;
    // Collision groups (PhysicsService). A character is in its HumanoidRootPart's group
    // (or its Torso's); this frame's table is a copy of the Workspace's.
    static const std::string& characterGroup(const SceneNode* root);
    int  groupOf(const SceneNode* characterRoot) const { return m_groups.slotOf(characterGroup(characterRoot)); }
    bool groupsCollide(int a, int b) const { return m_groups.collides(a, b); }
    const CollisionGroups& groups() const { return m_groups; }
    static OBB  charOBB(const glm::vec3& feet, float yaw, const glm::vec3& body = classicBody());   // the character's body box
    // Loose parts moving into the character: which way each one shoves it and how
    // hard (the speed it gives), heavier and faster parts shoving harder.
    struct Shove { glm::vec3 dir; float speed; };
    std::vector<Shove> shoves(const glm::vec3& feet, float yaw, float characterMass, int group = 0,
                              const glm::vec3& body = classicBody()) const;
    static AABB bounds(const OBB& o);                       // a box around a turned box
    // Unanchored parts: rigid-body physics (tumbling, stacking, bouncing) and
    // constraints (ropes, rods, springs, welds, hinges). Ids of parts that fell
    // out of the world are appended to `fallen`. See RigidBodies.cpp.
    void stepParts(Scene& scene, float dt, std::vector<uint64_t>& fallen);
    // Physics on every core, when Rust is built in and this is on: Rust pushes touching
    // parts apart (rust/src/contact_solver.rs) and shares out finding which parts touch
    // (rust/src/parallel_ffi.rs). Off: the old one-core C++ loops. Both move every part
    // exactly the same (PhysicsCoresTests).
    static bool& useRustContactSolver();
    static bool rustContactSolverBuiltIn();
    static int rustContactSolverThreads();
    // Breakable parts (Shatter.h) something hit harder than their BreakSpeed during the
    // last stepParts: the part, where, and how fast. The host breaks them afterwards.
    struct Smash { uint64_t id; glm::vec3 at; float speed; };
    std::vector<Smash> smashes;
    // Things that knocked into each other during the last stepParts (newly touching, at
    // some speed): for the sound of the hit (Impacts.h). `b` 0 = the ground.
    struct Knock { uint64_t a = 0, b = 0; glm::vec3 at{0.0f}; float speed = 0.0f, mass = 0.0f; };
    std::vector<Knock> knocks;
    // Network ownership: when set, a loose part only moves in stepParts if this says
    // yes; the others hold still this step, like anchored parts. A joined player's
    // computer sets it to "only my car's parts"; the host to "not the parts a joined
    // player is moving themselves" (GameSession).
    std::function<bool(const SceneNode*)> mayMove;
    // Studio's Physics View: while debugOn() is set, stepParts keeps what it worked out
    // last step (where things touch, how hard each joint is pulled) for drawing.
    struct DebugView {
        struct Contact { glm::vec3 p, n; };
        struct JointLine { glm::vec3 a, b; float force = 0.0f, breakForce = 0.0f; };
        std::vector<Contact>   contacts;
        std::vector<JointLine> joints;
        uint64_t               steps = 0;   // goes up by one every step
    };
    static bool&      debugOn();
    static DebugView& debugView();
    // A force zone's push on something at `p` (studs/s^2): parts tagged "ForceZone".
    static glm::vec3  zonePush(const SceneNode* zone, const OBB& box, const glm::vec3& p);
    static void wake(SceneNode* n);   // make a sleeping part move again
    // How heavy a part is for its size: its Density, or its material's. Water is
    // kWaterDensity: anything lighter floats, anything heavier sinks.
    static float densityOf(const SceneNode* n);
    // A material's own density, friction and bounciness (what a part without
    // CustomPhysicalProperties uses). Friction and bounciness of a part: its own, else its material's.
    // (The material's own values: materialPhysics in SceneNode.h.)
    static float frictionOf(const SceneNode* n);
    static float elasticityOf(const SceneNode* n);
    static constexpr float kWaterDensity = 1.3f;
    // How far `box` must move up to rest on top of a solid part (0 = free).
    float pushUp(const AABB& box) const;
    // Is this point inside any solid part?
    bool  solidAt(const glm::vec3& p) const;
    // Push a sphere out of solid parts. Returns true (and the push normal) on contact.
    // `ignore`: parts inside this model don't count (a body just thrown out of a car).
    bool  resolveSphere(glm::vec3& center, float radius, glm::vec3* normal = nullptr, const SceneNode* ignore = nullptr) const;
    // This frame's parts, from the last gather(scene), if nothing has gone into or out of the
    // tree since (null otherwise: walk the scene instead). Each with its world box from then:
    // anchored parts haven't moved since, loose ones may have (stepParts runs after gather).
    // `mayMove`: loose, or riding in something loose: `box` may be out of date by now.
    struct GatheredPart { SceneNode* node; const AABB* box; bool mayMove; bool solid; };
    bool gatheredFor(const Scene& scene) const;   // is the last gather this scene's, with nothing added or taken away since?
    template <typename F> bool forEachGathered(const Scene& scene, F&& f) const {
        if (!gatheredFor(scene)) return false;
        for (const auto& c : m_colliders) f(GatheredPart{c.node, &c.box, c.dynamic || c.carried, c.solid});
        return true;
    }
    // Everything the physics world knows about (for explosions etc.).
    template <typename F> void forEachCollider(F&& f) const {
        for (const auto& c : m_colliders) f(c.node, c.box, c.dynamic);
    }
    // The navigation mesh (PathfindingService). Baked the first time it's asked for,
    // and again (at most about once a second) after anchored parts move or change.
    const NavMesh& navMesh() const;
    void setNavSettings(const NavMesh::Settings& s) const { m_navSettings = s; m_navHash = ~0ull; }
    void rebakeNavMesh() const;   // right now (Studio's Bake button, scripts)
    // New touches since the last call (parts vs character, unanchored vs others).
    // `ended` (if given) gets the touches that stopped since the last call (TouchEnded).
    void collectTouches(Scene& scene, std::vector<TouchEvent>& out, std::vector<TouchEvent>* ended = nullptr);
    // What's touching this part right now (as of the last collectTouches): part:GetTouchingParts().
    std::vector<uint64_t> touching(uint64_t part) const;

private:
    friend class NavMesh;
    struct Collider {
        SceneNode* node;
        AABB       box;
        bool       solid;     // CanCollide
        bool       dynamic;   // unanchored
        bool       rotated;   // not lined up with the world axes: use `obb`
        OBB        obb;
        int        group = 0;  // collision group slot
        std::shared_ptr<const Hull> hull;   // a mesh part's real shape (ConvexShapes.h); null = its box (obb)
        bool       carried = false;   // loose, or inside a loose part: stepParts may move it after the gather
    };
    // Does `box` overlap this collider (its real shape)? `normal` pushes `box` out.
    static bool overlaps(const OBB& box, const Collider& c, glm::vec3& normal, float& depth);
    bool blocked(const AABB& box) const;

    // The ground under a character standing at `feet` (false = no terrain there).
    bool terrainGround(const glm::vec3& feet, float yaw, const glm::vec3& body, float& y) const;

    std::vector<Collider>                  m_colliders;
    // Last gather's numbers for each object it walked, in walk order (Physics::gather uses
    // them again for whatever hasn't moved). `node` is null where it can't be reused.
    struct GatherMemo {
        const SceneNode* node = nullptr;
        bool             part = false, rotated = false;
        PrimitiveType    type{};
        glm::vec3        local[3]{};   // its Transform (position, rotation, scale)
        glm::mat4        parentWorld{1.0f}, world{1.0f};
        AABB             box{};
        OBB              obb{};
    };
    std::vector<GatherMemo>                m_memo;
    const Scene*                           m_memoScene = nullptr;
    const Terrain*                         m_terrain = nullptr;   // this frame's terrain (null = none)
    CollisionGroups                        m_groups;              // this frame's collision groups
    std::vector<Collider>                  m_bodies;   // characters' body boxes (players bumping into players)
    // What touched what last frame, sorted (a flat list, not a std::set: it's made again
    // every frame, and a set asks for memory for every pair). And this frame's, being made.
    std::vector<std::pair<uint64_t, uint64_t>> m_touching, m_touchingNow, m_touchFound;
    std::vector<char>                          m_touchSent;
    IdMap<glm::vec3>                           m_lastCenter, m_centers;   // where each unanchored part was last frame (fast ones)
    uint64_t                               m_staticHash = 0;     // the anchored solid parts, as a number
    // The last gather: which scene, SceneNode::treeEdits() then, and whether it found no
    // loose part at all (so a stepParts straight after has nothing to move: see there).
    const Scene*                           m_gathered = nullptr;
    uint64_t                               m_gatheredEdits = 0;
    bool                                   m_gatheredStill = false;
    mutable NavMesh::Settings              m_navSettings;
    mutable NavMesh                        m_nav;
    mutable uint64_t                       m_navHash = ~0ull;    // m_staticHash when it was baked
    mutable double                         m_navTime = -1e9;
    // How hard each contact pushed last step, so the solver starts from there
    // next step instead of from nothing (stacks stay still). See RigidBodies.cpp.
    // (Per pair of touching parts: where each contact was on the first part, and its pushes.)
    // One flat list sorted by pair (then in the order they were found), so filling it
    // again each step asks for no memory.
    struct ContactMemory { uint64_t pair; uint32_t order; glm::vec3 local, n; float jn, jt1, jt2; };
    std::vector<ContactMemory> m_contactMemory;
};
