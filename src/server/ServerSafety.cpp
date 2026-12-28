// Keeping people safe: blocking someone, and reporting people, games, items,
// messages and groups to staff (worker/server.js safetyOp has the same).
//
// Blocking works both ways: once either of you blocks the other, you can't
// message, friend, follow or join each other, and you don't see each other online.
// Reports go in reports.json, and staff work through them on the website's Staff page.
#include "Server.h"
#include "ServerUtil.h"
#include "../core/Account.h"
#include "../online/Protocol.h"

#include <algorithm>

using json = nlohmann::json;
using namespace ServerUtil;

namespace {
constexpr size_t kMaxBlocked    = 200;
constexpr int    kReportsPerDay = 20;
constexpr size_t kMaxReports    = 3000;
bool isReportKind(const std::string& k) {
    return k == "user" || k == "game" || k == "item" || k == "message" || k == "group" || k == "comment" || k == "forum" || k == "art" || k == "paste" || k == "calendar" || k == "course" || k == "video" || k == "stream" || k == "audio" || k == "image" || k == "board";   // art: ServerArt.cpp, audio: ServerAudio.cpp; image: ServerImage.cpp; board: ServerBoards.cpp
}
bool has(const std::vector<std::string>& list, const std::string& id) {
    return std::find(list.begin(), list.end(), id) != list.end();
}
} // namespace

bool GbServer::blocks(const User& a, const User& b) const {
    return a.id != b.id && (has(a.blocked, b.id) || has(b.blocked, a.id));
}

