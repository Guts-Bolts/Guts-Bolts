#include "../core/FrameProfile.h"
#include <optional>
#include "ScriptEngine.h"
#include "ScriptHistory.h"
#include "SpatialQueries.h"
#include "Shapecasts.h"
#include "Experiments.h"
#include "Drawings.h"
#include "LuaRealism.h"
#include "StandInsLive.h"
#include "LuauLibs.h"
#include "RobloxMembers.h"
#include "AvatarScript.h"
#include "LuaDisasters.h"
#include "ServerMemory.h"
#include "../core/Pad.h"
#include "../core/Account.h"
#include "../online/OnlineClient.h"
#include "../online/AssetCache.h"
#include "../online/MemoryStore.h"
#include "../online/Protocol.h"
#include "../core/TextFilter.h"
#include "../scene/Serializer.h"
#include <cctype>
#include <sstream>
#include <fstream>
#include "LuaApi.h"
#include "Luau.h"
#include "../scene/Scene.h"
#include "../scene/SceneNode.h"
#include "../core/Log.h"
#include "../core/Paths.h"
#include "../scene/Effects.h"
#include "../scene/Blast.h"
#include "../scene/Physics.h"
#include "../core/Audio.h"
#include "../scene/SoundMix.h"
#include "../game/GameGui.h"

#include <imgui.h>
#include <glm/glm.hpp>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <random>

