// Creator dashboard extras (Create > Stats): page views and favourites over time.
// worker/creator-dashboard.js has the same rules (and the notes on why):
//   - a game's, catalog item's or Library page asks asset.view {id} once when it opens; that
//     tallies one "views" on today's line of the asset's creator stats (days, kept 60 days)
//   - one person (or guest) counts once per thing per day; the "seen today" list is only kept in
//     memory; the creator's own visits never count
//   - game.favorite / item.favorite tally "favs" and "unfavs"
//   - creator.stats sends views30, favs30, unfavs30 (oldest first) and views60
#include "Server.h"
#include "ServerUtil.h"
#include "../online/Protocol.h"

using json = nlohmann::json;
using namespace ServerUtil;

namespace {
constexpr size_t kSeenMax = 200000;   // "seen today" entries kept before starting over
}

json GbServer::assetViewOp(User& me, const json& args) {
    std::string id = Online::cleanText(args.value("id", std::string()), 80);
    if (id.rfind("gb:", 0) == 0) id = id.substr(3);
    auto it = findAsset(id);
    if (it == m_assets.end() || it->second.kind == "gamepass" || it->second.kind == "devproduct" || !canSee(it->second, me))
        return fail("There's nothing with that ID (or it's private).");
    Asset& a = it->second;
    json r = okay();
    r["counted"] = false;
    if (a.creator == me.id) return r;
    const std::string day = Online::utcDay(Online::unixNow());
    if (m_viewsDay != day || m_viewsSeen.size() >= kSeenMax) { m_viewsDay = day; m_viewsSeen.clear(); }
    if (!m_viewsSeen.insert(me.id + ":" + a.id).second) return r;
    tally(&a, "views");
    // Writing every asset for each view would be slow on a busy server: save at most once a
    // minute here (any other change saves them all anyway).
    const long long t = Online::unixNow();
    if (t - m_viewsSavedAt >= 60) { m_viewsSavedAt = t; saveAssets(); }
    r["counted"] = true;
    return r;
}

void GbServer::dashboardSeries(const Asset& a, const json& days, json& item) const {
    auto series = [&](const char* f) {
        json out = json::array();
        for (const auto& d : days) {
            const std::string k = d.get<std::string>();
            out.push_back(a.days.contains(k) && a.days[k].is_object() ? a.days[k].value(f, 0LL) : 0LL);
        }
        return out;
    };
    long long views60 = 0;
    for (const auto& [k, v] : a.days.items()) if (v.is_object()) views60 += v.value("views", 0LL);
    item["views30"] = series("views");
    item["favs30"] = series("favs");
    item["unfavs30"] = series("unfavs");
    item["views60"] = views60;
}
