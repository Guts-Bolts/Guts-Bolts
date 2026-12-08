// Game Jams: staff set a theme and dates, creators enter a game, players vote, and a results page
// shows who won. worker/jams.js has the same rules (and the notes on why). A jam is an official
// "Game jam" event on the calendar (ServerCalendar.cpp) with its own bits kept in event["jam"]:
//   {theme, voteEnd, entries: [{game, by, at}], votes: {account: {game, at, dev, counts, always}}, removed, results}
// Steps by the clock: soon (theme secret) -> making (enter a game) -> voting -> over (results kept).
// Voting: one vote per account, not your own game, only games you've played, accounts kVoteAge days
// old; Farm Guard's held accounts don't count; one counted vote per device; counts hidden until the end.
//   jam.list {when}  jam.get {id}  jam.make {title, text, theme, start, end, voteEnd} (staff)
//   jam.edit {id, ...} (staff)  jam.submit {id, game}  jam.withdraw {id}  jam.vote {id, game}  jam.remove {id, game, reason} (staff)
#include "Server.h"
#include "ServerUtil.h"
#include "../online/Protocol.h"

#include <algorithm>
#include <set>

using json = nlohmann::json;
using namespace ServerUtil;

namespace {
constexpr size_t kTheme = 60, kMostEntries = 500, kReason = 200;
constexpr long long kVoteAge = 3, kShortestVote = 3600, kLongestVote = 14 * 86400;

std::string sv(const json& j, const char* k) {
    if (!j.contains(k)) return "";
    if (j[k].is_string()) return j[k].get<std::string>();
    if (j[k].is_number_integer()) return std::to_string(j[k].get<long long>());
    return "";
}
long long iv(const json& j, const char* k) { return j.contains(k) && j[k].is_number() ? (long long)j[k].get<double>() : 0; }
json& arrOf(json& j, const char* k) { if (!j.contains(k) || !j[k].is_array()) j[k] = json::array(); return j[k]; }
json& objOf(json& j, const char* k) { if (!j.contains(k) || !j[k].is_object()) j[k] = json::object(); return j[k]; }

std::string stage(const json& e, long long t) {
    if (t < iv(e, "start")) return "soon";
    if (t < iv(e, "end")) return "making";
    if (t < iv(e["jam"], "voteEnd")) return "voting";
    return "over";
}
std::string voteProblem(long long end, long long voteEnd) {
    if (!voteEnd) return "Pick when voting ends.";
    if (voteEnd - end < kShortestVote) return "Voting lasts at least an hour after the making part ends.";
    if (voteEnd - end > kLongestVote) return "Voting can last at most 14 days.";
    return "";
}
// worker/jams.js jamTally: the first counted vote per device counts; ties go to the earliest entry.
json jamTally(const json& entries, const json& votes, long long& counted, long long& notCounted) {
    std::map<std::string, long long> n;
    for (const json& x : entries) n[sv(x, "game")] = 0;
    std::vector<const json*> list;
    for (const auto& [id, v] : votes.items()) if (n.count(sv(v, "game"))) list.push_back(&v);
    std::stable_sort(list.begin(), list.end(), [](const json* a, const json* b) { return iv(*a, "at") < iv(*b, "at"); });
    std::set<std::string> devices;
    counted = notCounted = 0;
    for (const json* v : list) {
        const bool always = v->value("always", false);
        const std::string dev = sv(*v, "dev");
        if (!v->value("counts", false) || (!always && !dev.empty() && devices.count(dev))) { ++notCounted; continue; }
        if (!always && !dev.empty()) devices.insert(dev);
        ++n[sv(*v, "game")];
        ++counted;
    }
    std::vector<std::pair<size_t, long long>> order;   // entry index, votes
    for (size_t i = 0; i < entries.size(); ++i) order.push_back({i, n[sv(entries[i], "game")]});
    std::stable_sort(order.begin(), order.end(), [](const auto& a, const auto& b) { return a.second > b.second; });
    json ranked = json::array();
    for (const auto& [i, v] : order) ranked.push_back({{"game", sv(entries[i], "game")}, {"by", sv(entries[i], "by")}, {"votes", v}});
    return ranked;
}
} // namespace