json GbServer::safetyOp(const std::string& name, User& me, const json& args) {
    auto str = [&](const char* k) { return args.contains(k) && args[k].is_string() ? args[k].get<std::string>() : std::string(); };
    if (me.userId == 0) return fail("Sign up first.");

    if (name == "block.list") {
        json people = json::array();
        for (const std::string& id : me.blocked)
            if (auto it = m_users.find(id); it != m_users.end()) people.push_back(publicUser(it->second));
        json r = okay(); r["people"] = people; return r;
    }
    if (name == "block.add" || name == "block.remove") {
        User* them = findPerson(args.contains("user") && args["user"].is_number_integer()
                                    ? std::to_string(args["user"].get<long long>()) : str("user"));
        if (!them || them->userId == 0) return fail("There's no account with that ID on this server.");
        if (them->id == me.id) return fail("You can't block yourself.");
        if (name == "block.remove") {
            me.blocked.erase(std::remove(me.blocked.begin(), me.blocked.end(), them->id), me.blocked.end());
            saveUsers();
            json r = okay(); r["blocked"] = false; return r;
        }
        if (isStaff(*them)) return fail("You can't block Guts&Bolts staff. Report them instead if something's wrong.");
        if (!has(me.blocked, them->id)) {
            if (me.blocked.size() >= kMaxBlocked)
                return fail("You've blocked " + std::to_string(kMaxBlocked) + " people already. Unblock some first.");
            me.blocked.push_back(them->id);
        }
        // Blocking ends everything between you: friends, requests, follows, open trades, and their messages to you.
        for (auto [a, b] : {std::pair<User*, User*>{&me, them}, std::pair<User*, User*>{them, &me}}) {
            a->friends.erase(b->id); a->friendIn.erase(b->id); a->friendOut.erase(b->id);
            a->following.erase(b->id); a->followers.erase(b->id);
        }
        if (me.inbox.is_array()) {
            json kept = json::array();
            for (const json& m : me.inbox) if (m.value("from", std::string()) != them->id) kept.push_back(m);
            me.inbox = kept;
        }
        bool tradesChanged = false;
        for (json& x : m_trades) {
            const std::string from = x.value("from", std::string()), to = x.value("to", std::string());
            if (x.value("status", std::string()) == "open" && ((from == me.id && to == them->id) || (from == them->id && to == me.id))) {
                finishTrade(x, "cancelled", Online::unixNow());   // (it goes in both people's Past trades)
                tradesChanged = true;
            }
        }
        if (tradesChanged) saveTrades();
        saveUsers();
        json r = okay(); r["blocked"] = true; r["me"] = meJson(me); return r;
    }
    if (name == "report.send") {
        // kind: user, game, item, message (one in your inbox) or group; id: which one.
        const std::string kind = str("kind"), id = str("id"), reason = str("reason");
        if (!isReportKind(kind)) return fail("You can't report that.");
        if (!Online::banReasonTitle(reason)) return fail("Pick what's wrong.");
        const std::string note = Online::cleanText(str("note"), 500, true);
        std::string target, about;
        json copy;
        if (kind == "user") {
            User* u = findPerson(id);
            if (!u || u->userId == 0) return fail("There's no account with that ID on this server.");
            if (u->id == me.id) return fail("You can't report yourself.");
            target = about = u->id;
        } else if (kind == "game" || kind == "item") {
            auto a = findAsset(id);
            if (a == m_assets.end() || (kind == "game") != (a->second.kind == "game")) return fail("That isn't there any more.");
            target = a->second.id;
            about = a->second.creator;
        } else if (kind == "message") {
            const json* found = nullptr;
            if (me.inbox.is_array())
                for (const json& m : me.inbox) if (m.value("id", std::string()) == id) { found = &m; break; }
            if (!found) return fail("That message isn't in your inbox any more.");
            // Staff see a copy: the sender can't delete it from here.
            target = id;
            about = found->value("from", std::string());
            copy = {{"subject", found->value("subject", std::string())}, {"body", found->value("body", std::string())},
                    {"at", found->value("at", 0LL)}};
        } else if (kind == "comment") {
            // id: "game:comment". Staff see a copy, in case it's deleted.
            const size_t colon = id.find(':');
            auto a = findAsset(id.substr(0, colon));
            const json* found = nullptr;
            if (colon != std::string::npos && a != m_assets.end())
                for (const json& c : a->second.comments) if (c.value("id", std::string()) == id.substr(colon + 1)) { found = &c; break; }
            if (!found) return fail("That comment isn't there any more.");
            if (found->value("by", std::string()) == me.id) return fail("You can't report yourself.");
            target = id;
            about = found->value("by", std::string());
            copy = {{"subject", "Comment on " + a->second.name}, {"body", found->value("text", std::string())}, {"at", found->value("at", 0LL)}};
        } else if (kind == "forum") {
            // id: "thread:post". Staff see a copy, in case it's deleted.
            const size_t colon = id.find(':');
            std::string title;
            const json* found = colon == std::string::npos ? nullptr : forumPost(id.substr(0, colon), id.substr(colon + 1), &title);
            if (!found) return fail("That post isn't there any more.");
            if (found->value("by", std::string()) == me.id) return fail("You can't report yourself.");
            target = id;
            about = found->value("by", std::string());
            copy = {{"subject", "Forum: " + title}, {"body", found->value("text", std::string())}, {"at", found->value("at", 0LL)}};
        } else if (kind == "art") {   // "piece" or "piece:comment" (ServerArt.cpp)
            const std::string why = artReportTarget(id, me, target, about, copy);
            if (!why.empty()) return fail(why);
        } else if (kind == "image") {   // ServerImage.cpp
            const std::string why = imageReportTarget(id, me, target, about, copy);
            if (!why.empty()) return fail(why);
        } else if (kind == "board") {   // ServerBoards.cpp
            const std::string why = kanbanReportTarget(id, me, target, about, copy);
            if (!why.empty()) return fail(why);
        } else if (kind == "audio") {   // "sound" or "sound:comment" (ServerAudio.cpp)
            const std::string why = audioReportTarget(id, me, target, about, copy);
            if (!why.empty()) return fail(why);
        } else if (kind == "paste") {   // ServerPaste.cpp
            const std::string why = pasteReportTarget(id, me, target, about, copy);
            if (!why.empty()) return fail(why);
        } else if (kind == "calendar") {   // ServerCalendar.cpp
            const std::string why = calendarReportTarget(id, me, target, about, copy);
            if (!why.empty()) return fail(why);
        } else if (kind == "video") {   // ServerVideo.cpp
            const std::string why = videoReportTarget(id, me, target, about, copy);
            if (!why.empty()) return fail(why);
        } else if (kind == "stream") {   // ServerStream.cpp
            const std::string why = streamReportTarget(id, me, target, about, copy);
            if (!why.empty()) return fail(why);
        } else if (kind == "course") {   // ServerAcademy.cpp
            const std::string why = academyReportTarget(id, me, target, about, copy);
            if (!why.empty()) return fail(why);
        } else {
            auto g = m_groups.find(id);
            if (g == m_groups.end()) return fail("That group isn't there any more.");
            target = g->first;
            about = g->second.owner;
        }
        const long long now = Online::unixNow();
        const std::string today = Online::utcDay(now);
        if (me.reportDay != today) { me.reportDay = today; me.reportsToday = 0; }
        for (json& x : m_reports)
            if (x.value("status", "") == "open" && x.value("from", "") == me.id && x.value("kind", "") == kind && x.value("target", "") == target) {
                // Reporting the same thing twice just updates it.
                x["reason"] = reason;
                if (!note.empty()) x["note"] = note;
                x["at"] = now;
                saveReports();
                return okay();
            }
        if (me.reportsToday >= kReportsPerDay)
            return fail("That's " + std::to_string(kReportsPerDay) + " reports today. Staff will look at them; try again tomorrow.");
        me.reportsToday++;
        m_reports.push_back({{"id", "rp-" + Account::randomHex(6)}, {"from", me.id}, {"kind", kind}, {"target", target},
                             {"about", about}, {"reason", reason}, {"note", note}, {"copy", copy}, {"at", now}, {"status", "open"}});
        log(me.name + " reported a " + kind + " (" + reason + ")");
        saveUsers();
        saveReports();
        return okay();
    }
    return fail("Unknown request.");
}

