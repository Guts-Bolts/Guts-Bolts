// Daily and weekly missions: small, optional goals that give XP (no streaks, no Bolts).
// worker/missions.js has the same rules (and the notes on why). Kept in levels.missions.
//   missions.get {}   missions.swap {key}   missions.set {hidden}
#include "Server.h"
#include "ServerUtil.h"
#include "../core/Account.h"
#include "../online/Protocol.h"

#include <algorithm>
#include <cstdint>

using json = nlohmann::json;
using namespace ServerUtil;

namespace {
struct Mission { const char* key; const char* op; long long need; const char* text; long long xp; };
constexpr Mission kDaily[] = {
    {"play", "bolts.play", 3, "Play games for 15 minutes", 25},
    {"reply", "forum.reply", 1, "Reply to a forum thread", 25},
    {"comment", "comments.post", 1, "Leave a comment on a game", 25},
    {"wall", "wall.post", 1, "Write on someone's profile wall", 25},
    {"rate", "game.vote", 1, "Give a game you played a thumbs up or down", 25},
    {"favorite", "game.favorite", 1, "Favourite a game you like", 25},
    {"feedback", "feedback.send", 1, "Send feedback to a game's creator", 25},
    {"lesson", "academy.done", 1, "Finish a lesson in G&B Academy", 25},
    {"artnote", "art.comment", 1, "Comment on someone's art", 25},
    {"videonote", "video.comment", 1, "Comment on a video", 25},
    {"wishlist", "item.favorite", 1, "Add a Library item to your wishlist", 25},
    {"likevideo", "video.like", 1, "Like a video", 25},
};
constexpr Mission kWeekly[] = {
    {"playlong", "bolts.play", 24, "Play games for 2 hours this week", 75},
    {"upload", "upload", 1, "Upload something you made", 75},
    {"thread", "forum.post", 1, "Start a new forum thread", 75},
    {"art", "art.post", 1, "Post a piece of art", 75},
    {"lessons", "academy.done", 3, "Finish 3 lessons in G&B Academy", 75},
    {"paste", "paste.make", 1, "Share some code on G&B Paste", 75},
    {"friend", "friends.accept", 1, "Make a new friend", 75},
    {"rate3", "game.vote", 3, "Rate 3 games you played", 75},
};
constexpr size_t kDailyCount = 3, kWeeklyCount = 2;

template <size_t N> const Mission* find(const Mission (&pool)[N], const std::string& key) {
    for (const Mission& m : pool) if (key == m.key) return &m;
    return nullptr;
}
bool has(const json& list, const std::string& s) {
    if (!list.is_array()) return false;
    for (const auto& x : list) if (x.is_string() && x.get<std::string>() == s) return true;
    return false;
}
long long weekOf(long long t) { return (t / 86400 + 3) / 7; }   // weeks start on Monday
long long weekEnds(long long w) { return ((w + 1) * 7 - 3) * 86400; }
} // namespace

template <size_t N> static json pick(const Mission (&pool)[N], const std::string& seed, size_t count, const json& skip) {
    std::vector<std::pair<uint32_t, std::string>> order;
    for (const Mission& m : pool) if (!has(skip, m.key)) order.push_back({GbServer::discoverHash(seed + ":" + m.key), m.key});
    std::sort(order.begin(), order.end());
    json out = json::array();
    for (size_t i = 0; i < order.size() && i < count; ++i) out.push_back(order[i].second);
    return out;
}
json GbServer::pickMissions(bool weekly, const std::string& seed, size_t count, const json& skip) {
    return weekly ? pick(kWeekly, seed, count, skip) : pick(kDaily, seed, count, skip);
}

json& GbServer::missionsOf(User& u, long long t) {
    if (!u.levels.is_object()) u.levels = json::object();
    json& m = u.levels["missions"];
    if (!m.is_object()) m = json::object();
    const std::string day = Online::utcDay(t);
    const long long week = weekOf(t);
    if (m.value("day", std::string()) != day) {
        m["day"] = day; m["dayKeys"] = pickMissions(false, std::to_string(u.userId) + ":" + day, kDailyCount);
        m["dayGot"] = json::object(); m["dayDone"] = json::array(); m["daySwaps"] = 0;
    }
    if (!m.contains("week") || !m["week"].is_number() || m["week"].get<long long>() != week) {
        m["week"] = week; m["weekKeys"] = pickMissions(true, std::to_string(u.userId) + ":w" + std::to_string(week), kWeeklyCount);
        m["weekGot"] = json::object(); m["weekDone"] = json::array(); m["weekSwaps"] = 0;
    }
    for (const char* k : {"dayKeys", "dayDone", "weekKeys", "weekDone"}) if (!m[k].is_array()) m[k] = json::array();
    for (const char* k : {"dayGot", "weekGot"}) if (!m[k].is_object()) m[k] = json::object();
    return m;
}

