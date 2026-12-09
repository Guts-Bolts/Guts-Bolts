// Finding games: Game of the Day, Surprise me, hidden gems, popular with your friends, and game
// lists people make. worker/discover.js has the same rules (and the notes on why):
//   - Game of the Day: one game for everybody each day (UTC), picked by an FNV-1a hash of
//     "gotd-<day>" out of the public all-ages games sorted by id (well-liked ones first), skipping
//     the last kNoRepeat days' picks. Kept once picked; staff can pick today's or tomorrow's.
//   - hidden gems: >= kGemVotes votes, liked >= kGemLiked, <= kGemPlays plays, not featured
//   - popular with your friends: friends' kFriendRecent newest played and kFriendFavs favourites,
//     only friends whose "who sees me online" privacy lets you see, not blocked or banned
//   - game lists: title + text (filtered), up to kListGames games, public or unlisted, kListsEach each
//   discover.today {}  discover.pick {game, when} (staff)  discover.random {gem}  discover.gems {limit}
//   discover.friends {limit}  gamelist.list {by, page}  gamelist.get {id}  gamelist.mine {game}
//   gamelist.make {title, text, visibility, games}  gamelist.edit {id, ...}  gamelist.add {id, game}
//   gamelist.remove {id, game}  gamelist.delete {id}
// Kept in discover.json ({days: "day" -> {game, staff}, lists: id -> list}).
#include "Server.h"
#include "ServerUtil.h"
#include "../core/Account.h"
#include "../online/Protocol.h"

#include <algorithm>
#include <random>
#include <set>

using json = nlohmann::json;
using namespace ServerUtil;

namespace {
constexpr long long kDayVotes = 3, kDayPlays = 10, kNoRepeat = 30, kDaysKept = 400;
constexpr double kDayLiked = 0.6, kGemLiked = 0.7;
constexpr long long kGemVotes = 3, kGemPlays = 300;
constexpr size_t kFriendRecent = 10, kFriendFavs = 20;
constexpr size_t kListTitle = 60, kListText = 300, kListGames = 50, kListsEach = 50, kListPage = 24;

std::string sv(const json& j, const char* k) {
    if (!j.contains(k)) return "";
    if (j[k].is_string()) return j[k].get<std::string>();
    if (j[k].is_number_integer()) return std::to_string(j[k].get<long long>());
    return "";
}
long long iv(const json& j, const char* k) { return j.contains(k) && j[k].is_number() ? (long long)j[k].get<double>() : 0; }
std::string metaStr(const json& m, const char* k) { return m.is_object() && m.contains(k) && m[k].is_string() ? m[k].get<std::string>() : std::string(); }
bool metaBool(const json& m, const char* k) { return m.is_object() && m.contains(k) && m[k].is_boolean() && m[k].get<bool>(); }
long long metaNum(const json& m, const char* k) { return m.is_object() && m.contains(k) && m[k].is_number() ? (long long)m[k].get<double>() : 0; }
std::string accessOf(const json& m) { const std::string a = metaStr(m, "access"); return a.empty() ? "public" : a; }
}

// FNV-1a over the text, 32 bits (worker/discover.js dayHash).
uint32_t GbServer::discoverHash(const std::string& text) {
    uint32_t h = 0x811c9dc5u;
    for (unsigned char c : text) { h ^= c; h *= 0x01000193u; }
    return h;
}
double GbServer::likedOf(const Asset& a) { return gameRating(a.likes, a.dislikes); }
// Can everybody see this game (guests, and people with the lowest content level)?
bool GbServer::openToAll(const Asset& a) {
    const std::string rating = metaStr(a.meta, "rating");
    return a.kind == "game" && metaStr(a.meta, "review").empty() && accessOf(a.meta) == "public" && !metaBool(a.meta, "exclusive") &&
           !metaBool(a.meta, "promoOnly") && (rating.empty() || rating == "mild");
}
bool GbServer::isGem(const Asset& a) {
    return a.kind == "game" && a.likes + a.dislikes >= kGemVotes && likedOf(a) >= kGemLiked && a.plays <= kGemPlays && metaNum(a.meta, "featured") <= 0;
}
// The Game of the Day for `day` out of all the games, skipping `recent`. "" when there are none.
std::string GbServer::pickForDay(long long day, const std::set<std::string>& recent) const {
    std::vector<const Asset*> open;
    for (const auto& [id, a] : m_assets) if (openToAll(a)) open.push_back(&a);
    std::sort(open.begin(), open.end(), [](const Asset* x, const Asset* y) { return x->id < y->id; });
    auto worthy = [](const Asset* a) { return (a->likes + a->dislikes >= kDayVotes && likedOf(*a) >= kDayLiked) || a->plays >= kDayPlays; };
    std::vector<const Asset*> tiers[3];
    for (const Asset* a : open) {
        if (!recent.count(a->id)) { tiers[1].push_back(a); if (worthy(a)) tiers[0].push_back(a); }
        tiers[2].push_back(a);
    }
    for (auto& pool : tiers)
        if (!pool.empty()) return pool[discoverHash("gotd-" + std::to_string(day)) % pool.size()]->id;
    return "";
}