json GbServer::reportsJson(const std::string& status) const {
    auto who = [&](const std::string& id) {
        auto it = m_users.find(id);
        return it != m_users.end() ? publicUser(it->second) : json{{"id", id}, {"name", "?"}, {"userId", 0}};
    };
    std::vector<const json*> list;
    for (const json& x : m_reports) if (x.value("status", "") == status) list.push_back(&x);
    // Open: oldest first (first come, first served). Closed: the newest.
    std::vector<const json*> shown;
    if (status == "open") shown.assign(list.begin(), list.begin() + std::min<size_t>(list.size(), 100));
    else for (size_t i = list.size(); i > 0 && shown.size() < 100; --i) shown.push_back(list[i - 1]);
    json out = json::array();
    for (const json* x : shown) {
        const std::string kind = x->value("kind", ""), target = x->value("target", ""), about = x->value("about", "");
        int same = 0;
        for (const json* y : list) if (y->value("kind", "") == kind && y->value("target", "") == target) ++same;
        json r = {{"id", x->value("id", "")}, {"kind", kind}, {"target", target}, {"reason", x->value("reason", "")},
                  {"note", x->value("note", "")}, {"at", x->value("at", 0LL)}, {"status", status},
                  {"from", who(x->value("from", ""))}, {"about", about.empty() ? json() : who(about)},
                  {"copy", x->contains("copy") ? (*x)["copy"] : json()}, {"reports", same}};
        if (kind == "game" || kind == "item") {
            auto a = findAsset(target);
            r["name"] = a != m_assets.end() ? a->second.name : "(deleted)";
            r["assetKind"] = a != m_assets.end() ? a->second.kind : "";
        }
        if (kind == "comment") {
            auto a = findAsset(target.substr(0, target.find(':')));
            r["name"] = a != m_assets.end() ? a->second.name : "(deleted)";
            r["game"] = a != m_assets.end() ? a->second.id : "";
        }
        if (kind == "forum") {
            const std::string tid = target.substr(0, target.find(':'));
            const bool there = m_forum.contains(tid);
            r["name"] = there ? m_forum[tid].value("title", std::string()) : "(deleted)";
            r["thread"] = there ? tid : "";
        }
        if (kind == "art") { r["name"] = artReportName(target); r["piece"] = target.substr(0, target.find(':')); }
        if (kind == "paste") r["name"] = pasteReportName(target);   // ServerPaste.cpp
        if (kind == "calendar") r["name"] = calendarReportName(target);   // ServerCalendar.cpp
        if (kind == "image") { r["name"] = imageReportName(target); r["image"] = target; }   // ServerImage.cpp
        if (kind == "board") { r["name"] = kanbanReportName(target); r["board"] = target; }   // ServerBoards.cpp
        if (kind == "audio") { r["name"] = audioReportName(target); r["track"] = target.substr(0, target.find(':')); }   // ServerAudio.cpp
        if (kind == "video") { r["name"] = videoReportName(target); r["video"] = target.substr(0, target.find(':')); }   // ServerVideo.cpp
        if (kind == "stream") { r["name"] = streamReportName(target); r["stream"] = target.substr(0, target.find(':')); }   // ServerStream.cpp
        if (kind == "course") r["name"] = academyReportName(target);   // ServerAcademy.cpp
        if (kind == "group") {
            auto g = m_groups.find(target);
            r["name"] = g != m_groups.end() ? g->second.name : "(deleted)";
        }
        if (status == "closed") {
            r["outcome"] = x->value("outcome", "");
            r["closedBy"] = who(x->value("closedBy", ""));
            r["closedAt"] = x->value("closedAt", 0LL);
        }
        out.push_back(r);
    }
    return out;
}

