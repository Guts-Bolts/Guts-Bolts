#!/usr/bin/env python3
"""Builds the sample game games/Ball Bearing Bash.gbscene (run from the repository root):
    python3 tools/make_ball_bearing_bash.py

Ball Bearing Bash is a marble party game: every player rolls around as a steel ball
bearing. Between rounds everyone waits in the lobby and rolls onto a pad to vote for
the next mode: Gem Rush, Zombie Marbles, Marble Tag, King of the Hill or Last Marble
Rolling. Bots fill the game up so it's fun on your own too. Floating power-ups (Spring
Jump, Turbo, Big Bearing, Propeller) can be picked up and used once each.

All of the game is plain Lua inside the place (the BearingBash script and the
MarbleControls LocalScript), so a creator can open it in Studio and change anything.
The arenas are in Workspace > Maps (each round plays on one of them; the first is Sky
Arena), and Workspace > Hidden Maps keeps maps that aren't played, so new maps can be
built in Studio and just dropped in a folder.
It's an original game: its own arena, look and rules, nothing copied from another game.
"""
import json
import math
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent


class Builder:
    def __init__(self):
        self.next_id = 100

    def node(self, name, kind="Part", shape="Cube", pos=(0, 0, 0), size=(1, 1, 1), rot=(0, 0, 0),
             color=(0.64, 0.64, 0.66), material="Plastic", anchored=True, collide=True,
             transparency=0.0, children=(), **extra):
        self.next_id += 1
        n = {"id": self.next_id, "name": name, "kind": kind, "pos": list(pos), "rot": list(rot),
             "size": list(size)}
        if kind == "Part":
            n.update(shape=shape, color=list(color), material=material, anchored=anchored,
                     canCollide=collide, transparency=transparency, castShadow=True)
        n.update(extra)
        if children:
            n["children"] = list(children)
        return n

    def model(self, name, children, visible=True, attrs=None):
        n = self.node(name, kind="Model", children=children)
        if not visible:
            n["visible"] = False
        if attrs:
            n["attrs"] = attrs
        return n

    def script(self, source, name="Script", local=False):
        n = self.node(name, kind="Script", source=source, enabled=True)
        if local:
            n["local"] = True
        return n


def skin(b, picture, roughness=0.35):
    """A SurfaceAppearance: lays one of our tile pictures over the part."""
    sa = b.node("SurfaceAppearance", kind="SurfaceAppearance")
    sa["variant"] = {"base": "Plastic", "studsPerTile": 8, "roughness": roughness, "metalness": 0.0,
                     "colorMap": "Ball Bearing Bash/" + picture}
    return sa


def diamond():
    """A cut diamond (like a real "round brilliant"): flat table on top, a ring of star, kite and
    triangle facets sloping to the edge, and long facets meeting at the point underneath.
    Returns corners (in a 1 x 1 x 1 box) and faces (lists of corner numbers, seen from outside)."""
    table, top, crown, point, low = 0.56, 0.34, 0.79, -0.92, 0.24
    half = math.pi / 8
    # heights that keep each kite facet flat
    crown_y = top * (1 - crown * math.cos(half)) / (1 - table)
    low_y = point * (1 - low * math.cos(half))
    v = []

    def ring(n, r, y, start=0.0):
        first = len(v)
        for i in range(n):
            a = start + 2 * math.pi * i / n
            v.append((r * math.cos(a), y, r * math.sin(a)))
        return lambda i: first + i % n
    t, m = ring(8, table, top), ring(8, crown, crown_y, half)
    g, k = ring(16, 1.0, 0.0), ring(8, low, low_y, half)
    v.append((0, point, 0))
    tip = len(v) - 1
    f = [[t(i) for i in range(8)]]
    for i in range(8):
        f += [[t(i), t(i + 1), m(i)], [t(i), m(i), g(2 * i), m(i - 1)],
              [m(i), g(2 * i + 1), g(2 * i)], [m(i), g(2 * i + 2), g(2 * i + 1)],
              [g(2 * i), k(i), tip, k(i - 1)],
              [k(i), g(2 * i), g(2 * i + 1)], [k(i), g(2 * i + 1), g(2 * i + 2)]]
    # fit the box, and turn every face outwards
    mid, tall = (top + point) / 2, top - point
    v = [(x / 2, (y - mid) / tall, z / 2) for x, y, z in v]
    out = []
    for face in f:
        a, b, c = (v[i] for i in face[:3])
        u, w = [b[i] - a[i] for i in range(3)], [c[i] - a[i] for i in range(3)]
        n = (u[1] * w[2] - u[2] * w[1], u[2] * w[0] - u[0] * w[2], u[0] * w[1] - u[1] * w[0])
        centre = [sum(v[i][q] for i in face) / len(face) for q in range(3)]
        out.append(face if sum(n[q] * centre[q] for q in range(3)) > 0 else face[::-1])
    return [round(q, 4) for p in v for q in p], out


