// Daily and weekly missions: small, optional goals with no streak pressure. worker/missions.js has
// the same rules (and the notes on why):
//   - kDaily missions a day and kWeekly a week (weeks start on Monday, UTC), picked from kPool by a
//     hash of the account and the day/week (FNV-1a + the same LCG as missionPicks in the worker)
//   - each counts a request that worked (missionsCount, called after op() like levelsEarn)
//   - Collect pays XP (giveXp) and free Bolts once (ledger ref mission:<day or week>:<id>)
//   - one swap a day (and one a week for the weekly ones); nothing carries over, no streaks
//   missions.list {}  missions.claim {id}  missions.swap {id}
// Kept with the account (users.json "missions"): {day, dPicks, dGot, dDone, dSwapped, week, wPicks, wGot, wDone, wSwapped}.
#include "Server.h"
#include "ServerUtil.h"
#include "../online/Protocol.h"

#include <algorithm>
#include <cstdint>

using json = nlohmann::json;
using namespace ServerUtil;

namespace {
constexpr size_t kDaily = 3, kWeekly = 3;
struct Mission { const char* id; char kind; const char* op; long long need; const char* text; long long xp, bolts; };
// (keep in step with MISSION_POOL in worker/missions.js)
const Mission kPool[] = {
    {"d-play", 'd', "bolts.play", 3, "Play any game for 15 minutes", 15, 10},
    {"d-comment", 'd', "comments.post", 1, "Leave a comment on a game or item", 15, 10},
    {"d-reply", 'd', "forum.reply", 1, "Reply to someone in the forum", 15, 10},
    {"d-wall", 'd', "wall.post", 1, "Write on a friend's profile wall", 15, 10},
    {"d-art", 'd', "art.comment", 1, "Say something nice about a piece of art", 15, 10},
    {"d-video", 'd', "video.comment", 1, "Comment on a video", 15, 10},
    {"d-group", 'd', "groups.post", 1, "Post on a group wall", 15, 10},
    {"d-lesson", 'd', "academy.done", 1, "Finish an Academy lesson", 15, 10},
    {"w-play", 'w', "bolts.play", 12, "Play games for an hour this week", 60, 40},
    {"w-comments", 'w', "comments.post", 5, "Leave 5 comments on games or items", 60, 40},
    {"w-thread", 'w', "forum.post", 1, "Start a forum thread", 60, 40},
    {"w-upload", 'w', "upload", 1, "Upload something to the Library", 60, 40},
    {"w-art", 'w', "art.post", 1, "Post a piece of art", 60, 40},
    {"w-paste", 'w', "paste.make", 1, "Share some code with G&B Paste", 60, 40},
    {"w-friend", 'w', "friends.accept", 1, "Make a new friend", 60, 40},
    {"w-lessons", 'w', "academy.done", 3, "Finish 3 Academy lessons", 60, 40},
    {"w-update", 'w', "update", 1, "Update one of your games", 60, 40},
};
const Mission* byId(const std::string& id) { for (const Mission& m : kPool) if (id == m.id) return &m; return nullptr; }
bool counted(const std::string& op) { for (const Mission& m : kPool) if (op == m.op) return true; return false; }

std::string sv(const json& j, const char* k) { return j.contains(k) && j[k].is_string() ? j[k].get<std::string>() : std::string(); }
long long nv(const json& j, const char* k) { return j.contains(k) && j[k].is_number() ? j[k].get<long long>() : 0; }
bool has(const json& arr, const std::string& id) { return arr.is_array() && std::find(arr.begin(), arr.end(), json(id)) != arr.end(); }

uint32_t fnv(const std::string& s) {
    uint32_t h = 0x811c9dc5u;
    for (unsigned char b : s) { h ^= b; h *= 0x01000193u; }
    return h;
}
json pick(const std::string& account, const std::string& period, char kind, size_t n, const json& skip = json::array()) {
    std::vector<std::string> pool;
    for (const Mission& m : kPool) if (m.kind == kind && !has(skip, m.id)) pool.push_back(m.id);
    json out = json::array();
    uint32_t h = fnv(account + "|" + period + "|" + std::string(1, kind));
    while (out.size() < n && !pool.empty()) {
        const size_t i = h % pool.size();
        out.push_back(pool[i]);
        pool.erase(pool.begin() + (long)i);
        h = h * 1103515245u + 12345u;
    }
    return out;
}
std::string weekOf(long long t) { const long long d = t / 86400; return Online::utcDay((d - ((d + 3) % 7)) * 86400); }
long long weekEnds(long long t) { const long long d = t / 86400; return (d - ((d + 3) % 7) + 7) * 86400; }

// u.missions, moved on to today and this week.
json& missionsOf(const std::string& id, json& m, long long t) {
    if (!m.is_object()) m = json::object();
    const std::string day = Online::utcDay(t), week = weekOf(t);
    if (sv(m, "day") != day) { m["day"] = day; m["dPicks"] = pick(id, day, 'd', kDaily); m["dGot"] = json::object(); m["dDone"] = json::array(); m["dSwapped"] = false; }
    if (sv(m, "week") != week) { m["week"] = week; m["wPicks"] = pick(id, week, 'w', kWeekly); m["wGot"] = json::object(); m["wDone"] = json::array(); m["wSwapped"] = false; }
    return m;
}
} // namespace

