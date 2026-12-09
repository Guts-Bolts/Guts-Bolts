// Close friends: favourite (pinned) friends, "played with recently", and playtime milestones.
// worker/close-friends.js has the same rules (and the notes on why):
//   kept with the account (users.json "social"): {pinned: [ids], with: [{id, game, at}], secs, miles: [hours]}
//   friends.pin {user, on} -> {pinned}       friends.recent {} -> {people}
//   friends.list: pinned friends first, with "pinned": true
//   profile: "playtime": {hours, milestone}
#include "Server.h"
#include "ServerUtil.h"
#include "../online/Protocol.h"

#include <algorithm>

using json = nlohmann::json;
using namespace ServerUtil;

namespace {
constexpr size_t    kMaxPinned = 10, kMaxWith = 30;
constexpr long long kMaxStay = 12 * 3600;
const int kMilestones[] = {1, 10, 25, 50, 100, 250, 500, 1000};

json& socialOf(json& s) {
    if (!s.is_object()) s = json::object();
    for (const char* k : {"pinned", "with", "miles"}) if (!s.contains(k) || !s[k].is_array()) s[k] = json::array();
    if (!s.contains("secs") || !s["secs"].is_number() || s["secs"].get<long long>() < 0) s["secs"] = 0;
    return s;
}
bool contains(const json& arr, const std::string& id) {
    for (const json& x : arr) if (x.is_string() && x.get<std::string>() == id) return true;
    return false;
}
} // namespace

json GbServer::playtimeJson(const User& u) const {
    long long secs = 0; int best = 0;
    if (u.social.is_object()) {
        if (u.social.contains("secs") && u.social["secs"].is_number()) secs = std::max(0LL, u.social["secs"].get<long long>());
        if (u.social.contains("miles") && u.social["miles"].is_array())
            for (const json& h : u.social["miles"])
                if (h.is_number_integer() && std::find(std::begin(kMilestones), std::end(kMilestones), h.get<int>()) != std::end(kMilestones))
                    best = std::max(best, h.get<int>());
    }
    return {{"hours", secs / 3600}, {"milestone", best}};
}

void GbServer::sortPinnedFriends(User& me, json& friends) {
    const json& pinned = socialOf(me.social)["pinned"];
    auto rank = [&](const json& f) {
        const std::string id = f.value("id", std::string());
        for (size_t i = 0; i < pinned.size(); ++i) if (pinned[i] == id) return (long long)i;
        return (long long)kMaxPinned + 1;
    };
    for (json& f : friends) if (rank(f) <= (long long)kMaxPinned) f["pinned"] = true;
    std::vector<json> v(friends.begin(), friends.end());
    std::stable_sort(v.begin(), v.end(), [&](const json& a, const json& b) { return rank(a) < rank(b); });
    friends = json(v);
}

void GbServer::unpinFriend(User& u, const std::string& otherId) {
    if (!u.social.is_object() || !u.social.contains("pinned") || !u.social["pinned"].is_array()) return;
    json kept = json::array();
    for (const json& x : u.social["pinned"]) if (x != otherId) kept.push_back(x);
    u.social["pinned"] = kept;
}

void GbServer::notePlayedTogether(const Session& s, const std::string& joinerId) {
    User* joiner = findUser(joinerId);
    if (!joiner || joiner->userId == 0) return;
    std::vector<std::string> others;
    if (!s.dedicated) others.push_back(s.host);
    for (const Client* p : s.players) if (p && !p->account.empty()) others.push_back(p->account);
    std::string game;
    if (auto a = m_assets.find(s.game); a != m_assets.end() && a->second.kind == "game") game = a->first;
    const long long t = Online::unixNow();
    auto add = [&](User& u, const std::string& otherId) {
        json list = json::array({{{"id", otherId}, {"game", game}, {"at", t}}});
        for (const json& x : socialOf(u.social)["with"])
            if (x.is_object() && x.value("id", std::string()) != otherId && list.size() < kMaxWith) list.push_back(x);
        u.social["with"] = list;
    };
    bool changed = false;
    for (const std::string& id : others) {
        if (id == joiner->id) continue;
        User* u = findUser(id);
        if (!u || u->userId == 0) continue;
        add(*joiner, u->id);
        add(*u, joiner->id);
        changed = true;
    }
    if (changed) saveUsers();
}

void GbServer::addPlaytime(const std::string& accountId, long long seconds) {
    User* u = findUser(accountId);
    if (!u || u->userId == 0 || seconds <= 0) return;
    json& s = socialOf(u->social);
    s["secs"] = s["secs"].get<long long>() + std::min(seconds, kMaxStay);
    const long long hours = s["secs"].get<long long>() / 3600;
    for (int h : kMilestones) {
        if (h > hours) continue;
        bool had = false;
        for (const json& x : s["miles"]) if (x == h) had = true;
        if (had) continue;
        s["miles"].push_back(h);
        notify(u, "milestone", "You've played " + std::to_string(h) + (h == 1 ? " hour" : " hours") +
               " on Guts&Bolts! Your profile shows a new playtime badge.", std::to_string(u->userId), false);
    }
    saveUsers();
}

json GbServer::closeFriendsOp(const std::string& name, User& me, const json& args) {
    if (me.userId == 0) return fail("Sign up first.");
    json& s = socialOf(me.social);
    if (name == "friends.pin") {
        User* them = findPerson(args.contains("user") && args["user"].is_number_integer()
                                    ? std::to_string(args["user"].get<long long>()) : args.value("user", std::string()));
        if (!them || them->userId == 0) return fail("There's no account with that ID on this server.");
        const bool on = !(args.contains("on") && args["on"].is_boolean() && !args["on"].get<bool>());
        if (on) {
            if (!me.friends.count(them->id)) return fail("You can only pin your friends.");
            if (!contains(s["pinned"], them->id)) {
                if (s["pinned"].size() >= kMaxPinned) return fail("You can pin up to " + std::to_string(kMaxPinned) + " friends. Unpin someone first.");
                s["pinned"].push_back(them->id);
            }
        } else unpinFriend(me, them->id);
        saveUsers();
        json r = okay();
        r["pinned"] = s["pinned"];
        return r;
    }
    if (name == "friends.recent") {
        json people = json::array();
        for (const json& x : s["with"]) {
            if (!x.is_object()) continue;
            User* u = findUser(x.value("id", std::string()));
            if (!u || u->userId == 0 || blocks(me, *u) || blocks(*u, me)) continue;
            json game = nullptr;
            if (auto a = m_assets.find(x.value("game", std::string())); a != m_assets.end() && canSee(a->second, me))
                game = {{"id", a->first}, {"name", a->second.name}};
            people.push_back({{"id", u->id}, {"userId", u->userId}, {"username", u->username}, {"name", u->name},
                              {"verified", isVerified(*u)}, {"game", game}, {"at", x.value("at", 0LL)}, {"friend", me.friends.count(u->id) > 0}});
        }
        json r = okay();
        r["people"] = people;
        return r;
    }
    return fail("Unknown request.");
}
