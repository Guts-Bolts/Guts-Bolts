// The Assembly Line: a monthly rewards track. worker/assembly-line.js has the same rules (and the
// notes on why):
//   - every kStationXp XP you get from giveXp (ServerLevels.cpp) this month is one station, up to
//     kStations; playtime (bolts.play) only counts while sessionOf() sees you in a live game
//   - the Main Line (free): Bolts, and a plaque at stations 10, 20 and 30 (bronze, silver, gold)
//   - the Boltworks Line: Boltworks Club for most stations, Turbo for every 5th, Overclocked for
//     every 10th (and the Overclocked plaque at 30). The tier is read with clubOf when you collect.
//   - a run is one calendar month (UTC); a new month collects the last run's Main Line rewards
//     you reached but didn't collect, then starts over
//   - each reward has its own ledger ref (line:<run>:<n>, clubline:<run>:<n>), so it is paid once;
//     line: Bolts are free Bolts that Farm Guard can hold (ServerFarm.cpp)
//   line.get {}   line.collect {lane?, station?}
// Kept with the account (users.json "line"): {run, xp, main, club, plaques: [{run, kind}]}.
#include "Server.h"
#include "ServerUtil.h"
#include "../online/Protocol.h"

#include <algorithm>
#include <cstdlib>

using json = nlohmann::json;
using namespace ServerUtil;

namespace {
constexpr long long kStations = 30, kStationXp = 120;
constexpr size_t kPlaquesKept = 60, kPlaquesShown = 12;
const char* const kMonths[] = {"January", "February", "March", "April", "May", "June", "July", "August", "September", "October", "November", "December"};

struct Reward { long long bolts; std::string plaque; std::string need; };

std::string runOf(long long t) { return Online::utcDay(t).substr(0, 7); }
bool runOk(const std::string& run) {
    return run.size() == 7 && run[4] == '-' && std::all_of(run.begin(), run.begin() + 4, ::isdigit) && ::isdigit(run[5]) && ::isdigit(run[6]);
}
// Days since 1970-01-01 for a date (Howard Hinnant's days_from_civil).
long long daysFrom(long long y, long long m, long long d) {
    y -= m <= 2;
    const long long era = (y >= 0 ? y : y - 399) / 400, yoe = y - era * 400;
    const long long doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1, doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + doe - 719468;
}
// The first second of the month after the run (UTC).
long long runEnds(const std::string& run) {
    const long long y = std::atoll(run.substr(0, 4).c_str()), m = std::atoll(run.substr(5, 2).c_str());
    return daysFrom(m == 12 ? y + 1 : y, m == 12 ? 1 : m + 1, 1) * 86400;
}
std::string runName(const std::string& run) {
    const long long m = std::atoll(run.substr(5, 2).c_str());
    return std::string(m >= 1 && m <= 12 ? kMonths[m - 1] : "?") + " " + run.substr(0, 4) + " Run";
}
long long stationOf(long long xp) { return std::min(kStations, std::max(0LL, xp) / kStationXp); }
Reward mainReward(long long n) {
    return {n == kStations ? 100 : n % 5 == 0 ? 30 : 10, n == 10 ? "bronze" : n == 20 ? "silver" : n == kStations ? "gold" : "", ""};
}
Reward clubReward(long long n) {
    if (n % 10 == 0) return {150, n == kStations ? "overclocked" : "", "obc"};
    if (n % 5 == 0) return {60, "", "tbc"};
    return {15, "", "bwc"};
}
int clubRank(const std::string& t) { return t == "obc" ? 3 : t == "tbc" ? 2 : t == "bwc" ? 1 : 0; }
bool clubAtLeast(const std::string& have, const std::string& need) { return clubRank(have) >= clubRank(need) && clubRank(need) > 0; }
std::string clubName(const std::string& t) {
    return t == "obc" ? "Overclocked Boltworks Club" : t == "tbc" ? "Turbo Boltworks Club" : t == "bwc" ? "Boltworks Club" : "";
}
bool has(const json& list, long long n) {
    if (!list.is_array()) return false;
    for (const json& v : list) if (v.is_number_integer() && v.get<long long>() == n) return true;
    return false;
}
json rewardJson(const Reward& r) {
    json j = {{"bolts", r.bolts}};
    if (!r.plaque.empty()) j["plaque"] = r.plaque;
    return j;
}
} // namespace

