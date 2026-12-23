// Profile rewards: things you earn on the Assembly Line and show off on your profile. They can't
// be bought, sold, traded or gifted. worker/cosmetics.js has the same list and rules:
//   - Showcase backgrounds: a backdrop behind your whole profile page (the website draws them)
//   - Avatar decorations: a frame around your avatar on your profile (the website draws them too)
//   - Emojis: reactions next to the normal ones on forum posts, chats and group channels; only
//     people who earned one can add it (toggleReaction in ServerUtil.h)
//   - some stations give one in every run (kSlots); which one turns over every month
//   - staff can put any of them on a station, or take a station's built-in one off (ServerAssemblyLine.cpp)
//   cosmetics.get {}   cosmetics.equip {kind, id}   (the profile request answers with `cosmetics`)
// Kept with the account (users.json "cosmetics"): {own: [ids], background?: id, decoration?: id}.
#include "Server.h"
#include "ServerCosmetics.h"
#include "ServerUtil.h"
#include "../online/Protocol.h"

#include <algorithm>
#include <cstdlib>
#include <vector>

using json = nlohmann::json;
using namespace ServerUtil;

namespace {
// Only add to the end of a kind's list, never take one out: people keep the ones they earned.
const Cosmetics::Info kAll[] = {
    {"bg-blueprint", "background", "Blueprint Grid"},
    {"bg-foundry", "background", "Foundry Glow"},
    {"bg-night-shift", "background", "Night Shift"},
    {"bg-hazard-bay", "background", "Hazard Bay"},
    {"bg-circuit", "background", "Circuit Board"},
    {"bg-chrome", "background", "Brushed Chrome"},
    {"bg-overclocked", "background", "Overclocked Surge"},
    {"bg-rust-belt", "background", "Rust Belt"},
    {"deco-gear-ring", "decoration", "Gear Ring"},
    {"deco-hazard-tape", "decoration", "Hazard Tape"},
    {"deco-gold-rivets", "decoration", "Gold Rivets"},
    {"deco-neon-tube", "decoration", "Neon Tube"},
    {"deco-circuit-trace", "decoration", "Circuit Trace"},
    {"deco-spark-burst", "decoration", "Spark Burst"},
    {"emo-bolt", "emoji", "Bolt"},
    {"emo-gear", "emoji", "Gear"},
    {"emo-wrench", "emoji", "Wrench"},
    {"emo-hex-nut", "emoji", "Hex Nut"},
    {"emo-spark", "emoji", "Spark"},
    {"emo-bot-grin", "emoji", "Grinning Bot"},
    {"emo-bot-wow", "emoji", "Shocked Bot"},
    {"emo-bot-sad", "emoji", "Rusty Tear"},
    {"emo-hammer", "emoji", "Hammer"},
    {"emo-magnet", "emoji", "Magnet"},
    {"emo-battery", "emoji", "Full Charge"},
    {"emo-oil-heart", "emoji", "Oil Heart"},
};
const char* const kKinds[] = {"background", "decoration"};
std::string kindName(const std::string& kind) { return kind == "background" ? "Showcase background" : kind == "decoration" ? "Avatar decoration" : kind == "emoji" ? "Emoji" : kind; }
// The stations that give one in every run: lane, station, kind, offset (like LINE_SLOTS).
struct Slot { const char* lane; long long n; const char* kind; long long offset; };
const Slot kSlots[] = {{"main", 5, "emoji", 0}, {"main", 15, "decoration", 0}, {"main", 25, "emoji", 6}, {"main", 30, "background", 0},
                       {"club", 8, "emoji", 3}, {"club", 15, "background", 4}, {"club", 25, "decoration", 3}};

bool isKind(const std::string& k) { for (const char* x : kKinds) if (k == x) return true; return false; }
} // namespace