void GbServer::saveDiscover() { writeFile(m_opts.data / "discover.json", m_discover.dump(1)); }
void GbServer::loadDiscover() {
    std::string text;
    if (readFile(m_opts.data / "discover.json", text)) {
        json j = json::parse(text, nullptr, false);
        if (j.is_object()) m_discover = j;
    }
    if (!m_discover.contains("days") || !m_discover["days"].is_object()) m_discover["days"] = json::object();
    if (!m_discover.contains("lists") || !m_discover["lists"].is_object()) m_discover["lists"] = json::object();
}

// Today's {game, staff}, picking it first if nobody has yet (null when there are no games).
json GbServer::gameOfDay(long long day) {
    json& days = m_discover["days"];
    const std::string key = std::to_string(day);
    if (days.contains(key)) {
        auto it = m_assets.find(sv(days[key], "game"));
        if (it != m_assets.end() && openToAll(it->second)) return days[key];
    }
    std::set<std::string> recent;
    for (long long d = day - kNoRepeat; d < day; ++d)
        if (days.contains(std::to_string(d))) recent.insert(sv(days[std::to_string(d)], "game"));
    const std::string id = pickForDay(day, recent);
    if (id.empty()) return nullptr;
    days[key] = {{"game", id}, {"staff", false}};
    for (auto it = days.begin(); it != days.end();) {
        if (std::atoll(it.key().c_str()) < day - kDaysKept) it = days.erase(it); else ++it;
    }
    saveDiscover();
    return days[key];
}

bool GbServer::discoverShowable(const Asset& a, const User& me) const {
    return a.kind == "game" && !metaBool(a.meta, "exclusive") && !metaBool(a.meta, "promoOnly") && canSee(a, me) && ratingAllowed(a, me);
}

json GbServer::gameListJson(const json& l, const User& me, bool full) const {
    const std::string by = sv(l, "by");
    auto u = m_users.find(by);
    std::vector<const Asset*> games;
    long long total = 0;
    for (const json& g : l.value("games", json::array())) {
        ++total;
        auto it = m_assets.find(g.is_string() ? g.get<std::string>() : std::string());
        if (it != m_assets.end() && discoverShowable(it->second, me)) games.push_back(&it->second);
    }
    json peek = json::array();
    for (size_t i = 0; i < games.size() && i < 4; ++i)
        peek.push_back({{"id", games[i]->id}, {"name", games[i]->name}, {"thumb", games[i]->thumb}, {"icon", games[i]->icon}});
    json out = {{"id", sv(l, "id")}, {"title", sv(l, "title")}, {"text", sv(l, "text")}, {"visibility", sv(l, "visibility")},
                {"at", iv(l, "at")}, {"updated", iv(l, "updated")}, {"views", iv(l, "views")},
                {"count", games.size()}, {"hidden", total - (long long)games.size()}, {"peek", peek},
                {"by", u == m_users.end() ? json{{"id", by}, {"name", "?"}, {"userId", 0}, {"verified", false}}
                                          : json{{"id", by}, {"name", u->second.name}, {"userId", u->second.userId}, {"verified", isVerified(u->second)}}}};
    if (full) {
        json list = json::array();
        for (const Asset* a : games) list.push_back(publicAsset(*a, &me));
        out["games"] = list;
        out["mine"] = by == me.id;
        out["canDelete"] = by == me.id || isStaff(me);
        if (by == me.id) out["ids"] = l.value("games", json::array());
    }
    return out;
}
bool GbServer::gameListVisible(const json& l, const User& me) const {
    const std::string by = sv(l, "by");
    if (by == me.id || isStaff(me)) return true;
    auto u = m_users.find(by);
    return u != m_users.end() && !u->second.deleted && !u->second.banned && !blocks(me, u->second);
}

