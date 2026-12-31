// The engine side of StandInsLive (StandInsLive.cpp has the Lua): small functions the Lua
// half calls, handed to it in a table (they aren't globals).
#include "StandInsLive.h"
#include "LuaApi.h"
#include "ScriptEngine.h"
#include "../core/I18n.h"
#include "../scene/Animation.h"
#include "../scene/Player.h"
#include "../scene/RobloxAnim.h"
#include "../scene/Scene.h"
#include "../scene/SceneNode.h"
#include "../scene/StandInEvents.h"
#include "../scene/Water.h"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <string>

namespace StandInsLive {
namespace {

ScriptEngine* E(lua_State* L) { return LuaApi::engine(L); }

// events() -> { {id, name, text, a, b, c}, ... }: what the game UI raised since last time.
int c_events(lua_State* L) {
    std::vector<StandInEvents::Event> list = StandInEvents::take();
    lua_createtable(L, (int)list.size(), 0);
    int i = 0;
    for (const StandInEvents::Event& e : list) {
        lua_createtable(L, 0, 6);
        LuaApi::pushInstance(L, E(L)->scene()->findById(e.id) ? e.id : 0);
        lua_setfield(L, -2, "object");
        lua_pushstring(L, e.name.c_str()); lua_setfield(L, -2, "name");
        lua_pushstring(L, e.text.c_str()); lua_setfield(L, -2, "text");
        lua_pushnumber(L, e.a); lua_setfield(L, -2, "a");
        lua_pushnumber(L, e.b); lua_setfield(L, -2, "b");
        lua_pushnumber(L, e.c); lua_setfield(L, -2, "c");
        lua_rawseti(L, -2, ++i);
    }
    return 1;
}

// setRaw(object, key, text): keep some text on a stand-in for the engine to read (Path2D's
// points, a Wireframe's lines). Hidden from GetAttributes (its name starts "__gb").
int c_setRaw(lua_State* L) {
    SceneNode* n = LuaApi::checkNode(L, 1);
    std::string key = luaL_checkstring(L, 2);
    if (key.rfind("__gb", 0) != 0) key = "__gb" + key;
    const char* v = luaL_checkstring(L, 3);
    for (Attribute& a : n->attributes)
        if (a.name == key) { a.type = Attribute::String; a.s = v; return 0; }
    Attribute a; a.name = key; a.type = Attribute::String; a.s = v;
    n->attributes.push_back(a);
    return 0;
}
int c_getRaw(lua_State* L) {
    SceneNode* n = LuaApi::checkNode(L, 1);
    std::string key = luaL_checkstring(L, 2);
    if (key.rfind("__gb", 0) != 0) key = "__gb" + key;
    const Attribute* a = n->findAttribute(key);
    if (a && a->type == Attribute::String) lua_pushstring(L, a->s.c_str()); else lua_pushnil(L);
    return 1;
}

// A clothing / asset id as the website's "gb:<id>": "rbxassetid://123", "http://.../?id=123",
// 123 or "gb:123" all give "gb:123"; "" or 0 give "".
std::string assetId(lua_State* L, int idx) {
    std::string s;
    if (lua_type(L, idx) == LUA_TNUMBER) {
        const double n = lua_tonumber(L, idx);
        if (n >= 1.0 && n < 1e15) s = std::to_string((long long)n);
    } else if (lua_type(L, idx) == LUA_TSTRING) {
        const std::string t = lua_tostring(L, idx);
        if (t.rfind("gb:", 0) == 0) s = t.substr(3);
        else {   // the last run of digits (or a website id made of letters, as it is)
            size_t end = t.find_last_of("0123456789");
            if (end != std::string::npos) {
                size_t start = end;
                while (start > 0 && std::isdigit((unsigned char)t[start - 1])) --start;
                s = t.substr(start, end - start + 1);
            } else if (!t.empty() && t.find("://") == std::string::npos) {
                s = t;
            }
        }
    }
    if (s.empty() || s == "0" || s.size() > 60) return {};
    for (char ch : s) if (!std::isalnum((unsigned char)ch) && ch != '-' && ch != '_') return {};
    return "gb:" + s;
}

// setLook(character, "shirtImage" / "pantsImage" / "tshirtImage", id): dress a character.
int c_setLook(lua_State* L) {
    SceneNode* rig = LuaApi::checkNode(L, 1);
    const char* key = luaL_checkstring(L, 2);
    if (std::strcmp(key, "shirtImage") && std::strcmp(key, "pantsImage") && std::strcmp(key, "tshirtImage"))
        return luaL_error(L, "setLook: unknown part of a look");
    Scene& scene = *E(L)->scene();
    nlohmann::json look = Player::lookOf(scene, rig);
    const std::string id = assetId(L, 3);
    if (look.value(key, std::string()) == id) return 0;
    look[key] = id;
    Player::dressRig(scene, rig, look);
    return 0;
}

int easingStyle(const std::string& s) {
    if (s == "Constant") return 1;
    if (s == "Elastic") return 2;
    if (s == "Cubic") return 3;
    if (s == "Bounce") return 4;
    if (s == "CubicV2") return 5;
    return 0;
}
int easingDir(const std::string& s) { return s == "Out" ? 1 : s == "InOut" ? 2 : 0; }
int priority(const std::string& s) {
    if (s == "Idle") return 0;
    if (s == "Movement") return 1;
    if (s == "Action2") return 3;
    if (s == "Action3") return 4;
    if (s == "Action4") return 5;
    if (s == "Core") return 1000;
    return 2;
}
std::string field(lua_State* L, int t, const char* k, const char* d) {
    lua_getfield(L, t, k);
    std::string s = d;
    if (lua_type(L, -1) == LUA_TSTRING) s = lua_tostring(L, -1);
    else if (!lua_isnil(L, -1)) { s = luaL_tolstring(L, -1, nullptr); lua_pop(L, 1); }   // (an Enum item: its name)
    lua_pop(L, 1);
    if (size_t dot = s.rfind('.'); dot != std::string::npos) s = s.substr(dot + 1);   // "Enum.PoseEasingStyle.Cubic"
    return s;
}

// robloxClip({ {time=, name=, poses={ [part]={cf=CFrame, weight=, style=, dir=} }}, ... }, loop, priority, rig?)
//   -> the animation's text for an Animation object (Anim::dump), fitted to `rig` (or a dummy).
int c_robloxClip(lua_State* L) {
    luaL_checktype(L, 1, LUA_TTABLE);
    RobloxAnim::Clip clip;
    clip.loop = lua_toboolean(L, 2);
    clip.priority = priority(luaL_optstring(L, 3, "Action"));
    const int n = (int)lua_rawlen(L, 1);
    for (int i = 1; i <= n; ++i) {
        lua_rawgeti(L, 1, i);
        const int k = lua_gettop(L);
        RobloxAnim::Keyframe key;
        lua_getfield(L, k, "time");
        key.time = (float)luaL_optnumber(L, -1, 0.0);
        lua_pop(L, 1);
        key.name = field(L, k, "name", "Keyframe");
        lua_getfield(L, k, "poses");
        if (lua_istable(L, -1)) {
            const int poses = lua_gettop(L);
            lua_pushnil(L);
            while (lua_next(L, poses)) {
                if (lua_type(L, -2) == LUA_TSTRING && lua_istable(L, -1)) {
                    const int p = lua_gettop(L);
                    RobloxAnim::Pose pose;
                    lua_getfield(L, p, "cf");
                    if (glm::mat4* cf = LuaApi::toCFrame(L, -1)) { pose.pos = glm::vec3((*cf)[3]); pose.rot = glm::mat3(*cf); }
                    lua_pop(L, 1);
                    lua_getfield(L, p, "weight");
                    pose.weight = (float)luaL_optnumber(L, -1, 1.0);
                    lua_pop(L, 1);
                    pose.style = easingStyle(field(L, p, "style", "Linear"));
                    pose.dir = easingDir(field(L, p, "dir", "In"));
                    key.poses[lua_tostring(L, -2)] = pose;
                }
                lua_pop(L, 1);
            }
        }
        lua_pop(L, 1);
        clip.keys.push_back(std::move(key));
        lua_settop(L, k - 1);
    }
    std::sort(clip.keys.begin(), clip.keys.end(), [](const RobloxAnim::Keyframe& a, const RobloxAnim::Keyframe& b) { return a.time < b.time; });
    SceneNode* rig = LuaApi::toInstanceId(L, 4) ? E(L)->scene()->findById(LuaApi::toInstanceId(L, 4)) : nullptr;
    const RobloxAnim::Target target = rig && !Anim::rigParts(rig).empty() ? RobloxAnim::targetOf(rig) : RobloxAnim::dummyTarget();
    lua_pushstring(L, Anim::dump(RobloxAnim::convert(clip, target)).c_str());
    return 1;
}

// setAnimSource(animation, text): what an Animation object plays.
int c_setAnimSource(lua_State* L) {
    SceneNode* n = LuaApi::checkNode(L, 1);
    if (!n->isAnimation()) return luaL_error(L, "not an Animation");
    n->source = luaL_checkstring(L, 2);
    return 0;
}

// waterAt(position) -> inWater, surfaceHeight (water parts and the flood water).
int c_waterAt(lua_State* L) {
    const glm::vec3 p = LuaApi::checkVector3(L, 1);
    float surface = 0.0f;
    const bool in = E(L)->scene()->water().at(p, &surface);
    lua_pushboolean(L, in);
    lua_pushnumber(L, surface);
    return 2;
}

// say(text): our player says this in the chat (TextChannel:SendAsync).
int c_say(lua_State* L) {
    E(L)->queueSay(luaL_checkstring(L, 1));
    return 0;
}

// locale() -> "en-us", "es-es"...: the language Guts&Bolts is showing.
int c_locale(lua_State* L) {
    std::string code = I18n::current();
    if (code.empty()) code = "en";
    static const std::pair<const char*, const char*> full[] = {
        {"en", "en-us"}, {"es", "es-es"}, {"pt", "pt-br"}, {"fr", "fr-fr"}, {"de", "de-de"}, {"ru", "ru-ru"}, {"pl", "pl-pl"}};
    for (const auto& [s, l] : full) if (code == s) { lua_pushstring(L, l); return 1; }
    lua_pushstring(L, code.c_str());
    return 1;
}

int c_isB15(lua_State* L) {
    lua_pushboolean(L, E(L)->scene()->world().avatarType == AvatarType::B15);
    return 1;
}

} // namespace

// (the Lua half, StandInsLive.cpp)
void installLua(lua_State* L);

void pushFunctions(lua_State* L) {
    static const luaL_Reg fns[] = {
        {"events", c_events}, {"setRaw", c_setRaw}, {"getRaw", c_getRaw}, {"setLook", c_setLook},
        {"robloxClip", c_robloxClip}, {"setAnimSource", c_setAnimSource}, {"waterAt", c_waterAt},
        {"say", c_say}, {"locale", c_locale}, {"isB15", c_isB15}, {nullptr, nullptr}};
    lua_newtable(L);
    for (const luaL_Reg* f = fns; f->name; ++f) {
        lua_pushcfunction(L, f->func);
        lua_setfield(L, -2, f->name);
    }
}

} // namespace StandInsLive
