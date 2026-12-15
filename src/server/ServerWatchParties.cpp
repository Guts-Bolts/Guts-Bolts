// Watch parties: watch a video (or a live stream) together, in sync, with a little chat.
// worker/watch-parties.js has the same rules (and the notes on why):
//   - the host's player sends watch.sync {playing, pos}; everyone's page asks watch.get every few
//     seconds and works out where the video should be (pos + time since `at`, when playing)
//   - the host's friends and people the host invited can come; blocked people can't
//   - up to kMost people, chat keeps the last kChatKept lines, a party ends after kIdle quiet
//     or when the host ends it; the host can let everyone control the video
//   watch.make {kind, what}  watch.get {id, after}  watch.join {id}  watch.leave {id}
//   watch.sync {id, playing, pos}  watch.say {id, text}  watch.invite {id, who}  watch.set {id, anyone}
//   watch.end {id}  watch.mine {}
// Parties are kept in memory only (m_parties): they last a few hours, so a restart just ends them.
#include "Server.h"
#include "ServerUtil.h"
#include "../core/Account.h"
#include "../online/Protocol.h"

#include <algorithm>
#include <chrono>
#include <cmath>

using json = nlohmann::json;
using namespace ServerUtil;

namespace {
constexpr size_t kMost = 30, kChatKept = 100, kSay = 300, kInvitesAtOnce = 20, kOpenPerHost = 3;
constexpr long long kIdle = 6 * 3600, kHere = 20;

std::string sv(const json& j, const char* k) {
    if (!j.contains(k)) return "";
    if (j[k].is_string()) return j[k].get<std::string>();
    if (j[k].is_number_integer()) return std::to_string(j[k].get<long long>());
    return "";
}
long long iv(const json& j, const char* k) { return j.contains(k) && j[k].is_number() ? (long long)j[k].get<double>() : 0; }
double dv(const json& j, const char* k) { return j.contains(k) && j[k].is_number() ? j[k].get<double>() : 0.0; }
bool has(const json& arr, const std::string& id) { return arr.is_array() && std::find(arr.begin(), arr.end(), json(id)) != arr.end(); }
void drop(json& arr, const std::string& id) {
    json kept = json::array();
    for (const json& x : arr) if (x != id) kept.push_back(x);
    arr = kept;
}
long long nowMs() {
    return (long long)std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
}
// worker/watch-parties.js partyPosition: where the video should be at `ms`.
double positionAt(const json& st, long long ms) {
    if (!st.value("playing", false)) return dv(st, "pos");
    return dv(st, "pos") + (double)std::max(0LL, ms - iv(st, "at")) / 1000.0;
}
} // namespace

bool GbServer::watchCanCome(const json& p, const User& me) {
    if (me.userId == 0 || me.banned) return false;
    if (has(p["members"], me.id) || sv(p, "host") == me.id) return true;
    User* host = findUser(sv(p, "host"));
    if (!host || blocks(me, *host)) return false;
    return has(p["invited"], me.id) || host->friends.count(me.id) > 0;
}

