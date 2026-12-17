// G&B Convention: a virtual event with booths for games, creator talks and community hangouts.
// worker/convention.js has the same rules (and the notes on why). A convention is a staff
// "Convention" event on the calendar (ServerCalendar.cpp, kind "con") with its own bits kept in
// event["con"]: {booths: [{id, by, game, pitch, video, state, note, at, visits}], talks, hangouts,
// stamps: {account: [booth ids]}, passport: [accounts that got the passport XP]}.
//   - booths: creators ask with one of their public games (one per account); staff say yes or no
//   - talks and hangouts: staff add them; links stay inside G&B
//   - passport: while it's on, visiting a booth stamps it; kPassport stamps give kPassportXp once
//   con.list {when}  con.get {id}  con.make / con.edit {title, text, start, end} (staff)
//   con.apply {id, game, pitch, video}  con.leave {id}  con.review {id, booth, ok, note} (staff)
//   con.talk {id, title, speaker, start, minutes, link}  con.hangout {id, title, link}  con.drop {id, what, item} (staff)
//   con.stamp {id, booth}
#include "Server.h"
#include "ServerUtil.h"
#include "../core/Account.h"
#include "../online/Protocol.h"

#include <algorithm>
#include <regex>

using json = nlohmann::json;
using namespace ServerUtil;

namespace {
constexpr size_t kPitch = 300, kTalkTitle = 100, kSpeaker = 60, kMostBooths = 300, kMostTalks = 60, kMostHangouts = 30, kNote = 200;
constexpr long long kPassport = 5, kPassportXp = 50;

std::string sv(const json& j, const char* k) {
    if (!j.contains(k)) return "";
    if (j[k].is_string()) return j[k].get<std::string>();
    if (j[k].is_number_integer()) return std::to_string(j[k].get<long long>());
    return "";
}
long long iv(const json& j, const char* k) { return j.contains(k) && j[k].is_number() ? (long long)j[k].get<double>() : 0; }
bool has(const json& arr, const std::string& id) { return arr.is_array() && std::find(arr.begin(), arr.end(), json(id)) != arr.end(); }
json& arrOf(json& j, const char* k) { if (!j.contains(k) || !j[k].is_array()) j[k] = json::array(); return j[k]; }
json& objOf(json& j, const char* k) { if (!j.contains(k) || !j[k].is_object()) j[k] = json::object(); return j[k]; }
std::string stage(const json& e, long long t) { return t < iv(e, "start") ? "soon" : t < iv(e, "end") ? "on" : "over"; }
// The same as ServerCalendar.cpp calendarLink: "#/..." ("" for none), false when it goes somewhere else.
bool siteLink(std::string l, std::string& out) {
    out.clear();
    while (!l.empty() && l.front() == ' ') l.erase(l.begin());
    while (!l.empty() && l.back() == ' ') l.pop_back();
    if (l.empty()) return true;
    l = std::regex_replace(l, std::regex("^https://(www\\.)?gutsandbolts\\.net", std::regex::icase), "");
    l = std::regex_replace(l, std::regex("^/app/?"), "");
    if (!std::regex_match(l, std::regex("^#/[A-Za-z0-9\\-_/?=&.%]{1,200}$")) || l.find("//") != std::string::npos) return false;
    out = l;
    return true;
}
} // namespace

json GbServer::conJson(const json& e, const User* me, long long t, bool full) const {
    const json& c = e["con"];
    const json booths = c.contains("booths") && c["booths"].is_array() ? c["booths"] : json::array();
    size_t ok = 0;
    for (const json& b : booths) if (sv(b, "state") == "ok") ++ok;
    json out = {{"id", sv(e, "id")}, {"title", sv(e, "title")}, {"start", iv(e, "start")}, {"end", iv(e, "end")}, {"stage", stage(e, t)},
                {"booths", ok}, {"talks", c.contains("talks") && c["talks"].is_array() ? c["talks"].size() : 0}, {"at", iv(e, "at")}};
    if (!full) return out;
    const bool signed_ = me && me->userId != 0, staff = signed_ && isStaff(*me);
    const json stamps = signed_ && c.contains("stamps") && c["stamps"].contains(me->id) ? c["stamps"][me->id] : json::array();
    auto booth = [&](const json& b) {
        auto a = m_assets.find(sv(b, "game"));
        json g = {{"id", sv(b, "game")}, {"name", "(gone)"}, {"creatorName", "?"}, {"thumb", 0}, {"icon", 0}};
        if (a != m_assets.end()) {
            auto u = m_users.find(a->second.creator);
            g = {{"id", a->second.id}, {"name", a->second.name}, {"creator", a->second.creator},
                 {"creatorName", u == m_users.end() ? std::string("?") : (u->second.username.empty() ? u->second.name : u->second.username)},
                 {"thumb", a->second.thumb}, {"icon", a->second.icon}};
        }
        g["booth"] = sv(b, "id"); g["pitch"] = sv(b, "pitch"); g["video"] = sv(b, "video"); g["visits"] = iv(b, "visits");
        g["stamped"] = has(stamps, sv(b, "id")); g["state"] = sv(b, "state"); g["note"] = sv(b, "note");
        return g;
    };
    json list = json::array(), pending = json::array(), mine = nullptr;
    for (const json& b : booths) {
        if (sv(b, "state") == "ok") list.push_back(booth(b));
        if (sv(b, "state") == "pending") pending.push_back(booth(b));
        if (signed_ && sv(b, "by") == me->id) mine = booth(b);
    }
    json talks = c.contains("talks") && c["talks"].is_array() ? c["talks"] : json::array();
    std::stable_sort(talks.begin(), talks.end(), [](const json& a, const json& b) { return iv(a, "start") < iv(b, "start"); });
    const json going = e.contains("going") && e["going"].is_array() ? e["going"] : json::array();
    out["text"] = sv(e, "text"); out["canEdit"] = staff; out["going"] = going.size(); out["amGoing"] = signed_ && has(going, me->id);
    out["list"] = list; out["mine"] = mine;
    if (staff) out["pending"] = pending;
    out["talks"] = talks;
    out["hangouts"] = c.contains("hangouts") && c["hangouts"].is_array() ? c["hangouts"] : json::array();
    out["stamps"] = stamps.size(); out["passport"] = kPassport;
    out["passportDone"] = signed_ && c.contains("passport") && has(c["passport"], me->id);
    return out;
}