// Close every open report about the same thing as `r` ("done" or "dismissed"), log it once and
// say how many closed (worker/server.js closeReportsAbout is the same). `r` is copied first,
// because closing changes the list it came from.
int GbServer::closeReportsAbout(const User& staff, json r, const std::string& outcome) {
    const std::string kind = r.value("kind", ""), target = r.value("target", "");
    int n = 0;
    for (json& x : m_reports)
        if (x.value("status", "") == "open" && x.value("kind", "") == kind && x.value("target", "") == target) {
            x["status"] = "closed";
            x["outcome"] = outcome;
            x["closedBy"] = staff.id;
            x["closedAt"] = Online::unixNow();
            ++n;
        }
    const char* why = Online::banReasonTitle(r.value("reason", std::string()));
    staffDid(staff, "report", std::string(outcome == "dismissed" ? "Dismissed" : "Closed") + " the reports about a " + kind + " (" +
             (why ? why : r.value("reason", std::string())) + ")", r.value("about", std::string()));
    return n;
}

json GbServer::closeReport(const User& staff, const std::string& id, const std::string& outcomeArg) {
    // Staff looked at it: "done" (they did something, like a ban or a warning) or "dismissed" (nothing wrong).
    const std::string outcome = outcomeArg == "dismissed" ? "dismissed" : "done";
    const json* found = nullptr;
    for (const json& x : m_reports) if (x.value("id", "") == id) { found = &x; break; }
    if (!found) return fail("That report isn't there any more.");
    closeReportsAbout(staff, *found, outcome);   // (closes the other open reports about the same thing too)
    saveReports();
    json r = okay(); r["reports"] = reportsJson("open"); return r;
}

