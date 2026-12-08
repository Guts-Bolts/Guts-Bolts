// G&B Videos playlists and creator stats. worker/video-playlists.js and worker/video-stats.js have
// the same rules (and the notes on why):
//   - playlists: a name, words, public or private, up to kPlaylistVideos videos; kMostPlaylists each.
//     Only videos everyone can watch go in (or your own); hidden or deleted ones just aren't shown.
//   - stats: each video keeps `daily` ({day: [views, seconds watched]}, the last kStatDays days) and
//     `watched` (all seconds ever). The player reports how long it played (video.watched).
//   video.playlists {by, video}  video.playlist {id}  video.playlistMake {title, text, open, video}
//   video.playlistEdit {id, title, text, open}  video.playlistDelete {id}  video.playlistAdd {id, video, on}
//   video.playlistMove {id, video, to}  video.watched {id, secs}  video.stats {days, by}
// Kept in videos.json next to the videos: {playlists: id -> playlist}.
#include "Server.h"
#include "ServerUtil.h"
#include "../core/Account.h"
#include "../online/Protocol.h"

#include <algorithm>
#include <cmath>

using json = nlohmann::json;
using namespace ServerUtil;

namespace {
constexpr size_t kPlaylistTitle = 100, kPlaylistText = 1000, kMostPlaylists = 100, kPlaylistVideos = 500;
constexpr long long kStatDays = 90, kMostReport = 1800;

std::string sv(const json& j, const char* k) { return j.contains(k) && j[k].is_string() ? j[k].get<std::string>() : std::string(); }
bool isPublic(const json& v) { return sv(v, "state") == "ready" && sv(v, "review").empty(); }
bool hasBy(const json& args) { return args.contains("by") && !args["by"].is_null() && !(args["by"].is_string() && args["by"].get<std::string>().empty()); }
std::string byText(const json& args) { return args["by"].is_number() ? std::to_string(args["by"].get<long long>()) : sv(args, "by"); }
} // namespace

void GbServer::videoTally(json& v, long long views, long long secs) {
    const long long day = Online::unixNow() / 86400;
    json& daily = v["daily"];
    if (!daily.is_object()) daily = json::object();
    const std::string k = std::to_string(day);
    json row = daily.contains(k) && daily[k].is_array() && daily[k].size() == 2 ? daily[k] : json::array({0, 0});
    daily[k] = json::array({row[0].get<long long>() + views, row[1].get<long long>() + secs});
    std::vector<std::string> old;
    for (const auto& [d, x] : daily.items()) if (std::atoll(d.c_str()) <= day - kStatDays) old.push_back(d);
    for (const std::string& d : old) daily.erase(d);
    if (secs) v["watched"] = v.value("watched", 0LL) + secs;
}

json GbServer::videoStatsOp(const std::string& name, User* me, const json& args) {
    json& all = m_videos["videos"];
    if (name == "video.watched") {
        const std::string id = sv(args, "id");
        if (!all.contains(id) || !isPublic(all[id])) return fail("That video isn't here (any more).");
        json& v = all[id];
        const long long secsLong = v.value("secs", 0LL);
        const long long most = std::min(kMostReport, (secsLong ? secsLong : kMostReport) + 5);
        const double raw = args.contains("secs") && args["secs"].is_number() ? args["secs"].get<double>() : 0;
        const long long secs = std::clamp((long long)std::llround(std::isfinite(raw) ? raw : 0), 0LL, most);
        if (!secs || (me && sv(v, "by") == me->id)) return okay();
        videoTally(v, 0, secs);
        saveVideos();
        return okay();
    }
    if (name != "video.stats") return fail("Unknown request.");
    if (!me || me->userId == 0) return fail("Sign up to see your video stats.");
    const User* who = me;
    if (hasBy(args)) {
        who = findPerson(byText(args));
        if (!who) return fail("There's nobody with that name or number.");
        if (who->id != me->id && !isStaff(*me)) return fail("You can only see your own stats.");
    }
    const long long asked = args.contains("days") && args["days"].is_number() ? (long long)args["days"].get<double>() : 28;
    const long long range = asked == 7 || asked == 90 ? asked : 28;
    const long long today = Online::unixNow() / 86400, from = today - range + 1;
    json days = json::array();
    for (long long d = from; d <= today; ++d) days.push_back({{"day", d}, {"views", 0}, {"secs", 0}});
    long long nVideos = 0, views = 0, likes = 0, comments = 0, watched = 0, rangeViews = 0, rangeWatched = 0;
    std::vector<json> list;
    for (const auto& [id, v] : all.items()) {
        if (sv(v, "by") != who->id || sv(v, "state") != "ready") continue;
        long long rv = 0, rs = 0;
        if (v.contains("daily") && v["daily"].is_object())
            for (const auto& [d, row] : v["daily"].items()) {
                const long long i = std::atoll(d.c_str()) - from;
                if (i < 0 || i >= range || !row.is_array() || row.size() != 2) continue;
                json& slot = days[(size_t)i];
                slot["views"] = slot["views"].get<long long>() + row[0].get<long long>();
                slot["secs"] = slot["secs"].get<long long>() + row[1].get<long long>();
                rv += row[0].get<long long>(); rs += row[1].get<long long>();
            }
        const long long vViews = v.value("views", 0LL), vWatched = v.value("watched", 0LL), len = v.value("secs", 0LL);
        ++nVideos; views += vViews; likes += (long long)v["likes"].size(); comments += (long long)v["comments"].size();
        watched += vWatched; rangeViews += rv; rangeWatched += rs;
        json row = videoJson(v, me, false);
        row["watched"] = vWatched; row["rangeViews"] = rv; row["rangeWatched"] = rs;
        row["avgSecs"] = vViews ? std::llround((double)vWatched / vViews) : 0;
        row["avgPart"] = vViews && len ? std::round(std::min(1.0, (double)vWatched / vViews / len) * 1000) / 1000 : 0.0;
        list.push_back(row);
    }
    std::sort(list.begin(), list.end(), [](const json& x, const json& y) {
        if (x["rangeViews"] != y["rangeViews"]) return x["rangeViews"].get<long long>() > y["rangeViews"].get<long long>();
        if (x["views"] != y["views"]) return x["views"].get<long long>() > y["views"].get<long long>();
        return x.value("at", 0LL) > y.value("at", 0LL);
    });
    json r = okay();
    r["range"] = range; r["today"] = today; r["days"] = days; r["videos"] = list;
    r["totals"] = {{"videos", nVideos}, {"views", views}, {"likes", likes}, {"comments", comments}, {"watched", watched},
                   {"rangeViews", rangeViews}, {"rangeWatched", rangeWatched}, {"followers", who->followers.size()}};
    return r;
}

