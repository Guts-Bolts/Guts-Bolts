// Personal spaces: a room of your own to show your collectibles, achievements and games, and to
// invite friends over. worker/personal-spaces.js has the same rules (and the notes on why):
//   - a look (kThemes), a motto, up to kShelf items you own, up to kGames of your own public games;
//     achievements (player badges, staff badges, level) come by themselves
//   - who can visit: everyone / friends / nobody; blocked people can't
//   - visits count once per visitor per day; the owner sees the last kVisitors visitors; likes
//   - inviting friends over sends a bell note ('space'), kInvitesADay a day
//   space.get {id}  space.set {theme, motto, items, games, who}  space.like {id, on}  space.invite {who}
// Kept with the account (users.json "space"): {theme, motto, items, games, who, visits, likes, guests, invDay, invToday}.
#include "Server.h"
#include "ServerUtil.h"
#include "../online/Protocol.h"

#include <algorithm>
#include <set>

using json = nlohmann::json;
using namespace ServerUtil;

namespace {
const std::pair<const char*, const char*> kThemes[] = {{"workshop", "Workshop"}, {"arcade", "Arcade"}, {"garage", "Garage"}, {"cosmos", "Outer space"},
                                                       {"beach", "Beach house"}, {"winter", "Winter cabin"}, {"neon", "Neon lounge"}, {"library", "Library"}};
constexpr size_t kShelf = 12, kGames = 6, kMotto = 120, kVisitors = 10, kLikesKept = 5000;
constexpr long long kInvitesADay = 20;

std::string sv(const json& j, const char* k) {
    if (!j.contains(k)) return "";
    if (j[k].is_string()) return j[k].get<std::string>();
    if (j[k].is_number_integer()) return std::to_string(j[k].get<long long>());
    return "";
}
long long iv(const json& j, const char* k) { return j.contains(k) && j[k].is_number() ? (long long)j[k].get<double>() : 0; }
bool has(const json& arr, const std::string& id) { return arr.is_array() && std::find(arr.begin(), arr.end(), json(id)) != arr.end(); }
const char* themeName(const std::string& k) { for (const auto& [id, n] : kThemes) if (k == id) return n; return nullptr; }
bool whoOk(const std::string& w) { return w == "everyone" || w == "friends" || w == "nobody"; }

json& spaceOf(json& s) {
    if (!s.is_object()) s = json::object();
    if (!themeName(sv(s, "theme"))) s["theme"] = "workshop";
    if (!whoOk(sv(s, "who"))) s["who"] = "everyone";
    for (const char* k : {"items", "games", "likes", "guests"}) if (!s.contains(k) || !s[k].is_array()) s[k] = json::array();
    if (!s.contains("motto") || !s["motto"].is_string()) s["motto"] = "";
    if (!s.contains("visits") || !s["visits"].is_number()) s["visits"] = 0;
    return s;
}
// A list of distinct strings from args[k] (false when it isn't a list).
bool idList(const json& args, const char* k, std::vector<std::string>& out) {
    if (!args.contains(k) || !args[k].is_array()) return args.contains(k) && args[k].is_null() ? (out.clear(), true) : false;
    for (const json& x : args[k]) if (x.is_string() && std::find(out.begin(), out.end(), x.get<std::string>()) == out.end()) out.push_back(x.get<std::string>());
    return true;
}
} // namespace

bool GbServer::spaceCanVisit(User& u, const User* me) {
    if (me && me->id == u.id) return true;
    if (u.banned) return false;
    const json& s = spaceOf(u.space);
    if (me && blocks(*me, u)) return false;
    const std::string who = sv(s, "who");
    if (who == "everyone") return true;
    return who == "friends" && me && u.friends.count(me->id) > 0;
}

json GbServer::spaceJson(User& u, const User* me) {
    json& s = spaceOf(u.space);
    const bool mine = me && me->id == u.id;
    auto person = [&](const User& p) {
        return json{{"id", p.id}, {"name", p.username.empty() ? p.name : p.username}, {"userId", p.userId}, {"avatar", p.avatar}, {"verified", isVerified(p)}};
    };
    json items = json::array(), games = json::array();
    for (const json& id : s["items"]) {
        if (!id.is_string() || !u.owned.count(id.get<std::string>())) continue;
        auto a = m_assets.find(id.get<std::string>());
        if (a == m_assets.end()) continue;
        json x = publicAsset(a->second, me);
        std::vector<long long> serials;
        if (a->second.limited)
            for (const json& c : a->second.copies) if (sv(c, "owner") == u.id) serials.push_back(iv(c, "serial"));
        std::sort(serials.begin(), serials.end());
        x["serials"] = serials;
        items.push_back(x);
    }
    for (const json& id : s["games"]) {
        if (!id.is_string()) continue;
        auto a = m_assets.find(id.get<std::string>());
        if (a == m_assets.end() || a->second.kind != "game" || a->second.creator != u.id) continue;
        if (!a->second.meta.value("review", std::string()).empty() || a->second.meta.value("access", std::string("public")) != "public") continue;
        games.push_back(publicAsset(a->second, me));
    }
    json badges = json::array();
    for (const json& b : playerBadgesOf(u)) badges.push_back({{"key", b.value("key", std::string())}, {"name", b.value("name", std::string())}});
    json out = {{"owner", person(u)}, {"theme", sv(s, "theme")}, {"themeName", themeName(sv(s, "theme"))}, {"motto", sv(s, "motto")}, {"who", sv(s, "who")},
                {"mine", mine}, {"items", items}, {"games", games}, {"visits", iv(s, "visits")}, {"likes", s["likes"].size()},
                {"liked", me && has(s["likes"], me->id)}, {"badges", badges}, {"grants", badgesOf(u)}, {"level", levelsJson(u).value("level", 1LL)}};
    if (mine) {
        json guests = json::array();
        for (const json& g : s["guests"]) {
            User* v = findUser(sv(g, "id"));
            if (!v) continue;
            json who = person(*v);
            who["day"] = sv(g, "day");
            guests.push_back(who);
        }
        out["guests"] = guests;
        json themes = json::object();
        for (const auto& [id, n] : kThemes) themes[id] = n;
        out["themes"] = themes;
    }
    return out;
}