// Bulk review (admin.closeReports): close the ticked reports at once, each like closeReport.
json GbServer::closeReports(const User& staff, const json& ids, const std::string& outcomeArg) {
    constexpr size_t kBulkReports = 100;
    const std::string outcome = outcomeArg == "dismissed" ? "dismissed" : "done";
    std::vector<std::string> want;
    if (ids.is_array())
        for (const json& x : ids)
            if (x.is_string() && std::find(want.begin(), want.end(), x.get<std::string>()) == want.end() && want.size() < kBulkReports)
                want.push_back(x.get<std::string>());
    if (want.empty()) return fail("Tick some reports first.");
    int closed = 0;
    for (const std::string& id : want) {
        json found;
        for (const json& x : m_reports) if (x.value("id", "") == id && x.value("status", "") == "open") { found = x; break; }
        if (found.is_object()) closed += closeReportsAbout(staff, found, outcome);
    }
    if (!closed) return fail("Those reports were already closed.");
    saveReports();
    json r = okay(); r["closed"] = closed; r["reports"] = reportsJson("open"); return r;
}

void GbServer::saveReports() {
    // Keep every open report, and only the newest closed ones.
    if (m_reports.size() > kMaxReports) {
        size_t extra = m_reports.size() - kMaxReports;
        json kept = json::array();
        for (const json& x : m_reports) {
            if (extra > 0 && x.value("status", "") != "open") { --extra; continue; }
            kept.push_back(x);
        }
        m_reports = kept;
    }
    writeFile(m_opts.data / "reports.json", m_reports.dump(1));
}

// The staff action log (worker/server.js has the same): bans, warnings, badges, Bolts, upload
// checks, closed reports and things staff deleted. The newest kMaxStaffLog are kept.
void GbServer::staffDid(const User& staff, const std::string& action, const std::string& text, const std::string& about) {
    constexpr size_t kMaxStaffLog = 3000;
    m_staffLog.push_back({{"at", Online::unixNow()}, {"by", staff.id}, {"action", action}, {"text", text}, {"about", about}});
    if (m_staffLog.size() > kMaxStaffLog) m_staffLog.erase(m_staffLog.begin(), m_staffLog.begin() + (m_staffLog.size() - kMaxStaffLog));
    log(staff.name + ": " + text);
    writeFile(m_opts.data / "stafflog.json", m_staffLog.dump(1));
}

json GbServer::staffLogJson(const std::string& who) const {
    auto name = [&](const std::string& id) {
        auto it = m_users.find(id);
        return it != m_users.end() ? json{{"id", id}, {"userId", it->second.userId}, {"name", it->second.name}}
                                   : json{{"id", id}, {"userId", 0}, {"name", id == "system" ? "System" : "?"}};
    };
    json out = json::array();
    for (size_t i = m_staffLog.size(); i > 0 && out.size() < 200; --i) {
        const json& x = m_staffLog[i - 1];
        const std::string by = x.value("by", std::string()), about = x.value("about", std::string());
        if (!who.empty() && by != who && about != who) continue;
        out.push_back({{"at", x.value("at", 0LL)}, {"by", name(by)}, {"action", x.value("action", std::string())},
                       {"text", x.value("text", std::string())}, {"about", about.empty() ? json() : name(about)}});
    }
    return out;
}

// Ban (on) or unban someone, and write it in the staff log (worker/server.js setBan).
std::string GbServer::setBan(const User& staff, User& to, bool on, const json& args) {
    auto str = [&](const char* k) { return args.contains(k) && args[k].is_string() ? args[k].get<std::string>() : std::string(); };
    const long long days = std::clamp(args.contains("days") && args["days"].is_number() ? args["days"].get<long long>() : 0LL, 0LL, 3650LL);
    if (isOfficial(to)) return "You can't ban yourself.";
    if (on) {
        const std::string reason = str("reason");
        if (!Online::banReasonTitle(reason)) return "Pick a reason for the ban.";
        to.banReason = reason;
        to.banNote = Online::cleanText(str("note"), 200);
        to.bannedAt = Online::unixNow();
        to.bannedUntil = days > 0 ? to.bannedAt + days * 86400 : 0;   // 0 = for good
    } else {
        to.banReason.clear();
        to.banNote.clear();
        to.bannedAt = to.bannedUntil = 0;
    }
    to.banned = on;
    if (on) {
        const char* why = Online::banReasonTitle(to.banReason);
        staffDid(staff, "ban", "Banned " + to.name + " (" + (why ? why : to.banReason) + ", " +
                 (to.bannedUntil ? std::to_string(days) + " days" : std::string("for good")) + ")" +
                 (to.banNote.empty() ? "" : ": \"" + to.banNote + "\""), to.id);
    } else staffDid(staff, "unban", "Unbanned " + to.name, to.id);
    saveUsers();
    return "";
}

