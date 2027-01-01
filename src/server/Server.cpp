#include "Server.h"
#include "BodyScale.h"
#include "../online/Protocol.h"
#include "../online/LocalAssets.h"
#include "../core/Account.h"
#include "../core/Paths.h"
#include "../net/Socket.h"
#include "ServerUtil.h"
#include "Version.h"
#include "EmotesData.h"      // assets/emotes/emotes.gbemotes (the starter emotes, also the worker's)
#include "EmotePictures.h"   // assets/emotes/pictures.gbemotes (their pictures)
#include "Christmas2026Data.h"   // assets/christmas/christmas-2026.gbitems (the Christmas 2026 items, also the worker's)
#include "MeshCatalogData.h"     // assets/catalog/mesh-catalog.gbitems (mesh hairs, hats, accessories and gear)
#include "BodyBundlesData.h"     // assets/bundles/body-bundles.gbitems (body bundles, also the worker's)
#include "WardrobeData.h"        // assets/wardrobe/wardrobe-items.gbitems (hairstyles, hats and accessories, also the worker's)
#include "NewYear2027Data.h"      // assets/new-year/new-year-2027.gbitems (New Year 2027 hats, accessories and clothes, also the worker's)

#include <algorithm>
#include <limits>
#include <cctype>
#include <cstdlib>
#include <iterator>
#include <set>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <thread>

using json = nlohmann::json;
namespace fs = std::filesystem;
using namespace ServerUtil;


GbServer::GbServer(Options opts) : m_opts(std::move(opts)) {
    if (!m_opts.official.empty()) Account::setOfficialId(m_opts.official);
}
GbServer::~GbServer() = default;

// ---------------------------------------------------------------------------
// Starting and running
// ---------------------------------------------------------------------------

bool GbServer::start(std::string& error) {
    std::error_code ec;
    fs::create_directories(m_opts.data / "files", ec);
    if (ec) { error = "Couldn't make the data folder " + m_opts.data.string() + ": " + ec.message(); return false; }
    load();
    addExampleGames();
    m_listener = std::make_unique<Net::Listener>();
    if (!m_listener->open(m_opts.port, error)) return false;
    m_running = true;
    return true;
}

void GbServer::runForever() {
    while (m_running) step(5);
}

void GbServer::step(int waitMs) {
    long long now = Online::unixNow();
    while (auto c = m_listener->accept()) {
        if (m_clients.size() >= 1024) continue;   // too busy: drop it
        auto cl = std::make_unique<Client>();
        cl->conn = std::move(c);
        cl->lastActive = cl->since = now;
        m_clients.push_back(std::move(cl));
    }
    for (size_t i = 0; i < m_clients.size(); ++i) {   // (relay requests can add clients while we go)
        Client* c = m_clients[i].get();
        if (!c->conn->poll() || c->closing) continue;
        std::string msg;
        while (!c->closing && c->conn->pop(msg)) {
            c->lastActive = now;
            if (c->mode == Client::Mode::Pipe) {           // game traffic: pass it on untouched
                if (c->peer) { c->peer->conn->send(msg); c->peer->lastActive = now; }
                continue;
            }
            json req = json::parse(msg, nullptr, false);
            if (c->mode == Client::Mode::HostControl || c->mode == Client::Mode::Pool) continue;   // pings keep it alive
            if (c->mode == Client::Mode::PendingJoin) continue;   // waiting for the host
            if (!req.is_object()) { c->conn->send(fail("That wasn't a proper request.").dump()); continue; }
            if (req.value("t", std::string()) == "accept") { relayAccept(*c, req.value("ticket", std::string())); continue; }
            if (req.value("op", std::string()).rfind("relay.", 0) == 0) { relayRequest(*c, req); continue; }
            json reply = tooFast(*c) ? json{{"ok", false}, {"error", "Whoa, that's a lot of requests. Slow down a little."}, {"slowDown", true}}
                                     : handle(req, fromOf(*c, req));
            if (req.contains("id")) reply["id"] = req["id"];   // lets clients match replies
            c->conn->send(reply.dump());
        }
    }
    for (auto& c : m_clients) if (c->conn->pendingBytes()) c->conn->poll();   // send what we queued straight away
    relayStep(now);
    dropClients(now);
    // Forget old nonces.
    for (auto it = m_seenNonces.begin(); it != m_seenNonces.end();)
        it = now - it->second > 2 * Online::kMaxClockSkew ? m_seenNonces.erase(it) : std::next(it);
    std::this_thread::sleep_for(std::chrono::milliseconds(waitMs));
}

// ---------------------------------------------------------------------------
// Checking requests
// ---------------------------------------------------------------------------

json GbServer::handle(const json& req) { return handle(req, From()); }

json GbServer::handle(const json& req, const From& from) {
    if (req.value("op", std::string()) == "art.picture")   // (public pictures: worker/index.js asks for /artpic/ without an account)
        return artOp("art.picture", nullptr, req.contains("args") && req["args"].is_object() ? req["args"] : json::object());
    if (req.value("op", std::string()) == "audio.file")   // (sounds for the Audio portal: worker/index.js asks for /sound/ without an account)
        return audioOp("audio.file", nullptr, req.contains("args") && req["args"].is_object() ? req["args"] : json::object());
    if (const std::string op = req.value("op", std::string()); op == "video.chunk" || op == "video.bytes" || op == "video.thumb")
        return videoOp(op, nullptr, req.contains("args") && req["args"].is_object() ? req["args"] : json::object());   // (worker/index.js: /vidup, /vid, /vidthumb; the token or key is checked)
    if (const std::string op = req.value("op", std::string()); op == "stream.push" || op == "stream.piece" || op == "stream.picture")
        return streamOp(op, nullptr, req.contains("args") && req["args"].is_object() ? req["args"] : json::object());   // (worker/index.js: /liveup, /live; the push token is checked)
    if (req.value("op", std::string()) == "image.picture")   // (public pictures: worker/index.js asks for /imgpic/ without an account)
        return imageOp("image.picture", nullptr, req.contains("args") && req["args"].is_object() ? req["args"] : json::object());
    if (req.value("op", std::string()) == "paste.raw")   // (a paste's text alone: worker/index.js asks for /pasteraw/ without an account)
        return pasteOp("paste.raw", nullptr, req.contains("args") && req["args"].is_object() ? req["args"] : json::object());
    if (isConnectOpen(req.value("op", std::string())))   // (ServerConnect.cpp: an app's server, not a person)
        return connectOpen(req.value("op", std::string()), req.contains("args") && req["args"].is_object() ? req["args"] : json::object());
    User* me = nullptr;
    json bad = checkRequest(req, me);
    if (!bad.is_null()) return bad;
    json args = req.contains("args") && req["args"].is_object() ? req["args"] : json::object();
    const std::string name = req.value("op", std::string());
    std::vector<Costly*> counters;
    json slow = costlyCheck(name, *me, from, counters);   // (ServerShield.cpp)
    if (!slow.is_null()) return slow;
    try {
        openGiftBoxes();   // (ServerItems.cpp)
        finishAuctions();
        // Farm Guard (ServerFarm.cpp): remember the device and network, hold free Bolts for farmed accounts.
        const bool signingUp = name == "account.signup" && me->userId == 0;
        if (me->userId > 0 || signingUp) farmRecord(*me, from, signingUp);
        if (signingUp && !isOfficial(*me) && farmSignupBlocked(from)) {   // a poison ban (ServerFarm.cpp)
            if (me->farm.is_object()) { me->farm.erase("madeNet"); me->farm.erase("madeAt"); }
            return fail("New accounts can't be made here, because accounts from this device or network were banned. "
                        "If you think that's a mistake, send a support ticket.");
        }
        m_farmHeldNow = 0;
        json reply = op(name, *me, args);
        if (signingUp && me->userId == 0 && me->farm.is_object()) { me->farm.erase("madeNet"); me->farm.erase("madeAt"); }
        if (reply.value("ok", false)) levelsEarn(name, *me);   // XP for doing things (ServerLevels.cpp)
        if (reply.value("ok", false)) missionsCount(name, *me);   // daily and weekly missions (ServerMissions.cpp)
        if (m_farmHeldNow > 0 && reply.value("ok", false)) {
            reply["held"] = m_farmHeldNow;
            reply["heldNote"] = "Your " + std::to_string(m_farmHeldNow) + " free Bolts are waiting for a quick check, because lots of accounts were made on this device or network. "
                                "Staff will look soon. Everything else works as normal.";
            if (reply.contains("me")) reply["me"] = meJson(*me);
        }
        m_farmHeldNow = 0;
        if (reply.value("ok", false) || isGuess(name)) for (Costly* c : counters) ++c->n;
        return reply;
    } catch (const std::exception& e) {
        return fail(std::string("The server hit a problem: ") + e.what());
    }
}

json GbServer::checkRequest(const json& req, User*& out) {
    std::string opName = req.value("op", std::string());
    std::string account = lower(req.value("account", std::string()));
    std::string nonce = req.value("nonce", std::string());
    long long   time = req.value("time", 0LL);
    json        args = req.contains("args") && req["args"].is_object() ? req["args"] : json::object();

    if (opName.empty() || opName.size() > 40) return fail("Unknown request.");
    if (!isHex(account, 64, 64)) return fail("Missing account.");
    if (!isHex(nonce, 8, 64)) return fail("Missing nonce.");
    long long now = Online::unixNow();
    if (std::llabs(now - time) > Online::kMaxClockSkew)
        return fail("Your computer's clock is too far off from the server's. Fix the date and time and try again.");
    if (!Account::verify(account, Online::requestText(opName, account, time, nonce, args), req.value("sig", std::string())))
        return fail("That request wasn't signed by its account.");
    std::string key = account + nonce;
    if (m_seenNonces.count(key)) return fail("That request was already sent once.");
    m_seenNonces[key] = now;

    // After "recover my account", a new device key signs for the account (worker/server.js aliases).
    auto alias = m_aliases.find(account);
    User& me = alias != m_aliases.end() && m_users.count(alias->second) ? m_users[alias->second] : user(account);
    if (me.deleted) return fail("This account was deleted.");
    if (alias == m_aliases.end() && me.keyRevoked)
        return fail("This device was logged out because the account's password was reset. Log in again with the new password.");
    me.lastSeen = now;
    if (me.banned && me.bannedUntil > 0 && now >= me.bannedUntil) {   // a timed ban is over
        me.banned = false;
        me.banReason.clear(); me.banNote.clear();
        me.bannedAt = me.bannedUntil = 0;
        saveUsers();
    }
    // A banned account can only say hello (to see its ban screen) and appeal the ban.
    if (me.banned && opName != "hello" && opName != "appeal.send") return fail(Online::banMessage(me.banReason, me.banNote));
    // Everything else needs a signed-up account (hello just says who we are),
    // except looking around: visitors to the website can browse before signing up.
    // Guests can also play: download games, find and join servers (they can't chat in games).
    static const std::set<std::string> kLookOnly = {"forum.boards", "forum.list", "forum.thread", "forum.search", "pass.list", "pass.owned", "list", "asset.info", "items.worn", "profile", "profile.inventory", "people.list", "users.search", "groups.list", "groups.get", "groups.members",
                                                    "servers.list", "stats", "thumb.get", "icon.get", "updates.list", "comments.list", "item.copies", "shots.get", "roadmap.get", "game.leaderboards", "gamelog.list", "events.list",
                                                    "art.list", "art.get", "art.picture", "audio.list", "audio.get", "audio.listen", "audio.file", "leaders.get", "video.list", "video.get", "video.playlists", "video.playlist", "video.watched", "stream.list", "stream.get", "paste.list", "paste.get", "wall.list", "line.get", "image.list", "image.get", "image.picture", "board.list", "board.get", "calendar.list", "calendar.get", "jam.list", "jam.get", "sub.info", "job.list", "job.get", "press.list", "press.get", "academy.list", "academy.get", "academy.lesson",
                                                    "get", "servers.play", "servers.private", "relay.host", "relay.join", "product.pending", "product.grant",
                                                    "msg.publish", "msg.poll", "chat.translate", "http.request",
                                                    "mem.get", "mem.set", "mem.remove", "mem.range", "mem.qadd", "mem.qread", "mem.qremove",
                                                    "experiments.forGame", "analytics.log", "share.open", "search.all"};   // (guests can host games too, and read chat)
    // Finding games (ServerDiscover.cpp): guests can see the Game of the Day, gems and game lists too.
    static const std::set<std::string> kDiscoverLook = {"discover.today", "discover.random", "discover.gems", "gamelist.list", "gamelist.get"};
    if (me.userId == 0 && kDiscoverLook.count(opName)) { out = &me; return nullptr; }
    // Tournaments, personal spaces and conventions: guests can look too.
    static const std::set<std::string> kCommunityLook = {"tourney.list", "tourney.get", "tourney.ranks", "space.get", "con.list", "con.get"};
    if (me.userId == 0 && kCommunityLook.count(opName)) { out = &me; return nullptr; }
    if (me.userId == 0 && opName == "asset.licenses") { out = &me; return nullptr; }   // the license choices (ServerLicenses.cpp)
    if (me.userId == 0 && opName == "asset.view") { out = &me; return nullptr; }   // page views count for guests too (ServerDashboard.cpp)
    // (A game server machine's own account is never signed up, but staff are let in.)
    if (me.userId == 0 && opName != "hello" && opName != "ping" && opName.rfind("account.", 0) != 0 &&
        !kLookOnly.count(opName) && opName != "support.send" && opName != "support.mine" && !isStaff(me))
        return fail("Sign up or log in first.");
    out = &me;
    return nullptr;
}

// ---------------------------------------------------------------------------
// Accounts
// ---------------------------------------------------------------------------

GbServer::User* GbServer::findUser(const std::string& id) {
    auto it = m_users.find(lower(id));
    return it == m_users.end() ? nullptr : &it->second;
}

// The bell (worker/server.js has the same): tell someone something happened. kind says what
// (the apps pick an icon and a page from it), about is what it's about. Saved with the account.
void GbServer::notify(User* u, const std::string& kind, const std::string& text, const std::string& about, bool save) {
    if (!u || u->userId == 0) return;
    if (notifyMuted(*u, kind)) return;   // they switched this kind off in Settings (ServerNotifyPrefs.cpp)
    if (!u->notes.is_array()) u->notes = json::array();
    u->notes.insert(u->notes.begin(), json{{"id", Account::randomHex(5)}, {"kind", kind}, {"text", text}, {"about", about},
                                           {"at", Online::unixNow()}, {"read", false}});
    if (u->notes.size() > 50) u->notes.erase(u->notes.begin() + 50, u->notes.end());
    if (save) saveUsers();   // (false: the caller rings lots of people, then saves once)
}

GbServer::User& GbServer::user(const std::string& id) {
    auto it = m_users.find(id);
    if (it != m_users.end()) return it->second;
    User& u = m_users[id];
    u.id = id;
    u.created = Online::unixNow();
    claimOfficial(u);   // (the welcome Bolts come with signing up)
    log("new account " + id.substr(0, 8));
    return u;
}

long long GbServer::balance(const User& u) const {
    long long b = 0;
    for (const Entry& e : u.ledger) b += e.amount;
    return b;
}

bool GbServer::hasRef(const User& u, const std::string& ref) const {
    for (const Entry& e : u.ledger) if (e.ref == ref) return true;
    // (held free Bolts count as got: no claiming today's daily Bolts over and over; ServerFarm.cpp)
    if (u.farm.is_object() && u.farm.contains("held") && u.farm["held"].is_array())
        for (const json& e : u.farm["held"]) if (e.is_array() && e.size() >= 4 && e[3] == ref) return true;
    return false;
}

void GbServer::add(User& u, long long amount, const std::string& reason, const std::string& ref) {
    if (farmHolds(u, amount, reason, ref)) return;   // free Bolts for a farmed account wait for staff (ServerFarm.cpp)
    u.ledger.push_back({amount, reason, Online::unixNow(), ref});
    if (u.ledger.size() > 2000) {   // keep the history short, but keep the balance
        long long old = 0;
        size_t cut = u.ledger.size() - 1500;
        for (size_t i = 0; i < cut; ++i) old += u.ledger[i].amount;
        u.ledger.erase(u.ledger.begin(), u.ledger.begin() + (long)cut);
        u.ledger.insert(u.ledger.begin(), Entry{old, "Earlier history", 0, "carry"});
    }
    saveUsers();
}

bool GbServer::isOfficial(const User& u) const { return Account::isOfficial(u.id); }

bool GbServer::isStaff(const User& u) const {
    if (isOfficial(u)) return true;
    auto it = u.grants.find("staff");
    return it != u.grants.end() && Online::grantValid(Account::officialId(), "staff", u.id, it->second);
}

bool GbServer::isPartner(const User& u) const {
    auto it = u.grants.find("partner");
    return it != u.grants.end() && Online::grantValid(Account::officialId(), "partner", u.id, it->second);
}

// Boltworks Club tier shown next to their name: "obc", "tbc", "bwc" or "" (the best one they have).
// Here only the official account gives tiers out: paid memberships (Stripe) are only on the
// Cloudflare server (worker/club-pay.js), since this server doesn't serve the payment pages.
static int clubRank(const std::string& t) { return t == "obc" ? 3 : t == "tbc" ? 2 : t == "bwc" ? 1 : 0; }

int GbServer::giveClubItems(User& u, Asset* only) {
    const std::string tier = clubOf(u);
    if (tier.empty() || u.userId <= 0 || u.banned) return 0;
    int n = 0;
    auto give = [&](Asset& a) {
        const std::string need = a.meta.is_object() ? a.meta.value("clubGift", std::string()) : std::string();
        if (need.empty() || clubRank(tier) < clubRank(need) || a.limited || u.owned.count(a.id)) return;
        u.owned.insert(a.id);
        giveBundle(u, a);
        a.sales++;
        notify(&u, "gift", "Boltworks Club gave you " + a.name + "!", a.id, false);
        n++;
    };
    if (only) give(*only);
    else for (auto& [id, a] : m_assets) give(a);
    if (n) { saveAssets(); saveUsers(); }
    return n;
}

std::string GbServer::clubItemNote(const Asset& a) const {
    const std::string t = a.meta.value("clubGift", std::string());
    const std::string name = t == "obc" ? "Overclocked Boltworks Club" : t == "tbc" ? "Turbo Boltworks Club" : "Boltworks Club";
    return "This is a Boltworks Club item: members of " + name + (t == "obc" ? "" : " or higher") + " get it for free. Join on the Bolts page!";
}

std::string GbServer::clubOf(const User& u) const {
    for (const char* k : {"obc", "tbc", "bwc"}) {
        auto it = u.grants.find(k);
        if (it != u.grants.end() && Online::grantValid(Account::officialId(), k, u.id, it->second)) return k;
    }
    return "";
}

bool GbServer::isVerified(const User& u) const {
    if (isOfficial(u)) return true;
    auto it = u.grants.find("verified");
    return it != u.grants.end() && Online::grantValid(Account::officialId(), "verified", u.id, it->second);
}

json GbServer::publicUser(const User& u) const {
    return {{"id", u.id}, {"name", u.name}, {"username", u.username}, {"userId", u.userId},
            {"verified", isVerified(u)}, {"staff", isStaff(u)}, {"partner", isPartner(u)},
            {"club", clubOf(u)}, {"official", isOfficial(u)}, {"created", u.created}, {"banned", u.banned},
            {"pastNames", u.pastNames},
            {"banReason", u.banned ? u.banReason : std::string()}};
}

json GbServer::emoteSlots(const User& u) const {
    json out = json::array();
    for (int i = 0; i < Online::kEmoteSlots; ++i) {
        const std::string id = i < (int)u.emotes.size() ? u.emotes[i] : std::string();
        auto it = id.empty() ? m_assets.end() : m_assets.find(id);
        out.push_back(it != m_assets.end() && it->second.kind == "emote" && u.owned.count(id) ? id : std::string());
    }
    return out;
}

json GbServer::meJson(const User& u) const {
    json j = publicUser(u);
    j["bolts"] = balance(u);
    j["hasPassword"] = !u.keyBlob.empty();   // can log in on other devices
    j["authApp"] = !u.totpSecret.empty();    // logging in needs an authenticator-app code
    j["recoveryKey"] = !u.recoveryPublicKey.empty();   // has a recovery key (never the key itself)
    j["recoveryKeyAt"] = u.recoveryKeyAt;
    j["privacy"] = {{"status", u.privacyStatus}, {"join", u.privacyJoin}, {"messages", u.privacyMessages}, {"inventory", u.privacyInventory}, {"search", u.privacySearch}};
    j["dnd"] = u.dnd;   // Do Not Disturb (ServerChats.cpp)
    long long unread = 0;
    if (u.inbox.is_array()) for (const json& m : u.inbox) if (!m.value("read", false)) ++unread;
    j["unreadMessages"] = unread;
    long long unreadNotes = 0;
    if (u.notes.is_array()) for (const json& n : u.notes) if (!n.value("read", false)) ++unreadNotes;
    j["unreadNotes"] = unreadNotes;
    json gear = json::array();
    for (const auto& g : u.gear) if (u.owned.count(g)) gear.push_back(g);
    j["gear"] = gear;
    j["emotes"] = emoteSlots(u);
    j["animPack"] = !u.animPack.empty() && u.owned.count(u.animPack) ? u.animPack : std::string();
    json g = json::array();
    for (const auto& [k, s] : u.grants) g.push_back({k, s});
    j["grants"] = g;
    std::string today = Online::utcDay(Online::unixNow());
    j["canDaily"] = !hasRef(u, "daily:" + today);
    j["levels"] = levelsJson(u);   // level, XP, streak (ServerLevels.cpp)
    json emojis = json::array();   // the Guts&Bolts emojis they earned and can react with (ServerCosmetics.cpp)
    for (const std::string& e : Cosmetics::emojiIds()) if (ownsCosmetic(u, e)) emojis.push_back(e);
    j["emojis"] = emojis;
    if (const long long held = farmHeldTotal(u)) j["heldBolts"] = held;   // free Bolts waiting for a check (ServerFarm.cpp)
    j["playEarnedToday"] = u.playDay == today ? u.playEarned : 0;
    j["uploadsLeft"] = isVerified(u) ? -1
                     : Online::kDailyUploadsUnverified - (u.uploadDay == today ? u.uploadsToday : 0);
    j["publicModelsLeft"] = publicModelsLeft(u);
    j["owned"] = json(u.owned);
    j["avatar"] = u.avatar;
    // Banned: what for and until when (the app and the site show a ban screen).
    if (u.banned) {
        const char* title = Online::banReasonTitle(u.banReason);
        j["ban"] = {{"reason", u.banReason}, {"title", title ? title : "Breaking the rules"}, {"note", u.banNote},
                    {"at", u.bannedAt}, {"until", u.bannedUntil}, {"appeal", myAppeal(u)}, {"canAppeal", canAppeal(u)}};
    } else {
        j["ban"] = nullptr;
    }
    // Staff warnings not seen yet (shown once, until "I understand").
    json warn = json::array();
    if (u.warnings.is_array())
        for (const json& w : u.warnings) {
            if (!w.is_object() || w.value("seen", false)) continue;
            const char* title = Online::banReasonTitle(w.value("reason", std::string()));
            warn.push_back({{"id", w.value("id", std::string())}, {"reason", w.value("reason", std::string())},
                            {"title", title ? title : "Breaking the rules"}, {"note", w.value("note", std::string())},
                            {"at", w.value("at", 0LL)}});
        }
    j["warnings"] = warn;
    j["warningCount"] = u.warnings.is_array() ? u.warnings.size() : 0;
    return j;
}

 // Upload review (worker/server.js has the same): new decals, sounds and T-shirts from creators