json GbServer::watchJson(const json& p, const User& me) {
    auto person = [&](const std::string& id) {
        auto u = m_users.find(id);
        if (u == m_users.end()) return json{{"id", id}, {"name", "?"}, {"userId", 0}, {"avatar", nullptr}};
        return json{{"id", id}, {"name", u->second.username.empty() ? u->second.name : u->second.username}, {"userId", u->second.userId}, {"avatar", u->second.avatar}};
    };
    const long long t = Online::unixNow(), ms = nowMs();
    const std::string id = sv(p, "id");
    json watching = {{"title", sv(p, "title")}, {"gone", true}};
    const std::string what = sv(p, "what");
    if (sv(p, "kind") == "video") {
        const json& vids = m_videos["videos"];
        if (vids.contains(what) && videoCanSee(vids[what], &me)) {
            const json v = videoJson(vids[what], &me, false);
            const std::string by = v.contains("by") && v["by"].is_object() ? (sv(v["by"], "username").empty() ? sv(v["by"], "name") : sv(v["by"], "username")) : "";
            watching = {{"title", sv(v, "title")}, {"by", by}, {"src", sv(v, "src")}, {"poster", sv(v, "poster")}, {"live", false}, {"secs", iv(v, "secs")}, {"gone", false}};
        }
    } else {
        const json& ss = m_streams["streams"];
        if (ss.contains(what)) {
            const json& s = ss[what];
            watching = {{"title", sv(s, "title")}, {"by", person(sv(s, "by"))["name"]}, {"live", sv(s, "state") == "live"}, {"gone", sv(s, "state") != "live"}};
        }
    }
    json people = json::array();
    const auto seen = m_partySeen.find(id);
    for (const json& m : p["members"]) {
        if (!m.is_string()) continue;
        json who = person(m.get<std::string>());
        long long last = 0;
        if (seen != m_partySeen.end()) { auto it = seen->second.find(m.get<std::string>()); if (it != seen->second.end()) last = it->second; }
        who["here"] = t - last < kHere;
        people.push_back(who);
    }
    const json& st = p["state"];
    const bool member = has(p["members"], me.id), mine = sv(p, "host") == me.id;
    return {{"id", id}, {"kind", sv(p, "kind")}, {"what", what}, {"host", person(sv(p, "host"))}, {"at", iv(p, "at")}, {"anyone", p.value("anyone", false)},
            {"mine", mine}, {"member", member}, {"canControl", mine || (p.value("anyone", false) && member)},
            {"state", {{"playing", st.value("playing", false)}, {"pos", dv(st, "pos")}, {"at", iv(st, "at")}, {"now", ms}, {"should", positionAt(st, ms)}}},
            {"people", people}, {"watching", watching}};
}

