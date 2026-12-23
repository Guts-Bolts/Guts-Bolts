// Creator subscriptions ("Supporters"): support a creator with Bolts every month.
// worker/creator-subs.js has the same rules (and the notes on why).
// Kept in subs.json: {creator id: {price, perk, thanks, fans: {supporter id: {price, since, until, renew, months, paid}}}}
//   sub.setup {price, perk, thanks}   sub.info {creator}   sub.join {creator}   sub.renew {creator, on}   sub.mine {}
#include "Server.h"
#include "ServerUtil.h"
#include "../online/Protocol.h"

#include <algorithm>

using json = nlohmann::json;
using namespace ServerUtil;

namespace {
constexpr long long kSubMin = 10, kSubMax = 5000, kSubTerm = 30LL * 86400;
constexpr size_t    kSubPerk = 300, kSubThanks = 500, kSubMaxTo = 50;
template <class U> json who(const U* u) {   // (a template: User is private to GbServer)
    return u ? json{{"id", u->id}, {"userId", u->userId}, {"name", u->name}, {"username", u->username}}
             : json{{"id", ""}, {"userId", 0}, {"name", "(deleted)"}, {"username", ""}};
}
} // namespace

void GbServer::saveSubs() { writeFile(m_opts.data / "subs.json", m_subs.dump(1)); }
void GbServer::loadSubs() {
    std::string text;
    if (readFile(m_opts.data / "subs.json", text)) {
        json j = json::parse(text, nullptr, false);
        if (j.is_object()) m_subs = j;
    }
    m_subsTo.clear();
    for (auto& [cid, box] : m_subs.items())
        if (box.is_object() && box.contains("fans") && box["fans"].is_object())
            for (auto& [fan, f] : box["fans"].items()) m_subsTo[fan].insert(cid);
}

json& GbServer::subsBox(const std::string& creatorId) {
    json& box = m_subs[creatorId];
    if (!box.is_object()) box = json{{"price", 0}, {"perk", ""}, {"thanks", ""}};
    if (!box.contains("fans") || !box["fans"].is_object()) box["fans"] = json::object();
    return box;
}

std::string GbServer::subsBlocked(const User& fan, const User* creator) const {
    if (!creator || creator->userId <= 0 || creator->deleted) return "That person isn't on Guts&Bolts any more.";
    if (creator->banned) return "You can't support this person right now.";
    if (blocks(fan, *creator)) return "You can't support this person.";
    return "";
}

long long GbServer::subsPay(User& fan, User& creator, long long price, long long t, const std::string& why) {
    const long long share = price * Online::kCreatorSharePercent / 100;   // (worker/earnings.js splitSale)
    char hex[32];
    std::snprintf(hex, sizeof hex, "%llx", (unsigned long long)t);
    const std::string ref = "sub:" + creator.id + ":" + hex;
    add(fan, -price, why + " " + creator.name + " for a month", ref);
    if (share > 0) add(creator, share, "Supporter: " + fan.name, ref);
    return share;
}

void GbServer::subsTick(User& me) {
    auto mine = m_subsTo.find(me.id);
    if (mine == m_subsTo.end() || mine->second.empty()) return;
    const long long t = Online::unixNow();
    bool changed = false;
    for (const std::string& cid : mine->second) {
        auto bit = m_subs.find(cid);
        if (bit == m_subs.end() || !bit->is_object() || !(*bit)["fans"].contains(me.id)) continue;
        json& box = *bit;
        json& fan = box["fans"][me.id];
        if (!fan.value("renew", false) || fan.value("until", 0LL) > t) continue;
        User* creator = findUser(cid);
        const long long boxPrice = box.value("price", 0LL);
        const long long price = std::min(fan.value("price", 0LL), boxPrice);
        const std::string name = creator ? creator->name : "That creator";
        std::string why;
        if (!boxPrice) why = name + " stopped taking supporters";
        else if (!subsBlocked(me, creator).empty()) why = "you can't support " + (creator ? creator->name : std::string("them")) + " any more";
        else if (balance(me) < price) why = "you didn't have " + std::to_string(price) + " Bolts";
        changed = true;
        if (!why.empty()) {
            fan["renew"] = false;
            notify(&me, "supporter", "Your support for " + (creator ? creator->name : std::string("a creator")) + " ended: " + why + ".",
                   creator ? std::to_string(creator->userId) : std::string());
            continue;
        }
        const long long share = subsPay(me, *creator, price, t, "Supported");
        fan["price"] = price;
        fan["until"] = t + kSubTerm;
        fan["months"] = fan.value("months", 0LL) + 1;
        fan["paid"] = fan.value("paid", 0LL) + share;
    }
    if (changed) saveSubs();
}