// who aren't Verified wait for staff (meta "review": "pending" or "rejected"). Until then only
// the creator and staff can see them.
static bool reviewedKind(const std::string& kind) { return kind == "decal" || kind == "audio" || kind == "tshirt"; }
// Things with a version history (worker/server.js CREATION_KINDS): games and your own creations.
static bool versionedKind(const std::string& kind) {
    return kind == "game" || kind == "audio" || kind == "model" || kind == "decal" || kind == "plugin" || kind == "animation";
}
// Why staff took a game down (worker/game-takedown.js TAKEDOWN_REASONS has the same). "" = not a reason.
static std::string takedownReasonText(const std::string& k) {
    static const std::map<std::string, std::string> reasons = {
        {"misleading", "Empty or misleading game"}, {"inappropriate", "Inappropriate content"}, {"sexual", "Sexual content"},
        {"hate", "Hate speech or discrimination"}, {"harassment", "Harassment or bullying"}, {"extremism", "Violent extremism"},
        {"scam", "Scamming or phishing"}, {"exploit", "Cheating or exploiting"}, {"copyright", "Copyright (a takedown notice)"},
        {"personal", "Sharing personal information"}, {"other", "Breaks the rules"}};
    auto it = reasons.find(k);
    return it != reasons.end() ? it->second : std::string();
}
static std::string reviewOf(const nlohmann::json& meta) { return meta.is_object() ? meta.value("review", std::string()) : std::string(); }

bool GbServer::canSee(const Asset& a, const User& me) const {
    if (reviewOf(a.meta) == "removed" && !isStaff(me)) return false;   // a game staff took down: only staff
    if (!reviewOf(a.meta).empty() && a.creator != me.id && !isStaff(me)) return false;
    if (!Online::hasAccess(a.kind) && a.kind != "game") return true;   // (games: public unless the creator changed it)
    const std::string access = a.meta.value("access", std::string("public"));
    if (access == "public" || a.creator == me.id || isStaff(me)) return true;
    if (access == "friends") return me.friends.count(a.creator) > 0;
    if (access == "testers") return isTester(a, me);   // ServerTesters.cpp
    return false;
}
// Why someone can't play a game (worker/server.js noPlay).
std::string GbServer::noPlayText(const Asset& a) const {
    const std::string review = reviewOf(a.meta);
    if (review == "pending") return "This is waiting for a staff check.";
    if (review == "rejected") return "This didn't pass the staff check.";
    if (review == "removed") return "[ Content Deleted ] This game has been deleted.";   // (a staff take-down, below)
    auto c = m_users.find(a.creator);
    const std::string who = c != m_users.end() ? c->second.name : "the creator";
    const std::string access = a.meta.value("access", std::string("public"));
    if (access == "testers") return "This game is still being tested. Only the people " + who + " picked can play it for now.";
    if (access == "friends") return "Only " + who + "'s friends can play this game.";
    return "This game is private.";
}

json GbServer::uploadsToReview() const {
    std::vector<const Asset*> list;
    for (const auto& [id, a] : m_assets) if (reviewOf(a.meta) == "pending") list.push_back(&a);
    auto when = [](const Asset* a) { return std::max(a->created, a->meta.value("updated", 0LL)); };
    std::sort(list.begin(), list.end(), [&](const Asset* x, const Asset* y) { return when(x) < when(y); });   // oldest first
    json out = json::array();
    for (size_t i = 0; i < list.size() && i < 50; ++i) out.push_back(publicAsset(*list[i]));
    return out;
}

json GbServer::publicAsset(const Asset& a, const User* me) const {
    json j = {{"id", a.id}, {"num", a.num}, {"kind", a.kind}, {"name", a.name}, {"description", a.description},
              {"creator", a.creator}, {"price", a.price}, {"created", a.created}, {"sales", a.sales},
              {"plays", a.plays}, {"size", a.size}, {"meta", a.meta}, {"thumb", a.thumb}, {"icon", a.icon}};
    if (json lim = limitedJson(a); !lim.is_null()) j["limited"] = lim;
    if (a.meta.contains("takedown") && a.meta["takedown"].is_object()) {   // (a staff take-down: what the creator and staff see)
        const json& t = a.meta["takedown"];
        const std::string why = takedownReasonText(t.value("reason", std::string()));
        j["takedown"] = {{"reason", t.value("reason", std::string())}, {"reasonText", why.empty() ? takedownReasonText("other") : why},
                         {"note", t.value("note", std::string())}, {"at", t.value("at", 0LL)}};
        j["meta"].erase("takedown");
    }
    if (me && a.votes.is_object() && !a.votes.empty()) j["myVote"] = a.votes.value(me->id, 0);
    if (Online::hasAccess(a.kind) || a.kind == "game") j["access"] = a.meta.value("access", std::string("public"));
    if (hasVotes(a.kind)) { j["likes"] = a.likes; j["dislikes"] = a.dislikes; }   // games and Library models
    if (a.kind == "game") {
        j["badges"] = a.badges; j["allowGear"] = a.meta.value("allowGear", false); j["favorites"] = a.meta.value("favorites", 0LL);
        j["comments"] = !a.meta.value("commentsOff", false); j["commentCount"] = a.comments.size();
        j["privatePrice"] = a.meta.value("privatePrice", 0LL);
        if (a.meta.contains("lyreto") && a.meta["lyreto"].is_string()) j["lyreto"] = {{"link", a.meta["lyreto"]}};
        if (auto g = m_groups.find(a.meta.value("group", std::string())); g != m_groups.end())
            j["group"] = {{"id", g->second.id}, {"name", g->second.name}, {"color", g->second.color}};
        if (a.meta.value("featured", 0LL) > 0) j["featured"] = true;
        j["rating"] = a.meta.value("rating", std::string());   // content level (ServerRatings.cpp; "" = none yet)
        if (json promo = promoJson(a); !promo.is_null()) j["promo"] = promo;   // promotional text (ServerPromoText.cpp)
        json shots = json::array();
        for (const json& s : a.shots) shots.push_back(s.value("id", std::string()));
        j["shots"] = shots;
    }
    auto it = m_users.find(a.creator);
    j["creatorName"] = it != m_users.end() ? it->second.name : "?";
    j["creatorVerified"] = it != m_users.end() && isVerified(it->second);
    j["creatorStaff"] = it != m_users.end() && isStaff(it->second);
    // Timed items (worker/server.js): off sale from offsaleAt on (0 = for sale for good).
    const long long off = a.meta.is_object() ? a.meta.value("offsaleAt", 0LL) : 0LL;
    j["offsaleAt"] = off;
    j["offsale"] = (a.meta.is_object() && a.meta.value("staffOffsale", false)) || (off > 0 && Online::unixNow() >= off);
    j["staffOffsale"] = a.meta.is_object() && a.meta.value("staffOffsale", false);
    if (a.limited) j["limitedType"] = a.meta.is_object() ? a.meta.value("limitedType", std::string("limited_u")) : std::string("limited_u");
    // Catalog items can be favourited too (item.favorite in ServerItems.cpp), for "Most Favorited".
    if (Online::isCatalogItem(a.kind) || auctionOpen(a, Online::unixNow())) {
        j["favorites"] = a.meta.is_object() ? a.meta.value("favorites", 0LL) : 0LL;
        if (me) j["myFavorite"] = std::find(me->itemFavorites.begin(), me->itemFavorites.end(), a.id) != me->itemFavorites.end();
    }
    // Exclusive items aren't in the catalog; a gift box hands out another item (ServerItems.cpp).
    if (a.meta.is_object() && a.meta.value("exclusive", false)) j["exclusive"] = true;
    if (a.meta.is_object() && !a.meta.value("clubGift", std::string()).empty()) j["clubGift"] = a.meta.value("clubGift", std::string());
    if (json au = auctionJson(a, me); !au.is_null()) j["auction"] = au;
    if (const std::string gift = a.meta.is_object() ? a.meta.value("giftItem", std::string()) : std::string(); !gift.empty()) {
        j["gift"] = true;
        if (me && isStaff(*me)) {   // (staff only: it's a surprise)
            auto g = m_assets.find(gift);
            j["giftItem"] = {{"id", gift}, {"num", g != m_assets.end() ? g->second.num : 0}, {"name", g != m_assets.end() ? g->second.name : std::string("?")}};
        }
    }
    if (const std::string review = reviewOf(a.meta); !review.empty()) {
        j["review"] = review;
        j["reviewNote"] = a.meta.value("reviewNote", std::string());
    }
    licenseJson(a, j);   // license + how-to note (ServerLicenses.cpp)
    return j;
}

// ---------------------------------------------------------------------------
// The requests themselves
// ---------------------------------------------------------------------------