namespace Cosmetics {
const Info* find(const std::string& id) {
    for (const Info& c : kAll) if (id == c.id) return &c;
    return nullptr;
}
json toJson(const std::string& id) {
    const Info* c = find(id);
    return c ? json{{"id", c->id}, {"kind", c->kind}, {"name", c->name}} : json(nullptr);
}
const std::vector<std::string>& emojiIds() {
    static const std::vector<std::string> ids = [] {
        std::vector<std::string> v;
        for (const Info& c : kAll) if (std::string(c.kind) == "emoji") v.push_back(c.id);
        return v;
    }();
    return ids;
}
json all() {
    json out = json::array();
    for (const Info& c : kAll) out.push_back(toJson(c.id));
    return out;
}
std::string builtin(const std::string& run, const std::string& lane, long long n) {
    if (run.size() != 7 || run[4] != '-' || !std::all_of(run.begin(), run.begin() + 4, ::isdigit) || !::isdigit(run[5]) || !::isdigit(run[6])) return "";
    for (const Slot& s : kSlots) {
        if (lane != s.lane || n != s.n) continue;
        std::vector<const Info*> list;
        for (const Info& c : kAll) if (std::string(c.kind) == s.kind) list.push_back(&c);
        if (list.empty()) return "";
        const long long month = std::atoll(run.substr(0, 4).c_str()) * 12 + std::atoll(run.substr(5, 2).c_str()) - 1;
        return list[(size_t)((month + s.offset) % (long long)list.size())]->id;
    }
    return "";
}
} // namespace Cosmetics

bool GbServer::ownsCosmetic(const User& u, const std::string& id) const {
    if (!u.cosmetics.is_object() || !u.cosmetics.contains("own") || !u.cosmetics["own"].is_array()) return false;
    for (const json& v : u.cosmetics["own"]) if (v.is_string() && v.get<std::string>() == id) return true;
    return false;
}
json& GbServer::cosmeticsOf(User& u) {
    if (!u.cosmetics.is_object()) u.cosmetics = json::object();
    if (!u.cosmetics.contains("own") || !u.cosmetics["own"].is_array()) u.cosmetics["own"] = json::array();
    return u.cosmetics;
}

json GbServer::giveCosmetic(User& u, const std::string& id, const std::string& where) {
    const Cosmetics::Info* c = Cosmetics::find(id);
    if (!c || u.userId == 0) return nullptr;
    json& cs = cosmeticsOf(u);
    if (ownsCosmetic(u, id)) return nullptr;
    cs["own"].push_back(id);
    saveUsers();
    notify(&u, "line", std::string("You got the ") + c->name + " " + lower(kindName(c->kind)) + (where.empty() ? "" : " from " + where) + "! Show it off from your profile.", "line", false);
    return Cosmetics::toJson(id);
}

json GbServer::shownCosmetics(const User& u) const {
    json out = json::object();
    if (!u.cosmetics.is_object()) return out;
    for (const char* kind : kKinds) {
        if (!u.cosmetics.contains(kind) || !u.cosmetics[kind].is_string()) continue;
        const std::string id = u.cosmetics[kind].get<std::string>();
        const Cosmetics::Info* c = Cosmetics::find(id);
        if (c && std::string(c->kind) == kind && ownsCosmetic(u, id)) out[kind] = Cosmetics::toJson(id);
    }
    return out;
}

json GbServer::cosmeticsOp(const std::string& name, User& me, const json& args) {
    if (me.userId == 0) return fail("Sign up to collect profile rewards.");
    json& cs = cosmeticsOf(me);
    if (name == "cosmetics.get") {
        json owned = json::array();
        for (const json& v : cs["own"]) if (v.is_string()) if (json c = Cosmetics::toJson(v.get<std::string>()); !c.is_null()) owned.push_back(c);
        json r = okay(); r["owned"] = owned; r["equipped"] = shownCosmetics(me); return r;
    }
    const std::string kind = args.contains("kind") && args["kind"].is_string() ? args["kind"].get<std::string>() : std::string();
    if (!isKind(kind)) return fail("Pick what to change: showcase background or avatar decoration.");
    std::string id = args.contains("id") && args["id"].is_string() ? args["id"].get<std::string>() : std::string();
    while (!id.empty() && std::isspace((unsigned char)id.front())) id.erase(id.begin());
    while (!id.empty() && std::isspace((unsigned char)id.back())) id.pop_back();
    if (id.empty()) {
        cs.erase(kind);
        saveUsers();
        json r = okay(); r["equipped"] = shownCosmetics(me); return r;
    }
    const Cosmetics::Info* c = Cosmetics::find(id);
    if (!c || kind != c->kind) return fail("That isn't a " + lower(kindName(kind)) + ".");
    if (!ownsCosmetic(me, id)) return fail("You haven't earned that one yet. Profile rewards come from the Assembly Line.");
    cs[kind] = id;
    saveUsers();
    json r = okay(); r["equipped"] = shownCosmetics(me); return r;
}