// --- Ban appeals (worker/server.js has the same) ---
// A banned account can send staff one short note asking to be unbanned (User::appeal). Staff see
// it next to the reports and accept it (an unban, through setBan) or deny it with a note; the
// answer shows on the ban screen. One open appeal per ban: a new one only after staff answer, or
// when the ban changes (appeal.banAt is the bannedAt it was sent for).
namespace { constexpr size_t kAppealLength = 500; }

bool GbServer::appealIsCurrent(const User& u) const {
    return u.appeal.is_object() && u.banned && u.appeal.value("banAt", 0LL) == u.bannedAt;
}
bool GbServer::canAppeal(const User& u) const {
    return u.banned && !(appealIsCurrent(u) && u.appeal.value("status", std::string()) == "open");
}
json GbServer::myAppeal(const User& u) const {
    if (!appealIsCurrent(u)) return nullptr;
    const json& a = u.appeal;
    return {{"text", a.value("text", std::string())}, {"at", a.value("at", 0LL)}, {"status", a.value("status", std::string())},
            {"note", a.value("note", std::string())}, {"answeredAt", a.value("answeredAt", 0LL)}};
}

json GbServer::appealOp(const std::string& name, User& me, const json& args) {
    if (name != "appeal.send") return fail("Unknown request.");
    if (!me.banned) return fail("Your account isn't banned.");
    if (!canAppeal(me)) return fail("You already appealed this ban. Staff will answer it soon.");
    const std::string text = say(args.contains("text") && args["text"].is_string() ? args["text"].get<std::string>() : std::string(),
                                 kAppealLength, true);
    if (text.size() < 10) return fail("Tell staff a bit more (at least 10 letters) about why the ban should be lifted.");
    const long long now = Online::unixNow();
    me.appeal = {{"id", "ap-" + Account::randomHex(6)}, {"text", text}, {"at", now}, {"banAt", me.bannedAt}, {"status", "open"},
                 {"ban", {{"reason", me.banReason}, {"note", me.banNote}, {"at", me.bannedAt}, {"until", me.bannedUntil}}}};
    saveUsers();
    notify(findUserId(1), "appeal", me.name + " appealed their ban: \"" + text.substr(0, 80) + "\"", me.id);
    log(me.name + " appealed their ban");
    json r = okay(); r["me"] = meJson(me); return r;
}

