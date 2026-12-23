// The hiring board (Communities > Jobs): find builders, scripters and artists to team up with.
// worker/jobs.js has the same rules (and the notes on why).
// Kept in jobs.json: [{id, by, kind, role, title, text, pay, bolts, at, edited, until, closed, rang, apps: [{by, text, at}]}]
// (oldest first, so newest first is the list backwards)
//   job.list {kind, role, q, page}   job.get {id}   job.post {id?, kind, role, title, text, pay, bolts}
//   job.close {id}   job.apply {id, text}   job.mine {}
#include "Server.h"
#include "ServerUtil.h"
#include "../core/Account.h"
#include "../online/Protocol.h"

#include <algorithm>
#include <cmath>

using json = nlohmann::json;
using namespace ServerUtil;

namespace {
const std::vector<std::string> kKinds = {"hiring", "forhire"};
const std::vector<std::string> kRoles = {"builder", "scripter", "modeler", "artist", "animator", "sound", "ui", "tester", "other"};
const std::vector<std::string> kPay = {"bolts", "share", "free", "talk"};
constexpr size_t    kJobTitle = 80, kJobText = 2000, kJobTextMin = 20, kJobApp = 1000, kJobAppMin = 10, kJobApps = 200, kJobPage = 30;
constexpr long long kJobDays = 30, kJobOpen = 3, kJobRing = 3600, kJobBoltsMax = 1000000;
bool in(const std::vector<std::string>& v, const std::string& s) { return std::find(v.begin(), v.end(), s) != v.end(); }
size_t letters(const std::string& s) {   // code points, like the website counts them
    size_t n = 0;
    for (unsigned char c : s) if ((c & 0xC0) != 0x80) ++n;
    return n;
}
std::string trim(const std::string& s) {
    const size_t a = s.find_first_not_of(" \t\r\n"), b = s.find_last_not_of(" \t\r\n");
    return a == std::string::npos ? std::string() : s.substr(a, b - a + 1);
}
std::string lowerText(std::string s) {
    for (char& c : s) if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
    return s;
}
} // namespace

void GbServer::saveJobs() { writeFile(m_opts.data / "jobs.json", m_jobs.dump(1)); }
void GbServer::loadJobs() {
    std::string text;
    if (readFile(m_opts.data / "jobs.json", text)) {
        json j = json::parse(text, nullptr, false);
        if (j.is_array()) m_jobs = j;
    }
}