json& GbServer::lineOf(User& u, long long t) {
    if (!u.line.is_object()) u.line = json::object();
    json& ln = u.line;
    const std::string run = runOf(t);
    if (!ln.contains("plaques") || !ln["plaques"].is_array()) ln["plaques"] = json::array();
    if (!ln.contains("run") || !ln["run"].is_string() || ln["run"].get<std::string>() != run) {
        if (ln.contains("run") && ln["run"].is_string() && runOk(ln["run"].get<std::string>()) && u.userId > 0 && !u.banned) lineSettle(u);
        ln["run"] = run; ln["xp"] = 0; ln["main"] = json::array(); ln["club"] = json::array();
        saveUsers();
    }
    if (!ln.contains("xp") || !ln["xp"].is_number_integer() || ln["xp"].get<long long>() < 0) ln["xp"] = 0;
    if (!ln.contains("main") || !ln["main"].is_array()) ln["main"] = json::array();
    if (!ln.contains("club") || !ln["club"].is_array()) ln["club"] = json::array();
    return ln;
}

// The end of a run: Main Line rewards they reached but didn't collect.
void GbServer::lineSettle(User& u) {
    json& ln = u.line;
    const long long xp = ln.contains("xp") && ln["xp"].is_number_integer() ? ln["xp"].get<long long>() : 0;
    const std::string run = ln["run"].get<std::string>();
    const json got = ln.contains("main") ? ln["main"] : json::array();
    for (long long n = 1; n <= stationOf(xp); ++n)
        if (!has(got, n)) lineGive(u, run, "main", n);
}

// Pay one station's reward, once: the ledger ref and the plaque list both say if it was paid.
// Returns {bolts, plaque}.
json GbServer::lineGive(User& u, const std::string& run, const std::string& lane, long long n) {
    const bool main = lane == "main";
    const Reward r = main ? mainReward(n) : clubReward(n);
    const std::string ref = (main ? "line:" : "clubline:") + run + ":" + std::to_string(n);
    long long bolts = 0;
    std::string plaque;
    if (!hasRef(u, ref)) {
        add(u, r.bolts, std::string(main ? "Assembly Line" : "Boltworks Line") + ", " + runName(run) + ", station " + std::to_string(n), ref);
        bolts = r.bolts;
    }
    json& ln = u.line;
    if (!ln.contains("plaques") || !ln["plaques"].is_array()) ln["plaques"] = json::array();
    if (!r.plaque.empty()) {
        bool seen = false;
        for (const json& p : ln["plaques"])
            if (p.is_object() && p.value("run", std::string()) == run && p.value("kind", std::string()) == r.plaque) seen = true;
        if (!seen) {
            json& ps = ln["plaques"];
            ps.insert(ps.begin(), json{{"run", run}, {"kind", r.plaque}});
            if (ps.size() > kPlaquesKept) ps.erase(ps.begin() + kPlaquesKept, ps.end());
            plaque = r.plaque;
        }
    }
    if (ln.contains("run") && ln["run"] == run) {
        json& list = ln[lane];
        if (!list.is_array()) list = json::array();
        if (!has(list, n)) list.push_back(n);
    }
    saveUsers();
    return {{"bolts", bolts}, {"plaque", plaque}};
}

// Line XP: whatever XP giveXp gives (after its own caps). Playtime only in a live game.
long long GbServer::lineEarn(User& u, long long amount, const std::string& why) {
    if (u.userId == 0 || u.banned || amount <= 0) return 0;
    if (why == "bolts.play" && !sessionOf(u.id)) return 0;
    json& ln = lineOf(u, Online::unixNow());
    const long long before = stationOf(ln["xp"].get<long long>());
    ln["xp"] = ln["xp"].get<long long>() + amount;
    const long long after = stationOf(ln["xp"].get<long long>());
    if (after > before && (before == 0 || after / 5 > before / 5))   // station 1, 5, 10...
        notify(&u, "line", "You reached station " + std::to_string(after) + " on the Assembly Line. Collect your rewards!", "line", false);
    saveUsers();
    return amount;
}