// The videos of a playlist this person may watch, in order.
std::vector<const json*> GbServer::playlistVideos(const json& p, const User* me) const {
    std::vector<const json*> out;
    const json& all = m_videos["videos"];
    for (const json& id : p.value("videos", json::array())) {
        const std::string vid = id.is_string() ? id.get<std::string>() : "";
        if (!all.contains(vid)) continue;
        const json& v = all[vid];
        if (isPublic(v) || (me && sv(v, "by") == me->id && sv(v, "state") == "ready")) out.push_back(&v);
    }
    return out;
}

json GbServer::playlistJson(const json& p, const User* me, bool full) const {
    const std::vector<const json*> list = playlistVideos(p, me);
    long long secs = 0;
    std::string poster;
    for (const json* v : list) {
        secs += v->value("secs", 0LL);
        if (poster.empty() && v->value("thumb", false)) poster = videoJson(*v, me, false).value("poster", std::string());
    }
    auto u = m_users.find(sv(p, "by"));
    const json by = u == m_users.end() ? json{{"id", sv(p, "by")}, {"name", "?"}, {"username", ""}, {"userId", 0}, {"verified", false}, {"followers", 0}}
        : json{{"id", u->first}, {"name", u->second.name}, {"username", u->second.username}, {"userId", u->second.userId},
               {"verified", isVerified(u->second)}, {"followers", u->second.followers.size()}};
    json out = {{"id", sv(p, "id")}, {"title", sv(p, "title")}, {"text", sv(p, "text")}, {"open", p.value("open", true)}, {"by", by},
                {"at", p.value("at", 0LL)}, {"edited", p.value("edited", 0LL)}, {"count", list.size()}, {"secs", secs},
                {"first", list.empty() ? std::string() : sv(*list[0], "id")}, {"poster", poster}, {"mine", me && sv(p, "by") == me->id}};
    if (full) {
        json videos = json::array();
        for (const json* v : list) videos.push_back(videoJson(*v, me, false));
        out["videos"] = videos;
    }
    return out;
}

