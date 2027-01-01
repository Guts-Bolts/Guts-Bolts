// Site search: the search box at the top of every page. One request looks through games,
// catalog items, people, groups, videos, audio, art, forum threads and Academy courses at once,
// and only ever returns things the person searching may see. worker/sitesearch.js has the same
// rules (and the notes on why):
//   - games: canSee + content level, not Exclusive or promo-only, not waiting for a check
//   - items: catalog items, the same checks; audio: audioListed
//   - people: signed up, not banned or deleted, nobody either of you blocked
//   - groups: all; videos: ready and checked; art: checked; courses: published with a lesson
//   - forum: threads by title, not from someone either of you blocked
//   - never pictures from G&B Image, pastes, boards, Library models or anything private
// Score: whole name 100, starts with it 70, a word starts with it 50, anywhere in the name 30,
// every word in the name 25, only in the extra words 10. Ties: more popular, then name A-Z.
//   search.all {q, each} -> {q, groups: [{kind, label, total, results: [{id, title, sub, href, pic}]}]}
#include "Server.h"
#include "ServerUtil.h"
#include "../online/Protocol.h"

#include <algorithm>
#include <sstream>
#include <tuple>

using json = nlohmann::json;
using namespace ServerUtil;

namespace {
constexpr size_t kQueryMost = 64;
constexpr long long kEachDefault = 4, kMostEach = 10;

std::string sv(const json& j, const char* k) {
    if (!j.is_object() || !j.contains(k)) return "";
    if (j[k].is_string()) return j[k].get<std::string>();
    if (j[k].is_number_integer()) return std::to_string(j[k].get<long long>());
    return "";
}
long long lv(const json& j, const char* k) { return j.is_object() && j.contains(k) && j[k].is_number() ? (long long)j[k].get<double>() : 0; }
size_t count(const json& j, const char* k) { return j.is_object() && j.contains(k) && j[k].is_array() ? j[k].size() : 0; }
bool metaBool(const json& m, const char* k) { return m.is_object() && m.contains(k) && m[k].is_boolean() && m[k].get<bool>(); }
std::string joined(const json& arr) {
    std::string out;
    if (arr.is_array()) for (const auto& x : arr) if (x.is_string()) out += x.get<std::string>() + " ";
    return out;
}

std::vector<std::string> searchWords(const std::string& q) {
    std::string s = lower(q.substr(0, std::min(q.size(), kQueryMost * 4)));
    std::istringstream in(s);
    std::vector<std::string> words;
    std::string w, all;
    while (in >> w) { if (!all.empty()) all += ' '; all += w; }
    all = all.substr(0, kQueryMost);
    std::istringstream again(all);
    while (again >> w) words.push_back(w);
    return words;
}

// (worker/sitesearch.js searchScore)
int searchScore(const std::string& name, const std::string& extra, const std::vector<std::string>& words) {
    if (words.empty()) return 0;
    const std::string n = lower(name), x = lower(extra);
    std::string whole;
    for (const auto& w : words) { if (!whole.empty()) whole += ' '; whole += w; }
    for (const auto& w : words) if (n.find(w) == std::string::npos && x.find(w) == std::string::npos) return 0;
    if (n == whole) return 100;
    if (n.rfind(whole, 0) == 0) return 70;
    if ((" " + n).find(" " + whole) != std::string::npos) return 50;
    if (n.find(whole) != std::string::npos) return 30;
    if (std::all_of(words.begin(), words.end(), [&](const std::string& w) { return n.find(w) != std::string::npos; })) return 25;
    return 10;
}

using Row = std::tuple<int, long long, std::string, json>;   // score, popularity, name (lower case), result
json best(std::vector<Row>& rows, long long each) {
    std::sort(rows.begin(), rows.end(), [](const Row& a, const Row& b) {
        if (std::get<0>(a) != std::get<0>(b)) return std::get<0>(a) > std::get<0>(b);
        if (std::get<1>(a) != std::get<1>(b)) return std::get<1>(a) > std::get<1>(b);
        return std::get<2>(a) < std::get<2>(b);
    });
    json out = json::array();
    for (size_t i = 0; i < rows.size() && (long long)i < each; ++i) out.push_back(std::get<3>(rows[i]));
    return out;
}
json result(const std::string& id, const std::string& title, const std::string& sub, const std::string& href, const std::string& pic) {
    return {{"id", id}, {"title", title}, {"sub", sub}, {"href", href}, {"pic", pic}};
}
}

