// Tournaments and ranked play. worker/tournaments.js has the same rules (and the notes on why):
//   - the game's maker (or staff) runs a knockout bracket of 4, 8, 16 or 32 for a public game
//   - signup -> running (seats shuffled, byes go to the first seats) -> done (a champion), or cancelled
//   - the host or staff report each match; one fix is allowed until the next round has a result
//   - every reported match moves the game's Elo ladder for this season (a calendar quarter, UTC)
//   tourney.list {game, when}  tourney.get {id}  tourney.make {game, title, text, size, start}
//   tourney.join {id}  tourney.leave {id}  tourney.begin {id}  tourney.report {id, round, match, win}
//   tourney.cancel {id}  tourney.ranks {game, season}
// Kept in tournaments.json: {tournaments: {id: {...}}, ranked: {"<game>|<season>": {account: {r, w, l}}}}.
#include "Server.h"
#include "ServerUtil.h"
#include "../core/Account.h"
#include "../online/Protocol.h"

#include <algorithm>
#include <cmath>
#include <ctime>
#include <random>

using json = nlohmann::json;
using namespace ServerUtil;

namespace {
constexpr size_t kTitle = 80, kText = 1000, kMostOpen = 3, kRanksShown = 50;
constexpr long long kStartRating = 1000, kK = 32;

std::string sv(const json& j, const char* k) {
    if (!j.contains(k)) return "";
    if (j[k].is_string()) return j[k].get<std::string>();
    if (j[k].is_number_integer()) return std::to_string(j[k].get<long long>());
    return "";
}
long long iv(const json& j, const char* k) { return j.contains(k) && j[k].is_number() ? (long long)j[k].get<double>() : 0; }
bool has(const json& arr, const std::string& id) { return arr.is_array() && std::find(arr.begin(), arr.end(), json(id)) != arr.end(); }

std::string seasonOf(long long t) {
    std::time_t tt = (std::time_t)t;
    const std::tm g = *std::gmtime(&tt);   // (copied at once: gmtime_r is missing on Windows)
    return std::to_string(g.tm_year + 1900) + "-Q" + std::to_string(g.tm_mon / 3 + 1);
}
bool seasonOk(const std::string& s) {
    return s.size() == 7 && std::isdigit((unsigned char)s[0]) && std::isdigit((unsigned char)s[1]) && std::isdigit((unsigned char)s[2]) &&
           std::isdigit((unsigned char)s[3]) && s[4] == '-' && s[5] == 'Q' && s[6] >= '1' && s[6] <= '4';
}
// How far the winner's rating moves when `a` beats `b` (worker/tournaments.js elo).
long long eloMove(long long a, long long b) {
    const double expect = 1.0 / (1.0 + std::pow(10.0, (double)(b - a) / 400.0));
    return (long long)std::llround(kK * (1.0 - expect));
}
} // namespace

void GbServer::saveTournaments() { writeFile(m_opts.data / "tournaments.json", m_tourneys.dump(1)); }
void GbServer::loadTournaments() {
    std::string s;
    if (readFile(m_opts.data / "tournaments.json", s)) {
        json j = json::parse(s, nullptr, false);
        if (j.is_object()) m_tourneys = j;
    }
    for (const char* k : {"tournaments", "ranked"}) if (!m_tourneys.contains(k) || !m_tourneys[k].is_object()) m_tourneys[k] = json::object();
}

