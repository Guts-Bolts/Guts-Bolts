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
//   - staff can change this month's and next month's rewards: a station's Bolts (0 to
//     kRewardBoltsMax) and a free catalog item (never a Limited one), given once when collected;
//     plaques and the club tier a station needs never change (data/linerewards.json)
//   - some stations also give a profile reward (ServerCosmetics.cpp), turning over every month;
//     staff can put any one on a station or take the built-in one off ("cosmetic": an id or "none")
//   line.get {}   line.collect {lane?, station?}   admin.lineRewards {}   admin.lineRewardSave {run, lane, station, bolts, item, cosmetic?, reset?}
// Kept with the account (users.json "line"): {run, xp, main, club, plaques: [{run, kind}]}.
#include "Server.h"
#include "ServerCosmetics.h"
#include "ServerUtil.h"
#include "../online/Protocol.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <vector>

using json = nlohmann::json;
using namespace ServerUtil;

namespace {
constexpr long long kStations = 30, kStationXp = 120;
constexpr size_t kPlaquesKept = 60, kPlaquesShown = 12, kRewardRunsKept = 6;
constexpr long long kRewardBoltsMax = 1000;
const char* const kMonths[] = {"January", "February", "March", "April", "May", "June", "July", "August", "September", "October", "November", "December"};

struct Reward { long long bolts; std::string plaque; std::string need; std::string item; bool changed = false; std::string cosmetic; };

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
std::string runAfter(const std::string& run) { return runOf(runEnds(run)); }
// A station's reward with its built-in profile reward and a staff change on top (change: {bolts?, item?, cosmetic?} or null).
Reward withChange(Reward r, const json& x, const std::string& run, const std::string& lane, long long n) {
    r.cosmetic = Cosmetics::builtin(run, lane, n);
    if (!x.is_object()) return r;
    if (x.contains("cosmetic") && x["cosmetic"].is_string()) {
        const std::string c = x["cosmetic"].get<std::string>();
        if (c == "none") r.cosmetic.clear();
        else if (Cosmetics::find(c)) r.cosmetic = c;
    }
    if (x.contains("bolts") && x["bolts"].is_number_integer() && x["bolts"].get<long long>() >= 0)
        r.bolts = std::min(kRewardBoltsMax, x["bolts"].get<long long>());
    if (x.contains("item") && x["item"].is_string()) r.item = x["item"].get<std::string>();
    r.changed = true;
    return r;
}
} // namespace