json GbServer::siteSearchOp(const std::string& name, User& me, const json& args) {
    if (name != "search.all") return fail("Unknown request.");
    const std::string raw = args.contains("q") && args["q"].is_string() ? args["q"].get<std::string>() : "";
    const std::vector<std::string> words = searchWords(raw);
    std::string q;
    for (const auto& w : words) { if (!q.empty()) q += ' '; q += w; }
    if (q.size() < 2) return fail("Type at least 2 letters to search.");
    long long each = args.contains("each") && args["each"].is_number() ? (long long)args["each"].get<double>() : kEachDefault;
    each = std::clamp(each, 1LL, kMostEach);
    const auto blocked = [&](const std::string& id) {
        auto it = m_users.find(id);
        return it != m_users.end() && it->second.id != me.id && blocks(me, it->second);
    };
    const auto nameOf = [&](const std::string& id) { auto it = m_users.find(id); return it != m_users.end() ? it->second.name : std::string("?"); };

    std::vector<Row> games, items, audio, people, groups, videos, art, forum, courses;

    for (const auto& [id, a] : m_assets) {
        const json& m = a.meta;
        if (!sv(m, "review").empty() || metaBool(m, "exclusive") || metaBool(m, "promoOnly")) continue;
        if (a.kind == "game") {
            if (!canSee(a, me) || !ratingAllowed(a, me)) continue;
            const int s = searchScore(a.name, a.description + " " + joined(m.value("genres", json::array())), words);
            if (!s) continue;
            const std::string pic = a.thumb ? "/thumb/" + a.id + "?v=" + std::to_string(a.thumb) : a.icon ? "/icon/" + a.id : "";
            games.emplace_back(s, a.plays, lower(a.name), result(a.id, a.name, "by " + (m_users.count(a.creator) ? nameOf(a.creator) : metaBool(m, "builtin") ? std::string("Guts") : std::string("?")) + " \xC2\xB7 " + std::to_string(a.plays) + " plays",
                                                                 "#/game/" + (a.num > 0 && !std::all_of(a.id.begin(), a.id.end(), ::isdigit) ? std::to_string(a.num) : a.id), pic));   // (older text IDs: by number, like the worker)
        } else if (Online::isCatalogItem(a.kind)) {
            if (!canSee(a, me) || !ratingAllowed(a, me)) continue;
            const int s = searchScore(a.name, a.description, words);
            if (!s) continue;
            items.emplace_back(s, a.sales + lv(m, "favorites"), lower(a.name),
                               result(a.id, a.name, (a.price > 0 ? std::to_string(a.price) + " Bolts" : std::string("Free")) + " \xC2\xB7 " + a.kind,
                                      "#/item/" + a.id, a.thumb ? "/thumb/" + a.id + "?v=" + std::to_string(a.thumb) : ""));
        } else if (a.kind == "audio") {
            if (!audioListed(a)) continue;
            const json& tracks = m_audio["tracks"];
            const json x = tracks.contains(a.id) ? tracks[a.id] : json::object();
            const int s = searchScore(a.name, joined(x.value("tags", json::array())), words);
            if (!s) continue;
            audio.emplace_back(s, lv(x, "plays"), lower(a.name), result(a.id, a.name, "by " + nameOf(a.creator), "#/track/" + a.id, ""));
        }
    }

    for (const auto& [id, u] : m_users) {
        if (u.banned || u.deleted || u.userId <= 0 || blocked(u.id)) continue;
        const int s = std::to_string(u.userId) == q ? 100 : searchScore(u.name, u.username, words);
        if (!s) continue;
        const bool ver = isVerified(u);
        people.emplace_back(s, ver ? 1 : 0, lower(u.name), result(u.id, u.name, "@" + (u.username.empty() ? u.name : u.username) + (ver ? " \xC2\xB7 Verified" : ""),
                                                                  "#/user/" + std::to_string(u.userId), ""));
    }

    for (const auto& [id, g] : m_groups) {
        const int s = searchScore(g.name, g.description, words);
        if (!s) continue;
        const long long n = (long long)g.members.size();
        groups.emplace_back(s, n, lower(g.name), result(g.id, g.name, std::to_string(n) + (n == 1 ? " member" : " members"), "#/group/" + g.id, ""));
    }

    if (m_videos.contains("videos") && m_videos["videos"].is_object())
        for (const auto& [vid, v] : m_videos["videos"].items()) {
            if (sv(v, "state") != "ready" || !sv(v, "review").empty() || blocked(sv(v, "by"))) continue;
            const int s = searchScore(sv(v, "title"), joined(v.value("tags", json::array())), words);
            if (!s) continue;
            const long long views = lv(v, "views");
            videos.emplace_back(s, (long long)count(v, "likes") * 10 + views, lower(sv(v, "title")),
                                result(vid, sv(v, "title"), "by " + nameOf(sv(v, "by")) + " \xC2\xB7 " + std::to_string(views) + " views", "#/watch/" + vid,
                                       v.value("thumb", false) ? "/vidthumb/" + vid : ""));
        }

    if (m_art.contains("pieces") && m_art["pieces"].is_object())
        for (const auto& [pid, p] : m_art["pieces"].items()) {
            if (!sv(p, "review").empty() || blocked(sv(p, "by"))) continue;
            const int s = searchScore(sv(p, "title"), joined(p.value("tags", json::array())), words);
            if (!s) continue;
            art.emplace_back(s, (long long)count(p, "faves"), lower(sv(p, "title")),
                             result(pid, sv(p, "title"), "by " + nameOf(sv(p, "by")), "#/artpiece/" + pid, "/artpic/" + pid + "/thumb"));
        }

    for (const auto& [tid, th] : m_forum.items()) {
        if (blocked(sv(th, "by"))) continue;
        const int s = searchScore(sv(th, "title"), "", words);
        if (!s) continue;
        const long long replies = std::max<long long>(0, (long long)count(th, "posts") - 1);
        forum.emplace_back(s, lv(th, "last"), lower(sv(th, "title")),
                           result(tid, sv(th, "title"), std::to_string(replies) + (replies == 1 ? " reply" : " replies"), "#/forum/t/" + tid, ""));
    }

    if (m_academy.contains("courses") && m_academy["courses"].is_object())
        for (const auto& [cid, c] : m_academy["courses"].items()) {
            if (!c.value("published", false) || !count(c, "lessons")) continue;
            const int s = searchScore(sv(c, "title"), sv(c, "summary"), words);
            if (!s) continue;
            const std::string level = sv(c, "level");
            courses.emplace_back(s, lv(c, "learners"), lower(sv(c, "title")),
                                 result(cid, sv(c, "title"), std::to_string(count(c, "lessons")) + " lessons" + (level.empty() ? "" : " \xC2\xB7 " + level),
                                        "#/course/" + cid, ""));
        }

    const std::vector<std::tuple<const char*, const char*, std::vector<Row>*>> kinds = {
        {"games", "Games", &games}, {"items", "Catalog", &items}, {"people", "People", &people}, {"groups", "Groups", &groups},
        {"videos", "Videos", &videos}, {"audio", "Audio", &audio}, {"art", "Art", &art}, {"forum", "Forum", &forum}, {"courses", "Academy", &courses}};
    json out = json::array();
    for (const auto& [kind, label, rows] : kinds) {
        if (rows->empty()) continue;
        const size_t total = rows->size();
        out.push_back({{"kind", kind}, {"label", label}, {"total", total}, {"results", best(*rows, each)}});
    }
    json r = okay();
    r["q"] = q;
    r["groups"] = out;
    return r;
}