json GbServer::spaceOp(const std::string& name, User* me, const json& args) {
    const long long t = Online::unixNow();
    const std::string today = Online::utcDay(t);
    const bool signed_ = me && me->userId != 0;
    if (name == "space.get") {
        const std::string want = sv(args, "id");
        User* u = !want.empty() && want.size() <= 11 && std::all_of(want.begin(), want.end(), ::isdigit) ? findUserId(std::atoll(want.c_str())) : findUser(want);
        if (!u || u->userId == 0) return fail("There's no one with that ID.");
        if (!spaceCanVisit(*u, signed_ ? me : nullptr)) {
            const std::string who = sv(spaceOf(u->space), "who");
            return fail(who == "friends" ? "Only " + (u->username.empty() ? u->name : u->username) + "'s friends can visit this space." : "This space is closed to visitors.");
        }
        json& s = spaceOf(u->space);
        if (signed_ && me->id != u->id && !me->banned) {
            bool already = false;
            for (const json& g : s["guests"]) if (sv(g, "id") == me->id && sv(g, "day") == today) already = true;
            if (!already) {
                s["visits"] = iv(s, "visits") + 1;
                json guests = json::array({{{"id", me->id}, {"day", today}}});
                for (const json& g : s["guests"]) if (sv(g, "id") != me->id && guests.size() < kVisitors) guests.push_back(g);
                s["guests"] = guests;
                saveUsers();
            }
        }
        json r = okay(); r["space"] = spaceJson(*u, signed_ ? me : nullptr); return r;
    }
    if (!signed_) return fail("Sign up to have a space of your own.");
    if (name == "space.set") {
        json& s = spaceOf(me->space);
        if (args.contains("theme")) {
            if (!themeName(sv(args, "theme"))) return fail("Pick one of the looks.");
            s["theme"] = sv(args, "theme");
        }
        if (args.contains("who")) {
            if (!whoOk(sv(args, "who"))) return fail("Pick who can visit: everyone, friends or nobody.");
            s["who"] = sv(args, "who");
        }
        if (args.contains("motto")) s["motto"] = say(sv(args, "motto"), kMotto);
        if (args.contains("items")) {
            std::vector<std::string> ids;
            idList(args, "items", ids);
            if (ids.size() > kShelf) return fail("The shelves hold " + std::to_string(kShelf) + " things.");
            for (const std::string& id : ids) if (!me->owned.count(id)) return fail("You can only show things you own.");
            s["items"] = ids;
        }
        if (args.contains("games")) {
            std::vector<std::string> ids;
            idList(args, "games", ids);
            if (ids.size() > kGames) return fail("The arcade wall holds " + std::to_string(kGames) + " games.");
            for (const std::string& id : ids) {
                auto a = m_assets.find(id);
                if (a == m_assets.end() || a->second.kind != "game" || a->second.creator != me->id) return fail("You can only show games you made.");
            }
            s["games"] = ids;
        }
        saveUsers();
        json r = okay(); r["space"] = spaceJson(*me, me); return r;
    }
    if (name == "space.like") {
        User* u = findUserId(std::atoll(sv(args, "id").c_str()));
        if (!u || !spaceCanVisit(*u, me)) return fail("You can't visit this space.");
        if (u->id == me->id) return fail("You can't like your own space (but we're sure it's great).");
        json& s = spaceOf(u->space);
        json kept = json::array();
        for (const json& x : s["likes"]) if (x != me->id) kept.push_back(x);
        if (!(args.contains("on") && args["on"] == false) && !me->banned) { kept.push_back(me->id); if (kept.size() > kLikesKept) kept.erase(kept.begin()); }
        s["likes"] = kept;
        saveUsers();
        json r = okay(); r["space"] = spaceJson(*u, me); return r;
    }
    if (name == "space.invite") {
        if (me->banned) return fail("Banned accounts can't invite people.");
        json& s = spaceOf(me->space);
        if (sv(s, "invDay") != today) { s["invDay"] = today; s["invToday"] = 0; }
        json invited = json::array();
        if (args.contains("who") && args["who"].is_array()) {
            for (const json& w : args["who"]) {
                if (iv(s, "invToday") >= kInvitesADay) break;
                const long long num = w.is_number() ? w.get<long long>() : w.is_string() ? std::atoll(w.get<std::string>().c_str()) : 0;
                User* u = findUserId(num);
                if (!u || u->id == me->id || u->banned || !me->friends.count(u->id) || blocks(*me, *u)) continue;
                if (std::find(invited.begin(), invited.end(), json(u->userId)) != invited.end()) continue;
                s["invToday"] = iv(s, "invToday") + 1;
                invited.push_back(u->userId);
                notify(u, "space", (me->username.empty() ? me->name : me->username) + " invited you to come and see their space.", std::to_string(me->userId));
            }
        }
        saveUsers();
        if (invited.empty()) return fail(iv(s, "invToday") >= kInvitesADay ? "That's enough invites for today." : "Pick some of your friends to invite.");
        json r = okay(); r["invited"] = invited; return r;
    }
    return fail("Unknown request.");
}