json GbServer::op(const std::string& name, User& me, const json& args) {
    const long long now = Online::unixNow();
    const std::string today = Online::utcDay(now);
    auto str = [&](const char* k) { return args.contains(k) && args[k].is_string() ? args[k].get<std::string>() : std::string(); };
    auto num = [&](const char* k) { return args.contains(k) && args[k].is_number() ? args[k].get<long long>() : 0LL; };
    if (me.userId > 0) subsTick(me);   // ServerSubs.cpp: renew supporter months that ran out

    // --- Account -----------------------------------------------------------
    if (name == "hello") {
        std::string n = Online::cleanText(str("name"), 20);
        if (me.userId > 0) n = me.username;   // signed up: your name is your username
        if (!n.empty()) {
            if ((Account::nameIsReserved(n) && !isOfficial(me)) || TextFilter::changes(n)) n = "Player";
            me.name = n;
        }
        // Badges this player got offline (with a code) come along for the ride.
        if (args.contains("grants") && args["grants"].is_array())
            for (const auto& g : args["grants"])
                if (g.is_array() && g.size() == 2 && g[0].is_string() && g[1].is_string() &&
                    Online::grantValid(Account::officialId(), g[0], me.id, g[1]))
                    me.grants[g[0].get<std::string>()] = g[1].get<std::string>();
        saveUsers();
        json r = okay();
        r["me"] = meJson(me);
        r["server"] = {{"name", m_opts.name}, {"protocol", Online::kProtocol}, {"official", Account::officialId()}};
        return r;
    }
    if (name == "people.list") {   // someone's friends / following / followers (worker/server.js)
        User* u = findPerson(str("user"));
        if (!u || u->userId == 0) return fail("There's no account with that ID on this server.");
        std::string which = str("which");
        if (which != "following" && which != "followers") which = "friends";
        const std::set<std::string>& ids = which == "following" ? u->following : which == "followers" ? u->followers : u->friends;
        std::vector<const User*> all;
        for (const std::string& id : ids)
            if (auto it = m_users.find(id); it != m_users.end() && it->second.userId > 0) all.push_back(&it->second);
        std::sort(all.begin(), all.end(), [](const User* a, const User* b) { return a->userId < b->userId; });
        const long long offset = std::max(0LL, num("offset"));
        const long long limit = args.contains("limit") ? std::clamp(num("limit"), 1LL, 100LL) : 60;
        json people = json::array();
        for (size_t i = (size_t)offset; i < all.size() && (long long)people.size() < limit; ++i) {
            json p = publicUser(*all[i]);
            p["avatar"] = all[i]->avatar;
            p["online"] = presence(me, *all[i])["online"];
            people.push_back(p);
        }
        json r = okay();
        r["user"] = publicUser(*u);
        r["which"] = which;
        r["total"] = all.size();
        r["people"] = people;
        return r;
    }
    if (name == "profile") {
        std::string want = str("id");
        User* u = !want.empty() && want.size() < 12 && std::all_of(want.begin(), want.end(), ::isdigit)
                      ? findUserId(std::atoll(want.c_str())) : findPerson(want);   // user number, account key or name
        if (!u || u->userId == 0) return fail("There's no account with that ID on this server.");
        // Accounts banned for good (and deleted ones) show "[ Content Deleted ]" to everyone but staff,
        // who still see the profile, marked deleted. Timed bans stay visible.
        const bool deleted = (u->banned && !u->bannedUntil) || u->name == "Deleted user";
        if (deleted && !isStaff(me)) {
            json r = fail("USER_DELETED: [ Content Deleted ] \xE2\x80\x94 This user has been deleted.");
            r["code"] = "USER_DELETED";
            return r;
        }
        json r = okay();
        r["user"] = publicUser(*u);
        r["user"]["badges"] = badgesOf(*u);
        r["user"]["avatar"] = u->avatar;
        if (deleted) r["user"]["deleted"] = true;   // (only staff get here)
        r["background"] = backgroundOf(*u);   // ServerBackgrounds.cpp
        json made = json::array();
        for (const auto& [id, a] : m_assets) if (a.creator == u->id && canSee(a, me)) made.push_back(publicAsset(a));   // (like the worker: what the viewer can see)
        r["creations"] = made;
        json groups = json::array();
        for (const Group* g : groupsOf(u->id)) {
            json pg = publicGroup(*g);
            pg["role"] = rankIn(*g, u->id).value("name", std::string("Member"));
            groups.push_back(pg);
        }
        r["groups"] = groups;
        r["friendCount"] = u->friends.size();
        r["followerCount"] = u->followers.size();
        r["followingCount"] = u->following.size();
        r["isFollowing"] = me.following.count(u->id) > 0;
        r["blocked"] = std::find(me.blocked.begin(), me.blocked.end(), u->id) != me.blocked.end();
        r["friendship"] = u->id == me.id ? "self" : me.friends.count(u->id) ? "friends"
                        : me.friendOut.count(u->id) ? "sent" : me.friendIn.count(u->id) ? "received" : "none";
        // Like a Roblox profile: what they're wearing, some friends, visits to their games.
        // (friends get theirs too, so their little pictures are dressed)
        auto wornItems = [&](const User& who) {
            json out = json::array();
            if (who.avatar.is_object() && who.avatar.contains("wearing") && who.avatar["wearing"].is_array())
                for (const auto& id : who.avatar["wearing"])
                    if (id.is_string())
                        if (json w = wearableJson(id.get<std::string>()); !w.is_null()) out.push_back(w);
            return out;
        };
        r["wearing"] = wornItems(*u);
        json friends = json::array();
        for (const std::string& fid : u->friends) {
            if (friends.size() >= 9) break;
            auto it = m_users.find(fid);
            if (it == m_users.end()) continue;
            json f = publicUser(it->second);
            f["avatar"] = it->second.avatar;
            f["online"] = presence(me, it->second)["online"];
            f["wearing"] = wornItems(it->second);
            friends.push_back(f);
        }
        r["friends"] = friends;
        {
            json pr = presence(me, *u);
            r["online"] = pr["online"];
            r["playing"] = pr["playing"];
        }
        long long visits = 0;
        for (const auto& [id, a] : m_assets) if (a.creator == u->id && a.kind == "game") visits += a.plays;
        r["placeVisits"] = visits;
        r["indexable"] = u->privacySearch == "everyone";   // they let search engines show this profile (worker/seo.js)
        // Game badges (made by creators, earned in games), newest first.
        json gameBadges = json::array();
        for (const json& e : u->gameBadges) {
            if (!e.is_array() || e.size() < 3) continue;
            auto g = findAsset(e[1].get<std::string>());
            if (g == m_assets.end()) continue;
            for (const json& b : g->second.badges)
                if (b.value("id", std::string()) == e[0].get<std::string>())
                {
                    json one = {{"id", b["id"]}, {"name", b["name"]}, {"description", b["description"]},
                                {"color", b["color"]}, {"game", g->first}, {"gameName", g->second.name}, {"earned", e[2]}};
                    gameBadges.insert(gameBadges.begin(), one);
                }
        }
        r["gameBadges"] = gameBadges;
        r["blurb"] = u->blurb;
        r["playtime"] = playtimeJson(*u);   // ServerCloseFriends.cpp
        r["status"] = u->posts.is_array() && !u->posts.empty() ? u->posts[0] : json();
        r["playerBadges"] = playerBadgesOf(*u);
        r["allPlayerBadges"] = allPlayerBadges();
        r["achievements"] = achievementsOf(*u);
        {   // their inventory (the first few; profile.inventory has the rest), unless they hid it
            const bool canSee = seesInventory(me, *u);
            json owns = canSee ? inventoryOf(*u, "all", me) : json::array();
            json first = json::array();
            for (size_t i = 0; i < owns.size() && i < 12; ++i) first.push_back(owns[i]);
            r["inventory"] = {{"hidden", !canSee}, {"total", owns.size()}, {"items", first}};
        }
        r["levels"] = levelsProfile(*u, me);   // level, showcase, wall settings (ServerLevels.cpp)
        if (json plaques = linePlaques(*u); !plaques.is_null()) r["plaques"] = plaques;   // Assembly Line plaques (ServerAssemblyLine.cpp)
        r["cosmetics"] = shownCosmetics(*u);   // profile rewards they show (ServerCosmetics.cpp)
        return r;
    }
    if (name == "profile.inventory") {   // everything someone owns (catalog items, games, audio...), a page at a time (worker/server.js)
        std::string want = str("id");
        User* u = !want.empty() && want.size() < 12 && std::all_of(want.begin(), want.end(), ::isdigit)
                      ? findUserId(std::atoll(want.c_str())) : findPerson(want);
        if (!u || u->userId == 0) return fail("There's no account with that ID on this server.");
        json r = okay();
        r["user"] = publicUser(*u);
        if (!seesInventory(me, *u)) {
            r["hidden"] = true; r["cat"] = "all"; r["total"] = 0; r["counts"] = json::object(); r["items"] = json::array();
            return r;
        }
        static const char* kCats[] = {"all", "accessories", "hats", "hair", "faceacc", "neck", "shoulder", "waist",
                                      "clothing", "shirts", "tshirts", "pants", "body", "faces", "heads", "bodyparts", "bundles", "gear",
                                      "emotes", "emote", "animpacks", "creations", "games", "audio", "models", "decals", "plugins",
                                      "animations", "limited"};
        std::string cat = "all";
        json counts = json::object();
        for (const char* c : kCats) {
            counts[c] = inventoryOf(*u, c, me).size();
            if (str("cat") == c) cat = c;
        }
        const json list = inventoryOf(*u, cat, me);
        const long long offset = std::max(0LL, num("offset"));
        const long long limit = args.contains("limit") ? std::clamp(num("limit"), 1LL, 100LL) : 60;
        json items = json::array();
        for (size_t i = (size_t)offset; i < list.size() && (long long)items.size() < limit; ++i) items.push_back(list[i]);
        r["hidden"] = false; r["cat"] = cat; r["total"] = list.size(); r["counts"] = counts; r["items"] = items;
        return r;
    }
    if (name == "users.search") {
        // Anyone can look people up by name (or the start of their account ID).
        std::string q = lower(Online::cleanText(str("query"), 64));
        if (!q.empty() && q[0] == '#') q.erase(0, 1);            // "#12" = user 12
        if (!q.empty() && q[0] == '@') q.erase(0, 1);            // "@name" = username
        long long wantId = !q.empty() && q.size() < 12 && std::all_of(q.begin(), q.end(), ::isdigit) ? std::atoll(q.c_str()) : -1;
        // No name typed: show who's been around lately. Only signed-up accounts show up.
        std::vector<const User*> found;
        for (const auto& [id, u] : m_users)
            if (!u.banned && u.userId > 0 &&
                (q.empty() || u.userId == wantId || lower(u.name).find(q) != std::string::npos ||
                 lower(u.username).find(q) != std::string::npos) &&
                peopleShown(str("show"), u, me))   // the People page's tabs (ServerGroupPages.cpp)
                found.push_back(&u);
        // Exact matches first, then Verified people, then the most recently seen.
        std::sort(found.begin(), found.end(), [&](const User* a, const User* b) {
            bool ea = lower(a->username) == q || a->userId == wantId, eb = lower(b->username) == q || b->userId == wantId;
            if (ea != eb) return ea;
            bool va = isVerified(*a), vb = isVerified(*b);
            if (va != vb) return va;
            return a->lastSeen > b->lastSeen;
        });
        json list = json::array();
        for (const User* u : found) {
            if (list.size() >= 50) break;
            list.push_back(personCard(*u, me));   // with avatars and levels (ServerGroupPages.cpp)
        }
        json r = okay(); r["users"] = list; return r;
    }
    if (name.rfind("account.", 0) == 0) return accountOp(name, me, args);
    if (name.rfind("support.", 0) == 0) return supportOp(name, me, args);
    if (name.rfind("connect.", 0) == 0) return connectOp(name, me, args);
    if (name.rfind("groups.", 0) == 0) return groupOp(name, me, args);
    if (name.rfind("forum.", 0) == 0) return forumOp(name, me, args);
    if (name.rfind("friends.", 0) == 0 || name.rfind("follow.", 0) == 0) return friendOp(name, me, args);
    if (name.rfind("servers.", 0) == 0) return serverOp(name, me, args);
    if (name.rfind("data.", 0) == 0) return dataOp(name, me, args);
    if (name.rfind("msg.", 0) == 0) return msgOp(name, me, args);
    if (name.rfind("mem.", 0) == 0) return memOp(name, me, args);
    if (name.rfind("call.", 0) == 0 || name == "chat.inbox" || name == "chat.bridge" || name == "chat.unbridge" || name == "presence.set") return chatOp(name, me, args);
    if (name == "http.request" || name == "game.secrets" || name == "game.secretSet" || name == "game.secretRemove") return webOp(name, me, args);
    if (name == "learn.progress.get" || name == "learn.progress.save") {
        if (me.userId <= 0) return fail("Sign in to sync Studio Learn progress.");
        static const std::set<std::string> lessonIds = {"first-build", "make-it-move", "tiny-obby", "first-script", "light-up-scene", "publish-first-game", "meet-explorer", "properties-panel", "copy-group-organize", "color-materials", "shape-world", "spawn-into-action", "collision-course", "connect-parts", "sound-check", "first-gui", "make-things-happen", "remember-values", "find-fix-bugs", "build-test-improve"};
        if (name == "learn.progress.get") {
            json completed = json::array();
            std::set<std::string> unique;
            if (me.learnProgress.is_object() && me.learnProgress.contains("completed") && me.learnProgress["completed"].is_array()) {
                for (const auto& value : me.learnProgress["completed"]) if (value.is_string()) {
                    const std::string id = value.get<std::string>();
                    if (lessonIds.count(id) && unique.insert(id).second) completed.push_back(id);
                }
            }
            std::string current;
            if (me.learnProgress.is_object() && me.learnProgress.contains("current") && me.learnProgress["current"].is_string()) {
                const std::string id = me.learnProgress["current"].get<std::string>();
                if (lessonIds.count(id)) current = id;
            }
            int step = me.learnProgress.is_object() && me.learnProgress.contains("step") && me.learnProgress["step"].is_number_integer()
                ? std::clamp(me.learnProgress["step"].get<int>(), 0, 2) : 0;
            const bool practice = me.learnProgress.is_object() && me.learnProgress.contains("practice") &&
                me.learnProgress["practice"].is_boolean() && me.learnProgress["practice"].get<bool>();
            long long updatedAt = me.learnProgress.is_object() && me.learnProgress.contains("updatedAt") &&
                me.learnProgress["updatedAt"].is_number_integer()
                ? std::max(0LL, me.learnProgress["updatedAt"].get<long long>()) : 0LL;
            json r = okay(); r["progress"] = {{ "completed", completed }, { "current", current }, { "step", step }, { "practice", practice }, { "updatedAt", updatedAt }}; return r;
        }
        if (!args.contains("completed") || !args["completed"].is_array() || args["completed"].size() > 20)
            return fail("Studio Learn progress must contain a list of up to 20 completed lessons.");
        json completed = json::array();
        std::set<std::string> unique;
        if (me.learnProgress.is_object() && me.learnProgress.contains("completed") && me.learnProgress["completed"].is_array()) {
            for (const auto& value : me.learnProgress["completed"]) if (value.is_string()) {
                const std::string id = value.get<std::string>();
                if (lessonIds.count(id) && unique.insert(id).second) completed.push_back(id);
            }
        }
        for (const auto& value : args["completed"]) {
            if (!value.is_string() || !lessonIds.count(value.get<std::string>()))
                return fail("Studio Learn progress contains an unknown lesson.");
            if (unique.insert(value.get<std::string>()).second) completed.push_back(value);
        }
        if (args.contains("current") && !args["current"].is_string())
            return fail("Studio Learn current lesson must be a lesson ID.");
        if (args.contains("step") && (!args["step"].is_number_integer() || args["step"].get<int>() < 0 || args["step"].get<int>() > 2))
            return fail("Studio Learn step must be between 0 and 2.");
        if (args.contains("practice") && !args["practice"].is_boolean())
            return fail("Studio Learn practice phase must be a boolean.");
        if (args.contains("updatedAt") && (!args["updatedAt"].is_number_integer() || args["updatedAt"].get<long long>() < 0))
            return fail("Studio Learn update timestamp must be a non-negative integer.");
        const long long previousUpdatedAt = me.learnProgress.is_object() && me.learnProgress.contains("updatedAt") &&
            me.learnProgress["updatedAt"].is_number_integer()
            ? std::max(0LL, me.learnProgress["updatedAt"].get<long long>()) : 0LL;
        const long long serverNow = Online::unixNow();
        const long long incomingUpdatedAt = args.contains("updatedAt")
            ? std::min(args["updatedAt"].get<long long>(), serverNow + 300) : previousUpdatedAt;
        const bool acceptResume = !args.contains("updatedAt") || incomingUpdatedAt >= previousUpdatedAt;
        const std::string requestedCurrent = args.value("current", std::string());
        const int requestedStep = args.value("step", 0);
        if (!requestedCurrent.empty() && !lessonIds.count(requestedCurrent))
            return fail("Studio Learn progress contains an unknown current lesson.");
        const std::string storedCurrent = me.learnProgress.is_object() && me.learnProgress.contains("current") &&
            me.learnProgress["current"].is_string() && lessonIds.count(me.learnProgress["current"].get<std::string>())
            ? me.learnProgress["current"].get<std::string>() : std::string();
        const int storedStep = me.learnProgress.is_object() && me.learnProgress.contains("step") &&
            me.learnProgress["step"].is_number_integer() ? std::clamp(me.learnProgress["step"].get<int>(), 0, 2) : 0;
        const bool storedPractice = me.learnProgress.is_object() && me.learnProgress.contains("practice") &&
            me.learnProgress["practice"].is_boolean() && me.learnProgress["practice"].get<bool>();
        // (no practice given: keep it only for the same lesson, like worker/server.js)
        const bool requestedPractice = args.contains("practice") ? args["practice"].get<bool>() : storedPractice && requestedCurrent == storedCurrent;
        const std::string current = acceptResume ? requestedCurrent : storedCurrent;
        const int step = acceptResume ? requestedStep : storedStep;
        const bool practice = acceptResume ? requestedPractice : storedPractice;
        const long long updatedAt = std::max(serverNow, std::max(previousUpdatedAt, incomingUpdatedAt));
        me.learnProgress = {{ "completed", completed }, { "current", current }, { "step", step }, { "practice", practice }, { "updatedAt", updatedAt }};
        saveUsers();
        json r = okay(); r["progress"] = me.learnProgress; return r;
    }
    if (name.rfind("roadmap.", 0) == 0) return roadmapOp(name, me, args);
    if (name.rfind("banlist.", 0) == 0 || name == "game.banLists" || name == "game.ban" || name == "game.letIn") return banListOp(name, me, args);   // ServerBanLists.cpp
    // Launchpad (worker/launchpad.js) is a staff-run program on the main website only.
    if (name.rfind("launchpad.", 0) == 0) {
        if (name == "launchpad.games") { json r = okay(); r["games"] = json::array(); return r; }
        return fail("Launchpad is only on the main Guts&Bolts website.");
    }
    // Other main-website-only features (they need its AI, Stripe or cloud relay): a clear answer
    // instead of "doesn't know how". worker/server.js has the real ones; worker/test/server-op-parity
    // checks every request it handles is handled or answered here.
    if (name.rfind("ai.", 0) == 0) return fail("Fyxa's AI features only run on the main Guts&Bolts server (gutsandbolts.net), not on this one.");
    if (name.rfind("team.", 0) == 0) return fail("Cloud Team Create only runs on the main Guts&Bolts server (gutsandbolts.net), not on this one.");
    if (name == "club.manage") return fail("Boltworks Club payments are only on the main Guts&Bolts server (gutsandbolts.net).");
    // Linking Discord for the bot's roles (worker/discord-link.js) needs the Cloudflare Worker's timer and address.
    if (name.rfind("discord.", 0) == 0) return fail("Linking Discord is only on the main Guts&Bolts server (gutsandbolts.net).");
    if (name == "staff.database.stats") return fail("Database diagnostics are only on the main Guts&Bolts server.");
    if (name == "profile.background") return backgroundOp(me, args);   // ServerBackgrounds.cpp
    if (name.rfind("experiments.", 0) == 0 || name == "analytics.log") return experimentsOp(name, me, args);   // ServerExperiments.cpp
    if (name.rfind("journeys.", 0) == 0) return journeysOp(name, me, args);   // ServerJourneys.cpp
    if (name == "game.promo") return promoTextOp(me, args);   // ServerPromoText.cpp
    if (name.rfind("share.", 0) == 0) return shareOp(name, me, args);   // ServerShareLinks.cpp
    if (name == "game.rating" || name == "game.rate" || name == "rating.limit") return ratingOp(name, me, args);   // ServerRatings.cpp
    if (name == "asset.license" || name == "asset.licenses") return licenseOp(name, me, args);   // ServerLicenses.cpp
    if (name.rfind("art.", 0) == 0) return artOp(name, &me, args);   // ServerArt.cpp
    if (name.rfind("audio.", 0) == 0) return audioOp(name, &me, args);   // ServerAudio.cpp
    if (name.rfind("paste.", 0) == 0) return pasteOp(name, &me, args);   // ServerPaste.cpp
    if (name.rfind("feedback.", 0) == 0) return feedbackOp(name, me, args);   // ServerGameFeedback.cpp
    if (name.rfind("sub.", 0) == 0) return subOp(name, me, args);   // ServerSubs.cpp
    if (name.rfind("job.", 0) == 0) return jobOp(name, me, args);   // ServerJobs.cpp
    if (name.rfind("calendar.", 0) == 0) return calendarOp(name, &me, args);   // ServerCalendar.cpp
    if (name.rfind("jam.", 0) == 0) return jamOp(name, &me, args);   // ServerJams.cpp
    if (name.rfind("missions.", 0) == 0) return missionsOp(name, me, args);   // ServerMissions.cpp
    if (name.rfind("tourney.", 0) == 0) return tourneyOp(name, &me, args);   // ServerTournaments.cpp
    if (name.rfind("watch.", 0) == 0) return watchOp(name, me, args);   // ServerWatchParties.cpp
    if (name.rfind("space.", 0) == 0) return spaceOp(name, &me, args);   // ServerSpaces.cpp
    if (name.rfind("con.", 0) == 0) return conOp(name, &me, args);   // ServerConvention.cpp
    if (name.rfind("discover.", 0) == 0 || name.rfind("gamelist.", 0) == 0) return discoverOp(name, me, args);   // ServerDiscover.cpp
    if (name == "search.all") return siteSearchOp(name, me, args);   // ServerSiteSearch.cpp
    if (name.rfind("press.", 0) == 0) return pressOp(name, &me, args);   // ServerPress.cpp
    if (name.rfind("image.", 0) == 0) return imageOp(name, &me, args);   // ServerImage.cpp
    if (name.rfind("board.", 0) == 0) return kanbanOp(name, &me, args);   // ServerBoards.cpp
    if (name.rfind("wall.", 0) == 0 || name == "levels.me" || name == "showcase.set") return levelsOp(name, me, args);   // ServerLevels.cpp
    if (name == "line.get" || name == "line.collect") return lineOp(name, me, args);   // ServerAssemblyLine.cpp
    if (name == "cosmetics.get" || name == "cosmetics.equip") return cosmeticsOp(name, me, args);   // ServerCosmetics.cpp
    if (name.rfind("leaders.", 0) == 0) return leadersOp(name, args);   // ServerLeaderboards.cpp
    if (name.rfind("video.", 0) == 0) return videoOp(name, &me, args);   // ServerVideo.cpp
    if (name.rfind("stream.", 0) == 0) return streamOp(name, &me, args);   // ServerStream.cpp
    if (name.rfind("academy.", 0) == 0) return academyOp(name, &me, args);   // ServerAcademy.cpp
    if (name == "notes.prefs" || name == "notes.mute") return notifyPrefsOp(name, me, args);   // ServerNotifyPrefs.cpp
    if (name == "creator.earnings") return earningsOp(me);   // ServerEarnings.cpp
    if (name == "asset.view") return assetViewOp(me, args);   // ServerDashboard.cpp
    if (name == "game.testers" || name == "game.addTester" || name == "game.removeTester" || name == "game.testerNote" || name == "game.amTester")
        return testerOp(name, me, args);   // ServerTesters.cpp
    // Fyxa in the cloud (worker/fyxa-cloud.js) needs Cloudflare's AI, which this server doesn't have.
    // Its daily limits only matter where there's an AI to answer, so here it just says so.
    if (name.rfind("fyxacloud.", 0) == 0 || name == "admin.fyxaCloud")
        return fail("Fyxa in the cloud isn't set up on this server. Fyxa on your own computer (Ollama) works.");
    if (name.rfind("gamelog.", 0) == 0) return gameLogOp(name, me, args);   // ServerExtras.cpp
    if (name.rfind("events.", 0) == 0) return eventsOp(name, me, args);
    if (name.rfind("block.", 0) == 0 || name.rfind("report.", 0) == 0) return safetyOp(name, me, args);
    if (name.rfind("appeal.", 0) == 0) return appealOp(name, me, args);
    if (name.rfind("outfit.", 0) == 0 || name.rfind("message.", 0) == 0 || name.rfind("party.", 0) == 0 || name.rfind("notes.", 0) == 0 || name == "game.favorite" || name == "games.mine" || name.rfind("comments.", 0) == 0 ||
        name == "profile.set" || name == "feed.list")
        return socialOp(name, me, args);
    if (name.rfind("item.", 0) == 0 || name.rfind("resale.", 0) == 0 || name.rfind("trade.", 0) == 0 || name.rfind("auction.", 0) == 0 ||
        name.rfind("updates.", 0) == 0 || name.rfind("shots.", 0) == 0 || name == "game.vote" || name == "model.vote" || name == "icon.set" || name == "icon.get" || name == "model.access")
        return itemOp(name, me, args);   // ServerItems.cpp
    if (name == "ping") {   // "I'm still here" (for friends' online dots); the answer keeps your account fresh
        json r = okay(); r["me"] = meJson(me); return r;
    }

    // In-game chat translation (worker/server.js chat.translate). The translator is Cloudflare's,
    // so this server only answers when both languages are the same; the apps then show the line as it was said.
    if (name == "chat.translate") {
        static const std::set<std::string> kLangs = {"en", "es", "fr", "de", "it", "pt", "nl", "sv", "da", "no", "fi", "pl",
                                                     "cs", "sk", "hu", "ro", "bg", "el", "ru", "uk", "tr", "ar", "he", "fa",
                                                     "hi", "bn", "id", "ms", "vi", "th", "tl", "zh", "ja", "ko"};
        const std::string text = Online::cleanText(str("text"), 200), from = lower(str("from")), to = lower(str("to"));
        if (text.empty()) return fail("Nothing to translate.");
        if (!kLangs.count(from) || !kLangs.count(to)) return fail("Chat can't be translated between those languages yet.");
        if (from != to) return fail("Chat translation isn't turned on for this server.");
        json r = okay(); r["text"] = TextFilter::filter(text); r["from"] = from; r["to"] = to; return r;
    }

    // --- Your look, and pictures of games --------------------------------------
    if (name == "avatar.set") {
        // Shared by the website and the apps. Colours are 0-255 whole numbers.
        const json a = args.contains("avatar") && args["avatar"].is_object() ? args["avatar"] : json();
        if (a.is_null()) return fail("That avatar looks wrong.");
        auto rgb = [&](const char* k, bool allowNone, json& out) {
            if (!a.contains(k) || !a[k].is_array() || a[k].size() != 3) return false;
            out = json::array();
            bool none = true;
            for (const auto& v : a[k]) { if (!v.is_number_integer()) return false; none = none && v.get<long long>() < 0; }
            for (const auto& v : a[k]) out.push_back(allowNone && none ? -1LL : std::clamp(v.get<long long>(), 0LL, 255LL));
            return true;
        };
        json av = json::object();
        for (const char* part : {"head", "torso", "leftArm", "rightArm", "leftLeg", "rightLeg"}) {
            json c;
            if (!rgb(part, false, c)) return fail("That avatar looks wrong.");
            av[part] = c;
        }
        av["hat"] = a.contains("hat") && a["hat"].is_number_integer() ? std::clamp(a["hat"].get<long long>(), 0LL, 3LL) : 0LL;
        json hc;
        av["hatColor"] = rgb("hatColor", true, hc) ? hc : json::array({-1, -1, -1});
        json wearing = json::array();
        if (a.contains("wearing") && a["wearing"].is_array())
            for (const auto& w : a["wearing"])
                if (w.is_string() && canWear(me, w.get<std::string>()) && wearing.size() < 12) wearing.push_back(w);
        av["wearing"] = wearing;
        av["updated"] = now;
        BodyScaleRules::choose(a, me.avatar, av);   // sizes, B6 or B15
        me.avatar = av;
        saveUsers();
        json r = okay(); r["me"] = meJson(me); return r;
    }
    if (name == "thumb.set") {
        // A picture of a game (Studio sends one when publishing): a PNG or JPG, up to 400 KB.
        auto it = findAsset(str("id"));
        if (it == m_assets.end()) return fail("That doesn't exist (any more).");
        Asset& a = it->second;
        if (a.creator != me.id && !isStaff(me)) return fail("You can only change pictures of your own things.");
        // Catalog items aren't given pictures (worker/server.js): they're drawn from the item itself.
        // (Emotes and animation packs can't be drawn from a shape: staff give them a render of the move.)
        if (Online::isCatalogItem(a.kind) && !(Online::isEmoteItem(a.kind) && isStaff(me)))
            return fail("Catalog items don't take pictures: they're shown as the item itself.");
        std::string data;
        if (!Online::base64Decode(str("data"), data)) return fail("The picture got scrambled. Try again.");
        bool png = data.size() > 8 && data.compare(0, 4, "\x89PNG") == 0;
        bool jpg = data.size() > 3 && (unsigned char)data[0] == 0xFF && (unsigned char)data[1] == 0xD8;
        if (!png && !jpg) return fail("Pictures must be .png or .jpg.");
        if (data.size() > 400 * 1024) return fail("That picture is too big (the most is 400 KB).");
        if (!writeFile(m_opts.data / "files" / ("thumb-" + a.id), data)) return fail("The server couldn't save that picture.");
        a.thumb = now;
        saveAssets();
        json r = okay(); r["asset"] = publicAsset(a); return r;
    }
    if (name == "thumb.get") {   // (not for things waiting for a staff check, or private ones, unless they're yours)
        auto it = findAsset(str("id"));
        std::string data;
        if (it == m_assets.end() || !it->second.thumb || !canSee(it->second, me) || !readFile(m_opts.data / "files" / ("thumb-" + it->first), data))
            return fail("No picture.");
        json r = okay(); r["data"] = Online::base64Encode(data); return r;
    }

    // --- Bolts --------------------------------------------------------------
    // The Boltworks Club early list (boltworks.json): signing up now gets a discount when memberships start.
    if (name == "boltworks.status") {
        bool registered = false;
        for (const json& x : m_boltworks) if (x.value("id", std::string()) == me.id) registered = true;
        json r = okay();
        r["registered"] = registered;
        r["total"] = m_boltworks.size();
        r["listClosed"] = Online::unixNow() >= 1795564380;
        return r;
    }
    if (name == "club.claim") {
        // "Get it free" on a Boltworks Club item (worker/server.js has the same).
        auto it = findAsset(str("id"));
        if (it == m_assets.end() || !it->second.meta.is_object() || it->second.meta.value("clubGift", std::string()).empty())
            return fail("That isn't a Boltworks Club item.");
        if (me.owned.count(it->second.id)) { json r = okay(); r["me"] = meJson(me); r["already"] = true; return r; }
        if (me.banned) return fail("Banned accounts can't get items.");
        if (!giveClubItems(me, &it->second)) return fail(clubItemNote(it->second));
        json r = okay(); r["me"] = meJson(me); return r;
    }
    if (name == "boltworks.register") {
        json r = okay();
        r["registered"] = true;
        for (const json& x : m_boltworks)
            if (x.value("id", std::string()) == me.id) { r["already"] = true; return r; }
        // The early list closed when paid memberships launched (EARLY_LIST_CLOSED in worker/club-pay.js).
        if (Online::unixNow() >= 1795564380) return fail("The early list closed when memberships launched.");
        m_boltworks.push_back({{"id", me.id}, {"username", me.name}, {"at", Online::unixNow()}});
        writeFile(m_opts.data / "boltworks.json", m_boltworks.dump(1));
        r["already"] = false;
        return r;
    }
    if (name == "bolts.history") {
        json h = json::array();
        size_t from = me.ledger.size() > 100 ? me.ledger.size() - 100 : 0;
        for (size_t i = from; i < me.ledger.size(); ++i) {
            json e = {{"amount", me.ledger[i].amount}, {"reason", me.ledger[i].reason}, {"time", me.ledger[i].time}};
            const std::string& ref = me.ledger[i].ref;   // gifts: "sent" or "got" (worker/server.js has the same)
            if (ref.rfind("giftfor:", 0) == 0) e["gift"] = "sent";
            else if (ref.rfind("giftfrom:", 0) == 0) e["gift"] = "got";
            h.push_back(e);
        }
        json r = okay();
        r["history"] = h;
        r["me"] = meJson(me);
        return r;
    }
    if (name == "bolts.daily") {
        return dailyClaim(me, today);   // 25 Bolts and more for a streak (ServerLevels.cpp)
    }
    if (name == "bolts.play") {
        // The app asks every 5 minutes of play; the server checks the timing and the daily cap.
        if (now - me.lastPlay < 280) return fail("Keep playing!");
        if (me.playDay != today) { me.playDay = today; me.playEarned = 0; }
        me.lastPlay = now;
        eventsPlayed(me);   // minutes towards live events' free items (ServerExtras.cpp)
        if (me.playEarned >= 50) { saveUsers(); return fail("That's all the Bolts from playing for today."); }
        me.playEarned += 5;
        add(me, 5, "Playing games", "play:" + today);
        json r = okay(); r["me"] = meJson(me); r["got"] = 5; return r;
    }
    if (name == "bolts.redeem") {
        // BOLTS-<amount>-<nonce>-<signature>, made by the official account for this account.
        std::string code;
        for (char c : str("code")) if (!std::isspace((unsigned char)c)) code += c;
        std::string head = code.substr(0, 6);
        for (char& ch : head) ch = (char)std::toupper((unsigned char)ch);
        if (head != "BOLTS-") return redeemPromo(me, code);   // a promo code (ServerPromos.cpp)
        size_t a = code.find('-'), b = a == std::string::npos ? a : code.find('-', a + 1),
               c = b == std::string::npos ? b : code.find('-', b + 1);
        if (code.rfind("BOLTS-", 0) != 0 || c == std::string::npos) return fail("That doesn't look like a Bolts code.");
        long long amount = 0;
        try { amount = std::stoll(code.substr(a + 1, b - a - 1)); } catch (...) {}
        std::string cn = code.substr(b + 1, c - b - 1);
        if (amount <= 0 || !Account::verify(Account::officialId(), "gb-bolts:" + std::to_string(amount) + ":" + me.id + ":" + cn,
                                            code.substr(c + 1)))
            return fail("That code isn't valid for your account.");
        if (hasRef(me, "code:" + cn)) return fail("You already used that code.");
        add(me, amount, "Bolts from Guts&Bolts staff", "code:" + cn);
        json r = okay(); r["me"] = meJson(me); r["got"] = amount; return r;
    }

    // --- Staff ---------------------------------------------------------------
    if (name.rfind("admin.", 0) == 0) {
        if (!isStaff(me)) return fail("Only staff can do that.");
        // (a number sent as a number works too)
        std::string toArg = args.contains("to") && args["to"].is_number_integer() ? std::to_string(args["to"].get<long long>()) : str("to");
        User* to = findPerson(toArg);
        // Staff can verify (or give Bolts to) someone who hasn't visited this server yet.
        if (!to && name != "admin.find" && isHex(lower(str("to")), 64, 64)) to = &user(lower(str("to")));
        if (name == "admin.find") {
            std::string q = lower(Online::cleanText(str("query"), 64));
            json list = json::array();
            for (const auto& [id, u] : m_users) {
                if (u.userId <= 0) continue;   // guests have no user number and shouldn't fill the list
                if (list.size() >= 40) break;
                const std::string digits = !q.empty() && q[0] == '#' ? q.substr(1) : q;
                const bool isNum = !digits.empty() && digits.size() <= 11 && std::all_of(digits.begin(), digits.end(), ::isdigit);
                if (q.empty() || (isNum && u.userId == std::atoll(digits.c_str())) ||
                    lower(u.name).find(q) != std::string::npos || id.rfind(q, 0) == 0)
                {
                    json j = publicUser(u);
                    j["badges"] = badgesOf(u);   // (so the Staff page can show and take away badges)
                    if (const long long n = farmLinkedCount(u)) j["linked"] = n;   // other accounts on its device/network (ServerFarm.cpp)
                    list.push_back(j);
                }
            }
            json r = okay(); r["users"] = list; return r;
        }
        if (name == "admin.uploads") { json r = okay(); r["uploads"] = uploadsToReview(); return r; }
        if (name == "admin.review") {
            auto it = findAsset(str("id"));
            if (it == m_assets.end() || reviewOf(it->second.meta).empty() || reviewOf(it->second.meta) == "removed")
                return fail("That isn't waiting for a check any more.");   // (a taken-down game comes back with admin.restore)
            Asset& a = it->second;
            const bool ok = args.value("ok", false) == true;
            if (ok) { a.meta.erase("review"); a.meta.erase("reviewNote"); }
            else { a.meta["review"] = "rejected"; a.meta["reviewNote"] = Online::cleanText(str("note"), 200); }
            const std::string note = a.meta.value("reviewNote", std::string());
            notify(findUser(a.creator), "upload", ok ? a.name + " passed the staff check. Everyone can see it now."
                   : a.name + " didn't pass the staff check." + (note.empty() ? "" : " Staff said: \"" + note + "\""), a.id);
            a.meta["reviewedBy"] = me.id;
            staffDid(me, "review", std::string(ok ? "Passed " : "Rejected ") + Online::kindTitle(a.kind) + " \"" + a.name + "\"" +
                     (note.empty() ? "" : " (\"" + note + "\")"), a.creator);
            saveAssets();
            json r = okay(); r["uploads"] = uploadsToReview(); return r;
        }
        if (name == "admin.reports") {
            json r = okay(); r["reports"] = reportsJson(str("status") == "closed" ? "closed" : "open"); return r;
        }
        if (name == "admin.closeReport") return closeReport(me, str("id"), str("outcome"));
        if (name == "admin.closeReports") return closeReports(me, args.contains("ids") ? args["ids"] : json::array(), str("outcome"));
        if (name == "admin.appeals") {
            json r = okay(); r["appeals"] = appealsJson(str("status") == "closed" ? "closed" : "open"); return r;
        }
        if (name == "admin.answerAppeal") return answerAppeal(me, args);
        if (name == "admin.tickets") {
            json r = okay(); r["tickets"] = ticketsJson(str("status") == "closed" ? "closed" : "open"); return r;
        }
        if (name == "admin.replyTicket" || name == "admin.ticketReset" || name == "admin.closeTicket") return ticketAdminOp(name, me, args);
        if (name == "admin.mailStatus") {   // (the Staff page's Email box)
            json r = okay();
            r["mail"] = {{"service", ""}, {"from", ""}, {"on", false}, {"problem", "This server can't send email."}, {"last", nullptr}};
            return r;
        }
        if (name == "admin.mailTest") return fail("This server can't send email.");
        if (name == "admin.connectApps" || name == "admin.connectSecret") return connectAdmin(name, me, args);
        // Featured games (worker/server.js has the same): staff pick games for the Featured row.
        if (name == "admin.feature") {
            auto it = findAsset(str("id"));
            if (it == m_assets.end() || it->second.kind != "game") return fail("That game doesn't exist (any more).");
            Asset& a = it->second;
            const bool on = args.value("on", true) != false;
            if (on && a.meta.value("access", std::string("public")) != "public") return fail("Only public games can be featured.");
            if (on && a.meta.value("featured", 0LL) <= 0) {
                notify(findUser(a.creator), "featured", "Your game " + a.name + " is featured! Everyone sees it on the home page now.", a.id);
                a.meta["featured"] = Online::unixNow();
            } else if (!on) a.meta.erase("featured");
            staffDid(me, "feature", std::string(on ? "Featured" : "Unfeatured") + " the game \"" + a.name + "\"", a.creator);
            saveAssets();
            json r = okay(); r["asset"] = publicAsset(a); return r;
        }
        // Staff take-downs for games (worker/game-takedown.js has the same): the game's review becomes
        // "removed", so only its creator and staff can see or play it; nothing is deleted, and
        // admin.restore puts it back exactly as it was. Both go in the staff log.
        if (name == "admin.takedowns") {
            std::vector<const Asset*> list;
            for (const auto& [id, a] : m_assets)
                if (a.kind == "game" && reviewOf(a.meta) == "removed" && a.meta.contains("takedown")) list.push_back(&a);
            std::sort(list.begin(), list.end(), [](const Asset* x, const Asset* y) {
                return x->meta["takedown"].value("at", 0LL) > y->meta["takedown"].value("at", 0LL); });
            json games = json::array();
            for (const Asset* a : list) {
                if (games.size() >= 200) break;
                json j = publicAsset(*a, &me);
                const std::string byId = a->meta["takedown"].value("by", std::string());
                auto by = m_users.find(byId);
                j["takenDownBy"] = by != m_users.end() ? json{{"id", by->second.id}, {"userId", by->second.userId}, {"name", by->second.name}}
                                                       : json{{"id", byId}, {"userId", 0}, {"name", "System"}};
                games.push_back(j);
            }
            json r = okay(); r["games"] = games; return r;
        }
        if (name == "admin.takedown" || name == "admin.restore") {
            auto it = findAsset(str("id"));
            if (it == m_assets.end() || it->second.kind != "game") return fail("That game doesn't exist (any more).");
            Asset& a = it->second;
            if (name == "admin.takedown") {
                if (reviewOf(a.meta) == "removed") return fail("That game is already taken down.");
                const std::string reason = str("reason");
                const std::string why = takedownReasonText(reason);
                if (why.empty()) return fail("Pick a reason for taking it down.");
                if (a.meta.value("builtin", false)) return fail("Built-in example games can't be taken down.");
                const std::string note = Online::cleanText(str("note"), 200);
                a.meta["takedown"] = {{"at", Online::unixNow()}, {"by", me.id}, {"reason", reason}, {"note", note},
                                      {"review", reviewOf(a.meta)}, {"reviewNote", a.meta.value("reviewNote", std::string())}};
                a.meta["review"] = "removed";
                a.meta["reviewNote"] = why + (note.empty() ? "" : ": " + note);
                const bool wasFeatured = a.meta.value("featured", 0LL) > 0;
                a.meta.erase("featured");
                notify(findUser(a.creator), "upload", "Staff took down your game " + a.name + " (" + why + ")." +
                       (note.empty() ? "" : " Staff said: \"" + note + "\"") + " Only staff can see it now.", a.id);
                staffDid(me, "takedown", "Took down the game \"" + a.name + "\" (" + why + (note.empty() ? "" : ": \"" + note + "\"") + ")" +
                         (wasFeatured ? " and stopped featuring it" : ""), a.creator);
            } else {
                if (reviewOf(a.meta) != "removed") return fail("That game isn't taken down.");
                const json t = a.meta.value("takedown", json::object());
                const std::string was = t.value("review", std::string());
                if (!was.empty()) { a.meta["review"] = was; a.meta["reviewNote"] = t.value("reviewNote", std::string()); }
                else { a.meta.erase("review"); a.meta.erase("reviewNote"); }
                a.meta.erase("takedown");
                notify(findUser(a.creator), "upload", "Staff put your game " + a.name + " back up. Everyone can see it again.", a.id);
                staffDid(me, "restore", "Put the game \"" + a.name + "\" back up (undid a take-down)", a.creator);
            }
            saveAssets();
            json r = okay(); r["asset"] = publicAsset(a, &me); return r;
        }
        if (name == "admin.log") {   // the newest 200, or just what one person did or had done to them
            std::string who;
            if (!str("user").empty()) {
                User* u = findPerson(str("user"));
                if (!u) return fail("There's no account with that ID on this server.");
                who = u->id;
            }
            json r = okay(); r["log"] = staffLogJson(who); return r;
        }
        if (name.rfind("admin.farm", 0) == 0)
            return farmOp(name, me, args);   // Staff > Linked accounts (ServerFarm.cpp)
        if (name == "admin.promos" || name == "admin.promoMake" || name == "admin.promoStop")
            return isOfficial(me) ? promoAdmin(name, me, args) : fail("Only the official Guts account can do that.");
        if (name == "admin.roadmapSave" || name == "admin.roadmapRemove" || name == "admin.ideaAnswer" || name == "admin.ideaRemove")
            return roadmapAdmin(name, me, args);
        if (name == "admin.eventSave" || name == "admin.eventRemove") return eventsAdmin(name, me, args);
        if (name == "admin.lineRewards" || name == "admin.lineRewardSave") return lineAdmin(name, me, args);   // ServerAssemblyLine.cpp
        if (!to) return fail("There's no account with that ID on this server.");
        if (name == "admin.grant") {
            // The signed badge comes from the app (made with the staff member's own key).
            std::string key = str("key"), sig = str("sig");
            if (!Online::grantValid(Account::officialId(), key, to->id, sig)) return fail("That badge signature isn't valid.");
            if (key == "bwc" || key == "tbc" || key == "obc")   // one Boltworks Club tier at a time
                for (const char* k : {"bwc", "tbc", "obc"}) to->grants.erase(k);
            to->grants[key] = sig;
            if (key == "bwc" || key == "tbc" || key == "obc") giveClubItems(*to);   // their tier's Boltworks Club items
            saveUsers();
            staffDid(me, "badge", "Gave " + to->name + " the " + key + " badge", to->id);
            json r = okay(); r["user"] = publicUser(*to); return r;
        }
        if (name == "admin.revoke") {
            std::string key = str("key");
            if (key != "verified" && key != "partner" && !isOfficial(me)) return fail("Only the official account can take that badge away.");
            to->grants.erase(key);
            saveUsers();
            staffDid(me, "unbadge", "Took the " + key + " badge from " + to->name, to->id);
            json r = okay(); r["user"] = publicUser(*to); return r;
        }
        if (name == "admin.resetName") {
            // A username that isn't allowed (worker/server.js has the same): it becomes "User 5" (their
            // user number). The old name stays reserved so nobody else can take it, but it isn't kept as
            // one of their past names (those show on the profile, and they could switch back to it).
            if (to->userId <= 0) return fail("They haven't signed up, so they have no username.");
            if (isOfficial(*to)) return fail("The staff account is always Guts.");
            if (isStaff(*to) && !isOfficial(me)) return fail("Only the official Guts account can reset a staff member's username.");
            const std::string old = to->username, fresh = "User " + std::to_string(to->userId);
            if (old == fresh) return fail("Their username is already " + fresh + ".");
            to->pastNames.erase(std::remove_if(to->pastNames.begin(), to->pastNames.end(),
                                               [&](const std::string& p) { return lower(p) == lower(old); }),
                                to->pastNames.end());
            m_takenNames.insert(lower(old));
            m_takenNames.insert(lower(fresh));
            to->username = fresh;
            to->name = fresh;
            saveIds();
            notify(to, "rename", "Staff reset your username to " + fresh + " because your old one wasn't allowed.", "");
            staffDid(me, "rename", "Reset the username \"" + old + "\" to " + fresh, to->id);
            saveUsers();
            json r = okay(); r["user"] = publicUser(*to); return r;
        }
        if (!isOfficial(me)) return fail("Only the official Guts account can do that.");
        if (name == "admin.giveBolts") {
            long long amount = num("amount");
            if (amount == 0 || std::llabs(amount) > 10000000) return fail("Pick an amount between 1 and 10,000,000.");
            std::string why = Online::cleanText(str("reason"), 80);
            add(*to, amount, why.empty() ? (amount > 0 ? "Bolts from Guts&Bolts staff" : "Taken by staff") : why,
                "gift:" + Account::randomHex(6));
            staffDid(me, "bolts", (amount > 0 ? "Gave " + to->name + " " + std::to_string(amount) : "Took " + std::to_string(-amount) + " from " + to->name) +
                     " Bolts" + (why.empty() ? "" : " (\"" + why + "\")"), to->id);
            json r = okay(); r["user"] = publicUser(*to); r["bolts"] = balance(*to); return r;
        }
        if (name == "admin.ban") {
            if (std::string problem = setBan(me, *to, args.value("on", true), args); !problem.empty()) return fail(problem);
            json r = okay(); r["user"] = publicUser(*to); return r;
        }
        if (name == "admin.warn") {
            // A warning: they see it (with the reason) next time they open the app or the site.
            std::string reason = str("reason");
            if (!Online::banReasonTitle(reason)) return fail("Pick a reason for the warning.");
            if (!to->warnings.is_array()) to->warnings = json::array();
            to->warnings.push_back({{"id", Account::randomHex(4)}, {"reason", reason},
                                    {"note", Online::cleanText(str("note"), 200)}, {"at", Online::unixNow()}, {"seen", false}});
            while (to->warnings.size() > 30) to->warnings.erase(to->warnings.begin());
            staffDid(me, "warn", "Warned " + to->name + " (" + Online::banReasonTitle(reason) + ")", to->id);
            saveUsers();
            json r = okay(); r["user"] = publicUser(*to); return r;
        }
        return fail("Unknown staff request.");
    }

    // --- Uploads, the catalog and games -------------------------------------------------
    if (name == "upload") {
        std::string kind = str("kind");
        if (!Online::validKind(kind)) return fail("You can't upload that kind of thing.");
        std::string title = say(str("name"), 50);
        if (title.empty()) return fail("Give it a name.");
        std::string desc = say(str("description"), 1000, true);
        const bool verified = isVerified(me);
        if (kind == "gear" && !verified && !isStaff(me)) return fail("Only Verified creators can upload gear.");
        if (Online::isEmoteItem(kind) && !isStaff(me)) return fail("Only Guts&Bolts staff can make emotes and animation packs.");
        if ((kind == "bundle" || kind == "bodypart") && !isStaff(me)) return fail("Only Guts&Bolts staff can make bundles and body parts.");
        if (Online::isAccessory(kind) && !verified && !isStaff(me))
            return fail("Only Verified creators can make hats and accessories. Shirts and pants are open to everyone!");
        long long price = std::clamp(num("price"), 0LL, 1000000LL);
        if (kind == "game" || Online::alwaysFree(kind)) price = 0;   // games, decals and audio are free
        if (price > 0 && !verified) return fail("Only Verified creators can sell things. Upload it for free, or get Verified!");
        if (!verified) {
            if (me.uploadDay != today) { me.uploadDay = today; me.uploadsToday = 0; }
            if (me.uploadsToday >= Online::kDailyUploadsUnverified)
                return fail("You've uploaded " + std::to_string(Online::kDailyUploadsUnverified) +
                            " things today. Come back tomorrow (Verified creators have no limit).");
        }
        std::string data;
        if (!Online::base64Decode(str("data"), data)) return fail("The upload got scrambled. Try again.");
        if (data.size() > Online::maxSize(kind))
            return fail("That's too big (the most is " + (Online::maxSize(kind) >= (1u << 20) ? std::to_string(Online::maxSize(kind) >> 20) + " MB"
                                                                                           : std::to_string(Online::maxSize(kind) >> 10) + " KB") + ").");
        json meta = args.contains("meta") && args["meta"].is_object() ? args["meta"] : json::object();
        if (meta.dump().size() > 4096) return fail("Too much extra information.");
        meta.erase("image");
        meta.erase("model");
        meta.erase("allowGear");
        meta.erase("httpOn");
        meta.erase("review");
        meta.erase("reviewNote");
        meta.erase("color");   // items don't have a colour: hats are Studio models, clothes are template pictures
        meta.erase("style");
        // Extra information only the server or staff set (gift boxes, featuring, ratings, groups,
        // Boltworks Club items, Limiteds...): an upload can't bring its own. Without this, an upload
        // with {giftItem, offsaleAt} handed its creator any item. (worker/server.js SERVER_META is
        // the same list; worker/test/upload-meta-guard.test.mjs checks they match.)
        static const char* const kServerMeta[] = {
            "access", "auction", "award", "builtin", "clubGift", "commentsOff", "exclusive", "favorites", "featured", "giftItem", "group", "limitedType", "lyreto", "offsaleAt", "privatePrice", "promo", "promoLog", "promoOnly", "rating", "ratingAnswers", "ratingLog", "review", "reviewNote", "reviewedBy", "staffOffsale", "takedown", "timedFor", "updated"};
        for (const char* key : kServerMeta) meta.erase(key);
        if (reviewedKind(kind) && !verified && !isStaff(me)) meta["review"] = "pending";
        // A plugin's version ("1.2"), shown in the Library. (worker/server.js has the same.)
        if (kind == "plugin") {
            meta.erase("version");
            if (std::string v = say(str("version"), 20); !v.empty()) meta["version"] = v;
        }
        if (kind == "gear")
            if (std::string problem = Online::gearProblem(data); !problem.empty()) return fail(problem);
        if (Online::isEmoteItem(kind))
            if (std::string problem = Online::emoteProblem(kind, data); !problem.empty()) return fail(problem);
        if (kind == "animation") {   // from Studio's Animation Editor (worker/server.js has the same)
            json anim = json::parse(data, nullptr, false);
            if (!anim.is_object() || anim.value("format", std::string()) != "gbanim" || !anim.contains("clip") || !anim["clip"].is_object())
                return fail("That isn't a Guts&Bolts animation.");
        }
        meta.erase("access");
        if (Online::hasAccess(kind)) meta["access"] = str("access") == "public" ? "public" : "private";   // private unless they ticked "Public"
        // Public models: a few a week, unless you're Verified (worker/server.js publicModelOk).
        if (kind == "model" && !json::accept(data)) return fail("That isn't a Guts&Bolts model.");   // (worker/server.js has the same)
        if (kind == "model" && meta["access"] == "public" && publicModelsLeft(me) == 0) return fail(publicModelLimitText());
        if (Online::isAccessory(kind)) {   // made in Studio's Accessory window
            if (data.empty()) return fail("Make hats and accessories in Studio's Accessory window, then upload them from there.");
            json acc = json::parse(data, nullptr, false);
            // (worker/server.js: `!acc.node`; a missing, empty or false node is no accessory)
            auto truthy = [](const json& v) {
                if (v.is_null()) return false;
                if (v.is_boolean()) return v.get<bool>();
                if (v.is_number()) return v.get<double>() != 0.0;
                if (v.is_string()) return !v.get<std::string>().empty();
                return true;
            };
            if (!acc.is_object() || acc.value("format", std::string()) != "gbaccessory" || !acc.contains("node") || !truthy(acc["node"]))
                return fail("That isn't a Guts&Bolts accessory. Make it in Studio's Accessory window.");
            meta["model"] = true;
        }
        if (kind == "bundle") {   // a pack of items, and maybe a Headless Head (worker/server.js has the same)
            std::vector<std::string> items;
            if (std::string problem = bundleItems(meta.contains("items") ? meta["items"] : json(), items); !problem.empty()) return fail(problem);
            const bool headless = meta.value("headless", false) == true;
            // A new body (Studio's Bundles window) comes in the file: meshes for the rig's parts.
            json body;
            if (meta.value("body", false) == true) {
                json file = json::parse(data, nullptr, false);
                if (!file.is_object() || file.value("format", std::string()) != "gbbundle" || !file.contains("body"))
                    return fail("Make bundles with a new body in Studio's Bundles window.");
                if (std::string problem = Online::bundleBody(file["body"], body); !problem.empty()) return fail(problem);
            }
            if (items.empty() && !headless && body.empty()) return fail("Put at least one item in the bundle (or make it a Headless Head).");
            meta = {{"items", items}};
            if (headless) meta["headless"] = true;
            if (!body.empty()) meta["body"] = true;
            json file = {{"format", "gbbundle"}, {"items", items}, {"headless", headless}};
            if (!body.empty()) file["body"] = std::move(body);
            data = file.dump();
        }
        if (kind == "bodypart") {   // one part of the body on its own (worker/server.js has the same)
            const std::string part = meta.value("bodyPart", std::string());
            if (std::find(std::begin(Online::kBodyParts), std::end(Online::kBodyParts), part) == std::end(Online::kBodyParts))
                return fail("Choose Head, Torso, Left Arm, Right Arm, Left Leg or Right Leg for this body part.");
            json file = json::parse(data, nullptr, false);
            if (!file.is_object() || file.value("format", std::string()) != "gbbundle" || !file.contains("body") || !file["body"].is_object())
                return fail("Body parts must be made in Studio's Bundles window.");
            if (file["body"].size() != 1 || !file["body"].contains(part))
                return fail("A standalone body-part item must contain only its selected body part.");
            json body;
            if (std::string problem = Online::bundleBody(file["body"], body); !problem.empty()) return fail(problem);
            meta = {{"bodyPart", part}};
            data = json{{"format", "gbbundle"}, {"body", std::move(body)}}.dump();
        }
        if (kind == "face") {
            if (!isOfficial(me)) return fail("Only Guts can make faces.");
            // A real PNG header with its size in it, like worker/server.js pngSize.
            if (data.size() <= 24 || data.compare(0, 4, "\x89PNG") != 0) return fail("Faces must be .png pictures (see-through around the face).");
            meta["image"] = true;
            meta["ext"] = "png";
        }
        if (kind == "tshirt") {   // any picture, worn flat on the front of the torso
            bool png = data.size() > 24 && data.compare(0, 8, "\x89PNG\r\n\x1a\n") == 0;
            bool jpg = data.size() > 3 && (unsigned char)data[0] == 0xFF && (unsigned char)data[1] == 0xD8 &&
                       (unsigned char)data[2] == 0xFF;
            if (!png && !jpg) return fail("T-shirts must be .png or .jpg pictures.");
            if (png) {
                auto u = [&](size_t i) { return (uint32_t)(unsigned char)data[i]; };
                uint32_t w = u(16) << 24 | u(17) << 16 | u(18) << 8 | u(19), h = u(20) << 24 | u(21) << 16 | u(22) << 8 | u(23);
                if (w > 1024 || h > 1024) return fail("T-shirt pictures can be at most 1024 x 1024.");
            }
            meta["image"] = true;
            meta["ext"] = png ? "png" : "jpg";
        }
        if (kind == "shirt" || kind == "pants") {   // a clothing template picture
            if (data.empty()) return fail("Pick a picture made from the " + kind + " template.");
            auto u = [&](size_t i) { return (uint32_t)(unsigned char)data[i]; };
            if (data.size() < 24 || data.compare(1, 3, "PNG") != 0)
                return fail("Clothing pictures must be .png files made from the template.");
            uint32_t w = u(16) << 24 | u(17) << 16 | u(18) << 8 | u(19), h = u(20) << 24 | u(21) << 16 | u(22) << 8 | u(23);
            if (w != 585 || h != 559) return fail("Clothing pictures must be 585 x 559 (the template's size).");
            meta["image"] = true;
            meta["ext"] = "png";
        }
        if (kind == "audio") {
            std::string ext = lower(meta.value("ext", std::string()));
            if (ext != "mp3" && ext != "wav" && ext != "ogg" && ext != "flac") return fail("Audio must be .mp3, .wav, .ogg or .flac.");
            if (data.empty()) return fail("That audio file is empty.");
        }
        if (kind == "decal") {
            // Only real pictures: check the first bytes, not just the name.
            bool png = data.size() > 8 && data.compare(0, 8, "\x89PNG\r\n\x1a\n") == 0;
            bool jpg = data.size() > 3 && (unsigned char)data[0] == 0xFF && (unsigned char)data[1] == 0xD8 &&
                       (unsigned char)data[2] == 0xFF;
            if (!png && !jpg) return fail("Decals must be .png or .jpg pictures.");
            meta["ext"] = png ? "png" : "jpg";
            // A picture a player drew in a game (AssetService:PromptPublishImageAsync): free to publish,
            // and it remembers which game it came from. (worker/server.js has the same.)
            if (meta.value("drawing", json()) == json(true)) {
                std::string from = meta.contains("game") && meta["game"].is_string() ? meta["game"].get<std::string>() : "";
                bool good = !from.empty() && from.size() <= 80;
                for (char c : from)
                    if (!std::isalnum((unsigned char)c) && c != '_' && c != '-') good = false;
                json kept = {{"ext", meta["ext"]}, {"drawing", true}};
                if (good) kept["game"] = from;
                meta = kept;
            } else meta.erase("drawing");
        }
        if (kind == "game" && !json::accept(data)) return fail("That isn't a Guts&Bolts game file.");
        if (kind == "game")   // files only on its maker's computer (LocalAssets.h; worker/local-paths.js the same)
            if (std::string problem = LocalAssets::publishProblem(data); !problem.empty()) return fail(problem);
        if (kind == "plugin" && data.empty()) return fail("That plugin is empty.");
        const bool drawing = kind == "decal" && meta.value("drawing", false) == true;
        const long long fee = verified || drawing ? 0 : Online::uploadFee(kind);
        meta.erase("license"); meta.erase("howto");   // (only from the license and howto boxes, checked here: ServerLicenses.cpp)
        if (std::string why = licenseSet(kind, meta, args); !why.empty()) return fail(why);
        if (fee > 0 && balance(me) < fee)
            return fail("Uploading costs " + std::to_string(fee) + " Bolts, and you have " + std::to_string(balance(me)) +
                        ". (It's free for Verified creators.)");

        Asset a;
        a.num = m_nextAssetNum++;
        a.id = std::to_string(a.num);
        m_assetNums[a.id] = a.id;
        saveIds();
        a.kind = kind; a.name = title; a.description = desc; a.creator = me.id;
        a.price = price; a.created = now; a.size = data.size(); a.meta = meta;
        if (!writeFile(blobPath(a.id), data)) return fail("The server couldn't save that file.");
        if (kind == "game") addVersion(a, data, me.id, nullptr);   // version 1 of its history
        m_assets[a.id] = a;
        saveAssets();
        me.owned.insert(a.id);
        if (!verified) me.uploadsToday++;
        if (kind == "model" && meta["access"] == "public") countPublicModel(me);
        if (fee > 0) add(me, -fee, "Upload fee: " + title, "upload:" + a.id);
        else saveUsers();
        log(me.name + " uploaded " + kind + " \"" + title + "\" (" + std::to_string(data.size()) + " bytes)");
        json r = okay(); r["asset"] = publicAsset(a); r["me"] = meJson(me); r["fee"] = fee; return r;
    }
    // --- Game passes: perks a game's creator sells for Bolts (worker/server.js has the same).
    if (name == "pass.create" || name == "pass.edit") {
        const bool creating = name == "pass.create";
        Asset* pass = nullptr;
        if (!creating) {
            auto it = findAsset(str("id"));
            if (it == m_assets.end() || (it->second.kind != "gamepass" && it->second.kind != "devproduct"))
                return fail("That pass doesn't exist (any more).");
            pass = &it->second;
        }
        // Developer products ("devproduct"): like passes, but bought again and again inside the game.
        const bool product = creating ? args.value("product", false) == true : pass->kind == "devproduct";
        const std::string kindName = product ? "devproduct" : "gamepass", what = product ? "product" : "pass",
                          whats = product ? "products" : "passes";
        auto git = findAsset(creating ? str("game") : pass->meta.value("game", std::string()));
        if (git == m_assets.end() || git->second.kind != "game") return fail("That game doesn't exist (any more).");
        const Asset& g = git->second;
        if (g.creator != me.id && !isStaff(me)) return fail("Only the game's creator can make or change its passes.");
        if (creating) {
            int count = 0;
            for (const auto& [id, x] : m_assets) count += x.kind == kindName && x.meta.value("game", std::string()) == g.id;
            if (count >= Online::kMostPasses) return fail("A game can have at most " + std::to_string(Online::kMostPasses) + " " + whats + ".");
        }
        const std::string title = creating || args.contains("name") ? say(str("name"), 50) : pass->name;
        if (title.empty()) return fail("Give the " + what + " a name.");
        const long long price = creating || args.contains("price") ? std::clamp(num("price"), 0LL, 1000000LL) : pass->price;
        if (price > 0 && !isVerified(me) && !isStaff(me))
            return fail("Only Verified creators can sell " + whats + ". Make it free for now, or get Verified!");
        std::string icon;
        if (!str("icon").empty()) {
            if (!Online::base64Decode(str("icon"), icon)) return fail("The picture got scrambled. Try again.");
            const bool png = icon.size() > 8 && icon.compare(0, 8, "\x89PNG\r\n\x1a\n") == 0;
            const bool jpg = icon.size() > 3 && (unsigned char)icon[0] == 0xFF && (unsigned char)icon[1] == 0xD8;
            if (!png && !jpg) return fail("Pass pictures must be .png or .jpg.");
            if (icon.size() > 400 * 1024) return fail("That picture is too big (400 KB at most).");
        }
        const long long t = Online::unixNow();
        if (creating) {
            Asset a;
            a.num = m_nextAssetNum++;
            a.id = std::to_string(a.num);
            m_assetNums[a.id] = a.id;
            saveIds();
            a.kind = kindName; a.creator = g.creator; a.created = t;
            a.meta = {{"game", g.id}};
            writeFile(blobPath(a.id), "");
            m_assets[a.id] = a;
            pass = &m_assets[a.id];
            if (User* owner = findUser(g.creator); owner && !product) { owner->owned.insert(a.id); saveUsers(); }   // creators have their own passes
        }
        pass->name = title;
        pass->price = price;
        if (args.contains("description")) pass->description = say(str("description"), 1000, true);
        if (args.contains("offsale")) pass->meta["offsaleAt"] = args["offsale"] == true ? 1LL : 0LL;
        if (!icon.empty() && writeFile(m_opts.data / "files" / ("thumb-" + pass->id), icon)) pass->thumb = t;
        saveAssets();
        json r = okay(); r["asset"] = publicAsset(*pass); return r;
    }
    if (name == "pass.list") {   // (products: true lists the game's developer products instead)
        const std::string game = str("game"), kindName = args.value("products", false) == true ? "devproduct" : "gamepass";
        std::vector<const Asset*> found;
        for (const auto& [id, x] : m_assets)
            if (x.kind == kindName && x.meta.value("game", std::string()) == game) found.push_back(&x);
        std::sort(found.begin(), found.end(), [](const Asset* x, const Asset* y) { return x->created < y->created; });
        json list = json::array();
        for (const Asset* x : found) { json j = publicAsset(*x); j["owned"] = me.owned.count(x->id) > 0; list.push_back(j); }
        json r = okay(); r["passes"] = list; return r;
    }
    if (name == "pass.owned") {   // which of a game's passes someone owns (UserOwnsGamePassAsync); a user number or account id
        const std::string game = str("game");
        User* who = args.contains("user") && args["user"].is_number() ? findUserId(args["user"].get<long long>()) : findUser(str("user"));
        json list = json::array();
        if (who)
            for (const auto& [id, x] : m_assets)
                if (x.kind == "gamepass" && x.meta.value("game", std::string()) == game && who->owned.count(x.id))
                    list.push_back({{"id", x.id}, {"num", x.num}});
        json r = okay(); r["passes"] = list; return r;
    }
    // Developer products (worker/server.js has the same): buying one makes a receipt; the game's
    // scripts (ProcessReceipt, on whoever runs the server) ask for the buyer's waiting receipts
    // and say when each one was handed out.
    if (name == "product.buy") {
        if (me.userId == 0) return fail("Sign up to buy things.");
        auto it = findAsset(str("id"));
        if (it == m_assets.end() || it->second.kind != "devproduct") return fail("That product doesn't exist (any more).");
        Asset& a = it->second;
        if (const long long off = a.meta.value("offsaleAt", 0LL); off > 0 && now >= off) return fail("That isn't for sale right now.");
        if (balance(me) < a.price) return fail("You need " + std::to_string(a.price - balance(me)) + " more Bolts for that.");
        const std::string rid = "r-" + Account::randomHex(6);
        if (a.price > 0) {
            add(me, -a.price, "Bought " + a.name, "product:" + rid);
            paySeller(a, me, a.price, "productsale:" + rid);
        }
        if (!me.receipts.is_array()) me.receipts = json::array();
        me.receipts.insert(me.receipts.begin(), json{{"id", rid}, {"product", a.id}, {"game", a.meta.value("game", std::string())},
                                                     {"price", a.price}, {"at", now}, {"granted", false}});
        if (me.receipts.size() > 200) me.receipts.erase(me.receipts.begin() + 200, me.receipts.end());
        a.sales++;
        tally(&a, "sales");
        saveAssets();
        saveUsers();
        json r = okay(); r["receipt"] = rid; r["me"] = meJson(me); return r;
    }
    if (name == "product.pending" || name == "product.grant") {
        // Only the buyer, or whoever runs an online server of that game, may look and say "handed out".
        const std::string game = str("game");
        User* who = args.contains("user") && args["user"].is_number() ? findUserId(args["user"].get<long long>()) : findUser(str("user"));
        if (!who) { json r = okay(); r["receipts"] = json::array(); return r; }
        bool hosts = false;
        for (const auto& [sid, s] : m_sessions) if (s.host == me.id && s.game == game) hosts = true;
        if (who->id != me.id && !hosts) return fail("Only a server of that game can see its receipts.");
        if (!who->receipts.is_array()) who->receipts = json::array();
        if (name == "product.grant") {
            for (json& r : who->receipts)
                if (r.value("game", std::string()) == game && r.value("id", std::string()) == str("receipt")) {
                    r["granted"] = true;
                    saveUsers();
                    return okay();
                }
            return fail("There's no receipt like that.");
        }
        json list = json::array();
        for (auto r = who->receipts.rbegin(); r != who->receipts.rend(); ++r) {   // oldest first
            if (r->value("game", std::string()) != game || r->value("granted", false)) continue;
            const std::string pid = r->value("product", std::string());
            auto p = m_assets.find(pid);
            list.push_back({{"id", r->value("id", std::string())}, {"product", pid}, {"num", p != m_assets.end() ? p->second.num : 0},
                            {"price", r->value("price", 0LL)}, {"at", r->value("at", 0LL)}});
        }
        json r = okay(); r["receipts"] = list; return r;
    }
    // --- Game badges: creators make them on their game's page, game scripts award them.
    if (name == "gamebadge.create" || name == "gamebadge.delete") {
        auto it = findAsset(str("game"));
        if (it == m_assets.end() || it->second.kind != "game") return fail("That game doesn't exist (any more).");
        Asset& g = it->second;
        if (g.creator != me.id) return fail("Only the game's creator can change its badges.");
        if (name == "gamebadge.delete") {
            json keep = json::array();
            for (const json& b : g.badges) if (b.value("id", std::string()) != str("badge")) keep.push_back(b);
            g.badges = keep;
            saveAssets();
            json r = okay(); r["badges"] = g.badges; return r;
        }
        if (g.badges.size() >= 30) return fail("A game can have up to 30 badges.");
        std::string title = say(str("name"), 40);
        if (title.empty()) return fail("Give the badge a name.");
        json col = json::array({240, 180, 40});
        if (args.contains("color") && args["color"].is_array() && args["color"].size() == 3) {
            col = json::array();
            for (const auto& v : args["color"]) col.push_back(std::clamp(v.is_number() ? v.get<int>() : 0, 0, 255));
        }
        json b = {{"id", "badge-" + Account::randomHex(5)}, {"name", title},
                  {"description", say(str("description"), 300, true)}, {"color", col},
                  {"created", Online::unixNow()}, {"awarded", 0}};
        g.badges.push_back(b);
        saveAssets();
        json r = okay(); r["badge"] = b; r["badges"] = g.badges; return r;
    }
    if (name == "gamebadge.award") {
        // Only the host of a live server of the badge's game, for someone in that server.
        const std::string bid = str("badge");
        Asset* g = nullptr;
        json* b = nullptr;
        for (auto& [id, a] : m_assets) {
            if (a.kind != "game") continue;
            for (json& x : a.badges) if (x.value("id", std::string()) == bid) { g = &a; b = &x; }
            if (g) break;
        }
        if (!b) return fail("There's no badge with that ID.");
        const Session* session = nullptr;
        for (const auto& [sid, s] : m_sessions) if (s.host == me.id && s.game == g->id) session = &s;
        if (!session) return fail("Badges can only be given in an online server of " + g->name + ".");
        auto lower = [](std::string s) { for (char& c : s) c = (char)std::tolower((unsigned char)c); return s; };
        const std::string who = lower(str("to"));
        User* to = lower(me.name) == who ? &me : nullptr;
        for (const Client* p : session->players) {
            auto u = m_users.find(p->account);
            if (!to && u != m_users.end() && lower(u->second.name) == who) to = &u->second;
        }
        if (!to) return fail("That player isn't in this server.");
        if (to->userId == 0) return fail("Guests can't earn badges. Sign up to collect them!");
        for (const json& e : to->gameBadges)
            if (e.is_array() && !e.empty() && e[0] == bid) { json r = okay(); r["already"] = true; r["name"] = (*b)["name"]; return r; }
        to->gameBadges.push_back(json::array({bid, g->id, Online::unixNow()}));
        (*b)["awarded"] = b->value("awarded", 0) + 1;
        saveUsers();
        saveAssets();
        json r = okay(); r["awarded"] = true; r["name"] = (*b)["name"]; r["player"] = to->name; return r;
    }
    if (name == "update") {
        // The creator replaces their upload (a new version of a game or plugin).
        auto it = findAsset(str("id"));
        if (it == m_assets.end()) return fail("That doesn't exist (any more).");
        Asset& a = it->second;
        if (a.creator != me.id) return fail("You can only update your own things.");
        if (a.kind == "bundle" || a.kind == "bodypart") return fail("Bundles and body parts can't be changed once they're made. Make a new one instead.");
        std::string data;
        if (!Online::base64Decode(str("data"), data)) return fail("The upload got scrambled. Try again.");
        if (data.size() > Online::maxSize(a.kind)) return fail("That's too big.");
        if (a.kind == "game" && !json::accept(data)) return fail("That isn't a Guts&Bolts game file.");
        if (a.kind == "game")
            if (std::string problem = LocalAssets::publishProblem(data); !problem.empty()) return fail(problem);
        if (a.kind == "gear")
            if (std::string problem = Online::gearProblem(data); !problem.empty()) return fail(problem);
        if (Online::isEmoteItem(a.kind))
            if (std::string problem = Online::emoteProblem(a.kind, data); !problem.empty()) return fail(problem);
        // A 3D accessory made in Studio: a new version of its model (e.g. with its pictures uploaded).
        const bool model = Online::isAccessory(a.kind) && a.meta.value("model", false) && !data.empty();
        if (model) {
            json acc = json::parse(data, nullptr, false);
            if (!acc.is_object() || acc.value("format", std::string()) != "gbaccessory" || !acc.contains("node"))
                return fail("That isn't a Guts&Bolts accessory.");
        }
        // Games and your own creations keep their old versions (version history); the same file
        // again adds none.
        bool newVersion = false;
        if (versionedKind(a.kind)) {
            std::string old;
            const bool hadFile = readFile(blobPath(a.id), old);
            if (!hadFile || old != data) { addVersion(a, data, me.id, hadFile ? &old : nullptr); newVersion = true; }
        }
        if ((!Online::isClothing(a.kind) || model) && !writeFile(blobPath(a.id), data)) return fail("The server couldn't save that file.");
        // A new picture or sound gets checked again.
        if (reviewedKind(a.kind) && !Online::isClothing(a.kind) && !isVerified(me) && !isStaff(me)) {
            a.meta["review"] = "pending";
            a.meta.erase("reviewNote");
        }
        std::string title = say(str("name"), 50);
        if (!title.empty()) a.name = title;
        if (args.contains("description")) a.description = say(str("description"), 1000, true);
        if (a.kind == "plugin" && args.contains("version")) {   // (a plugin's version, shown in the Library)
            std::string v = say(str("version"), 20);
            if (!v.empty()) a.meta["version"] = v;
            else a.meta.erase("version");
        }
        if (args.contains("price") && a.kind != "game" && !Online::alwaysFree(a.kind)) {
            long long price = std::clamp(num("price"), 0LL, 1000000LL);
            if (price > 0 && !isVerified(me)) return fail("Only Verified creators can sell things.");
            a.price = price;
        }
        if (!Online::isClothing(a.kind)) a.size = data.size();
        saveAssets();
        log(me.name + " updated " + a.kind + " \"" + a.name + "\"");
        json r = okay(); r["asset"] = publicAsset(a);
        if (versionedKind(a.kind)) { r["version"] = versionsOf(a).back().value("v", 0LL); r["newVersion"] = newVersion; }
        return r;
    }
    // --- Version history: a game's creator sees its published versions and can put an old one
    // back (it's published again as the newest version). (worker/server.js has the same.)
    // (asset.* is the same for any creation; game.* is the older name, for games only.)
    if (name == "game.versions" || name == "game.restore" || name == "asset.versions" || name == "asset.restore") {
        const bool games = name.rfind("game.", 0) == 0;
        auto it = findAsset(str("id"));
        if (it == m_assets.end() || (games ? it->second.kind != "game" : !versionedKind(it->second.kind)))
            return fail(games ? "That game doesn't exist (any more)." : "That doesn't have a version history.");
        Asset& a = it->second;
        if (a.creator != me.id) return fail("Only its creator can see its versions.");
        if (name == "game.versions" || name == "asset.versions") { json r = okay(); r["versions"] = versionsJson(a); r["most"] = kMaxVersions; return r; }
        const long long want = num("version");
        const json list = versionsOf(a);
        bool kept = false;
        for (const json& x : list) if (x.value("v", 0LL) == want) kept = true;
        if (!kept) return fail("That version isn't kept any more.");
        if (want == list.back().value("v", 0LL)) return fail("That version is already the live one.");
        std::string data, old;
        if (!readFile(versionPath(a.id, want), data)) return fail("The server lost that version.");
        const bool hadFile = readFile(blobPath(a.id), old);
        const long long v = addVersion(a, data, me.id, hadFile ? &old : nullptr, want);
        if (!writeFile(blobPath(a.id), data)) return fail("The server couldn't save that file.");
        a.size = data.size();
        if (reviewedKind(a.kind) && !isVerified(me) && !isStaff(me)) {   // a sound or picture put back is checked again
            a.meta["review"] = "pending";
            a.meta.erase("reviewNote");
        }
        saveAssets();
        log(me.name + " restored version " + std::to_string(want) + " of \"" + a.name + "\"");
        json r = okay(); r["asset"] = publicAsset(a, &me); r["version"] = v; r["versions"] = versionsJson(a); r["most"] = kMaxVersions;
        return r;
    }
    if (name == "list") {
        std::string kind = str("kind"), q = lower(Online::cleanText(str("query"), 64)), creator = lower(str("creator"));
        std::string sort = str("sort");
        const bool ownedOnly = args.value("owned", false);   // your inventory (the Avatar page)
        const bool auctions = args.value("auctions", false);  // items up for auction right now (Exclusive ones too)
        const bool favsOnly = args.value("favorites", false); // catalog items you favourited (your wishlist)
        const bool publicView = args.value("publicView", false) && isStaff(me);
        const long long listNow = Online::unixNow();
        std::vector<const Asset*> found;
        for (const auto& [id, a] : m_assets) {
            if (auctions && !auctionOpen(a, listNow)) continue;
            if (!kind.empty() && a.kind != kind && !(kind == "clothing" && (Online::isCatalogItem(a.kind) || (favsOnly && auctionOpen(a, listNow))))) continue;
            if (ownedOnly && !me.owned.count(a.id)) continue;
            if (favsOnly && (!(Online::isCatalogItem(a.kind) || auctionOpen(a, listNow)) || std::find(me.itemFavorites.begin(), me.itemFavorites.end(), a.id) == me.itemFavorites.end())) continue;
            if (a.meta.is_object() && a.meta.value("promoOnly", false) && (!ownedOnly || !me.owned.count(a.id))) continue; // Promo-only items never appear in the catalog
            if (!ownedOnly && !auctions && !favsOnly && (publicView || !isStaff(me)) && a.meta.is_object() && a.meta.value("exclusive", false)) continue;
            if (sort == "featured" && a.meta.value("featured", 0LL) <= 0) continue;   // picked by staff
            if (!creator.empty() && a.creator != creator) continue;
            if (!q.empty() && lower(a.name).find(q) == std::string::npos) continue;
            if (publicView ? !reviewOf(a.meta).empty() : !canSee(a, me)) continue;
            if (!ownedOnly && !ratingAllowed(a, me)) continue;   // above their content level limit (ServerRatings.cpp)
            found.push_back(&a);
        }
        std::sort(found.begin(), found.end(), [&](const Asset* x, const Asset* y) {
            if (sort == "popular") return x->plays + x->sales > y->plays + y->sales;
            if (sort == "featured") return x->meta.value("featured", 0LL) > y->meta.value("featured", 0LL);   // newest pick first
            if (sort == "favorited") {   // the catalog's "Most Favorited"
                const long long fx = x->meta.is_object() ? x->meta.value("favorites", 0LL) : 0LL, fy = y->meta.is_object() ? y->meta.value("favorites", 0LL) : 0LL;
                if (fx != fy) return fx > fy;
                return x->plays + x->sales > y->plays + y->sales;
            }
            if (sort == "ending") {
                const auto endOf = [](const Asset* a) {
                    if (!a->meta.is_object() || !a->meta.contains("auction") || !a->meta["auction"].is_object())
                        return std::numeric_limits<long long>::max();
                    return a->meta["auction"].value("endsAt", std::numeric_limits<long long>::max());
                };
                const long long ex = endOf(x), ey = endOf(y);
                if (ex != ey) return ex < ey;
                return x->created > y->created;
            }
            if (sort == "rated") {   // models: the Wilson score, then the most votes; games: likes pulled towards 50%
                const bool models = x->kind == "model" && y->kind == "model";
                const double rx = x->kind == "model" ? wilsonScore(x->likes, x->dislikes) : gameRating(x->likes, x->dislikes);
                const double ry = y->kind == "model" ? wilsonScore(y->likes, y->dislikes) : gameRating(y->likes, y->dislikes);
                if (rx != ry) return rx > ry;
                if (models && x->likes + x->dislikes != y->likes + y->dislikes) return x->likes + x->dislikes > y->likes + y->dislikes;
                if (models) return x->sales > y->sales;
                return x->plays > y->plays;
            }
            return x->created > y->created;   // newest first
        });
        long long offset = std::max(0LL, num("offset")), limit = std::clamp(num("limit"), 1LL, 100LL);
        if (!args.contains("limit")) limit = 60;
        json list = json::array();
        for (size_t i = (size_t)offset; i < found.size() && (long long)list.size() < limit; ++i)
            list.push_back(publicAsset(*found[i], &me));
        json r = okay(); r["assets"] = list; r["total"] = found.size(); return r;
    }
    if (name == "gear.equip") {   // gear you own, in your backpack for games (worker/server.js)
        std::string id = str("id");
        if (auto f = findAsset(id); f != m_assets.end()) id = f->first;   // (its number works too)
        const bool on = args.value("on", true);
        std::vector<std::string> keep;
        for (const auto& g : me.gear) if (g != id && me.owned.count(g)) keep.push_back(g);
        me.gear = keep;
        if (on) {
            auto it = findAsset(id);
            if (it == m_assets.end() || it->second.kind != "gear") return fail("That gear doesn't exist (any more).");
            if (!me.owned.count(id)) return fail("Get it from the catalog first.");
            me.gear.push_back(id);
        }
        saveUsers();
        json r = okay(); r["me"] = meJson(me); return r;
    }
    if (name == "emotes.equip") {
        // Put an emote you own in one of your emote menu's slots (1-8), or empty the slot (id "").
        // An emote already in another slot moves to this one. (worker/server.js)
        const long long slot = num("slot");
        if (slot < 1 || slot > Online::kEmoteSlots)
            return fail("Pick a slot from 1 to " + std::to_string(Online::kEmoteSlots) + ".");
        std::vector<std::string> slots;
        for (const auto& s : emoteSlots(me)) slots.push_back(s.get<std::string>());
        std::string id = str("id");
        if (!id.empty()) {
            auto it = findAsset(id);
            if (it == m_assets.end() || it->second.kind != "emote") return fail("That emote doesn't exist (any more).");
            id = it->first;
            if (!me.owned.count(id)) return fail("Get it from the catalog first.");
            for (auto& s : slots) if (s == id) s.clear();
        }
        slots[(size_t)slot - 1] = id;
        me.emotes = slots;
        saveUsers();
        json r = okay(); r["me"] = meJson(me); return r;
    }
    if (name == "animpack.equip") {   // wear an animation pack you own (id "" = back to the normal animations)
        std::string id = str("id");
        if (!id.empty()) {
            auto it = findAsset(id);
            if (it == m_assets.end() || it->second.kind != "animpack") return fail("That animation pack doesn't exist (any more).");
            if (!me.owned.count(it->first)) return fail("Get it from the catalog first.");
            me.animPack = it->first;
        } else me.animPack.clear();
        saveUsers();
        json r = okay(); r["me"] = meJson(me); return r;
    }
    if (name == "game.settings") {   // (the website's game settings; not all of them here)
        auto it = findAsset(str("id"));
        if (it == m_assets.end() || it->second.kind != "game") return fail("That game doesn't exist (any more).");
        Asset& a = it->second;
        if (a.creator != me.id && !isStaff(me)) return fail("You can only change your own games.");
        if (args.contains("access")) {   // who can play it (and "testers": ServerTesters.cpp)
            const std::string access = str("access");
            if (access != "public" && access != "friends" && access != "testers" && access != "private") return fail("Pick public, friends, testers or private.");
            const std::string was = a.meta.value("access", std::string("public"));
            a.meta["access"] = access;
            if (was == "testers" && access == "public") testersLaunched(a, me);
        }
        if (args.contains("allowGear")) a.meta["allowGear"] = args["allowGear"] == true;
        if (args.contains("http")) a.meta["httpOn"] = args["http"] == true;   // web requests from its server scripts (ServerGameWeb.cpp)
        if (args.contains("comments")) a.meta["commentsOff"] = args["comments"] == false;
        if (args.contains("privatePrice"))   // paid private servers (0 = free)
            a.meta["privatePrice"] = std::clamp(args["privatePrice"].is_number_integer() ? args["privatePrice"].get<long long>() : 0LL, 0LL, 10000LL);
        if (args.contains("lyreto")) {   // its Lyreto server's invite link ("" for none)
            std::string link;
            if (!lyretoLink(str("lyreto"), link)) return fail("That isn't a Lyreto link. Copy your server's invite link in Lyreto: it starts with https://lyreto.com/");
            if (link.empty()) a.meta.erase("lyreto"); else a.meta["lyreto"] = link;
        }
        if (args.contains("group")) {   // put the game in one of your groups (its sales go to the group), or "" to take it out
            const std::string gid = str("group");
            if (!gid.empty()) {
                auto g = m_groups.find(gid);
                if (g == m_groups.end()) return fail("That group doesn't exist (any more).");
                if (!groupCan(g->second, me, "games") && !isStaff(me))
                    return fail("You need the \"Add games\" permission in " + g->second.name + ".");
            }
            a.meta["group"] = gid;
        }
        saveAssets();
        json r = okay(); r["asset"] = publicAsset(a); return r;
    }
    // One asset's page (the Library's "asset ID" pages): what it is, without downloading it.
    // Takes the ID people paste into games too ("gb:decal-..."). (worker/server.js has the same.)
    // What people in a list are wearing (the ids in their avatar.wearing), so the website can draw
    // their 2D avatar pictures in member lists, feeds and chats. (worker/server.js has the same.)
    if (name == "items.worn") {
        json items = json::array();
        std::set<std::string> seen;
        if (args.contains("ids") && args["ids"].is_array())
            for (const auto& v : args["ids"]) {
                if (!v.is_string() || seen.size() >= 200 || !seen.insert(v.get<std::string>()).second) continue;
                if (json w = wearableJson(v.get<std::string>()); !w.is_null()) items.push_back(w);
            }
        json r = okay(); r["items"] = items; return r;
    }
    if (name == "asset.info") {
        std::string id = Online::cleanText(str("id"), 80);
        if (id.rfind("gb:", 0) == 0) id = id.substr(3);
        auto it = findAsset(id);
        if (it != m_assets.end() && reviewOf(it->second.meta) == "removed" && !isStaff(me)) {   // a game staff took down
            json r = fail("GAME_DELETED: [ Content Deleted ] \xE2\x80\x94 This game has been deleted.");
            r["code"] = "GAME_DELETED";
            return r;
        }
        if (it == m_assets.end() || !canSee(it->second, me)) return fail("There's nothing with that ID (or it's private).");
        json r = okay(); r["asset"] = publicAsset(it->second, &me); r["owned"] = me.owned.count(it->first) > 0;
        // used: they've inserted this model, so they can rate it (model.vote).
        if (it->second.kind == "model")
            r["used"] = std::find(me.usedModels.begin(), me.usedModels.end(), it->first) != me.usedModels.end();
        return r;
    }
    if (name == "get") {
        auto it = findAsset(str("id"));
        if (it == m_assets.end()) return fail("That doesn't exist (any more).");
        Asset& a = it->second;
        const bool mine = me.owned.count(a.id) || a.creator == me.id;
        if (a.price > 0 && !mine && !isStaff(me) && (a.kind == "plugin" || a.kind == "audio" || a.kind == "gear"))
            return fail("Buy it first.");
        // (Private audio, decals and animations still load by their ID, so games that use them keep working.)
        if (!canSee(a, me) && !(Online::loadsWhenPrivate(a.kind) && reviewOf(a.meta).empty())) {
            const std::string review = reviewOf(a.meta);
            return fail(review == "pending" ? "This is waiting for a staff check." : review == "rejected" ? "This didn't pass the staff check."
                        : review == "removed" ? "[ Content Deleted ] This game has been deleted."
                        : a.kind == "animation" ? "This animation is private." : a.kind == "audio" ? "This sound is private."
                        : a.kind == "decal" ? "This decal is private." : "This model is private.");
        }
        std::string data;
        if (!readFile(blobPath(a.id), data)) return fail("The server lost that file.");
        if (a.kind == "game") { rememberPlayed(me, a.id); saveUsers(); }   // "Continue playing"
        if (a.kind == "game" && a.creator != me.id) {   // creators opening their own game don't count
            a.plays++;
            tally(&a, "plays");
            saveAssets();
            if (std::find(me.played.begin(), me.played.end(), a.id) == me.played.end()) {   // (game.vote needs it)
                me.played.push_back(a.id);
                if (me.played.size() > 500) me.played.erase(me.played.begin());
                saveUsers();
            }
        }
        // A Library model someone else made, fetched to insert (Studio's Toolbox, or require() in a
        // script): now they've used it, so they can give it a thumbs up or down (model.vote).
        if (a.kind == "model" && a.creator != me.id && me.userId > 0 &&
            std::find(me.usedModels.begin(), me.usedModels.end(), a.id) == me.usedModels.end()) {
            me.usedModels.push_back(a.id);
            if (me.usedModels.size() > kMaxUsedModels) me.usedModels.erase(me.usedModels.begin());
            saveUsers();
        }
        json r = okay(); r["asset"] = publicAsset(a); r["data"] = Online::base64Encode(data); return r;
    }
    if (name == "buy") {
        auto it = findAsset(str("id"));
        if (it == m_assets.end()) return fail("That doesn't exist (any more).");
        Asset& a = it->second;
        if (me.owned.count(a.id)) { json r = okay(); r["me"] = meJson(me); r["already"] = true; return r; }
        if (!reviewOf(a.meta).empty() && a.creator != me.id) return fail("This is waiting for a staff check.");
        if (a.kind == "devproduct") return fail("Developer products are bought inside their game.");
        if (a.meta.is_object() && a.meta.value("award", std::string()) == "email")
            return fail("This hat can't be bought: confirm an email in Settings and it's yours.");
        if (a.meta.is_object() && a.meta.value("promoOnly", false))
            return fail("This item is only available through a promo code.");
        if (a.meta.is_object() && a.meta.value("exclusive", false))
            return fail("This is an Exclusive item: it can't be bought. It comes from events and gift boxes.");
        if (a.meta.is_object() && !a.meta.value("clubGift", std::string()).empty()) return fail(clubItemNote(a));
        const bool resellableLimited = !a.limited || !a.meta.is_object() || a.meta.value("limitedType", std::string("limited_u")) == "limited_u";
        if ((a.meta.is_object() && a.meta.value("staffOffsale", false)) || (a.meta.is_object() && a.meta.value("offsaleAt", 0LL) > 0 && now >= a.meta.value("offsaleAt", 0LL)))
            return fail(std::string("This item is off sale: it was only for sale for a limited time.") +
                        (a.limited && resellableLimited ? " Buy one from a reseller on the item's page." : ""));
        if (a.limited && a.sales >= a.stock) return fail(resellableLimited ? "Sold out! Buy one from a reseller on the item's page." : "Sold out! This Limited cannot be resold.");
        // price: the price the person saw (Fyxa's Allow card sends it). If it changed since, stop
        // instead of spending more than they said yes to. (worker/server.js too.)
        if (args.contains("price") && args["price"].is_number() && args["price"].get<double>() != static_cast<double>(a.price))
            return fail("The price changed: it costs " + std::to_string(a.price) + " Bolts now. Look again before you buy.");
        if (a.price > 0) {
            if (balance(me) < a.price)
                return fail("You need " + std::to_string(a.price - balance(me)) + " more Bolts for that.");
            add(me, -a.price, "Bought " + a.name, "buy:" + a.id);
            paySeller(a, me, a.price, "sale:" + a.id + ":" + Account::randomHex(4));
        }
        a.sales++;
        if (a.creator != me.id) tally(&a, "sales");
        if (a.limited) a.copies.push_back({{"serial", a.sales}, {"owner", me.id}, {"price", 0}});   // a numbered copy
        me.owned.insert(a.id);
        giveBundle(me, a);
        saveAssets();
        saveUsers();
        json r = okay(); r["me"] = meJson(me); return r;
    }
    if (name == "gift.buy") {
        // "Buy as a gift": you pay, a friend gets the item, and the bell tells them (with your note).
        // The same checks as buying it for yourself, plus: friends only, not someone who already has
        // it, and no Limiteds (their numbered copies are only sold, resold and traded, never gifted).
        // (worker/server.js has the same.)
        if (me.userId == 0) return fail("Sign up to buy things.");
        auto it = findAsset(str("id"));
        if (it == m_assets.end()) return fail("That doesn't exist (any more).");
        Asset& a = it->second;
        if (!Online::isCatalogItem(a.kind)) return fail("Only catalog items can be gifts.");
        if (const std::string review = reviewOf(a.meta); !review.empty())
            return fail(review == "pending" ? "This is waiting for a staff check." : "This didn't pass the staff check.");
        if (a.meta.is_object() && a.meta.value("award", std::string()) == "email")
            return fail("This hat can't be bought: it's given to people who confirm an email.");
        if (a.limited) return fail("Limited items can't be gifts. Trade one with your friend instead.");
        if (a.meta.is_object() && a.meta.value("exclusive", false))
            return fail("This is an Exclusive item: it can't be bought or gifted. It comes from events and gift boxes.");
        if (a.meta.is_object() && !a.meta.value("clubGift", std::string()).empty())
            return fail("Boltworks Club items can't be gifts: members get them for free.");
        if ((a.meta.is_object() && a.meta.value("staffOffsale", false)) || (a.meta.is_object() && a.meta.value("offsaleAt", 0LL) > 0 && now >= a.meta.value("offsaleAt", 0LL)))
            return fail("This item is off sale: it was only for sale for a limited time.");
        if (a.price <= 0) return fail("This item is free, so your friend can just get it themselves.");
        User* to = args.contains("to") && args["to"].is_number_integer() ? findUserId(args["to"].get<long long>())
                 : findPerson(str("to"));
        if (!to || to->userId == 0) return fail("There's no account with that ID on this server.");
        if (to == &me) return fail("That's you! Press Buy to get it for yourself.");
        if (!me.friends.count(to->id)) return fail("You can only send gifts to your friends.");
        if (to->banned || blocks(me, *to)) return fail("You can't send gifts to that account.");
        // (Who owns what stays private when they hid their inventory from you.)
        if (to->owned.count(a.id))
            return fail(seesInventory(me, *to) ? to->name + " already has " + a.name + "." : "You can't gift this to " + to->name + ".");
        const std::string note = say(str("message"), kGiftNote);
        if (balance(me) < a.price) return fail("You need " + std::to_string(a.price - balance(me)) + " more Bolts for that.");
        const std::string ref = a.id + ":" + to->id + ":" + Account::randomHex(4);
        add(me, -a.price, "Gift for " + to->name + ": " + a.name, "giftfor:" + ref);
        paySeller(a, me, a.price, "sale:" + ref);
        add(*to, 0, "Gift from " + me.name + ": " + a.name, "giftfrom:" + ref);   // (in their history, costs them nothing)
        a.sales++;
        if (a.creator != to->id) tally(&a, "sales");
        to->owned.insert(a.id);
        giveBundle(*to, a);
        notify(to, "gift", me.name + " sent you a gift: " + a.name + "!" + (note.empty() ? std::string() : " \"" + note + "\""), a.id);
        saveAssets();
        saveUsers();
        json r = okay(); r["me"] = meJson(me); r["to"] = publicUser(*to); return r;
    }
    if (name == "delete") {
        auto it = findAsset(str("id"));
        if (it == m_assets.end()) return fail("That doesn't exist (any more).");
        if (it->second.creator != me.id && !isStaff(me)) return fail("You can only delete your own things.");
        if (it->second.limited && !it->second.copies.empty() && !isOfficial(me))
            return fail("People own copies of this Limited, so it can't be deleted.");
        if (auctionOpen(it->second, Online::unixNow()))
            return fail("This item is up for auction. Cancel the auction first (that gives everyone their Bolts back).");
        if (it->second.creator != me.id)
            staffDid(me, "delete", std::string("Deleted ") + Online::kindTitle(it->second.kind) + " \"" + it->second.name + "\"", it->second.creator);
        std::error_code ec;
        fs::remove(blobPath(it->first), ec);
        fs::remove(m_opts.data / "files" / ("thumb-" + it->first), ec);
        fs::remove(m_opts.data / "files" / ("icon-" + it->first), ec);
        for (const json& s : it->second.shots) fs::remove(m_opts.data / "files" / ("shot-" + it->first + "-" + s.value("id", std::string())), ec);
        for (const json& x : it->second.versions) fs::remove(versionPath(it->first, x.value("v", 0LL)), ec);   // its version history
        log(me.name + " deleted " + it->second.kind + " \"" + it->second.name + "\"");
        m_assets.erase(it);
        saveAssets();
        return okay();
    }
    // Creator stats: everything you made, with totals and the last 30 days (plays, sales, Bolts earned).
    if (name == "creator.stats") {
        if (me.userId == 0) return fail("Sign up first.");
        json days = json::array();
        for (int i = 29; i >= 0; i--) days.push_back(Online::utcDay(now - i * 86400LL));
        json items = json::array();
        for (const auto& [id, a] : m_assets) {
            if (a.creator != me.id) continue;
            auto series = [&](const char* f) {
                json out = json::array();
                for (const auto& d : days) {
                    const std::string k = d.get<std::string>();
                    out.push_back(a.days.contains(k) && a.days[k].is_object() ? a.days[k].value(f, 0LL) : 0LL);
                }
                return out;
            };
            long long bolts60 = 0;
            for (const auto& [k, v] : a.days.items()) if (v.is_object()) bolts60 += v.value("bolts", 0LL);
            int playing = 0;
            if (a.kind == "game") for (const auto& [sid, s] : m_sessions) if (s.game == a.id) playing += headcount(s);
            items.push_back({{"id", a.id}, {"num", a.num}, {"kind", a.kind}, {"name", a.name}, {"plays", a.plays}, {"sales", a.sales},
                             {"price", a.price}, {"favorites", a.meta.value("favorites", 0LL)}, {"likes", a.likes},
                             {"dislikes", a.dislikes}, {"playing", playing},
                             {"plays30", series("plays")}, {"sales30", series("sales")}, {"bolts30", series("bolts")}, {"bolts60", bolts60}});
            dashboardSeries(a, days, items.back());   // views and favourites over time (ServerDashboard.cpp)
        }
        std::sort(items.begin(), items.end(), [](const json& x, const json& y) {
            return x["plays"].get<long long>() + x["sales"].get<long long>() > y["plays"].get<long long>() + y["sales"].get<long long>(); });
        json r = okay(); r["days"] = days; r["items"] = items; return r;
    }
    // The website's server keeps these in Supabase (game page leaderboards, "when people play",
    // the Staff page's history). This server has no Supabase, so it answers with nothing there
    // and the website just leaves those bits out.
    if (name == "game.leaderboards") {
        auto a = findAsset(args.value("id", std::string()));
        if (a == m_assets.end() || a->second.kind != "game" || !canSee(a->second, me)) return fail("There's no game with that ID (or it's private).");
        json r = okay(); r["boards"] = json::array(); return r;
    }
    if (name == "creator.playtimes") {
        if (me.userId == 0) return fail("Sign up first.");
        json r = okay(); r["playtimes"] = nullptr; return r;
    }
    // Just "is this account staff?" (the website's home server page signs in with this).
    if (name == "staff.check") {
        if (!isStaff(me)) return fail("Only staff can do this.");
        json r = okay(); r["staff"] = true; r["official"] = isOfficial(me); return r;
    }
    if (name == "admin.numbers") {
        if (!isStaff(me)) return fail("Only staff can see this.");
        long long online = 0, playing = 0, games = 0, items = 0;
        for (const auto& [id, u] : m_users) if (u.userId > 0 && now - u.lastSeen <= 150) online++;
        for (const auto& [sid, s] : m_sessions) playing += headcount(s);
        for (const auto& [id, a] : m_assets) { if (a.kind == "game") games++; else if (Online::isCatalogItem(a.kind)) items++; }
        json r = okay();
        r["now"] = {{"accounts", std::max(0LL, m_nextUserId - 1)}, {"online", online}, {"playing", playing}, {"games", games}, {"items", items}};
        r["days"] = json::array(); r["topGames"] = json::array();
        // Weekly active people are counted from hashed ids in Supabase (worker/active.js);
        // this server has no Supabase, so the Staff page shows "Not counted on this server".
        r["active"] = nullptr;
        r["retention"] = nullptr;   // (come-back numbers come from Supabase too)
        return r;
    }
    if (name == "stats") {
        json r = okay();
        r["users"] = m_users.size();
        r["assets"] = m_assets.size();
        r["name"] = m_opts.name;
        return r;
    }
    return fail("The server doesn't know how to do \"" + name + "\". It might need updating.");
}

