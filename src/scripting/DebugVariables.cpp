// The Lua Debugger's variables view: while a script is paused, what each variable holds, with
// tables opened up (two levels deep) so you can see inside them. Only reads: nothing here runs
// the script's own code (a table's __tostring isn't called; an engine type's, like Vector3's
// or an Instance's, is, on the main Lua thread, because the paused one can't call anything).
#include "ScriptEngine.h"
#include "LuaApi.h"

#include <algorithm>
#include <set>
#include <string>
#include <vector>

namespace {

constexpr int kMaxDepth = 2;          // a table, and the tables inside it
constexpr int kMaxChildren = 50;      // per table; the rest are counted
constexpr size_t kMaxText = 120;

std::string shortText(std::string s) {
    for (char& c : s) if (c == '\n' || c == '\r' || c == '\t') c = ' ';
    if (s.size() > kMaxText) s = s.substr(0, kMaxText) + "...";
    return s;
}

} // namespace

// Describes the value at `idx` on thread L (which may be the paused coroutine).
static void describe(lua_State* L, lua_State* main, int idx, int depth, std::set<const void*>& seen,
                     ScriptEngine::DebugVar& out) {
    idx = lua_absindex(L, idx);
    // A paused coroutine has little spare stack: make room for what this level pushes (a
    // table's key and value, a copy, a metafield), or Lua would write past the end of it.
    if (!lua_checkstack(L, 8)) { out.type = "?"; out.value = "(too deep to show)"; return; }
    switch (lua_type(L, idx)) {
        case LUA_TNIL: out.type = "nil"; out.value = "nil"; return;
        case LUA_TBOOLEAN: out.type = "boolean"; out.value = lua_toboolean(L, idx) ? "true" : "false"; return;
        case LUA_TNUMBER: {
            out.type = "number";
            lua_pushvalue(L, idx);   // lua_tostring changes a number in place: use a copy
            out.value = lua_tostring(L, -1);
            lua_pop(L, 1);
            return;
        }
        case LUA_TSTRING: {
            out.type = "string";
            size_t n = 0;
            const char* s = lua_tolstring(L, idx, &n);
            out.value = "\"" + shortText(std::string(s ? s : "", n)) + "\"";
            return;
        }
        case LUA_TFUNCTION: {
            out.type = "function";
            lua_Debug ar{};
            lua_pushvalue(L, idx);
            if (lua_getinfo(L, ">S", &ar) && ar.what && std::string(ar.what) != "C" && ar.linedefined > 0)
                out.value = "function (made on line " + std::to_string(ar.linedefined) + ")";
            else
                out.value = "function (built in)";
            return;
        }
        case LUA_TTHREAD: out.type = "thread"; out.value = "coroutine"; return;
        case LUA_TLIGHTUSERDATA: out.type = "userdata"; out.value = "userdata"; return;
        case LUA_TUSERDATA: {
            // An engine value (Instance, Vector3, Color3, CFrame...): its type name, and its own
            // text when the engine gives it one.
            out.type = "userdata";
            for (const char* field : {"__type", "__name"}) {
                const int t = luaL_getmetafield(L, idx, field);   // pushes nothing when it isn't there
                if (t == LUA_TNIL) continue;
                const bool named = t == LUA_TSTRING;
                if (named) out.type = lua_tostring(L, -1);
                lua_pop(L, 1);
                if (named) break;
            }
            out.value = out.type;
            if (main && luaL_getmetafield(L, idx, "__tostring") != LUA_TNIL) {
                const bool engine = lua_iscfunction(L, -1);
                lua_pop(L, 1);
                if (engine && lua_checkstack(main, 4)) {
                    const int top = lua_gettop(main);
                    lua_pushvalue(L, idx);
                    lua_xmove(L, main, 1);
                    lua_getglobal(main, "tostring");
                    lua_insert(main, -2);
                    if (lua_pcall(main, 1, 1, 0) == LUA_OK && lua_type(main, -1) == LUA_TSTRING)
                        out.value = shortText(lua_tostring(main, -1));
                    lua_settop(main, top);
                }
            }
            return;
        }
        case LUA_TTABLE: break;
        default: out.type = "?"; out.value = "?"; return;
    }

    // A table: count it, and open it up if it isn't too deep (or one we're already inside).
    out.type = "table";
    const void* ptr = lua_topointer(L, idx);
    struct Item { bool numKey; lua_Integer num; std::string key; };
    std::vector<Item> keys;
    int count = 0;
    lua_pushnil(L);
    while (lua_next(L, idx)) {
        ++count;
        if ((int)keys.size() < 400) {
            Item it{false, 0, ""};
            if (lua_isinteger(L, -2)) { it.numKey = true; it.num = lua_tointeger(L, -2); it.key = "[" + std::to_string(it.num) + "]"; }
            else if (lua_type(L, -2) == LUA_TSTRING) it.key = lua_tostring(L, -2);   // (not lua_tostring on a number key: it would break lua_next)
            else { it.key = std::string("[") + luaL_typename(L, -2) + "]"; }
            keys.push_back(it);
        }
        lua_pop(L, 1);
    }
    out.value = count == 0 ? "{} (empty)" : "{" + std::to_string(count) + (count == 1 ? " item}" : " items}");
    if (seen.count(ptr)) { out.value += " (the same table again)"; return; }
    if (depth >= kMaxDepth || count == 0) return;
    seen.insert(ptr);

    // Again, in a steady order: numbers first (1, 2, 3...), then names A to Z.
    std::vector<std::pair<Item, int>> order;   // key, and the position lua_next gave it
    for (size_t i = 0; i < keys.size(); ++i) order.push_back({keys[i], (int)i});
    std::sort(order.begin(), order.end(), [](const auto& a, const auto& b) {
        if (a.first.numKey != b.first.numKey) return a.first.numKey;
        if (a.first.numKey) return a.first.num < b.first.num;
        return a.first.key < b.first.key;
    });
    std::vector<int> wanted;
    for (const auto& o : order) { if ((int)wanted.size() >= kMaxChildren) break; wanted.push_back(o.second); }
    std::vector<ScriptEngine::DebugVar> byPos(keys.size());
    std::vector<bool> filled(keys.size(), false);
    std::set<int> want(wanted.begin(), wanted.end());
    int pos = 0;
    lua_pushnil(L);
    while (lua_next(L, idx)) {
        if (pos < (int)keys.size() && want.count(pos)) {
            ScriptEngine::DebugVar child;
            child.name = keys[(size_t)pos].key;
            describe(L, main, -1, depth + 1, seen, child);
            byPos[(size_t)pos] = std::move(child);
            filled[(size_t)pos] = true;
        }
        ++pos;
        lua_pop(L, 1);
    }
    for (int p : wanted) if (filled[(size_t)p]) out.children.push_back(std::move(byPos[(size_t)p]));
    out.notShown = count - (int)out.children.size();
    seen.erase(ptr);
}