json GbServer::tourneyJson(const json& x, const User* me, bool full) const {
    auto person = [&](const std::string& id) {
        auto u = m_users.find(id);
        if (u == m_users.end()) return json{{"id", id}, {"name", "?"}, {"userId", 0}, {"verified", false}};
        return json{{"id", id}, {"name", u->second.username.empty() ? u->second.name : u->second.username}, {"userId", u->second.userId}, {"verified", isVerified(u->second)}};
    };
    auto a = m_assets.find(sv(x, "game"));
    const json game = a == m_assets.end() ? json{{"id", sv(x, "game")}, {"name", "(gone)"}, {"thumb", 0}, {"icon", 0}, {"creator", ""}}
                                          : json{{"id", a->second.id}, {"name", a->second.name}, {"thumb", a->second.thumb}, {"icon", a->second.icon}, {"creator", a->second.creator}};
    const json& players = x["players"];
    json out = {{"id", sv(x, "id")}, {"title", sv(x, "title")}, {"game", game}, {"host", person(sv(x, "host"))}, {"size", iv(x, "size")},
                {"start", iv(x, "start")}, {"state", sv(x, "state")}, {"players", players.size()}, {"at", iv(x, "at")}, {"season", sv(x, "season")},
                {"champ", sv(x, "champ").empty() ? json(nullptr) : person(sv(x, "champ"))}};
    if (!full) return out;
    const bool signed_ = me && me->userId != 0;
    out["text"] = sv(x, "text");
    out["canRun"] = signed_ && (sv(x, "host") == me->id || isStaff(*me));
    out["joined"] = signed_ && has(players, me->id);
    json list = json::array();
    for (const json& p : players) if (p.is_string()) list.push_back(person(p.get<std::string>()));
    out["list"] = list;
    json rounds = json::array();
    for (const json& r : x["rounds"]) {
        json row = json::array();
        for (const json& m : r)
            row.push_back({{"a", sv(m, "a").empty() ? json(nullptr) : person(sv(m, "a"))}, {"b", sv(m, "b").empty() ? json(nullptr) : person(sv(m, "b"))}, {"win", sv(m, "win")}});
        rounds.push_back(row);
    }
    out["rounds"] = rounds;
    return out;
}

// The rating change for one match (undo >= 0: take back a change of that size instead; -1 = a new result). Returns the move.
long long GbServer::rankMatch(const json& x, const std::string& win, const std::string& lose, long long undo) {
    json& board = m_tourneys["ranked"][sv(x, "game") + "|" + sv(x, "season")];
    if (!board.is_object()) board = json::object();
    for (const std::string& id : {win, lose})
        if (!board.contains(id)) board[id] = {{"r", kStartRating}, {"w", 0}, {"l", 0}};
    json& a = board[win];
    json& b = board[lose];
    long long move;
    if (undo >= 0) {
        move = undo;
        a["r"] = iv(a, "r") - move; b["r"] = iv(b, "r") + move;
        a["w"] = std::max(0LL, iv(a, "w") - 1); b["l"] = std::max(0LL, iv(b, "l") - 1);
    } else {
        move = eloMove(iv(a, "r"), iv(b, "r"));
        a["r"] = iv(a, "r") + move; b["r"] = iv(b, "r") - move;
        a["w"] = iv(a, "w") + 1; b["l"] = iv(b, "l") + 1;
    }
    return move;
}

void GbServer::tourneyAdvance(json& x, long long t) {
    for (;;) {
        json& last = x["rounds"].back();
        for (const json& m : last) if (sv(m, "win").empty()) return;
        if (last.size() == 1) {
            x["state"] = "done";
            x["champ"] = sv(last[0], "win");
            x["ended"] = t;
            const std::string title = sv(x, "title").substr(0, 60);
            for (const json& p : x["players"]) {
                if (!p.is_string()) continue;
                const std::string id = p.get<std::string>();
                notify(findUser(id), "tournament", id == sv(x, "champ") ? "You won \"" + title + "\"! Congratulations, champion!"
                                                                         : "\"" + title + "\" is over. See who won.", sv(x, "id"));
            }
            return;
        }
        json next = json::array();
        for (size_t i = 0; i + 1 < last.size(); i += 2) next.push_back({{"a", sv(last[i], "win")}, {"b", sv(last[i + 1], "win")}, {"win", ""}});
        x["rounds"].push_back(next);
    }
}