void GbServer::loadLineRewards() {
    std::string text;
    if (readFile(m_opts.data / "linerewards.json", text)) {
        json all = json::parse(text, nullptr, false);
        if (all.is_object() && all.contains("runs") && all["runs"].is_object()) m_lineRewards = all;
    }
}
void GbServer::saveLineRewards() {
    json& runs = m_lineRewards["runs"];
    std::vector<std::string> keys;
    for (auto it = runs.begin(); it != runs.end(); ++it) keys.push_back(it.key());
    std::sort(keys.rbegin(), keys.rend());   // newest first; only the newest few runs are kept
    for (size_t i = kRewardRunsKept; i < keys.size(); ++i) runs.erase(keys[i]);
    writeFile(m_opts.data / "linerewards.json", m_lineRewards.dump(1));
}
// Staff's change to one station ({bolts, item?}), or null.
json GbServer::lineRewardChange(const std::string& run, const std::string& lane, long long n) const {
    const json& runs = m_lineRewards["runs"];
    if (!runs.contains(run) || !runs[run].is_object() || !runs[run].contains(lane) || !runs[run][lane].is_object()) return nullptr;
    const std::string key = std::to_string(n);
    return runs[run][lane].contains(key) ? runs[run][lane][key] : json(nullptr);
}
// A catalog item that can be a reward: {id, name, kind}, or null.
json GbServer::lineItem(const std::string& id) const {
    if (id.empty()) return nullptr;
    auto it = findAsset(id);
    if (it == m_assets.end() || it->second.limited || !Online::isCatalogItem(it->second.kind)) return nullptr;
    return {{"id", it->second.id}, {"name", it->second.name}, {"kind", it->second.kind}};
}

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
    const Reward r = withChange(main ? mainReward(n) : clubReward(n), lineRewardChange(run, lane, n), run, lane, n);
    const std::string ref = (main ? "line:" : "clubline:") + run + ":" + std::to_string(n);
    long long bolts = 0;
    std::string plaque;
    json item = nullptr, cosmetic = nullptr;
    if (r.bolts > 0 && !hasRef(u, ref)) {
        add(u, r.bolts, std::string(main ? "Assembly Line" : "Boltworks Line") + ", " + runName(run) + ", station " + std::to_string(n), ref);
        bolts = r.bolts;
    }
    // A staff-picked item: given once (never a Limited one, never twice).
    if (!r.item.empty() && !lineItem(r.item).is_null()) {
        Asset& a = findAsset(r.item)->second;
        if (!u.owned.count(a.id)) {
            u.owned.insert(a.id);
            giveBundle(u, a);
            ++a.sales;
            saveAssets();
            item = {{"id", a.id}, {"name", a.name}};
            notify(&u, "gift", "You got " + a.name + " from the Assembly Line (" + runName(run) + ", station " + std::to_string(n) + ")!", a.id);
        }
    }
    // A profile reward (ServerCosmetics.cpp): yours for good, once.
    if (!r.cosmetic.empty()) cosmetic = giveCosmetic(u, r.cosmetic, "the Assembly Line (" + runName(run) + ", station " + std::to_string(n) + ")");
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
    return {{"bolts", bolts}, {"plaque", plaque}, {"item", item}, {"cosmetic", cosmetic}};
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
        const Reward m = withChange(mainReward(n), lineRewardChange(run, "main", n), run, "main", n), c = withChange(clubReward(n), lineRewardChange(run, "club", n), run, "club", n);
        const bool here = signedIn && n <= reached;
        json mj = rewardJson(m);
        if (json it = lineItem(m.item); !it.is_null()) mj["item"] = it;
        if (json co = Cosmetics::toJson(m.cosmetic); !co.is_null()) { co["owned"] = signedIn && ownsCosmetic(*me, m.cosmetic); mj["cosmetic"] = co; }
        mj["got"] = has(ln["main"], n);
        mj["ready"] = here && !has(ln["main"], n) && !banned;
        json cj = rewardJson(c);
        if (json it = lineItem(c.item); !it.is_null()) cj["item"] = it;
        if (json co = Cosmetics::toJson(c.cosmetic); !co.is_null()) { co["owned"] = signedIn && ownsCosmetic(*me, c.cosmetic); cj["cosmetic"] = co; }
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
    if (name == "line.get") { json r = okay(); r["line"] = lineJson(&me); r["canEdit"] = me.userId > 0 && isStaff(me); return r; }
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
    json plaques = json::array(), items = json::array(), cosmetics = json::array();
    const std::vector<std::string> lanes = lane.empty() ? std::vector<std::string>{"main", "club"} : std::vector<std::string>{lane};
    for (const std::string& l : lanes) {
        for (long long n = one ? one : 1; n <= (one ? one : reached); ++n) {
            if (has(me.line[l], n)) continue;
            if (l == "club" && !clubAtLeast(tier, clubReward(n).need)) continue;
            const json g = lineGive(me, run, l, n);
            bolts += g["bolts"].get<long long>();
            if (!g["plaque"].get<std::string>().empty()) plaques.push_back(g["plaque"]);
            if (!g["item"].is_null()) items.push_back(g["item"]);
            if (!g["cosmetic"].is_null()) cosmetics.push_back(g["cosmetic"]);
        }
    }
    if (!bolts && plaques.empty() && items.empty() && cosmetics.empty() && !one)
        return fail(reached ? "Nothing new to collect right now." : "Reach station 1 first: earn " + std::to_string(kStationXp) + " XP by playing and making things.");
    json r = okay();
    r["line"] = lineJson(&me); r["got"] = bolts; r["plaques"] = plaques; r["items"] = items; r["cosmetics"] = cosmetics; r["me"] = meJson(me);
    return r;
}

