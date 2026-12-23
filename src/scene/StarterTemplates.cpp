// Ready-made characters that aren't people (Studio's Avatar Settings > Body): a dog that walks
// with the built-in controls, and a ball and a car that are moved by a script of their own.
// They're here to be taken apart: every number is at the top of the script inside.
#include "Player.h"
#include "Scene.h"
#include "SceneNode.h"
#include "StarterCharacter.h"
#include "../renderer/MeshLibrary.h"

#include <memory>

namespace StarterCharacter {
namespace {

using glm::vec3;

const char* kDogScript = R"LUA(-- Swings the dog's legs and wags its tail. The walking and jumping are the
-- built-in controls: change humanoid.WalkSpeed and humanoid.JumpHeight as usual.
local SWING = 38        -- how far the legs swing (degrees)
local STEPS = 2.2       -- how quickly they swing
local WAG = 25          -- how far the tail wags (degrees)

local character = script.Parent
if character ~= game.Players.LocalPlayer.Character then return end   -- (everyone moves their own)
local humanoid = character:WaitForChild("Humanoid")
local RunService = game:GetService("RunService")

-- Where each leg is before anything moves, and which way it swings first.
local legs = {}
for name, way in pairs({ ["Paw Front Left"] = 1, ["Paw Front Right"] = -1, ["Paw Back Left"] = -1, ["Paw Back Right"] = 1 }) do
    local leg = character:FindFirstChild(name)
    if leg then
        legs[#legs + 1] = { part = leg, way = way, half = leg.Size.Y / 2,
                            at = character:GetPivot():PointToObjectSpace(leg.Position) }
    end
end
local tail = character:FindFirstChild("Tail")
local tailTilt = tail and tail.Orientation.X or 0

local steps, clock = 0, 0
RunService.Heartbeat:Connect(function(dt)
    if humanoid.Health <= 0 then return end
    clock = clock + dt
    local v = character.HumanoidRootPart.AssemblyLinearVelocity
    local speed = Vector3.new(v.X, 0, v.Z).Magnitude
    steps = steps + dt * speed * STEPS
    local amount = math.min(1, speed / 4)
    local body = character:GetPivot()
    for _, leg in ipairs(legs) do
        local angle = math.rad(math.sin(steps) * SWING * amount * leg.way)
        -- Turn it about the hip (the top of the leg), not its middle.
        local hip = leg.at + Vector3.new(0, leg.half, 0)
        leg.part.Position = body:PointToWorldSpace(hip - Vector3.new(0, math.cos(angle), math.sin(angle)) * leg.half)
        leg.part.Orientation = Vector3.new(math.deg(angle), 0, 0)
    end
    if tail then tail.Orientation = Vector3.new(tailTilt, math.sin(clock * 12) * WAG, 0) end
end)
)LUA";

const char* kBallScript = R"LUA(-- Rolls the ball. EvaluateStateMachine is off for this character, so nothing moves
-- it but this script: no built-in walking, jumping or falling.
local SPEED = 14        -- how fast it can roll
local PUSH = 22         -- how quickly it gets there
local BRAKE = 7         -- how quickly it slows down when you let go
local JUMP = 18         -- how hard it jumps (0 = it can't)
local BOUNCE = 0.45     -- how much of a fall it bounces back (0 = none)

local character = script.Parent
if character ~= game.Players.LocalPlayer.Character then return end   -- (everyone moves their own)
local humanoid = character:WaitForChild("Humanoid")
local root = character:WaitForChild("HumanoidRootPart")
local ball, stripe = character:WaitForChild("Ball"), character:FindFirstChild("Stripe")
local RunService = game:GetService("RunService")

local radius = ball.Size.Y / 2
local turned = CFrame.new()
local fall = 0          -- how fast it was falling a moment ago
RunService.Heartbeat:Connect(function(dt)
    if humanoid.Health <= 0 then return end
    local v = root.AssemblyLinearVelocity          -- (what walls and floors left of it)
    local onFloor = humanoid:GetState() == "Running"
    -- Roll towards where the player steers.
    local want = humanoid.MoveDirection * SPEED
    local flat = Vector3.new(v.X, 0, v.Z)
    local change = want - flat
    local most = (want.Magnitude > 0.1 and PUSH or BRAKE) * dt
    if change.Magnitude > most then change = change.Unit * most end
    flat = flat + change
    -- Gravity, bouncing and jumping.
    local up = v.Y
    if onFloor then
        up = fall < -8 and -fall * BOUNCE or 0
        if humanoid.Jump and JUMP > 0 then up = JUMP end
    end
    if not onFloor or up > 0 then up = up - workspace.Gravity * dt end
    fall = up
    root.AssemblyLinearVelocity = Vector3.new(flat.X, up, flat.Z)
    -- Turn it as far as it rolled.
    local far = flat.Magnitude * dt
    if far > 0.0001 then
        local axis = Vector3.new(0, 1, 0):Cross(flat.Unit)
        turned = CFrame.fromAxisAngle(axis, far / radius) * turned
        ball.CFrame = CFrame.new(ball.Position) * turned
        if stripe then stripe.CFrame = CFrame.new(ball.Position) * turned end
    end
end)
)LUA";

const char* kCarScript = R"LUA(-- Drives the car: push forward and it steers that way. EvaluateStateMachine is off
-- for this character, so nothing moves it but this script.
local SPEED = 24        -- top speed
local PUSH = 16         -- how quickly it speeds up
local BRAKE = 14        -- how quickly it slows down when you let go
local TURN = 130        -- how quickly it steers (degrees a second)
local HOP = 0           -- how high jump makes it hop (try 16)

local character = script.Parent
if character ~= game.Players.LocalPlayer.Character then return end   -- (everyone moves their own)
local humanoid = character:WaitForChild("Humanoid")
local root = character:WaitForChild("HumanoidRootPart")
local RunService = game:GetService("RunService")

local wheels = {}
for _, part in ipairs(character:GetChildren()) do
    if part.Name:find("^Wheel") or part.Name:find("^Hub") then wheels[#wheels + 1] = part end
end

local look = character:GetPivot():VectorToWorldSpace(Vector3.new(0, 0, 1))
local heading = math.deg(math.atan2(look.X, look.Z))
local speed, spin = 0, 0
RunService.Heartbeat:Connect(function(dt)
    if humanoid.Health <= 0 then return end
    local v = root.AssemblyLinearVelocity          -- (what walls and floors left of it)
    local onFloor = humanoid:GetState() == "Running"
    local forward = Vector3.new(math.sin(math.rad(heading)), 0, math.cos(math.rad(heading)))
    speed = Vector3.new(v.X, 0, v.Z):Dot(forward)  -- (it stops at walls)
    local push = humanoid.MoveDirection
    if push.Magnitude > 0.1 then
        -- Turn towards where the player steers, the short way round. Slower when it's hardly moving.
        local want = math.deg(math.atan2(push.X, push.Z))
        local off = (want - heading + 180) % 360 - 180
        local most = TURN * dt * math.min(1, 0.25 + math.abs(speed) / 6)
        heading = heading + math.max(-most, math.min(most, off))
        speed = math.min(SPEED * math.min(1, push.Magnitude), speed + PUSH * dt)
    else
        speed = speed > 0 and math.max(0, speed - BRAKE * dt) or math.min(0, speed + BRAKE * dt)
    end
    forward = Vector3.new(math.sin(math.rad(heading)), 0, math.cos(math.rad(heading)))
    local up = onFloor and 0 or v.Y - workspace.Gravity * dt
    if onFloor and HOP > 0 and humanoid.Jump then up = HOP end
    character:PivotTo(CFrame.new(character:GetPivot().Position) * CFrame.Angles(0, math.rad(heading), 0))
    root.AssemblyLinearVelocity = forward * speed + Vector3.new(0, up, 0)
    -- Spin the wheels.
    spin = (spin - math.deg(speed * dt / 0.4)) % 360
    for _, w in ipairs(wheels) do w.Orientation = Vector3.new(0, spin, 90) end
end)
)LUA";

struct Builder {
    SceneNode* rig;
    SceneNode* add(const char* name, PrimitiveType shape, vec3 pos, vec3 size, vec3 color, vec3 turn = vec3(0.0f)) {
        auto n = std::make_unique<SceneNode>(name);
        n->primitiveType = shape;
        n->mesh = MeshLibrary::get(shape);
        n->transform.position = pos;
        n->transform.scale = size;
        n->transform.rotation = turn;
        n->color = color;
        return rig->addChild(std::move(n));
    }
    void root(vec3 pos, vec3 size) { add("HumanoidRootPart", PrimitiveType::Cube, pos, size, vec3(0.5f))->visible = false; }
    void script(const char* name, const char* source) {
        auto s = std::make_unique<SceneNode>(name, NodeKind::Script);
        s->source = source;
        s->isLocal = true;
        rig->addChild(std::move(s));
    }
};

void dog(Builder& b) {
    const auto Cube = PrimitiveType::Cube;
    const vec3 fur(0.72f, 0.47f, 0.24f), light(0.93f, 0.80f, 0.62f), dark(0.36f, 0.22f, 0.12f), black(0.07f);
    b.root({0.0f, 0.95f, 0.0f}, {0.7f, 0.7f, 1.6f});
    b.add("Body", Cube, {0.0f, 0.95f, 0.0f}, {0.7f, 0.65f, 1.6f}, fur);
    b.add("Chest", Cube, {0.0f, 0.88f, 0.62f}, {0.6f, 0.5f, 0.4f}, light);
    b.add("Head", Cube, {0.0f, 1.55f, 0.95f}, {0.65f, 0.6f, 0.6f}, fur);
    b.add("Snout", Cube, {0.0f, 1.42f, 1.4f}, {0.34f, 0.28f, 0.36f}, light);
    b.add("Nose", Cube, {0.0f, 1.53f, 1.58f}, {0.16f, 0.12f, 0.08f}, black);
    b.add("Eye Left", PrimitiveType::Sphere, {-0.17f, 1.66f, 1.25f}, vec3(0.11f), black);
    b.add("Eye Right", PrimitiveType::Sphere, {0.17f, 1.66f, 1.25f}, vec3(0.11f), black);
    b.add("Ear Left", Cube, {-0.36f, 1.62f, 0.9f}, {0.12f, 0.5f, 0.3f}, dark);
    b.add("Ear Right", Cube, {0.36f, 1.62f, 0.9f}, {0.12f, 0.5f, 0.3f}, dark);
    b.add("Collar", Cube, {0.0f, 1.22f, 0.78f}, {0.56f, 0.12f, 0.44f}, {0.80f, 0.15f, 0.15f});
    b.add("Paw Front Left", Cube, {-0.22f, 0.32f, 0.6f}, {0.24f, 0.64f, 0.26f}, fur);
    b.add("Paw Front Right", Cube, {0.22f, 0.32f, 0.6f}, {0.24f, 0.64f, 0.26f}, fur);
    b.add("Paw Back Left", Cube, {-0.22f, 0.32f, -0.6f}, {0.24f, 0.64f, 0.28f}, fur);
    b.add("Paw Back Right", Cube, {0.22f, 0.32f, -0.6f}, {0.24f, 0.64f, 0.28f}, fur);
    b.add("Tail", Cube, {0.0f, 1.35f, -0.95f}, {0.14f, 0.14f, 0.7f}, dark, {40.0f, 0.0f, 0.0f});
    b.script("DogMoves", kDogScript);
}

void ball(Builder& b) {
    b.root({0.0f, 1.0f, 0.0f}, vec3(1.4f));
    b.add("Ball", PrimitiveType::Sphere, {0.0f, 1.0f, 0.0f}, vec3(2.0f), {0.85f, 0.18f, 0.16f});
    b.add("Stripe", PrimitiveType::Cylinder, {0.0f, 1.0f, 0.0f}, {2.03f, 0.3f, 2.03f}, {0.96f, 0.96f, 0.94f});
    b.script("BallController", kBallScript);
}

void car(Builder& b) {
    const auto Cube = PrimitiveType::Cube;
    const vec3 paint(0.84f, 0.16f, 0.14f), glass(0.55f, 0.75f, 0.88f), rubber(0.08f), metal(0.75f, 0.76f, 0.78f);
    b.root({0.0f, 0.9f, 0.0f}, {1.6f, 0.8f, 3.2f});
    b.add("Chassis", Cube, {0.0f, 0.72f, 0.0f}, {1.8f, 0.56f, 3.6f}, paint);
    b.add("Cabin", Cube, {0.0f, 1.26f, -0.25f}, {1.5f, 0.54f, 1.7f}, glass);
    b.add("Roof", Cube, {0.0f, 1.58f, -0.25f}, {1.56f, 0.12f, 1.76f}, paint);
    b.add("Bumper Front", Cube, {0.0f, 0.5f, 1.85f}, {1.84f, 0.2f, 0.16f}, metal);
    b.add("Bumper Back", Cube, {0.0f, 0.5f, -1.85f}, {1.84f, 0.2f, 0.16f}, metal);
    b.add("Light Left", PrimitiveType::Sphere, {-0.6f, 0.8f, 1.8f}, vec3(0.28f), {1.0f, 0.96f, 0.75f});
    b.add("Light Right", PrimitiveType::Sphere, {0.6f, 0.8f, 1.8f}, vec3(0.28f), {1.0f, 0.96f, 0.75f});
    const struct { const char *wheel, *hub; float x, z; } wheels[] = {
        {"Wheel Front Left", "Hub Front Left", -0.9f, 1.15f}, {"Wheel Front Right", "Hub Front Right", 0.9f, 1.15f},
        {"Wheel Back Left", "Hub Back Left", -0.9f, -1.15f}, {"Wheel Back Right", "Hub Back Right", 0.9f, -1.15f}};
    for (const auto& w : wheels) {
        b.add(w.wheel, PrimitiveType::Cylinder, {w.x, 0.4f, w.z}, {0.8f, 0.3f, 0.8f}, rubber, {0.0f, 0.0f, 90.0f});
        b.add(w.hub, Cube, {w.x, 0.4f, w.z}, {0.4f, 0.34f, 0.12f}, metal, {0.0f, 0.0f, 90.0f});
    }
    b.script("CarController", kCarScript);
}

} // namespace

SceneNode* makeTemplate(Scene& scene, const std::string& kind) {
    if (kind != "dog" && kind != "ball" && kind != "car") return nullptr;
    if (SceneNode* have = find(scene)) return have;
    auto model = std::make_unique<SceneNode>("StarterCharacter", NodeKind::Model);
    SceneNode* rig = scene.insert(std::move(model), scene.serviceFolder("StarterPlayer", true));
    Builder b{rig};
    if (kind == "dog") dog(b);
    else if (kind == "ball") ball(b);
    else car(b);
    // The dog walks like anyone; the other two have controllers of their own. All three bump
    // into things with a box that fits them, not a person's.
    AvatarRules& rules = scene.world().avatar;
    rules.ownController = kind != "dog";
    rules.collision = AvatarRules::Shape::FitBody;
    scene.markDirty();
    return rig;
}

} // namespace StarterCharacter