json GbServer::missionsJson(User& u) {
    const long long t = Online::unixNow();
    json& m = missionsOf(u, t);
    auto items = [&](bool weekly) {
        json out = json::array();
        const json& keys = m[weekly ? "weekKeys" : "dayKeys"];
        const json& got = m[weekly ? "weekGot" : "dayGot"];
        const json& done = m[weekly ? "weekDone" : "dayDone"];
        for (const auto& k : keys) {
            if (!k.is_string()) continue;
            const std::string key = k.get<std::string>();
            const Mission* d = weekly ? find(kWeekly, key) : find(kDaily, key);
            if (!d) continue;
            out.push_back({{"key", key}, {"text", d->text}, {"need", d->need}, {"got", std::min(d->need, got.value(key, 0LL))},
                           {"done", has(done, key)}, {"xp", d->xp}});
        }
        return out;
    };
    return {{"daily", {{"items", items(false)}, {"swaps", m.value("daySwaps", 0) ? 0 : 1}, {"ends", (t / 86400 + 1) * 86400}}},
            {"weekly", {{"items", items(true)}, {"swaps", m.value("weekSwaps", 0) ? 0 : 1}, {"ends", weekEnds(m.value("week", 0LL))}}},
            {"hidden", m.value("hidden", false)}};
}

// After a request worked: count it toward their missions. Returns the ones it finished.
json GbServer::missionsCount(const std::string& name, User& me) {
    json finished = json::array();
    if (me.userId == 0 || me.banned) return finished;
    bool counts = false;
    for (const Mission& d : kDaily) counts = counts || name == d.op;
    for (const Mission& d : kWeekly) counts = counts || name == d.op;
    if (!counts) return finished;
    json& m = missionsOf(me, Online::unixNow());
    auto tally = [&](bool weekly) {
        json& keys = m[weekly ? "weekKeys" : "dayKeys"];
        json& got = m[weekly ? "weekGot" : "dayGot"];
        json& done = m[weekly ? "weekDone" : "dayDone"];
        for (const auto& k : keys) {
            if (!k.is_string()) continue;
            const std::string key = k.get<std::string>();
            const Mission* d = weekly ? find(kWeekly, key) : find(kDaily, key);
            if (!d || name != d->op || has(done, key)) continue;
            got[key] = got.value(key, 0LL) + 1;
            if (got[key].get<long long>() >= d->need) { done.push_back(key); finished.push_back({{"key", key}, {"text", d->text}, {"xp", d->xp}}); }
        }
    };
    tally(false);
    tally(true);
    for (const auto& f : finished) giveXp(me, f["xp"].get<long long>());
    saveUsers();
    return finished;
}

json GbServer::missionsOp(const std::string& name, User& me, const json& args) {
    if (me.userId == 0) return fail("Sign up to get missions.");
    json& m = missionsOf(me, Online::unixNow());
    auto reply = [&]() { saveUsers(); json r = okay(); const json j = missionsJson(me); for (auto& [k, v] : j.items()) r[k] = v; return r; };
    if (name == "missions.get") return reply();
    if (name == "missions.set") {
        if (args.contains("hidden")) m["hidden"] = args["hidden"].is_boolean() && args["hidden"].get<bool>();
        return reply();
    }
    if (name == "missions.swap") {
        const std::string key = args.contains("key") && args["key"].is_string() ? args["key"].get<std::string>() : std::string();
        const bool daily = has(m["dayKeys"], key), weekly = has(m["weekKeys"], key);
        if (!daily && !weekly) return fail("That isn't one of your missions.");
        if (has(m[daily ? "dayDone" : "weekDone"], key)) return fail("You already finished that one.");
        if (m.value(daily ? "daySwaps" : "weekSwaps", 0)) return fail(daily ? "You already swapped a mission today." : "You already swapped a mission this week.");
        json& keys = m[daily ? "dayKeys" : "weekKeys"];
        const std::string seed = std::to_string(me.userId) + ":" + (daily ? m.value("day", std::string()) : "w" + std::to_string(m.value("week", 0LL))) + ":swap";
        json next = pickMissions(!daily, seed, 1, keys);
        if (next.empty()) return fail("There's nothing to swap it for.");
        for (auto& k : keys) if (k.is_string() && k.get<std::string>() == key) k = next[0];
        m[daily ? "daySwaps" : "weekSwaps"] = 1;
        return reply();
    }
    return fail("Unknown request.");
}