json GbServer::videoPlaylistOp(const std::string& name, User* me, const json& args) {
    const long long t = Online::unixNow();
    json& lists = m_videos["playlists"];
    if (!lists.is_object()) lists = json::object();
    json& all = m_videos["videos"];
    const bool signedUp = me && me->userId > 0;
    auto canSee = [&](const json& p) { return p.value("open", true) || (me && (sv(p, "by") == me->id || isStaff(*me))); };
    // A video can go in when everyone can watch it, or it's the playlist maker's own.
    auto videoOk = [&](const std::string& vid) {
        if (!all.contains(vid)) return false;
        const json& v = all[vid];
        return isPublic(v) || (me && sv(v, "by") == me->id && sv(v, "state") == "ready");
    };
    auto save = [&](json& p) {   // (deleted videos leave for good)
        json kept = json::array();
        for (const json& id : p["videos"]) if (id.is_string() && all.contains(id.get<std::string>())) kept.push_back(id);
        p["videos"] = kept;
        saveVideos();
    };

    if (name == "video.playlists") {
        const User* who = nullptr;
        if (hasBy(args)) {
            who = findPerson(byText(args));
            if (!who) return fail("There's nobody with that name or number.");
        } else if (signedUp) who = me;
        else return fail("Sign up to make playlists.");
        const bool mine = signedUp && who->id == me->id;
        const std::string video = sv(args, "video");
        std::vector<const json*> found;
        for (const auto& [id, p] : lists.items()) if (sv(p, "by") == who->id && (mine || p.value("open", true))) found.push_back(&p);
        auto when = [](const json* p) { const long long e = p->value("edited", 0LL); return e ? e : p->value("at", 0LL); };
        std::sort(found.begin(), found.end(), [&](const json* x, const json* y) { return when(x) > when(y); });
        json out = json::array();
        for (const json* p : found) {
            json j = playlistJson(*p, me, false);
            if (mine && !video.empty()) {
                const json& ids = (*p)["videos"];
                j["has"] = std::find(ids.begin(), ids.end(), video) != ids.end();
            }
            out.push_back(j);
        }
        json r = okay(); r["playlists"] = out; return r;
    }
    const std::string id = sv(args, "id");
    json* p = lists.contains(id) ? &lists[id] : nullptr;
    if (name == "video.playlist") {
        if (!p || !canSee(*p)) return fail("That playlist isn't here (any more).");
        json r = okay(); r["playlist"] = playlistJson(*p, me, true); return r;
    }

    if (!signedUp) return fail("Sign up to make playlists.");
    std::string title, text;
    bool open = true;
    auto words = [&]() {
        title = say(sv(args, "title"), kPlaylistTitle);
        text = say(sv(args, "text"), kPlaylistText, true);
        open = !(args.contains("open") && ((args["open"].is_boolean() && !args["open"].get<bool>()) || sv(args, "open") == "private"));
        return !title.empty();
    };
    if (name == "video.playlistMake") {
        if (!words()) return fail("Give your playlist a name.");
        size_t n = 0;
        for (const auto& [k, x] : lists.items()) if (sv(x, "by") == me->id) ++n;
        if (n >= kMostPlaylists) return fail("You have " + std::to_string(kMostPlaylists) + " playlists already. Delete one first.");
        const std::string video = sv(args, "video");
        if (!video.empty() && !videoOk(video)) return fail("That video can't go in a playlist.");
        const std::string pid = "pl-" + Account::randomHex(6);
        lists[pid] = {{"id", pid}, {"by", me->id}, {"title", title}, {"text", text}, {"open", open},
                      {"videos", video.empty() ? json::array() : json::array({video})}, {"at", t}, {"edited", 0}};
        save(lists[pid]);
        json r = okay(); r["playlist"] = playlistJson(lists[pid], me, true); return r;
    }

    if (!p || !canSee(*p)) return fail("That playlist isn't here (any more).");
    if (name == "video.playlistDelete") {
        if (sv(*p, "by") != me->id && !isStaff(*me)) return fail("Only the person who made it (or staff) can delete it.");
        lists.erase(id);
        saveVideos();
        return okay();
    }
    if (sv(*p, "by") != me->id) return fail("Only the person who made this playlist can change it.");
    json& ids = (*p)["videos"];
    if (name == "video.playlistEdit") {
        if (!words()) return fail("Give your playlist a name.");
        (*p)["title"] = title; (*p)["text"] = text; (*p)["open"] = open; (*p)["edited"] = t;
    } else if (name == "video.playlistAdd") {
        const std::string video = sv(args, "video");
        const bool on = !(args.contains("on") && args["on"].is_boolean() && !args["on"].get<bool>());
        const bool had = std::find(ids.begin(), ids.end(), video) != ids.end();
        if (on && !had) {
            if (!videoOk(video)) return fail("That video can't go in a playlist.");
            if (ids.size() >= kPlaylistVideos) return fail("A playlist can hold " + std::to_string(kPlaylistVideos) + " videos. Start another one!");
            ids.push_back(video);
        }
        if (!on && had) ids.erase(std::remove(ids.begin(), ids.end(), json(video)), ids.end());
        if (on != had) (*p)["edited"] = t;
    } else if (name == "video.playlistMove") {
        // (`to` counts the videos the maker sees: hidden ones keep their places around them)
        const std::string video = sv(args, "video");
        std::vector<std::string> seen;
        for (const json* v : playlistVideos(*p, me)) seen.push_back(sv(*v, "id"));
        const auto f = std::find(seen.begin(), seen.end(), video);
        if (f == seen.end()) return fail("That video isn't in this playlist.");
        const long long from = f - seen.begin();
        const long long want = args.contains("to") && args["to"].is_number() ? (long long)args["to"].get<double>() : 0;
        const long long to = std::clamp(want, 0LL, (long long)seen.size() - 1);
        if (to != from) {
            const std::string target = seen[(size_t)to];
            ids.erase(std::remove(ids.begin(), ids.end(), json(video)), ids.end());
            auto at = std::find(ids.begin(), ids.end(), json(target));
            ids.insert(to > from ? at + 1 : at, video);
            (*p)["edited"] = t;
        }
    } else return fail("Unknown request.");
    save(*p);
    json r = okay(); r["playlist"] = playlistJson(*p, me, true); return r;
}
