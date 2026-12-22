#!/usr/bin/env python3
"""Builds the sample game games/Ball Bearing Bash.gbscene (run from the repository root):
    python3 tools/make_ball_bearing_bash.py

Ball Bearing Bash is a marble party game: every player rolls around as a steel ball
bearing. Between rounds everyone waits in the lobby and rolls onto a pad to vote for
the next mode: Gem Rush, Zombie Marbles, Marble Tag, King of the Hill or Last Marble
Rolling. Bots fill the game up so it's fun on your own too.

All of the game is plain Lua inside the place (the BearingBash script and the
MarbleControls LocalScript), so a creator can open it in Studio and change anything.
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

local arena = workspace.Arena
local lobby = workspace.Lobby
local CENTER = arena.Floor.Position + Vector3.new(0, arena.Floor.Size.Y / 2, 0)   -- middle of the floor's top
local ARENA_R = arena.Floor.Size.X / 2
local LOBBY = lobby.Floor.Position + Vector3.new(0, lobby.Floor.Size.Y / 2, 0)
local LOBBY_R = lobby.Floor.Size.X / 2 - 2
local HILL = arena.Hill
local HILL_TOP = HILL.Position.Y + HILL.Size.Y / 2
local HILL_R = HILL.Size.X / 2
local zone = arena.HillZone

local folder = Instance.new("Folder")
folder.Name = "Marbles"
folder.Parent = workspace
local gemFolder = Instance.new("Folder")
gemFolder.Name = "Gems"
gemFolder.Parent = workspace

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
    if m.tag then m.tag.Text = m.name .. (phase == "round" and ("  " .. math.floor(value)) or "") end
end

-- A marble's look: its own design, or the zombie / IT one while it has that role.
local function paint(m, design)
    local sa = m.part:FindFirstChildOfClass("SurfaceAppearance")
    if sa then sa.ColorMap = ART .. "marble_" .. (design or m.design) .. ".png" end
end

local function place(m, at)
    m.part.CFrame = CFrame.new(at + Vector3.new(0, RADIUS + 0.5, 0))
    m.part.AssemblyLinearVelocity = Vector3.new(0, 0, 0)
    m.part.AssemblyAngularVelocity = Vector3.new(0, 0, 0)
end

local function makePart(m, at)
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
    sa.Parent = p
    p.Parent = folder
    local bb = Instance.new("BillboardGui")
    bb.Size = UDim2.fromOffset(200, 28)
    bb.StudsOffset = Vector3.new(0, RADIUS + 1.6, 0)
    bb.AlwaysOnTop = true
    bb.Parent = p
    local t = Instance.new("TextLabel")
    t.Size = UDim2.fromScale(1, 1)
    t.BackgroundTransparency = 1
    t.TextColor3 = Color3.new(1, 1, 1)
    t.TextStrokeTransparency = 0.3
    t.TextScaled = true
    t.Font = Enum.Font.GothamBold
    t.Text = m.name
    t.Parent = bb
    m.part, m.tag = p, t
    -- Players find their own marble by this (MarbleControls follows it with the camera).
    if m.player then p:SetAttribute("UserId", m.player.UserId) end
end

local nextDesign = math.random(0, #DESIGNS - 1)
local function addMarble(key, name, player)
    nextDesign = nextDesign % #DESIGNS + 1
    local m = { key = key, name = name, player = player, bot = player == nil, design = DESIGNS[nextDesign],
                move = Vector3.new(0, 0, 0), jump = false, jumpCool = 0, score = 0, speed = 1,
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
    local g = Instance.new("Part")
    g.Name = gold and "GoldGem" or "Gem"
    g.Anchored = true
    g.CanCollide = false
    g.Material = Enum.Material.Neon
    g.Color = gold and Color3.fromRGB(255, 200, 40) or Color3.fromRGB(80, 230, 255)
    g.Size = gold and Vector3.new(1.8, 1.8, 1.8) or Vector3.new(1.2, 1.2, 1.2)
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
            if base then g.CFrame = CFrame.new(base + Vector3.new(0, math.sin(t * 3 + base.X) * 0.3, 0)) * CFrame.Angles(0.6, t * 2, 0.6) end
            for _, m in ipairs(list()) do
                if inGame(m) and (m.part.Position - g.Position).Magnitude < RADIUS + 1.2 then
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
        Gui.Message(first.name .. " is the first ZOMBIE! Roll away!", 4)
    end,
    lateJoin = function(m) m.zombie = true paint(m, "zombie") m.speed = 1.15 end,
    tick = function(dt)
        for _, m in ipairs(survivors()) do setScore(m, m.score + dt) end   -- a point a second for staying alive
        if #survivors() == 0 then roundLeft = 0 end
        Gui.Label("Who", "Survivors left: " .. #survivors())
    end,
    touch = function(a, b)
        if a.zombie == b.zombie then return end
        local z, h = a.zombie and a or b, a.zombie and b or a
        h.zombie = true
        h.speed = 1.15
        paint(h, "zombie")
        setScore(z, z.score + 5)
        Sounds.Play("hit_flesh", h.part.Position) sound("vote", h.part.Position, 0.6)
        Gui.Message(z.name .. " turned " .. h.name .. " into a zombie!", 2)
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
    if from then Gui.Message(from.name .. " tagged " .. m.name .. "! " .. m.name .. " is IT!", 2) end
end
MODES.Tag = {
    name = "Marble Tag",
    how = "The red marble is IT. Bump someone to pass it on! You score for every second you're not IT.",
    pad = IT,
    start = function()
        local all = list()
        makeIt(all[math.random(1, #all)])
        Gui.Message(itMarble().name .. " is IT! Roll away!", 4)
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
        if it then Gui.Label("Who", it.name .. " is IT") end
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
        zone.Transparency = 0.35
    end,
    tick = function(dt)
        local kings = {}
        for _, m in ipairs(list()) do
            if inGame(m) and onHill(m) then table.insert(kings, m) end
        end
        -- Alone on the hill scores double.
        for _, m in ipairs(kings) do setScore(m, m.score + dt * (#kings == 1 and 2 or 1)) end
        if #kings == 1 then
            Gui.Label("Who", kings[1].name .. " is KING (double points)")
            zone.Color = Color3.fromRGB(255, 200, 40)
        else
            Gui.Label("Who", #kings == 0 and "The hill is empty!" or (#kings .. " marbles on the hill"))
            zone.Color = Color3.fromRGB(255, 255, 255)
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
            for _, r in ipairs(arena.Ramps:GetChildren()) do
                local foot = r.Position + flat(r.Position - CENTER).Unit * 6
                local d = (foot - m.part.Position).Magnitude
                if d < bestD then best, bestD = foot, d end
            end
            if best and bestD > 4 then return toward(m, best) end
        end
        return toward(m, top)
    end,
    finish = function()
        zone.Transparency = 1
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
        Gui.Label("Who", "Still rolling: " .. #left)
    end,
    fell = function(m)
        m.out = true
        return true   -- (stays out: back to the lobby to watch)
    end,
    bot = function(m)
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
        local bb = Instance.new("BillboardGui")
        bb.Size = UDim2.fromOffset(220, 48)
        bb.StudsOffset = Vector3.new(0, 3.2, 0)
        bb.Parent = pad
        local t = Instance.new("TextLabel")
        t.Size = UDim2.fromScale(1, 1)
        t.BackgroundTransparency = 1
        t.TextColor3 = Color3.new(1, 1, 1)
        t.TextStrokeTransparency = 0.2
        t.TextScaled = true
        t.Font = Enum.Font.GothamBold
        t.Text = MODES[key].name
        t.Parent = bb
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
        pad.label.Text = MODES[key].name .. (votes[key] > 0 and ("  (" .. votes[key] .. ")") or "")
    end
    return votes
end

-- ------------------------------------------------------------------ physics, every frame
local rayParams = RaycastParams.new()
rayParams.FilterType = Enum.RaycastFilterType.Exclude
rayParams.FilterDescendantsInstances = { folder, gemFolder }

local function grounded(m)
    return workspace:Raycast(m.part.Position, Vector3.new(0, -(RADIUS + 0.45), 0), rayParams) ~= nil
end

local function fellOff(m)
    local stayOut = mode and mode.fell and phase == "round" and not m.out and mode.fell(m)
    if m.lastHit and os.clock() - m.lastHitTime < 4 and m.lastHit ~= m and alive(m.lastHit) then
        Gui.Message(m.lastHit.name .. " knocked " .. m.name .. " off!", 2)
        if phase == "round" and mode ~= MODES.Zombies then setScore(m.lastHit, m.lastHit.score + 3) end
    end
    m.lastHit = nil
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
    if m.bot then botThink(m, dt) end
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
        local accel = (onGround and PUSH or AIR_PUSH) * m.speed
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
    p.AssemblyLinearVelocity = v
    -- Spin like it's rolling (so you can see which way it's going).
    if onGround then
        local fv = flat(v)
        p.AssemblyAngularVelocity = Vector3.new(fv.Z, 0, -fv.X) / RADIUS
    end
    -- Bumpers and jump pads.
    for _, b in ipairs(arena.Bumpers:GetChildren()) do
        local off = flat(p.Position - b.Position)
        if off.Magnitude < b.Size.X / 2 + RADIUS + 0.3 and math.abs(p.Position.Y - b.Position.Y) < b.Size.Y / 2 + RADIUS then
            p.AssemblyLinearVelocity = off.Unit * BUMPER_KICK + Vector3.new(0, 8, 0)
            sound("bumper", p.Position)
        end
    end
    for _, pad in ipairs(arena.JumpPads:GetChildren()) do
        if flat(p.Position - pad.Position).Magnitude < pad.Size.X / 2 and math.abs(p.Position.Y - pad.Position.Y) < RADIUS + 0.6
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
            local close = (a.part.Position - b.part.Position).Magnitude < RADIUS * 2 + 0.35
            if close and not touching[key] then
                local now = os.clock()
                local hit = (a.part.AssemblyLinearVelocity - b.part.AssemblyLinearVelocity).Magnitude
                if hit > 6 then Sounds.Play("hit_glass", (a.part.Position + b.part.Position) / 2, math.min(1, hit / 40)) end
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
    if phase == "round" and mode and mode.tick then mode.tick(dt) end
end)

-- ------------------------------------------------------------------ rounds
local function clock(s)
    s = math.max(0, math.ceil(s))
    return string.format("%d:%02d", math.floor(s / 60), s % 60)
end

local function toLobby()
    for _, m in ipairs(list()) do
        m.out, m.zombie, m.it, m.speed = false, false, false, 1
        paint(m)
        place(m, randomSpot(LOBBY, LOBBY_R - 4))
    end
end

local lastMode = nil
while true do
    -- Lobby: vote by rolling onto a pad.
    phase = "lobby"
    toLobby()
    for _, m in ipairs(list()) do setScore(m, 0) end
    Gui.Label("Who")
    Gui.Message("Roll onto a pad to vote for the next game!", 4)
    local left = LOBBY_SECONDS
    local votes = {}
    while left > 0 do
        votes = countVotes()
        Gui.Label("Mode", "Next game in " .. clock(left) .. "  (roll onto a pad to vote)")
        task.wait(0.25)
        left = left - 0.25
    end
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

    -- The round.
    mode = MODES[pick]
    phase = "round"
    for _, m in ipairs(list()) do
        m.out = false
        setScore(m, 0)
        place(m, arenaSpot() - Vector3.new(0, RADIUS + 0.5, 0))
    end
    Gui.Message(mode.name .. "!  " .. mode.how, 6)
    sound("vote")
    if mode.start then mode.start() end
    roundLeft = ROUND_SECONDS
    while roundLeft > 0 do
        Gui.Label("Mode", mode.name .. "   " .. clock(roundLeft))
        task.wait(0.25)
        roundLeft = roundLeft - 0.25
    end
    local winners, line = mode.finish()
    for _, name in ipairs(winners) do
        for _, m in pairs(marbles) do
            if m.name == name and m.player then
                local s = stats(m.player)
                s.Wins.Value = s.Wins.Value + 1
            end
        end
    end
    Gui.Label("Mode", mode.name .. "   finished!")
    Gui.Label("Who")
    Gui.Message(line, 6)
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
-- The camera follows your marble; drag to look around like normal.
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
    down.FilterDescendantsInstances = { folder }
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
    arena = b.model("Arena", [floor, rim, hill, zone,
                              b.model("Ramps", ramps), b.model("Bumpers", bumpers),
                              b.model("JumpPads", pads), b.model("EdgeWalls", walls)])
    kids.append(arena)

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
    kids.append(b.model("ReplicatedStorage", [b.node("MarbleInput", kind="Remote")], visible=False))
    kids.append(b.model("StarterPlayer", [
        b.model("StarterPlayerScripts", [b.script(CLIENT, "MarbleControls", local=True)], visible=False,
                attrs=[attr_s("RobloxClass", "StarterPlayerScripts")]),
    ], visible=False))

    env = {"clockTime": 14.5, "sunAzimuth": 120, "sunElevation": 55, "sunColor": [1, 0.96, 0.9],
           "sunIntensity": 1.6, "skyZenith": [0.18, 0.42, 0.85], "skyHorizon": [0.7, 0.85, 1.0],
           "fogColor": [0.75, 0.85, 1.0], "fogDensity": 0.003, "bloomIntensity": 0.6, "cloudCover": 0.35}
    world = {"deathStyle": 0, "gore": 0, "dismemberment": False, "fallDamage": False}
    info = {"title": "Ball Bearing Bash", "author": "Guts and Bolts",
            "description": "Roll, bump and bash as a steel marble! Vote for Gem Rush, Zombie Marbles, Marble Tag, "
                           "King of the Hill or Last Marble Rolling. Bots join in when there aren't enough players."}
    doc = {"format": "GutsAndBolts", "version": 2, "info": info, "world": world, "environment": env,
           "workspace": {"id": 1, "name": "Workspace", "kind": "Model", "pos": [0, 0, 0], "rot": [0, 0, 0],
                         "size": [1, 1, 1], "children": kids}}
    path = ROOT / "games/Ball Bearing Bash.gbscene"
    path.write_text(json.dumps(doc, indent=2))
    print("wrote", path.relative_to(ROOT))


if __name__ == "__main__":
    build()