// ---------------------------------------------------------------------------
// Saving and loading
// ---------------------------------------------------------------------------

fs::path GbServer::blobPath(const std::string& assetId) const { return m_opts.data / "files" / assetId; }

fs::path GbServer::versionPath(const std::string& assetId, long long v) const {
    return m_opts.data / "files" / ("ver-" + assetId + "-" + std::to_string(v));
}

json GbServer::versionsOf(const Asset& a) const {
    if (a.versions.is_array() && !a.versions.empty()) return a.versions;
    return json::array({{{"v", 1}, {"at", std::max(a.created, a.meta.value("updated", 0LL))}, {"by", a.creator}, {"size", a.size}}});
}

long long GbServer::addVersion(Asset& a, const std::string& data, const std::string& by, const std::string* old, long long restored) {
    if (!a.versions.is_array() || a.versions.empty()) {
        a.versions = json::array();
        if (old && writeFile(versionPath(a.id, 1), *old))
            a.versions.push_back({{"v", 1}, {"at", std::max(a.created, a.meta.value("updated", 0LL))}, {"by", a.creator}, {"size", old->size()}});
    }
    const long long v = (a.versions.empty() ? 0LL : a.versions.back().value("v", 0LL)) + 1;
    writeFile(versionPath(a.id, v), data);
    json entry = {{"v", v}, {"at", Online::unixNow()}, {"by", by}, {"size", data.size()}};
    if (restored) entry["restored"] = restored;
    a.versions.push_back(entry);
    long long bytes = 0;
    for (const json& x : a.versions) bytes += x.value("size", 0LL);
    std::error_code ec;
    while (a.versions.size() > 1 && (a.versions.size() > kMaxVersions || bytes > kMaxVersionBytes)) {
        bytes -= a.versions[0].value("size", 0LL);
        fs::remove(versionPath(a.id, a.versions[0].value("v", 0LL)), ec);
        a.versions.erase(a.versions.begin());
    }
    return v;
}