json GbServer::conOp(const std::string& name, User* me, const json& args) {
    const long long t = Online::unixNow();
    json& all = m_calendar["events"];
    if (name == "con.list") {
        const bool past = sv(args, "when") == "past";
        std::vector<const json*> list;
        for (const auto& [id, e] : all.items()) {
            if (!e.contains("con") || !e["con"].is_object()) continue;
            if (past == (t >= iv(e, "end"))) list.push_back(&e);
        }
        std::sort(list.begin(), list.end(), [&](const json* x, const json* y) { return past ? iv(*x, "end") > iv(*y, "end") : iv(*x, "start") < iv(*y, "start"); });
        json out = json::array();
        for (const json* e : list) { if (out.size() >= 50) break; out.push_back(conJson(*e, me, t, false)); }
        json r = okay(); r["cons"] = out; return r;
    }
    const bool staff = me && me->userId != 0 && isStaff(*me);
    json calArgs = {{"title", sv(args, "title")}, {"text", sv(args, "text")}, {"kind", "con"}, {"start", iv(args, "start")}, {"end", iv(args, "end")}, {"link", ""}, {"group", ""}};
    if (name == "con.make") {
        if (!staff) return fail("Only staff can put on a convention.");
        m_conMaking = true;
        json r = calendarOp("calendar.make", me, calArgs);
        m_conMaking = false;
        if (!r.value("ok", false)) return r;
        json& e = all[r["event"].value("id", std::string())];
        e["con"] = {{"booths", json::array()}, {"talks", json::array()}, {"hangouts", json::array()}, {"stamps", json::object()}, {"passport", json::array()}};
        saveCalendar();
        json out = okay(); out["con"] = conJson(e, me, t, true); return out;
    }
    const std::string id = sv(args, "id");
    if (id.empty() || !all.contains(id) || !all[id].contains("con") || !all[id]["con"].is_object()) return fail("That convention doesn't exist (any more).");
    json& e = all[id];
    json& c = e["con"];
    const std::string st = stage(e, t);
    auto answer = [&]() { json r = okay(); r["con"] = conJson(e, me, t, true); return r; };
    if (name == "con.get") return answer();
    if (!me || me->userId == 0) return fail("Sign up to take part in the convention.");
    json& booths = arrOf(c, "booths");
    if (name == "con.apply") {
        if (me->banned) return fail("Banned accounts can't have a booth.");
        if (st == "over") return fail("This convention is over.");
        auto a = m_assets.find(sv(args, "game"));
        if (a == m_assets.end() || a->second.kind != "game" || a->second.creator != me->id) return fail("Pick one of your own published games.");
        if (!a->second.meta.value("review", std::string()).empty() || a->second.meta.value("access", std::string("public")) != "public")
            return fail("The game has to be public, so visitors can play it.");
        const std::string pitch = say(sv(args, "pitch"), kPitch, true);
        if (pitch.empty()) return fail("Write a short pitch: what's your game about?");
        const std::string video = sv(args, "video");
        if (!video.empty()) {
            const json& vids = m_videos["videos"];
            if (!vids.contains(video) || sv(vids[video], "by") != me->id || sv(vids[video], "state") != "ready" || !sv(vids[video], "review").empty())
                return fail("The video has to be one of your own public videos.");
        }
        for (const json& b : booths) if (sv(b, "game") == a->second.id && sv(b, "by") != me->id) return fail("That game already has a booth.");
        const std::string state = staff ? "ok" : "pending";
        bool found = false;
        for (json& b : booths)
            if (sv(b, "by") == me->id) { b["game"] = a->second.id; b["pitch"] = pitch; b["video"] = video; b["state"] = state; b["note"] = ""; b["at"] = t; found = true; }
        if (!found) {
            if (booths.size() >= kMostBooths) return fail("All the booths are taken.");
            booths.push_back({{"id", "b" + Account::randomHex(4)}, {"by", me->id}, {"game", a->second.id}, {"pitch", pitch}, {"video", video},
                              {"state", state}, {"note", ""}, {"at", t}, {"visits", 0}});
        }
        saveCalendar();
        return answer();
    }
    if (name == "con.leave") {
        auto it = std::find_if(booths.begin(), booths.end(), [&](const json& b) { return sv(b, "by") == me->id; });
        if (it == booths.end()) return fail("You don't have a booth here.");
        booths.erase(it);
        saveCalendar();
        return answer();
    }
    if (name == "con.stamp") {
        if (st != "on") return fail(st == "soon" ? "The convention hasn't started yet." : "The convention is over.");
        json* b = nullptr;
        for (json& x : booths) if (sv(x, "id") == sv(args, "booth") && sv(x, "state") == "ok") b = &x;
        if (!b) return fail("That booth isn't here.");
        json& mine = arrOf(objOf(c, "stamps"), me->id.c_str());
        long long got = 0;
        if (!has(mine, sv(*b, "id")) && sv(*b, "by") != me->id) {
            mine.push_back(sv(*b, "id"));
            (*b)["visits"] = iv(*b, "visits") + 1;
            json& passport = arrOf(c, "passport");
            if ((long long)mine.size() >= kPassport && !has(passport, me->id) && !me->banned) {
                passport.push_back(me->id);
                got = giveXp(*me, kPassportXp);
            }
            saveCalendar();
        }
        json r = answer(); r["got"] = got; return r;
    }
    if (!staff) return fail("Only staff can do that.");
    if (name == "con.edit") {
        calArgs["id"] = id;
        m_conEditing = true;
        json r = calendarOp("calendar.edit", me, calArgs);
        m_conEditing = false;
        if (!r.value("ok", false)) return r;
        return answer();
    }
    if (name == "con.review") {
        json* b = nullptr;
        for (json& x : booths) if (sv(x, "id") == sv(args, "booth")) b = &x;
        if (!b) return fail("That booth isn't here.");
        const bool yes = args.contains("ok") && args["ok"] == true;
        (*b)["state"] = yes ? "ok" : "no";
        (*b)["note"] = say(sv(args, "note"), kNote);
        saveCalendar();
        const std::string title = sv(e, "title").substr(0, 60), note = sv(*b, "note");
        notify(findUser(sv(*b, "by")), "convention", yes ? "Your booth at \"" + title + "\" is in!"
                                                         : "Your booth at \"" + title + "\" wasn't accepted" + (note.empty() ? std::string(".") : ": " + note), id);
        return answer();
    }
    if (name == "con.talk") {
        json& talks = arrOf(c, "talks");
        if (talks.size() >= kMostTalks) return fail("That's a full schedule.");
        const std::string title = say(sv(args, "title"), kTalkTitle), speaker = say(sv(args, "speaker"), kSpeaker);
        if (title.empty() || speaker.empty()) return fail("A talk needs a title and a speaker.");
        const long long start = iv(args, "start");
        long long minutes = iv(args, "minutes");
        minutes = std::max(5LL, std::min(240LL, minutes ? minutes : 30));
        if (start < iv(e, "start") || start >= iv(e, "end")) return fail("The talk has to be during the convention.");
        std::string link;
        if (!siteLink(sv(args, "link"), link)) return fail("Links can only go somewhere on Guts&Bolts (like #/live/...).");
        talks.push_back({{"id", "k" + Account::randomHex(4)}, {"title", title}, {"speaker", speaker}, {"start", start}, {"minutes", minutes}, {"link", link}});
        saveCalendar();
        return answer();
    }
    if (name == "con.hangout") {
        json& hangouts = arrOf(c, "hangouts");
        if (hangouts.size() >= kMostHangouts) return fail("That's plenty of hangouts.");
        const std::string title = say(sv(args, "title"), kTalkTitle);
        std::string link;
        if (title.empty() || !siteLink(sv(args, "link"), link) || link.empty()) return fail("A hangout needs a name and a link somewhere on Guts&Bolts.");
        hangouts.push_back({{"id", "h" + Account::randomHex(4)}, {"title", title}, {"link", link}});
        saveCalendar();
        return answer();
    }
    if (name == "con.drop") {
        json& list = arrOf(c, sv(args, "what") == "talk" ? "talks" : "hangouts");
        auto it = std::find_if(list.begin(), list.end(), [&](const json& x) { return sv(x, "id") == sv(args, "item"); });
        if (it == list.end()) return fail("That isn't on the list.");
        list.erase(it);
        saveCalendar();
        return answer();
    }
    return fail("Unknown request.");
}