json GbServer::jamGame(const std::string& id) const {
    auto a = m_assets.find(id);
    if (a == m_assets.end()) return {{"id", id}, {"name", "(gone)"}, {"creatorName", "?"}, {"thumb", 0}, {"icon", 0}};
    auto c = m_users.find(a->second.creator);
    return {{"id", a->second.id}, {"name", a->second.name}, {"creator", a->second.creator},
            {"creatorName", c == m_users.end() ? std::string("?") : c->second.name}, {"thumb", a->second.thumb}, {"icon", a->second.icon}};
}

void GbServer::jamFinish(json& e, long long t) {
    json& j = e["jam"];
    if (j.contains("results") || stage(e, t) != "over") return;
    long long counted = 0, notCounted = 0;
    const json ranked = jamTally(arrOf(j, "entries"), objOf(j, "votes"), counted, notCounted);
    j["results"] = {{"ranked", ranked}, {"counted", counted}, {"notCounted", notCounted}, {"at", t}};
    saveCalendar();
    const std::string title = sv(e, "title").substr(0, 60);
    for (size_t i = 0; i < ranked.size(); ++i) {
        const std::string place = i == 0 ? "won" : i == 1 ? "came 2nd in" : i == 2 ? "came 3rd in"
                                : "came " + std::to_string(i + 1) + " of " + std::to_string(ranked.size()) + " in";
        notify(findUser(sv(ranked[i], "by")), "jam", "Your game " + place + " \"" + title + "\"! See the results.", sv(e, "id"));
    }
}

json GbServer::jamJson(const json& e, const User* me, long long t, bool full) const {
    const json& j = e["jam"];
    const std::string st = stage(e, t);
    const bool staff = me && isStaff(*me);
    const json entries = j.contains("entries") && j["entries"].is_array() ? j["entries"] : json::array();
    json out = {{"id", sv(e, "id")}, {"title", sv(e, "title")}, {"start", iv(e, "start")}, {"end", iv(e, "end")},
                {"voteEnd", iv(j, "voteEnd")}, {"stage", st}, {"theme", st == "soon" && !staff ? std::string() : sv(j, "theme")},
                {"entries", entries.size()}, {"at", iv(e, "at")}};
    if (!full) return out;
    std::string mine, myVote;
    if (me && me->userId != 0) {
        for (const json& x : entries) if (sv(x, "by") == me->id) mine = sv(x, "game");
        if (j.contains("votes") && j["votes"].contains(me->id)) myVote = sv(j["votes"][me->id], "game");
    }
    json list = json::array();
    for (const json& x : entries) {
        json g = jamGame(sv(x, "game"));
        g["at"] = iv(x, "at");
        g["played"] = me && std::find(me->played.begin(), me->played.end(), sv(x, "game")) != me->played.end();
        list.push_back(g);
    }
    out["text"] = sv(e, "text"); out["canEdit"] = staff;
    out["going"] = e.contains("going") && e["going"].is_array() ? e["going"].size() : 0;
    out["mine"] = mine; out["myVote"] = myVote; out["list"] = list;
    if (staff) {
        json removed = json::array();
        if (j.contains("removed") && j["removed"].is_array())
            for (const json& x : j["removed"]) { json g = jamGame(sv(x, "game")); g["reason"] = sv(x, "reason"); g["at"] = iv(x, "at"); removed.push_back(g); }
        out["removed"] = removed;
    }
    out["results"] = nullptr;
    if (j.contains("results")) {
        const json& r = j["results"];
        json ranked = json::array();
        long long place = 0;
        for (const json& x : r["ranked"]) { json g = jamGame(sv(x, "game")); g["place"] = ++place; g["votes"] = iv(x, "votes"); ranked.push_back(g); }
        out["results"] = {{"counted", iv(r, "counted")}, {"notCounted", iv(r, "notCounted")}, {"ranked", ranked}};
    }
    return out;
}