namespace {

// Lua code that builds the friendly Roblox-style globals on top of the C API.
const char* kPrelude = R"LUA(
-- Enum.KeyCode.E -> "E", Enum.Material.Neon -> "Neon", Enum.UserInputType.Keyboard -> "Keyboard"
-- Enum values remain strings for compatibility with the existing property bindings,
-- but categories also expose GetEnumItems(), which older Roblox scripts use to pick
-- a random Material / Font / MeshType. Previously Enum.Material.Neon worked while
-- Enum.Material:GetEnumItems() crashed because the category had no method.
local enumItems = {
    Material = {
        "Plastic", "SmoothPlastic", "Neon", "Wood", "WoodPlanks", "Marble", "Slate",
        "Concrete", "Granite", "Brick", "Pebble", "Cobblestone", "Rock", "Sandstone",
        "Basalt", "CrackedLava", "Limestone", "Pavement", "Mud", "Ground", "Grass",
        "LeafyGrass", "Sand", "Snow", "Ice", "Glacier", "Salt", "Water", "Fabric",
        "Foil", "Metal", "DiamondPlate", "CorrodedMetal", "Rust", "Glass",
    },
    MeshType = { "Head", "Torso", "Wedge", "Sphere", "Cylinder", "Brick", "FileMesh" },
    HumanoidRigType = { "B6", "B15" },
    Font = { "Legacy", "Arial", "ArialBold", "SourceSans", "SourceSansBold",
        "SourceSansLight", "SourceSansItalic", "Bodoni", "Garamond", "Cartoon",
        "Code", "Highway", "SciFi", "Fantasy", "Antique" },
}
Enum = setmetatable({}, { __index = function(t, category)
    local e = setmetatable({}, { __index = function(_, name)
        if name == "GetEnumItems" then
            return function()
                local names = enumItems[category] or {}
                local result = {}
                for i, item in ipairs(names) do result[i] = item end
                return result
            end
        end
        -- Body types are called B6 / B15 here; scripts made for Roblox still say R6 / R15.
        if category == "HumanoidRigType" then
            if name == "R6" then return "B6" elseif name == "R15" then return "B15" end
        end
        return name
    end })
    rawset(t, category, e)
    return e
end })

task = { wait = __gb_wait, spawn = __gb_spawn, delay = __gb_delay, defer = __gb_spawn }
wait, spawn, delay = task.wait, task.spawn, task.delay

-- Return the current mouse position in viewport pixels as a Vector2.
-- Kept separate from Player:GetMouse(), which exposes legacy raycasting and input events.
function getmouse()
    return __gb_mousePosition()
end

-- ColorSequence / NumberSequence: a colour or number that changes along a Trail or
-- Beam. ColorSequence.new(c), .new(c0, c1) or .new({ ColorSequenceKeypoint.new(t, c), ... })
local function keypoint(kind)
    local meta = { __type = kind, __tostring = function(k) return tostring(k.Time) .. " " .. tostring(k.Value) end }
    return { new = function(t, v, envelope)
        return setmetatable({ Time = tonumber(t) or 0, Value = v, Envelope = envelope or 0 }, meta)
    end }
end
ColorSequenceKeypoint, NumberSequenceKeypoint = keypoint("ColorSequenceKeypoint"), keypoint("NumberSequenceKeypoint")
local function sequence(kind, Key)
    local meta = { __type = kind, __tostring = function(q)
        local t = {}
        for i, k in ipairs(q.Keypoints) do t[i] = tostring(k) end
        return table.concat(t, " ")
    end }
    return { new = function(a, b)
        local kp
        if type(a) == "table" and getmetatable(a) == nil then kp = a                 -- a list of keypoints
        elseif b ~= nil then kp = { Key.new(0, a), Key.new(1, b) }                 -- from a to b
        else kp = { Key.new(0, a), Key.new(1, a) } end                              -- the same all along
        return setmetatable({ Keypoints = kp }, meta)
    end }
end
ColorSequence = sequence("ColorSequence", ColorSequenceKeypoint)
NumberSequence = sequence("NumberSequence", NumberSequenceKeypoint)

-- NumberRange.new(min, max): a ParticleEmitter's Lifetime, Speed, Rotation and RotSpeed
-- (each particle gets a random number in it). NumberRange.new(n) is just n.
local rangeMeta = { __type = "NumberRange",
    __tostring = function(r) return tostring(r.Min) .. " " .. tostring(r.Max) end,
    __eq = function(a, b) return a.Min == b.Min and a.Max == b.Max end }
NumberRange = { new = function(min, max)
    min = tonumber(min)
    if min == nil then error("NumberRange.new needs a number", 2) end
    max = max == nil and min or tonumber(max)
    if max == nil then error("NumberRange.new needs numbers", 2) end
    if max < min then error("NumberRange.new: the minimum (" .. min .. ") is bigger than the maximum (" .. max .. ")", 2) end
    return setmetatable({ Min = min, Max = max }, rangeMeta)
end }

-- Players are tables with an object behind them (__node), so `player.leaderstats`
-- and `folder.Parent = player` work like Roblox.
local playerNode, setRespawn = __gb_playerNode, __gb_setRespawn
-- player.PlayerGui: UI only that player sees. (Looking something up in it that isn't there
-- looks in StarterGui too, so `PlayerGui.MainGui` finds the StarterGui's MainGui.)
local playerGuiOf = __gb_playerGui
local charSignals, setTeam = __gb_charSignals, __gb_setTeam
local applyTeam, teamByColor   -- (Teams, below)
-- Game UI lives in a folder called StarterGui (game.StarterGui, player.PlayerGui).
local function uiFolder()
    local f = workspace:FindFirstChild("StarterGui")
    if not f then
        f = Instance.new("Folder")
        f.Name = "StarterGui"
        f.Parent = workspace
    end
    return f
end
-- PlayerScripts.ControlScript is a compatibility placeholder for old LocalScripts.
-- Guts & Bolts' actual movement controller is native; toggling this empty stub does
-- not disable native controls, but it lets legacy scripts inspect/toggle the old path.
local function playerScripts(t)
    local f = rawget(t, "__PlayerScripts")
    if f and f.Parent then return f end
    f = Instance.new("Folder")
    f.Name = "PlayerScripts"
    f.Parent = rawget(t, "__node")
    local controller = Instance.new("LocalScript")
    controller.Name = "ControlScript"
    controller.Disabled = false
    controller.Parent = f
    rawset(t, "__PlayerScripts", f)
    return f
end
__gb_uiFolder = uiFolder
local joinData = __gb_joinData
local function getJoinData(self) return joinData(rawget(self, "Name")) end
-- player.CameraMode (Enum.CameraMode.Classic / LockFirstPerson), CameraMinZoomDistance and
-- CameraMaxZoomDistance live in the engine (the camera uses them; the host sends a
-- joined player's to them).
local camOpt, setCamOpt = __gb_camOpt, __gb_setCamOpt
local cameraOptions = { CameraMode = true, CameraMinZoomDistance = true, CameraMaxZoomDistance = true }
local getMouse  -- filled in below, after Ray and the legacy raycast helpers exist
local makeChatted   -- player.Chatted: a signal made the first time a script asks (luaSignal, below)
local playerMeta = {
    __index = function(t, k)
        if k == "Chatted" and makeChatted then local s = makeChatted() rawset(t, "Chatted", s) return s end
        if k == "PlayerGui" then return playerGuiOf(rawget(t, "Name")) end
        if k == "PlayerScripts" then return playerScripts(t) end
        -- player:WaitForChild("PlayerGui") / FindFirstChild: it's made the first time it's
        -- asked for, so looking it up has to make it too (or WaitForChild waits forever).
        if k == "FindFirstChild" or k == "WaitForChild" then
            local find = rawget(t, "__node")[k]
            return function(self, name, ...)
                if name == "PlayerGui" then return playerGuiOf(rawget(t, "Name")) end
                if name == "PlayerScripts" then return playerScripts(t) end
                return find(self, name, ...)
            end
        end
        if k == "FindFirstChildOfClass" or k == "FindFirstChildWhichIsA" then
            -- (PlayerGui and PlayerScripts are made the first time they're wanted)
            return function(self, cls, ...)
                if cls == "PlayerGui" then return playerGuiOf(rawget(self, "Name")) end
                if cls == "PlayerScripts" then return playerScripts(self) end
                local node = rawget(self, "__node")
                return node[k](node, cls, ...)
            end
        end
        if k == "GetMouse" then return function(self) return getMouse(self) end end
        if k == "GetJoinData" then return getJoinData end
        if k == "Team" or k == "TeamColor" or k == "Neutral" then return rawget(t, "__" .. k) end
        if cameraOptions[k] then return camOpt(rawget(t, "Name"), k) end
        return rawget(t, "__node")[k]
    end,
    __newindex = function(t, k, v)
        if cameraOptions[k] then setCamOpt(rawget(t, "Name"), k, v) return end
        if k == "RespawnLocation" and rawget(t, "__local") then setRespawn(v) end
        -- Teams, like Roblox: Team, TeamColor and Neutral keep each other right.
        if k == "Team" then applyTeam(t, v) return end
        if k == "TeamColor" then
            local team = teamByColor(v)
            if team then applyTeam(t, team) return end
            rawset(t, "__Team", nil)
            rawset(t, "__TeamColor", v)
            rawset(t, "__Neutral", false)
            setTeam(rawget(t, "Character"), false, nil, v)
            return
        end
        if k == "Neutral" then
            if v then applyTeam(t, nil) return end
            rawset(t, "__Neutral", false)
            setTeam(rawget(t, "Character"), false, rawget(t, "__Team"), rawget(t, "__TeamColor"))
            return
        end
        rawset(t, k, v)
    end,
    __tostring = function(t) return rawget(t, "Name") end,
}
local function makePlayer(name, character, id)
    -- (CharacterAdded fires on spawning and respawning, CharacterRemoving just before
    -- the old body goes: when you respawn or leave. The character is the same model.)
    local added, removing = charSignals(character)
    return setmetatable({ Name = name, DisplayName = name, UserId = id, Character = character,
                          CharacterAdded = added, CharacterRemoving = removing,
                          __Neutral = true, __TeamColor = Color3.new(1, 1, 1),   -- (hidden: setting them runs __newindex)
                          __node = playerNode(name) }, playerMeta)
end
-- A game server machine plays nobody: no LocalPlayer, only the people who join.
local LocalPlayer, playerList = nil, {}
if not __gb_noLocalPlayer then
    LocalPlayer = makePlayer(__gb_playerName, __gb_character, __gb_localUserId or 1)
    rawset(LocalPlayer, "Backpack", __gb_backpack)
    rawset(LocalPlayer, "__local", true)
    playerList = { LocalPlayer }
end
Players = { LocalPlayer = LocalPlayer, PlayerAdded = __gb_playerAdded,
            PlayerRemoving = __gb_playerRemoving }
-- Convenience alias for LocalScripts that use `LocalPlayer:GetMouse()` directly.
-- Dedicated server script worlds intentionally expose nil when no local player exists.
rawset(_G, "LocalPlayer", LocalPlayer)
function Players:GetPlayers()
    local t = {}
    for i, p in ipairs(playerList) do t[i] = p end
    return t
end
function Players:GetPlayerFromCharacter(model)
    if model == nil then return nil end
    for _, p in ipairs(playerList) do if p.Character == model then return p end end
    return nil
end
function Players:FindFirstChild(name)
    for _, p in ipairs(playerList) do if p.Name == name then return p end end
    return nil
end
-- Teams, like Roblox's Teams service: Team objects (Insert Object > Team) in a
-- folder called Teams, each with a TeamColor. Players join the AutoAssignable team
-- with the fewest people; set player.Team to move them.
Teams = { ClassName = "Teams", Name = "Teams" }
function Teams:GetTeams()
    local t, f = {}, workspace:FindFirstChild("Teams")
    if f then
        for _, c in ipairs(f:GetChildren()) do
            if c:GetAttribute("RobloxClass") == "Team" then t[#t + 1] = c end
        end
    end
    return t
end
function Teams:GetPlayersOnTeam(team)
    local t = {}
    for _, p in ipairs(playerList) do if rawget(p, "__Team") == team then t[#t + 1] = p end end
    return t
end
-- Setting a player's team (player.Team = ...) also sets their TeamColor and Neutral, and
-- tells the engine, which spawns them on their team's SpawnLocations (or Neutral ones).
applyTeam = function(p, team)
    if team ~= nil then
        rawset(p, "__Team", team)
        rawset(p, "__TeamColor", team:GetAttribute("TeamColor") or rawget(p, "__TeamColor"))
        rawset(p, "__Neutral", false)
    else
        rawset(p, "__Team", nil)
        rawset(p, "__Neutral", true)
    end
    setTeam(rawget(p, "Character"), rawget(p, "__Neutral"), rawget(p, "__Team"), rawget(p, "__TeamColor"))
end
local function sameColor(a, b)
    return a ~= nil and b ~= nil and math.abs(a.R - b.R) + math.abs(a.G - b.G) + math.abs(a.B - b.B) < 0.03
end
teamByColor = function(color)
    if color == nil then return nil end
    for _, team in ipairs(Teams:GetTeams()) do
        if sameColor(team:GetAttribute("TeamColor"), color) then return team end
    end
    return nil
end
local function autoTeam(p)
    local best, fewest = nil, math.huge
    for _, team in ipairs(Teams:GetTeams()) do
        if team:GetAttribute("AutoAssignable") ~= false then
            local n = #Teams:GetPlayersOnTeam(team)
            if n < fewest then best, fewest = team, n end
        end
    end
    applyTeam(p, best)
end
-- (A joined player's computer waits for the host to say which team we're on.)
if LocalPlayer and not __gb_clientMode then autoTeam(LocalPlayer) end
function __gb_hostTeam(team, neutral, color)
    if not LocalPlayer then return end
    rawset(LocalPlayer, "__Team", team)
    rawset(LocalPlayer, "__Neutral", neutral)
    rawset(LocalPlayer, "__TeamColor", color)
end
-- A character touched a SpawnLocation with AllowTeamChangeOnTouch.
function __gb_spawnTouched(character, color)
    local team = teamByColor(color)
    if team == nil then return end
    for _, p in ipairs(playerList) do
        if rawget(p, "Character") == character then
            if rawget(p, "__Team") ~= team then applyTeam(p, team) end
            return
        end
    end
end

-- Used by the engine when people join / leave a multiplayer game.
function __gb_addPlayer(name, character, id, backpack)
    local p = makePlayer(name, character, id)
    rawset(p, "Backpack", backpack)
    table.insert(playerList, p)
    autoTeam(p)
    return p
end
-- RemoteEvents hand over players by UserId. A joined player's computer only knows
-- itself, so anyone else arrives as a plain { Name, UserId } table.
function __gb_playerById(id, name)
    for _, p in ipairs(playerList) do if p.UserId == id then return p end end
    if id == nil or id == 0 then return nil end
    return { Name = name or "", DisplayName = name or "", UserId = id }
end
-- The player list (leaderboard) asks which team someone is on: name, r, g, b (nil = none).
function __gb_teamOf(name)
    for _, p in ipairs(playerList) do
        if p.Name == name then
            local team = rawget(p, "__Team")
            if team == nil or rawget(p, "__Neutral") then return nil end
            local ok, tname, c = pcall(function() return team.Name, team:GetAttribute("TeamColor") end)
            if not ok or tname == nil then return nil end
            c = c or rawget(p, "__TeamColor")
            if c and c.R then return tname, c.R, c.G, c.B end
            return tname, 1, 1, 1
        end
    end
    return nil
end
function __gb_removePlayer(name)
    for i, p in ipairs(playerList) do
        if p.Name == name then table.remove(playerList, i) return p end
    end
    return nil
end

RunService = { Heartbeat = __gb_heartbeat, RenderStepped = __gb_heartbeat,
               Stepped = __gb_heartbeat }
UserInputService = { InputBegan = __gb_inputBegan, InputEnded = __gb_inputEnded }
local isKeyDown = __gb_isKeyDown
function UserInputService:IsKeyDown(key) return isKeyDown(key) end
-- Where the mouse is on the game screen, in pixels (camera:ViewportPointToRay takes it as is).
function UserInputService:GetMouseLocation() return __gb_mousePosition() end
-- Controllers: one at most (Gamepad1). GamepadEnabled is kept up to date by the engine.
local padState = __gb_padState
UserInputService.GamepadEnabled = false
function UserInputService:IsGamepadButtonDown(pad, key) return isKeyDown(key) end
function UserInputService:GetGamepadConnected(pad) return UserInputService.GamepadEnabled and tostring(pad) == "Gamepad1" end
function UserInputService:GetConnectedGamepads() return UserInputService.GamepadEnabled and { "Gamepad1" } or {} end
UserInputService.GetNavigationGamepads = UserInputService.GetConnectedGamepads
function UserInputService:GetGamepadState(pad)
    -- The sticks and triggers, as InputObjects (Position: x, y for sticks, z for triggers).
    local lx, ly, rx, ry, lt, rt = padState()
    local function obj(key, pos) return { KeyCode = key, UserInputType = "Gamepad1", Position = pos, UserInputState = "Change" } end
    return { obj("Thumbstick1", Vector3.new(lx, ly, 0)), obj("Thumbstick2", Vector3.new(rx, ry, 0)),
             obj("ButtonL2", Vector3.new(0, 0, lt)), obj("ButtonR2", Vector3.new(0, 0, rt)) }
end

-- ContextActionService: key bindings for LocalScripts (ScriptActions.cpp does the work).
-- BindAction(name, fn, createTouchButton, ...inputs): fn(name, state, inputObject) runs on
-- Begin / End (and Cancel when a newer binding takes the key over); returning
-- Enum.ContextActionResult.Pass lets lower bindings and the game's controls have it too.
do
    local levels = {}
    for name, value in pairs({ Low = 1000, Medium = 2000, Default = 2000, High = 3000 }) do
        levels[name] = setmetatable({ Name = name, Value = value, EnumType = "ContextActionPriority" },
                                    { __tostring = function() return "Enum.ContextActionPriority." .. name end })
    end
    rawset(Enum, "ContextActionPriority", setmetatable(levels, { __index = function(_, k)
        error(tostring(k) .. " is not a valid member of ContextActionPriority", 2)
    end }))
    local bind, unbind, unbindAll, info, allInfo = __gb_casBind, __gb_casUnbind, __gb_casUnbindAll, __gb_casInfo, __gb_casAll
    local setButton, getButton = __gb_casButton, __gb_casButtonGet
    local CAS = { Name = "ContextActionService", ClassName = "ContextActionService" }
    local function priorityOf(p)
        if p == nil then return 2000 end
        if type(p) == "number" then return math.floor(p) end
        if type(p) == "table" and type(p.Value) == "number" then return p.Value end
        if type(p) == "string" and levels[p] then return levels[p].Value end
        error("BindActionAtPriority: the priority should be a number (like Enum.ContextActionPriority.High.Value)", 3)
    end
    local function doBind(name, fn, touch, priority, ...)
        if type(name) ~= "string" then error("BindAction: the action's name should be a string", 3) end
        if type(fn) ~= "function" then error("BindAction: the second argument should be a function", 3) end
        local inputs = table.pack(...)
        local list = {}
        for i = 1, inputs.n do
            local v = inputs[i]
            if type(v) == "table" and v.Name then v = v.Name end
            if type(v) ~= "string" then error("BindAction: input " .. i .. " should be an Enum.KeyCode or Enum.UserInputType", 3) end
            list[#list + 1] = v
        end
        bind(name, fn, touch and true or false, priority, list)
    end
    function CAS:BindAction(name, fn, touch, ...) doBind(name, fn, touch, 2000, ...) end
    function CAS:BindActionAtPriority(name, fn, touch, priority, ...) doBind(name, fn, touch, priorityOf(priority), ...) end
    CAS.BindActionToInputTypes = CAS.BindAction   -- (Roblox's old name)
    function CAS:UnbindAction(name) unbind(tostring(name)) end
    function CAS:UnbindAllActions() unbindAll() end
    function CAS:GetBoundActionInfo(name) return info(tostring(name)) end
    function CAS:GetAllBoundActionInfo() return allInfo() end
    function CAS:SetTitle(name, text) setButton(tostring(name), "Title", text) end
    function CAS:SetDescription(name, text) setButton(tostring(name), "Description", text) end
    function CAS:SetImage(name, image) setButton(tostring(name), "Image", image) end
    function CAS:SetPosition(name, position) setButton(tostring(name), "Position", position) end
    function CAS:GetCurrentLocalToolIcon() return "" end
    -- GetButton: the action's touch button, as an ImageButton-like object (nil without one).
    -- Image, Position and its ActionTitle's Text can be read and changed.
    local buttons = {}
    function CAS:GetButton(name)
        name = tostring(name)
        if not getButton(name, "exists") then return nil end
        if buttons[name] then return buttons[name] end
        local title = setmetatable({ Name = "ActionTitle", ClassName = "TextLabel" }, {
            __index = function(_, k) if k == "Text" then return getButton(name, "Title") end end,
            __newindex = function(t, k, v) if k == "Text" then setButton(name, "Title", v) else rawset(t, k, v) end end })
        local kinds = { ImageButton = true, GuiButton = true, GuiObject = true, GuiBase2d = true, Instance = true }
        local b = setmetatable({ Name = "ContextActionButton", ClassName = "ImageButton", Visible = true }, {
            __index = function(_, k)
                if k == "Image" or k == "Position" then return getButton(name, k) end
                if k == "Pressed" then return getButton(name, "Pressed") end
                if k == "ActionTitle" then return title end
                if k == "IsA" then return function(_, c) return kinds[c] == true end end
                if k == "FindFirstChild" or k == "WaitForChild" then
                    return function(_, c) if c == "ActionTitle" then return title end return nil end
                end
                if k == "GetChildren" then return function() return { title } end end
                return nil
            end,
            __newindex = function(t, k, v)
                if k == "Image" or k == "Position" then setButton(name, k, v) else rawset(t, k, v) end
            end,
            __tostring = function() return "ContextActionButton" end })
        buttons[name] = b
        return b
    end
    ContextActionService = CAS
end

-- An event that only passes on some firings: `test` picks them, `out` shapes the arguments.
local function filtered(sig, test, out)
    local s = {}
    function s:Connect(fn)
        return sig:Connect(function(...) if test(...) then fn(out(...)) end end)
    end
    s.connect = s.Connect
    function s:Once(fn)
        local c
        c = sig:Connect(function(...) if test(...) then c:Disconnect() fn(out(...)) end end)
        return c
    end
    function s:Wait()
        while true do
            local r = table.pack(sig:Wait())
            if test(table.unpack(r, 1, r.n)) then return out(table.unpack(r, 1, r.n)) end
        end
    end
    return s
end
function __gb_attrSignal(sig, name)
    return filtered(sig, function(n) return n == name end, function() end)
end

-- CollectionService: tags on objects (obj:AddTag("Enemy"), CollectionService:GetTagged("Enemy")).
local tagAdded, tagRemoved = __gb_tagAdded, __gb_tagRemoved
CollectionService = {}
function CollectionService:GetTagged(tag)
    local t = {}
    for _, d in ipairs(workspace:GetDescendants()) do
        if d:HasTag(tag) then table.insert(t, d) end
    end
    return t
end
function CollectionService:GetAllTags()
    local seen, t = {}, {}
    for _, d in ipairs(workspace:GetDescendants()) do
        for _, tag in ipairs(d:GetTags()) do
            if not seen[tag] then seen[tag] = true table.insert(t, tag) end
        end
    end
    return t
end
function CollectionService:HasTag(obj, tag) return obj:HasTag(tag) end
function CollectionService:AddTag(obj, tag) obj:AddTag(tag) end
function CollectionService:RemoveTag(obj, tag) obj:RemoveTag(tag) end
function CollectionService:GetTags(obj) return obj:GetTags() end
function CollectionService:GetInstanceAddedSignal(tag)
    return filtered(tagAdded, function(_, t) return t == tag end, function(o) return o end)
end
function CollectionService:GetInstanceRemovedSignal(tag)
    return filtered(tagRemoved, function(_, t) return t == tag end, function(o) return o end)
end

-- DataStoreService: save things between visits (coins, levels...). Kept on the
-- Guts&Bolts server for the game's own servers, else in this computer's account
-- folder. GetAsync / IncrementAsync wait for the answer, like Roblox.
local dsStart, dsDone, dsSet, dsSorted = __gb_dsStart, __gb_dsDone, __gb_dsSet, __gb_dsSorted
local function dsWait(ticket)
    while true do
        local done, value = dsDone(ticket)
        if done then return value end
        task.wait()
    end
end
local function dsGet(store, key, kind, delta, ordered)
    return dsWait(dsStart(kind or "get", store, key, delta or 0, ordered and true or false))
end
DataStoreService = {}
function DataStoreService:GetDataStore(name, scope)
    local store = tostring(name) .. (scope and ("/" .. tostring(scope)) or "")
    local ds = {}
    function ds:GetAsync(key) return dsGet(store, tostring(key)) end
    function ds:SetAsync(key, value) dsSet(store, tostring(key), value) end
    function ds:RemoveAsync(key)
        local old = dsGet(store, tostring(key))
        dsSet(store, tostring(key), nil)
        return old
    end
    function ds:UpdateAsync(key, fn)
        local new = fn(dsGet(store, tostring(key)))
        if new ~= nil then dsSet(store, tostring(key), new) end
        return new
    end
    function ds:IncrementAsync(key, delta)
        return dsGet(store, tostring(key), "inc", tonumber(delta) or 1)
    end
    return ds
end
-- OrderedDataStore: a store of numbers that can be read back sorted, for leaderboards:
--   local coins = DataStoreService:GetOrderedDataStore("Coins")
--   coins:SetAsync(tostring(player.UserId), 50)
--   local pages = coins:GetSortedAsync(false, 10)       -- biggest first, 10 a page
--   for rank, entry in ipairs(pages:GetCurrentPage()) do print(rank, entry.key, entry.value) end
-- A published game's ordered stores also show as leaderboards on its page on the website.
function DataStoreService:GetOrderedDataStore(name, scope)
    local store = tostring(name) .. (scope and ("/" .. tostring(scope)) or "")
    local ds = {}
    function ds:GetAsync(key) return dsGet(store, tostring(key)) end
    function ds:SetAsync(key, value)
        if value ~= nil and type(value) ~= "number" then error("OrderedDataStore can only save numbers", 2) end
        dsSet(store, tostring(key), value, true)
    end
    function ds:RemoveAsync(key)
        local old = dsGet(store, tostring(key))
        dsSet(store, tostring(key), nil, true)
        return old
    end
    function ds:UpdateAsync(key, fn)
        local new = fn(dsGet(store, tostring(key)))
        if new ~= nil and type(new) ~= "number" then error("OrderedDataStore can only save numbers", 2) end
        if new ~= nil then dsSet(store, tostring(key), new, true) end
        return new
    end
    function ds:IncrementAsync(key, delta)
        return dsGet(store, tostring(key), "inc", tonumber(delta) or 1, true)
    end
    -- GetSortedAsync(ascending, pageSize (1-100), minValue, maxValue) -> pages:
    -- pages:GetCurrentPage() = { {key = ..., value = ...}, ... }, pages.IsFinished,
    -- pages:AdvanceToNextPageAsync() for the next ones.
    function ds:GetSortedAsync(ascending, pageSize, minValue, maxValue)
        local size = math.floor(tonumber(pageSize) or 50)
        if size < 1 then size = 1 elseif size > 100 then size = 100 end
        local pages, offset, current = { IsFinished = false }, 0, {}
        local function fetch()
            local list = dsWait(dsSorted(store, ascending and true or false, size + 1, offset, tonumber(minValue), tonumber(maxValue)))
            if type(list) ~= "table" then list = {} end
            pages.IsFinished = #list <= size
            if #list > size then list[#list] = nil end
            current = list
        end
        fetch()
        function pages:GetCurrentPage() return current end
        function pages:AdvanceToNextPageAsync()
            if pages.IsFinished then error("There are no more pages", 2) end
            offset = offset + size
            fetch()
        end
        return pages
    end
    return ds
end

-- MessagingService: messages between the running servers of this game (every one of them,
-- this one too; never other games). Through the Guts&Bolts server for a published game's
-- online servers, else on this computer (Studio's play test and its multiplayer test server
-- hear each other). Like Roblox:
--   MessagingService:SubscribeAsync("Shout", function(msg) print(msg.Data, msg.Sent) end)
--   MessagingService:PublishAsync("Shout", { text = "hi" })
-- Topics are 1-80 letters, a message is at most 1 KB as JSON, a server can send 150 + 60 per
-- player a minute and hold 20 + 8 per player subscriptions.
do
    local msgPublish, msgDone, msgSubscribe, msgTake = __gb_msgPublish, __gb_msgDone, __gb_msgSubscribe, __gb_msgTake
    MessagingService = { Name = "MessagingService", ClassName = "MessagingService" }
    local subs, count, listening = {}, 0, false   -- topic -> { {fn = callback}, ... }
    local function listen()
        if listening then return end
        listening = true
        RunService.Heartbeat:Connect(function()
            for _, m in ipairs(msgTake()) do
                local list = subs[m[1]]
                if list then
                    local now = {}
                    for i, e in ipairs(list) do now[i] = e end
                    for _, e in ipairs(now) do
                        if e.on then task.spawn(e.fn, { Data = m[2], Sent = m[3] }) end
                    end
                end
            end
        end)
    end
    function MessagingService:PublishAsync(topic, message)
        local ticket = msgPublish(topic, message, #playerList)
        while true do
            local done, err = msgDone(ticket)
            if done then
                if err then error("MessagingService:PublishAsync: " .. err, 2) end
                return
            end
            task.wait()
        end
    end
    function MessagingService:SubscribeAsync(topic, callback)
        if type(callback) ~= "function" then error("MessagingService:SubscribeAsync: the second argument must be a function", 2) end
        topic = msgSubscribe(topic, true, count, #playerList)
        local entry = { fn = callback, on = true }
        subs[topic] = subs[topic] or {}
        table.insert(subs[topic], entry)
        count = count + 1
        listen()
        local conn = { Connected = true }
        function conn:Disconnect()
            if not entry.on then return end
            entry.on = false
            conn.Connected = false
            count = count - 1
            local list = subs[topic]
            for i, e in ipairs(list) do if e == entry then table.remove(list, i) break end end
            if #list == 0 then subs[topic] = nil; msgSubscribe(topic, false) end
        end
        conn.disconnect = conn.Disconnect
        return conn
    end
    setmetatable(MessagingService, { __tostring = function() return "MessagingService" end })
end

-- MemoryStoreService: quick, short-lived data every running server of this game shares (a
-- global leaderboard, a matchmaking queue). Everything needs an expiration (seconds, 45 days
-- at most) and goes away by itself. Through the Guts&Bolts server for a published game's
-- online servers, else kept in this program. Like Roblox:
--   local map = MemoryStoreService:GetSortedMap("Scores")
--   map:SetAsync(player.Name, 50, 600, 50)          -- key, value, expiration, sort key
--   for _, e in ipairs(map:GetRangeAsync(Enum.SortDirection.Descending, 10)) do print(e.key, e.value) end
--   local q = MemoryStoreService:GetQueue("Match")
--   q:AddAsync(player.UserId, 60)  local items, id = q:ReadAsync(2, true, 0)  q:RemoveAsync(id)
-- A game has 64 KB + 1 KB per player; one value is at most 32 KB.
do
    local memStart, memDone = __gb_memStart, __gb_memDone
    MemoryStoreService = { Name = "MemoryStoreService", ClassName = "MemoryStoreService" }
    local function ask(call, op, args)
        local ticket = memStart(op, args, #playerList)
        while true do
            local done, r = memDone(ticket)
            if done then
                if not r.ok then error(call .. ": " .. tostring(r.error), 3) end
                return r
            end
            task.wait()
        end
    end
    local function text(call, what, v)
        if type(v) ~= "string" and type(v) ~= "number" then error(call .. ": the " .. what .. " must be a string", 3) end
        return tostring(v)
    end
    local function maps(sorted, className)
        return function(_, name)
            name = text("MemoryStoreService:Get" .. className:sub(12), "name", name)
            local m = setmetatable({ Name = name, ClassName = className }, { __tostring = function() return name end })
            local function c(fn) return className .. ":" .. fn end
            local function get(fn, key)
                local r = ask(c(fn), "mem.get", { map = name, sorted = sorted, key = text(c(fn), "key", key) })
                if not r.found then return nil end
                return r.value, r.sortKey
            end
            local function set(fn, key, value, expiration, sortKey)
                return ask(c(fn), "mem.set", { map = name, sorted = sorted, key = text(c(fn), "key", key), value = value,
                                                expiration = tonumber(expiration), sortKey = sorted and sortKey or nil }).created
            end
            function m:GetAsync(key) return get("GetAsync", key) end
            function m:SetAsync(key, value, expiration, sortKey) return set("SetAsync", key, value, expiration, sortKey) end
            -- The function gets the value now there (nil if none; sorted maps: and its sort key)
            -- and returns the new one (nil = leave it alone).
            function m:UpdateAsync(key, transform, expiration)
                if type(transform) ~= "function" then error(c("UpdateAsync") .. ": the second argument must be a function", 2) end
                local value, sortKey = get("UpdateAsync", key)
                local newValue, newSortKey = transform(value, sortKey)
                if newValue == nil then return nil end
                set("UpdateAsync", key, newValue, expiration, newSortKey)
                if sorted then return newValue, newSortKey end
                return newValue
            end
            function m:RemoveAsync(key)
                ask(c("RemoveAsync"), "mem.remove", { map = name, sorted = sorted, key = text(c("RemoveAsync"), "key", key) })
            end
            if sorted then
                -- Bounds leave their item out: { key = ..., sortKey = ... } (either or both).
                function m:GetRangeAsync(direction, count, lower, upper)
                    local items = ask(c("GetRangeAsync"), "mem.range", { map = name, sorted = true,
                        direction = tostring(direction):match("Descending") and "Descending" or "Ascending",
                        count = tonumber(count), lower = lower, upper = upper }).items
                    return items or {}
                end
            end
            return m
        end
    end
    MemoryStoreService.GetSortedMap = maps(true, "MemoryStoreSortedMap")
    MemoryStoreService.GetHashMap = maps(false, "MemoryStoreHashMap")
    -- Read items stay hidden from everyone for invisibilityTimeout seconds (30 if not given);
    -- RemoveAsync(id) takes them out for good, otherwise they come back.
    function MemoryStoreService:GetQueue(name, invisibilityTimeout)
        name = text("MemoryStoreService:GetQueue", "name", name)
        local hidden = tonumber(invisibilityTimeout) or 30
        local q = setmetatable({ Name = name, ClassName = "MemoryStoreQueue" }, { __tostring = function() return name end })
        function q:AddAsync(value, expiration, priority)
            ask("MemoryStoreQueue:AddAsync", "mem.qadd", { queue = name, value = value, expiration = tonumber(expiration),
                                                          priority = tonumber(priority) or 0 })
        end
        -- Waits up to waitTimeout seconds for items (-1, the default: until there are some).
        function q:ReadAsync(count, allOrNothing, waitTimeout)
            local waitFor, waited = tonumber(waitTimeout) or -1, 0
            while true do
                local r = ask("MemoryStoreQueue:ReadAsync", "mem.qread", { queue = name, count = tonumber(count) or 1,
                                                                         all = allOrNothing == true, invisible = hidden })
                if #r.items > 0 or (waitFor >= 0 and waited >= waitFor) then return r.items, r.id end
                local step = waitFor >= 0 and math.min(0.5, waitFor - waited) or 0.5
                task.wait(step)
                waited = waited + step
            end
        end
        function q:RemoveAsync(id)
            ask("MemoryStoreQueue:RemoveAsync", "mem.qremove", { queue = name, id = id })
        end
        return q
    end
    setmetatable(MemoryStoreService, { __tostring = function() return "MemoryStoreService" end })
end

-- PathfindingService: walking routes on the navigation mesh (every floor a character
-- can stand on, baked from the parts; it re-bakes itself when anchored parts change).
-- Works like Roblox's:
--   local path = PathfindingService:CreatePath({ AgentRadius = 0.6, AgentCanJump = true,
--                                                Costs = { Water = 10, Lava = math.huge } })
--   path:ComputeAsync(npc.HumanoidRootPart.Position, target)
--   if path.Status == Enum.PathStatus.Success then
--       for _, wp in ipairs(path:GetWaypoints()) do
--           if wp.Action == Enum.PathWaypointAction.Jump then humanoid.Jump = true end
--           humanoid:MoveTo(wp.Position)
--           humanoid.MoveToFinished:Wait()
--       end
--   end
-- ...or let the engine do all of that: humanoid:PathfindTo(target) walks there by itself
-- (jumping, finding a new way when blocked or stuck, keeping up with a moving target).
-- Extras: PathfindingService:IsWalkable(pos), :FindClosestPoint(pos), :GetRandomPoint(near, radius),
-- :CanWalkStraight(a, b), :Bake(), :SetBakeSettings({...}). Part attributes
-- PathfindingLabel (a name for Costs) and PathfindingPassThrough (ignored) work like
-- Roblox's PathfindingModifier.
local navPath, navQuery = __gb_navPath, __gb_navQuery
local function luaSignal()
    local sig, list = {}, {}
    function sig:Connect(fn)
        local c = { Connected = true }
        function c:Disconnect() self.Connected = false end
        list[#list + 1] = { c, fn }
        return c
    end
    sig.connect = sig.Connect
    function sig:Wait()
        local done, args = false, nil
        local c
        c = sig:Connect(function(...) args = { ... }; done = true; c:Disconnect() end)
        while not done do task.wait() end
        return table.unpack(args)
    end
    function sig:Fire(...)
        for _, e in ipairs(list) do if e[1].Connected then task.spawn(e[2], ...) end end
    end
    return sig
end
local watched = setmetatable({}, { __mode = "k" })   -- paths that can be Blocked
local watching = false
local function startWatching()
    if watching then return end
    watching = true
    task.spawn(function()
        while true do
            task.wait(0.25)
            for path in pairs(watched) do
                if path._ver ~= navQuery("version") then
                    path._ver = navQuery("version")
                    local idx = path:CheckOcclusionAsync(1)
                    if idx > 0 and not path._blocked then path._blocked = true; path.Blocked:Fire(idx)
                    elseif idx < 0 and path._blocked then path._blocked = false; path.Unblocked:Fire(1) end
                end
            end
        end
    end)
end
PathfindingService = { ClassName = "PathfindingService", Name = "PathfindingService" }
function PathfindingService:CreatePath(params)
    local path = { ClassName = "Path", Status = "NoPath", _wps = {}, _params = params or {} }
    path.Blocked, path.Unblocked = luaSignal(), luaSignal()
    function path:ComputeAsync(from, to)
        local status, wps = navPath(from, to, self._params)
        self.Status = status
        self._wps = wps
        self._ver = navQuery("version")
        self._blocked = false
        watched[self] = true
        startWatching()
    end
    function path:GetWaypoints()
        local t = {}
        for i, w in ipairs(self._wps) do
            t[i] = { ClassName = "PathWaypoint", Position = w[1], Action = w[2], Label = w[3] }
        end
        return t
    end
    -- The first waypoint (from `start` on) whose way there is blocked now, or -1.
    function path:CheckOcclusionAsync(start)
        local w = self._wps
        for i = math.max(2, start or 1), #w do
            if w[i][2] == "Jump" then
                if not navQuery("walkable", w[i][1], self._params) then return i end
            elseif not navQuery("straight", w[i - 1][1], w[i][1], self._params) then
                return i
            end
        end
        return -1
    end
    function path:Destroy() watched[self] = nil; self._wps = {} end
    return path
end
function PathfindingService:FindPathAsync(from, to)
    local p = self:CreatePath()
    p:ComputeAsync(from, to)
    return p
end
PathfindingService.ComputeRawPathAsync = PathfindingService.FindPathAsync
PathfindingService.ComputeSmoothPathAsync = PathfindingService.FindPathAsync
function PathfindingService:IsWalkable(pos, params) return navQuery("walkable", pos, params) end
function PathfindingService:FindClosestPoint(pos, range, params) return navQuery("closest", pos, range or 10, params) end
function PathfindingService:GetRandomPoint(near, radius, params) return navQuery("random", near, radius, params) end
function PathfindingService:CanWalkStraight(a, b, params) return navQuery("straight", a, b, params) end
function PathfindingService:Bake() return navQuery("bake") end
function PathfindingService:SetBakeSettings(t) navQuery("settings", t) end
function PathfindingService:GetService() return self end

-- humanoid:PathfindTo(target [, params]): walk there by itself; waits until it gets
-- there (true) or gives up (false). target: a Vector3, a part, or a model/character.
function __gb_pathfindTo(hum, target, params)
    if not hum:PathfindStart(target, params) then return false end
    while true do
        local st = hum.PathfindStatus
        if st == "Arrived" then return true end
        if st ~= "Walking" then return false end
        task.wait(0.1)
    end
end

-- BadgeService: give players the badges you made for your game on its page
-- (Create > your game > Badges). Only works in a published game's online server.
--   BadgeService:AwardBadge(player, "gb-badge-1a2b3c")
local awardBadge, hasBadge = __gb_awardBadge, __gb_hasBadge
BadgeService = {}
local function nameOf(p)
    if type(p) == "table" then return p.Name end
    if type(p) == "number" then
        for _, pl in ipairs(Players:GetPlayers()) do if pl.UserId == p then return pl.Name end end
    end
    return tostring(p)
end
function BadgeService:AwardBadge(player, badgeId)
    awardBadge(nameOf(player), tostring(badgeId))
    return true
end
function BadgeService:UserHasBadgeAsync(player, badgeId)
    return hasBadge(nameOf(player), tostring(badgeId))
end
BadgeService.UserHasBadge = BadgeService.UserHasBadgeAsync

-- TeleportService: send players to another game (its ID is the number in the game's
-- link), with some data they bring along, like Roblox:
--   TeleportService:Teleport(1234, player, { coins = 5 })
--   TeleportService:TeleportAsync(1234, { player1, player2 }, options)   (options: TeleportOptions)
--   over there: player:GetJoinData().TeleportData, or GetLocalPlayerTeleportData() in a LocalScript
do
    local teleport = __gb_teleport
    local function stub() return { Connect = function() return { Disconnect = function() end } end, Wait = function() end } end
    TeleportService = { ClassName = "TeleportService", Name = "TeleportService",
                        TeleportInitFailed = stub(), LocalPlayerArrivedFromTeleport = stub() }
    local function send(placeId, players, data)
        if players == nil then players = Players.LocalPlayer end
        if players == nil then error("Teleport needs a player to send", 3) end
        if type(players) ~= "table" or rawget(players, "Name") then players = { players } end
        for _, p in ipairs(players) do teleport(tostring(placeId), nameOf(p), data) end
    end
    function TeleportService:Teleport(placeId, player, data) send(placeId, player, data) end
    function TeleportService:TeleportAsync(placeId, players, options)
        send(placeId, players, options and options.__data)
        return { ClassName = "TeleportAsyncResult", PrivateServerId = "", ReservedServerAccessCode = "" }
    end
    function TeleportService:TeleportPartyAsync(placeId, players, data) send(placeId, players, data) return "" end
    function TeleportService:TeleportToPlaceInstance(placeId, _, player, _, data) send(placeId, player, data) end
    function TeleportService:TeleportToPrivateServer(placeId, _, players, _, data) send(placeId, players, data) end
    function TeleportService:TeleportToSpawnByName(placeId, _, player, data) send(placeId, player, data) end
    function TeleportService:GetLocalPlayerTeleportData()
        local me = Players.LocalPlayer
        return me and joinData(rawget(me, "Name")).TeleportData
    end
    function TeleportService:SetTeleportGui() end
    function TeleportService:GetArrivingTeleportGui() return nil end
    local settings = {}
    function TeleportService:SetTeleportSetting(k, v) settings[k] = v end
    function TeleportService:GetTeleportSetting(k) return settings[k] end
end

-- ProximityPromptService: every ProximityPrompt's events in one place.
--   ProximityPromptService.PromptTriggered:Connect(function(prompt, player) ... end)
ProximityPromptService = { Name = "ProximityPromptService", ClassName = "ProximityPromptService", Enabled = true,
    MaxPromptsVisible = 4, PromptTriggered = __gb_promptTriggered, PromptTriggerEnded = __gb_promptTriggerEnded,
    PromptButtonHoldBegan = __gb_promptHoldBegan, PromptButtonHoldEnded = __gb_promptHoldEnded,
    PromptShown = __gb_promptShown, PromptHidden = __gb_promptHidden }
__gb_promptTriggered, __gb_promptTriggerEnded, __gb_promptHoldBegan = nil, nil, nil
__gb_promptHoldEnded, __gb_promptShown, __gb_promptHidden = nil, nil, nil

-- Debris: throw something away later, like Roblox's. Debris:AddItem(part, 5)
Debris = { ClassName = "Debris", Name = "Debris", MaxItems = 1000 }
function Debris:AddItem(obj, lifetime)
    task.delay(tonumber(lifetime) or 10, function()
        if obj and obj.Parent then pcall(function() obj:Destroy() end) end
    end)
end
Debris.addItem = Debris.AddItem


-- ---------------------------------------------------------------------------
-- More of Roblox's API (the "Who Let Us Cook?" update)
-- ---------------------------------------------------------------------------
local raycast, addMethod = __gb_raycast, __gb_addMethod

-- workspace:Raycast(origin, direction [, params]) -> RaycastResult or nil
--   local params = RaycastParams.new()
--   params.FilterDescendantsInstances = { character }
--   params.FilterType = Enum.RaycastFilterType.Exclude   -- or Include
--   local hit = workspace:Raycast(gun.Position, gun.CFrame.LookVector * 300, params)
--   if hit then print(hit.Instance.Name, hit.Position, hit.Normal, hit.Distance) end
RaycastParams = {}
function RaycastParams.new()
    return { ClassName = "RaycastParams", FilterDescendantsInstances = {}, FilterType = "Exclude", IgnoreWater = false,
             CollisionGroup = "Default", RespectCanCollide = false }
end
local function castWith(origin, direction, list, include, group, respectCanCollide)
    local part, pos, normal, dist, material = raycast(origin, direction, list or {}, include, group, respectCanCollide)
    if not part then return nil end
    return { ClassName = "RaycastResult", Instance = part, Position = pos, Normal = normal, Distance = dist,
             Material = material or part.Material }
end
addMethod("Raycast", function(_, origin, direction, params)
    params = params or RaycastParams.new()
    local ft = tostring(params.FilterType)
    local group = params.CollisionGroup
    if group ~= nil and type(group) ~= "string" then error("RaycastParams.CollisionGroup must be a string", 2) end
    return castWith(origin, direction, params.FilterDescendantsInstances,
                    ft == "Include" or ft == "Whitelist" or ft == "Enum.RaycastFilterType.Include",
                    group or "Default", params.RespectCanCollide == true)
end)
-- The old way: Ray.new(origin, direction) and workspace:FindPartOnRay(ray, ignore)
Ray = {}
function Ray.new(origin, direction)
    local r = { ClassName = "Ray", Origin = origin, Direction = direction }
    r.Unit = setmetatable({}, { __index = function(_, k)
        if k == "Origin" then return origin elseif k == "Direction" then return direction.Unit end
    end })
    return r
end
local function findOnRay(ray, list, include)
    local hit = castWith(ray.Origin, ray.Direction, list, include)
    if not hit then return nil, ray.Origin + ray.Direction, Vector3.new(0, 0, 0), nil end
    return hit.Instance, hit.Position, hit.Normal, hit.Material
end
addMethod("FindPartOnRay", function(_, ray, ignore) return findOnRay(ray, ignore and { ignore } or {}, false) end)
addMethod("FindPartOnRayWithIgnoreList", function(_, ray, list) return findOnRay(ray, list, false) end)
addMethod("FindPartOnRayWithWhitelist", function(_, ray, list) return findOnRay(ray, list, true) end)
addMethod("PGSIsEnabled", function() return true end)   -- (workspace:PGSIsEnabled(): there's only the one solver)

-- Legacy Player:GetMouse(): cursor-relative raycasting and the input events used by
-- older LocalScripts. Coordinates start at the game screen's corner (also inside
-- Studio's 3D view) and are scaled into the active camera viewport.
local mousePosition = __gb_mousePosition
-- Which face of a part a normal points out of (mouse.TargetSurface): "Top", "Front"...
local function surfaceOf(part, n)
    local cf = part.CFrame
    local x, y, z = n:Dot(cf.RightVector), n:Dot(cf.UpVector), n:Dot(cf.LookVector)
    local ax, ay, az = math.abs(x), math.abs(y), math.abs(z)
    if ay >= ax and ay >= az then return y > 0 and "Top" or "Bottom" end
    if ax >= az then return x > 0 and "Right" or "Left" end
    return z > 0 and "Front" or "Back"
end
local mouseObjects = setmetatable({}, { __mode = "k" })
getMouse = function(player)
    if mouseObjects[player] then return mouseObjects[player] end
    local mouse = { ClassName = "Mouse", Name = "Mouse", __TargetFilter = nil, Icon = "" }
    local keyDown, keyUp = Instance.new("BindableEvent"), Instance.new("BindableEvent")
    local button1Down, button1Up = Instance.new("BindableEvent"), Instance.new("BindableEvent")
    local button2Down, button2Up = Instance.new("BindableEvent"), Instance.new("BindableEvent")
    mouse.KeyDown, mouse.KeyUp = keyDown.Event, keyUp.Event
    mouse.Button1Down, mouse.Button1Up = button1Down.Event, button1Up.Event
    mouse.Button2Down, mouse.Button2Up = button2Down.Event, button2Up.Event
    -- mouse.Move fires whenever the mouse moves (checked each frame).
    local move, idle = Instance.new("BindableEvent"), Instance.new("BindableEvent")
    mouse.Move, mouse.Idle = move.Event, idle.Event
    local lastX, lastY
    RunService.Heartbeat:Connect(function()
        local p = mousePosition()
        if p and (p.X ~= lastX or p.Y ~= lastY) then
            local first = lastX == nil
            lastX, lastY = p.X, p.Y
            if not first then move:Fire() end
        else
            idle:Fire()
        end
    end)
    -- Like Roblox, mouse.KeyDown / KeyUp give the key as a lower-case letter ("e", "1", " ").
    local digits = { Zero = "0", One = "1", Two = "2", Three = "3", Four = "4", Five = "5", Six = "6", Seven = "7", Eight = "8", Nine = "9" }
    local special = { Space = " ", Return = "\r", Tab = "\t", Backspace = "\b", LeftShift = "0", RightShift = "/", LeftControl = "2", RightControl = "1" }
    local function keyText(kc)
        local name = tostring(kc):match("([^%.]+)$") or tostring(kc)
        if #name == 1 then return name:lower() end
        return digits[name] or special[name] or name:lower()
    end
    UserInputService.InputBegan:Connect(function(input)
        if input.UserInputType == "Keyboard" then keyDown:Fire(keyText(input.KeyCode))
        elseif input.UserInputType == "MouseButton1" then button1Down:Fire()
        elseif input.UserInputType == "MouseButton2" then button2Down:Fire() end
    end)
    UserInputService.InputEnded:Connect(function(input)
        if input.UserInputType == "Keyboard" then keyUp:Fire(keyText(input.KeyCode))
        elseif input.UserInputType == "MouseButton1" then button1Up:Fire()
        elseif input.UserInputType == "MouseButton2" then button2Up:Fire() end
    end)
    local function ray()
        local p = mousePosition()
        return workspace.CurrentCamera:ViewportPointToRay(p.X, p.Y)
    end
    local function cast()
        local r = ray()
        local ignore = {}
        if player.Character then ignore[#ignore + 1] = player.Character end
        local filter = mouse.__TargetFilter
        if filter ~= nil then
            if type(filter) == "table" then
                for _, item in ipairs(filter) do ignore[#ignore + 1] = item end
            else
                ignore[#ignore + 1] = filter
            end
        end
        local hit, pos, normal, material =
            workspace:FindPartOnRayWithIgnoreList(Ray.new(r.Origin, r.Direction * 1000), ignore)
        return r, hit, pos, normal, material
    end
    setmetatable(mouse, {
        __index = function(t, k)
            if k == "TargetFilter" then return rawget(t, "__TargetFilter") end
            if k == "X" or k == "Y" then
                local p = mousePosition()
                return k == "X" and p.X or p.Y
            end
            if k == "ViewSizeX" or k == "ViewSizeY" then
                local size = workspace.CurrentCamera.ViewportSize
                return k == "ViewSizeX" and size.X or size.Y
            end
            if k == "UnitRay" or k == "Origin" then
                local r = ray()
                return k == "UnitRay" and r or r.Origin
            end
            if k == "Hit" or k == "Target" then
                local r, hit, pos = cast()
                if k == "Target" then return hit end
                pos = pos or (r.Origin + r.Direction * 1000)
                return CFrame.new(pos, pos + r.Direction)   -- (faces along the ray, like Roblox)
            end
            if k == "TargetSurface" then
                local _, hit, _, normal = cast()
                return hit and surfaceOf(hit, normal) or nil
            end
            return nil
        end,
        __newindex = function(t, k, v)
            if k == "TargetFilter" then rawset(t, "__TargetFilter", v)
            elseif k == "Icon" then rawset(t, "Icon", tostring(v))
            else rawset(t, k, v) end
        end,
    })
    mouseObjects[player] = mouse
    return mouse
end

-- getmouse3d([distance [, ignore]]) -> the spot in the world under the mouse (a Vector3),
-- the part there (nil when the mouse points at the sky) and that surface's normal.
-- The 3D partner of getmouse(). Your own character never blocks it; `ignore` can be one
-- object or a list of them to look through too. Only LocalScripts have a mouse.
--   local pos, part = getmouse3d()
--   if part then print("pointing at " .. part.Name .. " at " .. tostring(pos)) end
function getmouse3d(distance, ignore)
    if LocalPlayer == nil then return nil end   -- (a game server machine has no mouse)
    local p = mousePosition()
    local r = workspace.CurrentCamera:ViewportPointToRay(p.X, p.Y)
    local list = {}
    if LocalPlayer.Character then list[1] = LocalPlayer.Character end
    if type(ignore) == "table" and getmetatable(ignore) == nil then
        for _, item in ipairs(ignore) do list[#list + 1] = item end
    elseif ignore ~= nil then
        list[#list + 1] = ignore
    end
    local far = tonumber(distance) or 1000
    local hit = castWith(r.Origin, r.Direction * far, list, false)
    if not hit then return r.Origin + r.Direction * far, nil, -r.Direction end
    return hit.Position, hit.Instance, hit.Normal
end

-- The removed Roblox RbxUtility library is still used by older scripts as
-- LoadLibrary("RbxUtility").Create("Part"){ Name = "...", Parent = ... }.
function LoadLibrary(name)
    if name ~= "RbxUtility" then error("LoadLibrary only supports the legacy RbxUtility.Create helper", 2) end
    return { Create = function(className)
        return function(properties)
            local object = Instance.new(className)
            local parent
            for key, value in pairs(properties or {}) do
                if key == "Parent" then parent = value else object[key] = value end
            end
            if parent ~= nil then object.Parent = parent end
            return object
        end
    end }
end

-- (workspace:GetPartBoundsInRadius and the other spatial queries: SpatialQueries.cpp)

-- TweenService: smoothly change properties over time.
--   local info = TweenInfo.new(2, Enum.EasingStyle.Quad, Enum.EasingDirection.Out)
--   TweenService:Create(door, info, { Position = door.Position + Vector3.new(0, 10, 0) }):Play()
-- Works on numbers, Vector3, Color3, CFrame, UDim2 and Vector2 properties.
TweenInfo = {}
function TweenInfo.new(time, style, direction, repeatCount, reverses, delayTime)
    return { ClassName = "TweenInfo", Time = time or 1, EasingStyle = tostring(style or "Quad"),
             EasingDirection = tostring(direction or "Out"), RepeatCount = repeatCount or 0,
             Reverses = reverses or false, DelayTime = delayTime or 0 }
end
local function bareName(s) return (tostring(s):match("([%w]+)$")) end
local easeIn = {
    Linear = function(t) return t end,
    Quad = function(t) return t * t end,
    Cubic = function(t) return t * t * t end,
    Quart = function(t) return t ^ 4 end,
    Quint = function(t) return t ^ 5 end,
    Sine = function(t) return 1 - math.cos(t * math.pi / 2) end,
    Exponential = function(t) return t == 0 and 0 or 2 ^ (10 * (t - 1)) end,
    Circular = function(t) return 1 - math.sqrt(1 - t * t) end,
    Back = function(t) local s = 1.70158; return t * t * ((s + 1) * t - s) end,
    Elastic = function(t)
        if t == 0 or t == 1 then return t end
        return -(2 ^ (10 * (t - 1))) * math.sin((t - 1.075) * (2 * math.pi) / 0.3)
    end,
    Bounce = function(t)
        t = 1 - t
        local v
        if t < 1 / 2.75 then v = 7.5625 * t * t
        elseif t < 2 / 2.75 then t = t - 1.5 / 2.75; v = 7.5625 * t * t + 0.75
        elseif t < 2.5 / 2.75 then t = t - 2.25 / 2.75; v = 7.5625 * t * t + 0.9375
        else t = t - 2.625 / 2.75; v = 7.5625 * t * t + 0.984375 end
        return 1 - v
    end,
}
local function ease(style, dir, t)
    local f = easeIn[bareName(style)] or easeIn.Quad
    dir = bareName(dir)
    if dir == "In" then return f(t) end
    if dir == "InOut" then
        if t < 0.5 then return f(t * 2) / 2 end
        return 1 - f((1 - t) * 2) / 2
    end
    return 1 - f(1 - t)   -- Out
end
local function lerpValue(a, b, t)
    if type(a) == "number" then return a + (b - a) * t end
    if type(a) == "boolean" or type(a) == "string" then return t < 1 and a or b end
    return a:Lerp(b, t)
end
TweenService = { ClassName = "TweenService", Name = "TweenService" }
function TweenService:GetValue(alpha, style, direction) return ease(style, direction, math.clamp(alpha, 0, 1)) end
function TweenService:Create(obj, info, goals)
    info = info or TweenInfo.new()
    local tw = { ClassName = "Tween", Instance = obj, TweenInfo = info, PlaybackState = "Begin" }
    tw.Completed = luaSignal()
    local run = 0   -- which Play is running (a new Play or Cancel stops the old one)
    function tw:Play()
        run = run + 1
        local me = run
        self.PlaybackState = "Playing"
        task.spawn(function()
            if info.DelayTime > 0 then task.wait(info.DelayTime) end
            local loops = info.RepeatCount < 0 and math.huge or info.RepeatCount
            local done = 0
            while true do
                local from = {}
                for k in pairs(goals) do from[k] = obj[k] end
                for pass = 1, info.Reverses and 2 or 1 do
                    local start = time()
                    while true do
                        if run ~= me then return end
                        local a = info.Time <= 0 and 1 or math.min(1, (time() - start) / info.Time)
                        local e = ease(info.EasingStyle, info.EasingDirection, a)
                        if pass == 2 then e = 1 - e end
                        for k, goal in pairs(goals) do obj[k] = lerpValue(from[k], goal, e) end
                        if a >= 1 then break end
                        task.wait()
                    end
                end
                done = done + 1
                if done > loops then break end
                if info.Reverses then
                    -- (back where it started: go again)
                else
                    for k, v in pairs(from) do obj[k] = v end
                end
            end
            if run == me then self.PlaybackState = "Completed"; self.Completed:Fire("Completed") end
        end)
    end
    function tw:Pause() run = run + 1; self.PlaybackState = "Paused" end
    function tw:Cancel()
        run = run + 1
        self.PlaybackState = "Cancelled"
        self.Completed:Fire("Cancelled")
    end
    tw.Destroy = tw.Cancel
    return tw
end

-- CutsceneService: plays a camera fly-through made in Studio (Tools > Cutscene Maker).
-- A cutscene is a Model (with the attribute Cutscene = true) holding "shot" parts: the
-- camera goes from shot to shot in order (by their Order attribute, else by name: Shot1,
-- Shot2...), looking the way each shot part faces. Each shot can say how many seconds it
-- takes to get there (Time, 2 by default), how long to stay (Hold) and its FieldOfView.
--   CutsceneService:Play(workspace.Intro)   -- waits until it's over
--   CutsceneService:Stop()
-- A cutscene with PlayOnStart = true plays by itself when the game starts.
CutsceneService = { ClassName = "CutsceneService", Name = "CutsceneService", Playing = nil }
CutsceneService.Finished = luaSignal()
local cutRun = 0
local function shotsOf(cut)
    local shots = {}
    for _, c in ipairs(cut:GetChildren()) do
        if c:IsA("BasePart") then table.insert(shots, c) end
    end
    local function num(s) return tonumber(tostring(s.Name):match("(%d+)%s*$")) or math.huge end
    table.sort(shots, function(a, b)
        local oa, ob = a:GetAttribute("Order"), b:GetAttribute("Order")
        if oa and ob and oa ~= ob then return oa < ob end
        if num(a) ~= num(b) then return num(a) < num(b) end
        return tostring(a.Name) < tostring(b.Name)
    end)
    return shots
end
CutsceneService.GetShots = function(_, cut) return shotsOf(cut) end
-- Catmull-Rom through p1 -> p2 (p0 and p3 are the shots either side): a smooth curve.
local function curve(p0, p1, p2, p3, t)
    local t2, t3 = t * t, t * t * t
    return (p1 * 2 + (p2 - p0) * t + (p0 * 2 - p1 * 5 + p2 * 4 - p3) * t2 + (p1 * 3 - p0 - p2 * 3 + p3) * t3) * 0.5
end
local function smooth(t) return t * t * (3 - 2 * t) end
function CutsceneService:Stop()
    if not self.Playing then return end
    cutRun = cutRun + 1
    local cut = self.Playing
    self.Playing = nil
    local cam = workspace.CurrentCamera
    cam.CameraType = Enum.CameraType.Custom
    cam.FieldOfView = 70
    self.Finished:Fire(cut, false)
end
function CutsceneService:Play(cut)
    if type(cut) == "nil" or type(cut) == "string" or type(cut) == "number" then error("CutsceneService:Play needs the cutscene's Model", 2) end
    local shots = shotsOf(cut)
    if #shots == 0 then warn("Cutscene " .. cut.Name .. " has no shots in it"); return end
    self:Stop()
    cutRun = cutRun + 1
    local me = cutRun
    self.Playing = cut
    local cam = workspace.CurrentCamera
    local oldFov = cam.FieldOfView
    cam.CameraType = Enum.CameraType.Scriptable
    cam.CFrame = shots[1].CFrame
    cam.FieldOfView = shots[1]:GetAttribute("FieldOfView") or oldFov
    local function hold(s)
        local h = s:GetAttribute("Hold") or 0
        if h > 0 then task.wait(h) end
    end
    hold(shots[1])
    for i = 2, #shots do
        if cutRun ~= me then return end
        local a, b = shots[i - 1], shots[i]
        local p0 = (shots[i - 2] or a).Position
        local p3 = (shots[i + 1] or b).Position
        local fromFov = a:GetAttribute("FieldOfView") or oldFov
        local toFov = b:GetAttribute("FieldOfView") or fromFov
        local length = math.max(0, b:GetAttribute("Time") or 2)
        local start = time()
        while true do
            if cutRun ~= me then return end
            local t = length <= 0 and 1 or math.min(1, (time() - start) / length)
            local e = smooth(t)
            local pos = curve(p0, a.Position, b.Position, p3, e)
            cam.CFrame = CFrame.new(pos) * a.CFrame.Rotation:Lerp(b.CFrame.Rotation, e)
            cam.FieldOfView = fromFov + (toFov - fromFov) * e
            if t >= 1 then break end
            task.wait()
        end
        hold(b)
    end
    if cutRun ~= me then return end
    self.Playing = nil
    cam.CameraType = Enum.CameraType.Custom
    cam.FieldOfView = oldFov
    self.Finished:Fire(cut, true)
end
-- When the game starts: the shot parts are only markers, so they go invisible; and cutscenes
-- marked PlayOnStart play for the person playing (not on a game server, which sees nothing).
task.spawn(function()
    task.wait()
    local starters = {}
    for _, d in ipairs(workspace:GetDescendants()) do
        if d:GetAttribute("Cutscene") == true then
            for _, s in ipairs(shotsOf(d)) do
                s.Transparency = 1
                s.CanCollide = false
            end
            if d:GetAttribute("PlayOnStart") == true then table.insert(starters, d) end
        end
    end
    if LocalPlayer then
        for _, d in ipairs(starters) do CutsceneService:Play(d) end
    end
end)

-- HttpService: JSON in and out, and unique ids. (Games can't reach other websites.)
HttpService = { ClassName = "HttpService", Name = "HttpService", HttpEnabled = false }
local function jsonString(s)
    return '"' .. s:gsub('[%c"\\]', function(c)
        local map = { ['"'] = '\\"', ['\\'] = '\\\\', ['\n'] = '\\n', ['\r'] = '\\r', ['\t'] = '\\t' }
        return map[c] or string.format("\\u%04x", c:byte())
    end) .. '"'
end
local function encode(v, depth)
    depth = depth or 0
    if depth > 100 then error("JSONEncode: that table goes too deep (or contains itself)", 0) end
    local t = type(v)
    if v == nil then return "null"
    elseif t == "boolean" then return tostring(v)
    elseif t == "number" then
        if v ~= v or v == math.huge or v == -math.huge then return "null" end
        if math.type and math.type(v) == "integer" then return tostring(v) end
        return string.format("%.14g", v)
    elseif t == "string" then return jsonString(v)
    elseif t == "table" then
        local n = #v
        local isArray = n > 0 or next(v) == nil
        if isArray then for k in pairs(v) do if type(k) ~= "number" or k < 1 or k > n or k % 1 ~= 0 then isArray = false break end end end
        local parts = {}
        if isArray then
            for i = 1, n do parts[i] = encode(v[i], depth + 1) end
            return "[" .. table.concat(parts, ",") .. "]"
        end
        for k, val in pairs(v) do parts[#parts + 1] = jsonString(tostring(k)) .. ":" .. encode(val, depth + 1) end
        return "{" .. table.concat(parts, ",") .. "}"
    end
    error("JSONEncode can't save a " .. t, 0)
end
function HttpService:JSONEncode(v) return encode(v) end
function HttpService:JSONDecode(s)
    local pos = 1
    local function ws() pos = s:find("[^ \t\r\n]", pos) or #s + 1 end
    local value
    local function str()
        local out = {}
        pos = pos + 1
        while true do
            local c = s:sub(pos, pos)
            if c == "" then error("JSONDecode: a string never ends", 0) end
            if c == '"' then pos = pos + 1 break end
            if c == "\\" then
                local e = s:sub(pos + 1, pos + 1)
                local map = { b = "\b", f = "\f", n = "\n", r = "\r", t = "\t" }
                if e == "u" then
                    out[#out + 1] = utf8.char(tonumber(s:sub(pos + 2, pos + 5), 16) or 63)
                    pos = pos + 6
                else
                    out[#out + 1] = map[e] or e
                    pos = pos + 2
                end
            else
                out[#out + 1] = c
                pos = pos + 1
            end
        end
        return table.concat(out)
    end
    value = function()
        ws()
        local c = s:sub(pos, pos)
        if c == "{" then
            local t = {}
            pos = pos + 1; ws()
            if s:sub(pos, pos) == "}" then pos = pos + 1 return t end
            while true do
                ws()
                local k = str()
                ws()
                if s:sub(pos, pos) ~= ":" then error("JSONDecode: expected ':' at " .. pos, 0) end
                pos = pos + 1
                t[k] = value()
                ws()
                local d = s:sub(pos, pos); pos = pos + 1
                if d == "}" then return t end
                if d ~= "," then error("JSONDecode: expected ',' or '}' at " .. (pos - 1), 0) end
            end
        elseif c == "[" then
            local t = {}
            pos = pos + 1; ws()
            if s:sub(pos, pos) == "]" then pos = pos + 1 return t end
            while true do
                t[#t + 1] = value()
                ws()
                local d = s:sub(pos, pos); pos = pos + 1
                if d == "]" then return t end
                if d ~= "," then error("JSONDecode: expected ',' or ']' at " .. (pos - 1), 0) end
            end
        elseif c == '"' then return str()
        elseif s:sub(pos, pos + 3) == "true" then pos = pos + 4 return true
        elseif s:sub(pos, pos + 4) == "false" then pos = pos + 5 return false
        elseif s:sub(pos, pos + 3) == "null" then pos = pos + 4 return nil
        end
        local num = s:match("^-?%d+%.?%d*[eE]?[-+]?%d*", pos)
        if not num or num == "" then error("JSONDecode: unexpected '" .. c .. "' at " .. pos, 0) end
        pos = pos + #num
        return tonumber(num)
    end
    local v = value()
    ws()
    if pos <= #s then error("JSONDecode: extra text at " .. pos, 0) end
    return v
end
function HttpService:GenerateGUID(braces)
    local g = string.gsub("xxxxxxxx-xxxx-4xxx-yxxx-xxxxxxxxxxxx", "[xy]", function(c)
        local v = c == "x" and math.random(0, 15) or math.random(8, 11)
        return string.format("%X", v)
    end)
    if braces == false then return g end
    return "{" .. g .. "}"
end
function HttpService:UrlEncode(s)
    return (tostring(s):gsub("[^%w%-_%.~]", function(c) return string.format("%%%02X", c:byte()) end))
end

-- Web requests (GetAsync / PostAsync / RequestAsync), from Scripts on the server only. They go
-- through the Guts&Bolts server, never straight from the host's computer:
--   * only to the sites on Guts&Bolts' list (lyreto.com for now), only over https;
--   * only for games whose creator turned on "Web requests" (the game's Settings on the website);
--   * secrets (HttpService:GetSecret) are put in by the Guts&Bolts server, so whoever hosts the
--     server never sees them. A Secret can only go in a header, to the site it was saved for.
--   local r = HttpService:RequestAsync({ Url = "https://lyreto.com/api/...", Method = "POST",
--       Headers = { ["Content-Type"] = "application/json",
--                   Authorization = HttpService:GetSecret("LyretoKey"):AddPrefix("Bearer ") },
--       Body = HttpService:JSONEncode({ text = "hi" }) })
--   print(r.Success, r.StatusCode, r.Body)
do
    local httpStart, httpDone = __gb_httpStart, __gb_httpDone
    local secrets = setmetatable({}, { __mode = "k" })   -- Secret -> { name, prefix, suffix } (scripts can't look inside)
    local secretMeta = { __type = "Secret", __metatable = "Secret" }
    local secretMethods = {}
    secretMeta.__index = secretMethods
    secretMeta.__tostring = function() return "Secret" end
    secretMeta.__concat = function() error("A Secret can't be joined to text: use secret:AddPrefix(text) or secret:AddSuffix(text)", 2) end
    local function makeSecret(name, prefix, suffix)
        local s = setmetatable({}, secretMeta)
        secrets[s] = { name, prefix, suffix }
        return s
    end
    function secretMethods:AddPrefix(text)
        local d = secrets[self]
        if not d then error("AddPrefix: call it on a Secret (secret:AddPrefix(\"Bearer \"))", 2) end
        return makeSecret(d[1], tostring(text) .. d[2], d[3])
    end
    function secretMethods:AddSuffix(text)
        local d = secrets[self]
        if not d then error("AddSuffix: call it on a Secret (secret:AddSuffix(text))", 2) end
        return makeSecret(d[1], d[2], d[3] .. tostring(text))
    end
    function HttpService:GetSecret(name)
        if type(name) ~= "string" or #name < 1 or #name > 50 or not name:match("^[%w_]+$") then
            error("HttpService:GetSecret: secret names are 1-50 letters, numbers and _", 2)
        end
        return makeSecret(name, "", "")
    end
    local function utf8Text(call, what, v)
        if utf8.len(v) == nil then error(call .. ": " .. what .. " must be plain (UTF-8) text", 4) end
        return v
    end
    local function send(call, opts)
        local url, method, body = opts.Url, opts.Method or "GET", opts.Body
        if type(url) ~= "string" then error(call .. ": Url must be text, like \"https://lyreto.com/...\"", 3) end
        if type(method) ~= "string" then error(call .. ": Method must be text (GET, POST, PUT, PATCH, DELETE)", 3) end
        if body ~= nil and type(body) ~= "string" then error(call .. ": Body must be text (HttpService:JSONEncode makes text from a table)", 3) end
        local headers = {}
        if opts.Headers ~= nil then
            if type(opts.Headers) ~= "table" then error(call .. ": Headers must be a table of name = text", 3) end
            for k, v in pairs(opts.Headers) do
                if type(k) ~= "string" then error(call .. ": header names must be text", 3) end
                local d = secrets[v]
                if d then headers[k] = { secret = d[1], prefix = utf8Text(call, "a Secret's prefix", d[2]), suffix = utf8Text(call, "a Secret's suffix", d[3]) }
                elseif type(v) == "string" or type(v) == "number" then headers[k] = utf8Text(call, "header " .. k, tostring(v))
                else error(call .. ": header " .. k .. " must be text or a Secret", 3) end
            end
        end
        local req = { url = utf8Text(call, "Url", url), method = method:upper(), headers = headers }
        if body ~= nil then req.body = utf8Text(call, "Body", body) end
        local ticket = httpStart(req)
        while true do
            local done, r = httpDone(ticket)
            if done then
                if not r.ok then error(call .. ": " .. tostring(r.error), 3) end
                local status = tonumber(r.status) or 0
                return { Success = status >= 200 and status < 300, StatusCode = status, StatusMessage = r.statusText or "",
                         Headers = type(r.headers) == "table" and r.headers or {}, Body = r.body or "" }
            end
            task.wait()
        end
    end
    function HttpService:RequestAsync(opts)
        if type(opts) ~= "table" then error("HttpService:RequestAsync needs a table: { Url = ..., Method = ..., Headers = ..., Body = ... }", 2) end
        return send("HttpService:RequestAsync", opts)
    end
    function HttpService:GetAsync(url, _noCache, headers)
        local r = send("HttpService:GetAsync", { Url = url, Method = "GET", Headers = headers })
        if not r.Success then error("HttpService:GetAsync: the site answered " .. r.StatusCode .. " " .. r.StatusMessage, 2) end
        return r.Body
    end
    local contentTypes = { ApplicationJson = "application/json", ApplicationXml = "application/xml",
                           ApplicationUrlEncoded = "application/x-www-form-urlencoded", TextPlain = "text/plain", TextXml = "text/xml" }
    function HttpService:PostAsync(url, data, contentType, _compress, headers)
        local h = {}
        if headers ~= nil then
            if type(headers) ~= "table" then error("HttpService:PostAsync: headers must be a table", 2) end
            for k, v in pairs(headers) do h[k] = v end
        end
        local ct = "application/json"
        if type(contentType) == "string" then ct = contentType
        elseif type(contentType) == "table" or type(contentType) == "userdata" then ct = contentTypes[tostring(contentType.Name)] or ct end
        local hasType = false
        for k in pairs(h) do if type(k) == "string" and k:lower() == "content-type" then hasType = true end end
        if not hasType then h["Content-Type"] = ct end
        local r = send("HttpService:PostAsync", { Url = url, Method = "POST", Headers = h, Body = data == nil and "" or tostring(data) })
        if not r.Success then error("HttpService:PostAsync: the site answered " .. r.StatusCode .. " " .. r.StatusMessage, 2) end
        return r.Body
    end
end

-- Chat from scripts, on the server:
--   Players.PlayerChatted:Connect(function(player, message) ... end)   -- anyone says something
--   player.Chatted:Connect(function(message) ... end)                   -- this player does
-- (What they said after the chat filter. Whispers to one person aren't included.)
--   game:GetService("TextChatService"):DisplaySystemMessage("The round starts!")
-- puts a grey line in everyone's chat (from a LocalScript: only in that player's own chat).
-- At most 20 lines every 10 seconds; they go through the chat filter too.
do
    makeChatted = luaSignal
    Players.PlayerChatted = luaSignal()
    function __gb_chatted(name, text)
        local who
        for _, p in ipairs(playerList) do if p.Name == name then who = p break end end
        if who == nil then return end
        Players.PlayerChatted:Fire(who, text)
        local own = rawget(who, "Chatted")
        if own then own:Fire(text) end
    end
    local systemChat = __gb_systemChat
    addMethod("DisplaySystemMessage", function(_, text)
        if text == nil then error("DisplaySystemMessage needs the text to show", 2) end
        systemChat(tostring(text))
    end)
    __gb_chatLine = function(text) systemChat(tostring(text), true) end   -- (StarterGui:SetCore("ChatMakeSystemMessage"))
end

-- TextService:FilterStringAsync(text, fromUserId, context): text through Guts&Bolts' chat filter,
-- like Roblox's. The result has :GetNonChatStringForBroadcastAsync(), :GetNonChatStringForUserAsync(id)
-- and :GetChatForUserAsync(id) (all the same filtered text here).
do
    local filterText = __gb_filterText
    local resultMeta = { __type = "TextFilterResult", __tostring = function() return "TextFilterResult" end }
    resultMeta.__index = {
        GetNonChatStringForBroadcastAsync = function(self) return rawget(self, "__text") end,
        GetNonChatStringForUserAsync = function(self) return rawget(self, "__text") end,
        GetChatForUserAsync = function(self) return rawget(self, "__text") end,
    }
    TextService = { Name = "TextService", ClassName = "TextService" }
    function TextService:FilterStringAsync(text, fromUserId, context)
        if type(text) ~= "string" then error("FilterStringAsync needs the text first", 2) end
        return setmetatable({ __text = filterText(text) }, resultMeta)
    end
    function TextService:GetTextSize(text, size, font, frame)
        -- (roughly: half the font size per letter)
        local n = utf8.len(tostring(text)) or #tostring(text)
        return Vector2.new(n * (tonumber(size) or 14) * 0.5, tonumber(size) or 14)
    end
end

-- RunService:IsServer() / IsClient() / IsStudio() / IsRunning(), and game.JobId (below).
do
    local runInfo = __gb_runInfo
    function RunService:IsServer() local s = runInfo() return s end
    function RunService:IsClient() local _, c = runInfo() return c end
    function RunService:IsStudio() local _, _, st = runInfo() return st end
    function RunService:IsRunning() return true end
    function RunService:IsRunMode() local _, _, st = runInfo() return st end
end

-- Luau's table.clear (empties a table, keeping the same table).
function table.clear(t) for k in pairs(t) do t[k] = nil end end

-- Luau's generalized iteration (`for i, v in list do`): Roblox scripts get their loops rewritten
-- to `for i, v in __gb_iter(list) do` (see Luau.cpp). A function (pairs(t), ipairs(t)...) goes
-- through as it is; a table walks like pairs, or its __iter if it has one.
function __gb_iter(x, ...)
    if type(x) == "function" then return x, ... end
    local mt = getmetatable(x)
    if type(mt) == "table" then
        if rawget(mt, "__iter") then return rawget(mt, "__iter")(x) end
        if rawget(mt, "__call") then return x, ... end
    end
    if type(x) == "table" then return next, x, nil end
    return x, ...   -- (Lua says what's wrong)
end

-- Random.new(seed): its own stream of random numbers (the same seed, the same numbers).
Random = {}
function Random.new(seed)
    local state = math.floor(tonumber(seed) or (os.time() + math.random(1, 1000000))) % 2147483646 + 1
    local r = { ClassName = "Random" }
    local function step()
        state = (state * 48271) % 2147483647
        return (state - 1) / 2147483646
    end
    function r:NextNumber(lo, hi)
        lo, hi = lo or 0, hi or 1
        return lo + (hi - lo) * step()
    end
    function r:NextInteger(lo, hi)
        if hi < lo then lo, hi = hi, lo end
        return math.min(hi, lo + math.floor(step() * (hi - lo + 1)))
    end
    function r:NextUnitVector()
        local z = r:NextNumber(-1, 1)
        local a = r:NextNumber(0, math.pi * 2)
        local s = math.sqrt(1 - z * z)
        return Vector3.new(s * math.cos(a), s * math.sin(a), z)
    end
    function r:Shuffle(t)
        for i = #t, 2, -1 do
            local j = r:NextInteger(1, i)
            t[i], t[j] = t[j], t[i]
        end
    end
    function r:Clone()
        local c = Random.new(1)
        local saved = state
        -- (copy the state by stepping a fresh one to the same place)
        c._set(saved)
        return c
    end
    function r._set(v) state = v end
    return r
end

-- math.noise(x [, y, z]): smooth "Perlin" noise between about -1 and 1 (0 on whole numbers),
-- for hills, wobbly lights, wind...
do
    local perm = {}
    local base = Random.new(1234)
    local p = {}
    for i = 0, 255 do p[i] = i end
    for i = 255, 1, -1 do local j = base:NextInteger(0, i); p[i], p[j] = p[j], p[i] end
    for i = 0, 511 do perm[i] = p[i % 256] end
    local function fade(t) return t * t * t * (t * (t * 6 - 15) + 10) end
    local function grad(h, x, y, z)
        h = h % 16
        local u = h < 8 and x or y
        local v = h < 4 and y or ((h == 12 or h == 14) and x or z)
        return ((h % 2 == 0) and u or -u) + ((h % 4 < 2) and v or -v)
    end
    function math.noise(x, y, z)
        x, y, z = x or 0, y or 0, z or 0
        local X, Y, Z = math.floor(x) % 256, math.floor(y) % 256, math.floor(z) % 256
        x, y, z = x - math.floor(x), y - math.floor(y), z - math.floor(z)
        local u, v, w = fade(x), fade(y), fade(z)
        local A, B = perm[X] + Y, perm[X + 1] + Y
        local AA, AB, BA, BB = perm[A] + Z, perm[A + 1] + Z, perm[B] + Z, perm[B + 1] + Z
        local function lerp(t, a, b) return a + t * (b - a) end
        return lerp(w, lerp(v, lerp(u, grad(perm[AA], x, y, z), grad(perm[BA], x - 1, y, z)),
                               lerp(u, grad(perm[AB], x, y - 1, z), grad(perm[BB], x - 1, y - 1, z))),
                       lerp(v, lerp(u, grad(perm[AA + 1], x, y, z - 1), grad(perm[BA + 1], x - 1, y, z - 1)),
                               lerp(u, grad(perm[AB + 1], x, y - 1, z - 1), grad(perm[BB + 1], x - 1, y - 1, z - 1))))
    end
end

-- Explosion, like Roblox's: make one, set it up, parent it (to workspace) and BOOM.
--   local e = Instance.new("Explosion")
--   e.Position = bomb.Position
--   e.BlastRadius = 20          -- how far it reaches
--   e.BlastPressure = 500000    -- how hard it hits (500000 = normal)
--   e.Hit:Connect(function(part, distance) ... end)
--   e.Parent = workspace
-- Extras (Guts&Bolts): e.Smoke (true), e.Fire (seconds of fires left burning),
-- e.MushroomCloud (true / false; big blasts get one anyway), e.Destroy (rips anchored
-- parts loose near the middle: craters), e.Visible = false (just the push).
-- Big blasts near water throw up spray, make waves, and big enough ones a tsunami.
do
    local explode = Explode
    local function explosion(parent)
        local hit = luaSignal()
        local o = { ClassName = "Explosion", Name = "Explosion", Position = Vector3.new(0, 0, 0), BlastRadius = 4,
                    BlastPressure = 500000, DestroyJointRadiusPercent = 1, ExplosionType = "Craters", Visible = true,
                    Smoke = true, Fire = 0, Destroy = false, Hit = hit }
        local fired = false
        local function go(self)
            if fired then return end
            fired = true
            local mush = rawget(self, "MushroomCloud")
            local hits = explode(self.Position, self.BlastRadius, (self.BlastPressure or 500000) / 500000, {
                Smoke = self.Smoke, Fire = self.Fire, Destroy = self.Destroy, Visible = self.Visible,
                MushroomCloud = mush, JointBreak = self.DestroyJointRadiusPercent })
            for _, h in ipairs(hits or {}) do hit:Fire(h[1], h[2]) end
        end
        function o:IsA(c) return c == "Explosion" or c == "Instance" end
        function o:Destroy() fired = true end
        function o:GetFullName() return "Explosion" end
        local proxy = setmetatable({}, {
            __index = function(_, k)
                if k == "Parent" then return rawget(o, "_parent") end
                return o[k]
            end,
            __newindex = function(t, k, v)
                if k == "Parent" then rawset(o, "_parent", v); if v ~= nil then go(o) end
                else o[k] = v end
            end })
        if parent ~= nil then proxy.Parent = parent end
        return proxy
    end
    __gb_newExplosion = explosion
end

-- BindableEvent / BindableFunction: scripts talking to each other.
--   local ev = Instance.new("BindableEvent")      ev.Event:Connect(print)    ev:Fire("hi")
--   local fn = Instance.new("BindableFunction")   fn.OnInvoke = function(x) return x * 2 end   fn:Invoke(21)
-- (They live in the script that made them: share them through a module or _G.)
do
    local rawNew = Instance.new
    local function bindable(cls, parent)
        local o = { ClassName = cls, Name = cls, Parent = parent }
        function o:IsA(c) return c == cls or c == "Instance" end
        function o:Destroy() self.Parent = nil; self._dead = true end
        function o:GetFullName() return self.Name end
        if cls == "BindableEvent" then
            o.Event = luaSignal()
            function o:Fire(...) if not self._dead then self.Event:Fire(...) end end
        else
            function o:Invoke(...)
                if not self.OnInvoke then error("BindableFunction has no OnInvoke", 2) end
                return self.OnInvoke(...)
            end
        end
        return o
    end
    Instance.new = function(cls, parent)
        if cls == "BindableEvent" or cls == "BindableFunction" then return bindable(cls, parent) end
        if cls == "Explosion" then return __gb_newExplosion(parent) end
        if cls == "HumanoidDescription" then   -- an outfit: humanoid:ApplyDescription(d)
            local grey = Color3.fromRGB(163, 162, 165)
            local o = { ClassName = cls, Name = cls, Parent = parent,
                        HeadColor = grey, TorsoColor = grey, LeftArmColor = grey, RightArmColor = grey,
                        LeftLegColor = grey, RightLegColor = grey,
                        Shirt = 0, Pants = 0, GraphicTShirt = 0, Face = 0,
                        HatAccessory = "", HairAccessory = "", FaceAccessory = "", NeckAccessory = "",
                        ShouldersAccessory = "", WaistAccessory = "",
                        Head = 0, Torso = 0, LeftArm = 0, RightArm = 0, LeftLeg = 0, RightLeg = 0,
                        HeightScale = 1, WidthScale = 1, DepthScale = 1, HeadScale = 1,
                        BodyTypeScale = 0, ProportionScale = 0,
                        IdleAnimation = 0, WalkAnimation = 0, RunAnimation = 0, JumpAnimation = 0,
                        FallAnimation = 0, ClimbAnimation = 0, SwimAnimation = 0 }
            if __gb_descriptionMethods then __gb_descriptionMethods(o) end   -- SetAccessories, GetAccessories (AvatarScript.cpp)
            function o:IsA(c) return c == cls or c == "Instance" end
            function o:Clone() local c = {} for k, v in pairs(self) do c[k] = v end return c end
            function o:Destroy() self.Parent = nil end
            function o:GetFullName() return self.Name end
            return o
        end
        if cls == "TeleportOptions" then   -- TeleportService:TeleportAsync's options
            local o = { ClassName = "TeleportOptions", Name = "TeleportOptions", ShouldReserveServer = false,
                        ServerInstanceId = "", ReservedServerAccessCode = "" }
            function o:SetTeleportData(d) self.__data = d end
            function o:GetTeleportData() return self.__data end
            return o
        end
        return rawNew(cls, parent)
    end
end
_G = _G or {}

-- MarketplaceService: game passes, made on the game's Configure page on the website.
--   if MarketplaceService:UserOwnsGamePassAsync(player.UserId, 123) then ... end
--   MarketplaceService:PromptGamePassPurchase(player, 123)   (a Buy window pops up for them)
--   MarketplaceService.PromptGamePassPurchaseFinished:Connect(function(player, passId, bought) end)
-- Developer products (bought again and again, like coins or a revive):
--   MarketplaceService:PromptProductPurchase(player, 456)
--   MarketplaceService.ProcessReceipt = function(info)   -- info.PlayerId, .ProductId, .PurchaseId, .CurrencySpent
--       (give them the thing)
--       return Enum.ProductPurchaseDecision.PurchaseGranted   -- or NotProcessedYet: asked again later
--   end
do
    local lookup, ready, owns, prompt, results = __gb_passLookup, __gb_passReady, __gb_passOwns, __gb_passPrompt, __gb_passResults
    local receiptCheck, receiptsNow, receiptDone = __gb_receiptCheck, __gb_receipts, __gb_receiptDone
    local finished, productFinished = Instance.new("BindableEvent"), Instance.new("BindableEvent")
    MarketplaceService = { Name = "MarketplaceService", ClassName = "MarketplaceService",
                           PromptGamePassPurchaseFinished = finished.Event, PromptProductPurchaseFinished = productFinished.Event }
    local function userIdOf(p) if type(p) == "table" then return p.UserId or 0 end return tonumber(p) or 0 end
    function MarketplaceService:UserOwnsGamePassAsync(user, passId)
        local id = userIdOf(user)
        if id <= 0 then return false end
        lookup(id)
        local tries = 0
        while not ready(id) and tries < 100 do task.wait(0.05); tries = tries + 1 end
        return owns(id, tostring(passId))
    end
    local listening = false
    local function listen()
        if listening then return end
        listening = true
        RunService.Heartbeat:Connect(function()
            for _, r in ipairs(results()) do
                local product = r[2]:match("^product:(.*)$")
                if product then
                    productFinished:Fire(r[1], tonumber(product) or product, r[3])   -- (Roblox passes the UserId here)
                else
                    local who
                    for _, pl in ipairs(Players:GetPlayers()) do if pl.UserId == r[1] then who = pl end end
                    if who then finished:Fire(who, tonumber(r[2]) or r[2], r[3]) end
                end
            end
        end)
    end
    function MarketplaceService:PromptGamePassPurchase(player, passId)
        prompt(userIdOf(player), tostring(passId))
        listen()
    end
    function MarketplaceService:PromptProductPurchase(player, productId)
        prompt(userIdOf(player), "product:" .. tostring(productId))
        listen()
    end
    -- Receipts: each player's waiting ones are fetched when ProcessReceipt is set (and they're
    -- in the game), handed to it one at a time, and the server is told which were given out.
    local checked = {}
    RunService.Heartbeat:Connect(function()
        local process = rawget(MarketplaceService, "ProcessReceipt")
        if type(process) ~= "function" then return end
        for _, pl in ipairs(Players:GetPlayers()) do
            if pl.UserId > 0 and not checked[pl.UserId] then checked[pl.UserId] = true; receiptCheck(pl.UserId) end
        end
        for _, r in ipairs(receiptsNow()) do
            local userId, receipt = r[1], r[2]
            task.spawn(function()
                local ok, decision = pcall(process, { PlayerId = userId, ProductId = tonumber(r[3]) or r[3], PurchaseId = receipt,
                                                      CurrencySpent = r[4], CurrencyType = "Bolts" })
                if not ok then warn("ProcessReceipt: " .. tostring(decision)) end
                local granted = ok and decision == Enum.ProductPurchaseDecision.PurchaseGranted
                receiptDone(userId, receipt, granted)
                if not granted then task.delay(30, function() checked[userId] = nil end) end   -- try again in a bit
            end)
        end
    end)
    function MarketplaceService:GetProductInfo(id) return { AssetId = tonumber(id) or id, Name = tostring(id) } end
    GamePassService = { Name = "GamePassService", ClassName = "GamePassService" }
    function GamePassService:PlayerHasPass(player, passId) return MarketplaceService:UserOwnsGamePassAsync(player, passId) end
end

-- PhysicsService: collision groups. Every part is in one (part.CollisionGroup, "Default"
-- to start with); groups that aren't collidable pass through each other.
--   PhysicsService:RegisterCollisionGroup("Players")
--   PhysicsService:CollisionGroupSetCollidable("Players", "Players", false)   -- players walk through each other
--   for _, p in ipairs(character:GetDescendants()) do if p:IsA("BasePart") then p.CollisionGroup = "Players" end end
local PhysicsService = { Name = "PhysicsService", ClassName = "PhysicsService" }
do
    local cg = __gb_cgroups
    local function call(what, ...)
        local r, err = cg(what, ...)
        if r == nil then error(err, 3) end
        return r
    end
    local function str(v, what)
        if type(v) ~= "string" then error(what .. " must be a string (a collision group's name)", 3) end
        return v
    end
    function PhysicsService:RegisterCollisionGroup(name) call("register", str(name, "the name")) end
    function PhysicsService:UnregisterCollisionGroup(name) call("unregister", str(name, "the name")) end
    function PhysicsService:RenameCollisionGroup(from, to) call("rename", str(from, "the old name"), str(to, "the new name")) end
    function PhysicsService:IsCollisionGroupRegistered(name) return call("registered", str(name, "the name")) end
    function PhysicsService:GetRegisteredCollisionGroups() return call("list") end
    function PhysicsService:CollisionGroupSetCollidable(a, b, collidable)
        if type(collidable) ~= "boolean" then error("CollisionGroupSetCollidable needs true or false as its third argument", 2) end
        call("set", str(a, "the first group"), str(b, "the second group"), collidable)
    end
    function PhysicsService:CollisionGroupsAreCollidable(a, b) return call("get", str(a, "the first group"), str(b, "the second group")) end
    function PhysicsService:GetMaxCollisionGroups() return 32 end
    -- The older names (still in lots of games).
    function PhysicsService:CreateCollisionGroup(name)
        if cg("registered", str(name, "the name")) then error("there's already a collision group called '" .. name .. "'", 2) end
        return call("register", name)
    end
    function PhysicsService:RemoveCollisionGroup(name) call("unregister", str(name, "the name")) end
    function PhysicsService:GetCollisionGroupId(name) return call("id", str(name, "the name")) end
    function PhysicsService:GetCollisionGroupName(id) return call("name", id) end
    function PhysicsService:GetCollisionGroups() return call("list") end
    function PhysicsService:SetPartCollisionGroup(part, name)
        if type(part) ~= "userdata" or not part:IsA("BasePart") then error("SetPartCollisionGroup needs a part", 2) end
        if not cg("registered", str(name, "the name")) then error("there's no collision group called '" .. name .. "'", 2) end
        part.CollisionGroup = name
    end
    function PhysicsService:GetPartCollisionGroup(part) return call("id", part.CollisionGroup) end
    function PhysicsService:CollisionGroupContainsPart(name, part) return part.CollisionGroup == str(name, "the name") end
    function PhysicsService:IsA(c) return c == "PhysicsService" or c == "Instance" end
    setmetatable(PhysicsService, { __tostring = function() return "PhysicsService" end })
end

-- VRService: the player's VR headset (Guts&Bolts Player, Settings > Play in VR).
-- VREnabled is kept up to date. GetUserCFrame(Enum.UserCFrame.Head / LeftHand /
-- RightHand) is where that is, in studs from where VR started (like Roblox, add it
-- to the place you want it relative to). UserCFrameChanged fires every frame for
-- each one the headset can see.
do
    local vrCFrame = __gb_vrCFrame
    VRService = { Name = "VRService", ClassName = "VRService", VREnabled = false,
                  GuiInputUserCFrame = "RightHand", UserCFrameChanged = luaSignal() }
    function VRService:GetUserCFrame(kind) return (vrCFrame(tostring(kind))) end
    function VRService:GetUserCFrameEnabled(kind) return select(2, vrCFrame(tostring(kind))) end
    function VRService:RecenterUserHeadCFrame() end
    function VRService:IsA(c) return c == "VRService" or c == "Instance" end
    setmetatable(VRService, { __tostring = function() return "VRService" end })
    UserInputService.VREnabled = false
    local kinds = { "Head", "LeftHand", "RightHand" }
    RunService.Heartbeat:Connect(function()
        if not VRService.VREnabled then return end
        for _, k in ipairs(kinds) do
            local cf, ok = vrCFrame(k)
            if ok then VRService.UserCFrameChanged:Fire(k, cf) end
        end
    end)
end

local services = { Workspace = workspace, PathfindingService = PathfindingService, BadgeService = BadgeService, TeleportService = TeleportService, Debris = Debris, Teams = Teams, Players = Players, Lighting = Lighting,
                   MarketplaceService = MarketplaceService, GamePassService = GamePassService,
                   RunService = RunService, UserInputService = UserInputService, Gui = Gui,
                   CollectionService = CollectionService, DataStoreService = DataStoreService,
                   MessagingService = MessagingService, MemoryStoreService = MemoryStoreService,
                   TweenService = TweenService, HttpService = HttpService, CutsceneService = CutsceneService,
                   ProximityPromptService = ProximityPromptService, PhysicsService = PhysicsService,
                   ContextActionService = ContextActionService, VRService = VRService, TextService = TextService }
-- The container services are folders at the top of the game (Studio shows them in the Explorer).
local storageNames = { ReplicatedStorage = true, ServerStorage = true, ReplicatedFirst = true, ServerScriptService = true,
                       StarterPack = true, StarterPlayer = true, SoundService = true, Chat = true, TextChatService = true,
                       MaterialService = true, LocalizationService = true }
local storage = __gb_storage
-- Services Guts and Bolts doesn't do much with yet: they exist (so scripts written for
-- Roblox start), their harmless calls do nothing, and anything else says so clearly.
local quiet = { ContentProvider = { PreloadAsync = true }, LogService = {}, ScriptContext = {}, TestService = {},
    Stats = {}, GuiService = {}, HapticService = {},
    PolicyService = {}, SocialService = {}, GroupService = {},
    VoiceChatService = {},
    InsertService = {},
    ChangeHistoryService = { SetWaypoint = true }, Selection = {},
    GamepadService = {}, KeyframeSequenceProvider = {}, NotificationService = {} }
local made = {}
local function quietService(name)
    if made[name] then return made[name] end
    local calls = quiet[name]
    local s = setmetatable({ Name = name, ClassName = name }, { __index = function(_, key)
        if calls[key] then return function() end end
        if type(key) == "string" and key:sub(1, 1):match("%u") then
            return function() error(name .. ":" .. key .. " isn't in Guts and Bolts yet", 2) end
        end
        return nil
    end, __tostring = function() return name end })
    made[name] = s
    return s
end
-- GuiService: the emote menu can be opened and closed from scripts (the rest is quiet).
do
    local emotesMenu = __gb_emotesMenu
    local gs = quietService("GuiService")
    rawset(gs, "SetEmotesMenuOpen", function(_, open) emotesMenu(open and true or false) end)
    rawset(gs, "GetEmotesMenuOpen", function() return emotesMenu() end)
end
-- Services added after the prelude (AnalyticsService and ExperimentService: Experiments.cpp).
local moreServices = {}
__gb_moreServices = moreServices
local function findService(name)
    if name == "StarterGui" then return __gb_uiFolder() end
    if storageNames[name] then return storage(name) end
    if services[name] ~= nil then return services[name] end
    if moreServices[name] ~= nil then return moreServices[name] end
    if quiet[name] then return quietService(name) end
    return nil
end
-- game.GameId (and game.PlaceId, the same here): this game's ID on Guts&Bolts, the number in its
-- page's address. 0 when it hasn't been published yet.
local gameId, jobId = __gb_gameId, __gb_jobId
game = setmetatable({}, { __index = function(_, name)
    if name == "GameId" or name == "PlaceId" then return gameId() end
    if name == "JobId" then return jobId() end
    return findService(name)
end })
function game:GetService(name)
    local s = findService(name)
    if s == nil then
        error("'" .. tostring(name) .. "' is not a service Guts and Bolts knows about", 2)
    end
    return s
end
-- Older Roblox scripts used the lowercase alias game:service(...).
game.service = game.GetService
game.FindService = function(_, name) return findService(name) end
Workspace = workspace

-- PhysicalProperties.new(density, friction, elasticity[, frictionWeight, elasticityWeight]),
-- or .new(Enum.Material.Wood) for a material's own; part.CustomPhysicalProperties = it.
do
    local materialPhysics = __gb_materialPhysics
    local function num(v, name, lo, hi, default)
        if v == nil then return default end
        v = tonumber(v)
        if v == nil then error("PhysicalProperties." .. name .. " must be a number", 3) end
        return math.min(hi, math.max(lo, v))
    end
    local meta = { __type = "PhysicalProperties" }
    meta.__index = function(t, k) return rawget(t, "__v")[k] end
    meta.__newindex = function() error("PhysicalProperties can't be changed: make a new one with PhysicalProperties.new", 2) end
    meta.__tostring = function(t)
        local v = rawget(t, "__v")
        return string.format("%g, %g, %g, %g, %g", v.Density, v.Friction, v.Elasticity, v.FrictionWeight, v.ElasticityWeight)
    end
    meta.__eq = function(a, b)
        local x, y = rawget(a, "__v"), rawget(b, "__v")
        for _, k in ipairs({ "Density", "Friction", "Elasticity", "FrictionWeight", "ElasticityWeight" }) do
            if x[k] ~= y[k] then return false end
        end
        return true
    end
    PhysicalProperties = {}
    function PhysicalProperties.new(density, friction, elasticity, frictionWeight, elasticityWeight)
        if type(density) == "string" then   -- a material
            local d, f, e = materialPhysics(density)
            if d == nil then error("Unknown material '" .. density .. "'", 2) end
            density, friction, elasticity, frictionWeight, elasticityWeight = d, f, e, 1, 1
        end
        if density == nil or friction == nil or elasticity == nil then
            error("PhysicalProperties.new needs a density, friction and elasticity (or a material)", 2)
        end
        return setmetatable({ __v = {
            Density = num(density, "Density", 0.01, 100, 1), Friction = num(friction, "Friction", 0, 2, 0.5),
            Elasticity = num(elasticity, "Elasticity", 0, 1, 0.3),
            FrictionWeight = num(frictionWeight, "FrictionWeight", 0, 100, 1),
            ElasticityWeight = num(elasticityWeight, "ElasticityWeight", 0, 100, 1) } }, meta)
    end
end
__gb_materialPhysics = nil

-- Handy extras that Roblox's Luau also has.
math.atan2 = math.atan2 or function(y, x) return math.atan(y, x) end
math.pow = math.pow or function(x, y) return x ^ y end
math.log10 = math.log10 or function(x) return math.log(x, 10) end
function math.clamp(x, lo, hi) if x < lo then return lo elseif x > hi then return hi end return x end
function math.sign(x) if x > 0 then return 1 elseif x < 0 then return -1 end return 0 end
function math.round(x) return math.floor(x + 0.5) end
function math.lerp(a, b, t) return a + (b - a) * t end
function string.split(s, sep)
    sep = sep or ","
    local out, start = {}, 1
    while true do
        local i, j = string.find(s, sep, start, true)
        if not i then table.insert(out, string.sub(s, start)) break end
        table.insert(out, string.sub(s, start, i - 1))
        start = j + 1
    end
    return out
end
function table.find(t, value)
    for i, v in ipairs(t) do if v == value then return i end end
    return nil
end

-- ---------------------------------------------------------------------------
-- RemoteEvents / RemoteFunctions (ScriptRemotes.cpp does the sending)
-- ---------------------------------------------------------------------------
do
    local mode, send, fireHere = __gb_remoteMode, __gb_remoteSend, __gb_remoteFire
    local invokeStart, invokeDone = __gb_invokeStart, __gb_invokeDone
    local takeInvokes, invokeReply, invokers = __gb_takeInvokes, __gb_invokeReply, __gb_invokers
    local function isPlayer(p) return type(p) == "table" and rawget(p, "UserId") ~= nil end
    local function onServer()
        if mode() == "Client" then error("only a Script on the server can do this (this is a LocalScript)", 3) end
    end
    local function needEvent(self, name)
        if self.ClassName ~= "RemoteEvent" then error(name .. " is for RemoteEvents", 3) end
    end

    -- A LocalScript tells the server something. The server's OnServerEvent gets (player, ...).
    addMethod("FireServer", function(self, ...)
        needEvent(self, "FireServer")
        if mode() == "Server" then error("FireServer is for LocalScripts", 2) end
        if mode() == "Client" then send(self, -1, ...)
        else fireHere(self, "Server", LocalPlayer, ...) end
    end)
    -- The server tells one player something. Their OnClientEvent gets (...).
    addMethod("FireClient", function(self, player, ...)
        needEvent(self, "FireClient")
        onServer()
        if not isPlayer(player) then error("FireClient needs a player first", 2) end
        if LocalPlayer and player.UserId == LocalPlayer.UserId then fireHere(self, "Client", ...)
        else send(self, player.UserId, ...) end
    end)
    -- The server tells everyone.
    addMethod("FireAllClients", function(self, ...)
        needEvent(self, "FireAllClients")
        onServer()
        if LocalPlayer then fireHere(self, "Client", ...) end
        send(self, 0, ...)
    end)

    -- A LocalScript asks the server and waits for the answer from OnServerInvoke.
    addMethod("InvokeServer", function(self, ...)
        if self.ClassName ~= "RemoteFunction" then error("InvokeServer is for RemoteFunctions", 2) end
        if mode() == "Server" then error("InvokeServer is for LocalScripts", 2) end
        if mode() ~= "Client" then
            -- Playing solo or hosting: the server's scripts are right here.
            local started = os.clock()
            while not invokers[self] do
                if os.clock() - started > 30 then error("nothing set OnServerInvoke for " .. self.Name, 2) end
                task.wait()
            end
            return invokers[self](LocalPlayer, ...)
        end
        local call, started = invokeStart(self, ...), os.clock()
        while true do
            local r = table.pack(invokeDone(call))
            if r.n > 0 then
                if not r[1] then error(r[2], 2) end
                return table.unpack(r, 2, r.n)
            end
            if os.clock() - started > 60 then error("the server didn't answer " .. self.Name, 2) end
            task.wait()
        end
    end)
    addMethod("InvokeClient", function(self)
        error("InvokeClient isn't supported (a player could freeze the server). Use a RemoteEvent instead.", 2)
    end)

    -- On the server, answer what players asked (each in its own thread so one slow
    -- answer doesn't hold up the rest).
    if mode() ~= "Client" then
        RunService.Heartbeat:Connect(function()
            for _, q in ipairs(takeInvokes()) do
                task.spawn(function()
                    local started = os.clock()
                    while not invokers[q.remote] do
                        if os.clock() - started > 30 then
                            invokeReply(q.from, q.call, false, "nothing set OnServerInvoke for " .. q.remote.Name)
                            return
                        end
                        task.wait()
                    end
                    local player = q.player or __gb_playerById(q.from, "")
                    invokeReply(q.from, q.call, pcall(invokers[q.remote], player, table.unpack(q.args, 1, q.args.n)))
                end)
            end
        end)
    end
end
-- require(module): runs a ModuleScript once; everyone who asks gets what it returned.
-- require(ID) (server only), like Roblox's require(1234567): gets that model from the
-- Library and requires its ModuleScript named MainModule. Works in the dev console too.
do
    local moduleLoad, moduleSave, libraryModel, wait = __gb_moduleLoad, __gb_moduleSave, __gb_libraryModel, task.wait
    function require(m)
        if type(m) == "number" or type(m) == "string" then
            while true do
                local state, v = libraryModel(tostring(m))
                if state == "ok" then m = v break end
                if state == "fail" then error(v, 2) end
                wait()
            end
        end
        while true do
            local fine, done, v = pcall(moduleLoad, m)
            if not fine then error((tostring(done):gsub("^prelude:%d+: ", "")), 2) end   -- (point at their line)
            if done then return v end
            if done == false then return moduleSave(m, pcall(v)) end
            wait()   -- another script is running it right now
        end
    end
end
-- The command bar: an expression's values get printed.
function __gb_cmdRun(fn)
    local r = table.pack(fn())
    if r.n == 0 then return end
    local out = {}
    for i = 1, r.n do out[i] = tostring(r[i]) end
    print(table.concat(out, "  "))
end
__gb_moduleLoad, __gb_moduleSave, __gb_libraryModel = nil, nil, nil
__gb_remoteMode, __gb_remoteSend, __gb_remoteFire, __gb_invokeStart, __gb_invokeDone = nil, nil, nil, nil, nil
__gb_takeInvokes, __gb_invokeReply, __gb_invokers, __gb_localUserId = nil, nil, nil, nil

__gb_wait, __gb_spawn, __gb_delay, __gb_character, __gb_playerName, __gb_backpack = nil, nil, nil, nil, nil, nil
__gb_noLocalPlayer = nil
__gb_heartbeat, __gb_inputBegan, __gb_inputEnded, __gb_isKeyDown, __gb_padState = nil, nil, nil, nil, nil
__gb_playerAdded, __gb_playerRemoving, __gb_tagAdded, __gb_tagRemoved = nil, nil, nil, nil
-- typeof(value): like type(), but names Roblox's types ("Vector3", "Color3", "Instance"...).
if typeof == nil then
    local instanceNames = { Instance = true, Humanoid = true, Animator = true, AnimationTrack = true }
    function typeof(v)
        local t = type(v)
        if t ~= "userdata" and t ~= "table" then return t end
        local mt = getmetatable(v)
        if mt == "Secret" then return "Secret" end   -- (HttpService:GetSecret's, whose metatable is hidden)
        if type(mt) == "table" then
            local n = rawget(mt, "__type") or rawget(mt, "__name")
            if type(n) == "string" then return instanceNames[n] and "Instance" or n end
        end
        return t
    end
end
playerMeta.__type = "Instance"

-- BrickColor: Roblox's named colours ("Bright blue", "Really red"...). Works wherever a
-- Color3 does (team.TeamColor, part.BrickColor, SpawnLocation.TeamColor...).
do
    local palette = {
        {1, "White", 242, 243, 243}, {2, "Grey", 161, 165, 162}, {3, "Light yellow", 249, 233, 153},
        {5, "Brick yellow", 215, 197, 154}, {6, "Light green (Mint)", 194, 218, 184}, {9, "Light reddish violet", 232, 186, 200},
        {11, "Pastel Blue", 128, 187, 219}, {12, "Light orange brown", 203, 132, 66}, {18, "Nougat", 204, 142, 105},
        {21, "Bright red", 196, 40, 28}, {22, "Med. reddish violet", 196, 112, 160}, {23, "Bright blue", 13, 105, 172},
        {24, "Bright yellow", 245, 205, 48}, {25, "Earth orange", 98, 71, 50}, {26, "Black", 27, 42, 53},
        {27, "Dark grey", 109, 110, 108}, {28, "Dark green", 40, 127, 71}, {29, "Medium green", 161, 196, 140},
        {37, "Bright green", 75, 151, 75}, {38, "Dark orange", 160, 95, 53}, {104, "Bright violet", 107, 50, 124},
        {106, "Bright orange", 218, 133, 65}, {107, "Bright bluish green", 0, 143, 156}, {119, "Br. yellowish green", 164, 189, 71},
        {135, "Sand blue", 116, 134, 157}, {141, "Earth green", 39, 70, 45}, {151, "Sand green", 120, 144, 130},
        {192, "Reddish brown", 105, 64, 40}, {194, "Medium stone grey", 163, 162, 165}, {199, "Dark stone grey", 99, 95, 98},
        {208, "Light stone grey", 229, 228, 223}, {1001, "Institutional white", 248, 248, 248}, {1003, "Really black", 17, 17, 17},
        {1004, "Really red", 255, 0, 0}, {1005, "Deep orange", 255, 176, 0}, {1006, "Alder", 180, 128, 255},
        {1009, "New Yeller", 255, 255, 0}, {1010, "Really blue", 0, 0, 255}, {1011, "Navy blue", 0, 32, 96},
        {1012, "Deep blue", 33, 84, 185}, {1013, "Cyan", 4, 175, 236}, {1015, "Magenta", 170, 0, 170},
        {1016, "Pink", 255, 102, 204}, {1019, "Toothpaste", 0, 255, 255}, {1020, "Lime green", 0, 255, 0},
        {1032, "Hot pink", 255, 0, 191},
    }
    local meta = { __type = "BrickColor" }
    meta.__index = meta
    meta.__tostring = function(b) return b.Name end
    meta.__eq = function(a, b) return a.Number == b.Number end
    local byName, byNumber, list = {}, {}, {}
    for _, e in ipairs(palette) do
        local c = Color3.fromRGB(e[3], e[4], e[5])
        local b = setmetatable({ Number = e[1], Name = e[2], Color = c, __brickColor = c,
                                 r = c.R, g = c.G, b = c.B, R = c.R, G = c.G, B = c.B }, meta)
        byName[e[2]:lower()] = b
        byNumber[e[1]] = b
        list[#list + 1] = b
    end
    local function nearest(r, g, b)
        local best, bestD = nil, math.huge
        for _, bc in ipairs(list) do
            local d = (bc.r - r) ^ 2 + (bc.g - g) ^ 2 + (bc.b - b) ^ 2
            if d < bestD then best, bestD = bc, d end
        end
        return best
    end
    local default = byNumber[194]
    BrickColor = {
        new = function(a, g, b)
            if type(a) == "string" then return byName[a:lower()] or default end
            if type(a) == "number" and g == nil then return byNumber[math.floor(a)] or default end
            if type(a) == "number" then return nearest(a, tonumber(g) or 0, tonumber(b) or 0) end
            if typeof(a) == "Color3" then return nearest(a.R, a.G, a.B) end
            if type(a) == "table" and getmetatable(a) == meta then return a end
            return default
        end,
        random = function() return list[math.random(1, #list)] end,
        palette = function(i) return list[(math.floor(tonumber(i) or 0) % #list) + 1] end,
        White = function() return byNumber[1] end, Gray = function() return byNumber[194] end,
        DarkGray = function() return byNumber[199] end, Black = function() return byNumber[26] end,
        Red = function() return byNumber[21] end, Yellow = function() return byNumber[24] end,
        Green = function() return byNumber[28] end, Blue = function() return byNumber[23] end,
    }
    __gb_brickColor = function(c) return nearest(c.R, c.G, c.B) end
end

-- ---------------------------------------------------------------------------
-- Cops and robbers basics (the "Lights, Sirens, Labels" update): team:GetPlayers(),
-- player:LoadCharacter() / :Kick(), Players.RespawnTime / CharacterAutoLoads /
-- GetPlayerByUserId, game:BindToClose, DateTime, UserInputService.TouchEnabled.
-- ---------------------------------------------------------------------------
do
    -- team:GetPlayers(): everyone on that Team object.
    addMethod("GetPlayers", function(self)
        if self:GetAttribute("RobloxClass") ~= "Team" then
            error("GetPlayers is a method of Team objects (for everyone in the game: Players:GetPlayers())", 2)
        end
        return Teams:GetPlayersOnTeam(self)
    end)

    -- obj:WaitForChild(name [, timeout]): waits until it's there, like Roblox (it used to
    -- give up at once). After 5 seconds it warns once; with a timeout it gives nil back.
    addMethod("WaitForChild", function(self, name, timeout)
        local c = self:FindFirstChild(name)
        if c ~= nil then return c end
        timeout = tonumber(timeout)
        local waited, warned = 0, false
        while true do
            waited = waited + task.wait()
            c = self:FindFirstChild(name)
            if c ~= nil then return c end
            if timeout and waited >= timeout then return nil end
            if not timeout and not warned and waited >= 5 then
                warned = true
                warn("Infinite yield possible on '" .. tostring(self) .. ":WaitForChild(\"" .. tostring(name) .. "\")'")
            end
        end
    end)

    -- guiObject:TweenPosition / TweenSize / TweenSizeAndPosition(goal(s), direction, style,
    -- time, override, callback), Roblox's older shortcut for TweenService on UI.
    local guiTweens = setmetatable({}, { __mode = "k" })
    local function guiTween(self, goals, direction, style, time, override, callback)
        local running = guiTweens[self]
        if running and running.PlaybackState == "Playing" then
            if not override then return false end
            running:Cancel()
        end
        local info = TweenInfo.new(tonumber(time) or 1, style or "Quad", direction or "Out")
        local tw = TweenService:Create(self, info, goals)
        guiTweens[self] = tw
        if type(callback) == "function" then
            tw.Completed:Connect(function(status) callback(status) end)
        end
        tw:Play()
        return true
    end
    addMethod("TweenPosition", function(self, pos, direction, style, time, override, callback)
        return guiTween(self, { Position = pos }, direction, style, time, override, callback)
    end)
    addMethod("TweenSize", function(self, size, direction, style, time, override, callback)
        return guiTween(self, { Size = size }, direction, style, time, override, callback)
    end)
    addMethod("TweenSizeAndPosition", function(self, size, pos, direction, style, time, override, callback)
        return guiTween(self, { Size = size, Position = pos }, direction, style, time, override, callback)
    end)

    -- player:LoadCharacter() (a fresh body at a spawn) and player:Kick(reason).
    local playerCmd = __gb_playerCmd
    local baseIndex = playerMeta.__index
    local function loadCharacter(self) playerCmd(rawget(self, "Name"), "respawn") end
    local function kick(self, reason)
        playerCmd(rawget(self, "Name"), "kick", reason ~= nil and tostring(reason) or nil)
    end
    __gb_playerMeta = playerMeta   -- (AvatarScript.cpp adds LoadCharacterWithHumanoidDescription)
    playerMeta.__index = function(t, k)
        if k == "LoadCharacter" then return loadCharacter end
        if k == "Kick" then return kick end
        return baseIndex(t, k)
    end

    -- Players.RespawnTime (seconds, 4 to start with) and Players.CharacterAutoLoads (false:
    -- a dead player stays dead until a script calls player:LoadCharacter()).
    local respawnRules = __gb_respawnRules
    local rules = { RespawnTime = 4, CharacterAutoLoads = true }
    setmetatable(Players, {
        __index = function(_, k) return rules[k] end,
        __newindex = function(t, k, v)
            if k == "RespawnTime" then
                v = tonumber(v)
                if v == nil then error("Players.RespawnTime must be a number", 2) end
                rules.RespawnTime = math.max(0, v)
                respawnRules(rules.RespawnTime, rules.CharacterAutoLoads)
            elseif k == "CharacterAutoLoads" then
                rules.CharacterAutoLoads = v and true or false
                respawnRules(rules.RespawnTime, rules.CharacterAutoLoads)
            else
                rawset(t, k, v)
            end
        end,
    })
    function Players:GetPlayerByUserId(id)
        id = tonumber(id)
        for _, p in ipairs(playerList) do if p.UserId == id then return p end end
        return nil
    end

    -- game:BindToClose(fn): runs fn when the game server closes (Studio's Stop, the host
    -- leaving): the place to save everyone's stats. Saving with SetAsync works; anything
    -- that waits (task.wait, GetAsync) stops there.
    local closeFns, server = {}, not __gb_clientMode
    rawset(game, "BindToClose", function(_, fn)
        if type(fn) ~= "function" then error("BindToClose needs a function", 2) end
        if server then closeFns[#closeFns + 1] = fn end
    end)
    __gb_runClose = function()
        for _, fn in ipairs(closeFns) do
            local ok, err = coroutine.resume(coroutine.create(fn))
            if not ok then warn("BindToClose: " .. tostring(err)) end
        end
        closeFns = {}
    end

    -- DateTime: the current time in Unix seconds / milliseconds, and as text.
    local dtMeta = {}
    dtMeta.__index = dtMeta
    dtMeta.__type = "DateTime"
    local function make(ms) return setmetatable({ UnixTimestampMillis = math.floor(ms), UnixTimestamp = math.floor(ms / 1000) }, dtMeta) end
    local function parts(self, utc)
        local d = os.date(utc and "!*t" or "*t", self.UnixTimestamp)
        return { Year = d.year, Month = d.month, Day = d.day, Hour = d.hour, Minute = d.min, Second = d.sec,
                 Millisecond = self.UnixTimestampMillis % 1000 }
    end
    function dtMeta:ToUniversalTime() return parts(self, true) end
    function dtMeta:ToLocalTime() return parts(self, false) end
    function dtMeta:ToIsoDate() return os.date("!%Y-%m-%dT%H:%M:%SZ", self.UnixTimestamp) end
    dtMeta.__tostring = function(self) return self:ToIsoDate() end
    dtMeta.__eq = function(a, b) return a.UnixTimestampMillis == b.UnixTimestampMillis end
    dtMeta.__lt = function(a, b) return a.UnixTimestampMillis < b.UnixTimestampMillis end
    dtMeta.__le = function(a, b) return a.UnixTimestampMillis <= b.UnixTimestampMillis end
    DateTime = {
        now = function() return make(tick() * 1000) end,
        fromUnixTimestamp = function(s) return make((tonumber(s) or 0) * 1000) end,
        fromUnixTimestampMillis = function(ms) return make(tonumber(ms) or 0) end,
    }

    -- Phones and tablets: TouchEnabled (and no keyboard or mouse to speak of).
    local touch = __gb_touchScreen and __gb_touchScreen() or false
    UserInputService.TouchEnabled = touch
    UserInputService.KeyboardEnabled = not touch
    UserInputService.MouseEnabled = not touch
end
__gb_playerCmd, __gb_respawnRules, __gb_touchScreen, __gb_playerGui = nil, nil, nil, nil
__gb_charSignals, __gb_setTeam, __gb_clientMode = nil, nil, nil
__gb_playerNode, __gb_setRespawn, __gb_dsStart, __gb_dsDone, __gb_dsSet, __gb_navPath, __gb_navQuery = nil, nil, nil, nil, nil, nil, nil
__gb_dsSorted = nil
__gb_camOpt, __gb_setCamOpt, __gb_emotesMenu = nil, nil, nil
__gb_awardBadge, __gb_hasBadge, __gb_teleport, __gb_joinData = nil, nil, nil, nil
__gb_raycast, __gb_storage, __gb_addMethod, __gb_cgroups = nil, nil, nil, nil
__gb_passLookup, __gb_passReady, __gb_passOwns, __gb_passPrompt, __gb_passResults = nil, nil, nil, nil, nil
__gb_receiptCheck, __gb_receipts, __gb_receiptDone = nil, nil, nil
__gb_msgPublish, __gb_msgDone, __gb_msgSubscribe, __gb_msgTake = nil, nil, nil, nil
__gb_memStart, __gb_memDone = nil, nil
__gb_httpStart, __gb_httpDone, __gb_systemChat, __gb_gameId = nil, nil, nil, nil
__gb_casBind, __gb_casUnbind, __gb_casUnbindAll, __gb_casInfo, __gb_casAll, __gb_casButton, __gb_casButtonGet = nil, nil, nil, nil, nil, nil, nil
)LUA";

constexpr double kTimeoutSeconds = 5.0;

double nowSeconds() {
    using namespace std::chrono;
    return duration<double>(steady_clock::now().time_since_epoch()).count();
}

struct KeyName { const char* name; ImGuiKey key; const char* type = "Keyboard"; };

const std::vector<KeyName>& keyTable() {
    static std::vector<KeyName> keys = [] {
        std::vector<KeyName> k;
        static const char* letters[] = {"A","B","C","D","E","F","G","H","I","J","K","L","M",
                                        "N","O","P","Q","R","S","T","U","V","W","X","Y","Z"};
        for (int i = 0; i < 26; ++i) k.push_back({letters[i], (ImGuiKey)(ImGuiKey_A + i)});
        static const char* digits[] = {"Zero","One","Two","Three","Four","Five","Six","Seven",
                                       "Eight","Nine"};
        for (int i = 0; i < 10; ++i) k.push_back({digits[i], (ImGuiKey)(ImGuiKey_0 + i)});
        k.push_back({"Space",        ImGuiKey_Space});
        k.push_back({"Return",       ImGuiKey_Enter});
        k.push_back({"Tab",          ImGuiKey_Tab});
        k.push_back({"Backspace",    ImGuiKey_Backspace});
        k.push_back({"LeftShift",    ImGuiKey_LeftShift});
        k.push_back({"RightShift",   ImGuiKey_RightShift});
        k.push_back({"LeftControl",  ImGuiKey_LeftCtrl});
        k.push_back({"RightControl", ImGuiKey_RightCtrl});
        k.push_back({"LeftAlt",      ImGuiKey_LeftAlt});
        k.push_back({"Up",           ImGuiKey_UpArrow});
        k.push_back({"Down",         ImGuiKey_DownArrow});
        k.push_back({"Left",         ImGuiKey_LeftArrow});
        k.push_back({"Right",        ImGuiKey_RightArrow});
        // A controller (Enum.KeyCode.ButtonA...; Xbox names, like Roblox).
        static const KeyName pad[] = {
            {"ButtonA", ImGuiKey_GamepadFaceDown}, {"ButtonB", ImGuiKey_GamepadFaceRight},
            {"ButtonX", ImGuiKey_GamepadFaceLeft}, {"ButtonY", ImGuiKey_GamepadFaceUp},
            {"ButtonL1", ImGuiKey_GamepadL1}, {"ButtonR1", ImGuiKey_GamepadR1},
            {"ButtonL2", ImGuiKey_GamepadL2}, {"ButtonR2", ImGuiKey_GamepadR2},
            {"ButtonL3", ImGuiKey_GamepadL3}, {"ButtonR3", ImGuiKey_GamepadR3},
            {"ButtonStart", ImGuiKey_GamepadStart}, {"ButtonSelect", ImGuiKey_GamepadBack},
            {"DPadUp", ImGuiKey_GamepadDpadUp}, {"DPadDown", ImGuiKey_GamepadDpadDown},
            {"DPadLeft", ImGuiKey_GamepadDpadLeft}, {"DPadRight", ImGuiKey_GamepadDpadRight},
        };
        for (const KeyName& p : pad) k.push_back({p.name, p.key, "Gamepad1"});
        return k;
    }();
    return keys;
}

} // namespace

// The keys scripts know (ContextActionService uses them too).
const char* LuaApi::keyCodeName(int imguiKey, const char** inputType) {
    for (const auto& k : keyTable())
        if ((int)k.key == imguiKey) { if (inputType) *inputType = k.type; return k.name; }
    return nullptr;
}

glm::vec2 LuaApi::mouseOnGame() {
    const ImVec2 raw = ImGui::GetMousePos();
    ImVec2 min, max;
    GameGui::lastScreen(min, max);
    return glm::vec2(raw.x - min.x, raw.y - min.y);
}

int LuaApi::keyFromName(const std::string& name, const char** inputType) {
    for (const auto& k : keyTable())
        if (name == k.name) { if (inputType) *inputType = k.type; return (int)k.key; }
    return 0;
}

int actionTestInput(lua_State* L);   // ScriptActions.cpp (tests only)

namespace {

// ---------------------------------------------------------------------------
// Global functions
// ---------------------------------------------------------------------------

std::string joinArgs(lua_State* L) {
    std::string out;
    int n = lua_gettop(L);
    for (int i = 1; i <= n; ++i) {
        size_t len;
        const char* s = luaL_tolstring(L, i, &len);
        if (i > 1) out += ' ';
        out.append(s, len);
        lua_pop(L, 1);
    }
    return out;
}

int l_print(lua_State* L) { Log::info(joinArgs(L)); return 0; }
int l_warn (lua_State* L) { Log::warn(joinArgs(L)); return 0; }

// wait(seconds) — pause this script; returns how long it actually waited.
int l_wait(lua_State* L) {
    double t = luaL_optnumber(L, 1, 0.0);
    lua_settop(L, 0);
    lua_pushnumber(L, t);
    return lua_yield(L, 1);
}

// spawn(fn, ...) — run fn right away in its own thread.
// Gives back the thread (task.cancel takes it). A coroutine can be passed instead of fn.
int l_spawn(lua_State* L) {
    int n = lua_gettop(L);
    if (lua_isthread(L, 1)) {   // task.spawn(thread, ...): carry on (or start) that coroutine
        lua_State* co = lua_tothread(L, 1);
        lua_pushvalue(L, 1);
        int ref = luaL_ref(L, LUA_REGISTRYINDEX);
        for (int i = 2; i <= n; ++i) lua_pushvalue(L, i);
        lua_xmove(L, co, n - 1);
        LuaApi::engine(L)->resume(co, ref, n - 1, L);
        lua_settop(L, 1);
        return 1;
    }
    luaL_checktype(L, 1, LUA_TFUNCTION);
    lua_State* co = lua_newthread(L);
    lua_pushvalue(L, -1);
    int ref = luaL_ref(L, LUA_REGISTRYINDEX);
    lua_insert(L, 1);   // (the thread, to give back)
    for (int i = 2; i <= n + 1; ++i) lua_pushvalue(L, i);
    lua_xmove(L, co, n);
    LuaApi::engine(L)->resume(co, ref, n - 1, L);
    lua_settop(L, 1);
    return 1;
}

// delay(seconds, fn, ...) — run fn later.
int l_delay(lua_State* L) {
    double t = luaL_checknumber(L, 1);
    luaL_checktype(L, 2, LUA_TFUNCTION);
    int n = lua_gettop(L);
    lua_State* co = lua_newthread(L);
    lua_pushvalue(L, -1);
    int ref = luaL_ref(L, LUA_REGISTRYINDEX);
    lua_insert(L, 1);   // (the thread, to give back)
    for (int i = 3; i <= n + 1; ++i) lua_pushvalue(L, i);
    lua_xmove(L, co, n - 1);
    LuaApi::engine(L)->schedule(co, ref, t, n - 2);
    lua_settop(L, 1);
    return 1;
}

// require() is written in Lua (see the prelude) so a module may wait() while it starts.
// __gb_moduleLoad(module) -> true, value (already ran) | false, fn (run it, then save) |
//                            nil (another script is running it right now: try again)
int l_moduleLoad(lua_State* L) {
    SceneNode* m = LuaApi::checkNode(L, 1);
    if (!m->isScript()) return luaL_error(L, "require() needs a ModuleScript, got %s", m->name.c_str());
    auto table = [L](const char* key) {
        lua_getfield(L, LUA_REGISTRYINDEX, key);
        if (lua_isnil(L, -1)) {
            lua_pop(L, 1);
            lua_newtable(L);
            lua_pushvalue(L, -1);
            lua_setfield(L, LUA_REGISTRYINDEX, key);
        }
    };
    table("__gb_modules");
    lua_rawgeti(L, -1, (lua_Integer)m->id);
    if (!lua_isnil(L, -1)) { lua_pushboolean(L, 1); lua_insert(L, -2); return 2; }   // already loaded
    lua_pop(L, 2);
    table("__gb_modulesLoading");
    lua_rawgeti(L, -1, (lua_Integer)m->id);
    if (lua_toboolean(L, -1)) return 0;                                          // someone's running it
    lua_pop(L, 1);
    lua_pushboolean(L, 1);
    lua_rawseti(L, -2, (lua_Integer)m->id);
    lua_pop(L, 1);
    std::string chunk = "=" + m->fullName();
    lua_pushboolean(L, 0);
    if (Luau::load(L, m->source, chunk.c_str()) != LUA_OK) {
        table("__gb_modulesLoading");
        lua_pushnil(L);
        lua_rawseti(L, -2, (lua_Integer)m->id);
        lua_pop(L, 1);
        return lua_error(L);
    }
    // Its own globals (falling back to the shared ones), with `script` = the module.
    lua_newtable(L);
    lua_newtable(L);
    lua_pushglobaltable(L);
    lua_setfield(L, -2, "__index");
    lua_setmetatable(L, -2);
    LuaApi::pushInstance(L, m->id);
    lua_setfield(L, -2, "script");
    lua_setupvalue(L, -2, 1);
    return 2;
}

// __gb_moduleSave(module, ok, result): remember what it returned (or pass its error on).
int l_moduleSave(lua_State* L) {
    SceneNode* m = LuaApi::checkNode(L, 1);
    const bool ok = lua_toboolean(L, 2);
    lua_settop(L, 3);
    lua_getfield(L, LUA_REGISTRYINDEX, "__gb_modulesLoading");
    if (lua_istable(L, -1)) { lua_pushnil(L); lua_rawseti(L, -2, (lua_Integer)m->id); }
    lua_pop(L, 1);
    if (!ok) return lua_error(L);                       // the module's own error, as it was
    if (lua_isnil(L, 3)) { lua_pop(L, 1); lua_pushboolean(L, 1); }
    lua_getfield(L, LUA_REGISTRYINDEX, "__gb_modules");
    lua_pushvalue(L, 3);
    lua_rawseti(L, -2, (lua_Integer)m->id);              // cache it
    lua_pop(L, 1);
    return 1;
}

// __gb_libraryModel(id) -> "wait" | "ok", MainModule | "fail", why   (require(ID), in the prelude)
int l_libraryModel(lua_State* L) {
    ScriptEngine* e = LuaApi::engine(L);
    if (e->runMode() == ScriptEngine::RunMode::Client)
        return luaL_error(L, "require(ID) only works on the server (in a Script or the server's dev console)");
    std::string id = luaL_checkstring(L, 1);
    for (const char* prefix : {"gb:", "rbxassetid://"})
        if (id.rfind(prefix, 0) == 0) id = id.substr(std::strlen(prefix));
    const bool digits = !id.empty() && id.size() <= 20 &&
                        std::all_of(id.begin(), id.end(), [](char c) { return std::isdigit((unsigned char)c); });
    if (!digits) { lua_pushstring(L, "fail"); lua_pushfstring(L, "require: \"%s\" isn't a Library ID (it's a number, like 1234)", id.c_str()); return 2; }
    uint64_t module = 0;
    std::string err;
    switch (e->libraryModule(id, module, err)) {
        case 0: lua_pushstring(L, "wait"); return 1;
        case 1: lua_pushstring(L, "ok"); LuaApi::pushInstance(L, module); return 2;
        default: lua_pushstring(L, "fail"); lua_pushstring(L, err.c_str()); return 2;
    }
}

int l_time(lua_State* L) { lua_pushnumber(L, LuaApi::engine(L)->time()); return 1; }
int l_tick(lua_State* L) {
    using namespace std::chrono;
    lua_pushnumber(L, duration<double>(system_clock::now().time_since_epoch()).count());
    return 1;
}

int l_padState(lua_State* L) {   // the controller's sticks and triggers
    const bool on = Pad::connected() && !ImGui::GetIO().WantTextInput;
    const glm::vec2 ls = on ? Pad::leftStick() : glm::vec2(0.0f), rs = on ? Pad::rightStick() : glm::vec2(0.0f);
    lua_pushnumber(L, ls.x); lua_pushnumber(L, ls.y);
    lua_pushnumber(L, rs.x); lua_pushnumber(L, rs.y);
    lua_pushnumber(L, on ? Pad::leftTrigger() : 0.0f); lua_pushnumber(L, on ? Pad::rightTrigger() : 0.0f);
    return 6;
}

int l_vrCFrame(lua_State* L) {   // VRService:GetUserCFrame: the CFrame, and whether the headset sees it
    const ScriptEngine::VrPose& vr = LuaApi::engine(L)->vr();
    const std::string kind = luaL_checkstring(L, 1);
    const int hand = kind == "LeftHand" ? 0 : kind == "RightHand" ? 1 : -1;
    const bool ok = vr.on && (hand < 0 ? kind == "Head" : vr.handOk[hand]);
    LuaApi::pushCFrame(L, !ok ? glm::mat4(1.0f) : hand < 0 ? vr.head : vr.hand[hand]);
    lua_pushboolean(L, ok);
    return 2;
}

int l_isKeyDown(lua_State* L) {
    lua_pushboolean(L, LuaApi::engine(L)->isKeyDown(luaL_checkstring(L, 1)));
    return 1;
}

// --- DataStoreService: Lua values <-> JSON, kept in a file per game ----------

// `what`: the error for things that can't be turned into JSON (functions, objects...).
const char* const kDataStoreTypes = "DataStores can only save numbers, text, true/false and tables of those";
nlohmann::json toJson(lua_State* L, int idx, int depth = 0, const char* what = kDataStoreTypes) {
    idx = lua_absindex(L, idx);
    switch (lua_type(L, idx)) {
        case LUA_TBOOLEAN: return (bool)lua_toboolean(L, idx);
        case LUA_TNUMBER:
            if (lua_isinteger(L, idx)) return (long long)lua_tointeger(L, idx);
            return lua_tonumber(L, idx);
        case LUA_TSTRING: return std::string(lua_tostring(L, idx));
        case LUA_TTABLE: {
            if (depth > 20) luaL_error(L, "That table is nested too deep to save");
            // A list (1..n) saves as an array; anything else as an object with string keys.
            lua_Integer n = (lua_Integer)lua_rawlen(L, idx);
            nlohmann::json out = n > 0 ? nlohmann::json::array() : nlohmann::json::object();
            if (n > 0) {
                for (lua_Integer i = 1; i <= n; ++i) {
                    lua_rawgeti(L, idx, i);
                    out.push_back(toJson(L, -1, depth + 1, what));
                    lua_pop(L, 1);
                }
                return out;
            }
            lua_pushnil(L);
            while (lua_next(L, idx)) {
                lua_pushvalue(L, -2);
                std::string key = luaL_tolstring(L, -1, nullptr);
                lua_pop(L, 2);   // the tostring'd key and its copy
                out[key] = toJson(L, -1, depth + 1, what);
                lua_pop(L, 1);
            }
            return out;
        }
        case LUA_TNIL: return nullptr;
        default: luaL_error(L, "%s", what);
    }
    return nullptr;
}

void pushJson(lua_State* L, const nlohmann::json& j) {
    if (j.is_boolean()) lua_pushboolean(L, j.get<bool>());
    else if (j.is_number_integer()) lua_pushinteger(L, j.get<lua_Integer>());
    else if (j.is_number()) lua_pushnumber(L, j.get<double>());
    else if (j.is_string()) lua_pushstring(L, j.get<std::string>().c_str());
    else if (j.is_array()) {
        lua_createtable(L, (int)j.size(), 0);
        for (size_t i = 0; i < j.size(); ++i) { pushJson(L, j[i]); lua_rawseti(L, -2, (lua_Integer)i + 1); }
    } else if (j.is_object()) {
        lua_createtable(L, 0, (int)j.size());
        for (auto& [k, v] : j.items()) { pushJson(L, v); lua_setfield(L, -2, k.c_str()); }
    } else lua_pushnil(L);
}

// __gb_dsStart(kind, store, key, delta) -> ticket; __gb_dsDone(ticket) -> done, value
int l_dsStart(lua_State* L) {
    if (LuaApi::engine(L)->runMode() == ScriptEngine::RunMode::Client)
        return luaL_error(L, "DataStores only work in Scripts on the server (this is a LocalScript)");
    std::string kind = luaL_checkstring(L, 1), store = luaL_checkstring(L, 2), key = luaL_checkstring(L, 3);
    if (store.empty() || key.empty() || store.size() > 100 || key.size() > 100)
        return luaL_error(L, "DataStore names and keys are 1-100 letters");
    lua_pushinteger(L, LuaApi::engine(L)->dataStart(kind == "inc" ? "inc" : "get", store, key, luaL_optnumber(L, 4, 0), lua_toboolean(L, 5) != 0));
    return 1;
}

// __gb_dsSorted(store, ascending, limit, offset, min, max) -> ticket (OrderedDataStore:GetSortedAsync)
int l_dsSorted(lua_State* L) {
    if (LuaApi::engine(L)->runMode() == ScriptEngine::RunMode::Client)
        return luaL_error(L, "DataStores only work in Scripts on the server (this is a LocalScript)");
    std::string store = luaL_checkstring(L, 1);
    if (store.empty() || store.size() > 100) return luaL_error(L, "DataStore names are 1-100 letters");
    nlohmann::json q = {{"ascending", lua_toboolean(L, 2) != 0},
                        {"limit", std::clamp((int)luaL_optinteger(L, 3, 50), 1, 101)},
                        {"offset", std::max(0, (int)luaL_optinteger(L, 4, 0))}};
    if (lua_isnumber(L, 5)) q["min"] = lua_tonumber(L, 5);
    if (lua_isnumber(L, 6)) q["max"] = lua_tonumber(L, 6);
    lua_pushinteger(L, LuaApi::engine(L)->dataSorted(store, q));
    return 1;
}

int l_dsDone(lua_State* L) {
    nlohmann::json v;
    if (!LuaApi::engine(L)->dataDone((int)luaL_checkinteger(L, 1), v)) { lua_pushboolean(L, 0); return 1; }
    lua_pushboolean(L, 1);
    pushJson(L, v);
    return 2;
}

int l_dsSet(lua_State* L) {
    if (LuaApi::engine(L)->runMode() == ScriptEngine::RunMode::Client)
        return luaL_error(L, "DataStores only work in Scripts on the server (this is a LocalScript)");
    std::string store = luaL_checkstring(L, 1), key = luaL_checkstring(L, 2);
    if (store.empty() || key.empty() || store.size() > 100 || key.size() > 100)
        return luaL_error(L, "DataStore names and keys are 1-100 letters");
    nlohmann::json v = toJson(L, 3);
    if (v.dump().size() > 256 * 1024) return luaL_error(L, "That's too much to save in one key (256 KB at most)");
    LuaApi::engine(L)->dataSet(store, key, v, lua_toboolean(L, 4) != 0);
    return 0;
}

// --- MemoryStoreService (the Lua side is in the prelude) ---------------------

// __gb_memStart(op, args, players) -> ticket
int l_memStart(lua_State* L) {
    if (LuaApi::engine(L)->runMode() == ScriptEngine::RunMode::Client)
        return luaL_error(L, "MemoryStoreService only works in Scripts on the server (this is a LocalScript)");
    const std::string op = luaL_checkstring(L, 1);
    if (op.rfind("mem.", 0) != 0) return luaL_error(L, "MemoryStoreService: unknown request");
    luaL_checktype(L, 2, LUA_TTABLE);
    nlohmann::json args = toJson(L, 2, 0, "MemoryStores can only hold numbers, text, true/false and tables of those");
    lua_pushinteger(L, LuaApi::engine(L)->memStart(op, std::move(args), (int)luaL_optinteger(L, 3, 0)));
    return 1;
}

// __gb_memDone(ticket) -> done, reply ({ok, error, ...})
int l_memDone(lua_State* L) {
    nlohmann::json reply;
    if (!LuaApi::engine(L)->memDone((int)luaL_checkinteger(L, 1), reply)) { lua_pushboolean(L, 0); return 1; }
    lua_pushboolean(L, 1);
    pushJson(L, reply);
    return 2;
}

// --- HttpService web requests, chat lines and game.GameId (the Lua side is in the prelude) ---

// __gb_httpStart({url, method, headers, body}) -> ticket
int l_httpStart(lua_State* L) {
    if (LuaApi::engine(L)->runMode() == ScriptEngine::RunMode::Client)
        return luaL_error(L, "HttpService web requests only work in Scripts on the server (this is a LocalScript). "
                             "Ask the server with a RemoteFunction instead.");
    luaL_checktype(L, 1, LUA_TTABLE);
    nlohmann::json req = toJson(L, 1, 0, "HttpService: a request can only hold text and tables");
    lua_pushinteger(L, LuaApi::engine(L)->httpStart(std::move(req)));
    return 1;
}

// __gb_httpDone(ticket) -> done, reply ({ok, error, status, statusText, headers, body})
int l_httpDone(lua_State* L) {
    nlohmann::json reply;
    if (!LuaApi::engine(L)->httpDone((int)luaL_checkinteger(L, 1), reply)) { lua_pushboolean(L, 0); return 1; }
    lua_pushboolean(L, 1);
    pushJson(L, reply);
    return 2;
}

// __gb_systemChat(text): TextChatService:DisplaySystemMessage
// (from a LocalScript, or with `true` second: only on this computer)
int l_systemChat(lua_State* L) {
    std::string err;
    ScriptEngine* e = LuaApi::engine(L);
    const bool localOnly = lua_toboolean(L, 2) || e->currentScriptIsLocal();
    if (!e->queueSystemChat(luaL_checkstring(L, 1), err, localOnly))
        return luaL_error(L, "%s: %s", localOnly && lua_toboolean(L, 2) ? "ChatMakeSystemMessage" : "DisplaySystemMessage", err.c_str());
    return 0;
}

// __gb_runInfo() -> isServer, isClient, isStudio (RunService)
int l_runInfo(lua_State* L) {
    ScriptEngine* e = LuaApi::engine(L);
    lua_pushboolean(L, e->runMode() != ScriptEngine::RunMode::Client);
    lua_pushboolean(L, e->runMode() != ScriptEngine::RunMode::Server && !e->noLocalPlayer());
    lua_pushboolean(L, e->inStudio());
    return 3;
}
// __gb_jobId() -> game.JobId
int l_jobId(lua_State* L) { lua_pushstring(L, LuaApi::engine(L)->jobId().c_str()); return 1; }
// __gb_filterText(text) -> the text through Guts&Bolts' chat filter (TextService:FilterStringAsync)
int l_filterText(lua_State* L) {
    lua_pushstring(L, TextFilter::filter(luaL_checkstring(L, 1)).c_str());
    return 1;
}

// __gb_gameId() -> the published game's number (0 = not published)
int l_gameId(lua_State* L) {
    const std::string id = LuaApi::engine(L)->onlineGameId();
    const bool number = !id.empty() && id.size() < 16 && std::all_of(id.begin(), id.end(), [](char c) { return c >= '0' && c <= '9'; });
    if (number) lua_pushinteger(L, (lua_Integer)std::stoll(id));
    else if (id.empty() || id.rfind("local:", 0) == 0) lua_pushinteger(L, 0);
    else lua_pushstring(L, id.c_str());   // (an older game's text ID)
    return 1;
}

// --- MessagingService (the Lua side is in the prelude) -----------------------

void msgNeedServer(lua_State* L, const char* call) {
    if (LuaApi::engine(L)->runMode() == ScriptEngine::RunMode::Client)
        luaL_error(L, "MessagingService:%s only works in Scripts on the server (this is a LocalScript)", call);
}
std::string msgTopic(lua_State* L, int idx, const char* call) {
    if (lua_type(L, idx) != LUA_TSTRING && lua_type(L, idx) != LUA_TNUMBER)
        luaL_error(L, "MessagingService:%s: the topic must be a string", call);
    std::string topic = lua_tostring(L, idx);
    if (topic.empty() || topic.size() > ScriptEngine::kMsgTopic)
        luaL_error(L, "MessagingService:%s: topic names are 1-%d letters (that one is %d)", call, (int)ScriptEngine::kMsgTopic, (int)topic.size());
    return topic;
}

// __gb_msgPublish(topic, message, players) -> ticket
int l_msgPublish(lua_State* L) {
    msgNeedServer(L, "PublishAsync");
    const std::string topic = msgTopic(L, 1, "PublishAsync");
    nlohmann::json data = toJson(L, 2, 0, "MessagingService:PublishAsync: messages can only hold numbers, text, true/false and tables of those");
    const size_t size = data.dump().size();
    if (size > ScriptEngine::kMsgSize)
        return luaL_error(L, "MessagingService:PublishAsync: that message is %d bytes once encoded; 1 KB (%d bytes) is the most",
                          (int)size, (int)ScriptEngine::kMsgSize);
    std::string err;
    const int ticket = LuaApi::engine(L)->msgPublish(topic, data, (int)luaL_optinteger(L, 3, 0), err);
    if (!ticket) return luaL_error(L, "MessagingService:PublishAsync: %s", err.c_str());
    lua_pushinteger(L, ticket);
    return 1;
}

// __gb_msgDone(ticket) -> done, error (nil = sent)
int l_msgDone(lua_State* L) {
    std::string err;
    if (!LuaApi::engine(L)->msgDone((int)luaL_checkinteger(L, 1), err)) { lua_pushboolean(L, 0); return 1; }
    lua_pushboolean(L, 1);
    if (err.empty()) lua_pushnil(L); else lua_pushstring(L, err.c_str());
    return 2;
}

// __gb_msgSubscribe(topic, on, subscriptions, players) -> topic. Subscribing checks the
// topic and the limit (20 + 8 per player subscriptions per server).
int l_msgSubscribe(lua_State* L) {
    msgNeedServer(L, "SubscribeAsync");
    const std::string topic = msgTopic(L, 1, "SubscribeAsync");
    const bool on = lua_toboolean(L, 2);
    if (on) {
        const long long have = luaL_optinteger(L, 3, 0), players = luaL_optinteger(L, 4, 0);
        const long long most = 20 + 8 * std::max(0LL, players);
        if (have >= most)
            return luaL_error(L, "MessagingService:SubscribeAsync: this server already has %d subscriptions (20 + 8 per player is the most). "
                                 "Disconnect some first.", (int)have);
    }
    LuaApi::engine(L)->msgSubscribe(topic, on);
    lua_pushstring(L, topic.c_str());
    return 1;
}

// __gb_msgTake() -> { {topic, data, sent}, ... } (what arrived since last time)
int l_msgTake(lua_State* L) {
    auto list = LuaApi::engine(L)->takeMessages();
    lua_createtable(L, (int)list.size(), 0);
    for (size_t i = 0; i < list.size(); ++i) {
        lua_createtable(L, 3, 0);
        lua_pushstring(L, list[i].topic.c_str()); lua_rawseti(L, -2, 1);
        pushJson(L, list[i].data);                lua_rawseti(L, -2, 2);
        lua_pushinteger(L, (lua_Integer)list[i].sent); lua_rawseti(L, -2, 3);
        lua_rawseti(L, -2, (lua_Integer)i + 1);
    }
    return 1;
}

// __gb_soundMix(sound [, frequency]) -> volume, { effect class names in order }, loudness, pitch
// For checks (tools/test_sound_groups.lua): how loud a Sound really plays (its Volume times its
// groups'), which effects it goes through, and - with a frequency - how loud a test tone
// comes out of those effects compared to going in (1 = the same; the last half second) and
// at what pitch (Hz).
int l_soundMix(lua_State* L) {
    SceneNode* n = LuaApi::checkNode(L, 1);
    if (!n->isSound()) return luaL_error(L, "__gb_soundMix needs a Sound");
    Scene& scene = *LuaApi::engine(L)->scene();
    lua_pushnumber(L, SoundMix::volume(scene, n));
    const auto chain = SoundMix::chainOf(scene, n);
    lua_createtable(L, (int)chain.size(), 0);
    for (size_t i = 0; i < chain.size(); ++i) { lua_pushstring(L, SoundFx::kClassNames[(int)chain[i].type]); lua_rawseti(L, -2, (lua_Integer)i + 1); }
    if (lua_isnoneornil(L, 2)) return 2;
    const float freq = (float)luaL_checknumber(L, 2), seconds = 2.0f;
    const std::vector<float> out = SoundFx::render(chain, freq, seconds), in = SoundFx::render({}, freq, seconds);
    auto rms = [](const std::vector<float>& v) {
        double sum = 0.0;
        const size_t from = v.size() * 3 / 4;
        for (size_t i = from; i < v.size(); ++i) sum += (double)v[i] * v[i];
        return std::sqrt(sum / std::max<size_t>(1, v.size() - from));
    };
    lua_pushnumber(L, rms(out) / std::max(1e-9, rms(in)));
    // Its pitch, from how often it crosses zero (the last half second).
    int crossings = 0;
    for (size_t i = out.size() * 3 / 4 + 1; i < out.size(); ++i) crossings += (out[i - 1] < 0.0f) != (out[i] < 0.0f);
    lua_pushnumber(L, crossings / (2.0 * seconds / 4.0));
    return 4;
}

// __gb_awardBadge(playerName, badgeId): the app sends it to the server.
int l_awardBadge(lua_State* L) {
    std::string name = luaL_checkstring(L, 1), badge = luaL_checkstring(L, 2);
    ScriptEngine* e = LuaApi::engine(L);
    if (!e->knowsBadge(name, badge)) { e->queueBadge(name, badge); e->markBadge(name, badge); }
    return 0;
}

int l_hasBadge(lua_State* L) {
    lua_pushboolean(L, LuaApi::engine(L)->knowsBadge(luaL_checkstring(L, 1), luaL_checkstring(L, 2)));
    return 1;
}

// __gb_teleport(placeId, playerName, data): TeleportService (see the prelude).
int l_teleport(lua_State* L) {
    ScriptEngine* e = LuaApi::engine(L);
    std::string place = luaL_checkstring(L, 1);
    const std::string who = luaL_checkstring(L, 2);
    if (place.rfind("gb:", 0) == 0) place = place.substr(3);
    const bool digits = !place.empty() && place.size() <= 20 &&
                        std::all_of(place.begin(), place.end(), [](char c) { return std::isdigit((unsigned char)c); });
    if (!digits) return luaL_error(L, "Teleport: \"%s\" isn't a game ID (it's the number in the game's link, like 1234)", place.c_str());
    nlohmann::json data = lua_isnoneornil(L, 3) ? nlohmann::json() : toJson(L, 3);
    if (data.dump().size() > 64 * 1024) return luaL_error(L, "Teleport data is too big (64 KB at most)");
    if (!e->teleportsWork()) {
        Log::warn("TeleportService: " + who + " would go to game " + place + " now (teleports work in the Guts&Bolts Player, not here)");
        return 0;
    }
    e->queueTeleport({who, place, std::move(data)});
    return 0;
}

// __gb_joinData(playerName) -> { TeleportData = ..., SourcePlaceId = 123 } (or an empty table)
int l_joinData(lua_State* L) {
    const nlohmann::json* j = LuaApi::engine(L)->joinData(luaL_checkstring(L, 1));
    lua_newtable(L);
    if (!j) return 1;
    if (j->contains("data") && !(*j)["data"].is_null()) { pushJson(L, (*j)["data"]); lua_setfield(L, -2, "TeleportData"); }
    const std::string from = j->value("from", std::string());
    if (!from.empty()) {
        char* end = nullptr;
        const double n = std::strtod(from.c_str(), &end);
        if (end && *end == 0 && n == std::floor(n) && n < 9e15) lua_pushinteger(L, (lua_Integer)n);
        else lua_pushstring(L, from.c_str());
        lua_setfield(L, -2, "SourcePlaceId");
    }
    return 1;
}

// Game passes (MarketplaceService in the Lua prelude).
int l_passLookup(lua_State* L) { LuaApi::engine(L)->lookUpPasses((int)luaL_checkinteger(L, 1)); return 0; }
int l_passReady(lua_State* L) { lua_pushboolean(L, LuaApi::engine(L)->passesReady((int)luaL_checkinteger(L, 1))); return 1; }
int l_passOwns(lua_State* L) {
    lua_pushboolean(L, LuaApi::engine(L)->ownsPass((int)luaL_checkinteger(L, 1), luaL_checkstring(L, 2)));
    return 1;
}
int l_passPrompt(lua_State* L) { LuaApi::engine(L)->queuePassPrompt((int)luaL_checkinteger(L, 1), luaL_checkstring(L, 2)); return 0; }
// Developer products: receiptCheck(userId), receipts() -> { {userId, receiptId, productId, price}, ... },
// receiptDone(userId, receiptId, granted).
int l_receiptCheck(lua_State* L) { LuaApi::engine(L)->checkReceipts((int)luaL_checkinteger(L, 1)); return 0; }
int l_receipts(lua_State* L) {
    auto list = LuaApi::engine(L)->takeReceipts();
    lua_createtable(L, (int)list.size(), 0);
    for (size_t i = 0; i < list.size(); ++i) {
        lua_createtable(L, 4, 0);
        lua_pushinteger(L, list[i].userId); lua_rawseti(L, -2, 1);
        lua_pushstring(L, list[i].id.c_str()); lua_rawseti(L, -2, 2);
        lua_pushstring(L, list[i].product.c_str()); lua_rawseti(L, -2, 3);
        lua_pushinteger(L, (lua_Integer)list[i].price); lua_rawseti(L, -2, 4);
        lua_rawseti(L, -2, (int)i + 1);
    }
    return 1;
}
// Tests only: __gb_testInput("mouse", x, y) puts the mouse there (camera pixels), nil lets go.
bool s_testMouseOn = false;
glm::vec2 s_testMouse(0.0f);
int l_testInput(lua_State* L) {
    ScriptEngine* e = LuaApi::engine(L);
    const std::string what = luaL_checkstring(L, 1);
    if (what == "mouse") {   // ("mouse", x, y): where scripts think the mouse is; ("mouse") lets go
        s_testMouseOn = !lua_isnoneornil(L, 2);
        if (s_testMouseOn) s_testMouse = glm::vec2((float)luaL_checknumber(L, 2), (float)luaL_checknumber(L, 3));
        return 0;
    }
    // Pretend keys, touch buttons, fingers and clicks on the game view (ContextActionService, ScriptActions.cpp).
    if (what == "key" || what == "button" || what == "touch" || (what == "click" && lua_gettop(L) < 2))
        return actionTestInput(L);
    const uint64_t part = lua_isnoneornil(L, 2) ? 0 : LuaApi::toInstanceId(L, 2);
    lua_pushboolean(L, e->testInput && e->testInput(what, part));
    return 1;
}
int l_receiptDone(lua_State* L) {
    LuaApi::engine(L)->receiptDone((int)luaL_checkinteger(L, 1), luaL_checkstring(L, 2), lua_toboolean(L, 3));
    return 0;
}
// Purchase prompts that have finished: { {userId, passId, bought}, ... }
int l_passResults(lua_State* L) {
    auto results = LuaApi::engine(L)->takePassResults();
    lua_createtable(L, (int)results.size(), 0);
    for (size_t i = 0; i < results.size(); ++i) {
        lua_createtable(L, 3, 0);
        lua_pushinteger(L, results[i].userId); lua_rawseti(L, -2, 1);
        lua_pushstring(L, results[i].pass.c_str()); lua_rawseti(L, -2, 2);
        lua_pushboolean(L, results[i].bought); lua_rawseti(L, -2, 3);
        lua_rawseti(L, -2, (int)i + 1);
    }
    return 1;
}

int l_playerNode(lua_State* L) {
    LuaApi::pushInstance(L, LuaApi::engine(L)->playerNode(luaL_checkstring(L, 1)));
    return 1;
}

// A player's CharacterAdded and CharacterRemoving (the character model stays the same).
int l_charSignals(lua_State* L) {
    const uint64_t id = LuaApi::toInstanceId(L, 1);
    LuaApi::pushSignal(L, SignalKind::CharacterAdded, id);
    LuaApi::pushSignal(L, SignalKind::CharacterRemoving, id);
    return 2;
}

// Put on the team just as the game started (or you joined): start on its spawn.
constexpr float kTeamSpawnGrace = 2.0f;

// __gb_setTeam(character, neutral, team, teamColor): which SpawnLocations they may use.
// Our own character: here; someone who joined: sent to them (they spawn themselves).
int l_setTeam(lua_State* L) {
    ScriptEngine* e = LuaApi::engine(L);
    const uint64_t root = LuaApi::toInstanceId(L, 1);
    const bool neutral = lua_toboolean(L, 2);
    const uint64_t team = LuaApi::toInstanceId(L, 3);
    const glm::vec3* c = LuaApi::toColor3(L, 4);
    const glm::vec3 color = c ? *c : glm::vec3(1.0f);
    if (!root) return 0;
    Player* p = e->scene()->player();
    if (p && p->rootId() == root) {
        const bool changed = p->neutral() != neutral || p->teamColor() != color;
        p->setTeam(neutral, color);
        if (changed && p->aliveTime() < kTeamSpawnGrace) p->placeAtSpawn();
    } else if (RemoteCharacter* rc = e->scene()->findRemote(root)) {
        rc->team = team;
        rc->neutral = neutral;
        rc->teamColor = color;
        rc->teamDirty = true;
    }
    return 0;
}

// __gb_materialPhysics("Wood") -> density, friction, elasticity (nil if it isn't a material)
int l_materialPhysics(lua_State* L) {
    const std::string name = luaL_checkstring(L, 1);
    for (int i = 0; i < kMaterialCount; ++i)
        if (name == kMaterialNames[i] || (name == "SmoothPlastic" && i == 0)) {
            const MaterialPhysics m = materialPhysics((Material)i);
            lua_pushnumber(L, m.density);
            lua_pushnumber(L, m.friction);
            lua_pushnumber(L, m.elasticity);
            return 3;
        }
    return 0;
}

// __gb_playerCmd(name, what, value): player:LoadCharacter() ("respawn"), player:Kick(reason)
// ("kick"). Our own player happens here; someone who joined is told by the host.
int l_playerCmd(lua_State* L) {
    ScriptEngine* e = LuaApi::engine(L);
    Scene& scene = *e->scene();
    const std::string name = luaL_checkstring(L, 1), what = luaL_checkstring(L, 2);
    const std::string reason = lua_isstring(L, 3) ? lua_tostring(L, 3) : "";
    if (!e->noLocalPlayer() && name == e->playerName()) {
        if (what == "respawn") { if (Player* p = scene.player()) p->loadCharacter(); }
        else if (what == "kick") e->kickLocal(reason);
        return 0;
    }
    for (RemoteCharacter& r : scene.remotes())
        if (r.name == name) {
            if (what == "respawn") r.respawnNow = true;
            else if (what == "kick") { r.kick = reason.empty() ? "You were kicked from this game." : reason; r.kicked = true; }
        }
    return 0;
}

// __gb_respawnRules(time, autoLoads): Players.RespawnTime / Players.CharacterAutoLoads
int l_respawnRules(lua_State* L) {
    LuaApi::engine(L)->setRespawnRules((float)luaL_checknumber(L, 1), lua_toboolean(L, 2));
    return 0;
}

// LocalPlayer.RespawnLocation = part (nil = back to the normal spawn)
int l_setRespawn(lua_State* L) {
    Player* p = LuaApi::engine(L)->scene()->player();
    if (p) p->setCheckpoint(lua_isnil(L, 1) ? 0 : LuaApi::checkNode(L, 1)->id);
    return 0;
}

// player.CameraMode / CameraMinZoomDistance / CameraMaxZoomDistance (see the prelude).
// Our own player's live here; another player's (on the host) are sent to them.
CameraOptions* cameraOptionsOf(lua_State* L, const std::string& player, bool forWriting) {
    ScriptEngine* e = LuaApi::engine(L);
    Scene& scene = *e->scene();
    if (!e->noLocalPlayer() && player == e->playerName()) {
        ScriptCamera& c = scene.camera();
        if (!c.optionsSet && forWriting) { c.options = scene.world().playerCamera; c.optionsSet = true; }
        return c.optionsSet ? &c.options : &scene.world().playerCamera;
    }
    for (RemoteCharacter& r : scene.remotes())
        if (r.name == player) {
            if (!r.cameraSet && forWriting) { r.camera = scene.world().playerCamera; r.cameraSet = true; }
            return r.cameraSet ? &r.camera : &scene.world().playerCamera;
        }
    return forWriting ? nullptr : &scene.world().playerCamera;
}
// GuiService:SetEmotesMenuOpen(open) / GetEmotesMenuOpen() (see the prelude). With no
// argument it just says whether the emote menu is open; it can't open while a game has
// turned it off (StarterGui:SetCoreGuiEnabled) or there's no character.
int l_emotesMenu(lua_State* L) {
    ScriptEngine* e = LuaApi::engine(L);
    CoreGuiState& g = e->scene()->coreGui();
    if (lua_gettop(L) >= 1)
        g.emotesOpen = lua_toboolean(L, 1) && g.enabled("EmotesMenu") && !e->noLocalPlayer() && e->scene()->player();
    lua_pushboolean(L, g.emotesOpen);
    return 1;
}
int l_camOpt(lua_State* L) {
    const CameraOptions* o = cameraOptionsOf(L, luaL_checkstring(L, 1), false);
    const std::string k = luaL_checkstring(L, 2);
    if (k == "CameraMode") lua_pushstring(L, o->lockFirstPerson ? "LockFirstPerson" : "Classic");
    else if (k == "CameraMinZoomDistance") lua_pushnumber(L, o->minZoom);
    else lua_pushnumber(L, o->maxZoom);
    return 1;
}
int l_setCamOpt(lua_State* L) {
    const std::string k = luaL_checkstring(L, 2);
    CameraOptions want;
    if (k == "CameraMode") {
        std::string m = luaL_checkstring(L, 3);   // Enum.CameraMode.LockFirstPerson -> "LockFirstPerson"
        if (size_t dot = m.rfind('.'); dot != std::string::npos) m = m.substr(dot + 1);
        if (m != "Classic" && m != "LockFirstPerson")
            return luaL_error(L, "'%s' is not a CameraMode (use Classic or LockFirstPerson)", m.c_str());
        want.lockFirstPerson = m == "LockFirstPerson";
    }
    const float n = k == "CameraMode" ? 0.0f : std::clamp((float)luaL_checknumber(L, 3), 0.0f, CameraOptions::kLimit);
    CameraOptions* o = cameraOptionsOf(L, luaL_checkstring(L, 1), true);
    if (!o) return 0;   // (someone who isn't here any more)
    if (k == "CameraMode") o->lockFirstPerson = want.lockFirstPerson;
    else if (k == "CameraMinZoomDistance") o->minZoom = n;
    else o->maxZoom = n;
    return 0;
}

// Gui.Message(text, seconds), Gui.Label(key, text), Gui.Clear()
int gui_message(lua_State* L) {
    GuiState& g = LuaApi::engine(L)->gui();
    g.message     = luaL_optstring(L, 1, "");
    g.messageTime = (float)luaL_optnumber(L, 2, 3.0);
    return 0;
}
int gui_label(lua_State* L) {
    GuiState& g = LuaApi::engine(L)->gui();
    std::string key = luaL_checkstring(L, 1);
    if (lua_isnoneornil(L, 2)) g.labels.erase(key);
    else g.labels[key] = luaL_tolstring(L, 2, nullptr);
    return 0;
}
int gui_clear(lua_State* L) {
    GuiState& g = LuaApi::engine(L)->gui();
    g.labels.clear();
    g.message.clear();
    return 0;
}

// Explode(position, radius, power)
// __gb_navPath(from, to, params) -> status, { {position, action, label}, ... } (PathfindingService).
// __gb_raycast(origin, direction, filterList, includeOnly) -> part, position, normal, distance
// (and the terrain material, when it hits workspace.Terrain)
// (workspace:Raycast / FindPartOnRay). `direction`'s length is how far to look.
int l_mousePosition(lua_State* L) {
    if (s_testMouseOn) { LuaApi::pushVector2(L, s_testMouse); return 1; }
    Scene* scene = LuaApi::engine(L)->scene();
    glm::vec2 pos = LuaApi::mouseOnGame();
    ImVec2 min, max;
    GameGui::lastScreen(min, max);
    const glm::vec2 shown(max.x - min.x, max.y - min.y);
    if (scene && shown.x > 0.0f && shown.y > 0.0f) {
        // (the camera's picture can have more pixels than the screen space it's shown in)
        const glm::vec2 view = glm::max(scene->camera().viewport, glm::vec2(1.0f));
        pos *= view / shown;
    }
    LuaApi::pushVector2(L, pos);
    return 1;
}

int l_raycast(lua_State* L) {
    Scene* scene = LuaApi::engine(L)->scene();
    const glm::vec3 from = LuaApi::checkVector3(L, 1), dir = LuaApi::checkVector3(L, 2);
    const float range = glm::length(dir);
    if (!scene || range < 1e-6f) return 0;
    std::vector<const SceneNode*> list;
    if (lua_istable(L, 3)) {
        for (lua_Integer i = 1;; ++i) {
            lua_rawgeti(L, 3, i);
            if (lua_isnil(L, -1)) { lua_pop(L, 1); break; }
            if (lua_isuserdata(L, -1)) list.push_back(LuaApi::checkNode(L, -1));
            lua_pop(L, 1);
        }
    }
    const bool include = lua_toboolean(L, 4);
    // RaycastParams.CollisionGroup: skip parts that group passes through (the terrain is
    // Default's). RespectCanCollide: skip parts with CanCollide off.
    const std::string group = lua_isstring(L, 5) ? lua_tostring(L, 5) : CollisionGroups::kDefault;
    const bool respectCanCollide = lua_toboolean(L, 6);
    const CollisionGroups& groups = scene->world().collisionGroups;
    const bool useGroups = !groups.onlyDefault() || !groups.collides(0, 0);
    auto inside = [&](const SceneNode* n) {   // n is one of the list, or inside one
        for (const SceneNode* p = n; p; p = p->parent)
            if (std::find(list.begin(), list.end(), p) != list.end()) return true;
        return false;
    };
    auto above = [&](const SceneNode* n) {    // n holds one of the list
        for (const SceneNode* l : list)
            for (const SceneNode* p = l; p; p = p->parent) if (p == n) return true;
        return false;
    };
    const glm::vec3 rd = dir / range;
    float dist = 0.0f;
    SceneNode* hit = Physics::raycastIf(*scene, from, rd, &dist, [&](const SceneNode* n) {
        if (n == scene->root()) return true;
        if (n->id == Scene::kTerrainId) {
            if (useGroups && !groups.collides(group, CollisionGroups::kDefault)) return false;
        } else if (n->isPart()) {
            if (respectCanCollide && !n->canCollide) return false;
            if (!n->canQuery && !n->canCollide) return false;   // CanQuery off (and CanCollide off): rays go through, like Roblox
            if (useGroups && !groups.collides(group, n->collisionGroup)) return false;
        }
        return include ? (inside(n) || above(n)) : !inside(n);
    });
    if (!hit || dist > range) return 0;
    const glm::vec3 at = from + rd * dist;
    if (hit->id == Scene::kTerrainId) {   // the ground: its slope there, and which ground it is
        LuaApi::pushInstance(L, hit->id);
        LuaApi::pushVector3(L, at);
        LuaApi::pushVector3(L, scene->terrain().normalAt(at.x, at.z));
        lua_pushnumber(L, dist);
        lua_pushstring(L, kTerrainMaterialNames[(int)scene->terrain().materialAt(at.x, at.z)]);
        return 5;
    }
    const OBB box = Physics::worldOBB(hit);
    glm::vec3 normal(0, 1, 0);
    if (hit->primitiveType == PrimitiveType::Sphere) {
        if (glm::length(at - box.center) > 1e-5f) normal = glm::normalize(at - box.center);
    } else {   // the face of the box it hit
        float best = -1.0f;
        for (int i = 0; i < 3; ++i) {
            const float f = glm::dot(at - box.center, box.axis[i]) / std::max(box.half[i], 1e-4f);
            if (std::abs(f) > best) { best = std::abs(f); normal = box.axis[i] * (f < 0 ? -1.0f : 1.0f); }
        }
    }
    LuaApi::pushInstance(L, hit->id);
    LuaApi::pushVector3(L, at);
    LuaApi::pushVector3(L, normal);
    lua_pushnumber(L, dist);
    return 4;
}

// __gb_cgroups(what, ...): PhysicsService's collision groups (the prelude wraps these).
// Problems come back as nil, message (the Lua side raises them at the caller's line).
int l_cgroups(lua_State* L) {
    Scene* scene = LuaApi::engine(L)->scene();
    const std::string what = luaL_checkstring(L, 1);
    if (!scene) { lua_pushnil(L); lua_pushstring(L, "there's no game running"); return 2; }
    CollisionGroups& g = scene->world().collisionGroups;
    auto fail = [&](const std::string& msg) { lua_pushnil(L); lua_pushstring(L, msg.c_str()); return 2; };
    auto name = [&](int i) { return std::string(luaL_checkstring(L, i)); };
    auto known = [&](const std::string& n, int& slot) {
        slot = g.find(n);
        return slot >= 0;
    };
    if (what == "register") {
        const std::string n = name(2);
        if (std::string bad = CollisionGroups::badName(n); !bad.empty()) return fail(bad);
        if (g.find(n) < 0 && g.count() >= CollisionGroups::kMax)
            return fail("can't register '" + n + "': there are already 32 collision groups (the most there can be)");
        lua_pushinteger(L, g.add(n));
        return 1;
    }
    if (what == "unregister") {
        const std::string n = name(2);
        if (n == CollisionGroups::kDefault) return fail("the Default collision group can't be unregistered");
        g.remove(n);   // (not registered: nothing to do) - its parts act as Default now
        lua_pushboolean(L, 1);
        return 1;
    }
    if (what == "rename") {
        const std::string from = name(2), to = name(3);
        int slot;
        if (from == CollisionGroups::kDefault) return fail("the Default collision group can't be renamed");
        if (!known(from, slot)) return fail("there's no collision group called '" + from + "'");
        if (std::string bad = CollisionGroups::badName(to); !bad.empty()) return fail(bad);
        if (to == from) { lua_pushboolean(L, 1); return 1; }
        if (g.find(to) >= 0) return fail("there's already a collision group called '" + to + "'");
        g.names[slot] = to;
        scene->forEach([&](SceneNode* n) { if (n->collisionGroup == from) n->collisionGroup = to; });   // its parts go with it
        lua_pushboolean(L, 1);
        return 1;
    }
    if (what == "registered") {
        lua_pushboolean(L, g.find(name(2)) >= 0);
        return 1;
    }
    if (what == "list") {   // { {name, id, mask}, ... } (mask as a signed 32-bit number, like Roblox)
        const std::vector<int> slots = g.slots();
        lua_createtable(L, (int)slots.size(), 0);
        int k = 0;
        for (int i : slots) {
            lua_createtable(L, 0, 3);
            lua_pushstring(L, g.names[i].c_str()); lua_setfield(L, -2, "name");
            lua_pushinteger(L, i);                 lua_setfield(L, -2, "id");
            lua_pushinteger(L, (lua_Integer)(int32_t)g.masks[i]); lua_setfield(L, -2, "mask");
            lua_rawseti(L, -2, ++k);
        }
        return 1;
    }
    if (what == "set" || what == "get") {
        const std::string a = name(2), b = name(3);
        int sa, sb;
        if (!known(a, sa)) return fail("there's no collision group called '" + a + "' (RegisterCollisionGroup it first)");
        if (!known(b, sb)) return fail("there's no collision group called '" + b + "' (RegisterCollisionGroup it first)");
        if (what == "set") g.set(sa, sb, lua_toboolean(L, 4));
        lua_pushboolean(L, g.collides(sa, sb));
        return 1;
    }
    if (what == "id") {
        int slot;
        if (!known(name(2), slot)) return fail("there's no collision group called '" + name(2) + "'");
        lua_pushinteger(L, slot);
        return 1;
    }
    if (what == "name") {
        const lua_Integer id = luaL_checkinteger(L, 2);
        if (id < 0 || id >= CollisionGroups::kMax || g.names[id].empty()) return fail("there's no collision group with id " + std::to_string(id));
        lua_pushstring(L, g.names[id].c_str());
        return 1;
    }
    return fail("unknown collision group request '" + what + "'");
}

// __gb_addMethod(name, fn): a method every object gets (the prelude adds workspace:Raycast etc. this way).
int l_addMethod(lua_State* L) {
    luaL_checkstring(L, 1);
    luaL_checktype(L, 2, LUA_TFUNCTION);
    lua_getfield(L, LUA_REGISTRYINDEX, "GB.InstanceMethods");
    lua_pushvalue(L, 2);
    lua_setfield(L, -2, lua_tostring(L, 1));
    return 0;
}

// __gb_storage(name): ReplicatedStorage / ServerStorage - a hidden folder for templates
// (what Roblox imports put there too).
int l_storage(lua_State* L) {
    Scene* scene = LuaApi::engine(L)->scene();
    const std::string name = luaL_checkstring(L, 1);
    if (!scene) return 0;
    SceneNode* found = nullptr;
    for (auto& c : scene->root()->children)
        if (c->name == name && c->kind == NodeKind::Model) { found = c.get(); break; }
    if (!found) {
        auto folder = std::make_unique<SceneNode>(name, NodeKind::Model);
        folder->visible = false;
        found = scene->insert(std::move(folder));
    }
    // StarterPlayer always has its StarterPlayerScripts and StarterCharacterScripts, like Roblox's
    // (scripts look for them with FindFirstChildOfClass).
    if (name == "StarterPlayer")
        for (const char* inner : {"StarterPlayerScripts", "StarterCharacterScripts"}) {
            if (found->findChild(inner)) continue;
            auto f = std::make_unique<SceneNode>(inner, NodeKind::Model);
            f->visible = false;
            Attribute a; a.name = "RobloxClass"; a.type = Attribute::String; a.s = inner;
            f->attributes.push_back(a);
            found->addChild(std::move(f));
        }
    LuaApi::pushInstance(L, found->id);
    return 1;
}

// For Studio's AI tools: __gb_aiProps(obj, {names...}) reads each name the way a
// script would (obj.Name) and returns the ones that are properties as JSON, so the
// tools report exactly the names and values Lua sees. Methods, events and children
// found by name are left out.
int l_aiGet(lua_State* L) { lua_gettable(L, 1); return 1; }
int l_aiProps(lua_State* L) {
    luaL_checktype(L, 2, LUA_TTABLE);
    const uint64_t selfId = LuaApi::toInstanceId(L, 1);
    SceneNode* self = selfId ? LuaApi::engine(L)->scene()->findById(selfId) : nullptr;
    nlohmann::json out = nlohmann::json::object();
    const lua_Integer count = (lua_Integer)luaL_len(L, 2);
    for (lua_Integer i = 1; i <= count; ++i) {
        lua_rawgeti(L, 2, i);
        const char* k = lua_tostring(L, -1);
        lua_pop(L, 1);
        if (!k) continue;
        lua_pushcfunction(L, l_aiGet);
        lua_pushvalue(L, 1);
        lua_pushstring(L, k);
        if (lua_pcall(L, 2, 1, 0) != LUA_OK) { lua_pop(L, 1); continue; }
        const int v = lua_gettop(L);
        nlohmann::json j;
        bool keep = true;
        switch (lua_type(L, v)) {
            case LUA_TBOOLEAN: j = (bool)lua_toboolean(L, v); break;
            case LUA_TNUMBER:  j = lua_isinteger(L, v) ? nlohmann::json(lua_tointeger(L, v)) : nlohmann::json(lua_tonumber(L, v)); break;
            case LUA_TSTRING:  j = std::string(lua_tostring(L, v)); break;
            case LUA_TUSERDATA:
                if (glm::vec3* p = LuaApi::toVector3(L, v)) j = {p->x, p->y, p->z};
                else if (glm::vec3* c = LuaApi::toColor3(L, v)) j = {c->x, c->y, c->z};
                else if (glm::vec2* q = LuaApi::toVector2(L, v)) j = {q->x, q->y};
                else if (UDim2* u = LuaApi::toUDim2(L, v)) j = {{u->xs, u->xo}, {u->ys, u->yo}};
                else if (glm::mat4* m = LuaApi::toCFrame(L, v)) j = {{"position", {(*m)[3].x, (*m)[3].y, (*m)[3].z}}};
                else if (uint64_t id = LuaApi::toInstanceId(L, v)) {
                    // `obj.Door` finds a child: that's not a property.
                    if (self && std::strcmp(k, "Parent") != 0 && self->findChild(k)) keep = false;
                    else j = "#" + std::to_string(id);
                } else keep = false;   // events, Humanoid...
                break;
            default: keep = false;     // methods, nil
        }
        lua_pop(L, 1);
        if (keep) out[k] = j;
    }
    const std::string s = out.dump();
    lua_pushlstring(L, s.data(), s.size());
    return 1;
}

int l_navPath(lua_State* L) {
    glm::vec3 from = LuaApi::checkVector3(L, 1), to = LuaApi::checkVector3(L, 2);
    NavMesh::Agent agent = LuaApi::checkAgent(L, 3);
    const Physics* ph = LuaApi::engine(L)->physics();
    if (!ph) { lua_pushstring(L, "NoPath"); lua_newtable(L); return 2; }
    std::vector<NavMesh::Waypoint> wps;
    NavMesh::Status st = ph->navMesh().findPath(from, to, agent, wps);
    lua_pushstring(L, NavMesh::statusName(st));
    lua_createtable(L, (int)wps.size(), 0);
    for (size_t i = 0; i < wps.size(); ++i) {
        lua_createtable(L, 3, 0);
        LuaApi::pushVector3(L, wps[i].pos);  lua_rawseti(L, -2, 1);
        lua_pushstring(L, wps[i].action == NavMesh::Action::Jump ? "Jump" : "Walk"); lua_rawseti(L, -2, 2);
        lua_pushstring(L, wps[i].label.c_str()); lua_rawseti(L, -2, 3);
        lua_rawseti(L, -2, (int)i + 1);
    }
    return 2;
}

// __gb_navQuery(what, ...): the navmesh's other questions (see PathfindingService below).
int l_navQuery(lua_State* L) {
    const std::string what = luaL_checkstring(L, 1);
    const Physics* ph = LuaApi::engine(L)->physics();
    if (!ph) { lua_pushnil(L); return 1; }
    if (what == "bake") {
        ph->rebakeNavMesh();
        lua_pushnumber(L, ph->navMesh().bakeMs());
        lua_pushinteger(L, (lua_Integer)ph->navMesh().spanCount());
        return 2;
    }
    if (what == "settings") {   // SetBakeSettings({CellSize=, MaxSlope=, JumpHeight=, JumpGap=, MaxDrop=, StepHeight=})
        NavMesh::Settings st = ph->navMesh().settings();
        luaL_checktype(L, 2, LUA_TTABLE);
        auto num = [&](const char* k, float& out) {
            lua_getfield(L, 2, k);
            if (lua_isnumber(L, -1)) out = (float)lua_tonumber(L, -1);
            lua_pop(L, 1);
        };
        num("CellSize", st.cell); num("MaxSlope", st.maxSlope); num("JumpHeight", st.jumpHeight);
        num("JumpGap", st.jumpGap); num("MaxDrop", st.maxDrop); num("StepHeight", st.maxClimb);
        st.cell = std::clamp(st.cell, 0.2f, 4.0f);
        ph->setNavSettings(st);
        return 0;
    }
    const NavMesh& nav = ph->navMesh();
    if (what == "version") { lua_pushinteger(L, nav.version()); return 1; }
    if (what == "walkable") {
        lua_pushboolean(L, nav.walkable(LuaApi::checkVector3(L, 2), LuaApi::checkAgent(L, 3)));
        return 1;
    }
    if (what == "closest") {
        glm::vec3 out;
        if (nav.closestPoint(LuaApi::checkVector3(L, 2), LuaApi::checkAgent(L, 4), (float)luaL_optnumber(L, 3, 10.0), out))
            LuaApi::pushVector3(L, out);
        else
            lua_pushnil(L);
        return 1;
    }
    if (what == "straight") {
        glm::vec3 hit;
        bool ok = nav.straightWalk(LuaApi::checkVector3(L, 2), LuaApi::checkVector3(L, 3), LuaApi::checkAgent(L, 4), &hit);
        lua_pushboolean(L, ok);
        if (ok) LuaApi::pushVector3(L, LuaApi::checkVector3(L, 3)); else LuaApi::pushVector3(L, hit);
        return 2;
    }
    if (what == "random") {
        glm::vec3 around = lua_isnoneornil(L, 2) ? glm::vec3(0.0f) : LuaApi::checkVector3(L, 2);
        float radius = lua_isnoneornil(L, 2) ? 0.0f : (float)luaL_optnumber(L, 3, 20.0);
        static uint32_t seed = 1;
        glm::vec3 out;
        if (nav.randomPoint(around, radius, LuaApi::checkAgent(L, 4), seed++, out)) LuaApi::pushVector3(L, out);
        else lua_pushnil(L);
        return 1;
    }
    return luaL_error(L, "unknown navmesh question '%s'", what.c_str());
}

// Explode(position, radius, power, options) -> { {part, distance}, ... }
// options (all optional): Smoke = true, Fire = seconds, MushroomCloud = true / false,
// Destroy = true (rips anchored parts loose: craters), Visible = false, Hurts = false,
// JointBreak = 0..1 (how much of the radius breaks joints).
int l_explode(lua_State* L) {
    glm::vec3 pos = LuaApi::checkVector3(L, 1);
    BlastOptions o;
    o.radius = (float)luaL_optnumber(L, 2, 6.0);
    o.power = (float)luaL_optnumber(L, 3, 1.0);
    if (lua_istable(L, 4)) {
        auto flag = [&](const char* k, bool& out) { lua_getfield(L, 4, k); if (!lua_isnil(L, -1)) out = lua_toboolean(L, -1); lua_pop(L, 1); };
        auto num = [&](const char* k, float& out) { lua_getfield(L, 4, k); if (lua_isnumber(L, -1)) out = (float)lua_tonumber(L, -1); lua_pop(L, 1); };
        flag("Smoke", o.smoke); flag("Destroy", o.destroy); flag("Visible", o.visible); flag("Hurts", o.hurts);
        num("Fire", o.fire); num("JointBreak", o.jointBreak);
        lua_getfield(L, 4, "MushroomCloud");
        if (lua_isboolean(L, -1)) o.mushroom = lua_toboolean(L, -1) ? 1 : 0;
        lua_pop(L, 1);
        o.jointBreak = std::clamp(o.jointBreak, 0.0f, 1.0f);
    }
    auto hits = Effects::blast(*LuaApi::engine(L)->scene(), pos, o);
    lua_createtable(L, (int)hits.size(), 0);
    int i = 0;
    for (const auto& [part, dist] : hits) {
        lua_createtable(L, 2, 0);
        LuaApi::pushInstance(L, part->id); lua_rawseti(L, -2, 1);
        lua_pushnumber(L, dist);           lua_rawseti(L, -2, 2);
        lua_rawseti(L, -2, ++i);
    }
    return 1;
}

// Effects.Blood(position, amount), Effects.Oil(...), Effects.Sparks(...), Effects.Gibs(...)
int fx_spray(lua_State* L, GoreKind kind) {
    Scene* s = LuaApi::engine(L)->scene();
    if (!s->goreEnabled()) return 0;
    int n = (int)luaL_optinteger(L, 2, 20);
    glm::vec3 pos = LuaApi::checkVector3(L, 1);
    // Optional third argument: which way (and how hard) it sprays, e.g. Vector3.new(0, 2, -8).
    glm::vec3 dir(0, 1, 0);
    float speed = 3.0f;
    if (lua_gettop(L) >= 3 && !lua_isnil(L, 3)) {
        glm::vec3 d = LuaApi::checkVector3(L, 3);
        if (glm::length(d) > 1e-3f) { speed = std::min(glm::length(d), 40.0f); dir = d / glm::length(d); }
    }
    s->particles().spray(kind, pos, dir, std::clamp(n, 1, 300), speed);
    s->pushFx(kind == GoreKind::Blood ? FxEvent::Blood : FxEvent::Oil, pos, (float)n);
    return 0;
}
int fx_blood(lua_State* L) { return fx_spray(L, GoreKind::Blood); }
int fx_oil(lua_State* L)   { return fx_spray(L, GoreKind::Oil); }
int fx_gibs(lua_State* L) {
    Scene* s = LuaApi::engine(L)->scene();
    if (!s->goreEnabled()) return 0;
    glm::vec3 pos = LuaApi::checkVector3(L, 1);
    int n = std::clamp((int)luaL_optinteger(L, 2, 8), 1, 60);
    s->particles().gibs(s->goreKind(), pos, glm::vec3(0, 2, 0), n);
    s->pushFx(FxEvent::Gibs, pos, (float)n);
    return 0;
}
int fx_sparks(lua_State* L) {
    Scene* s = LuaApi::engine(L)->scene();
    glm::vec3 pos = LuaApi::checkVector3(L, 1);
    int n = std::clamp((int)luaL_optinteger(L, 2, 20), 1, 300);
    s->particles().sparks(pos, n);
    s->pushFx(FxEvent::Sparks, pos, (float)n);
    return 0;
}

// Sounds.Play(name, position, volume) — quick one-off sound effects.
int snd_play(lua_State* L) {
    std::string name = luaL_checkstring(L, 1);
    glm::vec3* pos = LuaApi::toVector3(L, 2);
    float volume = (float)luaL_optnumber(L, 3, 0.7);
    Audio::play(name, volume, 1.0f, false, pos);
    LuaApi::engine(L)->scene()->pushFx(FxEvent::Sound, pos ? *pos : glm::vec3(0.0f), volume, name);
    return 0;
}
int snd_list(lua_State* L) {
    lua_newtable(L);
    int i = 1;
    for (const auto& n : Audio::builtinNames()) { lua_pushstring(L, n.c_str()); lua_rawseti(L, -2, i++); }
    return 1;
}

void timeoutHook(lua_State* L, lua_Debug*) { LuaApi::engine(L)->checkTimeout(L); }

} // namespace

// ===========================================================================

namespace LuaApi {
ScriptEngine* engine(lua_State* L) { return *static_cast<ScriptEngine**>(lua_getextraspace(L)); }

NavMesh::Agent checkAgent(lua_State* L, int idx) {
    NavMesh::Agent a;
    if (lua_isnoneornil(L, idx) || !lua_istable(L, idx)) return a;
    idx = lua_absindex(L, idx);
    auto num = [&](const char* k, float& out) {
        lua_getfield(L, idx, k);
        if (lua_isnumber(L, -1)) out = (float)lua_tonumber(L, -1);
        lua_pop(L, 1);
    };
    num("AgentRadius", a.radius);
    num("AgentHeight", a.height);
    num("WaypointSpacing", a.spacing);
    // Copied from a Roblox game (AgentHeight 5, AgentRadius 2...)? Those are Roblox
    // studs: characters here are half that size.
    if (a.height >= 4.0f) { a.radius *= 0.5f; a.height *= 0.5f; a.spacing *= 0.5f; }
    a.radius = std::clamp(a.radius, 0.1f, 20.0f);
    a.height = std::clamp(a.height, 0.5f, 50.0f);
    if (!std::isfinite(a.spacing) || a.spacing <= 0.0f) a.spacing = 0.0f;   // math.huge: corners only
    lua_getfield(L, idx, "AgentCanJump");
    if (lua_isboolean(L, -1)) a.canJump = lua_toboolean(L, -1);
    lua_pop(L, 1);
    lua_getfield(L, idx, "Costs");
    if (lua_istable(L, -1)) {
        lua_pushnil(L);
        while (lua_next(L, -2)) {
            if (lua_type(L, -2) == LUA_TSTRING && lua_isnumber(L, -1)) {
                double v = lua_tonumber(L, -1);
                a.costs[lua_tostring(L, -2)] = !std::isfinite(v) || v > 1e8 ? 1e9f : (float)std::max(0.01, v);
            }
            lua_pop(L, 1);
        }
    }
    lua_pop(L, 1);
    return a;
}
}

bool ScriptEngine::testHooks = false;

ScriptEngine::ScriptEngine(Scene* scene) : m_scene(scene) {}
ScriptEngine::~ScriptEngine() { stop(); }

// load(chunk [, name [, mode [, env]]]) with mode always "t" (the real load is the upvalue).
static int textOnlyLoad(lua_State* L) {
    if (lua_gettop(L) < 3) lua_settop(L, 3);   // (env stays "not given" when it wasn't)
    lua_pushliteral(L, "t");
    lua_replace(L, 3);
    lua_pushvalue(L, lua_upvalueindex(1));
    lua_insert(L, 1);
    lua_call(L, lua_gettop(L) - 1, LUA_MULTRET);
    return lua_gettop(L);
}

void ScriptEngine::openLibraries() {
    lua_State* L = m_L;
    static const luaL_Reg libs[] = {
        {LUA_GNAME, luaopen_base},        {LUA_COLIBNAME, luaopen_coroutine},
        {LUA_TABLIBNAME, luaopen_table},  {LUA_STRLIBNAME, luaopen_string},
        {LUA_MATHLIBNAME, luaopen_math},  {LUA_UTF8LIBNAME, luaopen_utf8},
        {LUA_OSLIBNAME, luaopen_os},      {nullptr, nullptr}};
    for (const luaL_Reg* lib = libs; lib->func; ++lib) {
        luaL_requiref(L, lib->name, lib->func, 1);
        lua_pop(L, 1);
    }
    // Sandbox: scripts can't touch files or run programs.
    for (const char* name : {"dofile", "loadfile"}) {
        lua_pushnil(L);
        lua_setglobal(L, name);
    }
    // load() takes source text only: precompiled bytecode isn't checked by Lua and can break out.
    lua_getglobal(L, "load");
    lua_pushcclosure(L, textOnlyLoad, 1);
    lua_setglobal(L, "load");
    lua_getglobal(L, "os");
    for (const char* name : {"execute", "exit", "remove", "rename", "tmpname", "getenv", "setlocale"}) {
        lua_pushnil(L);
        lua_setfield(L, -2, name);
    }
    lua_pop(L, 1);
}

void ScriptEngine::start(bool runScripts) {
    stop();
    m_kicked = false;
    m_kickReason.clear();
    m_healthSeen.clear();
    setRespawnRules(4.0f, true);   // (Players.RespawnTime / CharacterAutoLoads start over)
    m_L = luaL_newstate();
    *static_cast<ScriptEngine**>(lua_getextraspace(m_L)) = this;
    m_time = 0.0;
    m_depth = 0;
    m_gui = GuiState{};
    m_charsAdded.clear();
    // Every coroutine inherits this hook, which stops runaway loops.
    lua_sethook(m_L, timeoutHook, LUA_MASKCOUNT, 20000);

    openLibraries();
    LuaApi::registerTypes(m_L);
    LuaApi::registerInstance(m_L);
    openRemotes();
    openActions();

    lua_State* L = m_L;
    lua_register(L, "print", l_print);
    lua_register(L, "warn",  l_warn);
    lua_register(L, "time",  l_time);
    lua_register(L, "__gb_teleport", l_teleport);
    lua_register(L, "__gb_joinData", l_joinData);
    lua_register(L, "__gb_moduleLoad", l_moduleLoad);
    lua_register(L, "__gb_moduleSave", l_moduleSave);
    lua_register(L, "__gb_libraryModel", l_libraryModel);
    lua_register(L, "tick",  l_tick);
    lua_register(L, "__gb_wait",  l_wait);
    lua_register(L, "__gb_spawn", l_spawn);
    lua_register(L, "__gb_delay", l_delay);
    lua_register(L, "__gb_isKeyDown", l_isKeyDown);
    lua_register(L, "__gb_vrCFrame", l_vrCFrame);
    lua_register(L, "__gb_padState", l_padState);
    lua_register(L, "__gb_playerNode", l_playerNode);
    lua_register(L, "__gb_setRespawn", l_setRespawn);
    lua_register(L, "__gb_playerCmd", l_playerCmd);
    lua_register(L, "__gb_playerGui", [](lua_State* L) -> int {
        SceneNode* g = LuaApi::engine(L)->playerGui(luaL_checkstring(L, 1), true);
        LuaApi::pushInstance(L, g ? g->id : 0);
        return 1;
    });
    lua_register(L, "__gb_respawnRules", l_respawnRules);
    lua_register(L, "__gb_touchScreen", [](lua_State* L) -> int { lua_pushboolean(L, ScriptEngine::touchScreen()); return 1; });
    lua_register(L, "__gb_charSignals", l_charSignals);
    lua_register(L, "__gb_setTeam", l_setTeam);
    lua_register(L, "__gb_materialPhysics", l_materialPhysics);
    lua_register(L, "__gb_camOpt", l_camOpt);
    lua_register(L, "__gb_emotesMenu", l_emotesMenu);
    lua_register(L, "__gb_setCamOpt", l_setCamOpt);
    lua_register(L, "__gb_dsStart", l_dsStart);
    lua_register(L, "__gb_dsDone", l_dsDone);
    lua_register(L, "__gb_dsSet", l_dsSet);
    lua_register(L, "__gb_dsSorted", l_dsSorted);
    lua_register(L, "__gb_httpStart", l_httpStart);
    lua_register(L, "__gb_httpDone", l_httpDone);
    lua_register(L, "__gb_systemChat", l_systemChat);
    lua_register(L, "__gb_runInfo", l_runInfo);
    lua_register(L, "__gb_jobId", l_jobId);
    lua_register(L, "__gb_filterText", l_filterText);
    lua_register(L, "__gb_gameId", l_gameId);
    lua_register(L, "__gb_memStart", l_memStart);
    lua_register(L, "__gb_memDone", l_memDone);
    lua_register(L, "__gb_msgPublish", l_msgPublish);
    lua_register(L, "__gb_msgDone", l_msgDone);
    lua_register(L, "__gb_msgSubscribe", l_msgSubscribe);
    lua_register(L, "__gb_msgTake", l_msgTake);
    lua_register(L, "__gb_soundMix", l_soundMix);
    lua_register(L, "__gb_navPath", l_navPath);
    lua_register(L, "__gb_navQuery", l_navQuery);
    lua_register(L, "__gb_mousePosition", l_mousePosition);
    lua_register(L, "__gb_raycast", l_raycast);
    lua_register(L, "__gb_cgroups", l_cgroups);
    lua_register(L, "__gb_storage", l_storage);
    lua_register(L, "__gb_addMethod", l_addMethod);
    lua_register(L, "__gb_awardBadge", l_awardBadge);
    lua_register(L, "__gb_hasBadge", l_hasBadge);
    lua_register(L, "__gb_passLookup", l_passLookup);
    lua_register(L, "__gb_passReady", l_passReady);
    lua_register(L, "__gb_passOwns", l_passOwns);
    lua_register(L, "__gb_passPrompt", l_passPrompt);
    lua_register(L, "__gb_passResults", l_passResults);
    lua_register(L, "__gb_receiptCheck", l_receiptCheck);
    lua_register(L, "__gb_receipts", l_receipts);
    lua_register(L, "__gb_receiptDone", l_receiptDone);
    if (testHooks) lua_register(L, "__gb_testInput", l_testInput);

    LuaApi::pushInstance(L, m_scene->root()->id);
    lua_setglobal(L, "workspace");
    LuaApi::pushInstance(L, m_scene->player() ? m_scene->player()->rootId() : 0);
    lua_setglobal(L, "__gb_character");
    LuaApi::pushInstance(L, m_scene->player() ? m_scene->player()->backpackId() : 0);
    lua_setglobal(L, "__gb_backpack");
    lua_pushstring(L, m_playerName.c_str());
    lua_setglobal(L, "__gb_playerName");
    lua_pushboolean(L, m_noLocalPlayer);
    lua_setglobal(L, "__gb_noLocalPlayer");
    lua_pushboolean(L, m_runMode == RunMode::Client);
    lua_setglobal(L, "__gb_clientMode");
    LuaApi::pushLighting(L);
    lua_setglobal(L, "Lighting");
    LuaApi::pushSignal(L, SignalKind::Heartbeat, 0);  lua_setglobal(L, "__gb_heartbeat");
    LuaApi::pushSignal(L, SignalKind::InputBegan, 0); lua_setglobal(L, "__gb_inputBegan");
    LuaApi::pushSignal(L, SignalKind::InputEnded, 0); lua_setglobal(L, "__gb_inputEnded");
    LuaApi::pushSignal(L, SignalKind::PlayerAdded, 0);    lua_setglobal(L, "__gb_playerAdded");
    LuaApi::pushSignal(L, SignalKind::PlayerRemoving, 0); lua_setglobal(L, "__gb_playerRemoving");
    LuaApi::pushSignal(L, SignalKind::TagAdded, 0);       lua_setglobal(L, "__gb_tagAdded");
    LuaApi::pushSignal(L, SignalKind::TagRemoved, 0);     lua_setglobal(L, "__gb_tagRemoved");
    LuaApi::pushSignal(L, SignalKind::PromptTriggered, 0);    lua_setglobal(L, "__gb_promptTriggered");
    LuaApi::pushSignal(L, SignalKind::PromptTriggerEnded, 0); lua_setglobal(L, "__gb_promptTriggerEnded");
    LuaApi::pushSignal(L, SignalKind::PromptHoldBegan, 0);    lua_setglobal(L, "__gb_promptHoldBegan");
    LuaApi::pushSignal(L, SignalKind::PromptHoldEnded, 0);    lua_setglobal(L, "__gb_promptHoldEnded");
    LuaApi::pushSignal(L, SignalKind::PromptShown, 0);        lua_setglobal(L, "__gb_promptShown");
    LuaApi::pushSignal(L, SignalKind::PromptHidden, 0);       lua_setglobal(L, "__gb_promptHidden");

    lua_register(L, "Explode", l_explode);
    lua_newtable(L);
    lua_pushcfunction(L, snd_play); lua_setfield(L, -2, "Play");
    lua_pushcfunction(L, snd_list); lua_setfield(L, -2, "List");
    lua_setglobal(L, "Sounds");
    lua_newtable(L);
    lua_pushcfunction(L, l_explode);  lua_setfield(L, -2, "Explosion");
    lua_pushcfunction(L, fx_blood);   lua_setfield(L, -2, "Blood");
    lua_pushcfunction(L, fx_oil);     lua_setfield(L, -2, "Oil");
    lua_pushcfunction(L, fx_gibs);    lua_setfield(L, -2, "Gibs");
    lua_pushcfunction(L, fx_sparks);  lua_setfield(L, -2, "Sparks");
    lua_setglobal(L, "Effects");

    lua_newtable(L);
    lua_pushcfunction(L, gui_message); lua_setfield(L, -2, "Message");
    lua_pushcfunction(L, gui_label);   lua_setfield(L, -2, "Label");
    lua_pushcfunction(L, gui_clear);   lua_setfield(L, -2, "Clear");
    lua_setglobal(L, "Gui");

    m_resumeStart = nowSeconds();
    ++m_depth;
    if (luaL_loadbuffer(L, kPrelude, std::strlen(kPrelude), "=prelude") != LUA_OK ||
        lua_pcall(L, 0, 0, 0) != LUA_OK) {
        Log::error(std::string("Internal script setup failed: ") + lua_tostring(L, -1));
        lua_pop(L, 1);
    }
    --m_depth;
    SpatialQueries::install(L);   // workspace:GetPartsInPart, OverlapParams...
    Shapecasts::install(L);       // workspace:Spherecast / Blockcast / Shapecast
    Experiments::install(L);      // AnalyticsService and ExperimentService (A/B tests)
    Drawings::install(L);         // AssetService: EditableImages, publishing drawings
    LuaRealism::install(L);       // workspace:FireBullet
    LuauLibs::install(L);         // bit32, buffer, vector, table.clone, debug.traceback, Actors...
    RobloxMembers::install(L);    // Model:MoveTo, Lighting.TimeOfDay, BindToRenderStep, TextBounds...
    AvatarScript::install(L, m_runMode != RunMode::Client);   // outfits by user id, characters from a description, StarterPlayer's settings
    LuaDisasters::install(L, m_runMode != RunMode::Client);   // game:GetService("Disasters"): lightning, tornadoes, tsunamis, earthquakes
    ServerMemory::install(L, m_runMode != RunMode::Client);   // game.ServerLowMemoryWarning, Stats' memory numbers
    StandInsLive::install(L);     // Roblox stand-ins at work: accessories, Dialogs, KeyframeSequences, sensors, input actions...
    // For Studio's AI tools: an object by its id number (they refer to objects that way).
    lua_register(L, "__gb_byId", [](lua_State* L) -> int {
        uint64_t id = (uint64_t)luaL_checkinteger(L, 1);
        if (LuaApi::engine(L)->scene()->findById(id)) LuaApi::pushInstance(L, id);
        else lua_pushnil(L);
        return 1;
    });
    lua_register(L, "__gb_aiProps", l_aiProps);   // Studio's AI tools: an object's properties by their Lua names
    // Remote messages name players by UserId (see the prelude).
    lua_getglobal(L, "__gb_playerById");
    lua_setfield(L, LUA_REGISTRYINDEX, "GB.playerById");
    // obj:GetAttributeChangedSignal(name) is built in Lua (see the prelude).
    lua_getglobal(L, "__gb_attrSignal");
    lua_setfield(L, LUA_REGISTRYINDEX, "GB.attrSignal");
    lua_getglobal(L, "__gb_brickColor");   // part.BrickColor: the nearest named colour
    lua_setfield(L, LUA_REGISTRYINDEX, "GB.brickColor");
    lua_pushnil(L);
    lua_setglobal(L, "__gb_brickColor");
    lua_getglobal(L, "__gb_teamOf");   // the player list: which team someone is on
    lua_setfield(L, LUA_REGISTRYINDEX, "GB.teamOf");
    lua_pushnil(L);
    lua_setglobal(L, "__gb_teamOf");
    lua_getglobal(L, "__gb_runClose");   // game:BindToClose's functions (run by stop())
    lua_setfield(L, LUA_REGISTRYINDEX, "GB.runClose");
    lua_pushnil(L);
    lua_setglobal(L, "__gb_runClose");
    lua_pushnil(L);
    lua_setglobal(L, "__gb_attrSignal");
    lua_getglobal(L, "PhysicalProperties");   // (part.CustomPhysicalProperties makes these)
    if (lua_istable(L, -1)) lua_getfield(L, -1, "new"); else lua_pushnil(L);
    lua_setfield(L, LUA_REGISTRYINDEX, "GB.physNew");
    lua_pop(L, 1);
    lua_getglobal(L, "__gb_cmdRun");
    lua_setfield(L, LUA_REGISTRYINDEX, "GB.cmdRun");
    lua_pushnil(L);
    lua_setglobal(L, "__gb_cmdRun");

    if (!runScripts) return;
    // Collect first, then run: scripts may add or remove objects as they start.
    std::vector<uint64_t> scripts;
    m_scene->forEach([&](SceneNode* n) {
        if (n->isScript() && n->enabled && !n->isModule && wantsScript(n))   // modules wait for require()
            scripts.push_back(n->id);
    });
    for (uint64_t id : scripts)
        if (SceneNode* s = resolve(id)) runScript(s);
    // Our character is already there: CharacterAdded once everything has started.
    if (!m_noLocalPlayer)
        if (Player* p = m_scene->player(); p && p->root()) queueCharacterAdded(p->rootId());
}

bool ScriptEngine::runCommand(const std::string& code, std::string& error) {
    if (!m_L) { error = "not running"; return false; }
    lua_State* L = m_L;
    // "= 5 + 5" style: try it as an expression first, so results get printed.
    std::string asExpr = "return " + code;
    bool expr = luaL_loadbufferx(L, asExpr.data(), asExpr.size(), "=CommandBar", "t") == LUA_OK;
    if (!expr) {
        lua_pop(L, 1);
        if (Luau::load(L, code, "=CommandBar") != LUA_OK) {
            error = lua_tostring(L, -1);
            lua_pop(L, 1);
            return false;
        }
    }
    if (expr) {   // run it through the printer
        lua_getfield(L, LUA_REGISTRYINDEX, "GB.cmdRun");
        lua_insert(L, -2);
    }
    // Commands run like a script's body, so wait() and require(ID) work in them (errors go to Output).
    const uint64_t was = m_current;
    m_current = 0;
    lua_State* co = lua_newthread(L);
    int ref = luaL_ref(L, LUA_REGISTRYINDEX);
    lua_xmove(L, co, expr ? 2 : 1);
    resume(co, ref, expr ? 1 : 0, L);
    m_current = was;
    return true;
}

bool ScriptEngine::runChunk(const std::string& code, const std::string& chunkName, std::string& error) {
    if (!m_L) { error = "not running"; return false; }
    lua_State* L = m_L;
    int top = lua_gettop(L);
    if (luaL_loadbufferx(L, code.data(), code.size(), ("=" + chunkName).c_str(), "t") != LUA_OK) {
        error = lua_tostring(L, -1);
        lua_settop(L, top);
        return false;
    }
    m_resumeStart = nowSeconds();
    ++m_depth;
    int status = lua_pcall(L, 0, 0, 0);
    --m_depth;
    if (status != LUA_OK) error = lua_tostring(L, -1) ? lua_tostring(L, -1) : "error";
    lua_settop(L, top);
    return status == LUA_OK;
}

bool ScriptEngine::callRef(int ref, std::string& error) {
    if (!m_L) { error = "not running"; return false; }
    lua_State* L = m_L;
    int top = lua_gettop(L);
    lua_rawgeti(L, LUA_REGISTRYINDEX, ref);
    m_resumeStart = nowSeconds();
    ++m_depth;
    int status = lua_pcall(L, 0, 0, 0);
    --m_depth;
    if (status != LUA_OK) error = lua_tostring(L, -1) ? lua_tostring(L, -1) : "error";
    lua_settop(L, top);
    return status == LUA_OK;
}

void ScriptEngine::runScript(SceneNode* script) {
    lua_State* L = m_L;
    std::string chunk = "=" + script->fullName();
    if (Luau::load(L, script->source, chunk.c_str()) != LUA_OK) {
        Log::error(lua_tostring(L, -1));
        lua_pop(L, 1);
        return;
    }
    // Each script gets its own globals table (falling back to the shared one),
    // with `script` pointing at itself.
    lua_newtable(L);
    lua_newtable(L);
    lua_pushglobaltable(L);
    lua_setfield(L, -2, "__index");
    lua_setmetatable(L, -2);
    LuaApi::pushInstance(L, script->id);
    lua_setfield(L, -2, "script");
    lua_setupvalue(L, -2, 1);          // becomes the chunk's _ENV

    lua_State* co = lua_newthread(L);
    int ref = luaL_ref(L, LUA_REGISTRYINDEX);
    lua_xmove(L, co, 1);
    m_started.insert(script->id);
    m_stopped.erase(script->id);
    uint64_t prev = m_current;
    m_current = script->id;
    resume(co, ref, 0);
    m_current = prev;
}

void ScriptEngine::stopScripts(SceneNode* root) {
    if (!root) return;
    std::vector<SceneNode*> stack{root};
    std::unordered_set<uint64_t> ids;
    while (!stack.empty()) {
        SceneNode* n = stack.back(); stack.pop_back();
        if (n->isScript()) ids.insert(n->id);
        for (auto& c : n->children) stack.push_back(c.get());
    }
    if (ids.empty()) return;
    if (m_debugPaused && (ids.count(m_debugScript) || ids.count(m_debugOwner))) debugForget();
    m_stopped.insert(ids.begin(), ids.end());
    forgetActions(ids);
    for (size_t i = 0; i < m_conns.size(); ++i)
        if (m_conns[i].alive && ids.count(m_conns[i].owner)) disconnect((int)i);
    for (auto it = m_waiting.begin(); it != m_waiting.end();) {
        if (ids.count(it->owner)) {
            if (m_L) luaL_unref(m_L, LUA_REGISTRYINDEX, it->ref);
            it = m_waiting.erase(it);
        } else ++it;
    }
}

void ScriptEngine::runScriptsIn(SceneNode* root) {
    if (!m_L || !root) return;
    std::vector<uint64_t> ids;
    std::vector<SceneNode*> stack{root};
    while (!stack.empty()) {
        SceneNode* n = stack.back(); stack.pop_back();
        if (n->isScript() && n->enabled && !n->isModule && !m_started.count(n->id) && wantsScript(n))
            ids.push_back(n->id);
        for (auto& c : n->children) stack.push_back(c.get());
    }
    for (uint64_t id : ids)
        if (SceneNode* s = resolve(id)) runScript(s);
}

void ScriptEngine::fireTool(SignalKind kind, uint64_t toolId) { fire(kind, toolId, nullptr); }
void ScriptEngine::fireGui(SignalKind kind, uint64_t id) { fire(kind, id, nullptr); }
void ScriptEngine::fireFocusLost(uint64_t id, bool enter) {
    fire(SignalKind::GuiFocusLost, id, [enter](lua_State* co) { lua_pushboolean(co, enter); return 1; });
}
void ScriptEngine::fireChanged(uint64_t id, const std::function<int(lua_State*)>& pushArgs) {
    fire(SignalKind::Changed, id, pushArgs);
}

void ScriptEngine::firePropertyChanged(uint64_t id, const char* property) {
    std::string name = property;
    fire(SignalKind::Changed, id, [name](lua_State* co) { lua_pushstring(co, name.c_str()); return 1; });
}

void ScriptEngine::fireAnimationEvents() {
    std::vector<Anim::Animator::Event> events;
    events.swap(m_scene->animator().events);
    for (const auto& e : events) {
        if (!m_L) return;
        SignalKind k = e.kind == Anim::Animator::Event::Stopped ? SignalKind::AnimStopped
                     : e.kind == Anim::Animator::Event::Ended   ? SignalKind::AnimEnded
                     : e.kind == Anim::Animator::Event::DidLoop ? SignalKind::AnimDidLoop : SignalKind::KeyframeReached;
        std::string name = e.name;
        fire(k, (uint64_t)e.track, [k, name](lua_State* co) {
            if (k != SignalKind::KeyframeReached) return 0;
            lua_pushstring(co, name.c_str());
            return 1;
        });
    }
}

void ScriptEngine::fireValueChanged(uint64_t id) {
    fire(SignalKind::Changed, id, [this, id](lua_State* co) {
        SceneNode* n = resolve(id);
        if (!n) { lua_pushnil(co); return 1; }
        LuaApi::pushValue(co, *n);
        return 1;
    });
}

void ScriptEngine::setScriptEnabled(SceneNode* script, bool on) {
    if (!script || !script->isScript() || script->enabled == on) return;
    script->enabled = on;
    if (!on) stopScripts(script);
    else if (m_L) runScript(script);
}

void ScriptEngine::stop() {
    // A paused coroutine must never outlive its Lua VM. Release its registry reference
    // before closing the state and reset transient stepping state; configured breakpoints
    // remain available for the next local session.
    // game:BindToClose: the game's last words (saving stats) before it closes.
    if (m_L && !m_closing) {
        m_closing = true;
        lua_getfield(m_L, LUA_REGISTRYINDEX, "GB.runClose");
        if (lua_isfunction(m_L, -1)) {
            m_resumeStart = nowSeconds();
            ++m_depth;
            if (lua_pcall(m_L, 0, 0, 0) != LUA_OK) {
                Log::warn(std::string("BindToClose: ") + (lua_tostring(m_L, -1) ? lua_tostring(m_L, -1) : "error"));
                lua_pop(m_L, 1);
            }
            --m_depth;
        } else lua_pop(m_L, 1);
        m_closing = false;
    }
    debugForget();
    m_resumeStack.clear();
    if (m_L) lua_close(m_L);
    m_L = nullptr;
    m_waiting.clear();
    m_conns.clear();
    m_stopped.clear();
    m_started.clear();
    m_playersRoot = 0;
    m_saveData = nlohmann::json::object();   // the next game reads its own file
    m_saveLoaded = false;
    m_dataMode = DataMode::Unknown;            // (replies for this game are ignored from now on)
    ++m_dataGen;
    m_dataQueue.clear();
    m_dataDone.clear();
    m_dataCache.clear();
    m_msgMode = MsgMode::Unknown;              // (MessagingService starts again too)
    m_memMode = MemMode::Unknown;              // (and MemoryStoreService)
    m_memDone.clear();
    m_msgTopics.clear(); m_msgIn.clear(); m_msgQueue.clear(); m_msgDone.clear(); m_msgSentAt.clear();
    m_msgSeen.clear();
    m_msgAfter = -1;
    m_msgPolling = false;
    m_libraryModules.clear();
    m_publishedAnims.clear();
    m_current = 0;
    m_detached.clear();
    m_gui = GuiState{};
    m_actions.clear();
    m_holders.clear();
    m_sunk.clear();
    m_mouseHeld[0] = m_mouseHeld[1] = m_mouseHeld[2] = false;
    m_testInputs.clear();
    m_testClick = false;
}

void ScriptEngine::reportError(lua_State* co) {
    const char* msg = lua_tostring(co, -1);
    std::string text = msg ? msg : "(script error with no message)";
    // "attempt to call a nil value (global 'getMouse3D')": names care about upper / lower
    // case, so say which one was meant when only that is off.
    const size_t at = text.find("(global '");
    const size_t end = at == std::string::npos ? std::string::npos : text.find("')", at);
    if (end != std::string::npos) {
        const std::string name = text.substr(at + 9, end - at - 9);
        std::string want = name;
        for (char& c : want) c = (char)std::tolower((unsigned char)c);
        std::string found;
        lua_pushglobaltable(co);
        lua_pushnil(co);
        while (lua_next(co, -2)) {
            lua_pop(co, 1);   // (the value)
            if (found.empty() && lua_type(co, -1) == LUA_TSTRING) {
                std::string k = lua_tostring(co, -1);
                std::string lk = k;
                for (char& c : lk) c = (char)std::tolower((unsigned char)c);
                if (lk == want && k != name && k.rfind("__gb_", 0) != 0) found = k;
            }
        }
        lua_pop(co, 1);
        if (!found.empty()) text += " (did you mean " + found + "? Upper / lower case matters)";
    }
    Log::error(text);
    lua_pop(co, 1);
}

void ScriptEngine::checkTimeout(lua_State* L) {
    if (m_depth > 0 && nowSeconds() - m_resumeStart > kTimeoutSeconds)
        luaL_error(L, "Script ran for more than %d seconds without waiting - "
                      "did you forget a wait() inside a loop?", (int)kTimeoutSeconds);
}

// The script a coroutine's code comes from ("Workspace.Door.Script"), for the Live Profiler.
std::string ScriptEngine::profNameOf(lua_State* co, int nargs) {
    auto it = m_profName.find(co);
    if (it != m_profName.end()) return it->second;
    std::string name;
    lua_Debug ar;
    if (lua_status(co) == LUA_OK && lua_gettop(co) > nargs) {   // a new one: the function it starts with
        lua_pushvalue(co, -(nargs + 1));
        if (lua_getinfo(co, ">S", &ar)) name = ar.source ? ar.source : "";
    } else {                                                    // one that waited: where it is now
        for (int level = 0; level < 20 && lua_getstack(co, level, &ar); ++level)
            if (lua_getinfo(co, "S", &ar) && ar.source && ar.source[0] == '=' && std::string(ar.source) != "=[C]") {
                name = ar.source;
                break;
            }
    }
    if (!name.empty() && (name[0] == '=' || name[0] == '@')) name.erase(0, 1);
    if (name.empty() || name == "[C]" || name.rfind("[string", 0) == 0) name = "(the engine's own Lua)";
    m_profName[co] = name;
    return name;
}

void ScriptEngine::resume(lua_State* co, int ref, int nargs, lua_State* from, std::string* result) {
    if (result) result->clear();
    if (!m_L) return;
    // The debugger watches every line only while there are breakpoints or a step is on;
    // otherwise the coroutine keeps just the runaway-loop check.
    if (m_debugEnabled) lua_sethook(co, &ScriptEngine::debugHook, LUA_MASKLINE | LUA_MASKCOUNT, 20000);
    else if (lua_gethook(co) == &ScriptEngine::debugHook) lua_sethook(co, timeoutHook, LUA_MASKCOUNT, 20000);
    if (m_depth == 0) m_resumeStart = nowSeconds();
    ++m_depth;
    int nres = 0;
    m_resumeStack.push_back(co);
    const bool profiling = FrameProfile::live();
    std::string profName;
    if (profiling) {
        profName = profNameOf(co, nargs);
        m_profStack.push_back({nowSeconds(), 0.0});
    }
#ifdef GB_TRACY
    // Tracy (engine developers' builds): each script's run, by name.
    std::string devName;
    if (DevProfiler::connected()) devName = profiling ? profName : profNameOf(co, nargs);
    std::optional<DevProfiler::Zone> devZone;
    if (!devName.empty()) devZone.emplace(devName.c_str(), devName.size(), __FILE__, __LINE__, "script");
#endif
    int status = lua_resume(co, from ? from : m_L, nargs, &nres);
#ifdef GB_TRACY
    devZone.reset();
#endif
    if (profiling && !m_profStack.empty()) {
        const ProfRun run = m_profStack.back();
        m_profStack.pop_back();
        const double took = nowSeconds() - run.start;
        FrameProfile::addScript(profName, std::max(0.0, took - run.inner) * 1000.0);
        if (!m_profStack.empty()) m_profStack.back().inner += took;
    }
    if (status != LUA_YIELD) m_profName.erase(co);
    m_resumeStack.pop_back();
    --m_depth;
    if (status != LUA_YIELD && co == m_debugStepThread) {   // finished while stepping: nothing left to step
        m_debugMode = 0;
        m_debugStepThread = nullptr;
        debugRefresh();
    }

    if (status == LUA_YIELD) {
        // A line-hook yield belongs to the debugger, not wait()/delay(). Keep the registry
        // reference alive so the exact coroutine can resume from the paused instruction.
        if (m_debugPaused && m_debugThread == co) {
            m_debugRef = ref;
            return;
        }
        // Parked by Signal:Wait()? Then the connection owns the thread now.
        for (auto& c : m_conns) {
            if (c.alive && c.waiter == co && c.threadRef == LUA_NOREF) {
                c.threadRef = ref;
                lua_pop(co, nres);
                return;
            }
        }
        double t = (nres > 0 && lua_isnumber(co, -1)) ? lua_tonumber(co, -1) : 0.0;
        lua_pop(co, nres);
        schedule(co, ref, std::max(t, 0.0), -1);
        return;
    }
    if (status != LUA_OK) reportError(co);
    else if (result && nres > 0 && lua_type(co, -nres) == LUA_TSTRING) *result = lua_tostring(co, -nres);
    luaL_unref(m_L, LUA_REGISTRYINDEX, ref);
}

void ScriptEngine::debugSetBreakpoint(uint64_t scriptId, int line, bool enabled) {
    if (!scriptId || line < 1) return;
    const auto key = std::make_pair(scriptId, line);
    if (enabled) m_debugBreakpoints.insert(key); else m_debugBreakpoints.erase(key);
    debugRefresh();
}

void ScriptEngine::debugClearBreakpoints() {
    m_debugBreakpoints.clear();
    debugRefresh();
}

void ScriptEngine::debugRefresh() {
    m_debugEnabled = !m_debugBreakpoints.empty() || m_debugMode != 0;
}

void ScriptEngine::debugForget() {
    // Drops the paused coroutine (its script was stopped, or the VM is closing).
    if (m_debugPaused && m_L && m_debugRef != LUA_NOREF) luaL_unref(m_L, LUA_REGISTRYINDEX, m_debugRef);
    m_debugPaused = false; m_debugThread = nullptr; m_debugRef = LUA_NOREF;
    m_debugLine = 0; m_debugScript = 0; m_debugOwner = 0; m_debugSource.clear();
    m_debugMode = 0; m_debugStepThread = nullptr; m_debugStepDepth = 0;
    debugRefresh();
}

int ScriptEngine::debugStackDepth(lua_State* L) const {
    int depth = 0;
    lua_Debug frame{};
    while (lua_getstack(L, depth, &frame)) ++depth;
    return depth;
}

bool ScriptEngine::debugShouldPause(lua_State* L, lua_Debug* ar) {
    // Only pause a coroutine the engine itself resumed: its yield comes straight back to
    // resume(), which keeps it. (A coroutine the script resumes with coroutine.resume would
    // hand the yield to the script instead.)
    if (!m_debugEnabled || m_debugPaused || !ar || m_resumeStack.empty() || m_resumeStack.back() != L) return false;
    if (!lua_getinfo(L, "Sl", ar) || ar->currentline < 1) return false;
    const int line = ar->currentline;

    bool stepHit = false;
    if (m_debugMode != 0 && L == m_debugStepThread) {
        const int depth = debugStackDepth(L);
        stepHit = m_debugMode == 1 ||                                // into: the very next line
                  (m_debugMode == 2 && depth <= m_debugStepDepth) || // over: not inside a call it makes
                  (m_debugMode == 3 && depth < m_debugStepDepth);    // out: back in the caller
    }
    // Most lines have no breakpoint: check the line number before looking at names.
    bool lineHasBreakpoint = false;
    for (const auto& bp : m_debugBreakpoints) if (bp.second == line) { lineHasBreakpoint = true; break; }
    if (!lineHasBreakpoint && !stepHit) return false;

    std::string source = ar->source ? ar->source : "";
    if (!source.empty() && (source.front() == '=' || source.front() == '@')) source.erase(source.begin());
    uint64_t scriptId = 0;
    if (m_scene) {
        // Breakpoints belong to a script; its code runs under the script's full name. Two
        // scripts with the same name: the one running right now wins.
        for (const auto& bp : m_debugBreakpoints) {
            if (bp.second != line) continue;
            SceneNode* n = m_scene->findById(bp.first);
            if (!n || !n->isScript() || n->fullName() != source) continue;
            if (!scriptId || bp.first == m_current) scriptId = bp.first;
        }
        if (!scriptId && stepHit)
            m_scene->forEach([&](SceneNode* n) {
                if (!scriptId && n && n->isScript() && n->fullName() == source) scriptId = n->id;
            });
    }
    const bool breakpointHit = lineHasBreakpoint && scriptId && m_debugBreakpoints.count({scriptId, line});
    if (!breakpointHit && !stepHit) return false;
    if (!lua_isyieldable(L)) {
        // Called from inside the engine (a table.sort comparison, a metamethod...): Lua
        // can't pause there, so say so once and keep going.
        const std::string where = source + ":" + std::to_string(line);
        if (where != m_debugCantPause) {
            m_debugCantPause = where;
            Log::warn("Lua Debugger: can't pause at " + where + " (that code was called from inside the engine, "
                      "like a table.sort comparison). It keeps running.");
        }
        return false;
    }

    m_debugPaused = true;
    m_debugThread = L;
    m_debugLine = line;
    m_debugScript = scriptId;
    m_debugOwner = m_current;
    m_debugSource = source;
    m_debugReason = breakpointHit ? "breakpoint" : "step";
    m_debugMode = 0;
    m_debugStepThread = nullptr;
    ++m_debugPauses;
    debugRefresh();
    return true;
}

void ScriptEngine::debugHook(lua_State* L, lua_Debug* ar) {
    // Keep non-trivial C++ temporaries out of the Lua yield/longjmp frame. The helper
    // finishes and destroys its strings before lua_yield unwinds back to lua_resume.
    auto** slot = static_cast<ScriptEngine**>(lua_getextraspace(L));
    ScriptEngine* engine = slot ? *slot : nullptr;
    if (!engine || !ar) return;
    // Preserve the existing per-resume instruction budget while adding line events.
    if (ar->event == LUA_HOOKCOUNT) { engine->checkTimeout(L); return; }
    if (ar->event == LUA_HOOKLINE && engine->debugShouldPause(L, ar)) lua_yield(L, 0);
}

void ScriptEngine::debugResume(int mode) {
    if (!m_debugPaused || !m_debugThread || m_debugRef == LUA_NOREF || !m_L) return;
    lua_State* co = m_debugThread;
    const int ref = m_debugRef;
    const uint64_t owner = m_debugOwner;
    m_debugPaused = false; m_debugThread = nullptr; m_debugRef = LUA_NOREF;
    m_debugMode = mode;
    m_debugStepThread = mode ? co : nullptr;
    m_debugStepDepth = mode ? debugStackDepth(co) : 0;
    debugRefresh();
    // (Lua doesn't call the line hook again for the line it paused on, so Continue
    // simply carries on; the next time that line runs it pauses again.)
    const uint64_t was = m_current;
    m_current = owner;
    resume(co, ref, 0, m_L);
    m_current = was;
}

std::vector<std::string> ScriptEngine::debugCallStack() {
    std::vector<std::string> out;
    if (!m_debugPaused || !m_debugThread) return out;
    for (int level = 0; level < 64; ++level) {
        lua_Debug ar{};
        if (!lua_getstack(m_debugThread, level, &ar)) break;
        lua_getinfo(m_debugThread, "nSl", &ar);
        std::string source = ar.source ? ar.source : "[unknown source]";
        if (!source.empty() && (source.front() == '=' || source.front() == '@')) source.erase(source.begin());
        if (ar.what && std::string(ar.what) == "C") { out.push_back("[engine function]"); continue; }
        std::string name = ar.name ? ar.name : level == debugStackDepth(m_debugThread) - 1 ? "(script body)" : "(function)";
        out.push_back(name + "  -  " + source + ":" + std::to_string(ar.currentline));
    }
    return out;
}

std::vector<std::string> ScriptEngine::debugLocals() {
    std::vector<std::string> out;
    if (!m_debugPaused || !m_debugThread) return out;
    lua_State* L = m_debugThread;
    const int top = lua_gettop(L);
    lua_Debug ar{};
    if (!lua_getstack(L, 0, &ar)) return out;
    for (int i = 1; i <= 200 && out.size() < 128; ++i) {
        const char* name = lua_getlocal(L, &ar, i);
        if (!name) break;
        if (name[0] == '(') { lua_pop(L, 1); continue; }   // Lua's own helpers, like "(for state)"
        std::string value;
        switch (lua_type(L, -1)) {
            case LUA_TNIL: value = "nil"; break;
            case LUA_TBOOLEAN: value = lua_toboolean(L, -1) ? "true" : "false"; break;
            case LUA_TNUMBER: {
                // lua_tostring would turn the number on the stack into a string; copy it first.
                lua_pushvalue(L, -1);
                value = lua_tostring(L, -1);
                lua_pop(L, 1);
                break;
            }
            case LUA_TSTRING: {
                size_t n = 0;
                const char* s = lua_tolstring(L, -1, &n);
                value = "\"" + std::string(s ? s : "", std::min<size_t>(n, 160)) + (n > 160 ? "...\"" : "\"");
                break;
            }
            case LUA_TTABLE: value = "table"; break;
            case LUA_TFUNCTION: value = "function"; break;
            case LUA_TUSERDATA: value = "userdata"; break;
            case LUA_TTHREAD: value = "thread"; break;
            case LUA_TLIGHTUSERDATA: value = "light userdata"; break;
            default: value = "unknown"; break;
        }
        out.push_back(std::string(name) + " = " + value);
        lua_pop(L, 1);
    }
    lua_settop(L, top);
    return out;
}

void ScriptEngine::schedule(lua_State* co, int ref, double delay, int startArgs) {
    if (m_stopped.count(m_current)) {   // its script was stopped while it ran
        if (m_L) luaL_unref(m_L, LUA_REGISTRYINDEX, ref);
        return;
    }
    m_waiting.push_back({ref, co, m_time + delay, m_time, startArgs, m_current});
}

void ScriptEngine::update(float dt) {
    if (!m_L) return;
    m_time += dt;
    msgStep();   // MessagingService: messages from the game's other servers
    if (m_runMode != RunMode::Client) ServerMemory::step(m_L, m_time);   // low on memory? tell the game's scripts

    // Keyboard and controller buttons: bound actions (ContextActionService) first, then
    // UserInputService.InputBegan / InputEnded.
    if (!ImGui::GetIO().WantTextInput) {
        for (const auto& k : keyTable()) {
            const bool began = ImGui::IsKeyPressed(k.key, false);
            const bool ended = ImGui::IsKeyReleased(k.key);
            if (began) input(k.name, k.name, k.type, "Begin", glm::vec2(0.0f));
            if (ended) input(k.name, k.name, k.type, "End", glm::vec2(0.0f));
        }
    }
    updateActions();   // (tests' pretend input, and keys let go while typing)

    // UserInputService.GamepadEnabled: is a controller plugged in?
    if (const bool pad = Pad::connected(); pad != m_padSeen) {
        m_padSeen = pad;
        lua_getglobal(m_L, "UserInputService");
        if (lua_istable(m_L, -1)) { lua_pushboolean(m_L, pad); lua_setfield(m_L, -2, "GamepadEnabled"); }
        lua_pop(m_L, 1);
    }
    // VRService.VREnabled (and UserInputService.VREnabled): playing in a headset?
    if (m_vr.on != m_vrSeen) {
        m_vrSeen = m_vr.on;
        for (const char* service : {"VRService", "UserInputService"}) {
            lua_getglobal(m_L, service);
            if (lua_istable(m_L, -1)) { lua_pushboolean(m_L, m_vr.on); lua_setfield(m_L, -2, "VREnabled"); }
            lua_pop(m_L, 1);
        }
    }

    // Wake threads whose wait() is over.
    std::vector<Waiting> ready;
    for (auto it = m_waiting.begin(); it != m_waiting.end();) {
        if (it->wakeAt <= m_time) { ready.push_back(*it); it = m_waiting.erase(it); }
        else ++it;
    }
    for (auto& w : ready) {
        if (!m_L) return;
        if (m_stopped.count(w.owner)) { luaL_unref(m_L, LUA_REGISTRYINDEX, w.ref); continue; }
        m_current = w.owner;
        if (w.startArgs >= 0) {
            resume(w.co, w.ref, w.startArgs);
        } else {
            lua_pushnumber(w.co, m_time - w.since);
            resume(w.co, w.ref, 1);
        }
    }
    m_current = 0;

    // Characters that arrived (the game started, someone joined): CharacterAdded.
    if (!m_charsAdded.empty()) {
        const std::vector<uint64_t> added = std::move(m_charsAdded);
        m_charsAdded.clear();
        for (uint64_t id : added) {
            if (!m_L) return;
            if (m_scene->findById(id)) fireCharacter(true, id);
        }
    }

    // Humanoid.HealthChanged: health changes in many places (damage, falling, scripts,
    // people who joined), so look at the ones scripts listen to once a frame.
    {
        const std::set<uint64_t> ids = listeners(SignalKind::HealthChanged);
        for (auto it = m_healthSeen.begin(); it != m_healthSeen.end();)
            it = ids.count(it->first) ? std::next(it) : m_healthSeen.erase(it);
        for (uint64_t id : ids) {
            const Humanoid* h = m_scene->humanoidOf(id);
            if (!h) continue;
            auto [it, fresh] = m_healthSeen.try_emplace(id, h->health);
            if (fresh || it->second == h->health) continue;
            it->second = h->health;
            const float hp = h->health;
            fire(SignalKind::HealthChanged, id, [hp](lua_State* co) { lua_pushnumber(co, hp); return 1; });
            if (!m_L) return;
        }
    }

    fire(SignalKind::Heartbeat, 0, [dt](lua_State* co) { lua_pushnumber(co, dt); return 1; });

    if (m_gui.messageTime > 0.0f) {
        m_gui.messageTime -= dt;
        if (m_gui.messageTime <= 0.0f) m_gui.message.clear();
    }
}

bool ScriptEngine::historyOn() const { return m_history && ScriptHistory::recording(); }

void ScriptEngine::fire(SignalKind kind, uint64_t id, const std::function<int(lua_State*)>& pushArgs) {
    if (!m_L) return;
    const bool history = historyOn() && kind != SignalKind::Heartbeat;   // (every frame: too much)
    size_t n = m_conns.size();   // connections made while firing wait for next time
    for (size_t i = 0; i < n; ++i) {
        if (!m_L) return;
        Connection& c = m_conns[i];
        if (!c.alive || c.kind != kind || c.id != id) continue;
        if (m_joinerEvent && c.owner)
            if (SceneNode* s = resolve(c.owner); s && s->isLocal) continue;
        if (history) {
            ScriptHistory::Entry e;
            e.kind = ScriptHistory::Entry::Event;
            e.time = m_time;
            e.object = id;
            if (SceneNode* o = id ? resolve(id) : nullptr) e.objectName = o->fullName();
            e.script = c.owner;
            if (SceneNode* s = c.owner ? resolve(c.owner) : nullptr) e.scriptName = s->fullName();
            e.what = ScriptHistory::signalName(kind);
            ScriptHistory::add(std::move(e));
        }
        uint64_t prev = m_current;
        m_current = c.owner;
        struct Restore { uint64_t& cur; uint64_t val; ~Restore() { cur = val; } } restore{m_current, prev};

        if (c.waiter) {
            // A thread parked in :Wait() — wake it with the event's arguments.
            if (c.threadRef == LUA_NOREF) continue;
            lua_State* co = c.waiter;
            int ref = c.threadRef;
            c.alive = false;
            int nargs = pushArgs ? pushArgs(co) : 0;
            resume(co, ref, nargs);
            continue;
        }

        lua_State* co = lua_newthread(m_L);
        int ref = luaL_ref(m_L, LUA_REGISTRYINDEX);
        lua_rawgeti(co, LUA_REGISTRYINDEX, c.fnRef);
        if (c.once) disconnect((int)i);
        int nargs = pushArgs ? pushArgs(co) : 0;
        resume(co, ref, nargs);
    }
}

void ScriptEngine::fireTouchEnded(uint64_t partId, uint64_t otherId) {
    fire(SignalKind::TouchEnded, partId, [otherId](lua_State* co) {
        LuaApi::pushInstance(co, otherId);
        return 1;
    });
}

void ScriptEngine::fireTouched(uint64_t partId, uint64_t otherId) {
    fire(SignalKind::Touched, partId, [otherId](lua_State* co) {
        LuaApi::pushInstance(co, otherId);
        return 1;
    });
}

// (Our own mouse button is pointerDown, in ScriptActions.cpp: this is only part.Clicked.)
void ScriptEngine::fireClicked(uint64_t partId) {
    if (partId) fire(SignalKind::Clicked, partId, nullptr);
}

void ScriptEngine::fireDied(uint64_t rootId) { fire(SignalKind::Died, rootId, nullptr); }

void ScriptEngine::fireMoveToFinished(uint64_t rootId, bool reached) {
    fire(SignalKind::MoveToFinished, rootId, [reached](lua_State* co) { lua_pushboolean(co, reached); return 1; });
}

void ScriptEngine::fireAttributeChanged(uint64_t id, const std::string& name) {
    fire(SignalKind::AttributeChanged, id, [name](lua_State* co) { lua_pushstring(co, name.c_str()); return 1; });
}

void ScriptEngine::fireTag(bool added, uint64_t id, const std::string& tag) {
    fire(added ? SignalKind::TagAdded : SignalKind::TagRemoved, 0, [id, tag](lua_State* co) {
        LuaApi::pushInstance(co, id);
        lua_pushstring(co, tag.c_str());
        return 2;
    });
}

// ---------------------------------------------------------------------------
// Players (for leaderstats): each one has an object outside the world.
// ---------------------------------------------------------------------------

std::filesystem::path ScriptEngine::saveFile() const {
    // One file per game: its published ID if it has one, else its title.
    const GameInfo& info = m_scene->info();
    std::string key = !info.publishedId.empty() ? info.publishedId : info.title.empty() ? "Untitled" : info.title;
    for (char& c : key)
        if (!std::isalnum((unsigned char)c) && c != '-' && c != '_') c = '_';
    return Account::folder() / "savedata" / (key + ".json");
}

const nlohmann::json& ScriptEngine::saveData() {
    if (!m_saveLoaded) {
        m_saveLoaded = true;
        std::ifstream f(saveFile());
        std::stringstream ss;
        ss << f.rdbuf();
        m_saveData = nlohmann::json::parse(ss.str(), nullptr, false);
        if (!m_saveData.is_object()) m_saveData = nlohmann::json::object();
    }
    return m_saveData;
}

void ScriptEngine::setSaveData(const std::string& store, const std::string& key, const nlohmann::json& value) {
    saveData();
    if (value.is_null()) { if (m_saveData.contains(store)) m_saveData[store].erase(key); }
    else m_saveData[store][key] = value;
    std::error_code ec;
    std::filesystem::create_directories(saveFile().parent_path(), ec);
    std::string tmp = saveFile().string() + ".tmp";
    { std::ofstream f(tmp, std::ios::trunc); f << m_saveData.dump(1); }
    std::filesystem::rename(tmp, saveFile(), ec);
}

// --- DataStores on the Guts&Bolts server ------------------------------------

namespace {
constexpr double kDataFresh = 5.0;   // like Roblox: GetAsync can answer from what it saw in the last few seconds
}

void ScriptEngine::dataDecide() {
    if (m_dataMode != DataMode::Unknown) return;
    std::string game = m_dataGame.empty() ? m_scene->info().publishedId : m_dataGame;
    if (!m_onlineData || game.empty() || game.rfind("local:", 0) == 0 || !Online::online()) { m_dataMode = DataMode::Local; return; }
    m_dataGame = game;
    m_dataMode = DataMode::Asking;
    std::weak_ptr<bool> alive = m_alive;
    const int gen = m_dataGen;
    Online::request("data.can", {{"game", game}}, [this, alive, gen](const nlohmann::json& r) {
        if (alive.expired() || gen != m_dataGen) return;
        m_dataMode = r.value("ok", false) && r.value("save", false) ? DataMode::Online : DataMode::Local;
        if (m_dataMode == DataMode::Local) Log::info("DataStores: saving on this computer (only the game's own servers save online).");
        std::vector<DataJob> jobs = std::move(m_dataQueue);
        m_dataQueue.clear();
        for (const DataJob& j : jobs) dataRun(j);
    });
}

void ScriptEngine::dataRun(const DataJob& job) {
    const std::string ck = job.store + "\n" + job.key;
    if (m_dataMode == DataMode::Unknown || m_dataMode == DataMode::Asking) { m_dataQueue.push_back(job); return; }
    if (m_dataMode == DataMode::Local) {
        if (job.kind == "set") { setSaveData(job.store, job.key, job.value); return; }
        if (job.kind == "sorted") { m_dataDone[job.ticket] = sortedLocal(saveData(), job.store, job.value); return; }
        const nlohmann::json& all = saveData();
        nlohmann::json v = all.contains(job.store) && all[job.store].contains(job.key) ? all[job.store][job.key] : nlohmann::json();
        if (job.kind == "inc") {
            v = (v.is_number() ? v.get<double>() : 0.0) + job.delta;
            if (std::floor(v.get<double>()) == v.get<double>() && std::abs(v.get<double>()) < 9e15) v = (long long)v.get<double>();
            setSaveData(job.store, job.key, v);
        }
        m_dataDone[job.ticket] = v;
        return;
    }
    std::weak_ptr<bool> alive = m_alive;
    const int gen = m_dataGen, ticket = job.ticket;
    auto ours = [this, alive, gen] { return !alive.expired() && gen == m_dataGen; };
    nlohmann::json args = {{"game", m_dataGame}, {"store", job.store}, {"key", job.key}};
    if (job.ordered) args["ordered"] = true;   // (the server shows ordered stores as leaderboards)
    if (job.kind == "sorted") {
        args.erase("key");
        for (auto& [k, v] : job.value.items()) args[k] = v;
        Online::request("data.sorted", args, [this, ours, ticket](const nlohmann::json& r) {
            if (!ours()) return;
            if (!r.value("ok", false)) Log::error("OrderedDataStore GetSortedAsync: " + r.value("error", std::string("no answer")));
            nlohmann::json list = r.contains("entries") && r["entries"].is_array() ? r["entries"] : nlohmann::json::array();
            m_dataDone[ticket] = list;
        });
        return;
    }
    if (job.kind == "set") {
        DataCached& c = m_dataCache[ck];
        c.value = job.value; c.at = nowSeconds(); ++c.writing;
        args["value"] = job.value;
        Online::request("data.set", args, [this, ours, ck](const nlohmann::json& r) {
            if (!ours()) return;
            if (auto it = m_dataCache.find(ck); it != m_dataCache.end() && it->second.writing > 0) --it->second.writing;
            if (!r.value("ok", false)) Log::error("DataStore SetAsync: " + r.value("error", std::string("couldn't save")));
        });
        return;
    }
    if (job.kind == "get") {
        if (auto it = m_dataCache.find(ck); it != m_dataCache.end() && (it->second.writing > 0 || nowSeconds() - it->second.at < kDataFresh)) {
            m_dataDone[ticket] = it->second.value;
            return;
        }
        Online::request("data.get", args, [this, ours, ck, ticket](const nlohmann::json& r) {
            if (!ours()) return;
            if (!r.value("ok", false)) Log::error("DataStore GetAsync: " + r.value("error", std::string("no answer")));
            nlohmann::json v = r.value("value", nlohmann::json());
            DataCached& c = m_dataCache[ck];
            if (c.writing == 0) { c.value = v; c.at = nowSeconds(); }
            else v = c.value;   // our own newer write wins
            m_dataDone[ticket] = v;
        });
        return;
    }
    // "inc": the server adds in one step (two servers adding at once both count).
    if (std::floor(job.delta) == job.delta && std::abs(job.delta) < 9e15) args["delta"] = (long long)job.delta;   // (whole numbers stay whole)
    else args["delta"] = job.delta;
    Online::request("data.increment", args, [this, ours, ck, ticket](const nlohmann::json& r) {
        if (!ours()) return;
        if (!r.value("ok", false)) Log::error("DataStore IncrementAsync: " + r.value("error", std::string("no answer")));
        nlohmann::json v = r.value("value", nlohmann::json());
        if (!v.is_null()) { DataCached& c = m_dataCache[ck]; c.value = v; c.at = nowSeconds(); }
        m_dataDone[ticket] = v;
    });
}

// GetSortedAsync on this computer's save file: the numbers in one store, sorted, a page of them.
nlohmann::json ScriptEngine::sortedLocal(const nlohmann::json& all, const std::string& store, const nlohmann::json& q) {
    std::vector<std::pair<std::string, double>> rows;
    if (all.is_object() && all.contains(store) && all[store].is_object())
        for (auto& [k, v] : all[store].items()) {
            if (!v.is_number()) continue;
            const double x = v.get<double>();
            if (q.contains("min") && q["min"].is_number() && x < q["min"].get<double>()) continue;
            if (q.contains("max") && q["max"].is_number() && x > q["max"].get<double>()) continue;
            rows.emplace_back(k, x);
        }
    const bool up = q.value("ascending", false);
    std::sort(rows.begin(), rows.end(), [up](const auto& a, const auto& b) {
        if (a.second != b.second) return up ? a.second < b.second : a.second > b.second;
        return a.first < b.first;
    });
    const size_t offset = (size_t)std::max(0, q.value("offset", 0)), limit = (size_t)std::max(1, q.value("limit", 50));
    nlohmann::json out = nlohmann::json::array();
    for (size_t i = offset; i < rows.size() && out.size() < limit; ++i)
        out.push_back({{"key", rows[i].first}, {"value", all[store][rows[i].first]}});
    return out;
}

int ScriptEngine::publishedAnimationTrack(const std::string& assetId, uint64_t rig, uint64_t animation, const std::string& name) {
    const std::string label = "AnimationId gb:" + assetId;
    auto it = m_publishedAnims.find(assetId);
    const bool fresh = it == m_publishedAnims.end();   // (a first try that fails says so itself)
    if (fresh) {
        m_publishedAnims[assetId] = PublishedAnim{};
        std::weak_ptr<bool> alive = m_alive;
        const int gen = m_dataGen;
        // (Runs at once when it's already on this computer, else when the download ends.)
        auto got = [this, alive, gen, assetId, label](bool ok, const std::filesystem::path& file, const nlohmann::json& info) {
            if (alive.expired() || gen != m_dataGen) return;
            PublishedAnim& p = m_publishedAnims[assetId];
            Anim::Clip clip;
            if (ok) {
                std::ifstream in(file, std::ios::binary);
                std::stringstream ss; ss << in.rdbuf();
                if (!Anim::parseFile(ss.str(), clip)) { ok = false; p.error = label + " isn't an animation"; }
            } else {
                p.error = label + ": " + info.value("error", std::string("the download failed"));
            }
            p.state = ok ? 1 : 2;
            if (!ok) {
                Log::warn(p.error + " (the animation won't play)");
            } else {
                p.clipText = Anim::dump(clip);
                // Tracks loaded while it was on its way get their keyframes now.
                for (int id : p.waiting)
                    if (Anim::Animator::Track* t = m_scene->animator().track(id)) {
                        t->clip = clip;
                        t->looped = clip.loop;
                        t->priority = clip.priority;
                    }
            }
            p.waiting.clear();
        };
        if (!Paths::downloaded(assetId).empty()) {
            Online::download(assetId, got);
        } else if (!Online::online()) {
            got(false, {}, nlohmann::json{{"error", "not connected to Guts&Bolts, so the animation can't be fetched"}});
        } else {
            Online::download(assetId, got);
        }
        it = m_publishedAnims.find(assetId);
    }
    PublishedAnim& p = it->second;
    Anim::Animator& animator = m_scene->animator();
    const int track = animator.loadClip(rig, name, p.state == 1 ? Anim::parse(p.clipText) : Anim::Clip{});
    if (Anim::Animator::Track* t = animator.track(track)) t->animation = animation;
    if (p.state == 0) p.waiting.push_back(track);
    else if (p.state == 2 && !fresh) Log::warn(p.error + " (the animation won't play)");
    return track;
}

int ScriptEngine::libraryModule(const std::string& assetId, uint64_t& module, std::string& error) {
    auto it = m_libraryModules.find(assetId);
    if (it != m_libraryModules.end()) {
        if (it->second.state == 1 && !resolve(it->second.module)) {   // it was destroyed: get a fresh copy
            m_libraryModules.erase(it);
        } else {
            module = it->second.module;
            error = it->second.error;
            return it->second.state;
        }
    }
    if (!Online::online()) { error = "require(" + assetId + "): not connected to Guts&Bolts, so the Library can't be reached"; return 2; }
    m_libraryModules[assetId] = LibraryModule{};
    std::weak_ptr<bool> alive = m_alive;
    const int gen = m_dataGen;
    auto ours = [this, alive, gen] { return !alive.expired() && gen == m_dataGen; };
    auto fail = [this, assetId](const std::string& why) {
        LibraryModule& l = m_libraryModules[assetId];
        l.state = 2;
        l.error = "require(" + assetId + "): " + why;
    };
    // Only models (anyone's public ones, or your own): not games, plugins and the rest.
    Online::request("asset.info", {{"id", assetId}}, [this, ours, fail, assetId](const nlohmann::json& r) {
        if (!ours()) return;
        if (!r.value("ok", false)) { fail(r.value("error", std::string("couldn't look that up"))); return; }
        const nlohmann::json a = r.value("asset", nlohmann::json::object());
        if (a.value("kind", std::string()) != "model") { fail("that isn't a model from the Library"); return; }
        const std::string name = a.value("name", std::string("Model"));
        Online::download(assetId, [this, ours, fail, assetId, name](bool ok, const std::filesystem::path& f, const nlohmann::json& info) {
            if (!ours()) return;
            if (!ok) { fail(info.value("error", std::string("the download failed"))); return; }
            std::ifstream in(f, std::ios::binary);
            std::stringstream ss; ss << in.rdbuf();
            nlohmann::json model = nlohmann::json::parse(ss.str(), nullptr, false);
            if (!model.is_object() || !model.contains("nodes") || !model["nodes"].is_array()) { fail("that model looks broken"); return; }
            // A fresh copy with Parent = nil (scripts can move it into the game if they like).
            auto root = std::make_unique<SceneNode>(name, NodeKind::Model);
            for (const nlohmann::json& nj : model["nodes"])
                if (auto n = Serializer::nodeFromString(nj.dump(), true)) root->addChild(std::move(n));
            SceneNode* main = nullptr;
            int modules = 0;
            SceneNode* only = nullptr;
            std::vector<SceneNode*> stack{root.get()};
            while (!stack.empty()) {
                SceneNode* n = stack.back(); stack.pop_back();
                if (n->isScript() && n->isModule) {
                    ++modules; only = n;
                    if (!main && n->name == "MainModule") main = n;
                }
                for (auto& c : n->children) stack.push_back(c.get());
            }
            if (!main && modules == 1) main = only;
            if (!main) { fail("that model has no ModuleScript named MainModule"); return; }
            LibraryModule& l = m_libraryModules[assetId];
            l.state = 1;
            l.module = main->id;
            adopt(std::move(root));
            Log::system("Loaded " + name + " (" + assetId + ") from the Library");
        }, true);
    });
    return 0;
}

int ScriptEngine::dataStart(const std::string& kind, const std::string& store, const std::string& key, double delta, bool ordered) {
    dataDecide();
    DataJob j;
    j.ticket = m_dataNext++;
    j.kind = kind; j.store = store; j.key = key; j.delta = delta; j.ordered = ordered;
    dataRun(j);
    return j.ticket;
}

int ScriptEngine::dataSorted(const std::string& store, const nlohmann::json& query) {
    dataDecide();
    DataJob j;
    j.ticket = m_dataNext++;
    j.kind = "sorted"; j.store = store; j.key = "*"; j.value = query; j.ordered = true;
    dataRun(j);
    return j.ticket;
}

bool ScriptEngine::dataDone(int ticket, nlohmann::json& value) {
    auto it = m_dataDone.find(ticket);
    if (it == m_dataDone.end()) return false;
    value = std::move(it->second);
    m_dataDone.erase(it);
    return true;
}

void ScriptEngine::dataSet(const std::string& store, const std::string& key, const nlohmann::json& value, bool ordered) {
    dataDecide();
    DataJob j;
    j.kind = "set"; j.store = store; j.key = key; j.value = value; j.ordered = ordered;
    dataRun(j);
}

// --- MemoryStoreService ----------------------------------------------------
//
// Online: the Guts&Bolts server keeps each published game's MemoryStores for all its running
// servers (mem.*). Otherwise one MemoryStore per game in this program.

nlohmann::json ScriptEngine::memLocal(const std::string& op, const nlohmann::json& args, int players) {
    static std::map<std::string, MemoryStore> stores;   // game -> its data, shared by every engine here
    const std::string game = saveFile().stem().string();
    MemoryStore& store = stores[game];
    store.setPlayers(players);
    using namespace std::chrono;
    nlohmann::json r = store.run(op, args, duration<double>(steady_clock::now().time_since_epoch()).count());
    if (store.empty()) stores.erase(game);
    return r;
}

int ScriptEngine::memStart(const std::string& op, nlohmann::json args, int players) {
    const int ticket = m_memNext++;
    const std::string game = m_dataGame.empty() ? m_scene->info().publishedId : m_dataGame;
    if (m_memMode == MemMode::Unknown &&
        (!m_onlineData || game.empty() || game.rfind("local:", 0) == 0 || !Online::online()))
        m_memMode = MemMode::Local;
    if (m_memMode == MemMode::Local) {
        m_memDone[ticket] = memLocal(op, args, players);
        return ticket;
    }
    args["game"] = game;
    std::weak_ptr<bool> alive = m_alive;
    const int gen = m_dataGen;
    Online::request(op, args, [this, alive, gen, ticket, op, args, players](const nlohmann::json& r) {
        if (alive.expired() || gen != m_dataGen) return;
        if (!r.value("ok", false) && r.value("local", false)) {
            // Not one of the game's online servers (playing it alone...): this program, then.
            if (m_memMode != MemMode::Local) Log::info("MemoryStoreService: not a server of the online game, so its data stays on this computer");
            m_memMode = MemMode::Local;
            m_memDone[ticket] = memLocal(op, args, players);
            return;
        }
        if (r.value("ok", false)) m_memMode = MemMode::Online;
        m_memDone[ticket] = r.is_object() ? r : nlohmann::json{{"ok", false}, {"error", "no answer"}};
    });
    return ticket;
}

bool ScriptEngine::memDone(int ticket, nlohmann::json& reply) {
    auto it = m_memDone.find(ticket);
    if (it == m_memDone.end()) return false;
    reply = std::move(it->second);
    m_memDone.erase(it);
    return true;
}

// --- HttpService web requests -------------------------------------------------
//
// Always through the Guts&Bolts server's http.request (worker/server.js): it checks the site is
// on its list and the game allows web requests, and puts in the game's secrets itself.

int ScriptEngine::httpStart(nlohmann::json req) {
    const int ticket = m_httpNext++;
    const std::string game = onlineGameId();
    if (game.empty() || game.rfind("local:", 0) == 0) {
        m_httpDone[ticket] = {{"ok", false}, {"error", "web requests need a published game. Publish it, then turn on "
                                                       "\"Web requests\" in the game's Settings on the website."}};
        return ticket;
    }
    if (!Online::online()) {
        m_httpDone[ticket] = {{"ok", false}, {"error", "you need to be connected to Guts&Bolts to make web requests"}};
        return ticket;
    }
    nlohmann::json args = {{"game", game}, {"url", req.value("url", std::string())}, {"method", req.value("method", std::string("GET"))},
                           {"headers", req.contains("headers") && req["headers"].is_object() ? req["headers"] : nlohmann::json::object()}};
    if (req.contains("body") && req["body"].is_string()) args["body"] = req["body"];
    std::weak_ptr<bool> alive = m_alive;
    const int gen = m_dataGen;
    Online::request("http.request", args, [this, alive, gen, ticket](const nlohmann::json& r) {
        if (alive.expired() || gen != m_dataGen) return;
        m_httpDone[ticket] = r.is_object() ? r : nlohmann::json{{"ok", false}, {"error", "no answer"}};
    }, 30);
    return ticket;
}

bool ScriptEngine::httpDone(int ticket, nlohmann::json& reply) {
    auto it = m_httpDone.find(ticket);
    if (it == m_httpDone.end()) return false;
    reply = std::move(it->second);
    m_httpDone.erase(it);
    return true;
}

// --- Chat ---------------------------------------------------------------------

void ScriptEngine::fireChatted(const std::string& playerName, const std::string& text) {
    if (!m_L || text.empty()) return;
    lua_getglobal(m_L, "__gb_chatted");
    if (!lua_isfunction(m_L, -1)) { lua_pop(m_L, 1); return; }
    lua_pushstring(m_L, playerName.c_str());
    lua_pushstring(m_L, text.c_str());
    if (lua_pcall(m_L, 2, 0, 0) != LUA_OK) {
        Log::warn(std::string("PlayerChatted: ") + (lua_tostring(m_L, -1) ? lua_tostring(m_L, -1) : "error"));
        lua_pop(m_L, 1);
    }
}

bool ScriptEngine::isChatCommand(const std::string& text) {
    if (!m_L || text.empty() || text[0] != '/') return false;
    lua_getglobal(m_L, "__gb_isChatCommand");
    if (!lua_isfunction(m_L, -1)) { lua_pop(m_L, 1); return false; }
    lua_pushstring(m_L, text.c_str());
    if (lua_pcall(m_L, 1, 1, 0) != LUA_OK) { lua_pop(m_L, 1); return false; }
    const bool yes = lua_toboolean(m_L, -1);
    lua_pop(m_L, 1);
    return yes;
}

void ScriptEngine::decorateChat(const std::string& name, std::string& text) {
    if (!m_L || name.empty()) return;
    lua_getglobal(m_L, "__gb_decorateChat");
    if (!lua_isfunction(m_L, -1)) { lua_pop(m_L, 1); return; }
    lua_pushstring(m_L, name.c_str());
    lua_pushstring(m_L, text.c_str());
    if (lua_pcall(m_L, 2, 2, 0) != LUA_OK) { lua_pop(m_L, 1); return; }
    if (lua_isstring(m_L, -1)) text = lua_tostring(m_L, -1);
    if (lua_isstring(m_L, -2) && lua_tostring(m_L, -2)[0]) text = std::string(lua_tostring(m_L, -2)) + " " + text;   // (PrefixText)
    lua_pop(m_L, 2);
}

bool ScriptEngine::currentScriptIsLocal() const {
    if (!m_current || !m_scene) return false;
    const SceneNode* s = m_scene->findById(m_current);
    return s && s->isLocal;
}

const std::string& ScriptEngine::jobId() {
    if (m_inStudio) { static const std::string none; return none; }   // (Roblox Studio's is empty too)
    if (m_jobId.empty()) {
        std::random_device rd;
        static const char* hex = "0123456789abcdef";
        for (int i = 0; i < 32; ++i) {
            if (i == 8 || i == 12 || i == 16 || i == 20) m_jobId += '-';
            m_jobId += hex[rd() % 16];
        }
    }
    return m_jobId;
}

bool ScriptEngine::queueSystemChat(const std::string& raw, std::string& error, bool localOnly) {
    const std::string text = TextFilter::filter(Online::cleanText(raw, kSystemChatLength));
    if (text.empty()) { error = "there's nothing to show (the text is empty)"; return false; }
    const double now = nowSeconds();
    while (!m_systemChatAt.empty() && m_systemChatAt.front() <= now - 10.0) m_systemChatAt.pop_front();
    if (m_systemChatAt.size() >= kSystemChatPer10s) {
        error = "too many system messages (" + std::to_string(kSystemChatPer10s) + " every 10 seconds is the most)";
        return false;
    }
    m_systemChatAt.push_back(now);
    std::vector<std::string>& queue = localOnly ? m_localChat : m_systemChat;
    queue.push_back(text);
    if (queue.size() > 100) queue.erase(queue.begin());   // (nobody's taking them)
    return true;
}

// --- MessagingService ------------------------------------------------------
//
// Online: the Guts&Bolts server keeps each game's messages for a little while (msg.publish),
// and every server of the game asks for new ones about once a second (msg.poll). Elsewhere
// (Studio, LAN games, a published game played alone): a folder on this computer, one small
// file per message, that every engine running the same game reads.

namespace {
constexpr double kMsgPollEvery  = 1.0;    // online: ask the server this often
constexpr double kMsgLocalEvery = 0.1;    // on this computer: look in the folder this often
constexpr double kMsgKeep       = 30.0;   // seconds a local message file is kept
double unixNow() {
    using namespace std::chrono;
    return duration<double>(system_clock::now().time_since_epoch()).count();
}
} // namespace

std::filesystem::path ScriptEngine::msgFolder() const {
    // One folder per game, named like its saved data file.
    return Account::folder() / "messaging" / saveFile().stem();
}

int ScriptEngine::msgPublish(const std::string& topic, const nlohmann::json& data, int players, std::string& error) {
    const double now = nowSeconds();
    m_msgSentAt.erase(std::remove_if(m_msgSentAt.begin(), m_msgSentAt.end(), [now](double t) { return t <= now - 60.0; }),
                      m_msgSentAt.end());
    const size_t allowed = 150 + 60 * (size_t)std::max(0, players);
    if (m_msgSentAt.size() >= allowed) {
        error = "too many messages (" + std::to_string(allowed) + " a minute is the most for this server). Wait a moment.";
        return 0;
    }
    m_msgSentAt.push_back(now);
    const int ticket = m_msgNext++;
    MsgOut m{ticket, topic, data};
    if (m_msgMode == MsgMode::Unknown) msgSync();
    if (m_msgMode == MsgMode::Asking) m_msgQueue.push_back(std::move(m));
    else msgSend(m);
    return ticket;
}

bool ScriptEngine::msgDone(int ticket, std::string& error) {
    auto it = m_msgDone.find(ticket);
    if (it == m_msgDone.end()) return false;
    error = it->second;
    m_msgDone.erase(it);
    return true;
}

void ScriptEngine::msgSubscribe(const std::string& topic, bool on) {
    if (!on) { m_msgTopics.erase(topic); return; }
    const bool first = m_msgTopics.empty();
    if (!m_msgTopics.count(topic)) m_msgTopics[topic] = unixNow();
    // Online, nobody was listening (so we stopped asking): find out where the messages are up
    // to first, so old ones don't arrive (our own sends wait until then).
    if (m_msgMode == MsgMode::Unknown || (first && m_msgMode == MsgMode::Online)) msgSync();
}

void ScriptEngine::msgSync() {
    const std::string game = m_dataGame.empty() ? m_scene->info().publishedId : m_dataGame;
    if (m_msgMode == MsgMode::Local || !m_onlineData || game.empty() || game.rfind("local:", 0) == 0 || !Online::online()) {
        m_msgMode = MsgMode::Local;
        return;
    }
    m_dataGame = game;
    m_msgMode = MsgMode::Asking;
    m_msgPolling = true;
    std::weak_ptr<bool> alive = m_alive;
    const int gen = m_dataGen;
    Online::request("msg.poll", {{"game", game}}, [this, alive, gen](const nlohmann::json& r) {
        if (alive.expired() || gen != m_dataGen) return;
        m_msgPolling = false;
        if (r.value("ok", false) && r.value("server", false)) {
            m_msgMode = MsgMode::Online;
            m_msgAfter = r.value("last", 0LL);
            m_msgNextPoll = nowSeconds() + kMsgPollEvery;
        } else {   // not one of the game's online servers (playing it alone...): this computer, then
            if (!r.value("ok", false)) Log::warn("MessagingService: " + r.value("error", std::string("no answer")) + " (using this computer instead)");
            m_msgMode = MsgMode::Local;
        }
        std::vector<MsgOut> queued;
        queued.swap(m_msgQueue);
        for (const MsgOut& m : queued) msgSend(m);
    });
}

void ScriptEngine::msgSend(const MsgOut& m) {
    if (m_msgMode == MsgMode::Online) {
        std::weak_ptr<bool> alive = m_alive;
        const int gen = m_dataGen, ticket = m.ticket;
        Online::request("msg.publish", {{"game", m_dataGame}, {"topic", m.topic}, {"message", m.data}},
                        [this, alive, gen, ticket](const nlohmann::json& r) {
            if (alive.expired() || gen != m_dataGen) return;
            m_msgDone[ticket] = r.value("ok", false) ? std::string() : r.value("error", std::string("couldn't send it"));
        });
        return;
    }
    // On this computer: a file every engine running this game picks up (written whole, then renamed).
    if (m_msgToken.empty()) {
        static const char* hex = "0123456789abcdef";
        std::random_device rd;
        for (int i = 0; i < 10; ++i) m_msgToken += hex[rd() % 16];
    }
    const double now = unixNow();
    char name[96];
    std::snprintf(name, sizeof(name), "%015lld-%s-%06lld", (long long)(now * 1000.0), m_msgToken.c_str(), ++m_msgCount);
    const std::filesystem::path dir = msgFolder();
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    const std::filesystem::path tmp = dir / (std::string(name) + ".tmp"), file = dir / (std::string(name) + ".msg");
    bool ok = false;
    {
        std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
        f << nlohmann::json{{"topic", m.topic}, {"message", m.data}, {"sent", now}}.dump();
        ok = (bool)f;
    }
    if (ok) std::filesystem::rename(tmp, file, ec);
    m_msgDone[m.ticket] = ok && !ec ? std::string() : std::string("couldn't write the message on this computer");
}

void ScriptEngine::msgStep() {
    if (m_msgMode == MsgMode::Online) {
        if (m_msgTopics.empty() || m_msgPolling || nowSeconds() < m_msgNextPoll) return;
        m_msgPolling = true;
        nlohmann::json topics = nlohmann::json::array();
        for (const auto& [t, since] : m_msgTopics) topics.push_back(t);
        std::weak_ptr<bool> alive = m_alive;
        const int gen = m_dataGen;
        Online::request("msg.poll", {{"game", m_dataGame}, {"after", m_msgAfter}, {"topics", topics}},
                        [this, alive, gen](const nlohmann::json& r) {
            if (alive.expired() || gen != m_dataGen) return;
            m_msgPolling = false;
            m_msgNextPoll = nowSeconds() + kMsgPollEvery;
            if (!r.value("ok", false)) return;   // (try again in a moment)
            if (!r.value("server", false)) { m_msgMode = MsgMode::Local; return; }   // our server closed: carry on on this computer
            m_msgAfter = r.value("last", m_msgAfter);
            for (const nlohmann::json& m : r.value("messages", nlohmann::json::array())) {
                const std::string topic = m.value("topic", std::string());
                if (m_msgTopics.count(topic))
                    m_msgIn.push_back({topic, m.contains("message") ? m["message"] : nlohmann::json(), m.value("sent", 0.0)});
            }
        });
        return;
    }
    if (m_msgMode != MsgMode::Local) return;
    const double t = nowSeconds();
    const bool prune = t - m_msgPruned > 5.0;
    if ((m_msgTopics.empty() && !prune) || t < m_msgNextPoll) return;
    m_msgNextPoll = t + kMsgLocalEvery;
    if (prune) m_msgPruned = t;
    // New files, oldest first. Each is for us if we were listening to its topic when it was sent.
    std::vector<std::filesystem::path> files;
    std::error_code ec;
    for (std::filesystem::directory_iterator it(msgFolder(), ec), end; !ec && it != end; it.increment(ec))
        if (it->path().extension() == ".msg") files.push_back(it->path());
    std::sort(files.begin(), files.end());
    const double now = unixNow();
    for (const std::filesystem::path& f : files) {
        const std::string name = f.filename().string();
        const double sentMs = std::atof(name.c_str());
        if (sentMs / 1000.0 < now - kMsgKeep) {   // old: anyone tidies it away
            std::filesystem::remove(f, ec);
            m_msgSeen.erase(name);
            continue;
        }
        if (m_msgTopics.empty() || m_msgSeen.count(name)) continue;
        m_msgSeen.insert(name);
        std::ifstream in(f, std::ios::binary);
        std::stringstream ss;
        ss << in.rdbuf();
        nlohmann::json m = nlohmann::json::parse(ss.str(), nullptr, false);
        if (!m.is_object()) continue;
        const std::string topic = m.value("topic", std::string());
        auto sub = m_msgTopics.find(topic);
        const double sent = m.value("sent", 0.0);
        if (sub == m_msgTopics.end() || sent < sub->second) continue;
        m_msgIn.push_back({topic, m.contains("message") ? m["message"] : nlohmann::json(), std::floor(sent)});
    }
}

uint64_t ScriptEngine::playerNode(const std::string& name) {
    if (!m_playersRoot || !resolve(m_playersRoot)) {
        auto root = std::make_unique<SceneNode>("Players", NodeKind::Model);
        m_playersRoot = adopt(std::move(root))->id;
    }
    SceneNode* root = resolve(m_playersRoot);
    if (SceneNode* p = root->findChild(name)) return p->id;
    return root->addChild(std::make_unique<SceneNode>(name, NodeKind::Model))->id;
}

SceneNode* ScriptEngine::playerGui(const std::string& name, bool create) {
    SceneNode* p = nullptr;
    if (create) p = resolve(playerNode(name));
    else if (SceneNode* root = m_playersRoot ? resolve(m_playersRoot) : nullptr) p = root->findChild(name);
    if (!p) return nullptr;
    for (auto& c : p->children) if (isPlayerGui(c.get())) return c.get();
    if (!create) return nullptr;
    auto g = std::make_unique<SceneNode>("PlayerGui", NodeKind::Model);
    Attribute a;
    a.name = "RobloxClass"; a.type = Attribute::String; a.s = "PlayerGui";
    g->attributes.push_back(a);
    return p->addChild(std::move(g));
}

SceneNode* ScriptEngine::localPlayerGui() {
    if (m_noLocalPlayer || m_playerName.empty()) return nullptr;
    return playerGui(m_playerName, false);
}

bool ScriptEngine::isPlayerGui(const SceneNode* n) {
    if (!n || n->kind != NodeKind::Model || n->name != "PlayerGui") return false;
    const Attribute* a = n->findAttribute("RobloxClass");
    return a && a->type == Attribute::String && a->s == "PlayerGui";
}

SceneNode* ScriptEngine::starterGui() {
    SceneNode* f = m_scene->root()->findChild("StarterGui");
    return f && !f->isGui() ? f : nullptr;
}

std::vector<std::pair<std::string, std::string>> ScriptEngine::leaderstats(const std::string& name) {
    std::vector<std::pair<std::string, std::string>> out;
    SceneNode* root = m_playersRoot ? resolve(m_playersRoot) : nullptr;
    SceneNode* p = root ? root->findChild(name) : nullptr;
    SceneNode* ls = p ? p->findChild("leaderstats") : nullptr;
    if (!ls) return out;
    for (auto& c : ls->children)
        if (c->isValue() && out.size() < 4) out.push_back({c->name, c->valueText()});   // Roblox shows up to 4
    return out;
}

bool ScriptEngine::playerTeam(const std::string& name, std::string& team, glm::vec3& color) {
    if (!m_L || m_depth > 0) return false;   // (not while a script is running)
    lua_getfield(m_L, LUA_REGISTRYINDEX, "GB.teamOf");
    if (!lua_isfunction(m_L, -1)) { lua_pop(m_L, 1); return false; }
    lua_pushstring(m_L, name.c_str());
    m_resumeStart = nowSeconds();
    ++m_depth;
    const int status = lua_pcall(m_L, 1, 4, 0);
    --m_depth;
    if (status != LUA_OK) { lua_pop(m_L, 1); return false; }
    const bool ok = lua_type(m_L, -4) == LUA_TSTRING;
    if (ok) {
        team = lua_tostring(m_L, -4);
        color = glm::vec3((float)lua_tonumber(m_L, -3), (float)lua_tonumber(m_L, -2), (float)lua_tonumber(m_L, -1));
    }
    lua_pop(m_L, 4);
    return ok;
}

void ScriptEngine::fillTeam(PlayerEntry& e, const std::string& name) {
    std::string team;
    glm::vec3 c(1.0f);
    if (!playerTeam(name, team, c)) return;
    e.team = team;
    e.teamColor[0] = c.r; e.teamColor[1] = c.g; e.teamColor[2] = c.b;
}

void ScriptEngine::addPlayer(const std::string& name, uint64_t rootId, int userId, uint64_t backpackId) {
    if (!m_L) return;
    lua_getglobal(m_L, "__gb_addPlayer");
    lua_pushstring(m_L, name.c_str());
    LuaApi::pushInstance(m_L, rootId);
    lua_pushinteger(m_L, userId);
    LuaApi::pushInstance(m_L, backpackId);
    if (lua_pcall(m_L, 4, 1, 0) != LUA_OK) { lua_pop(m_L, 1); return; }
    int ref = luaL_ref(m_L, LUA_REGISTRYINDEX);
    fire(SignalKind::PlayerAdded, 0, [ref](lua_State* co) { lua_rawgeti(co, LUA_REGISTRYINDEX, ref); return 1; });
    if (m_L) luaL_unref(m_L, LUA_REGISTRYINDEX, ref);
    queueCharacterAdded(rootId);   // (after PlayerAdded, so its handlers can connect to it)
}

void ScriptEngine::removePlayer(const std::string& name) {
    if (!m_L) return;
    lua_getglobal(m_L, "__gb_removePlayer");
    lua_pushstring(m_L, name.c_str());
    if (lua_pcall(m_L, 1, 1, 0) != LUA_OK || lua_isnil(m_L, -1)) { lua_pop(m_L, 1); return; }
    uint64_t character = 0;
    if (lua_istable(m_L, -1)) {
        lua_getfield(m_L, -1, "Character");
        character = LuaApi::toInstanceId(m_L, -1);
        lua_pop(m_L, 1);
    }
    int ref = luaL_ref(m_L, LUA_REGISTRYINDEX);
    m_charsAdded.erase(std::remove(m_charsAdded.begin(), m_charsAdded.end(), character), m_charsAdded.end());
    if (character) fireCharacter(false, character);
    if (!m_L) return;
    fire(SignalKind::PlayerRemoving, 0, [ref](lua_State* co) { lua_rawgeti(co, LUA_REGISTRYINDEX, ref); return 1; });
    if (m_L) luaL_unref(m_L, LUA_REGISTRYINDEX, ref);
}

void ScriptEngine::fireCharacter(bool added, uint64_t rootId) {
    if (!m_L || !rootId) return;
    fire(added ? SignalKind::CharacterAdded : SignalKind::CharacterRemoving, rootId, [rootId](lua_State* co) {
        LuaApi::pushInstance(co, rootId);
        return 1;
    });
}

void ScriptEngine::spawnTouched(uint64_t rootId, const SceneNode* spawn) {
    if (!m_L || !spawn || !spawn->allowTeamChange || spawn->spawnNeutral) return;
    lua_getglobal(m_L, "__gb_spawnTouched");
    LuaApi::pushInstance(m_L, rootId);
    LuaApi::pushColor3(m_L, spawn->teamColor);
    if (lua_pcall(m_L, 2, 0, 0) != LUA_OK) {
        Log::error(std::string("SpawnLocation team change: ") + lua_tostring(m_L, -1));
        lua_pop(m_L, 1);
    }
}

void ScriptEngine::setLocalTeam(uint64_t teamId, bool neutral, float r, float g, float b) {
    if (!m_L) return;
    lua_getglobal(m_L, "__gb_hostTeam");
    if (teamId && m_scene->findById(teamId)) LuaApi::pushInstance(m_L, teamId); else lua_pushnil(m_L);
    lua_pushboolean(m_L, neutral);
    LuaApi::pushColor3(m_L, glm::vec3(r, g, b));
    if (lua_pcall(m_L, 3, 0, 0) != LUA_OK) lua_pop(m_L, 1);
}

int ScriptEngine::connect(SignalKind kind, uint64_t id, int fnRef, bool once) {
    Connection c;
    c.kind = kind; c.id = id; c.fnRef = fnRef; c.once = once; c.owner = m_current;
    m_conns.push_back(c);
    return (int)m_conns.size() - 1;
}

void ScriptEngine::cancelThread(lua_State* co) {
    for (auto it = m_waiting.begin(); it != m_waiting.end();) {
        if (it->co == co) {
            if (m_L) luaL_unref(m_L, LUA_REGISTRYINDEX, it->ref);
            it = m_waiting.erase(it);
        } else ++it;
    }
    for (auto& c : m_conns)
        if (c.alive && c.waiter == co) {
            c.alive = false;
            if (m_L && c.threadRef != LUA_NOREF) luaL_unref(m_L, LUA_REGISTRYINDEX, c.threadRef);
            c.threadRef = LUA_NOREF;
        }
}

int ScriptEngine::connectWaiter(SignalKind kind, uint64_t id, lua_State* thread) {
    Connection c;
    c.kind = kind; c.id = id; c.waiter = thread; c.threadRef = LUA_NOREF; c.owner = m_current;
    m_conns.push_back(c);
    return (int)m_conns.size() - 1;
}

void ScriptEngine::disconnect(int index) {
    if (index < 0 || index >= (int)m_conns.size()) return;
    Connection& c = m_conns[index];
    if (!c.alive) return;
    c.alive = false;
    if (m_L && c.fnRef != LUA_NOREF) luaL_unref(m_L, LUA_REGISTRYINDEX, c.fnRef);
    c.fnRef = LUA_NOREF;
}

bool ScriptEngine::connected(int index) const {
    return index >= 0 && index < (int)m_conns.size() && m_conns[index].alive;
}

bool ScriptEngine::isKeyDown(const std::string& key) const {
    if (ImGui::GetIO().WantTextInput) return false;
    for (const auto& k : keyTable())
        if (key == k.name) return ImGui::IsKeyDown(k.key);
    return false;
}

// ---------------------------------------------------------------------------
// Object ownership (for Parent = nil / Instance.new / Clone / Destroy)
// ---------------------------------------------------------------------------

namespace {
SceneNode* findIn(SceneNode* n, uint64_t id) {
    if (n->id == id) return n;
    for (auto& c : n->children)
        if (SceneNode* f = findIn(c.get(), id)) return f;
    return nullptr;
}
SceneNode* topOf(SceneNode* n) {
    while (n->parent) n = n->parent;
    return n;
}
} // namespace

SceneNode* ScriptEngine::resolve(uint64_t id) {
    if (!id) return nullptr;
    if (SceneNode* n = m_scene->findById(id)) return n;
    for (auto& d : m_detached)
        if (SceneNode* f = findIn(d.get(), id)) return f;
    return nullptr;
}

SceneNode* ScriptEngine::adopt(std::unique_ptr<SceneNode> n) {
    m_detached.push_back(std::move(n));
    return m_detached.back().get();
}

bool ScriptEngine::setParent(SceneNode* node, SceneNode* newParent, std::string& err) {
    if (m_scene->isProtected(node) || isPlayerGui(node)) { err = "You can't change the Parent of " + node->name; return false; }
    if (newParent && (newParent == node || node->isAncestorOf(newParent))) {
        err = "Can't put an object inside itself";
        return false;
    }
    if (node->parent == newParent && newParent) return true;

    // (DescendantRemoving / ChildRemoved first: the scripts listening may move or destroy it.)
    const uint64_t movedId = node->id;
    if (node->parent) {
        treeLeaving(movedId, false);
        node = resolve(movedId);
        if (!node) return true;
        if (node->parent == newParent && newParent) return true;
        if (newParent && (newParent == node || node->isAncestorOf(newParent))) return true;
    }

    // Take ownership of the node, wherever it currently lives.
    std::unique_ptr<SceneNode> owned;
    // (The Camera holds things too, outside the Workspace's tree: see Scene::cameraNode.)
    bool inScene = topOf(node) == m_scene->root() || topOf(node) == m_scene->cameraNode();
    if (inScene) {
        owned = m_scene->detach(node);
    } else if (node->parent) {
        owned = node->parent->detachChild(node);
    } else {
        for (auto it = m_detached.begin(); it != m_detached.end(); ++it)
            if (it->get() == node) { owned = std::move(*it); m_detached.erase(it); break; }
    }
    if (!owned) { err = "Couldn't move " + node->name; return false; }

    if (newParent) {
        SceneNode* moved = newParent->addChild(std::move(owned));
        m_scene->markDirty();
        // Like Roblox: scripts start when they arrive in the world (a clone parented in, say)...
        // but not in StarterPlayer: what's put in StarterPlayerScripts is for players who join after.
        bool starter = false;
        for (const SceneNode* p = moved; p; p = p->parent)
            if (m_scene->isServiceFolder(p) && p->name == "StarterPlayer") { starter = true; break; }
        if (!inScene && !starter && topOf(moved) == m_scene->root()) runScriptsIn(moved);
        // ...and in our own PlayerGui (a ScreenGui with a LocalScript, cloned in by a script).
        if (SceneNode* mine = localPlayerGui(); mine && (moved == mine || mine->isAncestorOf(moved))) runScriptsIn(moved);
    } else {
        m_detached.push_back(std::move(owned));
    }
    treeArrived(movedId);
    return true;
}

void ScriptEngine::setRespawnRules(float time, bool autoLoads) {
    m_respawnTime = std::clamp(time, 0.0f, 1.0e6f);
    m_autoLoads = autoLoads;
    if (Player* p = m_scene->player()) p->setRespawnRules(m_respawnTime, m_autoLoads);
}

std::set<uint64_t> ScriptEngine::listeners(SignalKind kind) const {
    std::set<uint64_t> ids;
    for (const Connection& c : m_conns) if (c.alive && c.kind == kind) ids.insert(c.id);
    return ids;
}

namespace {
void subtreeIds(const SceneNode* n, std::vector<uint64_t>& out) {
    for (const auto& c : n->children) {
        if (c->internal) continue;
        out.push_back(c->id);
        subtreeIds(c.get(), out);
    }
}
} // namespace

// About to leave its parent (moved or destroyed): Destroying on it and everything in it,
// DescendantRemoving on everything above it, ChildRemoved on its parent.
void ScriptEngine::treeLeaving(uint64_t id, bool destroying) {
    SceneNode* node = resolve(id);
    if (!node || !m_L) return;
    std::vector<uint64_t> moving{id};
    subtreeIds(node, moving);
    if (destroying) {
        const std::set<uint64_t> d = listeners(SignalKind::Destroying);
        if (!d.empty())
            for (uint64_t m : moving) if (d.count(m)) fire(SignalKind::Destroying, m, nullptr);
    }
    node = resolve(id);
    if (!node || !node->parent || !m_L) return;
    const uint64_t parent = node->parent->id;
    const std::set<uint64_t> desc = listeners(SignalKind::DescendantRemoving);
    if (!desc.empty()) {
        std::vector<uint64_t> above;
        for (SceneNode* p = node->parent; p; p = p->parent) above.push_back(p->id);
        for (uint64_t a : above) {
            if (!desc.count(a)) continue;
            for (uint64_t m : moving)
                fire(SignalKind::DescendantRemoving, a, [m](lua_State* co) { LuaApi::pushInstance(co, m); return 1; });
        }
    }
    if (listeners(SignalKind::ChildRemoved).count(parent))
        fire(SignalKind::ChildRemoved, parent, [id](lua_State* co) { LuaApi::pushInstance(co, id); return 1; });
}

// Just arrived under a new parent (or taken out, Parent = nil): ChildAdded on the parent,
// DescendantAdded on everything above, AncestryChanged on it and everything in it.
void ScriptEngine::treeArrived(uint64_t id) {
    SceneNode* node = resolve(id);
    if (!node || !m_L) return;
    std::vector<uint64_t> moved{id};
    subtreeIds(node, moved);
    const uint64_t parent = node->parent ? node->parent->id : 0;
    if (parent && listeners(SignalKind::ChildAdded).count(parent))
        fire(SignalKind::ChildAdded, parent, [id](lua_State* co) { LuaApi::pushInstance(co, id); return 1; });
    if (!m_L) return;
    if (node = resolve(id); node && node->parent) {
        const std::set<uint64_t> desc = listeners(SignalKind::DescendantAdded);
        if (!desc.empty()) {
            std::vector<uint64_t> above;
            for (SceneNode* p = node->parent; p; p = p->parent) above.push_back(p->id);
            for (uint64_t a : above) {
                if (!desc.count(a)) continue;
                for (uint64_t m : moved) {
                    if (!resolve(m)) continue;
                    fire(SignalKind::DescendantAdded, a, [m](lua_State* co) { LuaApi::pushInstance(co, m); return 1; });
                }
            }
        }
    }
    if (!m_L) return;
    const std::set<uint64_t> anc = listeners(SignalKind::AncestryChanged);
    for (uint64_t m : moved) {
        if (!anc.count(m) || !resolve(m)) continue;
        fire(SignalKind::AncestryChanged, m, [id, parent](lua_State* co) {
            LuaApi::pushInstance(co, id);
            if (parent) LuaApi::pushInstance(co, parent); else lua_pushnil(co);
            return 2;
        });
    }
}

bool ScriptEngine::destroy(SceneNode* node, std::string& err) {
    if (m_scene->isProtected(node) || isPlayerGui(node)) { err = "You can't Destroy " + node->name; return false; }
    // (Destroying, DescendantRemoving and ChildRemoved first, while it can still be read.)
    const uint64_t id = node->id;
    treeLeaving(id, true);
    node = resolve(id);
    if (!node) return true;
    if (m_scene->isProtected(node)) return true;
    stopScripts(node);
    if (topOf(node) == m_scene->root() || topOf(node) == m_scene->cameraNode()) {
        m_scene->removeNode(node);
    } else if (node->parent) {
        node->parent->removeChild(node);
    } else {
        m_detached.erase(std::remove_if(m_detached.begin(), m_detached.end(),
            [node](const auto& p) { return p.get() == node; }), m_detached.end());
    }
    return true;
}

// ---------------------------------------------------------------------------
// Lighting.ClockTime — moves the sun and blends day / sunset / night colours.
// ---------------------------------------------------------------------------

float& ScriptEngine::clockTime() { return m_scene->environment().clockTime; }

void ScriptEngine::applyClockTime() {
    EnvironmentPresets::applyTimeOfDay(m_scene->environment(), clockTime());
}

// ---------------------------------------------------------------------------

bool ScriptEngine::checkSyntax(const std::string& source, std::string& error, int& line) {
    lua_State* L = luaL_newstate();
    bool ok = Luau::load(L, source, "=script") == LUA_OK;   // (Luau extras are fine)
    line = 0;
    if (!ok) {
        error = lua_tostring(L, -1);
        // Messages look like "script:12: 'end' expected near <eof>".
        if (error.rfind("script:", 0) == 0) {
            line = std::atoi(error.c_str() + 7);
            size_t colon = error.find(':', 7);
            if (colon != std::string::npos) error = error.substr(colon + 2);
        }
    }
    lua_close(L);
    return ok;
}

// --- Game passes -------------------------------------------------------------------

// The game's ID on the server: the one it was started as (an online game), else the one
// saved in its file when it was published.
std::string ScriptEngine::onlineGameId() const {
    return !m_dataGame.empty() ? m_dataGame : m_scene->info().publishedId;
}

void ScriptEngine::lookUpAvatar(long long userId) {
    const auto found = m_avatars.find(userId);
    if (found != m_avatars.end() && (!found->second.ready || !found->second.look.is_null())) return;   // (asked already; a miss is tried again)
    m_avatars[userId] = {};
    // Players in this game are numbered 1, 2, 3...: theirs is their account's. Any other number
    // is a person's User ID on the website.
    std::string who = userId == 1 ? Account::id() : "";
    if (auto it = m_playerAccounts.find((int)userId); userId < 100000 && it != m_playerAccounts.end()) who = it->second;
    if (who.empty()) who = std::to_string(userId);
    if (userId <= 0 || !Online::online()) {
        m_avatars[userId] = {true, nullptr, userId <= 0 ? "that isn't a User ID" : "the game isn't connected to the website"};
        return;
    }
    std::weak_ptr<bool> alive = m_alive;
    Online::request("profile", {{"id", who}}, [this, alive, userId](const nlohmann::json& r) {
        if (alive.expired()) return;
        if (!r.value("ok", false)) m_avatars[userId] = {true, nullptr, r.value("error", std::string("there's nobody with that User ID"))};
        else m_avatars[userId] = {true, Online::lookOfProfile(r), ""};
    });
}

void ScriptEngine::lookUpPasses(int userId) {
    if (userId <= 0 || !m_passAsked.insert(userId).second) return;
    const std::string game = onlineGameId();
    // In scripts players are numbered 1 (us), 2, 3...: their accounts are what the server knows.
    std::string account = userId == 1 ? Account::id() : "";
    if (auto it = m_playerAccounts.find(userId); it != m_playerAccounts.end()) account = it->second;
    if (game.empty() || account.empty() || !Online::online()) { m_passReady.insert(userId); return; }   // nothing to look up
    std::weak_ptr<bool> alive = m_alive;
    Online::request("pass.owned", {{"game", game}, {"user", account}}, [this, alive, userId](const nlohmann::json& r) {
        if (alive.expired()) return;
        std::set<std::string>& mine = m_passOwned[userId];
        for (const auto& p : r.value("passes", nlohmann::json::array())) {
            mine.insert(p.value("id", std::string()));
            if (p.value("num", 0LL) > 0) mine.insert(std::to_string(p.value("num", 0LL)));
        }
        m_passReady.insert(userId);
    });
}

bool ScriptEngine::ownsPass(int userId, const std::string& pass) const {
    auto it = m_passOwned.find(userId);
    return it != m_passOwned.end() && it->second.count(pass) > 0;
}

void ScriptEngine::passPromptDone(int userId, const std::string& pass, bool bought) {
    const bool product = pass.rfind("product:", 0) == 0;
    if (bought && !product) m_passOwned[userId].insert(pass);
    m_passResults.push_back({userId, pass, bought});
    if (bought && product) checkReceipts(userId);   // the receipt is waiting on the server
}

// --- Developer products ------------------------------------------------------------

void ScriptEngine::checkReceipts(int userId) {
    const std::string game = onlineGameId();
    std::string account = userId == 1 ? Account::id() : "";
    if (auto it = m_playerAccounts.find(userId); it != m_playerAccounts.end()) account = it->second;
    if (game.empty() || account.empty() || !Online::online()) return;
    std::weak_ptr<bool> alive = m_alive;
    Online::request("product.pending", {{"game", game}, {"user", account}}, [this, alive, userId](const nlohmann::json& r) {
        if (alive.expired()) return;
        for (const auto& x : r.value("receipts", nlohmann::json::array())) {
            const std::string id = x.value("id", std::string());
            if (id.empty() || !m_receiptsBusy.insert(id).second) continue;   // (already being handed out)
            const long long num = x.value("num", 0LL);
            m_receipts.push_back({userId, id, num > 0 ? std::to_string(num) : x.value("product", std::string()), x.value("price", 0LL)});
        }
    });
}

void ScriptEngine::receiptDone(int userId, const std::string& receipt, bool granted) {
    m_receiptsBusy.erase(receipt);
    if (!granted) return;   // (it stays waiting: the game is asked again later)
    const std::string game = onlineGameId();
    std::string account = userId == 1 ? Account::id() : "";
    if (auto it = m_playerAccounts.find(userId); it != m_playerAccounts.end()) account = it->second;
    if (game.empty() || account.empty()) return;
    Online::request("product.grant", {{"game", game}, {"user", account}, {"receipt", receipt}});
}
