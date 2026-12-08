// Creator earnings (Create > Earnings): how many Bolts each thing you made earned you, and the fee
// Guts&Bolts kept. worker/earnings.js has the same rules (and the notes on why):
//   - a sale at price P gives the seller P * kCreatorSharePercent / 100 (rounded down); the rest is the fee
//   - each asset keeps a lifetime total in earned = {bolts, fee}; days get a "fee" next to "bolts"
//   - passes and products add to their game too; the totals count them once
//   - older things start from their kept days, working the fee out from the share (estimated)
//   - upload fees come from your Bolts history (ref "upload:<id>")
//   creator.earnings {}
#include "Server.h"
#include "ServerUtil.h"
#include "../online/Protocol.h"

#include <algorithm>
#include <map>
#include <set>

using json = nlohmann::json;
using namespace ServerUtil;

namespace {
constexpr long long kShare = Online::kCreatorSharePercent;

struct Fee { long long fee = 0; bool estimated = false; };
// The fee on a day: counted since fees were, else worked out from the share.
Fee dayFee(const json& d) {
    if (!d.is_object()) return {};
    if (d.contains("fee") && d["fee"].is_number()) return {d["fee"].get<long long>(), false};
    const long long bolts = d.value("bolts", 0LL);
    if (bolts <= 0) return {};
    return {(bolts * (100 - kShare) + kShare - 1) / kShare, true};   // (rounded up, like Math.ceil)
}
struct Life { long long bolts = 0, fee = 0; bool estimated = false; };
Life lifetimeOf(const json& earned, const json& days) {
    if (earned.is_object() && earned.contains("bolts") && earned["bolts"].is_number())
        return {earned.value("bolts", 0LL), earned.value("fee", 0LL), earned.value("estimated", false)};
    Life l;
    for (const auto& [k, d] : days.items()) {
        if (!d.is_object()) continue;
        l.bolts += d.value("bolts", 0LL);
        const Fee f = dayFee(d);
        l.fee += f.fee;
        l.estimated = l.estimated || f.estimated;
    }
    return l;
}
bool inGame(const std::string& kind) { return kind == "gamepass" || kind == "devproduct"; }
}

void GbServer::recordEarning(Asset& a, long long share, long long fee) {
    const Life l = lifetimeOf(a.earned, a.days);   // (starts older things from their kept days)
    a.earned = {{"bolts", l.bolts + share}, {"fee", l.fee + fee}};
    if (l.estimated) a.earned["estimated"] = true;
    if (inGame(a.kind)) {
        auto g = findAsset(a.meta.value("game", std::string()));
        if (g != m_assets.end() && &g->second != &a) recordEarning(g->second, share, fee);
    }
}

json GbServer::earningsOp(User& me) {
    if (me.userId == 0) return fail("Sign up to see what you've earned.");
    const long long now = Online::unixNow();
    json days = json::array();
    for (int i = 29; i >= 0; i--) days.push_back(Online::utcDay(now - i * 86400LL));
    std::map<std::string, long long> uploadFee;
    for (const Entry& e : me.ledger)
        if (e.ref.rfind("upload:", 0) == 0 && e.amount < 0) uploadFee[e.ref.substr(7)] -= e.amount;
    std::set<std::string> mine;
    for (const auto& [id, a] : m_assets) if (a.creator == me.id) mine.insert(id);
    json items = json::array();
    for (auto& [id, a] : m_assets) {
        if (a.creator != me.id) continue;
        const Life l = lifetimeOf(a.earned, a.days);
        bool estimated = l.estimated;
        json bolts30 = json::array(), fees30Days = json::array();
        long long earned30 = 0, fees30 = 0;
        for (const auto& d : days) {
            const std::string k = d.get<std::string>();
            const json day = a.days.contains(k) ? a.days[k] : json();
            const long long b = day.is_object() ? day.value("bolts", 0LL) : 0LL;
            const Fee f = dayFee(day);
            estimated = estimated || f.estimated;
            bolts30.push_back(b); fees30Days.push_back(f.fee);
            earned30 += b; fees30 += f.fee;
        }
        const long long up = uploadFee.count(id) ? uploadFee[id] : 0;
        if (!(a.kind == "game" || a.price > 0 || a.sales > 0 || l.bolts > 0 || up > 0)) continue;
        std::string game = inGame(a.kind) ? a.meta.value("game", std::string()) : std::string();
        if (!mine.count(game)) game.clear();
        const Group* g = groupFor(a);
        items.push_back({{"id", a.id}, {"num", a.num}, {"kind", a.kind}, {"name", a.name}, {"price", a.price}, {"sales", a.sales},
                         {"earned", l.bolts}, {"fees", l.fee}, {"gross", l.bolts + l.fee}, {"earned30", earned30}, {"fees30", fees30},
                         {"bolts30", bolts30}, {"fees30Days", fees30Days}, {"uploadFee", up}, {"group", g ? g->name : std::string()},
                         {"game", game}, {"estimated", estimated}});
    }
    std::sort(items.begin(), items.end(), [](const json& x, const json& y) {
        if (x["earned"] != y["earned"]) return x["earned"].get<long long>() > y["earned"].get<long long>();
        if (x["sales"] != y["sales"]) return x["sales"].get<long long>() > y["sales"].get<long long>();
        return x["name"].get<std::string>() < y["name"].get<std::string>();
    });
    // Totals: passes and products already count on their game, so leave them out here.
    long long earned = 0, fees = 0, gross = 0, e30 = 0, f30 = 0, uploads = 0, toGroups = 0, sales = 0;
    for (const json& x : items) {
        uploads += x["uploadFee"].get<long long>();
        if (x["kind"] != "game") sales += x["sales"].get<long long>();
        if (!x["game"].get<std::string>().empty()) continue;
        earned += x["earned"].get<long long>(); fees += x["fees"].get<long long>(); gross += x["gross"].get<long long>();
        e30 += x["earned30"].get<long long>(); f30 += x["fees30"].get<long long>();
        if (!x["group"].get<std::string>().empty()) toGroups += x["earned"].get<long long>();
    }
    json r = okay();
    r["sharePercent"] = kShare;
    r["days"] = days;
    r["totals"] = {{"earned", earned}, {"fees", fees}, {"gross", gross}, {"earned30", e30}, {"fees30", f30},
                   {"uploadFees", uploads}, {"toGroups", toGroups}, {"sales", sales}};
    r["items"] = items;
    return r;
}