def gems(b):
    """The two gems of Gem Rush: diamonds in blue (1 point) and gold (5 points)."""
    v, f = diamond()

    def cut(color):
        """The diamond with each facet its own shade, from deep colour to nearly white, the way
        light bounces about inside a real one (each facet gets its own corners for that)."""
        kinds = (0.35, 0.75, 0.0, 0.5, -0.3, -0.5, 0.15)   # star, kite, 2 edge, long, 2 low edge facets
        verts, faces, colors = [], [], []
        for i, face in enumerate(f):
            if i == 0:
                shade = 0.6                                 # the flat table on top
            else:
                side, kind = divmod(i - 1, 7)
                shade = kinds[kind] + (0.18 if side % 2 else -0.12)
            shade = max(-0.45, min(0.6, shade * 0.75))
            c = [q + (1 - q) * shade if shade > 0 else q * (1 + shade) for q in color]
            faces.append([len(verts) // 3 + q for q in range(len(face))])
            for q in face:
                verts += v[q * 3:q * 3 + 3]
                colors += [round(x, 3) for x in c] + [1]
        return {"v": verts, "f": faces, "c": colors, "smooth": False}

    def gem(name, width, color):
        shine = b.node("SurfaceAppearance", kind="SurfaceAppearance")
        shine["variant"] = {"base": "Plastic", "studsPerTile": 8, "roughness": 0.04, "metalness": 0.3, "glow": 0.3}
        return b.node(name, shape="Mesh", size=(width, width * 0.63, width), color=(1, 1, 1), material="SmoothPlastic",
                      collide=False, mesh=cut(color), children=[shine])
    return b.model("Gems", [gem("Gem", 2.1, (0.0, 0.62, 0.95)), gem("GoldGem", 3.0, (1, 0.6, 0.04))])


def power_ups(b):
    """The four floating power-ups (each inside a glass bubble) and the propeller marble's rotor."""
    steel, orange, red = (0.75, 0.78, 0.84), (1, 0.6, 0.12), (1, 0.22, 0.16)
    blue, green = (0.3, 0.62, 1), (0.3, 0.9, 0.45)

    def part(name, shape, pos, size, color, rot=(0, 0, 0), material="Metal", transparency=0.0):
        return b.node(name, shape=shape, pos=pos, size=size, rot=rot, color=color, material=material,
                      collide=False, transparency=transparency)

    def bubble(color):
        return part("Bubble", "Sphere", (0, 0, 0), (2.9, 2.9, 2.9), color, material="Glass", transparency=0.78)

    def arrow(z, y, color):   # a chevron: two bars that meet at the top
        return [part("Chevron", "Cube", (sx * 0.32, y, z), (0.95, 0.26, 0.26), color, rot=(0, 0, -sx * 42),
                     material="Neon") for sx in (-1, 1)]

    # Spring Jump: a coil (tilted rings) with a plate on top.
    spring = [bubble(orange)]
    for i in range(5):
        spring.append(part("Coil", "Cylinder", (0, -0.72 + i * 0.27, 0), (1.05, 0.11, 1.05), steel,
                           rot=(0, 0, 13 if i % 2 else -13)))
    spring += [part("Base", "Cylinder", (0, -0.95, 0), (1.25, 0.16, 1.25), orange),
               part("Top", "Cylinder", (0, 0.68, 0), (1.25, 0.2, 1.25), orange)]
    # Turbo: three chevrons.
    turbo = [bubble(red)] + arrow(0, -0.55, red) + arrow(0, 0.0, (1, 0.55, 0.1)) + arrow(0, 0.55, (1, 0.85, 0.2))
    # Big Bearing: a big steel ball in a ring.
    big = [bubble(blue), part("Ball", "Sphere", (0, 0, 0), (1.45, 1.45, 1.45), steel),
           part("Ring", "Cylinder", (0, 0, 0), (2.1, 0.3, 2.1), blue, rot=(18, 0, 0))]

    def blades(scale):
        return [part("Hub", "Cylinder", (0, 0, 0), (0.3 * scale, 0.5 * scale, 0.3 * scale), steel),
                part("Blade", "Cube", (0, 0.2 * scale, 0), (2.2 * scale, 0.07 * scale, 0.32 * scale), green),
                part("Blade", "Cube", (0, 0.2 * scale, 0), (0.32 * scale, 0.07 * scale, 2.2 * scale), green)]
    propeller = [bubble(green)] + blades(1.0)
    return b.model("PowerUps", [b.model("Spring", spring), b.model("Turbo", turbo), b.model("Big", big),
                                b.model("Propeller", propeller), b.model("Rotor", blades(1.5))])


def attr_s(name, value):
    return {"n": name, "t": 2, "v": value}


# ---------------------------------------------------------------------------
# The game's rules (a Script: runs on the game server / host).
# ---------------------------------------------------------------------------
SERVER = r'''-- Ball Bearing Bash: everyone rolls around as a steel ball bearing.
-- Between rounds you wait in the lobby and roll onto a pad to vote for the next mode.
-- Bots fill the game up so there's always someone to bump into.
--
-- Change the numbers here to tune the game. Each mode is a table further down
-- (MODES): copy one to make your own.
local Players = game:GetService("Players")
local RunService = game:GetService("RunService")
local Input = game:GetService("ReplicatedStorage"):WaitForChild("MarbleInput")
local HudEvent = game:GetService("ReplicatedStorage"):WaitForChild("BashHud")   -- the screen (MarbleControls draws it)
local UsePower = game:GetService("ReplicatedStorage"):WaitForChild("UsePower")   -- a player pressed "use power-up"

local ROUND_SECONDS = 75
local LOBBY_SECONDS = 15
local BOTS_UP_TO = 6       -- bots fill the game up to this many marbles (0 = no bots)
local RADIUS = 1.25        -- marble size
local PUSH = 75            -- how fast you speed up on the ground (studs/s each second)
local AIR_PUSH = 28        -- ...and in the air
local TOP_SPEED = 36       -- your own rolling can't go faster than this (bumps can!)
local JUMP = 27            -- jump speed
local BUMPER_KICK = 48     -- how hard the pink bumpers throw you
local PAD_LAUNCH = 58      -- how high the green jump pads throw you
local SPRING_JUMP = 50     -- power-up: how high Spring Jump goes
local TURBO_KICK = 46      -- power-up: how much speed Turbo gives you at once
local BIG_SIZE = 2         -- power-up: how many times bigger Big Bearing makes you
local BIG_BASH = 44        -- ...and how hard you throw whoever you bump
local POWER_BACK = 8       -- seconds until a taken power-up comes back

local lobby = workspace.Lobby
local LOBBY = lobby.Floor.Position + Vector3.new(0, lobby.Floor.Size.Y / 2, 0)
local LOBBY_R = lobby.Floor.Size.X / 2 - 2

-- ------------------------------------------------------------------ maps
-- The maps are in the Maps folder (Workspace > Maps). Each round plays on one of them.
-- To make a new one: copy "Sky Arena", move it somewhere empty, change it however you like
-- and keep it in Maps. A map is a model with:
--   Floor     a round part (a Cylinder) to play on; its width is how big the arena is
--   Hill      a round part in the middle for King of the Hill (and HillZone, the glow on top)
--   Ramps, Bumpers, JumpPads   folders of those (any of them can be left out or empty)
-- Anything else in it (walls, rims, scenery) is just part of the map.
-- Maps you're still building, or keeping for later, go in "Hidden Maps": the game never
-- picks those and hides the whole folder while it's playing.
local Storage = game:GetService("ServerStorage")
local mapsFolder = workspace:WaitForChild("Maps")
local hiddenMaps = workspace:FindFirstChild("Hidden Maps")
if hiddenMaps then hiddenMaps.Parent = Storage end   -- (out of the way: not drawn, nothing to bump into)
local MAPS = {}
for _, map in ipairs(mapsFolder:GetChildren()) do
    local f = map:FindFirstChild("Floor")
    if f and f:IsA("BasePart") then table.insert(MAPS, map)
    else warn("Ball Bearing Bash: the map \"" .. map.Name .. "\" has no part called Floor, so it's left out") end
end
assert(#MAPS > 0, "Ball Bearing Bash needs a map with a Floor in Workspace > Maps")

local arena, CENTER, ARENA_R, HILL, HILL_TOP, HILL_R, zone
local layoutSpots   -- (the power-ups' places: further down)
local function useMap(map)
    -- Only the map being played is in the world; the others wait in ServerStorage.
    for _, other in ipairs(MAPS) do other.Parent = other == map and mapsFolder or Storage end
    arena = map
    local floor = map.Floor
    CENTER = floor.Position + Vector3.new(0, floor.Size.Y / 2, 0)   -- middle of the floor's top
    ARENA_R = math.min(floor.Size.X, floor.Size.Z) / 2
    HILL = map:FindFirstChild("Hill")
    if HILL then
        HILL_TOP = HILL.Position.Y + HILL.Size.Y / 2
        HILL_R = HILL.Size.X / 2
    else   -- (no hill: King of the Hill is a circle in the middle of the floor)
        HILL_TOP, HILL_R = CENTER.Y, math.min(10, ARENA_R / 3)
    end
    zone = map:FindFirstChild("HillZone")
    if layoutSpots then layoutSpots() end
end
-- The Bumpers / JumpPads / Ramps of the map being played (an empty list if it has none).
local function mapParts(name)
    local f = arena:FindFirstChild(name)
    return f and f:GetChildren() or {}
end
local lastMap = nil
local function pickMap()
    local map
    repeat map = MAPS[math.random(1, #MAPS)] until map ~= lastMap or #MAPS == 1
    lastMap = map
    return map
end
useMap(MAPS[1])

local folder = Instance.new("Folder")
folder.Name = "Marbles"
folder.Parent = workspace
local gemFolder = Instance.new("Folder")
gemFolder.Name = "Gems"
gemFolder.Parent = workspace
local powerFolder = Instance.new("Folder")
powerFolder.Name = "PowerUps"
powerFolder.Parent = workspace

-- Each marble gets one of these swirly glass looks (pictures in the "Ball Bearing Bash" folder
-- next to the game, made by tools/make_ball_bearing_bash_assets.py).
local ART = "Ball Bearing Bash/"
local DESIGNS = { "ruby", "ocean", "sunburst", "amethyst", "mint", "bubblegum", "galaxy", "lemon" }
local function sound(name, at, volume) Sounds.Play(ART .. name .. ".wav", at, volume) end
local BOT_NAMES = { "Bolt", "Nut", "Sprocket", "Rivet", "Piston", "Washer", "Gear", "Cog" }
local ZOMBIE = Color3.fromRGB(70, 200, 60)
local IT = Color3.fromRGB(240, 40, 40)

local marbles = {}     -- every marble: { part, name, player, bot, move, jump, score, ... }
local phase = "lobby"  -- "lobby" or "round"
local mode = nil       -- the mode being played
local roundLeft = 0

-- ------------------------------------------------------------------ what's on everyone's screen
-- The server only sends what to show; each player's MarbleControls script draws it.
-- (notice: a line in the feed, or a big banner with a smaller line under it)
local hud = { phase = "lobby", mode = "", accent = Color3.fromRGB(255, 70, 70), time = 0, status = "", votes = {} }
local function notice(text, sub, big)
    HudEvent:FireAllClients("notice", text, sub or "", big == true)
end
local function banner(text, sub) notice(text, sub, true) end
local function status(text) hud.status = text or "" end

-- ------------------------------------------------------------------ helpers
local function flat(v) return Vector3.new(v.X, 0, v.Z) end
local function randomSpot(center, r)
    local a, d = math.random() * math.pi * 2, math.sqrt(math.random()) * r
    return center + Vector3.new(math.cos(a) * d, 0, math.sin(a) * d)
end
local function arenaSpot()
    -- Somewhere on the floor, not on the hill.
    local a, d = math.random() * math.pi * 2, HILL_R + 4 + math.random() * (ARENA_R - HILL_R - 10)
    return CENTER + Vector3.new(math.cos(a) * d, RADIUS + 0.5, math.sin(a) * d)
end
local function alive(m) return m.part and m.part.Parent ~= nil end
local function list()
    local out = {}
    for _, m in pairs(marbles) do if alive(m) then table.insert(out, m) end end
    return out
end
local function inGame(m) return not m.out end

local function stats(player)
    local s = player:FindFirstChild("leaderstats")
    if not s then
        s = Instance.new("Folder")
        s.Name = "leaderstats"
        local wins = Instance.new("IntValue")
        wins.Name = "Wins"
        wins.Parent = s
        local score = Instance.new("IntValue")
        score.Name = "Score"
        score.Parent = s
        s.Parent = player
    end
    return s
end
local function setScore(m, value)
    m.score = value
    if m.player then stats(m.player).Score.Value = math.floor(value) end
end

-- A marble's look: its own design, or the zombie / IT one while it has that role.
local function paint(m, design)
    local sa = m.part:FindFirstChildOfClass("SurfaceAppearance")
    if sa then sa.ColorMap = ART .. "marble_" .. (design or m.design) .. ".png" end
end

-- ------------------------------------------------------------------ power-ups
-- Roll through one to pick it up (you can hold one), then use it when you like.
-- Their models are in ReplicatedStorage.PowerUps. seconds: how long it lasts (nil: it's all at once).
local POWERS = {
    Spring = { name = "Spring Jump" },
    Turbo = { name = "Turbo", seconds = 1.5 },
    Big = { name = "Big Bearing", seconds = 8 },
    Propeller = { name = "Propeller", seconds = 7 },
}
local POWER_ORDER = { "Spring", "Turbo", "Big", "Propeller" }
local spots = {}   -- where they float: four near the hill, four out by the edge
for i = 0, 3 do
    for _, at in ipairs({ { 45, 21 }, { 67, 39 } }) do table.insert(spots, { angle = math.rad(at[1] + 90 * i), d = at[2], wait = 0 }) end
end
function layoutSpots()
    -- (the same places on any map, spread out to fit its size: Sky Arena's floor reaches 48 studs out from the middle)
    for _, s in ipairs(spots) do
        local d = s.d * ARENA_R / 48
        s.at = CENTER + Vector3.new(math.cos(s.angle) * d, 1.9, math.sin(s.angle) * d)
    end
end
layoutSpots()

local function setSize(m, r)
    if m.r == r or not alive(m) then return end
    local up = r - m.r
    m.r = r
    m.part.Size = Vector3.new(r * 2, r * 2, r * 2)
    if up > 0 then m.part.CFrame = m.part.CFrame + Vector3.new(0, up, 0) end   -- (don't grow into the floor)
end
local function endPower(m)
    if m.fx == "Big" then setSize(m, RADIUS) end
    m.fx, m.fxLeft = nil, 0
end
local function clearPowers()
    for _, m in ipairs(list()) do endPower(m) m.held = nil end
    for _, s in ipairs(spots) do
        if s.model then s.model:Destroy() end
        s.model, s.wait = nil, 0
    end
end
local function usePower(m)
    local kind = m.held
    if not kind or phase ~= "round" or m.out or not alive(m) then return end
    m.held = nil
    endPower(m)
    local p = m.part
    local v = p.AssemblyLinearVelocity
    if POWERS[kind].seconds then m.fx, m.fxLeft = kind, POWERS[kind].seconds end
    if kind == "Spring" then
        p.AssemblyLinearVelocity = Vector3.new(v.X, math.max(v.Y, 0) + SPRING_JUMP, v.Z)
        sound("pad", p.Position)
    elseif kind == "Turbo" then
        local dir = m.move.Magnitude > 0.1 and m.move or flat(v)   -- the way you're steering, or rolling
        if dir.Magnitude > 0.1 then p.AssemblyLinearVelocity = v + dir.Unit * TURBO_KICK end
        sound("turbo", p.Position)
    elseif kind == "Big" then
        setSize(m, RADIUS * BIG_SIZE)
        sound("grow", p.Position)
    elseif kind == "Propeller" then
        p.AssemblyLinearVelocity = Vector3.new(v.X, math.max(v.Y, 18), v.Z)   -- (a little lift-off)
        sound("propeller", p.Position)
    end
end
UsePower.OnServerEvent:Connect(function(player)
    local m = marbles[player.UserId]
    if m then usePower(m) end
end)
local function powerTick(dt)
    for _, s in ipairs(spots) do
        if s.model then
            for _, m in ipairs(list()) do
                if inGame(m) and not m.held and (m.part.Position - s.at).Magnitude < m.r + 1.5 then
                    m.held = s.kind
                    m.useIn = 0.5 + math.random() * 2.5   -- (when a bot will use it)
                    sound("power", s.at)
                    s.model:Destroy()
                    s.model, s.wait = nil, POWER_BACK
                    break
                end
            end
        else
            s.wait = s.wait - dt
            if s.wait <= 0 then
                s.kind = POWER_ORDER[math.random(1, #POWER_ORDER)]
                s.model = game:GetService("ReplicatedStorage").PowerUps[s.kind]:Clone()
                s.model:PivotTo(CFrame.new(s.at))
                s.model.Parent = powerFolder   -- (each player's MarbleControls spins it)
            end
        end
    end
end

local function place(m, at)
    m.part.CFrame = CFrame.new(at + Vector3.new(0, m.r + 0.5, 0))
    m.part.AssemblyLinearVelocity = Vector3.new(0, 0, 0)
    m.part.AssemblyAngularVelocity = Vector3.new(0, 0, 0)
end

local function makePart(m, at)
    m.r, m.fx, m.fxLeft, m.held = RADIUS, nil, 0, nil
    local p = Instance.new("Part")
    p.Name = m.name
    p.Shape = Enum.PartType.Ball
    p.Size = Vector3.new(RADIUS * 2, RADIUS * 2, RADIUS * 2)
    p.Anchored = false
    p.CanCollide = true
    p.Material = Enum.Material.SmoothPlastic
    p.Color = Color3.new(1, 1, 1)
    p.CustomPhysicalProperties = PhysicalProperties.new(2, 0.6, 0.5)
    p.CFrame = CFrame.new(at)
    local sa = Instance.new("SurfaceAppearance")
    sa.ColorMap = ART .. "marble_" .. m.design .. ".png"
    sa.OrmMap = ART .. "marble_shine.png"   -- polished glass: mirrors the sky and the floor
    sa.Parent = p
    p.Parent = folder
    m.part = p   -- (its name tag is drawn by each player's MarbleControls)
    -- Players find their own marble by this (MarbleControls follows it with the camera).
    if m.player then p:SetAttribute("UserId", m.player.UserId) end
end

local nextDesign = math.random(0, #DESIGNS - 1)
local function addMarble(key, name, player)
    nextDesign = nextDesign % #DESIGNS + 1
    local m = { key = key, name = name, player = player, bot = player == nil, design = DESIGNS[nextDesign],
                move = Vector3.new(0, 0, 0), jump = false, jumpCool = 0, score = 0, wins = 0, speed = 1,
                lastHit = nil, lastHitTime = 0, wobble = math.random() * 10, think = 0 }
    makePart(m, randomSpot(LOBBY, LOBBY_R) + Vector3.new(0, RADIUS + 1, 0))
    marbles[key] = m
    if player then stats(player) end
    return m
end

local function removeMarble(key)
    local m = marbles[key]
    if not m then return end
    if m.part then m.part:Destroy() end
    marbles[key] = nil
end

-- Bots come and go so there are always about BOTS_UP_TO marbles.
local function fillBots()
    local people, bots = 0, {}
    for key, m in pairs(marbles) do
        if m.bot then table.insert(bots, key) else people = people + 1 end
    end
    local want = math.max(0, BOTS_UP_TO - people)
    for i = #bots + 1, want do
        local name = BOT_NAMES[(i - 1) % #BOT_NAMES + 1] .. " (bot)"
        local m = addMarble("bot" .. i .. "_" .. math.random(1000, 9999), name, nil)
        if phase == "round" then m.out = true end   -- (joins in at the next round)
    end
    for i = want + 1, #bots do removeMarble(bots[i]) end
end

Players.PlayerAdded:Connect(function(player)
    local m = addMarble(player.UserId, player.Name, player)
    if phase == "round" then
        if mode and mode.lateJoin then mode.lateJoin(m) else m.out = true end
    end
    fillBots()
end)
for _, player in ipairs(Players:GetPlayers()) do addMarble(player.UserId, player.Name, player) end
Players.PlayerRemoving:Connect(function(player)
    removeMarble(player.UserId)
    fillBots()
end)
fillBots()

-- What each player is pushing (MarbleControls sends it about 20 times a second).
Input.OnServerEvent:Connect(function(player, move, jump)
    local m = marbles[player.UserId]
    if not m or typeof(move) ~= "Vector3" then return end
    move = flat(move)
    if move.Magnitude > 1 then move = move.Unit end
    m.move = move
    m.jump = jump == true
end)

-- ------------------------------------------------------------------ bots
local function nearest(m, filter)
    local best, bestD = nil, math.huge
    for _, o in ipairs(list()) do
        if o ~= m and inGame(o) and (not filter or filter(o)) then
            local d = (o.part.Position - m.part.Position).Magnitude
            if d < bestD then best, bestD = o, d end
        end
    end
    return best, bestD
end
local function toward(m, at)
    local d = flat(at - m.part.Position)
    return d.Magnitude > 0.5 and d.Unit or Vector3.new(0, 0, 0)
end

local function botThink(m, dt)
    m.think = m.think - dt
    if m.think > 0 then return end
    m.think = 0.15 + math.random() * 0.15   -- bots react a little slowly, like people
    local want = Vector3.new(0, 0, 0)
    if phase == "lobby" or m.out then
        if not m.wander or (flat(m.wander - m.part.Position)).Magnitude < 3 then
            m.wander = randomSpot(phase == "lobby" and LOBBY or LOBBY, LOBBY_R - 3)
        end
        want = toward(m, m.wander) * 0.6
    elseif mode and mode.bot then
        want = mode.bot(m) or want
        -- Grab a power-up if one is close by.
        if not m.held then
            for _, s in ipairs(spots) do
                if s.model and (s.at - m.part.Position).Magnitude < 13 then want = want + toward(m, s.at) * 0.8 break end
            end
        end
    end
    -- Don't roll off the edge (bots that are chasing forget sometimes, which is funny).
    local off = flat(m.part.Position - (phase == "round" and not m.out and CENTER or LOBBY))
    local edge = (phase == "round" and not m.out and ARENA_R or LOBBY_R) - 9
    if off.Magnitude > edge and math.random() < 0.9 then
        want = want - off.Unit * ((off.Magnitude - edge) / 3)
    end
    want = want + Vector3.new(math.sin(m.wobble + os.clock()), 0, math.cos(m.wobble * 1.3 + os.clock())) * 0.15
    m.move = want.Magnitude > 1 and want.Unit or want
    -- Stuck against something (the hill's side): hop.
    local v = flat(m.part.AssemblyLinearVelocity)
    m.jump = (want.Magnitude > 0.5 and v.Magnitude < 4) or math.random() < 0.01
end

-- ------------------------------------------------------------------ gems (Gem Rush)
local function spawnGem()
    local gold = math.random() < 0.12
    -- (the diamond models are in ReplicatedStorage.Gems)
    local g = game:GetService("ReplicatedStorage").Gems[gold and "GoldGem" or "Gem"]:Clone()
    local spot = math.random() < 0.15 and (CENTER + Vector3.new(0, HILL_TOP - CENTER.Y, 0) + Vector3.new(math.random(-5, 5), 0, math.random(-5, 5)))
        or arenaSpot()
    g:SetAttribute("Base", Vector3.new(spot.X, (spot.Y > CENTER.Y + 1 and spot.Y or CENTER.Y) + 1.6, spot.Z))
    g.CFrame = CFrame.new(g:GetAttribute("Base"))
    g.Parent = gemFolder
end

-- ------------------------------------------------------------------ the modes
-- Each mode: name, how to play (shown at the start), start(), tick(dt), touch(a, b) when
-- two marbles bump, fell(m) when one falls off, bot(m) where a bot wants to go, and
-- finish() which returns the winners' names and a line to show.
local function topScorers()
    local best, names = -1, {}
    for _, m in ipairs(list()) do
        if m.score > best then best, names = m.score, { m.name }
        elseif m.score == best then table.insert(names, m.name) end
    end
    return names, best
end

local MODES = {}

MODES.GemRush = {
    name = "Gem Rush",
    how = "Roll over the gems! Blue = 1 point, gold = 5. Most gems wins.",
    pad = Color3.fromRGB(80, 230, 255),
    start = function()
        for _ = 1, 14 do spawnGem() end
    end,
    tick = function(dt)
        local t = os.clock()
        for _, g in ipairs(gemFolder:GetChildren()) do
            local base = g:GetAttribute("Base")
            if base then g.CFrame = CFrame.new(base + Vector3.new(0, math.sin(t * 3 + base.X) * 0.3, 0)) * CFrame.Angles(0, t * 1.6 + base.Z, 0) * CFrame.Angles(0.3, 0, 0) end
            for _, m in ipairs(list()) do
                if inGame(m) and (m.part.Position - g.Position).Magnitude < m.r + 1.2 then
                    setScore(m, m.score + (g.Name == "GoldGem" and 5 or 1))
                    sound("gem", g.Position)
                    g:Destroy()
                    spawnGem()
                    break
                end
            end
        end
    end,
    fell = function(m)   -- falling off costs you 2 gems
        setScore(m, math.max(0, m.score - 2))
    end,
    bot = function(m)
        local best, bestD = nil, math.huge
        for _, g in ipairs(gemFolder:GetChildren()) do
            local d = (g.Position - m.part.Position).Magnitude * (g.Name == "GoldGem" and 0.5 or 1)
            if d < bestD then best, bestD = g, d end
        end
        return best and toward(m, best.Position) or nil
    end,
    finish = function()
        gemFolder:ClearAllChildren()
        local names, best = topScorers()
        return names, table.concat(names, " & ") .. " collected the most gems (" .. best .. ")!"
    end,
}

local function survivors()
    local s = {}
    for _, m in ipairs(list()) do if inGame(m) and not m.zombie then table.insert(s, m) end end
    return s
end
MODES.Zombies = {
    name = "Zombie Marbles",
    how = "One marble is a ZOMBIE (green). If it touches you, you turn too! Survive to the end.",
    pad = ZOMBIE,
    start = function()
        local all = list()
        local first = all[math.random(1, #all)]
        first.zombie = true
        paint(first, "zombie")
        first.speed = 1.15
        notice(first.name .. " is the first ZOMBIE!")
    end,
    lateJoin = function(m) m.zombie = true paint(m, "zombie") m.speed = 1.15 end,
    tick = function(dt)
        for _, m in ipairs(survivors()) do setScore(m, m.score + dt) end   -- a point a second for staying alive
        if #survivors() == 0 then roundLeft = 0 end
        status(#survivors() .. " survivors left")
    end,
    touch = function(a, b)
        if a.zombie == b.zombie then return end
        local z, h = a.zombie and a or b, a.zombie and b or a
        h.zombie = true
        h.speed = 1.15
        paint(h, "zombie")
        setScore(z, z.score + 5)
        Sounds.Play("hit_flesh", h.part.Position) sound("vote", h.part.Position, 0.6)
        notice(z.name .. " infected " .. h.name)
    end,
    bot = function(m)
        if m.zombie then
            local prey = nearest(m, function(o) return not o.zombie end)
            if prey then return toward(m, prey.part.Position + prey.part.AssemblyLinearVelocity * 0.3) end
        else
            local z, d = nearest(m, function(o) return o.zombie end)
            if z and d < 26 then
                local away = flat(m.part.Position - z.part.Position).Unit
                -- (and away from the edge, sideways if it has to)
                return (away + toward(m, CENTER) * 0.35).Unit
            end
            return toward(m, arenaSpot()) * 0.4
        end
    end,
    finish = function()
        local s = survivors()
        if #s == 0 then
            return {}, "The zombies got everyone!"
        end
        local names = {}
        for _, m in ipairs(s) do setScore(m, m.score + 10) table.insert(names, m.name) end
        return names, table.concat(names, ", ") .. " survived the zombies!"
    end,
}

local function itMarble()
    for _, m in ipairs(list()) do if m.it then return m end end
end
local function makeIt(m, from)
    local old = itMarble()
    if old then old.it = false paint(old) old.speed = 1 end
    m.it = true
    m.itSince = os.clock()
    m.speed = 1.1    -- It is a little faster, so it can catch people
    paint(m, "hot")
    if from then notice(from.name .. " tagged " .. m.name) end
end
MODES.Tag = {
    name = "Marble Tag",
    how = "The red marble is IT. Bump someone to pass it on! You score for every second you're not IT.",
    pad = IT,
    start = function()
        local all = list()
        makeIt(all[math.random(1, #all)])
        notice(itMarble().name .. " is IT!")
    end,
    tick = function(dt)
        for _, m in ipairs(list()) do
            if inGame(m) and not m.it then setScore(m, m.score + dt) end
        end
        local it = itMarble()
        if not it or not alive(it) then
            local all = list()
            if #all > 0 then makeIt(all[math.random(1, #all)]) end
            it = itMarble()
        end
        if it then status(it.name .. " is IT") end
    end,
    touch = function(a, b)
        local it, other = a.it and a or (b.it and b or nil), nil
        if not it then return end
        other = it == a and b or a
        if os.clock() - (it.itSince or 0) < 1.5 then return end   -- no tag-backs straight away
        makeIt(other, it)
        sound("vote", other.part.Position)
    end,
    bot = function(m)
        local it = itMarble()
        if m.it then
            local prey = nearest(m)
            if prey then return toward(m, prey.part.Position + prey.part.AssemblyLinearVelocity * 0.3) end
        elseif it then
            local d = (it.part.Position - m.part.Position).Magnitude
            if d < 24 then return (flat(m.part.Position - it.part.Position).Unit + toward(m, CENTER) * 0.35).Unit end
            return toward(m, arenaSpot()) * 0.4
        end
    end,
    finish = function()
        local it = itMarble()
        local loser = it and it.name or "nobody"
        if it then it.it = false paint(it) it.speed = 1 setScore(it, 0) end
        local names, best = topScorers()
        return names, loser .. " was IT at the end! " .. table.concat(names, " & ") .. " wins."
    end,
}

local function onHill(m)
    local p = m.part.Position
    return flat(p - CENTER).Magnitude < HILL_R - 0.5 and p.Y > HILL_TOP
end
MODES.King = {
    name = "King of the Hill",
    how = "Stay on top of the hill in the middle to score. Bump everyone else off it!",
    pad = Color3.fromRGB(255, 200, 40),
    start = function()
        if zone then zone.Transparency = 0.35 end
    end,
    tick = function(dt)
        local kings = {}
        for _, m in ipairs(list()) do
            if inGame(m) and onHill(m) then table.insert(kings, m) end
        end
        -- Alone on the hill scores double.
        for _, m in ipairs(kings) do setScore(m, m.score + dt * (#kings == 1 and 2 or 1)) end
        if #kings == 1 then
            status(kings[1].name .. " is KING  (double points)")
            if zone then zone.Color = Color3.fromRGB(255, 200, 40) end
        else
            status(#kings == 0 and "The hill is empty!" or (#kings .. " marbles on the hill"))
            if zone then zone.Color = Color3.fromRGB(255, 255, 255) end
        end
    end,
    bot = function(m)
        local top = Vector3.new(CENTER.X, m.part.Position.Y, CENTER.Z)
        if onHill(m) then
            -- Up here: shove whoever is closest.
            local o, d = nearest(m, onHill)
            if o and d < 10 then return toward(m, o.part.Position) end
            return toward(m, top) * 0.5
        end
        -- Down below: head for the nearest ramp, then up it.
        local off = flat(m.part.Position - CENTER)
        if off.Magnitude > HILL_R + 6 then
            local best, bestD = nil, math.huge
            for _, r in ipairs(mapParts("Ramps")) do
                local foot = r.Position + flat(r.Position - CENTER).Unit * 6
                local d = (foot - m.part.Position).Magnitude
                if d < bestD then best, bestD = foot, d end
            end
            if best and bestD > 4 then return toward(m, best) end
        end
        return toward(m, top)
    end,
    finish = function()
        if zone then zone.Transparency = 1 end
        local names, best = topScorers()
        return names, table.concat(names, " & ") .. " ruled the hill (" .. math.floor(best) .. ")!"
    end,
}

local function stillIn()
    local s = {}
    for _, m in ipairs(list()) do if inGame(m) then table.insert(s, m) end end
    return s
end
MODES.LastRolling = {
    name = "Last Marble Rolling",
    how = "Knock everyone off the arena! Fall off and you're out. Last one rolling wins.",
    pad = Color3.fromRGB(255, 90, 200),
    tick = function(dt)
        local left = stillIn()
        if #left <= 1 then roundLeft = math.min(roundLeft, 0) end
        status(#left .. " still rolling")
    end,
    fell = function(m)
        m.out = true
        return true   -- (stays out: back to the lobby to watch)
    end,
    bot = function(m)
        -- Getting close to the edge and still rolling outwards: turn back first.
        local off, v = flat(m.part.Position - CENTER), flat(m.part.AssemblyLinearVelocity)
        if (off + v * 0.7).Magnitude > ARENA_R - 8 then return toward(m, CENTER) end
        local o = nearest(m)
        -- Push them toward the edge: aim a bit past them, away from the middle.
        if o then return toward(m, o.part.Position + flat(o.part.Position - CENTER).Unit * 2) end
    end,
    finish = function()
        local names = {}
        for _, m in ipairs(stillIn()) do setScore(m, m.score + 10) table.insert(names, m.name) end
        if #names == 0 then return {}, "Everybody fell off!" end
        return names, table.concat(names, " & ") .. (#names == 1 and " is the last marble rolling!" or " are still rolling!")
    end,
}

local ORDER = { "GemRush", "Zombies", "Tag", "King", "LastRolling" }

-- ------------------------------------------------------------------ vote pads
local pads = {}
for i, key in ipairs(ORDER) do
    local pad = lobby.VotePads:FindFirstChild(key)
    if pad then
        pad.Color = MODES[key].pad
        -- A sign over the pad (it gets smaller further away, like a real sign).
        local bb = Instance.new("BillboardGui")
        bb.Size = UDim2.fromOffset(150, 28)
        bb.StudsOffset = Vector3.new(0, 2.5, 0)
        bb.MaxDistance = 80
        bb.Parent = pad
        local box = Instance.new("Frame")
        box.Size = UDim2.fromScale(1, 1)
        box.BackgroundColor3 = Color3.fromRGB(18, 20, 28)
        box.BackgroundTransparency = 0.2
        box.Parent = bb
        local corner = Instance.new("UICorner")
        corner.CornerRadius = UDim.new(0.5, 0)
        corner.Parent = box
        local edge = Instance.new("UIStroke")
        edge.Color = MODES[key].pad
        edge.Thickness = 2
        edge.Parent = box
        local t = Instance.new("TextLabel")
        t.Size = UDim2.fromScale(1, 1)
        t.BackgroundTransparency = 1
        t.TextColor3 = Color3.new(1, 1, 1)
        t.TextSize = 14
        t.Font = Enum.Font.GothamBold
        t.Text = MODES[key].name
        t.Parent = box
        pads[key] = { part = pad, label = t }
    end
end
local function countVotes()
    local votes = {}
    for key, pad in pairs(pads) do
        votes[key] = 0
        for _, m in ipairs(list()) do
            if not m.bot and flat(m.part.Position - pad.part.Position).Magnitude < pad.part.Size.X / 2 + 0.5 then
                votes[key] = votes[key] + 1
            end
        end
        pad.label.Text = MODES[key].name .. (votes[key] > 0 and ("  " .. votes[key]) or "")
    end
    return votes
end

-- ------------------------------------------------------------------ physics, every frame
local rayParams = RaycastParams.new()
rayParams.FilterType = Enum.RaycastFilterType.Exclude
rayParams.FilterDescendantsInstances = { folder, gemFolder, powerFolder }

local function grounded(m)
    return workspace:Raycast(m.part.Position, Vector3.new(0, -(m.r + 0.45), 0), rayParams) ~= nil
end

local function fellOff(m)
    local stayOut = mode and mode.fell and phase == "round" and not m.out and mode.fell(m)
    if m.lastHit and os.clock() - m.lastHitTime < 4 and m.lastHit ~= m and alive(m.lastHit) then
        notice(m.lastHit.name .. " knocked " .. m.name .. " off")
        if phase == "round" and mode ~= MODES.Zombies then setScore(m.lastHit, m.lastHit.score + 3) end
    end
    m.lastHit = nil
    endPower(m)
    sound("fall", m.part.Position)
    if phase == "round" and not m.out and not stayOut then
        place(m, arenaSpot() - Vector3.new(0, RADIUS + 0.5, 0) + Vector3.new(0, 3, 0))
    else
        place(m, randomSpot(LOBBY, LOBBY_R - 4))
    end
end

local function step(m, dt)
    local p = m.part
    if not alive(m) then makePart(m, randomSpot(LOBBY, LOBBY_R)) p = m.part end
    if m.bot then
        botThink(m, dt)
        if m.held then
            m.useIn = m.useIn - dt
            -- (bots don't use Turbo right by the edge)
            if m.useIn <= 0 and (m.held ~= "Turbo" or flat(p.Position - CENTER).Magnitude < 26) then usePower(m) end
        end
    end
    if m.fx then
        m.fxLeft = m.fxLeft - dt
        if m.fxLeft <= 0 then endPower(m) end
    end
    local onGround = grounded(m)
    local v = p.AssemblyLinearVelocity
    -- Landing after a fall: a thud, louder the harder you hit.
    if onGround and not m.wasGrounded and (m.fallSpeed or 0) > 14 then
        sound("land", p.Position, math.min(1, m.fallSpeed / 45))
    end
    m.wasGrounded = onGround
    m.fallSpeed = onGround and 0 or math.max(m.fallSpeed or 0, -v.Y)
    local f = flat(v)
    local dir = m.move
    if dir.Magnitude > 0.05 then
        local accel = ((onGround or m.fx == "Propeller") and PUSH or AIR_PUSH) * m.speed
        local top = TOP_SPEED * m.speed
        local along = f:Dot(dir.Unit)
        if along < top then
            v = v + dir * math.min(accel * dt, top - along)
        end
    elseif onGround then
        v = Vector3.new(v.X * (1 - 0.6 * dt), v.Y, v.Z * (1 - 0.6 * dt))   -- rolling slows down by itself
    end
    m.jumpCool = m.jumpCool - dt
    if m.jump and onGround and m.jumpCool <= 0 then
        v = Vector3.new(v.X, JUMP, v.Z)
        m.jumpCool = 0.45
        sound("jump", p.Position, m.bot and 0.25 or 0.5)
    end
    -- Propeller: you float down slowly and can steer in the air.
    if m.fx == "Propeller" and not onGround then
        v = Vector3.new(v.X, math.max(v.Y + workspace.Gravity * 0.65 * dt, -7), v.Z)
    end
    p.AssemblyLinearVelocity = v
    -- Spin like it's rolling (so you can see which way it's going).
    if onGround then
        local fv = flat(v)
        p.AssemblyAngularVelocity = Vector3.new(fv.Z, 0, -fv.X) / m.r
    end
    -- Bumpers and jump pads.
    for _, b in ipairs(mapParts("Bumpers")) do
        local off = flat(p.Position - b.Position)
        if off.Magnitude < b.Size.X / 2 + m.r + 0.3 and math.abs(p.Position.Y - b.Position.Y) < b.Size.Y / 2 + m.r then
            p.AssemblyLinearVelocity = off.Unit * BUMPER_KICK + Vector3.new(0, 8, 0)
            sound("bumper", p.Position)
        end
    end
    for _, pad in ipairs(mapParts("JumpPads")) do
        if flat(p.Position - pad.Position).Magnitude < pad.Size.X / 2 and math.abs(p.Position.Y - pad.Position.Y) < m.r + 0.6
            and p.AssemblyLinearVelocity.Y < 20 then
            p.AssemblyLinearVelocity = Vector3.new(p.AssemblyLinearVelocity.X, PAD_LAUNCH, p.AssemblyLinearVelocity.Z)
            sound("pad", p.Position)
        end
    end
    -- Fell off?
    local floorY = (phase == "round" and not m.out) and CENTER.Y or LOBBY.Y
    if p.Position.Y < floorY - 25 then fellOff(m) end
end

-- Two marbles bumping: remember who pushed whom (for "knocked off!") and tell the mode.
local touching = {}
local function bumps()
    local all = list()
    for i = 1, #all do
        for j = i + 1, #all do
            local a, b = all[i], all[j]
            local key = tostring(a.key) .. "|" .. tostring(b.key)
            local close = (a.part.Position - b.part.Position).Magnitude < a.r + b.r + 0.35
            if close and not touching[key] then
                local now = os.clock()
                local hit = (a.part.AssemblyLinearVelocity - b.part.AssemblyLinearVelocity).Magnitude
                if hit > 6 then Sounds.Play("hit_glass", (a.part.Position + b.part.Position) / 2, math.min(1, hit / 40)) end
                -- A Big Bearing sends normal marbles flying.
                if (a.fx == "Big") ~= (b.fx == "Big") then
                    local big, small = a, b
                    if b.fx == "Big" then big, small = b, a end
                    local away = flat(small.part.Position - big.part.Position)
                    if away.Magnitude > 0.05 then
                        small.part.AssemblyLinearVelocity = away.Unit * BIG_BASH + Vector3.new(0, 12, 0)
                        sound("bumper", small.part.Position, 0.7)
                    end
                end
                a.lastHit, a.lastHitTime = b, now
                b.lastHit, b.lastHitTime = a, now
                if phase == "round" and mode and mode.touch and inGame(a) and inGame(b) then mode.touch(a, b) end
            end
            touching[key] = close or nil
        end
    end
end

RunService.Heartbeat:Connect(function(dt)
    dt = math.min(dt, 0.1)
    for _, m in ipairs(list()) do step(m, dt) end
    bumps()
    if phase == "round" and mode then
        powerTick(dt)
        if mode.tick then mode.tick(dt) end
    end
end)

-- ------------------------------------------------------------------ rounds
local function clock(s)
    s = math.max(0, math.ceil(s))
    return string.format("%d:%02d", math.floor(s / 60), s % 60)
end

local function toLobby()
    clearPowers()
    for _, m in ipairs(list()) do
        m.out, m.zombie, m.it, m.speed = false, false, false, 1
        paint(m)
        place(m, randomSpot(LOBBY, LOBBY_R - 4))
    end
end

-- Send the screen to everyone 4 times a second (and the scoreboard with it).
local function board()
    local rows = {}
    for _, m in ipairs(list()) do
        local role = ""
        if phase == "round" then
            if m.out then role = "out" elseif m.zombie then role = "zombie" elseif m.it then role = "it"
            elseif mode == MODES.King and onHill(m) then role = "king" end
        end
        table.insert(rows, { name = m.name, design = m.design, score = math.floor(m.score), wins = m.wins,
                             role = role, fx = m.fx or "", fxLeft = m.fxLeft or 0, held = m.held or "", bot = m.bot, id = m.player and m.player.UserId or 0 })
    end
    table.sort(rows, function(a, b)
        if a.score ~= b.score then return a.score > b.score end
        if a.wins ~= b.wins then return a.wins > b.wins end
        return a.name < b.name
    end)
    return rows
end
task.spawn(function()
    while true do
        hud.board = board()
        HudEvent:FireAllClients("state", hud)
        task.wait(0.25)
    end
end)

local lastMode = nil
while true do
    -- Lobby: vote by rolling onto a pad.
    phase = "lobby"
    toLobby()
    for _, m in ipairs(list()) do setScore(m, 0) end
    hud.phase, hud.mode, hud.accent = "lobby", "Lobby", Color3.fromRGB(255, 70, 70)
    status("Roll onto a pad to vote for the next game")
    local left = LOBBY_SECONDS
    local votes = {}
    while left > 0 do
        votes = countVotes()
        hud.time = left
        hud.votes = {}
        for _, key in ipairs(ORDER) do
            table.insert(hud.votes, { name = MODES[key].name, n = votes[key] or 0, color = MODES[key].pad })
        end
        task.wait(0.25)
        left = left - 0.25
    end
    hud.votes = {}
    local pick, most, tied = nil, 0, {}
    for _, key in ipairs(ORDER) do
        local n = votes[key] or 0
        if n > most then pick, most, tied = key, n, { key }
        elseif n == most then table.insert(tied, key) end
    end
    if most == 0 or #tied > 1 then
        -- No votes (or a tie): pick one at random, not the same as last time.
        local options = (most == 0) and ORDER or tied
        repeat pick = options[math.random(1, #options)] until pick ~= lastMode or #options == 1
    end
    lastMode = pick
    for key, pad in pairs(pads) do pad.label.Text = MODES[key].name end

    -- The round, on one of the maps (a different one each time, when there's more than one).
    mode = MODES[pick]
    useMap(pickMap())
    phase = "round"
    clearPowers()
    for _, m in ipairs(list()) do
        m.out = false
        setScore(m, 0)
        place(m, arenaSpot() - Vector3.new(0, RADIUS + 0.5, 0))
    end
    hud.phase, hud.mode, hud.accent = "round", mode.name, mode.pad
    status("")
    banner(mode.name, mode.how)
    if #MAPS > 1 then notice("Map: " .. arena.Name) end
    sound("vote")
    if mode.start then mode.start() end
    roundLeft = ROUND_SECONDS
    while roundLeft > 0 do
        hud.time = roundLeft
        task.wait(0.25)
        roundLeft = roundLeft - 0.25
    end
    local winners, line = mode.finish()
    for _, name in ipairs(winners) do
        for _, m in pairs(marbles) do
            if m.name == name then
                m.wins = m.wins + 1
                if m.player then stats(m.player).Wins.Value = m.wins end
            end
        end
    end
    hud.phase, hud.time = "finished", 0
    status("")
    banner(#winners > 0 and "Round over!" or "Nobody wins!", line)
    Sounds.Play("win")
    mode = nil
    task.wait(6)
end
'''

# ---------------------------------------------------------------------------
# Each player's controls (a LocalScript: runs on their own computer).
# ---------------------------------------------------------------------------
CLIENT = r'''-- Marble controls: your character waits up on the bench (out of sight) while you
-- steer your marble with the usual move keys, the touch stick or a controller.
-- The camera follows your marble and swings round behind it as you roll (the game
-- uses the Follow camera), so you never have to drag; you still can.
local Players = game:GetService("Players")
local RunService = game:GetService("RunService")
local Input = game:GetService("ReplicatedStorage"):WaitForChild("MarbleInput")
local me = Players.LocalPlayer
local camera = workspace.CurrentCamera

local function myMarble()
    local folder = workspace:FindFirstChild("Marbles")
    if not folder then return nil end
    for _, m in ipairs(folder:GetChildren()) do
        if m:GetAttribute("UserId") == me.UserId then return m end
    end
end

-- Marbles don't need the health bar, the hotbar or emotes.
local StarterGui = game:GetService("StarterGui")
for _, kind in ipairs({ Enum.CoreGuiType.Health, Enum.CoreGuiType.Backpack, Enum.CoreGuiType.EmotesMenu }) do
    pcall(function() StarterGui:SetCoreGuiEnabled(kind, false) end)
end

local function park(character)
    local humanoid = character:WaitForChild("Humanoid")
    humanoid.WalkSpeed = 0     -- (your keys still say where you want to go: MoveDirection)
    humanoid.JumpPower = 0
end
if me.Character then park(me.Character) end
me.CharacterAdded:Connect(park)

-- Rolling sounds: every marble near you rumbles, louder and higher the faster it rolls.
-- (Only on your computer: nothing is sent, and each player hears it from where they are.)
local ROLL = "Ball Bearing Bash/roll.wav"
local down = RaycastParams.new()
down.FilterType = Enum.RaycastFilterType.Exclude
local function rollSounds()
    local folder = workspace:FindFirstChild("Marbles")
    if not folder then return end
    down.FilterDescendantsInstances = { folder, workspace:FindFirstChild("PowerUps"), workspace:FindFirstChild("Gems") }
    for _, m in ipairs(folder:GetChildren()) do
        local s = m:FindFirstChild("Roll")
        if not s then
            s = Instance.new("Sound")
            s.Name = "Roll"
            s.SoundId = ROLL
            s.Looped = true
            s.Volume = 0
            s.Parent = m
            s:Play()
        end
        local v = m.AssemblyLinearVelocity
        local speed = Vector3.new(v.X, 0, v.Z).Magnitude
        local onGround = workspace:Raycast(m.Position, Vector3.new(0, -(m.Size.Y / 2 + 0.5), 0), down) ~= nil
        local want = onGround and math.clamp(speed / 30, 0, 1) * 0.8 or 0
        s.Volume = s.Volume + (want - s.Volume) * 0.25
        s.PlaybackSpeed = 0.6 + math.clamp(speed / 36, 0, 1) * 0.9
    end
end

local lastMove, lastJump, lastSent = Vector3.new(0, 0, 0), false, 0
RunService.RenderStepped:Connect(function()
    rollSounds()
    local marble = myMarble()
    if marble and camera.CameraSubject ~= marble then camera.CameraSubject = marble end
    local humanoid = me.Character and me.Character:FindFirstChildOfClass("Humanoid")
    if not humanoid then return end
    local move, jump = humanoid.MoveDirection, humanoid.Jump
    local now = os.clock()
    -- Send what you're pushing when it changes (and now and then anyway).
    if (move - lastMove).Magnitude > 0.05 or jump ~= lastJump or now - lastSent > 0.25 then
        if now - lastSent > 0.04 or jump ~= lastJump then
            Input:FireServer(move, jump)
            lastMove, lastJump, lastSent = move, jump, now
        end
    end
end)


-- ------------------------------------------------------------------ the screen
-- The server sends what to show (BashHud); this draws it: the mode and timer at the top,
-- votes in the lobby, a feed of what just happened, big banners, the scoreboard and
-- name tags over the marbles. Everything is sized for a 1280 x 720 screen and scaled
-- to fit yours. On phones (and other short screens) it gets more compact: a shorter
-- scoreboard and feed, a smaller banner that stays clear of the touch stick and the
-- jump button, and nothing sitting on top of anything else. The scoreboard folds away
-- with the little button along its bottom, or Tab.
local HudEvent = game:GetService("ReplicatedStorage"):WaitForChild("BashHud")
pcall(function() StarterGui:SetCoreGuiEnabled(Enum.CoreGuiType.PlayerList, false) end)   -- (ours shows bots too)

local ART = "Ball Bearing Bash/"
local hudClock = 0   -- seconds of game time (adds up each frame)
local DARK = Color3.fromRGB(16, 18, 26)
local WHITE = Color3.new(1, 1, 1)
local GREY = Color3.fromRGB(165, 170, 185)
local ROLE = {
    zombie = { "ZOMBIE", Color3.fromRGB(80, 210, 70) },
    it = { "IT", Color3.fromRGB(245, 55, 50) },
    king = { "KING", Color3.fromRGB(255, 200, 40) },
    out = { "OUT", Color3.fromRGB(120, 124, 138) },
}

local function make(class, props, parent)
    local o = Instance.new(class)
    for k, v in pairs(props) do o[k] = v end
    o.Parent = parent
    return o
end
local function round(o, px) make("UICorner", { CornerRadius = UDim.new(0, px) }, o) end
local function text(props, parent)
    props.BackgroundTransparency = 1
    props.Font = props.Font or Enum.Font.GothamBold
    props.TextColor3 = props.TextColor3 or WHITE
    return make("TextLabel", props, parent)
end

local gui = make("ScreenGui", { Name = "BashHud", ResetOnSpawn = false, IgnoreGuiInset = true }, me:WaitForChild("PlayerGui"))
local scales = {}   -- each panel's UIScale
local function panel(props)
    props.BackgroundColor3 = props.BackgroundColor3 or DARK
    props.BackgroundTransparency = props.BackgroundTransparency or 0.15
    props.BorderSizePixel = 0
    local f = make("Frame", props, gui)
    scales[f] = make("UIScale", {}, f)
    return f
end
-- The screen in UI pixels (the ones Sizes and Positions are in). The ScreenGui's own size,
-- not the camera's ViewportSize: on a phone the camera counts every real pixel, and the UI
-- is already drawn bigger there, so going by the camera made everything far too big.
local function screenSize()
    local a = gui.AbsoluteSize
    if a.X > 0 and a.Y > 0 then return a end
    return camera.ViewportSize
end
local touch = game:GetService("UserInputService").TouchEnabled
-- compact: a phone, or any short screen. s: how much everything is scaled.
local view = { compact = false, s = 1 }
local CONTROLS = 250   -- room the touch stick (bottom left) and the jump and USE buttons (bottom right) take

-- Top: which game, and the clock.
local top = panel({ Name = "Mode", AnchorPoint = Vector2.new(0.5, 0), Position = UDim2.new(0.5, 0, 0, 10), Size = UDim2.fromOffset(320, 58) })
round(top, 14)
local topEdge = make("UIStroke", { Thickness = 2, Color = WHITE }, top)
local caption = text({ Position = UDim2.fromOffset(18, 9), Size = UDim2.new(1, -120, 0, 14), TextSize = 12,
                       TextXAlignment = Enum.TextXAlignment.Left, Text = "" }, top)
local modeName = text({ Position = UDim2.fromOffset(18, 24), Size = UDim2.new(1, -120, 0, 26), TextSize = 22,
                        TextXAlignment = Enum.TextXAlignment.Left, TextTruncate = Enum.TextTruncate.AtEnd, Text = "" }, top)
local timer = text({ AnchorPoint = Vector2.new(1, 0), Position = UDim2.new(1, -18, 0, 0), Size = UDim2.new(0, 96, 1, 0),
                     TextSize = 32, TextXAlignment = Enum.TextXAlignment.Right, Text = "" }, top)
local statusBox = panel({ Name = "Status", AnchorPoint = Vector2.new(0.5, 0), Position = UDim2.new(0.5, 0, 0, 76), Size = UDim2.fromOffset(320, 30),
                          BackgroundTransparency = 0.35, Visible = false })
round(statusBox, 15)
local statusText = text({ Size = UDim2.new(1, -20, 1, 0), Position = UDim2.fromOffset(10, 0), TextSize = 15,
                          Font = Enum.Font.Gotham, TextTruncate = Enum.TextTruncate.AtEnd, Text = "" }, statusBox)

-- Lobby: a card per game with how many people are standing on its pad.
local voteRow = panel({ Name = "Votes", AnchorPoint = Vector2.new(0.5, 1), Position = UDim2.new(0.5, 0, 1, -44), Size = UDim2.fromOffset(660, 56),
                        BackgroundTransparency = 1, Visible = false })
make("UIListLayout", { FillDirection = Enum.FillDirection.Horizontal, HorizontalAlignment = Enum.HorizontalAlignment.Center,
                       Padding = UDim.new(0, 8), SortOrder = Enum.SortOrder.LayoutOrder }, voteRow)
local voteCards = {}
for i = 1, 5 do
    local c = make("Frame", { Size = UDim2.fromOffset(124, 56), BackgroundColor3 = DARK, BackgroundTransparency = 0.15,
                              BorderSizePixel = 0, LayoutOrder = i }, voteRow)
    round(c, 10)
    local edge = make("UIStroke", { Thickness = 2, Color = WHITE }, c)
    local name = text({ Position = UDim2.fromOffset(6, 6), Size = UDim2.new(1, -12, 0, 16), TextSize = 13,
                        TextTruncate = Enum.TextTruncate.AtEnd, Text = "" }, c)
    local count = text({ Position = UDim2.fromOffset(6, 22), Size = UDim2.new(1, -12, 0, 28), TextSize = 24, Text = "" }, c)
    voteCards[i] = { frame = c, edge = edge, name = name, count = count }
end

-- Scoreboard (top right).
local ROW_H, MAX_ROWS = 30, 10
local board = panel({ Name = "Scoreboard", AnchorPoint = Vector2.new(1, 0), Position = UDim2.new(1, -12, 0, 12), Size = UDim2.fromOffset(280, 44) })
round(board, 14)
local boardTitle = text({ Position = UDim2.fromOffset(14, 0), Size = UDim2.new(1, -28, 0, 34), TextSize = 13,
                          TextXAlignment = Enum.TextXAlignment.Left, Text = "SCOREBOARD" }, board)
local ptsLabel = text({ AnchorPoint = Vector2.new(1, 0), Position = UDim2.new(1, -54, 0, 0), Size = UDim2.fromOffset(44, 34), TextSize = 11,
                        TextColor3 = GREY, TextXAlignment = Enum.TextXAlignment.Right, Text = "PTS" }, board)
local winsLabel = text({ AnchorPoint = Vector2.new(1, 0), Position = UDim2.new(1, -12, 0, 0), Size = UDim2.fromOffset(40, 34), TextSize = 11,
                         TextColor3 = GREY, TextXAlignment = Enum.TextXAlignment.Right, Text = "WINS" }, board)
-- A little button along the bottom folds the scoreboard away (and back); so does Tab, or
-- Back / Select on a controller.
local FOLD_H = 20
local boardOpen = true
local foldButton = make("TextButton", { Name = "Fold", Size = UDim2.new(1, -12, 0, FOLD_H), Position = UDim2.fromOffset(6, 34),
                                        BackgroundColor3 = WHITE, BackgroundTransparency = 0.9, BorderSizePixel = 0,
                                        Font = Enum.Font.GothamBold, TextSize = 11, TextColor3 = GREY, Text = "HIDE" }, board)
round(foldButton, 6)
local rows = {}
for i = 1, MAX_ROWS do
    local r = make("Frame", { Position = UDim2.fromOffset(6, 34 + (i - 1) * ROW_H), Size = UDim2.new(1, -12, 0, ROW_H - 2),
                              BackgroundColor3 = WHITE, BackgroundTransparency = 1, BorderSizePixel = 0, Visible = false }, board)
    round(r, 8)
    local rank = text({ Position = UDim2.fromOffset(4, 0), Size = UDim2.new(0, 18, 1, 0), TextSize = 13, TextColor3 = GREY, Text = "" }, r)
    local icon = make("ImageLabel", { Position = UDim2.fromOffset(25, 3), Size = UDim2.fromOffset(22, 22),
                                      BackgroundTransparency = 1, Image = "" }, r)
    local name = text({ Position = UDim2.fromOffset(54, 0), Size = UDim2.new(1, -150, 1, 0), TextSize = 14,
                        Font = Enum.Font.Gotham, TextXAlignment = Enum.TextXAlignment.Left,
                        TextTruncate = Enum.TextTruncate.AtEnd, Text = "" }, r)
    local tag = make("Frame", { AnchorPoint = Vector2.new(1, 0.5), Position = UDim2.new(1, -92, 0.5, 0), Size = UDim2.fromOffset(46, 16),
                                BorderSizePixel = 0, Visible = false }, r)
    round(tag, 8)
    local tagText = text({ Size = UDim2.fromScale(1, 1), TextSize = 10, TextColor3 = DARK, Text = "" }, tag)
    local score = text({ AnchorPoint = Vector2.new(1, 0), Position = UDim2.new(1, -42, 0, 0), Size = UDim2.new(0, 44, 1, 0),
                         TextSize = 16, TextXAlignment = Enum.TextXAlignment.Right, Text = "" }, r)
    local wins = text({ AnchorPoint = Vector2.new(1, 0), Position = UDim2.new(1, -6, 0, 0), Size = UDim2.new(0, 34, 1, 0),
                        TextSize = 14, TextColor3 = GREY, TextXAlignment = Enum.TextXAlignment.Right, Text = "" }, r)
    rows[i] = { frame = r, rank = rank, icon = icon, name = name, tag = tag, tagText = tagText, score = score, wins = wins }
end

-- What just happened (top left), newest at the top, fading after a few seconds.
local FEED_MAX, FEED_LIFE = 5, 4.5
local feedBox = panel({ Name = "Feed", Position = UDim2.fromOffset(12, 60), Size = UDim2.fromOffset(330, FEED_MAX * 34), BackgroundTransparency = 1 })
local feed = {}
local function pushFeed(line)
    for i = FEED_MAX, 2, -1 do feed[i] = feed[i - 1] end
    feed[1] = { text = line, born = hudClock }
end
local feedRows = {}
for i = 1, FEED_MAX do
    local f = make("Frame", { Position = UDim2.fromOffset(0, (i - 1) * 34), Size = UDim2.fromOffset(330, 30), BackgroundColor3 = DARK,
                              BackgroundTransparency = 0.25, BorderSizePixel = 0, Visible = false }, feedBox)
    round(f, 8)
    local bar = make("Frame", { Position = UDim2.fromOffset(0, 0), Size = UDim2.new(0, 4, 1, 0), BorderSizePixel = 0 }, f)
    round(bar, 2)
    local t = text({ Position = UDim2.fromOffset(14, 0), Size = UDim2.new(1, -22, 1, 0), TextSize = 14, Font = Enum.Font.Gotham,
                     TextXAlignment = Enum.TextXAlignment.Left, TextTruncate = Enum.TextTruncate.AtEnd, Text = "" }, f)
    feedRows[i] = { frame = f, bar = bar, text = t }
end

-- Big banner (a new round starts, someone wins).
local banner = panel({ Name = "Banner", AnchorPoint = Vector2.new(0.5, 0.5), Position = UDim2.new(0.5, 0, 0.64, 0), Size = UDim2.fromOffset(500, 104),
                       BackgroundTransparency = 0.1, Visible = false })
round(banner, 18)
local bannerEdge = make("UIStroke", { Thickness = 3, Color = WHITE }, banner)
local bannerTitle = text({ Position = UDim2.fromOffset(20, 12), Size = UDim2.new(1, -40, 0, 42), TextSize = 36, Text = "" }, banner)
local bannerSub = text({ Position = UDim2.fromOffset(24, 56), Size = UDim2.new(1, -48, 0, 40), TextSize = 17, TextColor3 = GREY,
                         Font = Enum.Font.Gotham, TextWrapped = true, Text = "" }, banner)
local bannerBorn, BANNER_LIFE = -100, 5.5
local BANNER_LIFE_COMPACT = 3.5   -- (on a phone it gets out of the way sooner)

local state = { phase = "lobby", mode = "", accent = WHITE, time = 0, status = "", votes = {}, board = {} }
local stateAt = hudClock

local function drawBoard()
    local list = state.board or {}
    -- (compact: the top two and you; a short screen: the top few and you)
    local show = math.min(#list, view.compact and 3 or screenSize().Y < 560 and 5 or MAX_ROWS)
    if not boardOpen then show = 0 end
    -- (on a small screen: the top few, and you)
    local picks = {}
    local mine = nil
    for i, r in ipairs(list) do if r.id == me.UserId and r.id ~= 0 then mine = i end end
    for i = 1, show do picks[i] = i end
    if mine and mine > show and show > 0 then picks[show] = mine end
    for i = 1, MAX_ROWS do
        local row, idx = rows[i], picks[i]
        local r = idx and list[idx]
        row.frame.Visible = r ~= nil
        if r then
            local you = r.id == me.UserId and r.id ~= 0
            row.rank.Text = tostring(idx)
            row.icon.Image = ART .. "icon_" .. (r.role == "zombie" and "zombie" or r.role == "it" and "hot" or r.design) .. ".png"
            row.name.Text = (r.name:gsub(" %(bot%)", "")) .. (r.bot and "  ·  bot" or "")
            row.name.TextColor3 = r.role == "out" and GREY or WHITE
            row.name.Font = you and Enum.Font.GothamBold or Enum.Font.Gotham
            row.frame.BackgroundColor3 = you and state.accent or WHITE
            row.frame.BackgroundTransparency = you and 0.55 or (idx % 2 == 0 and 0.94 or 1)
            local role = ROLE[r.role]
            row.tag.Visible = role ~= nil
            if role then row.tagText.Text = role[1] row.tag.BackgroundColor3 = role[2] end
            row.score.Text = tostring(r.score)
            row.wins.Text = tostring(r.wins)
        end
    end
    -- (folded: just the title and the button to open it again)
    local rowsH = boardOpen and math.max(1, #picks) * ROW_H + 4 or 0
    foldButton.Position = UDim2.fromOffset(6, 34 + rowsH)
    foldButton.Text = boardOpen and "HIDE" or "SHOW SCORES"
    ptsLabel.Visible = boardOpen
    winsLabel.Visible = boardOpen
    board.Size = UDim2.fromOffset(view.compact and 240 or 280, 34 + rowsH + FOLD_H + 6)
    boardTitle.TextColor3 = state.accent
end

local function foldBoard()
    boardOpen = not boardOpen
    drawBoard()
end
foldButton.MouseButton1Click:Connect(foldBoard)
game:GetService("UserInputService").InputBegan:Connect(function(input, processed)
    if processed then return end   -- (typing in the chat)
    if input.KeyCode == Enum.KeyCode.Tab or input.KeyCode == Enum.KeyCode.ButtonSelect then foldBoard() end
end)

local function drawVotes()
    local v = state.votes or {}
    voteRow.Visible = state.phase == "lobby" and #v > 0
    for i, c in ipairs(voteCards) do
        local x = v[i]
        c.frame.Visible = x ~= nil
        if x then
            c.name.Text = x.name
            c.count.Text = x.n > 0 and tostring(x.n) or "-"
            c.count.TextColor3 = x.n > 0 and x.color or GREY
            c.edge.Color = x.color
            c.edge.Thickness = x.n > 0 and 3 or 1.5
            c.frame.BackgroundTransparency = x.n > 0 and 0.05 or 0.3
        end
    end
end

local drawPower   -- (further down)
HudEvent.OnClientEvent:Connect(function(kind, a, b, big)
    if kind == "state" then
        state, stateAt = a, hudClock
        topEdge.Color = state.accent
        bannerEdge.Color = state.accent
        caption.TextColor3 = state.accent
        caption.Text = state.phase == "lobby" and "NEXT GAME IN" or state.phase == "finished" and "ROUND OVER" or "NOW PLAYING"
        modeName.Text = state.phase == "lobby" and "Vote on a pad!" or state.mode
        statusText.Text = state.status
        statusBox.Visible = state.status ~= ""
        drawBoard()
        drawVotes()
        if drawPower then drawPower() end
    elseif kind == "notice" then
        if big then
            bannerTitle.Text = a
            bannerSub.Text = b
            bannerBorn = hudClock
        else
            pushFeed(a)
        end
    end
end)

-- Your power-up (bottom middle): what you're holding, or how long it still lasts.
local POWERS = {
    Spring = { "Spring Jump", "Jump really high", Color3.fromRGB(255, 160, 40) },
    Turbo = { "Turbo", "A burst of speed", Color3.fromRGB(255, 70, 60) },
    Big = { "Big Bearing", "Grow and bash everyone", Color3.fromRGB(90, 170, 255) },
    Propeller = { "Propeller", "Float and steer in the air", Color3.fromRGB(90, 230, 130) },
}
local slot = panel({ Name = "PowerUp", AnchorPoint = Vector2.new(0.5, 1), Position = UDim2.new(0.5, 0, 1, -44), Size = UDim2.fromOffset(270, 60), Visible = false })
round(slot, 14)
local slotEdge = make("UIStroke", { Thickness = 2, Color = WHITE }, slot)
local slotIcon = make("ImageLabel", { Position = UDim2.fromOffset(9, 7), Size = UDim2.fromOffset(46, 46), BackgroundTransparency = 1, Image = "" }, slot)
local slotName = text({ Position = UDim2.fromOffset(66, 9), Size = UDim2.new(1, -76, 0, 22), TextSize = 18,
                        TextXAlignment = Enum.TextXAlignment.Left, Text = "" }, slot)
local slotHint = text({ Position = UDim2.fromOffset(66, 32), Size = UDim2.new(1, -76, 0, 18), TextSize = 13, TextColor3 = GREY,
                        TextXAlignment = Enum.TextXAlignment.Left, Text = "" }, slot)

-- Using it: E, X on a controller, or a button next to the jump button on phones
-- (it's only there while you're holding something).
local UsePower = game:GetService("ReplicatedStorage"):WaitForChild("UsePower")
local Actions = game:GetService("ContextActionService")
local bound = false
local function bindPower(on)
    if on == bound then return end
    bound = on
    if on then
        Actions:BindAction("UsePower", function(_, inputState)
            if inputState == Enum.UserInputState.Begin then UsePower:FireServer() end
        end, true, Enum.KeyCode.E, Enum.KeyCode.ButtonX)
        Actions:SetTitle("UsePower", "USE")
    else
        Actions:UnbindAction("UsePower")
    end
end
function drawPower()
    local mine = nil
    for _, r in ipairs(state.board or {}) do if r.id == me.UserId and r.id ~= 0 then mine = r end end
    local playing = mine and state.phase == "round"
    local kind = playing and (mine.held ~= "" and mine.held or mine.fx) or ""
    local power = POWERS[kind]
    slot.Visible = power ~= nil
    bindPower(playing and mine.held ~= "" or false)
    if not power then return end
    slotEdge.Color = power[3]
    slotIcon.Image = ART .. "power_" .. kind:lower() .. ".png"
    slotName.Text = power[1]
    if mine.held ~= "" then
        slotHint.Text = (touch and "Tap USE: " or "Press E: ") .. power[2]
    else
        slotHint.Text = math.ceil(mine.fxLeft) .. "s left"
    end
end

-- What power-ups look like in the world (only drawn on your computer): the floating ones
-- spin and bob, a Propeller marble gets a spinning rotor, and Turbo leaves a trail of fire.
local Templates = game:GetService("ReplicatedStorage"):WaitForChild("PowerUps")
local rotors = {}
local function powerLooks(now)
    local floating = workspace:FindFirstChild("PowerUps")
    if floating then
        for i, model in ipairs(floating:GetChildren()) do
            local base = model:GetPivot().Position
            local y = 1.9 + math.sin(now * 2.5 + base.X) * 0.25
            model:PivotTo(CFrame.new(base.X, y, base.Z) * CFrame.Angles(0, now * 2 + base.Z, 0))
        end
    end
    local folder = workspace:FindFirstChild("Marbles")
    if not folder then return end
    local fx = {}
    for _, r in ipairs(state.board or {}) do fx[r.name] = r.fx end
    for _, m in ipairs(folder:GetChildren()) do
        local fire = m:FindFirstChild("TurboFire")
        if fx[m.Name] == "Turbo" and not fire then
            fire = make("Fire", { Name = "TurboFire", Size = 5, Heat = 6 }, m)
        end
        if fire then fire.Enabled = fx[m.Name] == "Turbo" end
        local rotor = rotors[m]
        if fx[m.Name] == "Propeller" then
            if not rotor then
                rotor = Templates.Rotor:Clone()
                rotor.Parent = workspace
                rotors[m] = rotor
            end
            rotor:PivotTo(CFrame.new(m.Position + Vector3.new(0, m.Size.Y / 2 + 0.55, 0)) * CFrame.Angles(0, now * 22, 0))
        elseif rotor then
            rotor:Destroy()
            rotors[m] = nil
        end
    end
    for m, rotor in pairs(rotors) do
        if not m.Parent then rotor:Destroy() rotors[m] = nil end
    end
end

-- Name tags: drawn here, so yours can say YOU and show what everyone is (zombie, IT...).
local tags = {}
local function nameTags()
    local folder = workspace:FindFirstChild("Marbles")
    if not folder then return end
    local roles = {}
    for _, r in ipairs(state.board or {}) do roles[r.name] = r end
    for _, m in ipairs(folder:GetChildren()) do
        local t = tags[m]
        if not t or not t.Parent then
            local bb = make("BillboardGui", { Name = "Tag", Size = UDim2.fromOffset(160, 20), StudsOffset = Vector3.new(0, 2.2, 0),
                                              AlwaysOnTop = true, MaxDistance = 120 }, m)
            t = text({ Size = UDim2.fromScale(1, 1), TextSize = 15, TextStrokeTransparency = 0.3, Text = "" }, bb)
            tags[m] = t
        end
        local mine = m:GetAttribute("UserId") == me.UserId
        local r = roles[m.Name]
        local role = r and ROLE[r.role]
        t.Text = mine and "YOU" or (m.Name:gsub(" %(bot%)", ""))
        t.TextColor3 = (role and r.role ~= "out" and role[2]) or (mine and Color3.fromRGB(255, 225, 60)) or WHITE
    end
end

local lastTags = 0
RunService.RenderStepped:Connect(function(dt)
    hudClock = hudClock + math.min(dt or 0, 0.25)
    local now = hudClock
    -- Fit everything to the screen.
    local vp = screenSize()
    local W, H = vp.X, vp.Y
    local compact = touch or H < 600
    local s = math.clamp(math.min(W / 1100, H / 620), 0.72, 1.4)
    if compact then s = math.clamp(math.min(W / 1150, H / 620), 0.7, 1) end
    if compact ~= view.compact then view.compact = compact drawBoard() end
    view.s = s
    for _, sc in pairs(scales) do sc.Scale = s end
    statusBox.Position = UDim2.new(0.5, 0, 0, 16 + 58 * s)   -- (just under the mode box, whatever its size)
    -- Feed: top left, under the menu buttons (phones) and below the mode and status boxes.
    feedBox.Position = UDim2.fromOffset(12, compact and math.max(touch and 100 or 60, 114 * s) or 60)
    feedBox.Size = UDim2.fromOffset(compact and 260 or 330, (compact and 3 or FEED_MAX) * 34)
    -- Banner: in the middle of the screen on a phone, smaller, between the stick and the jump button.
    banner.Size = UDim2.fromOffset(compact and 440 or 500, 104)
    banner.Position = UDim2.new(0.5, 0, compact and 0.45 or 0.64, 0)
    -- Vote cards and your power-up: bottom middle, shrunk to fit between the touch controls
    -- (or lifted above them when there isn't room).
    for _, f in ipairs({ voteRow, slot }) do
        local width = f == voteRow and 660 or 270
        local fs, lift = s, 44
        if touch then
            fs = math.min(s, (W - 2 * CONTROLS) / width)
            if fs < 0.45 then fs, lift = math.min(s, (W - 24) / width), CONTROLS end   -- (a very narrow screen)
        end
        scales[f].Scale = fs
        f.Position = UDim2.new(0.5, 0, 1, -lift)
    end
    powerLooks(now)
    -- The clock counts down smoothly between updates.
    local left = math.max(0, math.ceil((state.time or 0) - (now - stateAt)))
    timer.Text = state.phase == "finished" and "" or string.format("%d:%02d", math.floor(left / 60), left % 60)
    timer.TextColor3 = (state.phase == "round" and left <= 10) and Color3.fromRGB(255, 80, 70) or WHITE
    -- Banner: fades in, stays, fades out.
    local age = now - bannerBorn
    local life = compact and BANNER_LIFE_COMPACT or BANNER_LIFE
    banner.Visible = age < life
    if banner.Visible then
        local a = math.min(1, age / 0.25, (life - age) / 0.6)
        banner.BackgroundTransparency = 1 - 0.9 * a
        bannerEdge.Transparency = 1 - a
        bannerTitle.TextTransparency = 1 - a
        bannerSub.TextTransparency = 1 - a
    end
    -- Feed.
    for i, row in ipairs(feedRows) do
        local f = feed[i]
        local fage = f and now - f.born or 99
        row.frame.Visible = fage < FEED_LIFE and (i <= 3 or not compact)
        if row.frame.Visible then
            local a = math.min(1, (FEED_LIFE - fage) / 0.6)
            row.text.Text = f.text
            row.frame.Size = UDim2.fromOffset(compact and 260 or 330, 30)
            row.text.TextTransparency = 1 - a
            row.frame.BackgroundTransparency = 1 - 0.75 * a
            row.bar.BackgroundColor3 = state.accent
            row.bar.BackgroundTransparency = 1 - a
        end
    end
    if now - lastTags > 0.25 then
        lastTags = now
        nameTags()
    end
end)
'''


def build():
    b = Builder()
    kids = []

    # ---- Arena: a round floor floating in the sky, a hill with ramps, bumpers and jump pads.
    steel = (0.62, 0.64, 0.7)
    floor = b.node("Floor", shape="Cylinder", pos=(0, -1, 0), size=(96, 2, 96), color=(1, 1, 1),
                   material="SmoothPlastic", children=[skin(b, "floor.png", 0.25)])
    rim = b.node("Rim", shape="Cylinder", pos=(0, -1.6, 0), size=(98, 1.4, 98), color=(0.85, 0.12, 0.12),
                 material="Metal")
    hill = b.node("Hill", shape="Cylinder", pos=(0, 1.25, 0), size=(20, 2.5, 20), color=(1, 1, 1),
                  material="SmoothPlastic", children=[skin(b, "hill.png", 0.3)])
    zone = b.node("HillZone", shape="Cylinder", pos=(0, 2.56, 0), size=(18, 0.08, 18), color=(1, 1, 1),
                  material="Neon", collide=False, transparency=1.0)
    ramps = []
    run, rise = 11.0, 2.5
    length = math.hypot(run, rise)
    tilt = math.degrees(math.atan2(rise, run))
    mid = 10 + run / 2
    for i, (dx, dz) in enumerate(((1, 0), (-1, 0), (0, 1), (0, -1))):
        # Each ramp slopes down from the hill's edge to the floor.
        if dx:
            rot, size = (0, 0, -tilt * dx), (length, 0.6, 7)
        else:
            rot, size = (tilt * dz, 0, 0), (7, 0.6, length)
        ramps.append(b.node(f"Ramp{i + 1}", pos=(dx * mid, rise / 2 - 0.3, dz * mid), size=size, rot=rot,
                            color=(1, 1, 1), material="SmoothPlastic", children=[skin(b, "ramp.png", 0.3)]))
    bumpers = []
    for i in range(4):
        a = math.radians(45 + 90 * i)
        bumpers.append(b.node(f"Bumper{i + 1}", shape="Cylinder", pos=(math.cos(a) * 30, 1.5, math.sin(a) * 30),
                              size=(4, 3, 4), color=(1, 0.35, 0.75), material="Neon", elasticity=1.0))
    pads = []
    for i in range(4):
        a = math.radians(90 * i + 22)
        pads.append(b.node(f"JumpPad{i + 1}", shape="Cylinder", pos=(math.cos(a) * 38, 0.1, math.sin(a) * 38),
                           size=(5, 0.2, 5), color=(0.25, 1, 0.4), material="Neon", collide=False))
    # Low walls on some of the edge, with gaps to fall through.
    walls = []
    for i in range(8):
        a = math.radians(i * 45 + 22.5)
        walls.append(b.node(f"EdgeWall{i + 1}", pos=(math.cos(a) * 47.2, 0.6, math.sin(a) * 47.2), size=(1, 1.2, 14),
                            rot=(0, -math.degrees(a), 0), color=(0.85, 0.12, 0.12), material="Metal"))
    arena = b.model("Sky Arena", [floor, rim, hill, zone,
                                  b.model("Ramps", ramps), b.model("Bumpers", bumpers),
                                  b.model("JumpPads", pads), b.model("EdgeWalls", walls)])
    # The maps: each round plays on one from Maps (see the BearingBash script for what a map
    # needs). "Hidden Maps" is for maps that aren't ready, or kept for later: never played.
    kids.append(b.model("Maps", [arena]))
    kids.append(b.model("Hidden Maps", []))

    # ---- Lobby: a walled round platform behind the arena, with a vote pad per mode.
    lz = 130
    lfloor = b.node("Floor", shape="Cylinder", pos=(0, -1, lz), size=(44, 2, 44), color=(1, 1, 1),
                    material="SmoothPlastic", children=[skin(b, "lobby.png", 0.3)])
    lwalls = []
    for i in range(16):
        a = math.radians(i * 22.5)
        lwalls.append(b.node(f"Wall{i + 1}", pos=(math.cos(a) * 22.3, 1.5, lz + math.sin(a) * 22.3), size=(1, 3, 9),
                             rot=(0, -math.degrees(a), 0), color=(0.85, 0.12, 0.12), material="Metal",
                             transparency=0.2))
    vote = []
    for i, key in enumerate(("GemRush", "Zombies", "Tag", "King", "LastRolling")):
        a = math.radians(-90 + i * 72)
        vote.append(b.node(key, shape="Cylinder", pos=(math.cos(a) * 12, 0.15, lz + math.sin(a) * 12),
                           size=(7, 0.3, 7), color=(1, 1, 1), material="Neon", collide=False))
    kids.append(b.model("Lobby", [lfloor, b.model("Lobby walls", lwalls), b.model("VotePads", vote)]))

    # ---- The bench: where everyone's character waits, high up and out of sight.
    bench = [b.node("BenchFloor", pos=(0, 399.5, -300), size=(30, 1, 30), color=(0.5, 0.5, 0.55)),
             b.node("SpawnLocation", pos=(0, 400.1, -300), size=(4, 0.2, 4), color=(0.3, 0.8, 0.4), material="Neon")]
    for i, (x, z, sx, sz) in enumerate(((15, 0, 1, 30), (-15, 0, 1, 30), (0, 15, 30, 1), (0, -15, 30, 1))):
        bench.append(b.node(f"BenchWall{i + 1}", pos=(x, 402, -300 + z), size=(sx, 4, sz), transparency=0.5))
    kids.append(b.model("Bench", bench))

    # ---- Decoration: floating steel nuts and bolts around the arena.
    deco = []
    for i in range(10):
        a = math.radians(i * 36 + 10)
        r = 70 + (i % 3) * 12
        y = -14 + (i % 4) * 9
        deco.append(b.node(f"Nut{i + 1}", shape="Cylinder", pos=(math.cos(a) * r, y, math.sin(a) * r),
                           size=(8, 3, 8), rot=(20 * (i % 3), i * 17, 35), color=steel, material="Metal"))
    kids.append(b.model("Scenery", deco))

    kids.append(b.script(SERVER, "BearingBash"))
    kids.append(b.model("ReplicatedStorage", [b.node("MarbleInput", kind="Remote"), b.node("BashHud", kind="Remote"),
                                                b.node("UsePower", kind="Remote"), power_ups(b), gems(b)],
                        visible=False))
    kids.append(b.model("StarterPlayer", [
        b.model("StarterPlayerScripts", [b.script(CLIENT, "MarbleControls", local=True)], visible=False,
                attrs=[attr_s("RobloxClass", "StarterPlayerScripts")]),
    ], visible=False))

    env = {"clockTime": 14.5, "sunAzimuth": 120, "sunElevation": 55, "sunColor": [1, 0.96, 0.9],
           "sunIntensity": 1.6, "skyZenith": [0.18, 0.42, 0.85], "skyHorizon": [0.7, 0.85, 1.0],
           "fogColor": [0.75, 0.85, 1.0], "fogDensity": 0.003, "bloomIntensity": 0.6, "cloudCover": 0.35}
    # The Follow camera (Studio: Player panel > Camera Type): it swings behind your marble by itself.
    world = {"deathStyle": 0, "gore": 0, "dismemberment": False, "fallDamage": False, "cameraType": "Follow"}
    info = {"title": "Ball Bearing Bash", "author": "Guts and Bolts",
            "description": "Roll, bump and bash as a steel marble! Vote for Gem Rush, Zombie Marbles, Marble Tag, "
                           "King of the Hill or Last Marble Rolling. Bots join in when there aren't enough players.",
            # Its id on the server: open this file in Studio as the Guts account and Save / Publish
            # update the live game (anyone else publishes their own copy).
            "published": "game-ball-bearing-bash"}
    doc = {"format": "GutsAndBolts", "version": 2, "info": info, "world": world, "environment": env,
           "workspace": {"id": 1, "name": "Workspace", "kind": "Model", "pos": [0, 0, 0], "rot": [0, 0, 0],
                         "size": [1, 1, 1], "children": kids}}
    path = ROOT / "games/Ball Bearing Bash.gbscene"
    path.write_text(json.dumps(doc, indent=2))
    print("wrote", path.relative_to(ROOT))


if __name__ == "__main__":
    build()