json GbServer::versionsJson(const Asset& a) const {
    const json list = versionsOf(a);
    const long long live = list.back().value("v", 0LL);
    json out = json::array();
    for (auto it = list.rbegin(); it != list.rend(); ++it) {   // newest first
        const std::string by = it->value("by", std::string());
        auto u = m_users.find(by);
        out.push_back({{"v", it->value("v", 0LL)}, {"at", it->value("at", 0LL)}, {"by", by},
                       {"byName", u != m_users.end() ? u->second.name : std::string("?")}, {"size", it->value("size", 0LL)},
                       {"restored", it->value("restored", 0LL)}, {"live", it->value("v", 0LL) == live}});
    }
    return out;
}

void GbServer::saveUsers() {
    json all = json::object();
    for (const auto& [id, u] : m_users) {
        json ledger = json::array();
        for (const Entry& e : u.ledger) ledger.push_back({e.amount, e.reason, e.time, e.ref});
        all[id] = {{"name", u.name}, {"created", u.created}, {"lastSeen", u.lastSeen}, {"ledger", ledger},
                   {"grants", u.grants}, {"owned", u.owned}, {"uploadDay", u.uploadDay}, {"uploadsToday", u.uploadsToday},
                   {"playDay", u.playDay}, {"playEarned", u.playEarned}, {"lastPlay", u.lastPlay}, {"banned", u.banned},
                   {"banReason", u.banReason}, {"banNote", u.banNote}, {"bannedAt", u.bannedAt},
                   {"bannedUntil", u.bannedUntil}, {"warnings", u.warnings},
                   {"friends", u.friends}, {"friendIn", u.friendIn}, {"friendOut", u.friendOut},
                   {"following", u.following}, {"followers", u.followers},
                   {"username", u.username}, {"userId", u.userId}, {"pwSalt", u.pwSalt}, {"pwHash", u.pwHash},
                   {"keyBlob", u.keyBlob}, {"avatar", u.avatar}, {"gameBadges", u.gameBadges}, {"learnProgress", u.learnProgress}};
        if (!u.appeal.is_null()) all[id]["appeal"] = u.appeal;
        if (u.deleted) all[id]["deleted"] = u.deleted;
        if (!u.totpSecret.empty()) { all[id]["totpSecret"] = u.totpSecret; all[id]["totpLast"] = u.totpLast; }
        if (!u.totpPending.empty()) all[id]["totpPending"] = u.totpPending;
        if (!u.recoveryPublicKey.empty()) { all[id]["recoveryPublicKey"] = u.recoveryPublicKey; all[id]["recoveryKeyAt"] = u.recoveryKeyAt; }
        if (u.recoveredAt) all[id]["recoveredAt"] = u.recoveredAt;
        if (!u.keys.empty()) all[id]["keys"] = u.keys;
        if (u.keyRevoked) all[id]["keyRevoked"] = true;
        all[id]["privacy"] = {{"status", u.privacyStatus}, {"join", u.privacyJoin}, {"messages", u.privacyMessages}, {"inventory", u.privacyInventory}, {"search", u.privacySearch}};
        if (u.dnd) all[id]["dnd"] = true;
        if (!u.notifyMuted.empty()) all[id]["notifyMuted"] = u.notifyMuted;
        if (!u.ratingLimit.empty()) all[id]["ratingLimit"] = u.ratingLimit;
        if (!u.background.empty()) all[id]["background"] = u.background;
        if (u.levels.is_object() && !u.levels.empty()) all[id]["levels"] = u.levels;
        if (u.line.is_object() && !u.line.empty()) all[id]["line"] = u.line;
        if (u.cosmetics.is_object() && !u.cosmetics.empty()) all[id]["cosmetics"] = u.cosmetics;
        if (u.social.is_object() && !u.social.empty()) all[id]["social"] = u.social;
        if (u.missions.is_object() && !u.missions.empty()) all[id]["missions"] = u.missions;
        if (u.space.is_object() && !u.space.empty()) all[id]["space"] = u.space;
        if (u.farm.is_object() && !u.farm.empty()) all[id]["farm"] = u.farm;
        all[id]["gear"] = u.gear;
        if (!u.emotes.empty()) all[id]["emotes"] = u.emotes;
        if (!u.animPack.empty()) all[id]["animPack"] = u.animPack;
        all[id]["outfits"] = u.outfits;
        all[id]["favorites"] = u.favorites;
        if (!u.itemFavorites.empty()) all[id]["itemFavorites"] = u.itemFavorites;
        all[id]["recent"] = u.recent;
        all[id]["inbox"] = u.inbox;
        all[id]["notes"] = u.notes;
        all[id]["receipts"] = u.receipts;
        if (!u.privateServers.empty()) all[id]["privateServers"] = u.privateServers;
        all[id]["sent"] = u.sent;
        all[id]["chats"] = u.chats;
        all[id]["partyInvites"] = u.partyInvites;
        all[id]["messageDay"] = u.messageDay;
        all[id]["messagesToday"] = u.messagesToday;
        all[id]["blurb"] = u.blurb;
        all[id]["posts"] = u.posts;
        all[id]["statusDay"] = u.statusDay;
        all[id]["statusesToday"] = u.statusesToday;
        all[id]["blocked"] = u.blocked;
        all[id]["reportDay"] = u.reportDay;
        all[id]["reportsToday"] = u.reportsToday;
        all[id]["pastNames"] = u.pastNames;
        all[id]["played"] = u.played;
        if (!u.usedModels.empty()) all[id]["usedModels"] = u.usedModels;
        if (!u.promos.empty()) all[id]["promos"] = u.promos;
        if (!u.eventPlay.empty()) all[id]["eventPlay"] = u.eventPlay;
        if (!u.eventClaims.empty()) all[id]["eventClaims"] = u.eventClaims;
        all[id]["publicWeek"] = u.publicWeek;
        all[id]["publicThisWeek"] = u.publicThisWeek;
    }
    writeFile(m_opts.data / "accounts.json", all.dump(1));
}