// Staff: see and change this month's and next month's rewards (worker/assembly-line.js lineAdmin).
json GbServer::lineAdmin(const std::string& name, const User& me, const json& args) {
    if (!isStaff(me)) return fail("Only staff can do that.");
    const std::string thisRun = runOf(Online::unixNow()), nextRun = runAfter(thisRun);
    auto view = [&](const std::string& run) {
        json list = json::array();
        for (long long n = 1; n <= kStations; ++n) {
            json st = {{"n", n}};
            for (const std::string lane : {"main", "club"}) {
                const Reward base = lane == "main" ? mainReward(n) : clubReward(n);
                const Reward r = withChange(base, lineRewardChange(run, lane, n), run, lane, n);
                json x = {{"bolts", r.bolts}, {"normal", base.bolts}, {"changed", r.changed}};
                if (!r.plaque.empty()) x["plaque"] = r.plaque;
                if (!r.need.empty()) { x["need"] = r.need; x["needName"] = clubName(r.need); }
                if (!r.item.empty()) {
                    json it = lineItem(r.item);
                    x["item"] = it.is_null() ? json{{"id", r.item}, {"name", "An item that can't be given any more"}, {"gone", true}} : it;
                }
                // The profile reward it gives, the built-in one, and what staff picked ("" built-in, "none", or an id).
                const json ch = lineRewardChange(run, lane, n);
                const std::string pick = ch.is_object() && ch.contains("cosmetic") && ch["cosmetic"].is_string() ? ch["cosmetic"].get<std::string>() : std::string();
                x["cosmetic"] = Cosmetics::toJson(r.cosmetic);
                x["normalCosmetic"] = Cosmetics::toJson(Cosmetics::builtin(run, lane, n));
                x["cosmeticPick"] = pick == "none" || Cosmetics::find(pick) ? pick : std::string();
                st[lane] = x;
            }
            list.push_back(st);
        }
        return json{{"run", run}, {"name", runName(run)}, {"now", run == thisRun}, {"list", list}};
    };
    auto both = [&]() {
        json r = okay(); r["runs"] = json::array({view(thisRun), view(nextRun)}); r["boltsMax"] = kRewardBoltsMax; r["cosmetics"] = Cosmetics::all(); return r;
    };
    if (name == "admin.lineRewards") return both();
    if (name != "admin.lineRewardSave") return fail("Unknown request.");
    const std::string run = args.contains("run") && args["run"].is_string() ? args["run"].get<std::string>() : std::string();
    if (run != thisRun && run != nextRun) return fail("You can only change this month's run or next month's.");
    const std::string lane = args.contains("lane") && args["lane"].is_string() ? args["lane"].get<std::string>() : std::string();
    if (lane != "main" && lane != "club") return fail("Pick the main line or the Boltworks Line.");
    const long long n = args.contains("station") && args["station"].is_number_integer() ? args["station"].get<long long>() : 0;
    if (n < 1 || n > kStations) return fail("There are " + std::to_string(kStations) + " stations.");
    json& runs = m_lineRewards["runs"];
    const std::string key = std::to_string(n);
    const std::string where = "station " + key + " on the " + (lane == "main" ? "Main Line" : "Boltworks Line") + " (" + runName(run) + ")";
    if (args.contains("reset") && args["reset"].is_boolean() && args["reset"].get<bool>()) {
        if (runs.contains(run) && runs[run].is_object() && runs[run].contains(lane) && runs[run][lane].is_object()) runs[run][lane].erase(key);
        staffDid(me, "line", "Put back the normal reward for " + where);
    } else {
        if (!args.contains("bolts") || !args["bolts"].is_number_integer() || args["bolts"].get<long long>() < 0 || args["bolts"].get<long long>() > kRewardBoltsMax)
            return fail("Bolts must be a whole number from 0 to " + std::to_string(kRewardBoltsMax) + ".");
        const long long bolts = args["bolts"].get<long long>();
        std::string id = args.contains("item") && args["item"].is_string() ? args["item"].get<std::string>() : std::string();
        while (!id.empty() && std::isspace((unsigned char)id.front())) id.erase(id.begin());
        while (!id.empty() && std::isspace((unsigned char)id.back())) id.pop_back();
        if (id.size() > 80) id.resize(80);
        const json item = lineItem(id);
        if (!id.empty() && item.is_null()) {
            auto it = findAsset(id);
            return fail(it != m_assets.end() && it->second.limited ? "Limited items can't be rewards (they're numbered copies people trade)."
                                                                    : "The item must be in the catalog (a hat, shirt, gear and so on). Leave it empty for none.");
        }
        std::string pick = args.contains("cosmetic") && args["cosmetic"].is_string() ? args["cosmetic"].get<std::string>() : std::string();
        while (!pick.empty() && std::isspace((unsigned char)pick.front())) pick.erase(pick.begin());
        while (!pick.empty() && std::isspace((unsigned char)pick.back())) pick.pop_back();
        if (!pick.empty() && pick != "none" && !Cosmetics::find(pick)) return fail("Pick a profile reward from the list.");
        const Cosmetics::Info* cos = Cosmetics::find(pick == "none" ? std::string() : pick.empty() ? Cosmetics::builtin(run, lane, n) : pick);
        if (!bolts && item.is_null() && !cos) return fail("Give the station some Bolts, an item or a profile reward.");
        if (!runs.contains(run) || !runs[run].is_object()) runs[run] = json::object();
        if (!runs[run].contains(lane) || !runs[run][lane].is_object()) runs[run][lane] = json::object();
        json change = {{"bolts", bolts}};
        if (!item.is_null()) change["item"] = item["id"];
        if (!pick.empty()) change["cosmetic"] = pick;
        runs[run][lane][key] = change;
        staffDid(me, "line", "Set " + where + " to " + std::to_string(bolts) + " Bolts" + (item.is_null() ? std::string() : " and \"" + item["name"].get<std::string>() + "\"") +
                                 (cos ? std::string(" and the ") + cos->name + " profile reward" : std::string()));
    }
    saveLineRewards();
    return both();
}
