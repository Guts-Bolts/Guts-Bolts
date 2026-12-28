#include "GameTemplates.h"
#include "LevelGen.h"
#include "Premades.h"
#include "../renderer/MeshLibrary.h"
#include "../scene/Scene.h"
#include "../scene/SceneNode.h"

#include <cmath>
#include <memory>
#include <string>

namespace GameTemplates {
namespace {

constexpr PrimitiveType Cube = PrimitiveType::Cube;

SceneNode* part(Scene& scene, SceneNode* parent, const char* name, PrimitiveType shape, glm::vec3 pos, glm::vec3 size,
                glm::vec3 color, Material mat = Material::Plastic) {
    SceneNode* n = scene.addNode(name, shape, MeshLibrary::get(shape));
    n->transform.position = pos;
    n->transform.scale = size;
    n->color = color;
    n->material = mat;
    if (parent) scene.reparent(n, parent);
    return n;
}
SceneNode* model(Scene& scene, const char* name, SceneNode* parent = nullptr) {
    return scene.insert(std::make_unique<SceneNode>(name, NodeKind::Model), parent);
}
void script(Scene& scene, SceneNode* parent, const char* name, const char* source) {
    auto s = std::make_unique<SceneNode>(name, NodeKind::Script);
    s->source = source;
    scene.insert(std::move(s), parent);
}
void clearStart(Scene& scene) {   // the default scene's sample cube and welcome script go
    for (const char* name : {"Cube", "WelcomeScript"})
        if (SceneNode* n = scene.root()->findChild(name)) scene.removeNode(n);
}
void title(Scene& scene, const char* t, const char* d) {
    scene.info().title = t;
    scene.info().description = d;
}

// Everyone gets a leaderstats folder with these numbers (0 to start).
std::string leaderstatsScript(const char* stats) {
    return std::string(R"(-- Gives every player the numbers on the leaderboard (top right while playing).
local Players = game:GetService("Players")
local STATS = { )") + stats + R"( }

local function setUp(player)
    if player:FindFirstChild("leaderstats") then return end
    local folder = Instance.new("Folder")
    folder.Name = "leaderstats"
    for _, name in ipairs(STATS) do
        local value = Instance.new("IntValue")
        value.Name = name
        value.Value = 0
        value.Parent = folder
    end
    folder.Parent = player
end

Players.PlayerAdded:Connect(setUp)
for _, player in ipairs(Players:GetPlayers()) do setUp(player) end
)";
}

// ------------------------------------------------------------------ Obby
void obby(Scene& scene) {
    LevelGen::Settings s;
    s.style = LevelGen::Style::Obby;
    s.count = 14;
    s.coins = true;
    LevelGen::Level level;
    for (uint32_t seed = 7; seed < 40; ++seed) {   // the first one that passes its own checks
        s.seed = seed;
        level = LevelGen::make(s);
        if (LevelGen::check(level)) break;
    }
    // The course starts just past the spawn.
    const glm::vec3 at = glm::vec3(0.0f, 0.0f, -6.0f) - level.spawn;
    LevelGen::build(scene, level, at, "Obby");
    if (SceneNode* spawn = scene.root()->findChild("SpawnLocation")) {
        spawn->transform.position = at + level.spawn + glm::vec3(0.0f, 0.1f, 4.0f);
        spawn->transform.scale = {6.0f, 0.4f, 6.0f};
    }
    script(scene, nullptr, "ObbyStages", leaderstatsScript(R"("Stage")").c_str());
    script(scene, nullptr, "StageCounter", R"(-- Every Checkpoint you touch moves your Stage up on the leaderboard.
local Players = game:GetService("Players")
local stage = 0
for _, d in ipairs(workspace:GetDescendants()) do
    if d.Name == "Checkpoint" then
        stage = stage + 1
        local number = stage
        d.Touched:Connect(function(hit)
            local player = Players:GetPlayerFromCharacter(hit.Parent)
            local stats = player and player:FindFirstChild("leaderstats")
            if stats and stats.Stage.Value < number then stats.Stage.Value = number end
        end)
    end
end
)");
    title(scene, "My Obby", "Jump from platform to platform. Checkpoints save your spot, and red bricks send you back!");
}

// ------------------------------------------------------------------ Tycoon
const char* kTycoon = R"(-- Tycoon: touch the green gate to claim it. The droppers drop ore onto the belt;
-- the collector at the end turns ore into Cash. Step on the buttons to buy more droppers.
local Players = game:GetService("Players")
local tycoon = script.Parent
local owner = nil

local function cashOf(player)
    local stats = player and player:FindFirstChild("leaderstats")
    return stats and stats:FindFirstChild("Cash")
end

tycoon.ClaimGate.Touched:Connect(function(hit)
    if owner then return end
    local player = Players:GetPlayerFromCharacter(hit.Parent)
    if not player then return end
    owner = player
    tycoon.ClaimGate.Transparency = 0.8
    tycoon.ClaimGate.CanCollide = false
    tycoon.Owner.Value = player.Name
    print(player.Name .. " owns the tycoon now!")
end)

-- Ore rolls down the belt (the belt pushes it along) into the collector.
tycoon.Collector.Touched:Connect(function(hit)
    local value = hit:GetAttribute("OreValue")
    if not value then return end
    hit:Destroy()
    local cash = cashOf(owner)
    if cash then cash.Value = cash.Value + value end
end)

local function drop(dropper)
    local ore = Instance.new("Part")
    ore.Name = "Ore"
    ore.Size = Vector3.new(0.7, 0.7, 0.7)
    ore.Position = dropper.Position - Vector3.new(0, 1.2, 0)
    ore.Color = dropper:GetAttribute("OreColor") or Color3.new(0.6, 0.6, 0.6)
    ore.Anchored = false
    ore:SetAttribute("OreValue", dropper:GetAttribute("OreValue") or 1)
    ore.Parent = workspace
    game:GetService("Debris"):AddItem(ore, 30)
end

-- Every dropper that's been bought drops one ore every 2 seconds (while someone owns the tycoon).
task.spawn(function()
    while true do
        task.wait(2)
        if owner then
            for _, d in ipairs(tycoon.Droppers:GetChildren()) do
                if d:GetAttribute("Bought") then drop(d) end
            end
        end
    end
end)

-- Buy buttons: step on one with enough Cash to switch on its dropper.
for _, button in ipairs(tycoon.Buttons:GetChildren()) do
    button.Touched:Connect(function(hit)
        local player = Players:GetPlayerFromCharacter(hit.Parent)
        if not player or player ~= owner or button:GetAttribute("Sold") then return end
        local cash, price = cashOf(player), button:GetAttribute("Price") or 0
        if not cash or cash.Value < price then return end
        cash.Value = cash.Value - price
        button:SetAttribute("Sold", true)
        button.Transparency = 1
        button.CanCollide = false
        local dropper = tycoon.Droppers:FindFirstChild(button:GetAttribute("Dropper"))
        if dropper then
            dropper:SetAttribute("Bought", true)
            dropper.Transparency = 0
        end
    end)
end
)";

void attr(SceneNode* n, const char* name, double v) { Attribute a; a.name = name; a.type = Attribute::Number; a.n = v; n->attributes.push_back(a); }
void attr(SceneNode* n, const char* name, bool v) { Attribute a; a.name = name; a.type = Attribute::Bool; a.b = v; n->attributes.push_back(a); }
void attr(SceneNode* n, const char* name, const char* v) { Attribute a; a.name = name; a.type = Attribute::String; a.s = v; n->attributes.push_back(a); }
void attrColor(SceneNode* n, const char* name, glm::vec3 c) { Attribute a; a.name = name; a.type = Attribute::Color3; a.v = c; n->attributes.push_back(a); }

void tycoon(Scene& scene) {
    SceneNode* t = model(scene, "Tycoon");
    const glm::vec3 o(0.0f, 0.0f, -14.0f);
    part(scene, t, "Plot", Cube, o + glm::vec3(0, 0.1f, 0), {24, 0.2f, 20}, {0.55f, 0.55f, 0.6f}, Material::Concrete);
    SceneNode* gate = part(scene, t, "ClaimGate", Cube, o + glm::vec3(0, 2.0f, 10.0f), {6, 4, 0.4f}, {0.2f, 0.85f, 0.3f}, Material::Neon);
    gate->transparency = 0.3f;
    // Who owns it (a StringValue, so other scripts and signs can read it).
    {
        auto v = std::make_unique<SceneNode>("Owner", NodeKind::Value);
        v->value.type = Attribute::String;
        scene.insert(std::move(v), t);
    }
    // The belt: a long strip that pushes what lands on it towards the collector.
    part(scene, t, "Conveyor", Cube, o + glm::vec3(0, 0.6f, -2.0f), {16, 0.6f, 3}, {0.15f, 0.15f, 0.17f}, Material::Metal);
    // (an invisible wind zone just above the belt does the pushing: see Premades' Wind Zone)
    SceneNode* push = part(scene, t, "BeltPush", Cube, o + glm::vec3(0, 1.6f, -2.0f), {16, 1.4f, 3}, {0.3f, 0.6f, 1.0f});
    push->transparency = 1.0f;
    push->canCollide = false;
    push->tags.push_back("ForceZone");
    attr(push, "Mode", "Wind");
    push->attributes.push_back([] { Attribute a; a.name = "Direction"; a.type = Attribute::Vector3; a.v = {1, 0, 0}; return a; }());
    attr(push, "Strength", 80.0);    // (strong enough to beat the belt's friction: friction grows with gravity)
    part(scene, t, "BeltRailBack", Cube, o + glm::vec3(0, 1.1f, -3.6f), {16, 0.6f, 0.2f}, {0.85f, 0.7f, 0.1f}, Material::Metal);
    part(scene, t, "BeltRailFront", Cube, o + glm::vec3(0, 1.1f, -0.4f), {16, 0.6f, 0.2f}, {0.85f, 0.7f, 0.1f}, Material::Metal);
    SceneNode* collector = part(scene, t, "Collector", Cube, o + glm::vec3(9.0f, 0.9f, -2.0f), {2, 1.2f, 3.4f}, {0.1f, 0.6f, 1.0f}, Material::Neon);
    (void)collector;
    // Droppers above the belt: the first one is free, the others are bought with Cash.
    SceneNode* droppers = model(scene, "Droppers", t);
    SceneNode* buttons = model(scene, "Buttons", t);
    struct D { const char* name; float x; double value; double price; glm::vec3 color; };
    const D ds[] = {{"Dropper1", -6.0f, 1, 0, {0.6f, 0.6f, 0.6f}}, {"Dropper2", -2.0f, 3, 25, {0.85f, 0.55f, 0.2f}},
                    {"Dropper3", 2.0f, 8, 100, {0.95f, 0.85f, 0.2f}}};
    for (int i = 0; i < 3; ++i) {
        const D& d = ds[i];
        SceneNode* dr = part(scene, droppers, d.name, Cube, o + glm::vec3(d.x, 4.0f, -2.0f), {1.6f, 1.6f, 1.6f}, {0.3f, 0.3f, 0.35f}, Material::Metal);
        attr(dr, "OreValue", d.value);
        attrColor(dr, "OreColor", d.color);
        attr(dr, "Bought", i == 0);
        if (i > 0) {
            dr->transparency = 0.7f;
            SceneNode* b = part(scene, buttons, (std::string("Buy") + d.name).c_str(), Cube, o + glm::vec3(d.x, 0.3f, 4.0f), {2.5f, 0.2f, 2.5f},
                                {0.2f, 0.85f, 0.3f}, Material::Neon);
            attr(b, "Price", d.price);
            attr(b, "Dropper", d.name);
        }
    }
    script(scene, t, "TycoonScript", kTycoon);
    script(scene, nullptr, "Cash", leaderstatsScript(R"("Cash")").c_str());
    title(scene, "My Tycoon", "Claim the tycoon, collect Cash from your droppers and buy more of them!");
}

// ------------------------------------------------------------------ Sword fight
void swordFight(Scene& scene) {
    SceneNode* arena = model(scene, "Arena");
    part(scene, arena, "Floor", Cube, {0, 0.05f, 0}, {40, 0.1f, 40}, {0.45f, 0.4f, 0.35f}, Material::Brick);
    for (int i = 0; i < 4; ++i) {   // walls around it
        const float a = i * 1.5707963f;
        const glm::vec3 c(std::sin(a) * 20.5f, 3.0f, std::cos(a) * 20.5f);
        part(scene, arena, "Wall", Cube, c, i % 2 ? glm::vec3(1, 6, 42) : glm::vec3(42, 6, 1), {0.5f, 0.48f, 0.45f}, Material::Brick);
    }
    // Cover to fight around, and spawns in the corners.
    part(scene, arena, "Pillar", Cube, {-6, 2.5f, -6}, {2, 5, 2}, {0.6f, 0.58f, 0.55f}, Material::Concrete);
    part(scene, arena, "Pillar", Cube, {6, 2.5f, 6}, {2, 5, 2}, {0.6f, 0.58f, 0.55f}, Material::Concrete);
    part(scene, arena, "Platform", Cube, {0, 2.0f, 0}, {6, 0.5f, 6}, {0.35f, 0.35f, 0.4f}, Material::Metal);
    if (SceneNode* spawn = scene.root()->findChild("SpawnLocation")) scene.removeNode(spawn);
    for (int i = 0; i < 4; ++i) {
        const glm::vec3 c((i & 1) ? 15.0f : -15.0f, 0.2f, (i & 2) ? 15.0f : -15.0f);
        part(scene, arena, "SpawnLocation", Cube, c, {4, 0.2f, 4}, {0.55f, 0.57f, 0.6f});
    }
    buildPremade(scene, Premade::GearSword, {0, 3, 0});   // everyone gets a sword (it's in the StarterPack)
    script(scene, nullptr, "Scores", leaderstatsScript(R"("Wipeouts")").c_str());
    script(scene, nullptr, "CountWipeouts", R"(-- Each time someone is knocked out, their Wipeouts go up by one.
local Players = game:GetService("Players")
local function watch(player)
    player.CharacterAdded:Connect(function(character)
        local humanoid = character:WaitForChild("Humanoid")
        humanoid.Died:Connect(function()
            local stats = player:FindFirstChild("leaderstats")
            if stats then stats.Wipeouts.Value = stats.Wipeouts.Value + 1 end
        end)
    end)
end
Players.PlayerAdded:Connect(watch)
for _, player in ipairs(Players:GetPlayers()) do watch(player) end
)");
    if (SceneNode* base = scene.root()->findChild("Baseplate")) base->color = {0.3f, 0.3f, 0.32f};
    title(scene, "Sword Fight", "Everyone gets a classic sword. Last one standing wins!");
}

// ------------------------------------------------------------------ Racing
void racing(Scene& scene) {
    if (SceneNode* base = scene.root()->findChild("Baseplate")) base->transform.scale = {220, 1, 220};
    SceneNode* track = model(scene, "Track");
    // An oval of road pieces.
    const int pieces = 32;
    const float rx = 70.0f, rz = 40.0f;
    for (int i = 0; i < pieces; ++i) {
        const float a0 = 6.2831853f * i / pieces, a1 = 6.2831853f * (i + 1) / pieces;
        const glm::vec3 p0(std::cos(a0) * rx, 0.05f, std::sin(a0) * rz), p1(std::cos(a1) * rx, 0.05f, std::sin(a1) * rz);
        const glm::vec3 mid = (p0 + p1) * 0.5f, d = p1 - p0;
        SceneNode* road = part(scene, track, "Road", Cube, mid, {14.0f, 0.1f, glm::length(d) + 1.5f}, {0.2f, 0.2f, 0.22f}, Material::Concrete);
        road->transform.rotation.y = glm::degrees(std::atan2(d.x, d.z));
    }
    // The start / finish line (you drive through it) and a halfway gate (so laps must go all the way round).
    SceneNode* finish = part(scene, track, "FinishLine", Cube, {rx, 3.0f, 0}, {14, 6, 1}, {1, 1, 1}, Material::Neon);
    finish->transparency = 0.6f;
    finish->canCollide = false;
    SceneNode* half = part(scene, track, "Halfway", Cube, {-rx, 3.0f, 0}, {14, 6, 1}, {1, 0.8f, 0.2f}, Material::Neon);
    half->transparency = 0.85f;
    half->canCollide = false;
    if (SceneNode* spawn = scene.root()->findChild("SpawnLocation")) spawn->transform.position = {rx + 12.0f, 0.1f, -8.0f};
    for (int i = 0; i < 3; ++i) buildPremade(scene, Premade::Car, {rx - 4.0f + i * 4.0f, 0.0f, -8.0f});
    script(scene, nullptr, "Laps", leaderstatsScript(R"("Laps", "BestSeconds")").c_str());
    script(scene, nullptr, "LapTimer", R"(-- Drive through the halfway gate, then the finish line: that's a lap. Your fastest
-- lap (in seconds) shows on the leaderboard as BestSeconds.
local Players = game:GetService("Players")
local track = workspace.Track
local started, halfway = {}, {}

local function whoTouched(hit)
    local model = hit.Parent
    while model and model ~= workspace do
        local player = Players:GetPlayerFromCharacter(model)
        if player then return player end
        model = model.Parent
    end
    return nil
end

track.Halfway.Touched:Connect(function(hit)
    local player = whoTouched(hit)
    if player and started[player] then halfway[player] = true end
end)

track.FinishLine.Touched:Connect(function(hit)
    local player = whoTouched(hit)
    if not player then return end
    local now = os.clock()
    if started[player] and halfway[player] then
        local seconds = math.floor(now - started[player])
        local stats = player:FindFirstChild("leaderstats")
        if stats then
            stats.Laps.Value = stats.Laps.Value + 1
            if stats.BestSeconds.Value == 0 or seconds < stats.BestSeconds.Value then stats.BestSeconds.Value = seconds end
        end
    end
    if not started[player] or halfway[player] then
        started[player] = now
        halfway[player] = false
    end
end)
)");
    title(scene, "Racing", "Hop in a car and race around the track. Your best lap time shows on the leaderboard.");
}

// Natural disaster survival: an island with a few houses (their walls are Breakable).
// Every round the server picks a disaster from the Disasters service; whoever is still
// alive at the end gets a point.
const char* kDisasterRounds = R"(-- Natural Disaster Survival: every round a disaster hits the island. Stay alive to
-- score a point on the leaderboard. Change the numbers, or add your own disasters
-- to the DISASTERS list (each is a function that starts one; see the Disasters help).
local Players = game:GetService("Players")
local Disasters = game:GetService("Disasters")
local ROUND_SECONDS = 30
local BREAK_SECONDS = 10
local island = workspace.Island

local function randomSpot()
    return Vector3.new(math.random(-60, 60), 0, math.random(-60, 60))
end
local function randomPlayer()
    local list = Players:GetPlayers()
    if #list == 0 then return nil end
    return list[math.random(1, #list)]
end

local DISASTERS = {
    {"A tornado is coming! Get away from it!", function()
        local t = Disasters:Tornado(Vector3.new(-90, 0, math.random(-40, 40)), {
            Strength = 3, Duration = ROUND_SECONDS, ThrowAfter = 2, ExplodeOnImpact = true })
        t.Velocity = Vector3.new(7, 0, 0)       -- it crosses the island
        local target = randomPlayer()
        if target then t:Follow(target) t.FollowSpeed = 6 end
        return t
    end},
    {"Lightning storm! Don't stand still!", function()
        task.spawn(function()
            for strike = 1, math.floor((ROUND_SECONDS - 2) / 1.2) do
                task.wait(1.2)
                local victim = randomPlayer()
                if victim and math.random() < 0.35 then
                    Disasters:Lightning(victim, { Damage = 60 })
                else
                    Disasters:Lightning(randomSpot(), { Radius = 8 })
                end
            end
        end)
    end},
    {"TSUNAMI! Get to high ground!", function()
        return Disasters:Tsunami(Vector3.new(0, 0, -150), Vector3.new(0, 0, 1), {
            Height = 16, Width = 260, Speed = 22, Distance = 320, Damage = 20 })
    end},
    {"Earthquake! Watch your footing!", function()
        return Disasters:Earthquake(7.6, { Duration = ROUND_SECONDS - 5, Ragdoll = true, Damage = 3 })
    end},
}

-- The leaderboard: Survived (rounds you lived through).
Players.PlayerAdded:Connect(function(player)
    local stats = Instance.new("Folder")
    stats.Name = "leaderstats"
    stats.Parent = player
    local survived = Instance.new("IntValue")
    survived.Name = "Survived"
    survived.Parent = stats
end)

Disasters.Exploded:Connect(function(disaster, character, player)
    if player then Gui.Message(player.Name .. " went flying and exploded!", 3) end
end)

while true do
    Gui.Message("Next disaster in " .. BREAK_SECONDS .. " seconds...", BREAK_SECONDS)
    task.wait(BREAK_SECONDS)
    local pick = DISASTERS[math.random(1, #DISASTERS)]
    -- Who is in this round (alive right now).
    local playing = {}
    for _, player in ipairs(Players:GetPlayers()) do
        local humanoid = player.Character and player.Character:FindFirstChild("Humanoid")
        if humanoid and humanoid.Health > 0 then playing[player] = humanoid end
    end
    Gui.Message(pick[1], 4)
    pick[2]()
    task.wait(ROUND_SECONDS)
    Disasters:StopAll()
    -- A point for everyone who made it.
    local names = {}
    for player, humanoid in pairs(playing) do
        if player.Parent and humanoid.Health > 0 then
            local stats = player:FindFirstChild("leaderstats")
            if stats then stats.Survived.Value = stats.Survived.Value + 1 end
            table.insert(names, player.Name)
        end
    end
    Gui.Message(#names > 0 and ("Survivors: " .. table.concat(names, ", ")) or "Nobody survived!", 5)
    task.wait(5)
    for _, player in ipairs(Players:GetPlayers()) do player:LoadCharacter() end
end
)";

void house(Scene& scene, SceneNode* parent, glm::vec3 at, glm::vec3 color) {
    SceneNode* m = model(scene, "House", parent);
    auto wall = [&](glm::vec3 pos, glm::vec3 size, glm::vec3 c, Material mat) {
        SceneNode* w = part(scene, m, "Wall", Cube, at + pos, size, c, mat);
        w->anchored = true;
        Attribute b; b.name = "Breakable"; b.type = Attribute::Bool; b.b = true;
        w->attributes.push_back(b);
    };
    wall({0, 0.1f, 0}, {14, 0.2f, 12}, {0.55f, 0.45f, 0.35f}, Material::Wood);
    wall({0, 4, -6}, {14, 8, 0.6f}, color, Material::Brick);
    wall({-7, 4, 0}, {0.6f, 8, 12}, color, Material::Brick);
    wall({7, 4, 0}, {0.6f, 8, 12}, color, Material::Brick);
    wall({-4.5f, 4, 6}, {5, 8, 0.6f}, color, Material::Brick);
    wall({4.5f, 4, 6}, {5, 8, 0.6f}, color, Material::Brick);
    wall({0, 6.5f, 6}, {4, 3, 0.6f}, color, Material::Brick);
    wall({0, 8.3f, 0}, {15, 0.6f, 13}, {0.35f, 0.2f, 0.18f}, Material::Wood);
}

void disasterSurvival(Scene& scene) {
    if (SceneNode* base = scene.root()->findChild("Baseplate")) scene.removeNode(base);
    SceneNode* island = model(scene, "Island");
    SceneNode* ground = part(scene, island, "Ground", Cube, {0, -1, 0}, {180, 2, 180}, {0.36f, 0.6f, 0.28f}, Material::Grass);
    ground->anchored = true;
    SceneNode* beach = part(scene, island, "Beach", Cube, {0, -1.6f, 0}, {220, 2, 220}, {0.86f, 0.8f, 0.6f}, Material::Sand);
    beach->anchored = true;
    SceneNode* sea = part(scene, island, "Water", Cube, {0, -3.0f, 0}, {900, 3, 900}, {0.15f, 0.42f, 0.62f}, Material::Glass);
    sea->anchored = true;
    sea->canCollide = false;
    sea->transparency = 0.35f;
    house(scene, island, {-30, 0, -20}, {0.8f, 0.78f, 0.72f});
    house(scene, island, {25, 0, -30}, {0.75f, 0.55f, 0.45f});
    house(scene, island, {30, 0, 25}, {0.7f, 0.75f, 0.8f});
    // A hill to run up when the water comes.
    SceneNode* hill = part(scene, island, "Hill", Cube, {-35, 3, 40}, {30, 8, 30}, {0.4f, 0.55f, 0.3f}, Material::Grass);
    hill->anchored = true;
    SceneNode* ramp = part(scene, island, "HillRamp", Cube, {-35, 3, 18}, {12, 1, 22}, {0.45f, 0.4f, 0.3f}, Material::Wood);
    ramp->transform.rotation = {-20, 0, 0};
    ramp->anchored = true;
    // Loose crates for the tornado to throw around.
    for (int i = 0; i < 6; ++i) {
        SceneNode* c = part(scene, island, "Crate", Cube, {-10.0f + 4.0f * i, 1, 10.0f + (i % 2) * 3.0f}, {2, 2, 2}, {0.6f, 0.45f, 0.25f}, Material::Wood);
        c->anchored = false;
    }
    if (SceneNode* spawn = scene.root()->findChild("SpawnLocation")) {
        spawn->transform.position = {0, 0.1f, 0};
    }
    script(scene, nullptr, "DisasterRounds", kDisasterRounds);
    scene.environment().clockTime = 16.0f;
    title(scene, "Natural Disaster Survival", "Every round a tornado, lightning storm, tsunami or earthquake hits the island. Survive to score!");
}


// ------------------------------------------------------------------ Shooter
// Red against Blue in a walled arena with cover. Everyone gets the ready-made Blaster, and
// knocking someone out adds one to your Eliminations.
const char* kShooterScores = R"(-- Shooter scores: Eliminations go up when your shot knocks someone out,
-- Deaths go up when you get knocked out. (The Blaster tells this script who hit who.)
local Players = game:GetService("Players")

local function watch(player)
    player.CharacterAdded:Connect(function(character)
        local humanoid = character:WaitForChild("Humanoid")
        humanoid.Died:Connect(function()
            local stats = player:FindFirstChild("leaderstats")
            if stats then stats.Deaths.Value = stats.Deaths.Value + 1 end
            -- Who hit them last? The Blaster writes their name on the Humanoid.
            local hitBy = Players:FindFirstChild(humanoid:GetAttribute("LastHitBy") or "")
            local theirStats = hitBy and hitBy:FindFirstChild("leaderstats")
            if theirStats and hitBy ~= player then
                theirStats.Eliminations.Value = theirStats.Eliminations.Value + 1
            end
        end)
    end)
end
Players.PlayerAdded:Connect(watch)
for _, player in ipairs(Players:GetPlayers()) do watch(player) end
)";

// The one line added to the template's Blaster so the scores script knows who hit who.
constexpr const char* kBlasterDamageLine = "victim:TakeDamage(";
constexpr const char* kBlasterTagLine = "victim:SetAttribute(\"LastHitBy\", player.Name)  -- for the Eliminations score\n            ";

void team(Scene& scene, const char* name, glm::vec3 color) {
    SceneNode* folder = scene.serviceFolder("Teams", true);
    auto t = std::make_unique<SceneNode>(name, NodeKind::Model);
    Attribute cls; cls.name = "RobloxClass"; cls.type = Attribute::String; cls.s = "Team";
    Attribute col; col.name = "TeamColor"; col.type = Attribute::Color3; col.v = color;
    Attribute aa; aa.name = "AutoAssignable"; aa.type = Attribute::Bool; aa.b = true;
    t->attributes = {cls, col, aa};
    scene.insert(std::move(t), folder);
}

void shooter(Scene& scene) {
    const glm::vec3 red(0.85f, 0.15f, 0.15f), blue(0.15f, 0.35f, 0.9f);
    if (SceneNode* base = scene.root()->findChild("Baseplate")) base->color = {0.32f, 0.33f, 0.35f};
    SceneNode* arena = model(scene, "Arena");
    part(scene, arena, "Floor", Cube, {0, 0.05f, 0}, {70, 0.1f, 50}, {0.42f, 0.42f, 0.44f}, Material::Concrete);
    for (int i = 0; i < 4; ++i) {   // walls around it
        const bool side = i % 2;
        const float sign = i < 2 ? 1.0f : -1.0f;
        const glm::vec3 c = side ? glm::vec3(sign * 35.5f, 3.5f, 0) : glm::vec3(0, 3.5f, sign * 25.5f);
        part(scene, arena, "Wall", Cube, c, side ? glm::vec3(1, 7, 52) : glm::vec3(72, 7, 1), {0.5f, 0.5f, 0.53f}, Material::Concrete);
    }
    // Cover: crates and low walls, the same on both halves so neither team has it easier.
    SceneNode* cover = model(scene, "Cover", arena);
    for (float sign : {-1.0f, 1.0f}) {
        part(scene, cover, "Crate", Cube, {sign * 18, 1.5f, -8}, {3, 3, 3}, {0.6f, 0.45f, 0.25f}, Material::Wood);
        part(scene, cover, "Crate", Cube, {sign * 18, 1.5f, 8}, {3, 3, 3}, {0.6f, 0.45f, 0.25f}, Material::Wood);
        part(scene, cover, "LowWall", Cube, {sign * 10, 1.0f, 0}, {1, 2, 10}, {0.55f, 0.55f, 0.58f}, Material::Brick);
        part(scene, cover, "LowWall", Cube, {sign * 6, 1.0f, sign * 15}, {8, 2, 1}, {0.55f, 0.55f, 0.58f}, Material::Brick);
    }
    // A tower in the middle: high ground worth fighting for.
    part(scene, cover, "Tower", Cube, {0, 2.0f, 0}, {6, 4, 6}, {0.62f, 0.62f, 0.64f}, Material::Concrete);
    SceneNode* ramp = part(scene, cover, "TowerRamp", Cube, {0, 2.0f, 7.0f}, {3, 0.5f, 9}, {0.55f, 0.45f, 0.35f}, Material::Wood);
    ramp->transform.rotation = {27, 0, 0};

    // Teams and their spawns at each end (the default spawn would mix the teams up).
    if (SceneNode* spawn = scene.root()->findChild("SpawnLocation")) scene.removeNode(spawn);
    team(scene, "Red", red);
    team(scene, "Blue", blue);
    for (int i = 0; i < 2; ++i) {
        const glm::vec3 color = i ? blue : red;
        SceneNode* s = part(scene, arena, "SpawnLocation", Cube, {i ? 30.0f : -30.0f, 0.2f, 0}, {5, 0.4f, 8}, color);
        s->teamColor = color;
        s->spawnNeutral = false;
    }

    // Everyone starts with the Blaster. Tag who hit who for the scores.
    buildPremade(scene, Premade::GearBlaster, {0, 6, 0});
    scene.forEach([](SceneNode* n) {
        if (!n->isScript() || n->source.find("Blaster (server half)") == std::string::npos) return;
        const size_t at = n->source.find(kBlasterDamageLine);
        if (at != std::string::npos) n->source.insert(at, kBlasterTagLine);
    });
    script(scene, nullptr, "Scores", leaderstatsScript(R"("Eliminations", "Deaths")").c_str());
    script(scene, nullptr, "ShooterScores", kShooterScores);
    scene.environment().clockTime = 15.0f;
    title(scene, "Team Shooter", "Red against Blue! Grab your Blaster, use the cover and take the tower in the middle.");
}

} // namespace

const std::vector<Info>& list() {
    static const std::vector<Info> all = {
        {Kind::Obby, "Obby", "An obstacle course: jump across platforms, with checkpoints and a Stage counter",
         "The platforms are in the Obby model and the Checkpoints move your Stage up (the StageCounter script). Try first: drag platforms further apart to make it harder, or add a Kill Brick from Insert."},
        {Kind::Tycoon, "Tycoon", "Claim a plot, collect Cash from droppers on a belt and buy more droppers",
         "Everything is in the Tycoon model. TycoonScript does the claiming, the Cash and the buying. Try first: change a dropper's Price or Value in its Attributes (Properties panel)."},
        {Kind::SwordFight, "Sword Fight", "An arena where everyone gets a classic sword, with Wipeouts on the leaderboard",
         "The Sword is a Tool everyone starts with (In StarterPack is ticked). CountWipeouts counts knock-outs. Try first: open the Sword's script and change how much damage it does."},
        {Kind::Racing, "Racing", "An oval track with cars and a lap timer that keeps your best lap",
         "The road is in the Track model. LapTimer counts a lap when you drive through Halfway and then the FinishLine. Try first: drag road pieces to change the track's shape."},
        {Kind::DisasterSurvival, "Disaster Survival", "An island hit by a tornado, lightning, a tsunami or an earthquake every round; survivors score",
         "DisasterRounds picks a disaster each round and gives survivors a point. Try first: change how long a round lasts at the top of DisasterRounds."},
        {Kind::Shooter, "Shooter", "Red against Blue in an arena with cover; everyone gets a Blaster, with Eliminations on the leaderboard",
         "The Blaster is a Tool everyone starts with. Players join the team with fewer people and spawn on their team's colour. ShooterScores counts Eliminations and Deaths. Try first: change DAMAGE or MAG_SIZE at the top of the Blaster's script."},
    };
    return all;
}

void build(Scene& scene, Kind kind) {
    clearStart(scene);
    switch (kind) {
        case Kind::Obby: obby(scene); break;
        case Kind::Tycoon: tycoon(scene); break;
        case Kind::SwordFight: swordFight(scene); break;
        case Kind::Racing: racing(scene); break;
        case Kind::DisasterSurvival: disasterSurvival(scene); break;
        case Kind::Shooter: shooter(scene); break;
    }
}

} // namespace GameTemplates