// Creator stats: count something on today's date, keeping 60 days. Passes and products
// also count on their game, so a game's numbers include what was bought inside it.
void GbServer::tally(Asset* a, const std::string& field, long long n) {
    if (!a || n == 0) return;
    const std::string day = Online::utcDay(Online::unixNow());
    json& d = a->days[day];
    if (!d.is_object()) d = json::object();
    d[field] = d.value(field, 0LL) + n;
    while (a->days.size() > 60) a->days.erase(a->days.begin());   // keys sort by date, so the oldest is first
    if ((a->kind == "gamepass" || a->kind == "devproduct") && field != "plays") {
        auto it = findAsset(a->meta.value("game", std::string()));
        if (it != m_assets.end()) tally(&it->second, field, n);
    }
}

void GbServer::saveAssets() {
    json all = json::object();
    for (const auto& [id, a] : m_assets) {
        all[id] = {{"kind", a.kind}, {"name", a.name}, {"description", a.description}, {"creator", a.creator},
                   {"price", a.price}, {"created", a.created}, {"sales", a.sales}, {"plays", a.plays},
                   {"size", a.size}, {"meta", a.meta}, {"thumb", a.thumb}, {"badges", a.badges}, {"num", a.num}, {"days", a.days}, {"comments", a.comments}};
        if (!a.earned.empty()) all[id]["earned"] = a.earned;
        if (a.icon) all[id]["icon"] = a.icon;
        if (hasVotes(a.kind)) { all[id]["likes"] = a.likes; all[id]["dislikes"] = a.dislikes; all[id]["votes"] = a.votes; }
        if (a.limited) { all[id]["limited"] = true; all[id]["stock"] = a.stock; all[id]["copies"] = a.copies; }
        if (!a.shots.empty()) all[id]["shots"] = a.shots;
        if (!a.versions.empty()) all[id]["versions"] = a.versions;
        if (!a.banLists.empty()) all[id]["banLists"] = a.banLists;
        if (!a.banPasses.empty()) all[id]["banPasses"] = a.banPasses;
        if (!a.testers.empty()) all[id]["testers"] = a.testers;
        if (!a.testerNotes.empty()) all[id]["testerNotes"] = a.testerNotes;
        if (!a.updateLog.empty()) { all[id]["updateLog"] = a.updateLog; all[id]["updateLogDay"] = a.updateLogDay; all[id]["updateLogToday"] = a.updateLogToday; }
    }
    writeFile(m_opts.data / "assets.json", all.dump(1));
}

