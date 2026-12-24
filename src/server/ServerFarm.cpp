// Farm Guard: no farming free Bolts with lots of accounts (worker/farmguard.js has the same rules,
// read its top for the whole story).
//   - one device (the website's gb_dev cookie): the kDeviceFree oldest accounts get free Bolts
//   - one network (the IP, only kept as a salted fingerprint): the first kNetworkNew accounts MADE
//     on it in kNetworkDays days get free Bolts
// Other accounts work normally, but their free Bolts (welcome, daily, playing, levels, promo codes)
// are held in User::farm until staff release them, drop them, or mark the person as fine.
//   admin.farmList {}, admin.farmWho {to}, admin.farmRelease {to}, admin.farmDrop {to}, admin.farmTrust {to, on}
//   admin.farmBanAll {to, reason, note, days, network}: a poison ban (ban everyone on their device, or network too,
//   and block new accounts there until the ban ends); admin.farmUnpoison {to} lifts the block.
//   Any staff member can poison-ban, though a single admin.ban is owner only: the owner chose that on purpose
//   (Dec 2026), so staff can clear farms without waiting.
#include "Server.h"
#include "ServerUtil.h"
#include "../core/Account.h"
#include "../online/Protocol.h"

#include <algorithm>
#include <map>

using json = nlohmann::json;
using namespace ServerUtil;

namespace {
constexpr int       kDeviceFree  = 3;
constexpr int       kNetworkNew  = 5;
constexpr long long kNetworkDays = 30;
constexpr size_t    kKeep        = 8;
constexpr size_t    kHeldMax     = 200;

bool isFreeRef(const std::string& r) {
    return r == "welcome" || r.rfind("daily:", 0) == 0 || r.rfind("play:", 0) == 0 || r.rfind("level:", 0) == 0 || r.rfind("promo:", 0) == 0 || r.rfind("line:", 0) == 0 || r.rfind("mission:", 0) == 0;   // line: Assembly Line; mission: ServerMissions.cpp rewards
}
// The network part of an IP: a whole IPv4 address, or the first half (/64) of an IPv6 one.
std::string networkOf(std::string ip) {
    ip = lower(ip);
    if (ip.empty() || ip == "unknown") return "";
    if (ip.find(':') == std::string::npos) return ip;
    std::vector<std::string> head, tail;
    const size_t dc = ip.find("::");
    auto split = [](const std::string& s, std::vector<std::string>& out) {
        size_t start = 0;
        if (s.empty()) return;
        while (true) {
            size_t c = s.find(':', start);
            out.push_back(s.substr(start, c == std::string::npos ? std::string::npos : c - start));
            if (c == std::string::npos) break;
            start = c + 1;
        }
    };
    if (dc == std::string::npos) split(ip, head);
    else { split(ip.substr(0, dc), head); split(ip.substr(dc + 2), tail); }
    std::vector<std::string> full = head;
    if (dc != std::string::npos) {
        for (size_t i = head.size() + tail.size(); i < 8; ++i) full.push_back("0");
        for (auto& t : tail) full.push_back(t);
    }
    std::string out;
    for (size_t i = 0; i < 4 && i < full.size(); ++i) {
        std::string p = full[i];
        while (p.size() > 1 && p[0] == '0') p.erase(0, 1);
        out += (i ? ":" : "") + p;
    }
    return out;
}
const json& arr(const json& f, const char* k) {
    static const json empty = json::array();
    return f.is_object() && f.contains(k) && f[k].is_array() ? f[k] : empty;
}
template <class U> bool counts(const U& u) { return u.userId > 0 && !u.deleted; }
std::string whyText(const std::string& w) {
    return w == "device" ? "Lots of accounts on one device" : w == "network" ? "Lots of new accounts on one network" : "";
}
} // namespace

std::string GbServer::farmPrint(const std::string& kind, const std::string& value) {
    if (value.empty()) return "";
    if (m_farmSalt.empty()) {
        std::string s;
        if (readFile(m_opts.data / "farm_salt.txt", s) && isHex(s, 32, 32)) m_farmSalt = s;
        else { m_farmSalt = Account::randomHex(16); writeFile(m_opts.data / "farm_salt.txt", m_farmSalt); }
    }
    return Account::hashHex(m_farmSalt + "|" + kind + "|" + value).substr(0, 24);
}

json& GbServer::farmPoison() {
    if (m_farmPoison.is_null()) {
        std::string text;
        if (readFile(m_opts.data / "farm_poison.json", text)) {
            try { m_farmPoison = json::parse(text); } catch (...) { m_farmPoison = nullptr; }
        }
        if (!m_farmPoison.is_object()) m_farmPoison = json::object();
        for (const char* k : {"dev", "net"}) if (!m_farmPoison.contains(k) || !m_farmPoison[k].is_object()) m_farmPoison[k] = json::object();
    }
    return m_farmPoison;
}