json GbServer::missionsJson(User& u, long long t) {
    json& m = missionsOf(u.id, u.missions, t);
    auto one = [&](const char* picks, const char* got, const char* done) {
        json list = json::array();
        for (const json& id : m[picks]) {
            const Mission* x = id.is_string() ? byId(id.get<std::string>()) : nullptr;
            if (!x) continue;
            const long long have = std::min(nv(m[got], x->id), x->need);
            list.push_back({{"id", x->id}, {"text", x->text}, {"need", x->need}, {"have", have}, {"done", have >= x->need},
                            {"claimed", has(m[done], x->id)}, {"xp", x->xp}, {"bolts", x->bolts}});
        }
        return list;
    };
    json r = okay();
    r["daily"] = {{"ends", (t / 86400 + 1) * 86400}, {"canSwap", !m.value("dSwapped", false)}, {"list", one("dPicks", "dGot", "dDone")}};
    r["weekly"] = {{"ends", weekEnds(t)}, {"canSwap", !m.value("wSwapped", false)}, {"list", one("wPicks", "wGot", "wDone")}};
    return r;
}

void GbServer::missionsCount(const std::string& name, User& me) {
    if (!counted(name) || me.userId == 0 || me.banned) return;
    json& m = missionsOf(me.id, me.missions, Online::unixNow());
    bool changed = false;
    for (const auto& [picks, got] : {std::pair<const char*, const char*>{"dPicks", "dGot"}, {"wPicks", "wGot"}}) {
        for (const json& id : m[picks]) {
            const Mission* x = id.is_string() ? byId(id.get<std::string>()) : nullptr;
            if (x && name == x->op && nv(m[got], x->id) < x->need) { m[got][x->id] = nv(m[got], x->id) + 1; changed = true; }
        }
    }
    if (changed) saveUsers();
}

json GbServer::missionsOp(const std::string& name, User& me, const json& args) {
    if (me.userId == 0) return fail("Sign up to get missions.");
    const long long t = Online::unixNow();
    json& m = missionsOf(me.id, me.missions, t);
    if (name == "missions.list") return missionsJson(me, t);
    const std::string id = sv(args, "id");
    const Mission* x = byId(id);
    const bool daily = x && x->kind == 'd';
    const char* picksK = daily ? "dPicks" : "wPicks";
    if (!x || !has(m[picksK], id)) return fail("That isn't one of your missions right now.");
    json& got = m[daily ? "dGot" : "wGot"];
    json& done = m[daily ? "dDone" : "wDone"];
    if (name == "missions.claim") {
        if (me.banned) return fail("Banned accounts can't collect rewards.");
        if (has(done, id)) return fail("You already collected this one.");
        if (nv(got, x->id) < x->need) return fail("Finish the mission first.");
        const std::string ref = "mission:" + sv(m, daily ? "day" : "week") + ":" + id;
        done.push_back(id);
        if (hasRef(me, ref)) { saveUsers(); return fail("You already collected this one."); }
        add(me, x->bolts, std::string("Mission: ") + x->text, ref);
        giveXp(me, x->xp);
        saveUsers();
        json r = missionsJson(me, t);
        r["got"] = {{"xp", x->xp}, {"bolts", x->bolts}};
        r["me"] = meJson(me);
        return r;
    }
    if (name == "missions.swap") {
        const char* swappedK = daily ? "dSwapped" : "wSwapped";
        if (m.value(swappedK, false)) return fail(daily ? "You can swap one daily mission a day." : "You can swap one weekly mission a week.");
        if (has(done, id) || nv(got, x->id) >= x->need) return fail("This one is done already: collect it instead!");
        const json fresh = pick(me.id, sv(m, daily ? "day" : "week") + "|swap", daily ? 'd' : 'w', 1, m[picksK]);
        if (fresh.empty()) return fail("There isn't another mission to swap to.");
        for (json& p : m[picksK]) if (p == id) p = fresh[0];
        got.erase(id);
        m[swappedK] = true;
        saveUsers();
        return missionsJson(me, t);
    }
    return fail("Unknown request.");
}