// The example games that come with Guts&Bolts (the games folder): always on the
// server as the staff account's games, kept up to date (the website's server does the same).
// The starter emotes and animation packs (assets/emotes/emotes.gbemotes, worker/server.js
// addStarterEmotes): added once, kept up to date, owned by the staff account, each with its
// picture (a render of the character mid-move, made by Studio: GutsAndBolts --emote-pictures).
void GbServer::addStarterEmotes() {
    const json list = json::parse(std::string((const char*)kEmotesData, kEmotesDataSize), nullptr, false);
    const json pictures = json::parse(std::string((const char*)kEmotePictures, kEmotePicturesSize), nullptr, false);
    if (!list.is_object() || !list.contains("catalog") || !list["catalog"].is_array()) return;
    for (const json& it : list["catalog"]) {
        if (!it.is_object()) continue;
        const std::string id = it.value("id", std::string()), kind = it.value("kind", std::string());
        if (id.empty() || !Online::isEmoteItem(kind)) continue;
        const json file = kind == "emote" ? json{{"format", "gbanim"}, {"clip", it.value("clip", json())}}
                                          : json{{"format", "gbanimpack"}, {"clips", it.value("clips", json())}};
        const std::string data = file.dump();
        Asset& a = m_assets[id];
        if (a.id.empty()) {
            a.id = id; a.kind = kind; a.creator = Account::officialId(); a.created = Online::unixNow();
            a.price = std::max(0LL, it.value("price", 0LL));
            a.meta = {{"builtin", true}};
        }
        a.name = Online::cleanText(it.value("name", id), 50);
        a.description = Online::cleanText(it.value("description", std::string()), 1000);
        if (a.size != data.size()) { a.size = data.size(); writeFile(blobPath(a.id), data); }
        if (pictures.is_object() && pictures.contains(id) && pictures[id].is_string()) {
            std::string pic, old;
            const fs::path thumb = m_opts.data / "files" / ("thumb-" + a.id);
            if (Online::base64Decode(pictures[id].get<std::string>(), pic) && (!readFile(thumb, old) || old != pic) && writeFile(thumb, pic))
                a.thumb = Online::unixNow();
        }
    }
}

// Event items made in code (assets/christmas/christmas-2026.gbitems, tools/make_christmas_2026.py, and
// assets/bundles/body-bundles.gbitems, tools/make_body_bundles.py; worker/server.js addEventItems does the same): the textures as Decals, the mesh
// accessories (Exclusive: only from gift boxes) and the gift boxes (on sale until Christmas
// Day, then they open). Added once, owned by the staff account; price, the off-sale time and
// Exclusive are only set the first time, so staff can change them afterwards.
void GbServer::addEventItems(const unsigned char* bytes, size_t size) {
    if (Account::officialId().empty()) return;
    const json file = json::parse(std::string((const char*)bytes, size), nullptr, false);
    if (!file.is_object() || file.value("format", std::string()) != "gbitems") return;
    bool added = false;
    for (const json& d : file.value("decals", json::array())) {
        if (!d.is_object()) continue;
        const std::string id = d.value("id", std::string());
        std::string pic;
        if (id.empty() || !Online::base64Decode(d.value("data", std::string()), pic) || pic.size() < 3) continue;
        Asset& a = m_assets[id];
        if (a.id.empty()) {
            a.id = id; a.kind = "decal"; a.creator = Account::officialId(); a.created = Online::unixNow();
            a.name = Online::cleanText(d.value("name", id), 50);
            a.meta = {{"builtin", true}, {"access", "public"}};
            added = true;
        }
        a.meta["ext"] = (unsigned char)pic[0] == 0xff ? "jpg" : "png";
        a.description = Online::cleanText(d.value("description", std::string()), 1000);
        // (by what's in it, not its size: moving a hat a little doesn't change how long the file is)
        if (std::string old; !readFile(blobPath(a.id), old) || old != pic) { a.size = pic.size(); writeFile(blobPath(a.id), pic); }
    }
    // (Bundles last: what's in them has to be there first.)
    std::vector<json> order;
    for (const json& it : file.value("items", json::array())) if (it.is_object() && it.value("kind", std::string()) != "bundle") order.push_back(it);
    for (const json& it : file.value("items", json::array())) if (it.is_object() && it.value("kind", std::string()) == "bundle") order.push_back(it);
    for (const json& it : order) {
        const std::string id = it.value("id", std::string()), kind = it.value("kind", std::string());
        if (id.empty()) continue;
        // What the item's file is, by kind: an accessory (a mesh and its texture), a clothing
        // picture (the shirt and pants templates), or a bundle (its items and a new body).
        std::string data;
        json meta;
        if (Online::isAccessory(kind) && it.contains("accessory")) {
            data = it["accessory"].dump();
            meta = {{"model", true}};
        } else if (kind == "gear" && it.contains("gear") && it["gear"].is_object()) {
            // Gear: one Tool (a mesh Handle and its script), the same file Studio publishes.
            const json& g = it["gear"];
            if (g.value("format", std::string()) != "gbmodel" || !g.contains("nodes") || !g["nodes"].is_array() || g["nodes"].size() != 1 ||
                !g["nodes"][0].is_object() || g["nodes"][0].value("kind", std::string()) != "Tool") continue;
            data = g.dump();
            meta = json::object();
        } else if ((kind == "shirt" || kind == "pants") && it.contains("image")) {
            if (!Online::base64Decode(it.value("image", std::string()), data) || data.size() < 24 || data.compare(1, 3, "PNG") != 0) continue;
            auto be32 = [&](size_t at) { return ((unsigned)(unsigned char)data[at] << 24) | ((unsigned)(unsigned char)data[at + 1] << 16) |
                                                ((unsigned)(unsigned char)data[at + 2] << 8) | (unsigned)(unsigned char)data[at + 3]; };
            if (be32(16) != 585 || be32(20) != 559) continue;   // the clothing template's size
            meta = {{"image", true}, {"ext", "png"}};
        } else if (kind == "bundle" && it.contains("bundle") && it["bundle"].is_object()) {
            const json& b = it["bundle"];
            std::vector<std::string> items;
            if (!bundleItems(b.contains("items") ? b["items"] : json(), items).empty()) continue;
            json fileJ = {{"format", "gbbundle"}, {"items", items}, {"headless", false}};
            meta = {{"items", items}};
            if (b.contains("body")) {
                json body;
                if (!Online::bundleBody(b["body"], body).empty()) continue;
                fileJ["body"] = body;
                meta["body"] = true;
            }
            data = fileJ.dump();
        } else continue;
        Asset& a = m_assets[id];
        if (a.id.empty()) {
            a.id = id; a.kind = kind; a.creator = Account::officialId(); a.created = Online::unixNow();
            a.name = Online::cleanText(it.value("name", id), 50);
            a.price = std::max(0LL, it.value("price", 0LL));
            a.meta = {{"builtin", true}};
            if (it.value("exclusive", false)) a.meta["exclusive"] = true;
            if (const long long off = it.value("offsaleAt", 0LL); off > 0) a.meta["offsaleAt"] = off;
            if (it.contains("giftItem") && it["giftItem"].is_string()) a.meta["giftItem"] = it["giftItem"];
            added = true;
        }
        for (auto& [k, v] : meta.items()) a.meta[k] = v;
        a.description = Online::cleanText(it.value("description", std::string()), 1000);
        // (by what's in it, not its size: moving a hat a little doesn't change how long the file is)
        if (std::string old; !readFile(blobPath(a.id), old) || old != data) { a.size = data.size(); writeFile(blobPath(a.id), data); }
    }
    if (added) { numberAssets(); saveIds(); }
}