json GbServer::watchOp(const std::string& name, User& me, const json& args) {
    const long long t = Online::unixNow();
    // Parties nobody touched for kIdle go away.
    for (auto it = m_parties.begin(); it != m_parties.end();) {
        if (t - iv(*it, "last") > kIdle) { m_partySeen.erase(it.key()); it = m_parties.erase(it); } else ++it;
    }
    if (me.userId == 0) return fail("Sign up to watch with friends.");
    if (name == "watch.mine") {
        std::vector<const json*> list;
        for (const auto& [id, p] : m_parties.items())
            if (sv(p, "host") == me.id || has(p["members"], me.id) || has(p["invited"], me.id) || (me.friends.count(sv(p, "host")) && watchCanCome(p, me)))
                list.push_back(&p);
        std::sort(list.begin(), list.end(), [](const json* a, const json* b) { return iv(*a, "last") > iv(*b, "last"); });
        json out = json::array();
        for (const json* p : list) { if (out.size() >= 20) break; out.push_back(watchJson(*p, me)); }
        json r = okay(); r["parties"] = out; return r;
    }
    if (name == "watch.make") {
        if (me.banned) return fail("Banned accounts can't start watch parties.");
        const std::string kind = sv(args, "kind") == "stream" ? "stream" : "video", what = sv(args, "what");
        std::string title;
        if (kind == "video") {
            const json& vids = m_videos["videos"];
            if (!vids.contains(what) || !videoCanSee(vids[what], &me) || sv(vids[what], "state") != "ready") return fail("That video can't be watched right now.");
            title = sv(vids[what], "title");
        } else {
            const json& ss = m_streams["streams"];
            if (!ss.contains(what) || sv(ss[what], "state") != "live") return fail("That stream isn't live right now.");
            title = sv(ss[what], "title");
        }
        // (the oldest of your parties makes room)
        std::vector<std::string> mine;
        for (const auto& [id, p] : m_parties.items()) if (sv(p, "host") == me.id) mine.push_back(id);
        if (mine.size() >= kOpenPerHost) {
            std::string oldest = mine[0];
            for (const std::string& id : mine) if (iv(m_parties[id], "last") < iv(m_parties[oldest], "last")) oldest = id;
            m_parties.erase(oldest); m_partySeen.erase(oldest);
        }
        const std::string id = "w" + Account::randomHex(6);
        m_parties[id] = {{"id", id}, {"kind", kind}, {"what", what}, {"title", title}, {"host", me.id}, {"members", json::array({me.id})},
                         {"invited", json::array()}, {"anyone", false}, {"state", {{"playing", false}, {"pos", 0.0}, {"at", nowMs()}}},
                         {"chat", json::array()}, {"n", 0}, {"at", t}, {"last", t}};
        json r = okay(); r["party"] = watchJson(m_parties[id], me); return r;
    }
    const std::string id = sv(args, "id");
    if (id.empty() || !m_parties.contains(id)) return fail("That watch party has ended.");
    json& p = m_parties[id];
    const bool host = sv(p, "host") == me.id;
    auto answer = [&]() { json r = okay(); r["party"] = watchJson(p, me); return r; };
    const char* closed = "This watch party is for the host's friends and people they invited.";
    if (name == "watch.get") {
        if (!watchCanCome(p, me)) return fail(closed);
        if (has(p["members"], me.id)) m_partySeen[id][me.id] = t;
        const long long after = iv(args, "after");
        json chat = json::array();
        for (const json& c : p["chat"]) {
            if (iv(c, "n") <= after) continue;
            User* by = findUser(sv(c, "by"));
            if (by && blocks(me, *by)) continue;
            json who = by ? json{{"id", by->id}, {"name", by->username.empty() ? by->name : by->username}, {"userId", by->userId}, {"avatar", by->avatar}}
                          : json{{"id", sv(c, "by")}, {"name", "?"}, {"userId", 0}, {"avatar", nullptr}};
            chat.push_back({{"n", iv(c, "n")}, {"by", who}, {"text", sv(c, "text")}, {"at", iv(c, "at")}});
        }
        json r = answer(); r["chat"] = chat; return r;
    }
    if (name == "watch.join") {
        if (!watchCanCome(p, me)) return fail(closed);
        if (!has(p["members"], me.id)) {
            if (p["members"].size() >= kMost) return fail("This watch party is full.");
            p["members"].push_back(me.id);
            drop(p["invited"], me.id);
            p["last"] = t;
        }
        return answer();
    }
    if (name == "watch.leave") {
        if (host) { m_parties.erase(id); m_partySeen.erase(id); return okay(); }
        drop(p["members"], me.id);
        return okay();
    }
    if (name == "watch.end") {
        if (!host && !isStaff(me)) return fail("Only the host can end the party.");
        m_parties.erase(id); m_partySeen.erase(id);
        return okay();
    }
    if (!has(p["members"], me.id)) return fail("Join the party first.");
    if (name == "watch.sync") {
        if (!host && !p.value("anyone", false)) return fail("Only the host controls the video in this party.");
        if (!args.contains("pos") || !args["pos"].is_number()) return fail("That isn't a place in the video.");
        const double pos = args["pos"].get<double>();
        if (!std::isfinite(pos) || pos < 0 || pos > 24 * 3600) return fail("That isn't a place in the video.");
        p["state"] = {{"playing", args.contains("playing") && args["playing"] == true}, {"pos", pos}, {"at", nowMs()}};
        p["last"] = t;
        return answer();
    }
    if (name == "watch.say") {
        if (me.banned) return fail("Banned accounts can't chat.");
        const std::string text = say(sv(args, "text"), kSay);
        if (text.empty()) return fail("Write something first.");
        p["n"] = iv(p, "n") + 1;
        p["chat"].push_back({{"n", iv(p, "n")}, {"by", me.id}, {"text", text}, {"at", t}});
        if (p["chat"].size() > kChatKept) p["chat"].erase(p["chat"].begin(), p["chat"].begin() + (long)(p["chat"].size() - kChatKept));
        p["last"] = t;
        return answer();
    }
    if (!host) return fail("Only the host can do that.");
    if (name == "watch.set") {
        p["anyone"] = args.contains("anyone") && args["anyone"] == true;
        return answer();
    }
    if (name == "watch.invite") {
        json invited = json::array();
        if (args.contains("who") && args["who"].is_array()) {
            size_t n = 0;
            for (const json& w : args["who"]) {
                if (++n > kInvitesAtOnce) break;
                const long long num = w.is_number() ? w.get<long long>() : w.is_string() ? std::atoll(w.get<std::string>().c_str()) : 0;
                User* u = findUserId(num);
                if (!u || u->id == me.id || u->banned || blocks(me, *u) || !me.friends.count(u->id)) continue;
                if (has(p["members"], u->id) || has(p["invited"], u->id)) continue;
                p["invited"].push_back(u->id);
                invited.push_back(u->userId);
                notify(u, "watchparty", (me.username.empty() ? me.name : me.username) + " invited you to watch \"" + sv(p, "title").substr(0, 60) + "\" together.", id);
            }
        }
        if (invited.empty()) return fail("Pick friends who aren't in the party yet.");
        p["last"] = t;
        json r = answer(); r["invited"] = invited; return r;
    }
    return fail("Unknown request.");
}