bool GbServer::farmIsPoisoned(const char* kind, const std::string& h, long long now) {
    if (h.empty()) return false;
    const json& m = farmPoison()[kind];
    if (!m.contains(h)) return false;
    const long long until = m[h].value("until", 0LL);
    return !until || until > now;
}

bool GbServer::farmUserPoisoned(const User& u) {
    const long long t = Online::unixNow();
    for (const char* k : {"dev", "net"})
        for (const json& h : arr(u.farm, k)) if (h.is_string() && farmIsPoisoned(k, h.get<std::string>(), t)) return true;
    return false;
}

bool GbServer::farmSignupBlocked(const From& from) {
    const long long t = Online::unixNow();
    const std::string dev = isHex(from.device, 32, 32) ? farmPrint("dev", lower(from.device)) : "";
    return farmIsPoisoned("dev", dev, t) || farmIsPoisoned("net", farmPrint("net", networkOf(from.ip)), t);
}

void GbServer::farmRecord(User& u, const From& from, bool signingUp) {
    const std::string dev = isHex(from.device, 32, 32) ? farmPrint("dev", lower(from.device)) : "";
    const std::string net = farmPrint("net", networkOf(from.ip));
    if (dev.empty() && net.empty()) return;
    if (!u.farm.is_object()) u.farm = json::object();
    for (const auto& [kind, h] : {std::pair<const char*, std::string>{"dev", dev}, {"net", net}}) {
        if (h.empty()) continue;
        json list = json::array({h});
        for (const json& x : arr(u.farm, kind)) if (x.is_string() && x != h && list.size() < kKeep) list.push_back(x);
        u.farm[kind] = list;
    }
    if (signingUp && !net.empty()) { u.farm["madeNet"] = net; u.farm["madeAt"] = Online::unixNow(); }
}

std::string GbServer::farmHold(const User& u) const {
    if (!counts(u) || isStaff(u) || !u.farm.is_object() || u.farm.value("ok", false)) return "";
    for (const json& h : arr(u.farm, "dev")) {
        int older = 0;
        for (const auto& [id, v] : m_users)
            if (id != u.id && counts(v) && v.userId < u.userId)
                for (const json& x : arr(v.farm, "dev")) if (x == h) { ++older; break; }
        if (older >= kDeviceFree) return "device";
    }
    const std::string madeNet = u.farm.value("madeNet", std::string());
    const long long madeAt = u.farm.value("madeAt", 0LL);
    if (!madeNet.empty() && madeAt) {
        int before = 0;
        for (const auto& [id, v] : m_users) {
            if (id == u.id || !counts(v) || !v.farm.is_object() || v.farm.value("madeNet", std::string()) != madeNet) continue;
            const long long at = v.farm.value("madeAt", 0LL);
            const bool earlier = at < madeAt || (at == madeAt && v.userId < u.userId);
            if (earlier && madeAt - at < kNetworkDays * 86400) ++before;
        }
        if (before >= kNetworkNew) return "network";
    }
    return "";
}

bool GbServer::farmHolds(User& u, long long amount, const std::string& reason, const std::string& ref) {
    if (amount <= 0 || !isFreeRef(ref)) return false;
    const std::string w = farmHold(u);
    if (w.empty()) return false;
    json held = arr(u.farm, "held");
    held.push_back(json::array({amount, reason, Online::unixNow(), ref}));
    if (held.size() > kHeldMax) {   // a very long list: fold the oldest together, so no held Bolts are ever lost
        const size_t cut = held.size() - kHeldMax + 1;
        long long sum = 0;
        for (size_t i = 0; i < cut; ++i) sum += held[i][0].get<long long>();
        const json first = held[0].size() > 2 ? held[0][2] : json(0);
        held.erase(held.begin(), held.begin() + (long)cut);
        held.insert(held.begin(), json::array({sum, "Earlier free Bolts", first, "farmcarry"}));
    }
    u.farm["held"] = held;
    u.farm["why"] = w;
    m_farmHeldNow += amount;
    saveUsers();
    return true;
}

long long GbServer::farmHeldTotal(const User& u) const {
    long long n = 0;
    for (const json& e : arr(u.farm, "held")) if (e.is_array() && !e.empty() && e[0].is_number()) n += e[0].get<long long>();
    return n;
}