json GbServer::tourneyOp(const std::string& name, User* me, const json& args) {
    const long long t = Online::unixNow();
    json& all = m_tourneys["tournaments"];
    if (name == "tourney.list") {
        const std::string game = sv(args, "game");
        const bool done = sv(args, "when") == "done";
        std::vector<const json*> list;
        for (const auto& [id, x] : all.items()) {
            const std::string st = sv(x, "state");
            if (!game.empty() && sv(x, "game") != game) continue;
            if (done ? st == "done" : (st == "signup" || st == "running")) list.push_back(&x);
        }
        std::sort(list.begin(), list.end(), [&](const json* a, const json* b) { return done ? iv(*a, "ended") > iv(*b, "ended") : iv(*a, "start") < iv(*b, "start"); });
        json out = json::array();
        for (const json* x : list) { if (out.size() >= 100) break; out.push_back(tourneyJson(*x, me, false)); }
        json r = okay(); r["tournaments"] = out; return r;
    }
    if (name == "tourney.ranks") {
        const std::string game = sv(args, "game");
        const std::string season = seasonOk(sv(args, "season")) ? sv(args, "season") : seasonOf(t);
        std::vector<std::string> seasons;
        for (const auto& [k, v] : m_tourneys["ranked"].items()) if (k.rfind(game + "|", 0) == 0) seasons.push_back(k.substr(game.size() + 1));
        if (std::find(seasons.begin(), seasons.end(), seasonOf(t)) == seasons.end()) seasons.push_back(seasonOf(t));
        std::sort(seasons.rbegin(), seasons.rend());
        std::vector<std::pair<std::string, json>> rows;
        const std::string key = game + "|" + season;
        if (m_tourneys["ranked"].contains(key))
            for (const auto& [id, v] : m_tourneys["ranked"][key].items()) {
                auto u = m_users.find(id);
                if (u != m_users.end() && !u->second.banned) rows.push_back({id, v});
            }
        std::stable_sort(rows.begin(), rows.end(), [](const auto& a, const auto& b) {
            return iv(a.second, "r") != iv(b.second, "r") ? iv(a.second, "r") > iv(b.second, "r") : iv(a.second, "w") > iv(b.second, "w");
        });
        json list = json::array();
        long long place = 0;
        for (const auto& [id, v] : rows) {
            if (list.size() >= kRanksShown) break;
            const User& u = m_users.at(id);
            list.push_back({{"place", ++place}, {"user", {{"id", id}, {"name", u.username.empty() ? u.name : u.username}, {"userId", u.userId}, {"verified", isVerified(u)}}},
                            {"rating", iv(v, "r")}, {"wins", iv(v, "w")}, {"losses", iv(v, "l")}});
        }
        auto a = m_assets.find(game);
        json r = okay();
        r["season"] = season; r["seasons"] = seasons; r["list"] = list;
        r["game"] = a == m_assets.end() ? json{{"id", game}, {"name", "(gone)"}} : json{{"id", game}, {"name", a->second.name}, {"thumb", a->second.thumb}, {"icon", a->second.icon}};
        return r;
    }
    if (name == "tourney.make") {
        if (!me || me->userId == 0) return fail("Sign up to run a tournament.");
        if (me->banned) return fail("Banned accounts can't run tournaments.");
        const bool staff = isStaff(*me);
        auto a = m_assets.find(sv(args, "game"));
        if (a == m_assets.end() || a->second.kind != "game") return fail("Pick a game for the tournament.");
        if (a->second.creator != me->id && !staff) return fail("Only the game's maker (or staff) can run a tournament for it.");
        if (!a->second.meta.value("review", std::string()).empty() || a->second.meta.value("access", std::string("public")) != "public")
            return fail("The game has to be public, so everyone can play.");
        const std::string title = say(sv(args, "title"), kTitle);
        if (title.empty()) return fail("Give the tournament a name.");
        const long long size = iv(args, "size");
        if (size != 4 && size != 8 && size != 16 && size != 32) return fail("Pick how many players: 4, 8, 16 or 32.");
        const long long start = iv(args, "start");
        if (start < t - 3600 || start > t + 60 * 86400) return fail("Pick a start time in the next 60 days.");
        size_t open = 0;
        for (const auto& [id, x] : all.items()) if (sv(x, "host") == me->id && (sv(x, "state") == "signup" || sv(x, "state") == "running")) ++open;
        if (!staff && open >= kMostOpen) return fail("You can run " + std::to_string(kMostOpen) + " tournaments at once. Finish one first.");
        const std::string nid = "t" + Account::randomHex(6);
        all[nid] = {{"id", nid}, {"title", title}, {"text", say(sv(args, "text"), kText, true)}, {"game", a->second.id}, {"host", me->id},
                    {"size", size}, {"start", start}, {"state", "signup"}, {"players", json::array()}, {"rounds", json::array()},
                    {"champ", ""}, {"at", t}, {"season", seasonOf(t)}};
        saveTournaments();
        json r = okay(); r["tournament"] = tourneyJson(all[nid], me, true); return r;
    }
    const std::string id = sv(args, "id");
    if (id.empty() || !all.contains(id)) return fail("That tournament doesn't exist (any more).");
    json& x = all[id];
    auto answer = [&]() { json r = okay(); r["tournament"] = tourneyJson(x, me, true); return r; };
    if (name == "tourney.get") return answer();
    if (!me || me->userId == 0) return fail("Sign up to play in tournaments.");
    const std::string st = sv(x, "state");
    json& players = x["players"];
    auto tell = [&](const std::string& text) {
        for (const json& p : players) if (p.is_string() && p.get<std::string>() != me->id) notify(findUser(p.get<std::string>()), "tournament", text, id);
    };
    if (name == "tourney.join") {
        if (me->banned) return fail("Banned accounts can't join tournaments.");
        if (st != "signup") return fail("Sign-ups for this tournament are closed.");
        if (has(players, me->id)) return answer();
        if ((long long)players.size() >= iv(x, "size")) return fail("This tournament is full.");
        User* host = findUser(sv(x, "host"));
        if (host && host->id != me->id && blocks(*me, *host)) return fail("You can't join this tournament.");
        players.push_back(me->id);
        saveTournaments();
        return answer();
    }
    if (name == "tourney.leave") {
        if (st != "signup") return fail("You can only leave before it starts.");
        json kept = json::array();
        for (const json& p : players) if (p != me->id) kept.push_back(p);
        players = kept;
        saveTournaments();
        return answer();
    }
    if (sv(x, "host") != me->id && !isStaff(*me)) return fail("Only the host (or staff) can do that.");
    const std::string title = sv(x, "title").substr(0, 60);
    if (name == "tourney.begin") {
        if (st != "signup") return fail("This tournament already started.");
        if (players.size() < 2) return fail("You need at least 2 players to start.");
        std::vector<std::string> seats;
        for (const json& p : players) if (p.is_string()) seats.push_back(p.get<std::string>());
        std::random_device rd;
        std::shuffle(seats.begin(), seats.end(), std::mt19937(rd()));
        size_t n = 2;
        while (n < seats.size()) n *= 2;
        const size_t byes = n - seats.size();
        json round = json::array();
        size_t i = 0;
        for (size_t m = 0; m < n / 2; ++m) {
            if (m < byes) { round.push_back({{"a", seats[i]}, {"b", ""}, {"win", seats[i]}}); ++i; }
            else { round.push_back({{"a", seats[i]}, {"b", seats[i + 1]}, {"win", ""}}); i += 2; }
        }
        x["rounds"] = json::array({round});
        x["state"] = "running";
        x["started"] = t;
        tourneyAdvance(x, t);
        saveTournaments();
        tell("\"" + title + "\" has started! See who you play first.");
        return answer();
    }
    if (name == "tourney.cancel") {
        if (st == "done" || st == "cancelled") return fail("This tournament is already over.");
        x["state"] = "cancelled";
        x["ended"] = t;
        saveTournaments();
        tell("\"" + title + "\" was called off by the host.");
        return answer();
    }
    if (name == "tourney.report") {
        if (st != "running") return fail("This tournament isn't running.");
        const long long ri = iv(args, "round"), mi = iv(args, "match");
        json& rounds = x["rounds"];
        if (ri < 0 || mi < 0 || ri >= (long long)rounds.size() || mi >= (long long)rounds[ri].size()) return fail("That match doesn't exist.");
        json& m = rounds[ri][mi];
        if (sv(m, "a").empty() || sv(m, "b").empty()) return fail("That match doesn't exist.");
        const std::string win = sv(args, "win");
        if (win != sv(m, "a") && win != sv(m, "b")) return fail("The winner has to be one of the two players.");
        if (!sv(m, "win").empty()) {
            json* after = ri + 1 < (long long)rounds.size() ? &rounds[ri + 1][mi / 2] : nullptr;
            if (after && !sv(*after, "win").empty() && !sv(*after, "b").empty()) return fail("The next round already played, so this result is final.");
            if (sv(m, "win") == win) return answer();
            const std::string old = sv(m, "win");
            rankMatch(x, old, old == sv(m, "a") ? sv(m, "b") : sv(m, "a"), iv(m, "mv"));
            if (after) (*after)[mi % 2 == 0 ? "a" : "b"] = win;
        }
        m["win"] = win;
        m["mv"] = rankMatch(x, win, win == sv(m, "a") ? sv(m, "b") : sv(m, "a"), -1);
        tourneyAdvance(x, t);
        saveTournaments();
        return answer();
    }
    return fail("Unknown request.");
}