// Appeals for the Staff page. Open: oldest first (first come, first served); closed: newest answers first.
json GbServer::appealsJson(const std::string& status) const {
    auto who = [&](const std::string& id) -> json {
        auto it = m_users.find(id);
        return it != m_users.end() ? publicUser(it->second) : json(nullptr);
    };
    std::vector<const User*> list;
    for (const auto& [id, u] : m_users) {
        if (!u.appeal.is_object()) continue;
        const std::string st = u.appeal.value("status", std::string());
        if (status == "open" ? st == "open" && appealIsCurrent(u) : st == "accepted" || st == "denied") list.push_back(&u);
    }
    std::sort(list.begin(), list.end(), [&](const User* x, const User* y) {
        const char* key = status == "open" ? "at" : "answeredAt";
        const long long a = x->appeal.value(key, 0LL), b = y->appeal.value(key, 0LL);
        if (a != b) return status == "open" ? a < b : a > b;
        return x->appeal.value("id", std::string()) < y->appeal.value("id", std::string());
    });
    if (list.size() > 100) list.resize(100);
    json out = json::array();
    for (const User* u : list) {
        const json& a = u->appeal;
        const json b = a.contains("ban") && a["ban"].is_object() ? a["ban"] : json::object();
        // Who banned them, from the staff log: the newest ban of them from before the appeal.
        json by = nullptr;
        for (size_t i = m_staffLog.size(); i > 0; --i) {
            const json& x = m_staffLog[i - 1];
            if (x.value("action", std::string()) == "ban" && x.value("about", std::string()) == u->id && x.value("at", 0LL) <= a.value("at", 0LL)) {
                by = who(x.value("by", std::string()));
                break;
            }
        }
        const std::string reason = b.value("reason", std::string());
        const char* title = Online::banReasonTitle(reason);
        out.push_back({{"id", a.value("id", std::string())}, {"user", publicUser(*u)}, {"text", a.value("text", std::string())},
                       {"at", a.value("at", 0LL)}, {"status", a.value("status", std::string())}, {"note", a.value("note", std::string())},
                       {"answeredAt", a.value("answeredAt", 0LL)}, {"answeredBy", who(a.value("by", std::string()))},
                       {"ban", {{"reason", reason}, {"title", title ? title : "Breaking the rules"}, {"note", b.value("note", std::string())},
                                {"at", b.value("at", 0LL)}, {"until", b.value("until", 0LL)}, {"by", by}}}});
    }
    return out;
}

// Staff answer an appeal: accept (unbans them; only the official account can unban) or deny, with a short note.
json GbServer::answerAppeal(const User& staff, const json& args) {
    const std::string id = args.contains("id") && args["id"].is_string() ? args["id"].get<std::string>() : std::string();
    User* u = nullptr;
    for (auto& [uid, x] : m_users)
        if (!id.empty() && x.appeal.is_object() && x.appeal.value("id", std::string()) == id) { u = &x; break; }
    if (!u) return fail("That appeal isn't there any more.");
    if (u->appeal.value("status", std::string()) != "open" || !appealIsCurrent(*u)) return fail("That appeal was already answered, or the ban changed.");
    const bool accept = args.contains("accept") && args["accept"].is_boolean() && args["accept"].get<bool>();
    if (accept && !isOfficial(staff)) return fail("Only the official Guts account can do that.");
    const std::string note = Online::cleanText(args.contains("note") && args["note"].is_string() ? args["note"].get<std::string>() : std::string(), 200);
    u->appeal["status"] = accept ? "accepted" : "denied";
    u->appeal["note"] = note;
    u->appeal["answeredAt"] = Online::unixNow();
    u->appeal["by"] = staff.id;
    staffDid(staff, "appeal", std::string(accept ? "Accepted " : "Denied ") + u->name + "'s ban appeal" + (note.empty() ? "" : ": \"" + note + "\""), u->id);
    if (accept) {
        setBan(staff, *u, false, json::object());
        notify(u, "appeal", "Staff accepted your appeal, so your account isn't banned any more." +
               (note.empty() ? std::string() : " Staff said: \"" + note + "\""), "");
    }
    saveUsers();
    json r = okay(); r["appeals"] = appealsJson("open"); return r;
}

void GbServer::loadStaffLog() {
    std::string text;
    if (!readFile(m_opts.data / "stafflog.json", text)) return;
    json all = json::parse(text, nullptr, false);
    if (all.is_array()) m_staffLog = all;
}

void GbServer::loadReports() {
    loadTickets();   // (support tickets, ServerSupport.cpp, load with the reports)
    std::string text;
    if (!readFile(m_opts.data / "reports.json", text)) return;
    json all = json::parse(text, nullptr, false);
    if (all.is_array()) m_reports = all;
}