json GbServer::jobOp(const std::string& name, User& me, const json& args) {
    auto str = [&](const char* k) { return args.contains(k) && args[k].is_string() ? args[k].get<std::string>() : std::string(); };
    const long long t = Online::unixNow();
    auto open = [&](const json& j) { return !j.value("closed", false) && j.value("until", 0LL) > t; };
    auto whoJson = [&](const User* u) {
        return u && u->userId > 0 ? json{{"id", u->id}, {"userId", u->userId}, {"name", u->name}, {"username", u->username}}
                                  : json{{"id", ""}, {"userId", 0}, {"name", "(deleted)"}, {"username", ""}};
    };
    auto postJson = [&](const json& j) {
        return json{{"id", j.value("id", std::string())}, {"kind", j.value("kind", std::string())}, {"role", j.value("role", std::string())},
                    {"title", j.value("title", std::string())}, {"text", j.value("text", std::string())}, {"pay", j.value("pay", std::string())},
                    {"bolts", j.value("bolts", 0LL)}, {"at", j.value("at", 0LL)}, {"edited", j.value("edited", 0LL)}, {"until", j.value("until", 0LL)},
                    {"open", open(j)}, {"closed", j.value("closed", false)}, {"by", whoJson(findUser(j.value("by", std::string())))},
                    {"answers", j.contains("apps") && j["apps"].is_array() ? j["apps"].size() : 0}};
    };
    auto find = [&](const std::string& id) -> json* {
        if (id.empty()) return nullptr;
        for (json& j : m_jobs) if (j.value("id", std::string()) == id) return &j;
        return nullptr;
    };
    if (!m_jobs.is_array()) m_jobs = json::array();
    if (name == "job.list") {
        const std::string kind = in(kKinds, str("kind")) ? str("kind") : "", role = in(kRoles, str("role")) ? str("role") : "";
        std::string q = lowerText(trim(str("q")));
        if (q.size() > 60) q.resize(60);
        std::vector<size_t> list;   // indexes into m_jobs, newest first
        for (size_t i = m_jobs.size(); i-- > 0;) {
            const json& j = m_jobs[i];
            if (!open(j) || (!kind.empty() && j.value("kind", std::string()) != kind) || (!role.empty() && j.value("role", std::string()) != role)) continue;
            const User* by = findUser(j.value("by", std::string()));
            if (!by || by->userId <= 0 || by->deleted || by->banned) continue;
            if (me.userId > 0 && me.id != by->id && blocks(me, *by)) continue;
            if (!q.empty() && lowerText(j.value("title", std::string()) + " " + j.value("text", std::string())).find(q) == std::string::npos) continue;
            list.push_back(i);
        }
        std::stable_sort(list.begin(), list.end(), [&](size_t a, size_t b) { return m_jobs[a].value("at", 0LL) > m_jobs[b].value("at", 0LL); });
        const long long total = (long long)list.size();
        const long long pages = std::max(1LL, (total + (long long)kJobPage - 1) / (long long)kJobPage);
        long long page = args.contains("page") && args["page"].is_number() ? (long long)std::floor(args["page"].get<double>()) : 0;
        page = std::min(pages - 1, std::max(0LL, page));
        json posts = json::array();
        for (long long i = page * (long long)kJobPage; i < std::min(total, (page + 1) * (long long)kJobPage); ++i) posts.push_back(postJson(m_jobs[list[(size_t)i]]));
        json r = okay();
        r["posts"] = posts;
        r["page"] = page;
        r["pages"] = pages;
        r["total"] = total;
        return r;
    }
    if (name == "job.get") {
        json* j = find(str("id"));
        const User* by = j ? findUser(j->value("by", std::string())) : nullptr;
        if (!j || !by || by->userId <= 0 || by->deleted || (by->banned && !isStaff(me))) return fail("That post is gone.");
        const bool signedUp = me.userId > 0;
        const bool canEdit = signedUp && (by->id == me.id || isStaff(me));
        json mine = nullptr, apps = json::array();
        for (const json& a : (*j)["apps"]) {
            if (signedUp && a.value("by", std::string()) == me.id) mine = {{"text", a.value("text", std::string())}, {"at", a.value("at", 0LL)}};
            if (canEdit) apps.push_back({{"by", whoJson(findUser(a.value("by", std::string())))}, {"text", a.value("text", std::string())}, {"at", a.value("at", 0LL)}});
        }
        json r = okay();
        r["post"] = postJson(*j);
        r["canEdit"] = canEdit;
        r["mine"] = mine;
        r["blocked"] = signedUp && me.id != by->id && blocks(me, *by);
        if (canEdit) r["apps"] = apps;
        return r;
    }
    if (me.userId == 0) return fail("Sign up to use the hiring board.");
    if (name == "job.post") {
        const std::string id = str("id");
        json* old = id.empty() ? nullptr : find(id);
        if (!id.empty() && (!old || (old->value("by", std::string()) != me.id && !isStaff(me)))) return fail("You can only change your own posts.");
        const std::string kind = str("kind"), role = str("role"), pay = str("pay");
        if (!in(kKinds, kind)) return fail("Pick whether you're hiring or looking for work.");
        if (!in(kRoles, role)) return fail("Pick a role.");
        if (!in(kPay, pay)) return fail("Pick how it's paid.");
        long long bolts = 0;
        if (pay == "bolts") {
            bolts = args.contains("bolts") && args["bolts"].is_number() ? (long long)std::floor(args["bolts"].get<double>()) : 0;
            if (bolts < 1 || bolts > kJobBoltsMax) return fail("Say how many Bolts (1 to 1,000,000).");
        }
        const std::string title = say(str("title"), kJobTitle, false), text = say(str("text"), kJobText, true);
        if (letters(trim(title)) < 3) return fail("Give your post a title.");
        if (letters(trim(text)) < kJobTextMin) return fail("Tell people a bit more (at least " + std::to_string(kJobTextMin) + " letters).");
        if (!old) {
            long long count = 0;
            for (const json& j : m_jobs) if (j.value("by", std::string()) == me.id && open(j)) ++count;
            if (count >= kJobOpen) return fail("You can have " + std::to_string(kJobOpen) + " open posts at once. Close one first.");
            m_jobs.push_back({{"id", Account::randomHex(6)}, {"by", me.id}, {"at", t}, {"until", t + kJobDays * 86400}, {"apps", json::array()}, {"rang", 0}});
            old = &m_jobs.back();
        } else (*old)["edited"] = t;
        json& j = *old;
        j["kind"] = kind; j["role"] = role; j["pay"] = pay; j["bolts"] = bolts; j["title"] = title; j["text"] = text;
        saveJobs();
        json r = okay();
        r["post"] = postJson(j);
        return r;
    }
    json* j = find(str("id"));
    if (name == "job.close") {
        if (!j) return fail("That post is gone.");
        if (j->value("by", std::string()) != me.id && !isStaff(me)) return fail("You can only close your own posts.");
        (*j)["closed"] = true;
        saveJobs();
        json r = okay();
        r["post"] = postJson(*j);
        return r;
    }
    if (name == "job.apply") {
        User* by = j ? findUser(j->value("by", std::string())) : nullptr;
        if (!j || !by || by->userId <= 0 || by->deleted) return fail("That post is gone.");
        if (!open(*j)) return fail("That post is closed.");
        if (by->id == me.id) return fail("That's your own post.");
        if (blocks(me, *by)) return fail("You can't answer this post.");
        const std::string text = say(str("text"), kJobApp, true);
        if (letters(trim(text)) < kJobAppMin) return fail("Write a little more, so they know who you are and what you can do.");
        json& apps = (*j)["apps"];
        if (!apps.is_array()) apps = json::array();
        auto had = std::find_if(apps.begin(), apps.end(), [&](const json& a) { return a.value("by", std::string()) == me.id; });
        if (had != apps.end()) { (*had)["text"] = text; (*had)["at"] = t; }
        else {
            if (apps.size() >= kJobApps) return fail("This post has lots of answers already. Try sending them a message.");
            apps.push_back({{"by", me.id}, {"text", text}, {"at", t}});
        }
        if (t - j->value("rang", 0LL) >= kJobRing) {
            (*j)["rang"] = t;
            notify(by, "job", me.name + " answered your post \"" + j->value("title", std::string()) + "\".", j->value("id", std::string()));
        }
        saveJobs();
        return okay();
    }
    if (name == "job.mine") {
        json posts = json::array(), applied = json::array();
        for (auto it = m_jobs.rbegin(); it != m_jobs.rend(); ++it) {
            const json& x = *it;
            if (x.value("by", std::string()) == me.id) { if (posts.size() < 100) posts.push_back(postJson(x)); continue; }
            bool answered = false;
            for (const json& a : x["apps"]) if (a.value("by", std::string()) == me.id) answered = true;
            if (answered && applied.size() < 100) applied.push_back(postJson(x));
        }
        json r = okay();
        r["posts"] = posts;
        r["applied"] = applied;
        return r;
    }
    return fail("Unknown request.");
}
