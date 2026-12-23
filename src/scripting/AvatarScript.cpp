#include "AvatarScript.h"

#include "LuaApi.h"
#include "ScriptEngine.h"
#include "../core/Log.h"
#include "../scene/Player.h"
#include "../scene/Scene.h"
#include "../scene/SceneNode.h"
#include "../scene/StarterCharacter.h"

#include <string>

namespace AvatarScript {
namespace {

// The Lua half. GET / SET: see RobloxMembers.cpp (they're asked last, after an object's own members).
const char* kAvatar = R"LUA(
local GET, SET, host, defaults, newRig, avatarOf, bodyScale, loadAppearance = ...
local Players = game:GetService("Players")

local function enumName(v)
    if type(v) == "string" then return (v:match("([^%.]+)$")) end
    local ok, n = pcall(function() return v.Name end)
    return ok and n or tostring(v)
end
local function isDescription(d) return type(d) == "table" and d.ClassName == "HumanoidDescription" end

-- ===== HumanoidDescription:SetAccessories / GetAccessories ============================
local slots = { Hat = "HatAccessory", Hair = "HairAccessory", Face = "FaceAccessory", Neck = "NeckAccessory",
                Shoulder = "ShouldersAccessory", Waist = "WaistAccessory" }
local slotOrder = { "Hat", "Hair", "Face", "Neck", "Shoulder", "Waist" }
function __gb_descriptionMethods(o)
    -- d:SetAccessories({ { AssetId = 123, AccessoryType = Enum.AccessoryType.Hat }, ... })
    -- One of each kind is worn; the ones not in the list come off.
    function o:SetAccessories(list)
        if type(list) ~= "table" then error("SetAccessories needs a list of { AssetId = ..., AccessoryType = ... }", 2) end
        for _, field in pairs(slots) do self[field] = "" end
        for _, a in ipairs(list) do
            local kind = enumName(a.AccessoryType)
            local field = slots[kind]
            if not field then
                warn("SetAccessories: there's no '" .. tostring(kind) .. "' accessory in Guts&Bolts (use Hat, Hair, Face, Neck, Shoulder or Waist)")
            elseif self[field] == "" then self[field] = a.AssetId or ""
            else warn("SetAccessories: only one " .. kind .. " accessory is worn, so the extra one was left out") end
        end
    end
    function o:GetAccessories()
        local out = {}
        for i, kind in ipairs(slotOrder) do
            local id = self[slots[kind]]
            if id ~= nil and id ~= 0 and id ~= "" and id ~= "0" then
                out[#out + 1] = { AssetId = id, AccessoryType = Enum.AccessoryType[kind], Order = i, IsLayered = false }
            end
        end
        return out
    end
end

-- ===== Players: outfits by user id, and characters nobody plays =======================
function Players:GetHumanoidDescriptionFromUserId(userId)
    userId = tonumber(userId)
    if not userId then error("GetHumanoidDescriptionFromUserId needs a User ID (a number)", 2) end
    local d, more = avatarOf(userId, true)
    local waited = 0
    while d == nil do
        waited = waited + task.wait()
        if waited > 20 then error("GetHumanoidDescriptionFromUserId: the website didn't answer in time", 2) end
        d, more = avatarOf(userId, false)
    end
    if not d then error("GetHumanoidDescriptionFromUserId: " .. tostring(more), 2) end
    return d, more
end
Players.GetHumanoidDescriptionFromUserIdAsync = Players.GetHumanoidDescriptionFromUserId

local function createModel(d, rigType)
    local model = newRig(rigType ~= nil and enumName(rigType):find("15") and "B15" or "B6")
    local ok, err = pcall(function() model.Humanoid:ApplyDescription(d) end)
    model.Parent = nil   -- (yours to place: model.Parent = workspace)
    if not ok then error(err, 3) end
    return model
end
function Players:CreateHumanoidModelFromDescription(d, rigType)
    if not isDescription(d) then error("CreateHumanoidModelFromDescription needs a HumanoidDescription", 2) end
    return createModel(d, rigType)
end
Players.CreateHumanoidModelFromDescriptionAsync = Players.CreateHumanoidModelFromDescription
function Players:CreateHumanoidModelFromUserId(userId)
    local d, rig = Players:GetHumanoidDescriptionFromUserId(userId)
    return createModel(d, rig)
end
Players.CreateHumanoidModelFromUserIdAsync = Players.CreateHumanoidModelFromUserId

-- player:LoadCharacterWithHumanoidDescription(d): a fresh body at a spawn, in this outfit.
local function loadWith(self, d)
    if not isDescription(d) then error("LoadCharacterWithHumanoidDescription needs a HumanoidDescription", 2) end
    self:LoadCharacter()
    local character = self.Character
    if character then character.Humanoid:ApplyDescription(d) end
end
local somebody = __gb_playerMeta
if somebody then
    local index = somebody.__index
    somebody.__index = function(t, k)
        if k == "LoadCharacterWithHumanoidDescription" or k == "LoadCharacterWithHumanoidDescriptionAsync" then return loadWith end
        if type(index) == "function" then return index(t, k) end
        return index and index[k]
    end
end
__gb_playerMeta = nil

-- ===== Humanoid.BodyHeightScale.Value... ==============================================
for name, field in pairs({ BodyHeightScale = "HeightScale", BodyWidthScale = "WidthScale", BodyDepthScale = "DepthScale",
                           HeadScale = "HeadScale", BodyTypeScale = "BodyTypeScale", BodyProportionScale = "ProportionScale" }) do
    GET[name] = function(self)
        local ok, class = pcall(function() return self.ClassName end)
        if not ok or class ~= "Humanoid" then return false end
        return true, setmetatable({}, {
            __index = function(_, k)
                if k == "Value" then return bodyScale(self, field) end
                if k == "Name" then return name end
                if k == "ClassName" then return "NumberValue" end
                if k == "Parent" then return self end
                if k == "IsA" then return function(_, c) return c == "NumberValue" or c == "ValueBase" or c == "Instance" end end
                error("'" .. tostring(k) .. "' is not a valid member of " .. name, 2)
            end,
            __newindex = function(_, k, v)
                if k ~= "Value" then error("'" .. tostring(k) .. "' can't be set on " .. name, 2) end
                if type(v) ~= "number" then error(name .. ".Value must be a number", 2) end
                bodyScale(self, field, v)
            end,
            __tostring = function() return name end,
        })
    end
end

-- ===== StarterPlayer: how every character and camera starts ===========================
-- Set by a Script when the game starts, it counts for everyone straight away; later, for
-- whoever spawns next. (Studio's Avatar Settings has the ones you set without a script.)
local StarterPlayer = game:GetService("StarterPlayer")
local function isStarter(o) return o == StarterPlayer end
local number = function(v, name) if type(v) ~= "number" then error("StarterPlayer." .. name .. " must be a number", 3) end return v end
local bool = function(v) return v and true or false end
local forHumanoid = { CharacterWalkSpeed = { "WalkSpeed", number }, CharacterMaxSlopeAngle = { "MaxSlopeAngle", number },
                      CharacterJumpHeight = { "JumpHeight", number }, CharacterJumpPower = { "JumpPower", number },
                      CharacterUseJumpPower = { "UseJumpPower", bool }, AutoJumpEnabled = { "AutoJumpEnabled", bool },
                      HealthDisplayDistance = { "HealthDisplayDistance", number }, NameDisplayDistance = { "NameDisplayDistance", number } }
-- (UseJumpPower last: setting a power or a height picks that one.)
local humanoidOrder = { "CharacterWalkSpeed", "CharacterMaxSlopeAngle", "HealthDisplayDistance", "NameDisplayDistance",
                        "AutoJumpEnabled", "CharacterJumpHeight", "CharacterJumpPower", "CharacterUseJumpPower" }
local forPlayer = { CameraMode = function(v) return v end, CameraMinZoomDistance = number, CameraMaxZoomDistance = number }
local playerOrder = { "CameraMaxZoomDistance", "CameraMinZoomDistance", "CameraMode" }
local set, watching = {}, false
local started = time()

local function dressHumanoid(character)
    local hum = character and character:FindFirstChildOfClass("Humanoid")
    if not hum then return end
    for _, name in ipairs(humanoidOrder) do
        if set[name] ~= nil then hum[forHumanoid[name][1]] = set[name] end
    end
end
local function setPlayer(player)
    for _, name in ipairs(playerOrder) do
        if set[name] ~= nil then player[name] = set[name] end
    end
end
local function watch()
    if watching then return end
    watching = true
    local function add(player)
        setPlayer(player)
        player.CharacterAdded:Connect(dressHumanoid)
    end
    for _, p in ipairs(Players:GetPlayers()) do add(p) end
    Players.PlayerAdded:Connect(add)
end
local function changed(name)
    if not host then return end   -- (a LocalScript's change stays on that computer, unused)
    watch()
    if time() - started < 2 then
        for _, p in ipairs(Players:GetPlayers()) do
            if forPlayer[name] then setPlayer(p) else dressHumanoid(p.Character) end
        end
    end
end
local function property(name, check, default)
    local oldGet, oldSet = GET[name], SET[name]
    GET[name] = function(self)
        if isStarter(self) then
            if set[name] ~= nil then return true, set[name] end
            return true, default
        end
        if oldGet then return oldGet(self) end
        return false
    end
    SET[name] = function(self, v)
        if isStarter(self) then
            set[name] = check(v, name)
            changed(name)
            return true
        end
        if oldSet then return oldSet(self, v) end
        return false
    end
end
for name, what in pairs(forHumanoid) do property(name, what[2], defaults[name]) end
for name, check in pairs(forPlayer) do
    property(name, check, name == "CameraMode" and Enum.CameraMode.Classic or defaults[name])
end
GET.LoadCharacterAppearance = function(self)
    if not isStarter(self) then return false end
    return true, loadAppearance()
end
SET.LoadCharacterAppearance = function(self, v)
    if not isStarter(self) then return false end
    if host then loadAppearance(bool(v), time() - started < 2) end
    return true
end
)LUA";

// loadAppearance() -> do players come in their own avatar? loadAppearance(on, now): change it.
int l_loadAppearance(lua_State* L) {
    Scene& scene = *LuaApi::engine(L)->scene();
    AvatarRules& rules = scene.world().avatar;
    if (lua_isboolean(L, 1)) {
        rules.loadAppearance = lua_toboolean(L, 1);
        Player* me = scene.player();
        if (lua_toboolean(L, 2) && me && me->root() && !StarterCharacter::find(scene)) {   // the one already here
            me->keepOwnLook();
            me->wear(rules.filter(me->ownLook()));
        }
    }
    lua_pushboolean(L, rules.loadAppearance);
    return 1;
}

} // namespace

void install(lua_State* L, bool host) {
    const int top = lua_gettop(L);
    if (luaL_loadbuffer(L, kAvatar, std::char_traits<char>::length(kAvatar), "=AvatarScript") != LUA_OK) {
        Log::error(std::string("Internal script setup failed: ") + lua_tostring(L, -1));
        lua_settop(L, top);
        return;
    }
    lua_getfield(L, LUA_REGISTRYINDEX, "GB.ExtraGet");
    lua_getfield(L, LUA_REGISTRYINDEX, "GB.ExtraSet");
    lua_pushboolean(L, host);
    lua_newtable(L);
    const Humanoid h;
    const CameraOptions cam = LuaApi::engine(L)->scene()->world().playerCamera;
    auto number = [&](const char* k, float v) { lua_pushnumber(L, v); lua_setfield(L, -2, k); };
    auto flag = [&](const char* k, bool v) { lua_pushboolean(L, v); lua_setfield(L, -2, k); };
    number("CharacterWalkSpeed", h.walkSpeed);
    number("CharacterMaxSlopeAngle", h.maxSlopeAngle);
    number("CharacterJumpHeight", h.jumpHeight);
    number("CharacterJumpPower", h.jumpPower);
    number("HealthDisplayDistance", h.healthDisplayDistance);
    number("NameDisplayDistance", h.nameDisplayDistance);
    number("CameraMinZoomDistance", cam.minZoom);
    number("CameraMaxZoomDistance", cam.maxZoom);
    flag("CharacterUseJumpPower", h.useJumpPower);
    flag("AutoJumpEnabled", LuaApi::engine(L)->scene()->world().avatar.autoJump);
    for (const char* f : {"__gb_newRig", "__gb_avatarOf", "__gb_bodyScale"}) {   // (LuaInstance.cpp)
        lua_getglobal(L, f);
        lua_pushnil(L);
        lua_setglobal(L, f);
    }
    lua_pushcfunction(L, l_loadAppearance);
    if (lua_pcall(L, 8, 0, 0) != LUA_OK) Log::error(std::string("Internal script setup failed: ") + lua_tostring(L, -1));
    lua_settop(L, top);
}

} // namespace AvatarScript