long long GbServer::farmLinkedCount(const User& u) const {
    long long n = 0;
    for (const auto& [id, v] : m_users) {
        if (id == u.id || !counts(v)) continue;
        bool linked = false;
        for (const char* k : {"dev", "net"})
            for (const json& a : arr(u.farm, k)) for (const json& b : arr(v.farm, k)) if (a == b) linked = true;
        n += linked;
    }
    return n;
}

json GbServer::farmOp(const std::string& name, User& me, const json& args) {
    if (!isStaff(me)) return fail("Only staff can do that.");
    auto userJson = [&](const User& u) { json j = publicUser(u); j["created"] = u.created; return j; };
    if (name == "admin.farmList") {
        json waiting = json::array();
        std::map<std::string, std::vector<const User*>> byDev;
        for (const auto& [id, u] : m_users) {
            if (!counts(u)) continue;
            for (const json& h : arr(u.farm, "dev")) if (h.is_string()) byDev[h.get<std::string>()].push_back(&u);
            const long long held = farmHeldTotal(u);
            if (!held) continue;
            const json& list = arr(u.farm, "held");
            waiting.push_back({{"user", userJson(u)}, {"held", held}, {"why", whyText(u.farm.value("why", std::string()))},
                               {"linked", farmLinkedCount(u)}, {"since", list[0].size() > 2 ? list[0][2] : json(0)}});
        }
        std::sort(waiting.begin(), waiting.end(), [](const json& a, const json& b) { return a["held"].get<long long>() > b["held"].get<long long>(); });
        std::vector<std::vector<const User*>> groups;
        for (auto& [h, people] : byDev) if (people.size() >= 2) {
            std::sort(people.begin(), people.end(), [](const User* a, const User* b) { return a->userId < b->userId; });
            groups.push_back(people);
        }
        std::sort(groups.begin(), groups.end(), [](const auto& a, const auto& b) { return a.size() > b.size(); });
        json g = json::array();
        for (size_t i = 0; i < groups.size() && i < 20; ++i) {
            json accounts = json::array();
            for (size_t k = 0; k < groups[i].size() && k < 30; ++k) accounts.push_back(userJson(*groups[i][k]));
            g.push_back({{"size", groups[i].size()}, {"accounts", accounts}});
        }
        if (waiting.size() > 200) waiting.erase(waiting.begin() + 200, waiting.end());
        json r = okay(); r["waiting"] = waiting; r["groups"] = g;
        r["rules"] = {{"deviceFree", kDeviceFree}, {"networkNew", kNetworkNew}, {"networkDays", kNetworkDays}};
        return r;
    }
    const std::string toArg = args.contains("to") && args["to"].is_number_integer() ? std::to_string(args["to"].get<long long>())
        : args.value("to", std::string());
    User* to = findPerson(toArg);
    if (!to || !counts(*to)) return fail("There's no account like that.");
    if (!to->farm.is_object()) to->farm = json::object();
    const std::string label = (to->username.empty() ? to->name : to->username) + " (#" + std::to_string(to->userId) + ")";
    auto release = [&]() {
        long long n = 0;
        const json list = arr(to->farm, "held");
        to->farm.erase("held"); to->farm.erase("why");
        for (const json& e : list) if (e.is_array() && e.size() >= 4) {
            add(*to, e[0].get<long long>(), e[1].get<std::string>(), e[3].get<std::string>());   // (nothing held now: farmHolds is skipped for them below)
            n += e[0].get<long long>();
        }
        saveUsers();
        return n;
    };
    if (name == "admin.farmWho") {
        json linked = json::array();
        const std::string madeNet = to->farm.value("madeNet", std::string());
        std::vector<const User*> others;
        for (const auto& [id, v] : m_users) if (id != to->id && counts(v)) others.push_back(&v);
        std::sort(others.begin(), others.end(), [](const User* a, const User* b) { return a->userId < b->userId; });
        for (const User* v : others) {
            json how = json::array();
            for (const char* k : {"dev", "net"}) {
                bool same = false;
                for (const json& a : arr(to->farm, k)) for (const json& b : arr(v->farm, k)) if (a == b) same = true;
                if (same) how.push_back(std::string(k) == "dev" ? "device" : "network");
            }
            if (how.empty()) continue;
            linked.push_back({{"user", userJson(*v)}, {"how", how}, {"held", farmHeldTotal(*v)},
                              {"made", !madeNet.empty() && v->farm.is_object() && v->farm.value("madeNet", std::string()) == madeNet}});
        }
        const size_t total = linked.size();
        if (linked.size() > 200) linked.erase(linked.begin() + 200, linked.end());
        json r = okay(); r["user"] = userJson(*to); r["held"] = farmHeldTotal(*to); r["why"] = whyText(to->farm.value("why", std::string()));
        r["fine"] = to->farm.value("ok", false); r["linked"] = linked; r["total"] = total; r["poisoned"] = farmUserPoisoned(*to);
        return r;
    }
    if (name == "admin.farmRelease") {
        const bool wasOk = to->farm.value("ok", false);
        to->farm["ok"] = true;   // (so add() doesn't hold them again on the way)
        const long long n = release();
        if (!wasOk) to->farm.erase("ok");
        saveUsers();
        staffDid(me, "bolts", "Gave " + label + " their " + std::to_string(n) + " held free Bolts (linked accounts check)", to->id);
        json r = okay(); r["released"] = n; return r;
    }
    if (name == "admin.farmDrop") {
        const long long n = farmHeldTotal(*to);
        to->farm.erase("held"); to->farm.erase("why");
        saveUsers();
        staffDid(me, "bolts", "Threw away " + label + "'s " + std::to_string(n) + " held free Bolts (linked accounts check)", to->id);
        json r = okay(); r["dropped"] = n; return r;
    }
    if (name == "admin.farmTrust") {
        const bool on = !(args.contains("on") && args["on"] == false);
        long long n = 0;
        if (on) { to->farm["ok"] = true; n = release(); }
        else to->farm.erase("ok");
        saveUsers();
        staffDid(me, "bolts", on ? "Marked " + label + " as fine in the linked accounts check" + (n ? " and gave them " + std::to_string(n) + " held Bolts" : "")
                                 : "Took away " + label + "'s \"fine\" mark in the linked accounts check", to->id);
        json r = okay(); r["fine"] = on; r["released"] = n; return r;
    }
    if (name == "admin.farmBanAll") {
        const bool network = args.contains("network") && args["network"] == true;
        const long long t = Online::unixNow();
        long long days = args.contains("days") && args["days"].is_number() ? (long long)args["days"].get<double>() : 0;
        days = std::max(0LL, std::min(3650LL, days));
        std::vector<User*> targets = {to};
        for (auto& [id, v] : m_users) {
            if (id == to->id || !counts(v) || isStaff(v) || isOfficial(v) || (v.farm.is_object() && v.farm.value("ok", false))) continue;
            bool dev = false, net = false;
            for (const json& a : arr(to->farm, "dev")) for (const json& b : arr(v.farm, "dev")) if (a == b) dev = true;
            for (const json& a : arr(to->farm, "net")) for (const json& b : arr(v.farm, "net")) if (a == b) net = true;
            if (dev || (network && net)) targets.push_back(&v);
        }
        json banned = json::array(), skipped = json::array();
        json banArgs = {{"reason", args.value("reason", std::string())}, {"note", args.value("note", std::string())}, {"days", days}};
        for (User* v : targets) {
            if (v->banned) { skipped.push_back(userJson(*v)); continue; }
            if (std::string problem = setBan(me, *v, true, banArgs); !problem.empty()) {
                if (v == to) return fail(problem);
                skipped.push_back(userJson(*v));
                continue;
            }
            banned.push_back(userJson(*v));
        }
        json& poison = farmPoison();
        long long spots = 0;
        for (User* v : targets) for (const char* k : {"dev", "net"}) {
            if (std::string(k) == "net" && !network) continue;
            for (const json& h : arr(v->farm, k)) if (h.is_string()) {
                poison[k][h.get<std::string>()] = {{"until", days ? t + days * 86400 : 0}, {"at", t}, {"by", me.id}, {"about", to->id}};
                ++spots;
            }
        }
        writeFile(m_opts.data / "farm_poison.json", poison.dump(1));
        saveUsers();
        staffDid(me, "ban", "Poison ban on " + label + ": banned " + std::to_string(banned.size()) + " linked account" + (banned.size() == 1 ? "" : "s") +
                 (network ? " (same device or network)" : " (same device)") + ", and blocked new accounts there" + (days ? " for " + std::to_string(days) + " days" : ""), to->id);
        json r = okay(); r["banned"] = banned; r["skipped"] = skipped; r["blocked"] = spots; return r;
    }
    if (name == "admin.farmUnpoison") {
        json& poison = farmPoison();
        long long n = 0;
        for (const char* k : {"dev", "net"})
            for (const json& h : arr(to->farm, k)) if (h.is_string() && poison[k].contains(h.get<std::string>())) { poison[k].erase(h.get<std::string>()); ++n; }
        writeFile(m_opts.data / "farm_poison.json", poison.dump(1));
        staffDid(me, "unban", "Let " + label + "'s devices and networks make new accounts again", to->id);
        json r = okay(); r["unblocked"] = n; return r;
    }
    return fail("Unknown request.");
}