json GbServer::lineJson(User* me) {
    const long long t = Online::unixNow();
    const bool signedIn = me && me->userId > 0;
    json guest = {{"run", runOf(t)}, {"xp", 0}, {"main", json::array()}, {"club", json::array()}, {"plaques", json::array()}};
    const json& ln = signedIn ? lineOf(*me, t) : guest;
    const std::string tier = signedIn ? clubOf(*me) : std::string();
    const std::string run = ln["run"].get<std::string>();
    const long long xp = ln["xp"].get<long long>(), reached = stationOf(xp);
    const bool banned = signedIn && me->banned;
    json list = json::array();
    long long ready = 0;
    for (long long n = 1; n <= kStations; ++n) {
        const Reward m = mainReward(n), c = clubReward(n);
        const bool here = signedIn && n <= reached;
        json mj = rewardJson(m);
        mj["got"] = has(ln["main"], n);
        mj["ready"] = here && !has(ln["main"], n) && !banned;
        json cj = rewardJson(c);
        cj["need"] = c.need; cj["needName"] = clubName(c.need); cj["member"] = clubAtLeast(tier, c.need);
        cj["got"] = has(ln["club"], n);
        cj["ready"] = here && !has(ln["club"], n) && !banned && clubAtLeast(tier, c.need);
        ready += (mj["ready"].get<bool>() ? 1 : 0) + (cj["ready"].get<bool>() ? 1 : 0);
        list.push_back({{"n", n}, {"xp", n * kStationXp}, {"reached", here}, {"main", mj}, {"club", cj}});
    }
    json plaques = json::array();
    for (const json& p : ln["plaques"]) { if (plaques.size() >= kPlaquesShown) break; plaques.push_back(p); }
    return {{"run", run}, {"name", runName(run)}, {"ends", runEnds(run)}, {"xp", xp}, {"station", reached}, {"stations", kStations},
            {"stationXp", kStationXp}, {"next", reached >= kStations ? 0 : (reached + 1) * kStationXp}, {"club", tier}, {"clubName", clubName(tier)},
            {"ready", ready}, {"plaques", plaques}, {"signedIn", signedIn}, {"list", list}};
}

// The plaques someone has earned, for their profile (null: none).
json GbServer::linePlaques(const User& u) const {
    if (!u.line.is_object() || !u.line.contains("plaques") || !u.line["plaques"].is_array() || u.line["plaques"].empty()) return nullptr;
    json out = json::array();
    for (const json& p : u.line["plaques"]) {
        if (out.size() >= kPlaquesShown) break;
        if (!p.is_object()) continue;
        const std::string run = p.value("run", std::string());
        out.push_back({{"run", run}, {"kind", p.value("kind", std::string())}, {"name", runOk(run) ? runName(run) : std::string()}});
    }
    return out;
}

json GbServer::lineOp(const std::string& name, User& me, const json& args) {
    if (name == "line.get") { json r = okay(); r["line"] = lineJson(&me); return r; }
    if (name != "line.collect") return fail("Unknown request.");
    if (me.userId == 0) return fail("Sign up first.");
    if (me.banned) return fail("Banned accounts can't collect rewards.");
    json& ln = lineOf(me, Online::unixNow());
    const long long reached = stationOf(ln["xp"].get<long long>());
    const std::string tier = clubOf(me);
    const std::string lane = args.contains("lane") && args["lane"].is_string() ? args["lane"].get<std::string>() : std::string();
    const bool gaveStation = args.contains("station");
    const long long one = gaveStation && args["station"].is_number_integer() ? args["station"].get<long long>() : 0;
    if (!lane.empty() && lane != "main" && lane != "club") return fail("Pick the main line or the Boltworks Line.");
    if (gaveStation && (one < 1 || one > kStations)) return fail("There are " + std::to_string(kStations) + " stations.");
    if (one && lane.empty()) return fail("Say which line the station is on.");
    if (one && one > reached) return fail("You haven't reached station " + std::to_string(one) + " yet. Keep going!");
    if (one && lane == "club") {
        const std::string need = clubReward(one).need;
        if (!clubAtLeast(tier, need))
            return fail("Station " + std::to_string(one) + " on the Boltworks Line is for " + clubName(need) + (need == "obc" ? "" : " or higher") + " members. Join on the Bolts page!");
    }
    if (one && has(ln[lane], one)) return fail("You already collected that.");
    const std::string run = ln["run"].get<std::string>();
    long long bolts = 0;
    json plaques = json::array();
    const std::vector<std::string> lanes = lane.empty() ? std::vector<std::string>{"main", "club"} : std::vector<std::string>{lane};
    for (const std::string& l : lanes) {
        for (long long n = one ? one : 1; n <= (one ? one : reached); ++n) {
            if (has(me.line[l], n)) continue;
            if (l == "club" && !clubAtLeast(tier, clubReward(n).need)) continue;
            const json g = lineGive(me, run, l, n);
            bolts += g["bolts"].get<long long>();
            if (!g["plaque"].get<std::string>().empty()) plaques.push_back(g["plaque"]);
        }
    }
    if (!bolts && plaques.empty() && !one)
        return fail(reached ? "Nothing new to collect right now." : "Reach station 1 first: earn " + std::to_string(kStationXp) + " XP by playing and making things.");
    json r = okay();
    r["line"] = lineJson(&me); r["got"] = bolts; r["plaques"] = plaques; r["me"] = meJson(me);
    return r;
}