void GbServer::addExampleGames() {
    if (Account::officialId().empty()) return;
    std::error_code ec;
    // since: the version a game needs. It stays private (only staff see it) until this server is
    // that version, then goes public by itself. (worker/server.js EXAMPLE_GAMES)
    struct Example { const char* title; std::vector<std::string> genres; int maxPlayers = 0; const char* since = nullptr; };
    static const Example kExamples[] = {
        {"Ball Bearing Bash", {"Sports", "Fighting"}, 10, "0.8.3"},
        {"Demolition Yard", {"Destruction"}}, {"Mega Water Slide", {"Adventure"}}, {"Night Plaza", {"Showcase"}}, {"Obby of Doom", {"Obby"}}};
    auto versionAtLeast = [](const char* v, const std::string& want) {
        int a[3] = {}, b[3] = {};
        std::sscanf(v, "%d.%d.%d", &a[0], &a[1], &a[2]);
        std::sscanf(want.c_str(), "%d.%d.%d", &b[0], &b[1], &b[2]);
        return !std::lexicographical_compare(a, a + 3, b, b + 3);
    };
    bool changed = false;
    for (const auto& [title, genres, maxPlayers, since] : kExamples) {
        fs::path file = Paths::gamesFolder() / (std::string(title) + ".gbscene");
        std::string text;
        if (!readFile(file, text)) continue;
        json j = json::parse(text, nullptr, false);
        if (!j.is_object()) continue;
        std::string id = "game-";
        for (char c : std::string(title)) id += c == ' ' ? '-' : (char)std::tolower((unsigned char)c);
        Asset& a = m_assets[id];
        if (a.id.empty()) {
            a.id = id; a.kind = "game"; a.creator = Account::officialId(); a.created = Online::unixNow();
            a.meta = {{"builtin", true}, {"genres", genres}, {"access", "public"}};
            if (maxPlayers) a.meta["maxPlayers"] = maxPlayers;
            if (since) { a.meta["access"] = "private"; a.meta["waitsFor"] = since; }
        }
        // (if staff picked who can play it meanwhile, that's kept)
        if (const std::string waits = a.meta.value("waitsFor", std::string()); !waits.empty() && versionAtLeast(GB_VERSION, waits)) {
            if (a.meta.value("access", std::string()) == "private") { a.meta["access"] = "public"; a.created = Online::unixNow(); }
            a.meta.erase("waitsFor");
        }
        changed = true;
        // Guts owns it, so it can open it in Studio and publish its own changes (new sounds,
        // say). Once it has, those are kept: a newer copy in the games folder no longer replaces
        // them. meta.shipped: a fingerprint of the copy this put there last; the live file still
        // matching it means nobody changed the game since. (Older servers kept none: they always
        // put the newest copy in, so theirs is ours.) worker/server.js does the same.
        auto fingerprint = [](const std::string& bytes) {
            char hex[16];
            std::snprintf(hex, sizeof hex, "%x", (unsigned)discoverHash(bytes));
            return std::string(hex) + ":" + std::to_string(bytes.size());
        };
        const std::string shipped = fingerprint(text), was = a.meta.value("shipped", std::string());
        std::string live;
        const bool haveLive = a.size > 0 && readFile(blobPath(id), live);
        if (!was.empty() && haveLive && fingerprint(live) != was) continue;   // Guts changed it: theirs stays, words and all
        const json& info = j.contains("info") ? j["info"] : json::object();
        a.name = Online::cleanText(info.value("title", std::string(title)), 50);
        a.description = Online::cleanText(info.value("description", std::string()), 1000);
        if (!haveLive || live != text) {
            if (!a.versions.empty()) addVersion(a, text, a.creator, nullptr);   // (if it has a history, this is a new version)
            a.size = text.size(); writeFile(blobPath(id), text);
        }
        a.meta["shipped"] = shipped;
    }
    // The Verified Hat (worker/server.js VERIFIED_HAT, the same hat): an award for
    // confirming an email, not for sale. (This server has no email yet, so nobody
    // earns it here; it's listed so the catalogs match.)
    {
        static const char* kHat = R"HAT({"format":"gbaccessory","version":1,"kind":"hat","node":{"id":1,"name":"VerifiedHat","kind":"Model","pos":[0,2.66,0],"rot":[0,0,0],"size":[1,1,1],"children":[{"id":2,"name":"Crown","kind":"Part","shape":"Sphere","pos":[0,0.02,-0.02],"rot":[0,0,0],"size":[0.8,0.5,0.8],"color":[0.1,0.13,0.2],"material":"Fabric","anchored":true,"canCollide":false},{"id":3,"name":"Brim","kind":"Part","shape":"Cube","pos":[0,-0.06,0.42],"rot":[-8,0,0],"size":[0.62,0.04,0.36],"color":[0.1,0.13,0.2],"material":"Fabric","anchored":true,"canCollide":false},{"id":4,"name":"Badge","kind":"Part","shape":"Cylinder","pos":[0,0.08,0.36],"rot":[72,0,0],"size":[0.24,0.04,0.24],"color":[0.16,0.55,1],"material":"SmoothPlastic","anchored":true,"canCollide":false},{"id":5,"name":"CheckShort","kind":"Part","shape":"Cube","pos":[-0.035,0.065,0.385],"rot":[72,0,45],"size":[0.035,0.08,0.02],"color":[1,1,1],"material":"SmoothPlastic","anchored":true,"canCollide":false},{"id":6,"name":"CheckLong","kind":"Part","shape":"Cube","pos":[0.03,0.085,0.38],"rot":[72,0,-40],"size":[0.035,0.15,0.02],"color":[1,1,1],"material":"SmoothPlastic","anchored":true,"canCollide":false}]}})HAT";
        Asset& a = m_assets["item-verified-hat"];
        if (a.id.empty()) {
            a.id = "item-verified-hat"; a.kind = "hat"; a.creator = Account::officialId(); a.created = Online::unixNow();
            a.meta = {{"builtin", true}, {"award", "email"}};
        }
        a.name = "Verified Hat";
        a.description = "Given to everyone who confirms their email address. Can't be bought.";
        const std::string text = kHat;
        if (a.size != text.size()) { a.size = text.size(); writeFile(blobPath(a.id), text); }
        changed = true;
    }
    // The Headless Head (worker/server.js addHeadlessHead): a bundle that hides your head and
    // face. Added once, owned by Guts; staff can change it afterwards like any item.
    if (!m_assets.count("item-headless-head")) {
        Asset& a = m_assets["item-headless-head"];
        a.id = "item-headless-head"; a.kind = "bundle"; a.creator = Account::officialId(); a.created = Online::unixNow();
        a.name = "Headless Head"; a.price = 3100;
        a.description = "Who needs a head anyway? Wear it and your head (and face) disappear, leaving just your hat floating there.";
        a.meta = {{"builtin", true}, {"items", json::array()}, {"headless", true}};
        const std::string text = R"({"format":"gbbundle","items":[],"headless":true})";
        a.size = text.size(); writeFile(blobPath(a.id), text);
        numberAssets(); saveIds();   // (its item number, for its page)
        changed = true;
    }
    addStarterEmotes();
    addEventItems(kChristmas2026Data, kChristmas2026DataSize);
    addEventItems(kBodyBundlesData, kBodyBundlesDataSize);   // (made by tools/make_body_bundles.py)
    addEventItems(kMeshCatalogData, kMeshCatalogDataSize);   // (made by tools/make_mesh_catalog.py)
    addEventItems(kWardrobeData, kWardrobeDataSize);         // (made by tools/make_wardrobe_items.py)
    addEventItems(kNewYear2027Data, kNewYear2027DataSize);   // (made by tools/make_new_year_2027.py)
    // Gutstober (worker/server.js timeGutstoberItems): the Gutstober items, picked by asset
    // ID (never by name: anyone can call their upload "Pumpkin"), are timed items that go
    // off sale when Gutstober (October) ends, midnight UTC on November 1st. Once per item.
    static const std::set<std::string> kGutstoberItems = {
        "hat-95db253c1f",   // the Pumpkin hat (asset ID 24)
    };
    for (auto& [id, a] : m_assets) {
        if (!a.meta.is_object()) continue;
        if (!kGutstoberItems.count(a.id)) {
            // Timed by mistake (this used to go by name): back on sale for good.
            if (a.meta.value("timedFor", std::string()) == "gutstober" && a.creator != Account::officialId()) {
                a.meta.erase("timedFor");
                a.meta["offsaleAt"] = 0;
                changed = true;
            }
            continue;
        }
        if (!Online::isCatalogItem(a.kind) || a.meta.contains("timedFor") || a.meta.value("exclusive", false)) continue;
        // The year it was made in, then midnight UTC on November 1st of that year
        // (days from 1970 worked out by hand: timegm isn't on every system).
        const long long made = a.created ? a.created : Online::unixNow();
        long long year = 1970;
        auto daysTo = [](long long y) {   // days from 1970-01-01 to January 1st of year y
            const long long p = y - 1;
            return 365 * (y - 1970) + (p / 4 - 1969 / 4) - (p / 100 - 1969 / 100) + (p / 400 - 1969 / 400);
        };
        while (daysTo(year + 1) * 86400 <= made) ++year;
        const bool leap = (year % 4 == 0 && year % 100 != 0) || year % 400 == 0;
        const long long nov1 = daysTo(year) + 304 + (leap ? 1 : 0);   // Jan..Oct = 304 days (+1 in leap years)
        a.meta["timedFor"] = "gutstober";
        a.meta["offsaleAt"] = nov1 * 86400;
        changed = true;
    }
    if (changed) saveAssets();
}

void GbServer::load() {
    std::string text;
    if (readFile(m_opts.data / "accounts.json", text)) {
        json all = json::parse(text, nullptr, false);
        if (all.is_object())
            for (auto& [id, j] : all.items()) {
                User u;
                u.id = id;
                u.name = j.value("name", std::string("Player"));
                u.created = j.value("created", 0LL);
                u.lastSeen = j.value("lastSeen", 0LL);
                if (j.contains("ledger"))
                    for (const auto& e : j["ledger"])
                        if (e.is_array() && e.size() == 4)
                            u.ledger.push_back({e[0].get<long long>(), e[1].get<std::string>(), e[2].get<long long>(),
                                                e[3].get<std::string>()});
                if (j.contains("grants") && j["grants"].is_object())
                    for (auto& [k, v] : j["grants"].items()) if (v.is_string()) u.grants[k] = v.get<std::string>();
                if (j.contains("owned")) for (const auto& o : j["owned"]) if (o.is_string()) u.owned.insert(o.get<std::string>());
                if (j.contains("privacy") && j["privacy"].is_object()) {
                    auto ok = [](const std::string& v) { return v == "everyone" || v == "friends" || v == "nobody"; };
                    std::string st = j["privacy"].value("status", std::string("everyone")), jn = j["privacy"].value("join", std::string("everyone"));
                    u.privacyStatus = ok(st) ? st : "everyone";
                    u.privacyJoin = ok(jn) ? jn : "everyone";
                    std::string ms = j["privacy"].value("messages", std::string("everyone"));
                    u.privacyMessages = ok(ms) ? ms : "everyone";
                    std::string inv = j["privacy"].value("inventory", std::string("everyone"));
                    u.privacyInventory = ok(inv) ? inv : "everyone";
                    u.privacySearch = j["privacy"].value("search", std::string("nobody")) == "everyone" ? "everyone" : "nobody";
                }
                u.dnd = j.value("dnd", false) == true;
                u.notifyMuted.clear();
                if (j.contains("notifyMuted") && j["notifyMuted"].is_array())
                    for (const json& k : j["notifyMuted"]) if (k.is_string()) u.notifyMuted.push_back(k.get<std::string>());
                u.background = j.contains("background") && j["background"].is_string() ? j["background"].get<std::string>() : std::string();
                if (j.contains("levels") && j["levels"].is_object()) u.levels = j["levels"];
                if (j.contains("line") && j["line"].is_object()) u.line = j["line"];
                if (j.contains("cosmetics") && j["cosmetics"].is_object()) u.cosmetics = j["cosmetics"];
                if (j.contains("social") && j["social"].is_object()) u.social = j["social"];
                if (j.contains("missions") && j["missions"].is_object()) u.missions = j["missions"];
                if (j.contains("space") && j["space"].is_object()) u.space = j["space"];
                if (j.contains("farm") && j["farm"].is_object()) u.farm = j["farm"];
                u.ratingLimit = j.contains("ratingLimit") && j["ratingLimit"].is_string() ? j["ratingLimit"].get<std::string>() : std::string();
                if (j.contains("outfits") && j["outfits"].is_array()) u.outfits = j["outfits"];
                if (j.contains("inbox") && j["inbox"].is_array()) u.inbox = j["inbox"];
                if (j.contains("notes") && j["notes"].is_array()) u.notes = j["notes"];
                if (j.contains("receipts") && j["receipts"].is_array()) u.receipts = j["receipts"];
                if (j.contains("privateServers") && j["privateServers"].is_object()) u.privateServers = j["privateServers"];
                if (j.contains("sent") && j["sent"].is_array()) u.sent = j["sent"];
                if (j.contains("chats") && j["chats"].is_array()) u.chats = j["chats"];
                if (j.contains("partyInvites") && j["partyInvites"].is_array()) u.partyInvites = j["partyInvites"];
                for (const char* k : {"favorites", "recent", "itemFavorites"})
                    if (j.contains(k) && j[k].is_array())
                        for (const auto& g : j[k]) if (g.is_string())
                            (std::string(k) == "favorites" ? u.favorites : std::string(k) == "recent" ? u.recent : u.itemFavorites).push_back(g.get<std::string>());
                u.messageDay = j.value("messageDay", std::string());
                u.messagesToday = j.value("messagesToday", 0);
                u.blurb = j.value("blurb", std::string());
                if (j.contains("posts") && j["posts"].is_array()) u.posts = j["posts"];
                u.statusDay = j.value("statusDay", std::string());
                u.statusesToday = j.value("statusesToday", 0);
                if (j.contains("blocked") && j["blocked"].is_array())
                    for (const auto& b : j["blocked"]) if (b.is_string()) u.blocked.push_back(b.get<std::string>());
                u.reportDay = j.value("reportDay", std::string());
                u.reportsToday = j.value("reportsToday", 0);
                for (const char* k : {"pastNames", "played", "usedModels", "promos"})
                    if (j.contains(k) && j[k].is_array())
                        for (const auto& v : j[k])
                            if (v.is_string())
                                (std::string(k) == "played" ? u.played : std::string(k) == "usedModels" ? u.usedModels
                                 : std::string(k) == "promos" ? u.promos : u.pastNames).push_back(v.get<std::string>());
                if (j.contains("eventPlay") && j["eventPlay"].is_object()) u.eventPlay = j["eventPlay"];
                if (j.contains("eventClaims") && j["eventClaims"].is_array())
                    for (const auto& v : j["eventClaims"]) if (v.is_string()) u.eventClaims.push_back(v.get<std::string>());
                u.publicWeek = j.value("publicWeek", 0LL);
                u.publicThisWeek = j.value("publicThisWeek", 0);
                if (j.contains("gear") && j["gear"].is_array())
                    for (const auto& g : j["gear"]) if (g.is_string()) u.gear.push_back(g.get<std::string>());
                if (j.contains("emotes") && j["emotes"].is_array())
                    for (const auto& e : j["emotes"]) u.emotes.push_back(e.is_string() ? e.get<std::string>() : std::string());
                u.animPack = j.value("animPack", std::string());
                u.totpSecret = j.value("totpSecret", std::string());
                u.totpPending = j.value("totpPending", std::string());
                u.totpLast = j.value("totpLast", -1LL);
                u.recoveryPublicKey = j.value("recoveryPublicKey", std::string());
                u.recoveryKeyAt = j.value("recoveryKeyAt", 0LL);
                u.recoveredAt = j.value("recoveredAt", 0LL);
                if (j.contains("keys") && j["keys"].is_array())
                    for (const auto& k : j["keys"]) if (k.is_string()) u.keys.push_back(k.get<std::string>());
                u.keyRevoked = j.value("keyRevoked", false);
                u.uploadDay = j.value("uploadDay", std::string());
                u.uploadsToday = j.value("uploadsToday", 0);
                u.playDay = j.value("playDay", std::string());
                u.playEarned = j.value("playEarned", 0LL);
                u.lastPlay = j.value("lastPlay", 0LL);
                u.banned = j.value("banned", false);
                u.banReason = j.value("banReason", std::string());
                u.banNote = j.value("banNote", std::string());
                u.bannedAt = j.value("bannedAt", 0LL);
                u.bannedUntil = j.value("bannedUntil", 0LL);
                if (j.contains("warnings") && j["warnings"].is_array()) u.warnings = j["warnings"];
                if (j.contains("appeal") && j["appeal"].is_object()) u.appeal = j["appeal"];
                u.deleted = j.value("deleted", 0LL);
                u.username = j.value("username", std::string());
                u.userId = j.value("userId", 0LL);
                u.pwSalt = j.value("pwSalt", std::string());
                u.pwHash = j.value("pwHash", std::string());
                u.keyBlob = j.value("keyBlob", std::string());
                if (j.contains("avatar") && j["avatar"].is_object()) u.avatar = j["avatar"];
                if (j.contains("gameBadges") && j["gameBadges"].is_array()) u.gameBadges = j["gameBadges"];
                if (j.contains("learnProgress") && j["learnProgress"].is_object()) u.learnProgress = j["learnProgress"];
                for (const char* k : {"friends", "friendIn", "friendOut", "following", "followers"}) {
                    const std::string key = k;
                    std::set<std::string>& set = key == "friends" ? u.friends : key == "friendIn" ? u.friendIn
                                               : key == "friendOut" ? u.friendOut : key == "following" ? u.following : u.followers;
                    if (j.contains(k) && j[k].is_array())
                        for (const auto& f : j[k]) if (f.is_string()) set.insert(f.get<std::string>());
                }
                for (const std::string& k : u.keys) m_aliases[k] = id;
                m_users[id] = std::move(u);
            }
    }
    if (readFile(m_opts.data / "assets.json", text)) {
        json all = json::parse(text, nullptr, false);
        if (all.is_object())
            for (auto& [id, j] : all.items()) {
                Asset a;
                a.id = id;
                a.kind = j.value("kind", std::string());
                a.name = j.value("name", std::string());
                a.description = j.value("description", std::string());
                a.creator = j.value("creator", std::string());
                a.price = Online::alwaysFree(a.kind) ? 0LL : j.value("price", 0LL);
                a.created = j.value("created", 0LL);
                a.sales = j.value("sales", 0LL);
                a.plays = j.value("plays", 0LL);
                a.size = j.value("size", (size_t)0);
                if (j.contains("meta")) a.meta = j["meta"];
                if (j.contains("badges") && j["badges"].is_array()) a.badges = j["badges"];
                if (j.contains("days") && j["days"].is_object()) a.days = j["days"];
                if (j.contains("earned") && j["earned"].is_object()) a.earned = j["earned"];
                if (j.contains("comments") && j["comments"].is_array()) a.comments = j["comments"];
                a.thumb = j.value("thumb", 0LL);
                a.num = j.value("num", 0LL);
                a.icon = j.value("icon", 0LL);
                // (older files kept a game's likes in meta)
                const json& m = a.meta.is_object() ? a.meta : json::object();
                a.likes = j.value("likes", m.value("likes", 0LL));
                a.dislikes = j.value("dislikes", m.value("dislikes", 0LL));
                if (j.contains("votes") && j["votes"].is_object()) a.votes = j["votes"];
                if (j.contains("versions") && j["versions"].is_array())
                    for (const json& x : j["versions"])
                        if (x.is_object() && x.contains("v") && x["v"].is_number_integer()) a.versions.push_back(x);
                if (j.contains("updateLog") && j["updateLog"].is_array())
                    for (const json& x : j["updateLog"]) if (x.is_object()) a.updateLog.push_back(x);
                if (j.contains("banLists") && j["banLists"].is_array())
                    for (const json& x : j["banLists"]) if (x.is_string()) a.banLists.push_back(x.get<std::string>());
                if (j.contains("banPasses") && j["banPasses"].is_array())
                    for (const json& x : j["banPasses"]) if (x.is_string()) a.banPasses.push_back(x.get<std::string>());
                if (j.contains("testers") && j["testers"].is_array())
                    for (const json& x : j["testers"]) if (x.is_string()) a.testers.push_back(x.get<std::string>());
                if (j.contains("testerNotes") && j["testerNotes"].is_object()) a.testerNotes = j["testerNotes"];
                a.updateLogDay = j.value("updateLogDay", std::string());
                a.updateLogToday = j.value("updateLogToday", 0);
                a.limited = j.value("limited", false);
                a.stock = j.value("stock", 0LL);
                if (j.contains("copies") && j["copies"].is_array())
                    for (const json& c : j["copies"])
                        if (c.is_object() && c.contains("serial") && c["serial"].is_number_integer() && c.contains("owner") && c["owner"].is_string())
                            a.copies.push_back({{"serial", c["serial"].get<long long>()}, {"owner", c["owner"]},
                                                {"price", c.contains("price") && c["price"].is_number_integer() ? c["price"].get<long long>() : 0LL}});
                if (j.contains("shots") && j["shots"].is_array())
                    for (const json& s : j["shots"])
                        if (s.is_object() && s.contains("id") && s["id"].is_string()) a.shots.push_back(s);
                // (game passes and developer products too: they were dropped on every restart before)
                if (Online::validKind(a.kind) || a.kind == "gamepass" || a.kind == "devproduct") m_assets[id] = a;
            }
    }
    loadGroups();
    loadChannels();   // ServerGroupChannels.cpp
    loadReports();
    loadConnect();
    loadStaffLog();
    loadPromos();
    loadRoadmap();
    loadEvents();
    loadLineRewards();
    loadBanLists();
    loadArt();
    loadAudio();
    loadExperiments();
    loadShareLinks();
    loadPastes();
    loadFeedback();
    loadSubs();
    loadJobs();
    loadCalendar();
    loadTournaments();
    loadDiscover();
    loadPress();
    loadImages();
    loadKanban();
    loadVideos();
    loadStreams();
    loadAcademy();
    if (std::string text; readFile(m_opts.data / "boltworks.json", text)) {
        json all = json::parse(text, nullptr, false);
        if (all.is_array()) m_boltworks = all;
    }
    loadForum();
    loadTrades();
    loadPastTrades();
    loadUpdates();
    loadIds();
    log("loaded " + std::to_string(m_users.size()) + " accounts, " + std::to_string(m_assets.size()) + " uploads and " +
        std::to_string(m_groups.size()) + " groups from " + m_opts.data.string());
}