std::vector<ScriptEngine::DebugVar> ScriptEngine::debugVariables(int level, bool outside) {
    std::vector<DebugVar> out;
    if (!m_debugPaused || !m_debugThread) return out;
    lua_State* L = m_debugThread;
    const int top = lua_gettop(L);
    lua_Debug ar{};
    if (level < 0 || !lua_getstack(L, level, &ar) || !lua_checkstack(L, 8)) return out;
    std::set<const void*> seen;
    if (!outside) {
        for (int i = 1; i <= 200 && out.size() < 128; ++i) {
            const char* name = lua_getlocal(L, &ar, i);
            if (!name) break;
            if (name[0] != '(') {   // skip Lua's own helpers, like "(for state)"
                DebugVar v;
                v.name = name;
                describe(L, m_L, -1, 0, seen, v);
                out.push_back(std::move(v));
            }
            lua_pop(L, 1);
        }
    } else if (lua_getinfo(L, "f", &ar)) {   // pushes the running function
        const int fn = lua_gettop(L);
        for (int i = 1; i <= 255 && out.size() < 128; ++i) {
            const char* name = lua_getupvalue(L, fn, i);
            if (!name) break;
            if (name[0] && std::string(name) != "_ENV") {   // _ENV is the globals table: too big to be useful here
                DebugVar v;
                v.name = name;
                describe(L, m_L, -1, 0, seen, v);
                out.push_back(std::move(v));
            }
            lua_pop(L, 1);
        }
    }
    lua_settop(L, top);
    return out;
}