json GbServer::subsInfo(const User& creator, const User* me) {
    json& box = subsBox(creator.id);
    const long long t = Online::unixNow();
    int supporters = 0;
    for (auto& [id, f] : box["fans"].items()) if (f.value("until", 0LL) > t) ++supporters;
    json mine = nullptr;
    bool active = false;
    if (me && box["fans"].contains(me->id)) {
        const json& f = box["fans"][me->id];
        active = f.value("until", 0LL) > t;
        mine = {{"price", f.value("price", 0LL)}, {"since", f.value("since", 0LL)}, {"until", f.value("until", 0LL)},
                {"renew", f.value("renew", false)}, {"months", f.value("months", 0LL)}, {"active", active}};
    }
    const bool self = me && me->id == creator.id;
    json r = okay();
    r["creator"] = who(&creator);
    r["open"] = box.value("price", 0LL) > 0;
    r["price"] = box.value("price", 0LL);
    r["perk"] = box.value("perk", std::string());
    r["supporters"] = supporters;
    r["self"] = self;
    r["mine"] = mine;
    if (self || active || (me && isStaff(*me))) r["thanks"] = box.value("thanks", std::string());
    return r;
}

json GbServer::subOp(const std::string& name, User& me, const json& args) {
    auto str = [&](const char* k) { return args.contains(k) && args[k].is_string() ? args[k].get<std::string>() : std::string(); };
    const long long t = Online::unixNow();
    auto findCreator = [&]() -> User* {
        User* u = nullptr;
        if (args.contains("creator") && args["creator"].is_number_integer()) u = findUserId(args["creator"].get<long long>());
        else {
            const std::string s = str("creator");
            const bool digits = !s.empty() && s.size() <= 12 && std::all_of(s.begin(), s.end(), [](char c) { return c >= '0' && c <= '9'; });
            u = digits ? findUserId(std::stoll(s)) : findUser(s);
        }
        return u && u->userId > 0 && !u->deleted ? u : nullptr;
    };
    if (name == "sub.info") {
        User* c = findCreator();
        if (!c) return fail("That person doesn't exist.");
        return subsInfo(*c, me.userId > 0 ? &me : nullptr);
    }
    if (me.userId == 0) return fail("Sign up to support creators.");
    if (name == "sub.setup") {
        const long long price = args.contains("price") && args["price"].is_number() ? (long long)args["price"].get<double>() : 0;
        if (price != 0 && (price < kSubMin || price > kSubMax))
            return fail("Pick a monthly price from " + std::to_string(kSubMin) + " to " + std::to_string(kSubMax) + " Bolts (or 0 to stop).");
        json& box = subsBox(me.id);
        box["price"] = price;
        box["perk"] = say(str("perk"), kSubPerk, false);
        box["thanks"] = say(str("thanks"), kSubThanks, true);
        saveSubs();
        json r = okay();
        r["setup"] = {{"price", price}, {"perk", box["perk"]}, {"thanks", box["thanks"]}, {"open", price > 0}};
        return r;
    }
    if (name == "sub.join" || name == "sub.renew") {
        User* c = findCreator();
        if (!c) return fail("That person doesn't exist.");
        if (c->id == me.id) return fail("You can't support yourself.");
        json& box = subsBox(c->id);
        json& fans = box["fans"];
        const long long price = box.value("price", 0LL);
        const bool had = fans.contains(me.id);
        if (name == "sub.renew") {
            if (!had) return fail("You don't support " + c->name + ".");
            const bool on = !(args.contains("on") && args["on"].is_boolean() && !args["on"].get<bool>());
            if (on && !price) return fail(c->name + " isn't taking supporters right now.");
            fans[me.id]["renew"] = on;
            saveSubs();
            return subsInfo(*c, &me);
        }
        if (had && fans[me.id].value("until", 0LL) > t) return fail("You already support " + c->name + ".");
        const std::string why = subsBlocked(me, c);
        if (!why.empty()) return fail(why);
        if (!price) return fail(c->name + " isn't taking supporters right now.");
        if (!had && m_subsTo[me.id].size() >= kSubMaxTo) return fail("You can support up to " + std::to_string(kSubMaxTo) + " creators at once.");
        if (balance(me) < price) return fail("You need " + std::to_string(price - balance(me)) + " more Bolts for that.");
        const long long share = subsPay(me, *c, price, t, "Supported");
        json f = had ? fans[me.id] : json{{"since", t}, {"months", 0}, {"paid", 0}};
        if (had) f["since"] = t;   // (had and not active: coming back after a gap starts a new run)
        f["price"] = price;
        f["until"] = t + kSubTerm;
        f["renew"] = true;
        f["months"] = f.value("months", 0LL) + 1;
        f["paid"] = f.value("paid", 0LL) + share;
        fans[me.id] = f;
        m_subsTo[me.id].insert(c->id);
        saveSubs();
        notify(c, "supporter", me.name + " is now supporting you! You got " + std::to_string(share) + " Bolts.", std::to_string(me.userId));
        return subsInfo(*c, &me);
    }
    if (name == "sub.mine") {
        json& box = subsBox(me.id);
        json supporting = json::array(), supporters = json::array();
        for (const std::string& cid : m_subsTo[me.id]) {
            auto bit = m_subs.find(cid);
            if (bit == m_subs.end() || !(*bit)["fans"].contains(me.id)) continue;
            const json& f = (*bit)["fans"][me.id];
            const bool active = f.value("until", 0LL) > t;
            supporting.push_back({{"creator", who<User>(findUser(cid))}, {"price", f.value("price", 0LL)}, {"since", f.value("since", 0LL)},
                                  {"until", f.value("until", 0LL)}, {"renew", f.value("renew", false)}, {"months", f.value("months", 0LL)},
                                  {"active", active}, {"perk", bit->value("perk", std::string())},
                                  {"thanks", active ? bit->value("thanks", std::string()) : std::string()}});
        }
        std::stable_sort(supporting.begin(), supporting.end(), [](const json& a, const json& b) {
            if (a["active"] != b["active"]) return a["active"].get<bool>();
            return a["until"].get<long long>() > b["until"].get<long long>();
        });
        long long earned = 0;
        int active = 0;
        for (auto& [id, f] : box["fans"].items()) {
            const bool on = f.value("until", 0LL) > t;
            active += on;
            earned += f.value("paid", 0LL);
            supporters.push_back({{"user", who<User>(findUser(id))}, {"price", f.value("price", 0LL)}, {"since", f.value("since", 0LL)},
                                  {"until", f.value("until", 0LL)}, {"renew", f.value("renew", false)}, {"months", f.value("months", 0LL)},
                                  {"paid", f.value("paid", 0LL)}, {"active", on}});
        }
        std::stable_sort(supporters.begin(), supporters.end(), [](const json& a, const json& b) {
            if (a["active"] != b["active"]) return a["active"].get<bool>();
            if (a["months"] != b["months"]) return a["months"].get<long long>() > b["months"].get<long long>();
            return a["since"].get<long long>() < b["since"].get<long long>();
        });
        if (supporters.size() > 500) supporters.erase(supporters.begin() + 500, supporters.end());
        json r = okay();
        const long long price = box.value("price", 0LL);
        r["setup"] = {{"price", price}, {"perk", box.value("perk", std::string())}, {"thanks", box.value("thanks", std::string())}, {"open", price > 0}};
        r["supporting"] = supporting;
        r["supporters"] = supporters;
        r["active"] = active;
        r["earned"] = earned;
        r["limits"] = {{"min", kSubMin}, {"max", kSubMax}, {"days", kSubTerm / 86400}};
        return r;
    }
    return fail("Unknown request.");
}