json GbServer::jamOp(const std::string& name, User* me, const json& args) {
    const long long t = Online::unixNow();
    json& all = m_calendar["events"];
    if (name == "jam.list") {
        const bool past = sv(args, "when") == "past";
        std::vector<json*> list;
        for (auto& [id, e] : all.items()) {
            if (!e.contains("jam") || !e["jam"].is_object()) continue;
            jamFinish(e, t);
            if (past == (t >= iv(e["jam"], "voteEnd"))) list.push_back(&e);
        }
        std::sort(list.begin(), list.end(), [&](const json* x, const json* y) {
            return past ? iv((*x)["jam"], "voteEnd") > iv((*y)["jam"], "voteEnd") : iv(*x, "start") < iv(*y, "start");
        });
        json out = json::array();
        for (const json* e : list) { if (out.size() >= 100) break; out.push_back(jamJson(*e, me, t, false)); }
        json r = okay(); r["jams"] = out; return r;
    }
    const bool staff = me && me->userId != 0 && isStaff(*me);
    // The theme and voting end, checked ("" = fine).
    auto jamBits = [&](const json* old, std::string& theme, long long& voteEnd) -> std::string {
        theme = say(sv(args, "theme"), kTheme);
        if (theme.empty()) return "Give the jam a theme.";
        voteEnd = iv(args, "voteEnd");
        if (old && voteEnd == iv((*old)["jam"], "voteEnd") && iv(args, "end") == iv(*old, "end")) return "";
        return voteProblem(iv(args, "end"), voteEnd);
    };
    json calArgs = args;
    calArgs["kind"] = "jam"; calArgs["link"] = ""; calArgs["group"] = "";
    if (name == "jam.make") {
        if (!staff) return fail("Only staff can start a game jam.");
        std::string theme; long long voteEnd = 0;
        calArgs.erase("id");
        // (the calendar checks the name and times first, like worker/jams.js)
        if (say(sv(args, "title"), 80).empty()) return fail("Give your event a name.");
        if (std::string bad = jamBits(nullptr, theme, voteEnd); !bad.empty()) return fail(bad);
        json r = calendarOp("calendar.make", me, calArgs);
        if (!r.value("ok", false)) return r;
        json& e = all[r["event"].value("id", std::string())];
        e["jam"] = {{"theme", theme}, {"voteEnd", voteEnd}, {"entries", json::array()}, {"votes", json::object()}, {"removed", json::array()}};
        saveCalendar();
        json out = okay(); out["jam"] = jamJson(e, me, t, true); return out;
    }
    const std::string id = sv(args, "id");
    if (id.empty() || !all.contains(id) || !all[id].contains("jam") || !all[id]["jam"].is_object()) return fail("That game jam doesn't exist (any more).");
    json& e = all[id];
    json& j = e["jam"];
    jamFinish(e, t);
    const std::string st = stage(e, t);
    auto answer = [&]() { json r = okay(); r["jam"] = jamJson(e, me, t, true); return r; };
    if (name == "jam.get") return answer();
    if (!me || me->userId == 0) return fail("Sign up to join game jams.");
    json& entries = arrOf(j, "entries");
    json& votes = objOf(j, "votes");
    if (name == "jam.edit") {
        if (!staff) return fail("Only staff can change a game jam.");
        if (st == "over") return fail("This jam is over; its results are final.");
        std::string theme; long long voteEnd = 0;
        if (say(sv(args, "title"), 80).empty()) return fail("Give your event a name.");
        if (std::string bad = jamBits(&e, theme, voteEnd); !bad.empty()) return fail(bad);
        m_jamEditing = true;
        json r = calendarOp("calendar.edit", me, calArgs);
        m_jamEditing = false;
        if (!r.value("ok", false)) return r;
        j["theme"] = theme; j["voteEnd"] = voteEnd;
        saveCalendar();
        return answer();
    }
    if (name == "jam.submit") {
        if (st == "soon") return fail("This jam hasn't started yet.");
        if (st != "making") return fail("Entries for this jam are closed.");
        auto a = m_assets.find(sv(args, "game"));
        if (a == m_assets.end() || a->second.kind != "game" || a->second.creator != me->id) return fail("Pick one of your own published games.");
        const Asset& g = a->second;
        if (!g.meta.value("review", std::string()).empty()) return fail("That game is waiting for (or didn't pass) a staff check.");
        if (g.meta.value("access", std::string("public")) != "public") return fail("Make the game public first, so people can play it.");
        long long updated = std::max(g.created, g.meta.value("updated", 0LL));
        for (const json& v : g.versions) if (v.is_object()) updated = std::max(updated, iv(v, "at"));
        if (updated < iv(e, "start")) return fail("Your game has to be made (or updated) after the jam started.");
        for (const json& x : entries) if (sv(x, "game") == g.id && sv(x, "by") != me->id) return fail("That game is already in this jam.");
        bool swapped = false;
        for (json& x : entries) if (sv(x, "by") == me->id) { x = {{"game", g.id}, {"by", me->id}, {"at", t}}; swapped = true; }
        if (!swapped) {
            if (entries.size() >= kMostEntries) return fail("This jam is full.");
            entries.push_back({{"game", g.id}, {"by", me->id}, {"at", t}});
            json& going = arrOf(e, "going");
            if (std::find(going.begin(), going.end(), json(me->id)) == going.end()) going.push_back(me->id);
        }
        saveCalendar();
        return answer();
    }
    if (name == "jam.withdraw") {
        if (st != "making") return fail("You can only take your game out while the jam is on.");
        auto it = std::find_if(entries.begin(), entries.end(), [&](const json& x) { return sv(x, "by") == me->id; });
        if (it == entries.end()) return fail("You haven't entered this jam.");
        entries.erase(it);
        saveCalendar();
        return answer();
    }
    if (name == "jam.vote") {
        if (st != "voting") return fail(st == "over" ? "Voting for this jam has ended." : "Voting starts when the making part ends.");
        const std::string game = sv(args, "game");
        if (game.empty()) { votes.erase(me->id); saveCalendar(); return answer(); }
        const json* x = nullptr;
        for (const json& y : entries) if (sv(y, "game") == game) x = &y;
        if (!x) return fail("That game isn't in this jam.");
        if (sv(*x, "by") == me->id) return fail("You can't vote for your own game.");
        if (!staff && t - (me->created ? me->created : t) < kVoteAge * 86400)
            return fail("New accounts can vote after " + std::to_string(kVoteAge) + " days. Play the entries in the meantime!");
        if (std::find(me->played.begin(), me->played.end(), game) == me->played.end()) return fail("Play the game first, then you can vote for it.");
        if (const User* owner = findUser(sv(*x, "by")); owner && blocks(*me, *owner)) return fail("You can't vote for this game.");
        const bool fine = staff || (me->farm.is_object() && me->farm.value("ok", false));
        std::string dev;
        if (me->farm.is_object() && me->farm.contains("dev") && me->farm["dev"].is_array() && !me->farm["dev"].empty() && me->farm["dev"][0].is_string())
            dev = me->farm["dev"][0].get<std::string>();
        const bool counts = !me->banned && farmHold(*me).empty();
        const long long keepAt = votes.contains(me->id) ? iv(votes[me->id], "at") : t;   // (changing your vote keeps your place)
        votes[me->id] = {{"game", game}, {"at", keepAt}, {"dev", dev}, {"counts", counts}, {"always", fine}};
        saveCalendar();
        return answer();
    }
    if (name == "jam.remove") {
        if (!staff) return fail("Only staff can take an entry out.");
        if (st == "over") return fail("This jam is over; its results are final.");
        const std::string game = sv(args, "game");
        auto it = std::find_if(entries.begin(), entries.end(), [&](const json& x) { return sv(x, "game") == game; });
        if (it == entries.end()) return fail("That game isn't in this jam.");
        std::string reason = say(sv(args, "reason"), kReason);
        if (reason.empty()) reason = "It broke the jam's rules.";
        const std::string by = sv(*it, "by");
        entries.erase(it);
        arrOf(j, "removed").push_back({{"game", game}, {"by", by}, {"reason", reason}, {"at", t}});
        for (auto v = votes.begin(); v != votes.end();) { if (sv(*v, "game") == game) v = votes.erase(v); else ++v; }
        saveCalendar();
        staffDid(*me, "calendar", "Took \"" + jamGame(game).value("name", std::string()) + "\" out of the jam \"" + sv(e, "title") + "\": " + reason, by);
        notify(findUser(by), "jam", "Staff took your game out of \"" + sv(e, "title").substr(0, 60) + "\": " + reason, id);
        return answer();
    }
    return fail("Unknown request.");
}
