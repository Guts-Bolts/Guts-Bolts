// The Lua half of StandInsLive.h: Roblox stand-in classes (StandIns.h) doing their job.
// The engine half (small helpers) is StandInsLiveC.cpp; the game UI draws and drags the
// visual ones itself (game/GameGui.cpp, game/Adornments.cpp, scene/NavMesh.cpp).
#include "StandInsLive.h"
#include "LuaApi.h"
#include "Luau.h"
#include "../core/Log.h"

#include <string>

namespace StandInsLive {

void pushFunctions(lua_State* L);   // StandInsLiveC.cpp

namespace {

const char* kLua = R"LUA(
local GET, SET, methods, C = ...

-- ===== helpers =========================================================================

local function classOf(o)
    local ok, c = pcall(function() return o.ClassName end)
    return ok and c or nil
end
local function isClass(name) return function(o) return classOf(o) == name end end
local function isA(o, c)
    local ok, r = pcall(function() return o:IsA(c) end)
    return ok and r
end
local function alive(o)
    local ok = pcall(function() return o.Parent end)
    return ok
end
local function parentOf(o)
    local ok, p = pcall(function() return o.Parent end)
    return ok and p or nil
end
local function enumName(v)
    if v == nil then return nil end
    if type(v) == "string" then return v:match("([^%.]+)$") end
    local ok, n = pcall(function() return v.Name end)
    if ok and type(n) == "string" then return n end
    return tostring(v):match("([^%.]+)$")
end
local function enumItem(kind, name)
    local ok, e = pcall(function() return Enum[kind][name] end)
    if ok and e ~= nil then return e end
    return name
end
local function humanoidOf(model)
    if model == nil then return nil end
    local ok, h = pcall(function() return model:FindFirstChildOfClass("Humanoid") end)
    if ok and h then return h end
    ok, h = pcall(function() return model.Humanoid end)
    return ok and h or nil
end

-- A signal made in Lua (Connect / Once / Wait / Fire), like the engine's own.
local function newSignal()
    local sig, list = {}, {}
    function sig:Connect(fn)
        local c = { Connected = true }
        function c:Disconnect() self.Connected = false end
        c.disconnect = c.Disconnect
        list[#list + 1] = { c, fn }
        return c
    end
    sig.connect = sig.Connect
    sig.ConnectParallel = sig.Connect
    function sig:Once(fn)
        local c
        c = sig:Connect(function(...) c:Disconnect() fn(...) end)
        return c
    end
    function sig:Wait()
        local done, args = false, nil
        local c
        c = sig:Connect(function(...) args = table.pack(...); done = true; c:Disconnect() end)
        while not done do task.wait() end
        return table.unpack(args, 1, args.n)
    end
    sig.wait = sig.Wait
    function sig:Fire(...)
        local keep = {}
        for _, e in ipairs(list) do
            if e[1].Connected then keep[#keep + 1] = e; task.spawn(e[2], ...) end
        end
        list = keep
    end
    function sig:HasConnections() for _, e in ipairs(list) do if e[1].Connected then return true end end return false end
    return sig
end

-- Each object's own signals, made the first time a script asks.
local signals = setmetatable({}, { __mode = "k" })
local function signalOf(o, name)
    local t = signals[o]
    if not t then t = {} signals[o] = t end
    local s = t[name]
    if not s then s = newSignal() t[name] = s end
    return s
end
local function fire(o, name, ...)
    local t = signals[o]
    if t and t[name] then t[name]:Fire(...) end
end

-- Lua-only state per object (what a script set that has no attribute of its own).
local state = setmetatable({}, { __mode = "k" })
local function own(o)
    local t = state[o]
    if not t then t = {} state[o] = t end
    return t
end

-- Members of a class: obj.Name (a property or signal) and obj:Name(...) (a method), chained
-- after whoever had the name before.
local function get(name, test, fn)
    local old = GET[name]
    GET[name] = function(self)
        if test(self) then return true, fn(self) end
        if old then return old(self) end
        return false
    end
end
local function set(name, test, fn)
    local old = SET[name]
    SET[name] = function(self, v)
        if test(self) then fn(self, v) return true end
        if old then return old(self, v) end
        return false
    end
end
local function method(name, test, fn)
    local old = methods[name]
    methods[name] = function(self, ...)
        if test(self) then return fn(self, ...) end
        if old then return old(self, ...) end
        error(name .. " is not a valid member of " .. tostring(classOf(self)), 2)
    end
    local oldGet = GET[name]
    GET[name] = function(self)
        if test(self) then return true, methods[name] end
        if oldGet then return oldGet(self) end
        return false
    end
end
local function event(name, test) get(name, test, function(self) return signalOf(self, name) end) end

-- ===== keeping track of the stand-ins in the game ======================================

local handlers = {}     -- class -> function(obj, dt) run every frame for each one
local live = setmetatable({}, { __mode = "k" })   -- obj -> class
local function watch(o)
    local c = classOf(o)
    if c and handlers[c] and not live[o] then live[o] = c end
end
local function watchTree(root)
    if root == nil then return end
    watch(root)
    local ok, list = pcall(function() return root:GetDescendants() end)
    if ok then for _, d in ipairs(list) do watch(d) end end
end
do  -- new ones from Instance.new and :Clone()
    local new = Instance.new
    Instance.new = function(cls, parent)
        local o = new(cls, parent)
        if handlers[cls] then live[o] = cls end
        return o
    end
    local clone = methods.Clone
    if clone then
        methods.Clone = function(self, ...)
            local c = clone(self, ...)
            if c ~= nil then watchTree(c) end
            return c
        end
    end
end

-- ===== events the game UI raises (UIDragDetector, Handles, HandleAdornments) ============

local faceEvent = { MouseButton1Down = true, MouseButton1Up = true, MouseEnter = true, MouseLeave = true, MouseDrag = true }
local function pump()
    for _, e in ipairs(C.events()) do
        local o = e.object
        if o ~= nil then
            local c = classOf(o)
            if c == "UIDragDetector" then
                fire(o, e.name, Vector2.new(e.a, e.b))
            elseif c == "Handles" and faceEvent[e.name] then
                local face = enumItem("NormalId", e.text)
                if e.name == "MouseDrag" then fire(o, e.name, face, e.a) else fire(o, e.name, face) end
            elseif c == "ArcHandles" and faceEvent[e.name] then
                local axis = enumItem("Axis", e.text)
                if e.name == "MouseDrag" then fire(o, e.name, axis, e.a, e.b) else fire(o, e.name, axis) end
            else
                fire(o, e.name)
            end
        end
    end
end
local isDragDetector = isClass("UIDragDetector")
for _, n in ipairs({ "DragStart", "DragContinue", "DragEnd" }) do event(n, isDragDetector) end
local function isHandles(o) local c = classOf(o) return c == "Handles" or c == "ArcHandles" end
local function isHandleAdornment(o) local c = classOf(o) return c ~= nil and c:find("HandleAdornment") ~= nil end
for _, n in ipairs({ "MouseButton1Down", "MouseButton1Up", "MouseEnter", "MouseLeave", "MouseDrag" }) do
    event(n, function(o) return isHandles(o) or (n ~= "MouseDrag" and isHandleAdornment(o)) end)
end

-- ===== WireframeHandleAdornment: lines in its own space ================================

local function isWire(o) return classOf(o) == "WireframeHandleAdornment" end
local function wireLines(o) local t = own(o) t.lines = t.lines or {} return t.lines end
local function saveWire(o)
    local parts = {}
    for _, l in ipairs(wireLines(o)) do
        parts[#parts + 1] = string.format("%g %g %g %g %g %g", l[1].X, l[1].Y, l[1].Z, l[2].X, l[2].Y, l[2].Z)
    end
    C.setRaw(o, "Lines", table.concat(parts, ";"))
end
method("AddLine", isWire, function(self, a, b) table.insert(wireLines(self), { a, b }) saveWire(self) end)
method("AddLines", isWire, function(self, pts)
    for i = 1, #pts - 1, 2 do table.insert(wireLines(self), { pts[i], pts[i + 1] }) end
    saveWire(self)
end)
method("AddPath", isWire, function(self, pts, loop)
    for i = 1, #pts - 1 do table.insert(wireLines(self), { pts[i], pts[i + 1] }) end
    if loop and #pts > 2 then table.insert(wireLines(self), { pts[#pts], pts[1] }) end
    saveWire(self)
end)
method("AddText", isWire, function() end)   -- (words in 3D aren't drawn; the lines are)
method("Clear", isWire, function(self) own(self).lines = {} saveWire(self) end)

-- ===== Path2D: a line through points in the UI =========================================

if Path2DControlPoint == nil then
    local meta = { __type = "Path2DControlPoint" }
    meta.__index = meta
    meta.__tostring = function(p) return "Path2DControlPoint(" .. tostring(p.Position) .. ")" end
    Path2DControlPoint = {}
    function Path2DControlPoint.new(position, left, right)
        return setmetatable({ Position = position or UDim2.new(), LeftTangent = left or UDim2.new(), RightTangent = right or UDim2.new() }, meta)
    end
end
local function isPath2D(o) return classOf(o) == "Path2D" end
local function pathPoints(o) local t = own(o) t.points = t.points or {} return t.points end
local function savePath(o)
    local parts = {}
    for _, p in ipairs(pathPoints(o)) do
        local a, l, r = p.Position, p.LeftTangent, p.RightTangent
        parts[#parts + 1] = string.format("%g %g %g %g %g %g %g %g %g %g %g %g",
            a.X.Scale, a.X.Offset, a.Y.Scale, a.Y.Offset, l.X.Scale, l.X.Offset, l.Y.Scale, l.Y.Offset,
            r.X.Scale, r.X.Offset, r.Y.Scale, r.Y.Offset)
    end
    C.setRaw(o, "Points", table.concat(parts, ";"))
end
method("SetControlPoints", isPath2D, function(self, pts) own(self).points = table.clone(pts or {}) savePath(self) end)
method("GetControlPoints", isPath2D, function(self) return table.clone(pathPoints(self)) end)
method("GetControlPoint", isPath2D, function(self, i) return pathPoints(self)[i] end)
method("GetMaxControlPoints", isPath2D, function() return 1024 end)
method("InsertControlPoint", isPath2D, function(self, i, p) table.insert(pathPoints(self), math.clamp(i, 1, #pathPoints(self) + 1), p) savePath(self) end)
method("RemoveControlPoint", isPath2D, function(self, i) table.remove(pathPoints(self), i) savePath(self) end)
method("UpdateControlPoint", isPath2D, function(self, i, p) pathPoints(self)[i] = p savePath(self) end)
method("ReplaceControlPoint", isPath2D, function(self, i, p) pathPoints(self)[i] = p savePath(self) end)
-- Points on the curve, from 0 (the first point) to 1 (the last), as UDim2s.
local function udimLerp(a, b, t)
    return UDim2.new(a.X.Scale + (b.X.Scale - a.X.Scale) * t, a.X.Offset + (b.X.Offset - a.X.Offset) * t,
                     a.Y.Scale + (b.Y.Scale - a.Y.Scale) * t, a.Y.Offset + (b.Y.Offset - a.Y.Offset) * t)
end
local function udimAdd(a, b) return UDim2.new(a.X.Scale + b.X.Scale, a.X.Offset + b.X.Offset, a.Y.Scale + b.Y.Scale, a.Y.Offset + b.Y.Offset) end
method("GetPositionOnCurve", isPath2D, function(self, t)
    local pts = pathPoints(self)
    if #pts == 0 then return UDim2.new() end
    if #pts == 1 then return pts[1].Position end
    t = math.clamp(t or 0, 0, 1) * (#pts - 1)
    local i = math.min(#pts - 1, math.floor(t) + 1)
    local u = t - (i - 1)
    local p0, p3 = pts[i].Position, pts[i + 1].Position
    local p1, p2 = udimAdd(p0, pts[i].RightTangent), udimAdd(p3, pts[i + 1].LeftTangent)
    local a, b, c = udimLerp(p0, p1, u), udimLerp(p1, p2, u), udimLerp(p2, p3, u)
    return udimLerp(udimLerp(a, b, u), udimLerp(b, c, u), u)
end)
method("GetPositionOnCurveArcLength", isPath2D, function(self, t) return self:GetPositionOnCurve(t) end)
method("GetTangentOnCurve", isPath2D, function(self, t)
    local a, b = self:GetPositionOnCurve(math.max(0, (t or 0) - 0.01)), self:GetPositionOnCurve(math.min(1, (t or 0) + 0.01))
    return Vector2.new(b.X.Offset - a.X.Offset + (b.X.Scale - a.X.Scale) * 100, b.Y.Offset - a.Y.Offset + (b.Y.Scale - a.Y.Scale) * 100).Unit
end)
method("GetTangentOnCurveArcLength", isPath2D, function(self, t) return self:GetTangentOnCurve(t) end)

-- ===== UIPageLayout: pages ==============================================================

local function isPageLayout(o) return classOf(o) == "UIPageLayout" end
local function pagesOf(layout)
    local parent = parentOf(layout)
    local list = {}
    if parent == nil then return list end
    for _, c in ipairs(parent:GetChildren()) do
        if isA(c, "GuiObject") and c.Visible then list[#list + 1] = c end
    end
    local byName = enumName(layout.SortOrder) == "Name"
    local order = {}
    for i, c in ipairs(list) do order[c] = i end
    table.sort(list, function(a, b)
        if byName then if a.Name ~= b.Name then return a.Name < b.Name end
        else
            local la, lb = a.LayoutOrder or 0, b.LayoutOrder or 0
            if la ~= lb then return la < lb end
        end
        return order[a] < order[b]
    end)
    return list
end
local function pageIndex(layout)
    local pages, cur = pagesOf(layout), layout.CurrentPage
    for i, p in ipairs(pages) do if p == cur then return i, pages end end
    return 1, pages
end
local function jumpTo(layout, i)
    local pages = pagesOf(layout)
    if #pages == 0 then return end
    if layout.Circular then i = ((i - 1) % #pages) + 1 end
    i = math.clamp(i, 1, #pages)
    layout.CurrentPage = pages[i]
end
method("Next", isPageLayout, function(self) local i = pageIndex(self) jumpTo(self, i + 1) end)
method("Previous", isPageLayout, function(self) local i = pageIndex(self) jumpTo(self, i - 1) end)
method("JumpTo", isPageLayout, function(self, page)
    local pages = pagesOf(self)
    for i, p in ipairs(pages) do if p == page then jumpTo(self, i) return end end
end)
method("JumpToIndex", isPageLayout, function(self, i) jumpTo(self, (tonumber(i) or 0) + 1) end)   -- (0 is the first page, like Roblox)
for _, n in ipairs({ "PageEnter", "PageLeave", "Stopped" }) do event(n, isPageLayout) end
handlers.UIPageLayout = function(o)
    local t = own(o)
    local cur = o.CurrentPage
    if cur ~= t.page then
        if t.page ~= nil then fire(o, "PageLeave", t.page) end
        if cur ~= nil then fire(o, "PageEnter", cur) end
        t.page = cur
        local token = {}
        t.token = token
        task.delay(o.Animated and o.TweenTime or 0, function() if t.token == token then fire(o, "Stopped", cur) end end)
    end
end

-- ===== Accessories and clothing on characters ==========================================

local function attachAccessory(acc, character)
    local handle = acc:FindFirstChild("Handle")
    if handle == nil or not isA(handle, "BasePart") then return end
    local own_ = own(acc)
    if own_.weld then pcall(function() own_.weld:Destroy() end) own_.weld = nil end
    -- An Attachment in the Handle that matches one on the body (HatAttachment, HairAttachment...).
    local target, mine
    for _, a in ipairs(handle:GetChildren()) do
        if classOf(a) == "Attachment" then
            local found = character:FindFirstChild(a.Name, true)
            if found and classOf(found) == "Attachment" and not found:IsDescendantOf(acc) then target, mine = found, a break end
        end
    end
    local bodyPart
    if target then
        bodyPart = target.Parent
        handle.CFrame = target.WorldCFrame * mine.CFrame:Inverse()
    else   -- the old way: AttachmentPoint, on top of the head
        bodyPart = character:FindFirstChild("Head")
        if bodyPart == nil then return end
        local top = CFrame.new(0, bodyPart.Size.Y * 0.5, 0)
        handle.CFrame = bodyPart.CFrame * top * acc.AttachmentPoint:Inverse()
    end
    handle.Anchored = false
    handle.CanCollide = false
    local w = Instance.new("WeldConstraint")
    w.Name = "AccessoryWeld"
    w.Part0 = handle
    w.Part1 = bodyPart
    w.Parent = handle
    own_.weld = w
end
local function accessoryTick(o)
    local t = own(o)
    local p = parentOf(o)
    if p == t.parent then return end
    t.parent = p
    if p ~= nil and humanoidOf(p) then attachAccessory(o, p)
    elseif t.weld then pcall(function() t.weld:Destroy() end) t.weld = nil end
end
handlers.Accessory = accessoryTick
handlers.Accoutrement = accessoryTick
method("AddAccessory", function(o) return classOf(o) == "Humanoid" end, function(self, acc)
    acc.Parent = self.Parent
    accessoryTick(acc)
end)

local clothingKey = { Shirt = { "shirtImage", "ShirtTemplate" }, Pants = { "pantsImage", "PantsTemplate" },
                      ShirtGraphic = { "tshirtImage", "Graphic" } }
local function clothingTick(o)
    local c = clothingKey[classOf(o)]
    local t = own(o)
    local p = parentOf(o)
    local id = o[c[2]]
    if p == t.parent and id == t.id then return end
    if t.parent ~= nil and t.parent ~= p and humanoidOf(t.parent) and alive(t.parent) then
        pcall(C.setLook, t.parent, c[1], "")   -- taken off
    end
    t.parent, t.id = p, id
    if p ~= nil and humanoidOf(p) then pcall(C.setLook, p, c[1], id) end
end
handlers.Shirt = clothingTick
handlers.Pants = clothingTick
handlers.ShirtGraphic = clothingTick

-- CharacterMesh: a mesh on one body part of a B6 character (a SpecialMesh in it).
local meshParts = { Head = "Head", Torso = "Torso", LeftArm = "Left Arm", RightArm = "Right Arm",
                    LeftLeg = "Left Leg", RightLeg = "Right Leg" }
handlers.CharacterMesh = function(o)
    local t = own(o)
    local p = parentOf(o)
    local key = tostring(enumName(o.BodyPart)) .. ":" .. tostring(o.MeshId) .. ":" .. tostring(o.BaseTextureId)
    if p == t.parent and key == t.key then return end
    if t.mesh then pcall(function() t.mesh:Destroy() end) t.mesh = nil end
    t.parent, t.key = p, key
    if p == nil or not humanoidOf(p) then return end
    local limb = p:FindFirstChild(meshParts[enumName(o.BodyPart)] or "")
    if limb == nil or (tonumber(o.MeshId) or 0) <= 0 then return end
    local ok, m = pcall(function()
        local m = Instance.new("SpecialMesh")
        m.Name = "CharacterMesh"
        m.MeshType = "FileMesh"
        m.MeshId = "rbxassetid://" .. tostring(o.MeshId)
        if (tonumber(o.BaseTextureId) or 0) > 0 then m.TextureId = "rbxassetid://" .. tostring(o.BaseTextureId) end
        m.Parent = limb
        return m
    end)
    if ok then t.mesh = m end
end

-- ===== old-style animations: KeyframeSequence, and CurveAnimation =======================

local function sortedKeyframes(seq)
    local list = {}
    for _, k in ipairs(seq:GetChildren()) do if classOf(k) == "Keyframe" then list[#list + 1] = k end end
    table.sort(list, function(a, b) return a.Time < b.Time end)
    return list
end
local function isSeq(o) return classOf(o) == "KeyframeSequence" end
local function isKeyframe(o) return classOf(o) == "Keyframe" end
local function isPose(o) local c = classOf(o) return c == "Pose" or c == "NumberPose" end
method("AddKeyframe", isSeq, function(self, k) k.Parent = self end)
method("RemoveKeyframe", isSeq, function(self, k) if k.Parent == self then k.Parent = nil end end)
method("GetKeyframes", isSeq, function(self) return sortedKeyframes(self) end)
method("AddPose", isKeyframe, function(self, p) p.Parent = self end)
method("RemovePose", isKeyframe, function(self, p) if p.Parent == self then p.Parent = nil end end)
method("GetPoses", isKeyframe, function(self)
    local out = {}
    for _, c in ipairs(self:GetChildren()) do if isPose(c) then out[#out + 1] = c end end
    return out
end)
method("AddMarker", isKeyframe, function(self, m) m.Parent = self end)
method("RemoveMarker", isKeyframe, function(self, m) if m.Parent == self then m.Parent = nil end end)
method("GetMarkers", isKeyframe, function(self)
    local out = {}
    for _, c in ipairs(self:GetChildren()) do if classOf(c) == "KeyframeMarker" then out[#out + 1] = c end end
    return out
end)
method("AddSubPose", isPose, function(self, p) p.Parent = self end)
method("RemoveSubPose", isPose, function(self, p) if p.Parent == self then p.Parent = nil end end)
method("GetSubPoses", isPose, function(self)
    local out = {}
    for _, c in ipairs(self:GetChildren()) do if isPose(c) then out[#out + 1] = c end end
    return out
end)

-- --- curves (FloatCurve keys and friends) ---
local function keyType(name)
    local meta = { __type = name }
    meta.__index = meta
    meta.__tostring = function(k) return name .. "(" .. tostring(k.Time) .. ", " .. tostring(k.Value) .. ")" end
    return meta
end
local floatKeyMeta, rotKeyMeta = keyType("FloatCurveKey"), keyType("RotationCurveKey")
if FloatCurveKey == nil then
    FloatCurveKey = { new = function(time, value, interp)
        return setmetatable({ Time = time or 0, Value = value or 0, Interpolation = interp or "Cubic", LeftTangent = nil, RightTangent = nil }, floatKeyMeta)
    end }
end
if RotationCurveKey == nil then
    RotationCurveKey = { new = function(time, value, interp)
        return setmetatable({ Time = time or 0, Value = value or CFrame.new(), Interpolation = interp or "Linear" }, rotKeyMeta)
    end }
end
local function isFloatCurve(o) return classOf(o) == "FloatCurve" end
local function isRotCurve(o) return classOf(o) == "RotationCurve" end
local function isCurve(o) return isFloatCurve(o) or isRotCurve(o) end
local function curveKeys(o) local t = own(o) t.keys = t.keys or {} return t.keys end
method("InsertKey", isCurve, function(self, key)
    local keys = curveKeys(self)
    for i, k in ipairs(keys) do
        if math.abs(k.Time - key.Time) < 1e-6 then keys[i] = key return true, i end
    end
    keys[#keys + 1] = key
    table.sort(keys, function(a, b) return a.Time < b.Time end)
    for i, k in ipairs(keys) do if k == key then return true, i end end
    return true, #keys
end)
method("GetKeys", isCurve, function(self) return table.clone(curveKeys(self)) end)
method("SetKeys", isCurve, function(self, keys)
    own(self).keys = table.clone(keys or {})
    table.sort(own(self).keys, function(a, b) return a.Time < b.Time end)
    return #own(self).keys
end)
method("GetKeyAtIndex", isCurve, function(self, i) return curveKeys(self)[i] end)
method("RemoveKeyAtIndex", isCurve, function(self, i, count)
    local keys = curveKeys(self)
    count = count or 1
    local removed = 0
    for _ = 1, count do
        if keys[i] then
            table.remove(keys, i)
            removed = removed + 1
        end
    end
    return removed
end)
method("GetKeyIndicesAtTime", isCurve, function(self, time)
    local keys = curveKeys(self)
    for i, k in ipairs(keys) do
        if math.abs(k.Time - time) < 1e-6 then return { i, i } end
        if k.Time > time then return { i > 1 and i - 1 or nil, i } end
    end
    return { #keys > 0 and #keys or nil, nil }
end)
get("Length", isCurve, function(self) local keys = curveKeys(self) return #keys > 0 and keys[#keys].Time or 0 end)
local function floatAt(curve, t)
    local keys = curveKeys(curve)
    if #keys == 0 then return nil end
    if t <= keys[1].Time then return keys[1].Value end
    for i = 2, #keys do
        local a, b = keys[i - 1], keys[i]
        if t <= b.Time then
            local interp = enumName(a.Interpolation)
            if interp == "Constant" then return a.Value end
            local u = (t - a.Time) / math.max(1e-6, b.Time - a.Time)
            if interp == "Cubic" then u = u * u * (3 - 2 * u) end
            return a.Value + (b.Value - a.Value) * u
        end
    end
    return keys[#keys].Value
end
local function rotAt(curve, t)
    local keys = curveKeys(curve)
    if #keys == 0 then return nil end
    if t <= keys[1].Time then return keys[1].Value end
    for i = 2, #keys do
        local a, b = keys[i - 1], keys[i]
        if t <= b.Time then
            if enumName(a.Interpolation) == "Constant" then return a.Value end
            return a.Value:Lerp(b.Value, (t - a.Time) / math.max(1e-6, b.Time - a.Time))
        end
    end
    return keys[#keys].Value
end
method("GetValueAtTime", isCurve, function(self, t) if isFloatCurve(self) then return floatAt(self, t) end return rotAt(self, t) end)
local function isVecCurve(o) local c = classOf(o) return c == "Vector3Curve" or c == "EulerRotationCurve" end
local function axisCurve(self, name)
    local c = self:FindFirstChild(name)
    if c == nil then c = Instance.new("FloatCurve") c.Name = name c.Parent = self end
    return c
end
method("X", isVecCurve, function(self) return axisCurve(self, "X") end)
method("Y", isVecCurve, function(self) return axisCurve(self, "Y") end)
method("Z", isVecCurve, function(self) return axisCurve(self, "Z") end)
local function vecAt(self, t)
    local out = {}
    for i, n in ipairs({ "X", "Y", "Z" }) do
        local c = self:FindFirstChild(n)
        out[i] = c and floatAt(c, t) or nil
    end
    return out
end
method("GetValueAtTime", function(o) return classOf(o) == "Vector3Curve" end, vecAt)
method("GetAnglesAtTime", function(o) return classOf(o) == "EulerRotationCurve" end, vecAt)
method("GetRotationAtTime", function(o) return classOf(o) == "EulerRotationCurve" end, function(self, t)
    local a = vecAt(self, t)
    return CFrame.Angles(a[1] or 0, a[2] or 0, a[3] or 0)
end)
local function isMarkerCurve(o) return classOf(o) == "MarkerCurve" end
method("InsertMarkerAtTime", isMarkerCurve, function(self, time, marker)
    local keys = curveKeys(self)
    keys[#keys + 1] = { Time = time, Value = marker }
    table.sort(keys, function(a, b) return a.Time < b.Time end)
    return true, #keys
end)
method("GetMarkers", isMarkerCurve, function(self) return table.clone(curveKeys(self)) end)
method("GetMarkerAtIndex", isMarkerCurve, function(self, i) return curveKeys(self)[i] end)
method("RemoveMarkerAtIndex", isMarkerCurve, function(self, i) if curveKeys(self)[i] then table.remove(curveKeys(self), i) return 1 end return 0 end)

-- The keyframes of a KeyframeSequence or a CurveAnimation, as the engine takes them.
local function posesOf(container, into)
    for _, c in ipairs(container:GetChildren()) do
        if classOf(c) == "Pose" then
            into[c.Name] = { cf = c.CFrame, weight = c.Weight, style = enumName(c.EasingStyle), dir = enumName(c.EasingDirection) }
        end
        posesOf(c, into)
    end
end
local function curveKeyframes(anim)
    -- Every part's Position (Vector3Curve) and Rotation (EulerRotationCurve / RotationCurve),
    -- sampled at every key time any of them has.
    local tracks, times, seen = {}, {}, {}
    local function addTimes(curve)
        for _, k in ipairs(curveKeys(curve)) do
            if not seen[k.Time] then seen[k.Time] = true times[#times + 1] = k.Time end
        end
    end
    local function walk(folder)
        for _, c in ipairs(folder:GetChildren()) do
            local cls = classOf(c)
            if cls == "Folder" or cls == "Model" or cls == "Configuration" then
                local pos, rot = c:FindFirstChild("Position"), c:FindFirstChild("Rotation")
                if pos or rot then
                    tracks[#tracks + 1] = { name = c.Name, pos = pos, rot = rot }
                    for _, curve in ipairs({ pos, rot }) do
                        if curve then
                            if isCurve(curve) then addTimes(curve) end
                            for _, axis in ipairs(curve:GetChildren()) do if isFloatCurve(axis) then addTimes(axis) end end
                        end
                    end
                end
                walk(c)
            end
        end
    end
    walk(anim)
    table.sort(times)
    local keys = {}
    for _, t in ipairs(times) do
        local poses = {}
        for _, tr in ipairs(tracks) do
            local p = Vector3.zero
            if tr.pos then local v = vecAt(tr.pos, t) p = Vector3.new(v[1] or 0, v[2] or 0, v[3] or 0) end
            local r = CFrame.new()
            if tr.rot then
                if isRotCurve(tr.rot) then r = rotAt(tr.rot, t) or r
                else local a = vecAt(tr.rot, t) r = CFrame.Angles(a[1] or 0, a[2] or 0, a[3] or 0) end
            end
            poses[tr.name] = { cf = CFrame.new(p) * r, weight = 1, style = "Linear", dir = "In" }
        end
        keys[#keys + 1] = { time = t, name = "Keyframe", poses = poses }
    end
    return keys
end
local function keyframesOf(anim)
    if classOf(anim) == "CurveAnimation" then return curveKeyframes(anim) end
    local keys = {}
    for _, k in ipairs(sortedKeyframes(anim)) do
        local poses = {}
        posesOf(k, poses)
        local name = k.Name
        for _, m in ipairs(k:GetChildren()) do if classOf(m) == "KeyframeMarker" then name = m.Name break end end
        keys[#keys + 1] = { time = k.Time, name = name, poses = poses }
    end
    return keys
end

local registered, nextId = {}, 0
local function register(seq)
    for id, s in pairs(registered) do if s == seq then return id end end
    nextId += 1
    local id = "rbxassetid://gbkfs" .. nextId
    registered[id] = seq
    return id
end
local Provider = { Name = "KeyframeSequenceProvider", ClassName = "KeyframeSequenceProvider" }
function Provider:RegisterKeyframeSequence(seq)
    local c = classOf(seq)
    if c ~= "KeyframeSequence" and c ~= "CurveAnimation" then error("RegisterKeyframeSequence needs a KeyframeSequence or CurveAnimation", 2) end
    return register(seq)
end
Provider.RegisterActiveKeyframeSequence = Provider.RegisterKeyframeSequence
function Provider:GetKeyframeSequenceAsync(id)
    local s = registered[tostring(id)]
    if s == nil then error("GetKeyframeSequenceAsync: only animations registered in this game (RegisterKeyframeSequence) can be read back here", 2) end
    return s:Clone()
end
Provider.GetKeyframeSequence = Provider.GetKeyframeSequenceAsync
function Provider:GetMemStats() return {} end
function Provider:GetAnimations() error("GetAnimations: animations aren't listed by user here", 2) end
function Provider:IsA(c) return c == "KeyframeSequenceProvider" or c == "Instance" end
__gb_moreServices.KeyframeSequenceProvider = Provider

-- Animation.AnimationId = an id RegisterKeyframeSequence gave: the Animation plays it.
local function aCharacter()
    local ok, plr = pcall(function() return game:GetService("Players").LocalPlayer end)
    if ok and plr then local ch = plr.Character if ch then return ch end end
    for _, c in ipairs(workspace:GetChildren()) do if classOf(c) == "Model" and humanoidOf(c) then return c end end
    return nil
end
local function isAnimation(o) return classOf(o) == "Animation" end
set("AnimationId", isAnimation, function(self, id)
    id = tostring(id or "")
    C.setRaw(self, "AnimationId", id)
    local seq = registered[id]
    if seq == nil then return end
    local priority = enumName(seq.Priority) or "Action"
    C.setAnimSource(self, C.robloxClip(keyframesOf(seq), seq.Loop, priority, aCharacter()))
end)

-- ===== Dialog: NPCs that talk ===========================================================

local toneColor = { Neutral = Color3.fromRGB(45, 105, 200), Friendly = Color3.fromRGB(40, 150, 70), Enemy = Color3.fromRGB(190, 45, 45) }
local purposeText = { Help = "Talk", Quest = "Quest", Shop = "Shop" }
local isDialog = isClass("Dialog")
event("DialogChoiceSelected", isDialog)
method("GetCurrentPlayers", isDialog, function(self)
    local out = {}
    for p in pairs(own(self).talking or {}) do out[#out + 1] = p end
    return out
end)
local function dialogPart(d)
    local p = parentOf(d)
    if p == nil then return nil end
    if isA(p, "BasePart") then return p end
    if classOf(p) == "Model" then return p:FindFirstChild("Head") or p.PrimaryPart end
    return nil
end
local function closeDialog(d)
    local t = own(d)
    if t.gui then pcall(function() t.gui:Destroy() end) t.gui = nil end
    t.talking = {}
    pcall(function() d.InUse = false end)
end
local function openDialog(d, player, prompt, choicesFrom)
    local t = own(d)
    if t.gui then pcall(function() t.gui:Destroy() end) end
    local okG, playerGui = pcall(function() return player.PlayerGui end)
    if not okG then playerGui = nil end
    if playerGui == nil then return end
    t.talking = { [player] = true }
    pcall(function() d.InUse = true end)
    local gui = Instance.new("ScreenGui")
    gui.Name = "GBDialog"
    local frame = Instance.new("Frame")
    frame.AnchorPoint = Vector2.new(0.5, 1)
    frame.Position = UDim2.new(0.5, 0, 1, -24)
    frame.Size = UDim2.new(0, 460, 0, 0)
    frame.AutomaticSize = "Y"
    frame.BackgroundColor3 = Color3.fromRGB(250, 250, 252)
    frame.Parent = gui
    local corner = Instance.new("UICorner") corner.CornerRadius = UDim.new(0, 10) corner.Parent = frame
    local pad = Instance.new("UIPadding")
    pad.PaddingTop, pad.PaddingBottom = UDim.new(0, 10), UDim.new(0, 10)
    pad.PaddingLeft, pad.PaddingRight = UDim.new(0, 12), UDim.new(0, 12)
    pad.Parent = frame
    local list = Instance.new("UIListLayout") list.Padding = UDim.new(0, 6) list.SortOrder = "LayoutOrder" list.Parent = frame
    local who = Instance.new("TextLabel")
    local part = dialogPart(d)
    who.Text = part and part.Parent and part.Parent ~= workspace and part.Parent.Name or (part and part.Name or "")
    who.Size = UDim2.new(1, 0, 0, 18)
    who.BackgroundTransparency = 1
    who.TextXAlignment = "Left"
    who.TextColor3 = toneColor[enumName(d.Tone)] or toneColor.Neutral
    who.TextSize = 15
    who.LayoutOrder = 0
    who.Parent = frame
    local said = Instance.new("TextLabel")
    said.Text = prompt ~= "" and prompt or "..."
    said.TextWrapped = true
    said.Size = UDim2.new(1, 0, 0, 0)
    said.AutomaticSize = "Y"
    said.BackgroundTransparency = 1
    said.TextXAlignment = "Left"
    said.TextColor3 = Color3.fromRGB(30, 30, 35)
    said.TextSize = 17
    said.LayoutOrder = 1
    said.Parent = frame
    local order = 2
    local function button(text, onClick)
        local b = Instance.new("TextButton")
        b.Text = text
        b.Size = UDim2.new(1, 0, 0, 30)
        b.BackgroundColor3 = toneColor[enumName(d.Tone)] or toneColor.Neutral
        b.TextColor3 = Color3.new(1, 1, 1)
        b.TextSize = 16
        b.LayoutOrder = order
        order += 1
        local c = Instance.new("UICorner") c.CornerRadius = UDim.new(0, 6) c.Parent = b
        b.Parent = frame
        b.MouseButton1Click:Connect(onClick)
    end
    local goodbye, showGoodbye = d.GoodbyeDialog, true
    if choicesFrom ~= d then goodbye, showGoodbye = choicesFrom.GoodbyeDialog, choicesFrom.GoodbyeChoiceActive end
    for _, choice in ipairs(choicesFrom:GetChildren()) do
        if classOf(choice) == "DialogChoice" then
            button(choice.UserDialog ~= "" and choice.UserDialog or choice.Name, function()
                fire(d, "DialogChoiceSelected", player, choice)
                openDialog(d, player, choice.ResponseDialog, choice)
            end)
        end
    end
    if showGoodbye then button(goodbye ~= "" and goodbye or "Goodbye", function() closeDialog(d) end) end
    gui.Parent = playerGui
    t.gui = gui
end
handlers.Dialog = function(d)
    local t = own(d)
    local part = dialogPart(d)
    if part ~= t.part then
        if t.prompt then pcall(function() t.prompt:Destroy() end) t.prompt = nil end
        t.part = part
        if part then
            local pp = Instance.new("ProximityPrompt")
            pp.Name = "DialogPrompt"
            pp.RequiresLineOfSight = false
            pp.Parent = part
            pp.Triggered:Connect(function(player)
                if d.InUse and enumName(d.BehaviorType) ~= "MultiplePlayers" and not (own(d).talking or {})[player] then return end
                openDialog(d, player, d.InitialPrompt, d)
            end)
            t.prompt = pp
        end
    end
    if t.prompt then
        t.prompt.ActionText = purposeText[enumName(d.Purpose)] or "Talk"
        t.prompt.ObjectText = part and part.Parent and part.Parent ~= workspace and part.Parent.Name or ""
        t.prompt.MaxActivationDistance = math.max(4, (d.ConversationDistance or 25) * 0.5)
    end
    -- Walked away: the talk ends (ConversationDistance, in our half-size studs).
    if t.gui and part then
        for player in pairs(t.talking or {}) do
            local ch = player.Character
            local root = ch and (ch:FindFirstChild("HumanoidRootPart") or ch:FindFirstChild("Head"))
            if root == nil or (root.Position - part.Position).Magnitude > (d.ConversationDistance or 25) * 0.5 + 4 then closeDialog(d) break end
        end
    end
end

-- ===== chat: TextChannel, TextChatCommand, message properties ==========================

local commands = setmetatable({}, { __mode = "k" })
handlers.TextChatCommand = function(o) commands[o] = true end
local isCommand = isClass("TextChatCommand")
event("Triggered", isCommand)
local function commandFor(text)
    local word = (text:match("^(%S+)") or ""):lower()
    for o, cls in pairs(live) do if cls == "TextChatCommand" then commands[o] = true end end
    for cmd in pairs(commands) do
        if alive(cmd) and cmd.Enabled and parentOf(cmd) ~= nil then
            local a, b = (cmd.PrimaryAlias or ""):lower(), (cmd.SecondaryAlias or ""):lower()
            if (a ~= "" and word == a) or (b ~= "" and word == b) then return cmd end
        end
    end
    return nil
end
function __gb_isChatCommand(text) return commandFor(text) ~= nil end
local channels = setmetatable({}, { __mode = "k" })
handlers.TextChannel = function(o) channels[o] = true end
local isChannel = isClass("TextChannel")
event("MessageReceived", isChannel)
local function textSourceFor(name)
    local ok, players = pcall(function() return game:GetService("Players"):GetPlayers() end)
    local userId = 0
    if ok then for _, p in ipairs(players) do if p.Name == name then userId = p.UserId break end end end
    return { ClassName = "TextSource", Name = name, UserId = userId, CanSend = true }
end
local incoming   -- TextChatService.OnIncomingMessage
local function messageFor(name, text, channel)
    return { ClassName = "TextChatMessage", Text = text, PrefixText = "", Translation = "", Status = "Success",
             TextSource = textSourceFor(name), TextChannel = channel, Timestamp = DateTime and DateTime.now() or os.time(),
             MessageId = tostring(math.random(1, 2 ^ 30)), Metadata = "" }
end
method("SendAsync", isChannel, function(self, text)
    C.say(tostring(text))
    return messageFor("", tostring(text), self)
end)
method("AddUserAsync", isChannel, function(self, userId) return textSourceFor(tostring(userId)), true end)
method("SetDirectChatRequester", isChannel, function() end)
do
    local chatted = __gb_chatted
    if chatted then
        __gb_chatted = function(name, text)
            local cmd = commandFor(text)
            if cmd then fire(cmd, "Triggered", textSourceFor(name), text) end
            for ch in pairs(channels) do if alive(ch) then fire(ch, "MessageReceived", messageFor(name, text, ch)) end end
            return chatted(name, text)
        end
    end
end
-- What a line shows (OnIncomingMessage gives back a TextChatMessageProperties).
function __gb_decorateChat(name, text)
    if incoming == nil then return "", text end
    local ok, props = pcall(incoming, messageFor(name, text, nil))
    if not ok or props == nil then return "", text end
    local prefix, newText = "", text
    pcall(function() prefix = props.PrefixText or "" end)
    pcall(function() if props.Text ~= nil and props.Text ~= "" then newText = props.Text end end)
    return prefix, newText
end
local tcs = game:GetService("TextChatService")
local function isTCS(o) return o == tcs end
set("OnIncomingMessage", isTCS, function(_, fn) incoming = fn end)
get("OnIncomingMessage", isTCS, function() return incoming end)
local bubbleAdded
set("OnBubbleAdded", isTCS, function(_, fn) bubbleAdded = fn end)
get("OnBubbleAdded", isTCS, function() return bubbleAdded end)
event("MessageReceived", isTCS)
get("TextChannels", isTCS, function() return tcs:FindFirstChild("TextChannels") end)

-- ===== sensors ==========================================================================

handlers.BuoyancySensor = function(o)
    local part = parentOf(o)
    if part == nil or not isA(part, "BasePart") then return end
    local top = part.Position + Vector3.new(0, part.Size.Y * 0.5, 0)
    local inMid, surface = C.waterAt(part.Position)
    local inTop = C.waterAt(top)
    local bottomIn = C.waterAt(part.Position - Vector3.new(0, part.Size.Y * 0.5, 0))
    o.FullySubmerged = inTop and true or false
    o.TouchingSurface = (bottomIn and not inTop) and true or (inMid and math.abs(surface - part.Position.Y) < part.Size.Y) or false
end
handlers.ControllerPartSensor = function(o)
    local part = parentOf(o)
    if part == nil or not isA(part, "BasePart") then return end
    local dist = o.SearchDistance > 0 and o.SearchDistance or (part.Size.Y * 0.5 + 2)
    local params = RaycastParams.new()
    params.FilterType = Enum.RaycastFilterType.Exclude
    params.FilterDescendantsInstances = { part.Parent ~= workspace and part.Parent or part }
    local hit = workspace:Raycast(part.Position, Vector3.new(0, -dist, 0), params)
    if hit then
        o.SensedPart = hit.Instance
        o.HitFrame = CFrame.new(hit.Position)
        o.HitNormal = hit.Normal
    else
        o.SensedPart = nil
    end
end
local function airDensity()
    local ok, d = pcall(function() return workspace.AirDensity end)
    return ok and tonumber(d) or 0.0012
end
local function wind()
    local ok, w = pcall(function() return workspace.GlobalWind end)
    return ok and typeof(w) == "Vector3" and w or Vector3.zero
end
handlers.AtmosphereSensor = function(o)
    local part = parentOf(o)
    if part == nil or not isA(part, "BasePart") then return end
    o.AirDensity = airDensity()
    o.RelativeWindVelocity = wind() - part.AssemblyLinearVelocity
end
handlers.FluidForceSensor = function(o)
    local part = parentOf(o)
    if part == nil or not isA(part, "BasePart") then return end
    local inWater = C.waterAt(part.Position)
    local rho = inWater and 1 or airDensity()
    local v = part.AssemblyLinearVelocity - (inWater and Vector3.zero or wind())
    local speed = v.Magnitude
    local s = part.Size
    local area = (s.X * s.Y + s.Y * s.Z + s.X * s.Z) / 3
    local force = speed > 1e-4 and (-0.5 * rho * speed * area) * v or Vector3.zero
    o.Force = force
    o.CenterOfPressure = Vector3.zero
    o.Torque = Vector3.zero
end

-- ===== joints that move by themselves ===================================================

handlers.AnimationConstraint = function(o)
    if not o.Enabled then return end
    local a0, a1 = o.Attachment0, o.Attachment1
    if a0 == nil or a1 == nil then return end
    local p1 = a1.Parent
    if p1 == nil or not isA(p1, "BasePart") or p1.Anchored then return end
    if (o.MaxForce or 0) <= 0 and not o.IsKinematic then return end
    p1.CFrame = a0.WorldCFrame * o.Transform * a1.CFrame:Inverse()
    p1.AssemblyLinearVelocity = a0.Parent and a0.Parent.AssemblyLinearVelocity or Vector3.zero
end
handlers.VelocityMotor = function(o, dt)
    local p0, p1 = o.Part0, o.Part1
    if p0 == nil or p1 == nil then return end
    local t = own(o)
    if t.p0 ~= p0 or t.p1 ~= p1 then
        t.p0, t.p1 = p0, p1
        t.rest = p0.CFrame:ToObjectSpace(p1.CFrame)
        t.angle = 0
    end
    local want = o.DesiredAngle or 0
    local step = math.abs(o.MaxVelocity or 0) * dt * 60   -- (MaxVelocity: radians a frame, like Roblox)
    t.angle = t.angle + math.clamp(want - t.angle, -step, step)
    o.CurrentAngle = t.angle
    p1.CFrame = p0.CFrame * CFrame.Angles(0, 0, t.angle) * t.rest
end

-- ===== pathfinding hints: rebake when they change ======================================

local function rebakeTick(o)
    local t = own(o)
    local key = tostring(parentOf(o))
    pcall(function() key = key .. tostring(o.Label) .. tostring(o.PassThrough) end)
    pcall(function() key = key .. tostring(o.Attachment0) .. tostring(o.Attachment1) .. tostring(o.IsBidirectional) end)
    if key ~= t.key then
        t.key = key
        if PathfindingService and PathfindingService.Bake then task.defer(function() pcall(PathfindingService.Bake, PathfindingService) end) end
    end
end
handlers.PathfindingModifier = rebakeTick
handlers.PathfindingLink = rebakeTick

-- ===== the new input system: InputContext > InputAction > InputBinding ==================

local held = {}   -- key / button names held now (from the engine's InputBegan / InputEnded)
local UIS = game:GetService("UserInputService")
local function nameOf(input)
    local k = enumName(input.KeyCode)
    if k and k ~= "Unknown" then return k end
    return enumName(input.UserInputType)
end
UIS.InputBegan:Connect(function(input) local n = nameOf(input) if n then held[n] = true end end)
UIS.InputEnded:Connect(function(input) local n = nameOf(input) if n then held[n] = nil end end)
local function down(key)
    key = enumName(key)
    if key == nil or key == "Unknown" or key == "" then return false end
    if held[key] then return true end
    local ok, r = pcall(function() return UIS:IsKeyDown(key) end)
    return ok and r or false
end
local isAction = isClass("InputAction")
for _, n in ipairs({ "Pressed", "Released", "StateChanged" }) do event(n, isAction) end
method("GetState", isAction, function(self)
    local s = own(self).state
    if s == nil then
        local kind = enumName(self.Type)
        s = (kind == "Direction1D" and 0) or (kind == "Direction2D" and Vector2.zero) or (kind == "Direction3D" and Vector3.zero) or false
    end
    return s
end)
local function setState(a, s)
    local t = own(a)
    if t.state == s then return end
    local was = t.state
    t.state = s
    if type(s) == "boolean" then
        if s and not was then fire(a, "Pressed") elseif not s and was then fire(a, "Released") end
    end
    fire(a, "StateChanged", s)
end
method("Fire", isAction, function(self, s) setState(self, s) end)
handlers.InputAction = function(a)
    local ctx = parentOf(a)
    local enabled = a.Enabled and ctx ~= nil and (classOf(ctx) ~= "InputContext" or ctx.Enabled)
    local kind = enumName(a.Type)
    local bool, x, y = false, 0, 0
    if enabled then
        for _, b in ipairs(a:GetChildren()) do
            if classOf(b) == "InputBinding" then
                local mods = (enumName(b.PrimaryModifier) == "Unknown" or down(b.PrimaryModifier))
                             and (enumName(b.SecondaryModifier) == "Unknown" or down(b.SecondaryModifier))
                local scale = b.Scale or 1
                if mods and down(b.KeyCode) then bool = true; x += scale end
                if down(b.Up) then y += scale end
                if down(b.Down) then y -= scale end
                if down(b.Right) then x += scale end
                if down(b.Left) then x -= scale end
            end
        end
    end
    local v
    if kind == "Direction1D" then v = x + y
    elseif kind == "Direction2D" then v = Vector2.new(x, y)
    elseif kind == "Direction3D" then v = Vector3.new(x, y, 0)
    else v = bool end
    -- Only when the keys change, so a state from :Fire() stays until the player presses something.
    local t = own(a)
    if t.lastKeys == nil then t.lastKeys = tostring(v)   -- (first look: nothing pressed yet)
    elseif tostring(v) ~= t.lastKeys then t.lastKeys = tostring(v) setState(a, v) end
end
-- InputActionLabel: in a TextLabel, it shows the key of the InputAction it's in (or near).
handlers.InputActionLabel = function(o)
    local label = parentOf(o)
    if label == nil or not isA(label, "TextLabel") and not isA(label, "TextButton") then return end
    local action
    local p = label
    while p ~= nil and action == nil do
        for _, c in ipairs(p:GetChildren()) do if classOf(c) == "InputAction" then action = c break end end
        if classOf(p) == "InputAction" then action = p end
        p = parentOf(p)
    end
    if action == nil then return end
    for _, b in ipairs(action:GetChildren()) do
        if classOf(b) == "InputBinding" then
            local k = enumName(b.KeyCode)
            if k and k ~= "Unknown" and label.Text ~= k then label.Text = k end
            return
        end
    end
end

-- ===== LocalizationTable and LocalizationService ========================================

local function isTable(o) return classOf(o) == "LocalizationTable" end
local function entries(o) local t = own(o) t.entries = t.entries or {} return t.entries end
local function findEntry(o, key, source, context)
    for _, e in ipairs(entries(o)) do
        if (key and key ~= "" and e.Key == key) or ((not key or key == "") and e.Source == source and (context == nil or e.Context == context)) then return e end
    end
    return nil
end
method("SetEntries", isTable, function(self, list)
    if type(list) == "string" then list = game:GetService("HttpService"):JSONDecode(list) end
    own(self).entries = table.clone(list or {})
end)
method("GetEntries", isTable, function(self) return table.clone(entries(self)) end)
method("SetEntryValue", isTable, function(self, key, source, context, locale, text)
    local e = findEntry(self, key, source, context)
    if e == nil then e = { Key = key or "", Source = source or "", Context = context or "", Example = "", Values = {} } table.insert(entries(self), e) end
    e.Values = e.Values or {}
    e.Values[locale] = text
end)
method("GetEntryValue", isTable, function(self, key, source, context, locale)
    local e = findEntry(self, key, source, context)
    return e and e.Values and e.Values[locale] or nil
end)
method("RemoveEntry", isTable, function(self, key, source, context)
    for i, e in ipairs(entries(self)) do
        if (key ~= "" and e.Key == key) or (e.Source == source and e.Context == context) then table.remove(entries(self), i) return end
    end
end)
method("RemoveEntryValue", isTable, function(self, key, source, context, locale)
    local e = findEntry(self, key, source, context)
    if e and e.Values then e.Values[locale] = nil end
end)
method("RemoveTargetLocale", isTable, function(self, locale) for _, e in ipairs(entries(self)) do if e.Values then e.Values[locale] = nil end end end)
method("GetContents", isTable, function(self) return game:GetService("HttpService"):JSONEncode(entries(self)) end)
method("SetContents", isTable, function(self, json) own(self).entries = game:GetService("HttpService"):JSONDecode(json) end)
local translatorMeta = { __type = "Translator" }
translatorMeta.__index = translatorMeta
local function lookup(tr, key, source)
    local short = tr.LocaleId:sub(1, 2)
    for _, tbl in ipairs(tr._tables) do
        if alive(tbl) then
            for _, e in ipairs(entries(tbl)) do
                if (key and e.Key == key) or (source and e.Source == source) then
                    local v = e.Values or {}
                    local text = v[tr.LocaleId] or v[short]
                    if text == nil then for loc, t in pairs(v) do if loc:sub(1, 2) == short then text = t break end end end
                    if text then return text end
                    if key and e.Key == key then return e.Source end
                end
            end
        end
    end
    return nil
end
function translatorMeta:Translate(_, text) return lookup(self, nil, tostring(text)) or text end
function translatorMeta:FormatByKey(key, args)
    local text = lookup(self, key, nil)
    if text == nil then error("FormatByKey: no entry with the key '" .. tostring(key) .. "'", 2) end
    if type(args) == "table" then
        text = text:gsub("{([%w_]+)}", function(k) local v = args[k] if v == nil then v = args[tonumber(k)] end return v ~= nil and tostring(v) or "{" .. k .. "}" end)
    end
    return text
end
local function allTables(root)
    local out = {}
    if root then for _, d in ipairs(root:GetDescendants()) do if isTable(d) then out[#out + 1] = d end end end
    return out
end
local locService = game:GetService("LocalizationService")
local function newTranslator(locale, tables) return setmetatable({ LocaleId = locale, _tables = tables }, translatorMeta) end
method("GetTranslator", isTable, function(self, locale) return newTranslator(locale or C.locale(), { self }) end)
local function isLoc(o) return o == locService end
method("GetTranslatorForPlayerAsync", isLoc, function() return newTranslator(C.locale(), allTables(locService)) end)
method("GetTranslatorForPlayer", isLoc, function() return newTranslator(C.locale(), allTables(locService)) end)
method("GetTranslatorForLocaleAsync", isLoc, function(_, locale) return newTranslator(locale, allTables(locService)) end)
method("GetCountryRegionForPlayerAsync", isLoc, function() return "US" end)
method("GetTableEntries", isLoc, function() local out = {} for _, t in ipairs(allTables(locService)) do for _, e in ipairs(entries(t)) do out[#out + 1] = e end end return out end)
get("RobloxLocaleId", isLoc, function() return C.locale() end)
get("SystemLocaleId", isLoc, function() return C.locale() end)
-- The game's UI text in the player's language (AutoLocalize), from the tables in LocalizationService.
local shownAs = setmetatable({}, { __mode = "k" })   -- label -> { original, translated }
local function autoLocalize()
    if C.locale():sub(1, 2) == "en" then return end
    local tables = allTables(locService)
    if #tables == 0 then return end
    local tr = newTranslator(C.locale(), tables)
    local ok, plr = pcall(function() return game:GetService("Players").LocalPlayer end)
    local roots = { (ok and plr) and plr:FindFirstChild("PlayerGui") or nil }
    for _, root in ipairs(roots) do
        for _, d in ipairs(root:GetDescendants()) do
            local okT, text = pcall(function() return d.Text end)
            if okT and type(text) == "string" and text ~= "" then
                local seen = shownAs[d]
                if seen == nil or seen[2] ~= text then   -- new, or the game changed it
                    local t = lookup(tr, nil, text)
                    if t and t ~= text then shownAs[d] = { text, t } d.Text = t else shownAs[d] = { text, text } end
                end
            end
        end
    end
end

-- ===== HapticEffect / HapticService: a shake you can feel (the camera, where there's no rumble) =====

local isHaptic = isClass("HapticEffect")
local shakeUntil, shakePower = 0, 0
local shakeLength = { GameplayCollision = 0.18, GameplayExplosion = 0.45, UIClick = 0.06, UIHover = 0.04, UINotification = 0.12, Custom = 0.25 }
local shakeStrength = { GameplayCollision = 0.12, GameplayExplosion = 0.3, UIClick = 0.02, UIHover = 0.01, UINotification = 0.04, Custom = 0.1 }
local function shake(kind, seconds, power)
    shakeUntil = math.max(shakeUntil, os.clock() + (seconds or shakeLength[kind] or 0.2))
    shakePower = math.max(shakePower, power or shakeStrength[kind] or 0.1)
end
method("Play", isHaptic, function(self)
    local t = own(self)
    t.playing = true
    local kind = enumName(self.Type) or "Custom"
    -- Only felt near its Position when it has a Radius.
    if (self.Radius or 0) > 0 then
        local ok, plr = pcall(function() return game:GetService("Players").LocalPlayer end)
        local ch = ok and plr and plr.Character
        local root = ch and ch:FindFirstChild("HumanoidRootPart")
        if root and (root.Position - self.Position).Magnitude > self.Radius then return end
    end
    shake(kind)
end)
method("Stop", isHaptic, function(self) own(self).playing = false end)
method("SetWaveformKeys", isHaptic, function(self, keys) own(self).keys = keys end)
get("IsPlaying", isHaptic, function(self) return own(self).playing == true end)
handlers.HapticEffect = function(o)
    local t = own(o)
    if t.playing and o.Looped then shake(enumName(o.Type) or "Custom", 0.1) end
    if t.playing and not o.Looped and os.clock() > shakeUntil then t.playing = false end
end
local Haptic = { Name = "HapticService", ClassName = "HapticService" }
function Haptic:IsVibrationSupported() return true end
function Haptic:IsMotorSupported() return true end
local motors = {}
function Haptic:SetMotor(_, motor, value)
    motors[tostring(motor)] = tonumber(value) or 0
    local most = 0
    for _, v in pairs(motors) do most = math.max(most, v) end
    if most > 0 then shake("Custom", 0.1, most * 0.25) end
end
function Haptic:GetMotor(_, motor) return motors[tostring(motor)] or 0 end
function Haptic:IsA(c) return c == "HapticService" or c == "Instance" end
__gb_moreServices.HapticService = Haptic
local shaking = false
local function shakeTick()
    local ok, plr = pcall(function() return game:GetService("Players").LocalPlayer end)
    local hum = ok and plr and plr.Character and humanoidOf(plr.Character)
    if not hum then return end
    if os.clock() < shakeUntil then
        local p = shakePower
        hum.CameraOffset = Vector3.new((math.random() - 0.5) * p, (math.random() - 0.5) * p, 0)
        shaking = true
    elseif shaking then
        hum.CameraOffset = Vector3.zero
        shaking = false
        shakePower = 0
    end
end

-- ===== CustomLog: lines a game keeps for itself =========================================

local isLog = isClass("CustomLog")
method("Log", isLog, function(self, ...)
    local parts = {}
    for i = 1, select("#", ...) do parts[#parts + 1] = tostring((select(i, ...))) end
    local line = table.concat(parts, " ")
    local t = own(self)
    t.lines = t.lines or {}
    table.insert(t.lines, { message = line, timestamp = os.time() })
    if #t.lines > 500 then table.remove(t.lines, 1) end
    print("[" .. self.Name .. "] " .. line)
end)
method("GetLogHistory", isLog, function(self) return table.clone(own(self).lines or {}) end)
method("Clear", isLog, function(self) own(self).lines = {} end)

-- ===== every frame ======================================================================

local rescanAt, localizeAt = 0, 0
local RunService = game:GetService("RunService")
RunService.Heartbeat:Connect(function(dt)
    pump()
    local now = os.clock()
    if now >= rescanAt then   -- (things a script moved in, or that came with the game)
        rescanAt = now + 1
        watchTree(workspace)
        local ok, plr = pcall(function() return game:GetService("Players").LocalPlayer end)
        if ok and plr then pcall(watchTree, plr:FindFirstChild("PlayerGui")) end
        for _, name in ipairs({ "TextChatService", "LocalizationService", "ReplicatedStorage" }) do
            local got, svc = pcall(function() return game:GetService(name) end)
            if got and svc then pcall(watchTree, svc) end
        end
    end
    for o, cls in pairs(live) do
        if not alive(o) or classOf(o) ~= cls then live[o] = nil   -- (destroyed)
        else
            local ok, err = pcall(handlers[cls], o, dt)
            if not ok then
                live[o] = nil   -- (broken: stop asking every frame, say why once)
                warn(tostring(cls) .. ": " .. tostring(err))
            end
        end
    end
    shakeTick()
    if now >= localizeAt then localizeAt = now + 0.5 pcall(autoLocalize) end
end)
watchTree(workspace)
)LUA";

} // namespace

void install(lua_State* L) {
    // Written in Luau (+=, continue, if-expressions), turned into Lua like any game script.
    if (Luau::load(L, kLua, "=StandInsLive") != LUA_OK) {
        Log::error(std::string("StandInsLive: ") + (lua_tostring(L, -1) ? lua_tostring(L, -1) : "load failed"));
        lua_pop(L, 1);
        return;
    }
    lua_getfield(L, LUA_REGISTRYINDEX, "GB.ExtraGet");
    lua_getfield(L, LUA_REGISTRYINDEX, "GB.ExtraSet");
    lua_getfield(L, LUA_REGISTRYINDEX, "GB.InstanceMethods");
    pushFunctions(L);
    if (lua_pcall(L, 4, 0, 0) != LUA_OK) {
        Log::warn(std::string("StandInsLive: ") + (lua_tostring(L, -1) ? lua_tostring(L, -1) : "error"));
        lua_pop(L, 1);
    }
}

} // namespace StandInsLive