json GbServer::discoverOp(const std::string& name, User& me, const json& args) {
    const long long t = Online::unixNow(), day = t / 86400;
    auto str = [&](const char* k) { return sv(args, k); };
    auto num = [&](const char* k) { return iv(args, k); };
    auto assetJson = [&](const Asset& a) { return publicAsset(a, &me); };

    if (name == "discover.today") {
        json g = gameOfDay(day);
        json r = okay();
        r["day"] = day; r["next"] = (day + 1) * 86400; r["staffPick"] = g.is_object() && g.value("staff", false);
        r["game"] = nullptr;
        if (g.is_object()) {
            auto it = m_assets.find(sv(g, "game"));
            if (it != m_assets.end() && discoverShowable(it->second, me)) r["game"] = assetJson(it->second);
        }
        return r;
    }
    if (name == "discover.pick") {
        if (me.userId == 0 || !isStaff(me)) return fail("Only staff can pick the Game of the Day.");
        const long long when = str("when") == "tomorrow" ? day + 1 : day;
        std::string id = str("game");
        while (!id.empty() && id.front() == ' ') id.erase(0, 1);
        while (!id.empty() && id.back() == ' ') id.pop_back();
        if (id.rfind("gb:", 0) == 0) id = id.substr(3);
        json& days = m_discover["days"];
        json r = okay();
        r["day"] = when;
        if (id.empty()) {   // let it pick by itself again
            days.erase(std::to_string(when));
            saveDiscover();
            json g = when == day ? gameOfDay(day) : json(nullptr);
            auto it = g.is_object() ? m_assets.find(sv(g, "game")) : m_assets.end();
            r["game"] = it != m_assets.end() ? assetJson(it->second) : json(nullptr);
            return r;
        }
        auto it = m_assets.find(id);
        if (it == m_assets.end() || it->second.kind != "game") return fail("There's no game with that ID.");
        if (!openToAll(it->second)) return fail("Pick a public game that everybody can see (rated Mild or not rated, not waiting for a check).");
        days[std::to_string(when)] = {{"game", id}, {"staff", true}};
        saveDiscover();
        staffDid(me, "review", "Picked \"" + it->second.name + "\" as the Game of the Day for " + (when == day ? "today" : "tomorrow"), it->second.creator);
        r["game"] = assetJson(it->second);
        return r;
    }
    if (name == "discover.random") {
        const bool gem = args.value("gem", false);
        std::vector<const Asset*> pool;
        for (const auto& [id, a] : m_assets)
            if (discoverShowable(a, me) && accessOf(a.meta) == "public" && metaStr(a.meta, "review").empty() && a.creator != me.id && (!gem || isGem(a)))
                pool.push_back(&a);
        if (pool.empty()) return fail(gem ? "No hidden gems yet. Check back soon!" : "There are no games to pick from yet.");
        static std::mt19937_64 rng{std::random_device{}()};
        json r = okay(); r["game"] = assetJson(*pool[std::uniform_int_distribution<size_t>(0, pool.size() - 1)(rng)]); return r;
    }
    if (name == "discover.gems") {
        const long long limit = std::clamp(num("limit") ? num("limit") : 8LL, 1LL, 50LL);
        std::vector<const Asset*> gems;
        for (const auto& [id, a] : m_assets) if (isGem(a) && discoverShowable(a, me) && accessOf(a.meta) == "public") gems.push_back(&a);
        std::sort(gems.begin(), gems.end(), [](const Asset* x, const Asset* y) {
            if (likedOf(*x) != likedOf(*y)) return likedOf(*x) > likedOf(*y);
            if (x->plays != y->plays) return x->plays < y->plays;
            return x->id < y->id;
        });
        json out = json::array();
        for (size_t i = 0; i < gems.size() && (long long)i < limit; ++i) out.push_back(assetJson(*gems[i]));
        json r = okay(); r["assets"] = out; return r;
    }
    if (name == "discover.friends") {
        json r = okay(); r["games"] = json::array();
        if (me.userId == 0) return r;
        const long long limit = std::clamp(num("limit") ? num("limit") : 8LL, 1LL, 30LL);
        struct Tally { std::vector<const User*> friends; long long score = 0; };
        std::map<std::string, Tally> tally;
        for (const std::string& fid : me.friends) {
            auto u = m_users.find(fid);
            if (u == m_users.end()) continue;
            const User& f = u->second;
            const bool sees = f.privacyStatus == "everyone" || (f.privacyStatus == "friends" && f.friends.count(me.id));
            if (f.deleted || f.banned || blocks(me, f) || !sees) continue;
            std::set<std::string> seen;
            auto add = [&](const std::string& id, long long w) {
                Tally& e = tally[id];
                if (seen.insert(id).second) e.friends.push_back(&f);
                e.score += w;
            };
            for (size_t i = 0; i < f.recent.size() && i < kFriendRecent; ++i) add(f.recent[i], 1);
            for (size_t i = 0; i < f.favorites.size() && i < kFriendFavs; ++i) add(f.favorites[i], 2);
        }
        std::vector<std::pair<const Asset*, const Tally*>> list;
        for (const auto& [id, e] : tally) {
            auto it = m_assets.find(id);
            if (it != m_assets.end() && discoverShowable(it->second, me)) list.push_back({&it->second, &e});
        }
        std::sort(list.begin(), list.end(), [](const auto& x, const auto& y) {
            if (x.second->friends.size() != y.second->friends.size()) return x.second->friends.size() > y.second->friends.size();
            if (x.second->score != y.second->score) return x.second->score > y.second->score;
            if (likedOf(*x.first) != likedOf(*y.first)) return likedOf(*x.first) > likedOf(*y.first);
            return x.first->id < y.first->id;
        });
        for (size_t i = 0; i < list.size() && (long long)i < limit; ++i) {
            json g = assetJson(*list[i].first);
            g["friendCount"] = list[i].second->friends.size();
            json fs = json::array();
            for (size_t k = 0; k < list[i].second->friends.size() && k < 3; ++k) {
                const User* f = list[i].second->friends[k];
                fs.push_back({{"id", f->id}, {"name", f->name}, {"userId", f->userId}});
            }
            g["friends"] = fs;
            r["games"].push_back(g);
        }
        return r;
    }

    // --- Game lists ---
    json& lists = m_discover["lists"];
    if (name == "gamelist.list") {
        std::string by;
        if (!str("by").empty()) {
            if (!m_users.count(str("by"))) return fail("There's nobody with that account.");
            by = str("by");
        }
        const long long page = std::clamp(num("page") ? num("page") : 1LL, 1LL, 1000LL);
        std::vector<const json*> all;
        for (const auto& [id, l] : lists.items())
            if (sv(l, "visibility") == "public" && (by.empty() || sv(l, "by") == by) && !l.value("games", json::array()).empty() && gameListVisible(l, me))
                all.push_back(&l);
        std::sort(all.begin(), all.end(), [](const json* x, const json* y) { return iv(*x, "updated") > iv(*y, "updated"); });
        json out = json::array();
        for (size_t i = (size_t)(page - 1) * kListPage; i < all.size() && i < (size_t)page * kListPage; ++i) out.push_back(gameListJson(*all[i], me, false));
        json r = okay(); r["lists"] = out; r["more"] = all.size() > (size_t)page * kListPage; return r;
    }
    if (name == "gamelist.get") {
        const std::string id = str("id");
        if (id.empty() || !lists.contains(id) || !gameListVisible(lists[id], me)) return fail("That list isn't there any more.");
        json& l = lists[id];
        if (sv(l, "by") != me.id) { l["views"] = iv(l, "views") + 1; saveDiscover(); }
        json r = okay(); r["list"] = gameListJson(l, me, true); return r;
    }

    if (me.userId == 0) return fail("Sign up to make game lists.");
    // The game ids out of `in`: real games `me` can play, no repeats, at most kListGames. Games
    // already in the list (`had`) stay even if they went private since. "" when fine, else why not.
    auto gamesFrom = [&](const json& in, const json& had, json& ids) -> std::string {
        if (!in.is_array()) return "Send the games as a list.";
        ids = json::array();
        std::set<std::string> seen, before;
        for (const json& x : had) if (x.is_string()) before.insert(x.get<std::string>());
        for (const json& x : in) {
            if (!x.is_string() || !seen.insert(x.get<std::string>()).second) continue;
            const std::string id = x.get<std::string>();
            auto it = m_assets.find(id);
            if (before.count(id) && it != m_assets.end()) { ids.push_back(id); continue; }
            if (it == m_assets.end() || it->second.kind != "game" || !canSee(it->second, me)) return "One of those games doesn't exist (or it's private).";
            ids.push_back(id);
        }
        if (ids.size() > kListGames) return "A list can have up to " + std::to_string(kListGames) + " games.";
        return "";
    };
    auto visibility = [&]() { return str("visibility") == "unlisted" ? std::string("unlisted") : std::string("public"); };
    if (name == "gamelist.mine") {
        const std::string game = str("game");
        std::vector<const json*> mine;
        for (const auto& [id, l] : lists.items()) if (sv(l, "by") == me.id) mine.push_back(&l);
        std::sort(mine.begin(), mine.end(), [](const json* x, const json* y) { return iv(*x, "updated") > iv(*y, "updated"); });
        json out = json::array();
        for (const json* l : mine) {
            json j = gameListJson(*l, me, false);
            if (!game.empty()) {
                const json gs = l->value("games", json::array());
                j["has"] = std::find(gs.begin(), gs.end(), json(game)) != gs.end();
            }
            out.push_back(j);
        }
        json r = okay(); r["lists"] = out; return r;
    }
    if (name == "gamelist.make") {
        size_t mine = 0;
        for (const auto& [id, l] : lists.items()) if (sv(l, "by") == me.id) ++mine;
        if (mine >= kListsEach) return fail("You have " + std::to_string(kListsEach) + " lists. Delete one first.");
        const std::string title = say(str("title"), kListTitle);
        if (title.empty()) return fail("Give your list a name.");
        json ids;
        const std::string why = gamesFrom(args.contains("games") && args["games"].is_array() ? args["games"] : json::array(), json::array(), ids);
        if (!why.empty()) return fail(why);
        const std::string id = Account::randomHex(8);
        lists[id] = {{"id", id}, {"by", me.id}, {"title", title}, {"text", say(str("text"), kListText, true)}, {"visibility", visibility()},
                     {"games", ids}, {"at", t}, {"updated", t}, {"views", 0}};
        saveDiscover();
        json r = okay(); r["list"] = gameListJson(lists[id], me, true); return r;
    }
    const std::string id = str("id");
    if (id.empty() || !lists.contains(id) || !gameListVisible(lists[id], me)) return fail("That list isn't there any more.");
    json& l = lists[id];
    if (name == "gamelist.delete") {
        if (sv(l, "by") != me.id && !isStaff(me)) return fail("Only the person who made it, or staff, can delete it.");
        if (sv(l, "by") != me.id) staffDid(me, "delete", "Deleted the game list \"" + sv(l, "title") + "\"", sv(l, "by"));
        lists.erase(id);
        saveDiscover();
        return okay();
    }
    if (sv(l, "by") != me.id) return fail("Only the person who made this list can change it.");
    if (!l.contains("games") || !l["games"].is_array()) l["games"] = json::array();
    if (name == "gamelist.edit") {
        if (args.contains("title")) {
            const std::string title = say(str("title"), kListTitle);
            if (title.empty()) return fail("Give your list a name.");
            l["title"] = title;
        }
        if (args.contains("text")) l["text"] = say(str("text"), kListText, true);
        if (args.contains("visibility")) l["visibility"] = visibility();
        if (args.contains("games")) {
            json ids;
            const std::string why = gamesFrom(args["games"], l["games"], ids);
            if (!why.empty()) return fail(why);
            l["games"] = ids;
        }
    } else if (name == "gamelist.add") {
        const std::string game = str("game");
        if (std::find(l["games"].begin(), l["games"].end(), json(game)) == l["games"].end()) {
            json in = l["games"]; in.push_back(game);
            json ids;
            const std::string why = gamesFrom(in, l["games"], ids);
            if (!why.empty()) return fail(why);
            l["games"] = ids;
        }
    } else if (name == "gamelist.remove") {
        json keep = json::array();
        for (const json& x : l["games"]) if (x != json(str("game"))) keep.push_back(x);
        l["games"] = keep;
    } else {
        return fail("Unknown request.");
    }
    l["updated"] = t;
    saveDiscover();
    json r = okay(); r["list"] = gameListJson(l, me, true); return r;
}
