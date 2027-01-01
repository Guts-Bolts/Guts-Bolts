// Items after they're made: editing catalog items, Limiteds (numbered copies that people
// resell and trade), thumbs up / down and icons for games, making models public or private,
// and the update log staff post on the website. (worker/server.js has the same requests,
// rules and answers.)
#include "Server.h"
#include "ServerUtil.h"
#include "../core/Account.h"
#include "../online/Protocol.h"

#include <algorithm>
#include <cctype>

using json = nlohmann::json;
using namespace ServerUtil;

namespace {
constexpr int       kPublicModelsPerWeek = 5;
constexpr size_t    kTradeItems          = 4;     // items on each side of a trade
constexpr size_t    kOpenTrades          = 20;    // trades someone can have waiting
constexpr size_t    kMaxTrades           = 3000;  // kept (the open ones, and a month of finished ones)
constexpr long long kKeepTradesFor       = 30 * 86400;
// Past trades (worker/server.js has the same): a trade nobody answers expires after kTradeExpiry.
// Every finished trade goes in both people's Past trades, kept for kKeepPastTrades (at most
// kMaxPastTrades in all), kPastTradesPage to a page. Only the two people in a trade see it.
constexpr long long kTradeExpiry         = 30 * 86400;
constexpr long long kKeepPastTrades      = 365 * 86400;
constexpr size_t    kMaxPastTrades       = 50000;
constexpr long long kPastTradesPage      = 20;
// Screenshots on a game's page (worker/server.js has the same): up to kMaxShots pictures,
// .png, .jpg or .webp, up to kShotSize each.
constexpr size_t    kMaxShots            = 5;
constexpr size_t    kShotSize            = 2u << 20;
constexpr size_t    kMaxUpdates          = 300;
constexpr size_t    kMaxItemFavorites    = 500;   // catalog items on someone's wishlist
constexpr int       kTemplateW = 585, kTemplateH = 559;   // shirts and pants
constexpr unsigned  kTShirtMaxSide = 1024;
const char* const   kUpdateTags[] = {"Engine", "Studio", "Website", "Player", "Server", "Fix"};

long long weekOf(long long t) { return t / (7 * 86400); }
bool canBeLimited(const std::string& kind) { return Online::isAccessory(kind) || kind == "face"; }

// A PNG's width and height (false if it isn't a PNG).
bool pngSize(const std::string& d, unsigned& w, unsigned& h) {
    if (d.size() <= 24 || d.compare(0, 4, "\x89PNG") != 0) return false;
    auto u = [&](size_t i) { return (unsigned)(unsigned char)d[i]; };
    w = u(16) << 24 | u(17) << 16 | u(18) << 8 | u(19);
    h = u(20) << 24 | u(21) << 16 | u(22) << 8 | u(23);
    return true;
}
bool jpgFile(const std::string& d) {
    return d.size() > 3 && (unsigned char)d[0] == 0xFF && (unsigned char)d[1] == 0xD8 && (unsigned char)d[2] == 0xFF;
}
bool webpFile(const std::string& d) { return d.size() > 12 && d.compare(0, 4, "RIFF") == 0 && d.compare(8, 4, "WEBP") == 0; }
// "png", "jpg", "webp", or "" if it isn't one of those.
std::string pictureType(const std::string& d) {
    unsigned w = 0, h = 0;
    return pngSize(d, w, h) ? "png" : jpgFile(d) ? "jpg" : webpFile(d) ? "webp" : "";
}
bool tradeDone(const std::string& status) {
    return status == "accepted" || status == "declined" || status == "cancelled" || status == "expired" || status == "failed";
}
std::string tshirtProblem(const std::string& data) {
    unsigned w = 0, h = 0;
    const bool png = pngSize(data, w, h);
    if (!png && !jpgFile(data)) return "T-shirts must be .png or .jpg pictures.";
    if (png && (w > kTShirtMaxSide || h > kTShirtMaxSide))
        return "T-shirt pictures can be at most " + std::to_string(kTShirtMaxSide) + " x " + std::to_string(kTShirtMaxSide) + ".";
    return "";
}
// Why someone can't see a thing (like GbServer::op "get").
std::string noSeeText(const std::string& kind, const json& meta) {
    const std::string review = meta.is_object() ? meta.value("review", std::string()) : std::string();
    return review == "pending" ? "This is waiting for a staff check." : review == "rejected" ? "This didn't pass the staff check."
         : kind == "animation" ? "This animation is private." : kind == "audio" ? "This sound is private."
         : kind == "decal" ? "This decal is private." : "This model is private.";
}
// An id sent as text or as a number; a whole number sent as a number or as text.
std::string idText(const json& v) {
    if (v.is_string()) return v.get<std::string>();
    if (v.is_number_integer()) return std::to_string(v.get<long long>());
    return "";
}
long long wholeNumber(const json& v) {
    if (v.is_number()) return v.get<long long>();
    if (v.is_string()) { try { return std::stoll(v.get<std::string>()); } catch (...) {} }
    return 0;
}
} // namespace

// --- Limiteds -----------------------------------------------------------------------

json GbServer::copiesOf(const User& u) const {   // only Limited U copies can be traded
    json out = json::array();
    for (const auto& [id, a] : m_assets) {
        if (!a.limited || (a.meta.is_object() && a.meta.value("limitedType", std::string("limited_u")) != "limited_u")) continue;
        for (const json& c : a.copies)
            if (c.value("owner", std::string()) == u.id)
                out.push_back({{"id", a.id}, {"name", a.name}, {"kind", a.kind}, {"serial", c.value("serial", 0LL)}, {"price", c.value("price", 0LL)}});
    }
    return out;
}

// After copies change hands: `owned` (what you can wear) follows the copies you hold.
void GbServer::syncOwned(User& u, const Asset& a) {
    const bool has = std::any_of(a.copies.begin(), a.copies.end(), [&](const json& c) { return c.value("owner", std::string()) == u.id; });
    if (has) u.owned.insert(a.id);
    if (!has && a.creator != u.id) {
        u.owned.erase(a.id);
        if (u.avatar.is_object() && u.avatar.contains("wearing") && u.avatar["wearing"].is_array()) {
            json keep = json::array();
            for (const json& w : u.avatar["wearing"])   // (and the pieces of it, if it's a body bundle)
                if (w != a.id && !(w.is_string() && w.get<std::string>().rfind(a.id + "-", 0) == 0)) keep.push_back(w);
            u.avatar["wearing"] = keep;
        }
    }
    saveUsers();
}

bool GbServer::isOffsale(const Asset& a) const {
    if (!a.meta.is_object()) return false;
    const long long off = a.meta.value("offsaleAt", 0LL);
    return a.meta.value("staffOffsale", false) || (off > 0 && Online::unixNow() >= off);
}

// Wishlist alerts (worker/server.js wishlistAlert has the same rules): an item got cheaper,
// or came back on sale, so everyone with it in their favourites gets a bell note. Not the
// person who changed it, not people who already own it, only people who can still see it.
void GbServer::wishlistAlert(const Asset& a, long long priceBefore, bool offsaleBefore, const User& by) {
    if (isOffsale(a)) return;
    const bool backOnSale = offsaleBefore, cheaper = a.price < priceBefore;
    if (!backOnSale && !cheaper) return;
    const std::string cost = a.price > 0 ? std::to_string(a.price) + " Bolts" : "free";
    const std::string text = backOnSale ? a.name + " from your favourites is back on sale (" + cost + ")!"
        : a.price > 0 ? a.name + " from your favourites dropped from " + std::to_string(priceBefore) + " to " + std::to_string(a.price) + " Bolts!"
        : a.name + " from your favourites is free now!";
    int sent = 0;
    for (auto& [id, u] : m_users) {
        if (sent >= 2000) break;   // (most people one change rings; the rest still see the new price)
        if (u.id == by.id || u.owned.count(a.id)) continue;
        if (std::find(u.itemFavorites.begin(), u.itemFavorites.end(), a.id) == u.itemFavorites.end()) continue;
        if (!canSee(a, u)) continue;
        notify(&u, "wishlist", text, a.id, false);
        ++sent;
    }
    if (sent) saveUsers();
}

json GbServer::limitedJson(const Asset& a) const {
    if (!a.limited) return nullptr;
    long long resellers = 0, lowest = 0;
    for (const json& c : a.copies) {
        const long long p = c.value("price", 0LL);
        if (p <= 0) continue;
        lowest = resellers == 0 ? p : std::min(lowest, p);
        ++resellers;
    }
    return {{"stock", a.stock}, {"sold", a.sales}, {"left", std::max(0LL, a.stock - a.sales)}, {"resellers", resellers}, {"lowest", lowest}};
}

// --- Public models: a few a week, unless you're Verified ------------------------------

int GbServer::publicModelsLeft(const User& u) const {
    if (isVerified(u)) return -1;
    const int used = u.publicWeek == weekOf(Online::unixNow()) ? u.publicThisWeek : 0;
    return std::max(0, kPublicModelsPerWeek - used);
}
void GbServer::countPublicModel(User& u) {
    if (isVerified(u)) return;
    const long long w = weekOf(Online::unixNow());
    if (u.publicWeek != w) { u.publicWeek = w; u.publicThisWeek = 0; }
    u.publicThisWeek++;
    saveUsers();
}
std::string GbServer::publicModelLimitText() {
    return "You've made " + std::to_string(kPublicModelsPerWeek) +
           " models public this week. Publish it as private for now, or get Verified for no limit.";
}

// --- The requests -------------------------------------------------------------------

// Gift boxes (worker/server.js openGiftBoxes): a timed item staff point at another item
// (meta.giftItem). Once the box goes off sale, everyone who owns it gets that item. Checked
// at most every 30 seconds, so people who get a box later (a trade) get it too. A Limited
// box gives one per copy ("gifted"), so passing a copy around doesn't hand out more.
void GbServer::openGiftBoxes() {
    const long long now = Online::unixNow();
    if (m_giftsChecked && now - m_giftsChecked < 30) return;
    m_giftsChecked = now;
    bool changed = false;
    for (auto& [boxId, box] : m_assets) {
        if (!box.meta.is_object()) continue;
        const std::string giftId = box.meta.value("giftItem", std::string());
        const long long off = box.meta.value("offsaleAt", 0LL);
        if (giftId.empty() || giftId == boxId || off <= 0 || now < off) continue;
        auto g = m_assets.find(giftId);
        if (g == m_assets.end()) continue;
        Asset& gift = g->second;
        auto give = [&](User* u) {
            if (!u || u->owned.count(gift.id)) return;
            u->owned.insert(gift.id);
            giveBundle(*u, gift);
            gift.sales++;
            changed = true;
            notify(u, "gift", "Your " + box.name + " opened! You got " + gift.name + ".", gift.id);
        };
        if (box.limited) {
            for (json& c : box.copies) {
                if (c.value("gifted", false)) continue;
                give(findUser(c.value("owner", std::string())));
                c["gifted"] = true;
                changed = true;
            }
        } else {
            for (auto& [uid, u] : m_users) if (u.owned.count(boxId)) give(&u);
        }
    }
    if (changed) { saveAssets(); saveUsers(); }
}

// Auctions (worker/server.js finishAuctions): staff put an Exclusive item up for bids. The top
// `copies` bidders win it when time runs out. Bolts are held while you're winning and come back
// as soon as someone outbids you. A bid in the last few minutes adds time. The winning Bolts go
// to nobody (they leave the game).
static constexpr long long kAuctionMostCopies = 100, kAuctionMostHours = 720, kAuctionMostBid = 10000000;
static constexpr long long kAuctionExtend = 300;   // seconds: a late bid makes sure at least this much is left

bool GbServer::auctionOpen(const Asset& a, long long now) {
    if (!a.meta.is_object() || !a.meta.contains("auction") || !a.meta["auction"].is_object()) return false;
    const json& au = a.meta["auction"];
    return !au.value("done", false) && !au.value("cancelled", false) && now < au.value("endsAt", 0LL);
}

json GbServer::auctionJson(const Asset& a, const User* me) const {
    if (!a.meta.is_object() || !a.meta.contains("auction") || !a.meta["auction"].is_object()) return nullptr;
    const json& au = a.meta["auction"];
    const json bidsIn = au.value("bids", json::array());
    json bids = json::array();
    long long mine = 0;
    for (const json& b : bidsIn) {
        const std::string by = b.value("by", std::string());
        auto u = m_users.find(by);
        bids.push_back({{"id", by}, {"name", u != m_users.end() ? u->second.name : std::string("?")}, {"userId", u != m_users.end() ? u->second.userId : 0},
                        {"amount", b.value("amount", 0LL)}, {"at", b.value("at", 0LL)}});
        if (me && by == me->id) mine = b.value("amount", 0LL);
    }
    const long long copies = au.value("copies", 1LL), minBid = au.value("minBid", 1LL);
    json j = {{"copies", copies}, {"minBid", minBid}, {"startedAt", au.value("startedAt", 0LL)}, {"endsAt", au.value("endsAt", 0LL)},
              {"done", au.value("done", false)}, {"bids", bids}, {"myBid", mine},
              {"need", (long long)bidsIn.size() < copies || bidsIn.empty() ? minBid : bidsIn.back().value("amount", 0LL) + 1}};
    if (au.value("cancelled", false)) j["cancelled"] = true;
    return j;
}

void GbServer::finishAuctions() {
    const long long now = Online::unixNow();
    bool changed = false;
    for (auto& [id, a] : m_assets) {
        if (!a.meta.is_object() || !a.meta.contains("auction") || !a.meta["auction"].is_object()) continue;
        json& au = a.meta["auction"];
        if (au.value("done", false) || now < au.value("endsAt", 0LL)) continue;
        au["done"] = true;
        changed = true;
        for (const json& b : au.value("bids", json::array())) {
            User* u = findUser(b.value("by", std::string()));
            if (!u) continue;
            const long long amount = b.value("amount", 0LL);
            if (u->owned.count(a.id)) {   // (they got it some other way meanwhile: their Bolts back)
                add(*u, amount, "Auction for " + a.name + " (you already had it)", "auctionback:" + a.id + ":" + Account::randomHex(4));
                continue;
            }
            u->owned.insert(a.id);
            giveBundle(*u, a);
            a.sales++;
            notify(u, "auction", "You won the auction for " + a.name + " with a bid of " + std::to_string(amount) + " Bolts! It's yours.", a.id);
        }
    }
    if (changed) { saveAssets(); saveUsers(); }
}

json GbServer::itemOp(const std::string& name, User& me, const json& args) {
    const long long now = Online::unixNow();
    auto str = [&](const char* k) { return args.contains(k) && args[k].is_string() ? args[k].get<std::string>() : std::string(); };
    auto num = [&](const char* k) { return args.contains(k) && args[k].is_number() ? args[k].get<long long>() : 0LL; };
    auto arg = [&](const char* k) { return args.contains(k) ? args[k] : json(); };
    auto assetReply = [&](const Asset& a) { json r = okay(); r["asset"] = publicAsset(a, &me); return r; };
    // A Limited's copy with this number (null if there's no such copy).
    auto copyIn = [](Asset& a, long long serial) -> json* {
        if (!a.limited) return nullptr;
        for (json& c : a.copies) if (c.value("serial", 0LL) == serial) return &c;
        return nullptr;
    };
    auto copyOf = [&](const std::string& id, long long serial) -> json* {
        auto it = findAsset(id);
        return it == m_assets.end() ? nullptr : copyIn(it->second, serial);
    };

    // --- Games: thumbs up or down (you have to have played it first), and icons ---
    if (name == "game.vote") {
        auto it = findAsset(str("id"));
        if (it == m_assets.end() || it->second.kind != "game") return fail("That game doesn't exist (any more).");
        Asset& a = it->second;
        if (!canSee(a, me)) return fail(noPlayText(a));   // (a game staff took down, or one you can't see)
        if (std::find(me.played.begin(), me.played.end(), a.id) == me.played.end() && a.creator != me.id)
            return fail("Play the game first, then you can vote.");
        const long long n = num("vote"), v = n > 0 ? 1 : n < 0 ? -1 : 0;
        if (!a.votes.is_object()) a.votes = json::object();
        const long long old = a.votes.value(me.id, 0LL);
        if (old == 1) a.likes--; else if (old == -1) a.dislikes--;
        if (v == 0) a.votes.erase(me.id); else a.votes[me.id] = v;
        if (v == 1) a.likes++;
        if (v == -1) a.dislikes++;
        saveAssets();
        return assetReply(a);
    }
    if (name == "model.vote") {
        // Thumbs up or down on a Library model: one vote each (vote 0 takes it back). You have to
        // have inserted it first (Studio's Toolbox, or a script's require), and not on your own.
        auto it = findAsset(str("id"));
        if (it == m_assets.end() || it->second.kind != "model") return fail("That model doesn't exist (any more).");
        Asset& a = it->second;
        if (!canSee(a, me)) return fail(noSeeText(a.kind, a.meta));
        if (a.creator == me.id) return fail("You can't rate your own model.");
        if (std::find(me.usedModels.begin(), me.usedModels.end(), a.id) == me.usedModels.end())
            return fail("Insert it in Studio first (from the Toolbox), then you can rate it.");
        const long long n = num("vote"), v = n > 0 ? 1 : n < 0 ? -1 : 0;
        if (!a.votes.is_object()) a.votes = json::object();
        const long long old = a.votes.value(me.id, 0LL);
        if (old == 1) a.likes--; else if (old == -1) a.dislikes--;
        if (v == 0) a.votes.erase(me.id); else a.votes[me.id] = v;
        if (v == 1) a.likes++;
        if (v == -1) a.dislikes++;
        saveAssets();
        json r = assetReply(a);
        r["used"] = true;
        return r;
    }
    if (name == "icon.set") {
        // A game's icon: a small square picture (PNG or JPG, up to 200 KB).
        auto it = findAsset(str("id"));
        if (it == m_assets.end() || it->second.kind != "game") return fail("That game doesn't exist (any more).");
        Asset& a = it->second;
        if (a.creator != me.id && !isStaff(me)) return fail("You can only change your own games.");
        std::string data;
        if (!Online::base64Decode(str("data"), data)) return fail("The picture got scrambled. Try again.");
        const bool png = data.size() > 8 && data.compare(0, 4, "\x89PNG") == 0;
        const bool jpg = data.size() > 3 && (unsigned char)data[0] == 0xFF && (unsigned char)data[1] == 0xD8;
        if (!png && !jpg) return fail("Icons must be .png or .jpg.");
        if (data.size() > 200 * 1024) return fail("That icon is too big (the most is 200 KB).");
        if (!writeFile(m_opts.data / "files" / ("icon-" + a.id), data)) return fail("The server couldn't save that picture.");
        a.icon = now;
        saveAssets();
        json r = okay(); r["asset"] = publicAsset(a); return r;
    }
    if (name == "icon.get") {   // a game's icon (the app shows it while you connect)
        auto it = findAsset(str("id"));
        if (it != m_assets.end() && !canSee(it->second, me)) return fail(noSeeText(it->second.kind, it->second.meta));
        if (it == m_assets.end()) return fail("That game doesn't exist (any more).");
        const Asset& a = it->second;
        std::string data;
        const bool has = a.icon && readFile(m_opts.data / "files" / ("icon-" + a.id), data);
        const User* c = findUser(a.creator);
        json r = okay();
        r["data"] = has ? Online::base64Encode(data) : std::string();
        r["icon"] = has ? a.icon : 0LL;
        r["name"] = a.name;
        r["creatorName"] = c ? c->name : std::string();
        return r;
    }
    if (name == "model.access") {
        // Make one of your Library things (a model, animation, sound or decal) public or private.
        auto it = findAsset(str("id"));
        if (it == m_assets.end() || !Online::hasAccess(it->second.kind)) return fail("That doesn't exist (any more).");
        Asset& a = it->second;
        if (a.creator != me.id && !isStaff(me)) return fail("You can only change your own things.");
        const std::string access = str("access") == "private" ? "private" : "public";
        if (!a.meta.is_object()) a.meta = json::object();
        if (access == "public" && a.meta.value("access", std::string("public")) != "public" && a.kind == "model") {
            if (publicModelsLeft(me) == 0) return fail(publicModelLimitText());
            countPublicModel(me);
        }
        a.meta["access"] = access;
        saveAssets();
        json r = assetReply(a); r["me"] = meJson(me); return r;
    }

    // --- Auctions (staff start them on an Exclusive item; anyone signed up bids) ---
    if (name == "auction.start") {
        if (!isStaff(me)) return fail("Only staff can start auctions.");
        auto it = findAsset(str("id"));
        if (it == m_assets.end() || !Online::isCatalogItem(it->second.kind)) return fail("That item doesn't exist (any more).");
        Asset& a = it->second;
        if (!a.meta.is_object() || !a.meta.value("exclusive", false)) return fail("Only Exclusive items can be auctioned. Tick Exclusive on the item first.");
        if (a.limited) return fail("Limited items can't be auctioned (their copies are numbered).");
        if (!a.meta.value("review", std::string()).empty()) return fail("This hasn't passed the staff check yet, so nobody else can see it to bid.");
        if (auctionOpen(a, now)) return fail("This item is already up for auction.");
        const long long copies = std::clamp(num("copies"), 1LL, kAuctionMostCopies), minBid = std::clamp(num("minBid"), 1LL, kAuctionMostBid);
        const double hours = args.contains("hours") && args["hours"].is_number() ? args["hours"].get<double>() : 0.0;
        if (!(hours >= 1 && hours <= (double)kAuctionMostHours)) return fail("An auction runs for 1 to " + std::to_string(kAuctionMostHours) + " hours.");
        a.meta["auction"] = {{"copies", copies}, {"minBid", minBid}, {"startedAt", now}, {"endsAt", now + (long long)std::llround(hours * 3600)},
                             {"bids", json::array()}, {"done", false}};
        staffDid(me, "auction", "Started an auction for \"" + a.name + "\" (" + std::to_string(copies) + (copies == 1 ? " copy" : " copies") +
                 ", from " + std::to_string(minBid) + " Bolts)", a.creator);
        saveAssets();
        return assetReply(a);
    }
    if (name == "auction.bid") {
        auto it = findAsset(str("id"));
        if (it == m_assets.end() || !it->second.meta.is_object() || !it->second.meta.contains("auction")) return fail("That item isn't up for auction.");
        Asset& a = it->second;
        if (!auctionOpen(a, now)) return fail("That auction is over.");
        if (me.owned.count(a.id)) return fail("You already have " + a.name + ".");
        json& au = a.meta["auction"];
        json& bids = au["bids"];
        const long long copies = au.value("copies", 1LL), amount = num("amount");
        json* mine = nullptr;
        for (json& b : bids) if (b.value("by", std::string()) == me.id) mine = &b;
        const long long had = mine ? mine->value("amount", 0LL) : 0LL;
        const long long need = mine ? had + 1 : (long long)bids.size() < copies ? au.value("minBid", 1LL) : bids.back().value("amount", 0LL) + 1;
        if (amount < need || amount > kAuctionMostBid)
            return fail(mine ? "Bid more than your last bid (" + std::to_string(had) + " Bolts)." : "Bid at least " + std::to_string(need) + " Bolts.");
        const long long more = amount - had;   // (raising your bid only takes the difference)
        if (balance(me) < more) return fail("You need " + std::to_string(more - balance(me)) + " more Bolts for that bid.");
        add(me, -more, std::string(mine ? "Raised your bid on " : "Bid on ") + a.name, "bid:" + a.id + ":" + Account::randomHex(4));
        if (mine) { (*mine)["amount"] = amount; (*mine)["at"] = now; }
        else bids.push_back({{"by", me.id}, {"amount", amount}, {"at", now}});
        std::stable_sort(bids.begin(), bids.end(), [](const json& x, const json& y) {   // highest first; a tie goes to whoever bid first
            const long long ax = x.value("amount", 0LL), ay = y.value("amount", 0LL);
            return ax != ay ? ax > ay : x.value("at", 0LL) < y.value("at", 0LL);
        });
        while ((long long)bids.size() > copies) {   // pushed off the list: their Bolts back
            const json out = bids.back();
            bids.erase(bids.end() - 1);
            User* u = findUser(out.value("by", std::string()));
            if (!u) continue;
            const long long back = out.value("amount", 0LL);
            add(*u, back, "Outbid on " + a.name + " (your Bolts back)", "outbid:" + a.id + ":" + Account::randomHex(4));
            notify(u, "auction", "Someone outbid you on " + a.name + ". Your " + std::to_string(back) + " Bolts are back. Bid again to get it!", a.id);
        }
        if (au.value("endsAt", 0LL) - now < kAuctionExtend) au["endsAt"] = now + kAuctionExtend;
        saveAssets(); saveUsers();
        json r = assetReply(a); r["me"] = meJson(me); return r;
    }
    if (name == "auction.cancel") {
        if (!isStaff(me)) return fail("Only staff can cancel auctions.");
        auto it = findAsset(str("id"));
        if (it == m_assets.end() || !auctionOpen(it->second, now)) return fail("That item isn't up for auction.");
        Asset& a = it->second;
        json& au = a.meta["auction"];
        for (const json& b : au.value("bids", json::array())) {
            User* u = findUser(b.value("by", std::string()));
            if (!u) continue;
            const long long back = b.value("amount", 0LL);
            add(*u, back, "Auction for " + a.name + " was cancelled (your Bolts back)", "auctionback:" + a.id + ":" + Account::randomHex(4));
            notify(u, "auction", "The auction for " + a.name + " was cancelled. Your " + std::to_string(back) + " Bolts are back.", a.id);
        }
        au["bids"] = json::array();
        au["done"] = true;
        au["cancelled"] = true;
        staffDid(me, "auction", "Cancelled the auction for \"" + a.name + "\"", a.creator);
        saveAssets(); saveUsers();
        json r = assetReply(a); r["me"] = meJson(me); return r;
    }

    // --- Favourite catalog items (a wishlist), counted for the catalog's "Most Favorited" ---
    if (name == "item.favorite") {
        if (me.userId == 0) return fail("Sign up first.");
        auto it = findAsset(str("id"));
        if (it == m_assets.end()) return fail("That item doesn't exist (any more).");
        Asset& a = it->second;
        auto& favs = me.itemFavorites;
        const bool had = std::find(favs.begin(), favs.end(), a.id) != favs.end();
        const bool want = !(args.contains("on") && args["on"].is_boolean() && !args["on"].get<bool>());
        if ((!Online::isCatalogItem(a.kind) && !auctionOpen(a, now) && !(had && !want)) || !canSee(a, me))
            return fail("That item doesn't exist (any more).");
        if (!a.meta.is_object()) a.meta = json::object();
        long long count = a.meta.value("favorites", 0LL);
        if (want && !had) {
            if (favs.size() >= kMaxItemFavorites) return fail("You have " + std::to_string(kMaxItemFavorites) + " favourite items. Take one off first.");
            favs.insert(favs.begin(), a.id);
            ++count;
            tally(&a, "favs");   // (Create > Stats: favourites over time, ServerDashboard.cpp)
        } else if (!want && had) {
            favs.erase(std::remove(favs.begin(), favs.end(), a.id), favs.end());
            count = std::max(0LL, count - 1);
            tally(&a, "unfavs");
        }
        a.meta["favorites"] = count;
        saveUsers();
        saveAssets();
        return assetReply(a);
    }

    // --- Editing items (their creator or staff) ---
    if (name == "item.edit") {
        auto it = findAsset(str("id"));
        if (it == m_assets.end() || !Online::isCatalogItem(it->second.kind)) return fail("That item doesn't exist (any more).");
        Asset& a = it->second;
        if (a.creator != me.id && !isStaff(me)) return fail("Only the item's creator or staff can change it.");
        const long long priceBefore = a.price;          // (for the wishlist alert)
        const bool offsaleBefore = isOffsale(a);
        if (args.contains("name")) {
            const std::string title = say(str("name"), 50);
            if (title.empty()) return fail("Give it a name.");
            a.name = title;
        }
        if (args.contains("description")) a.description = say(str("description"), 1000, true);
        if (args.contains("price")) {
            const long long price = std::clamp(num("price"), 0LL, 1000000LL);
            const User* creator = findUser(a.creator);
            if (price > 0 && !isVerified(creator ? *creator : me) && !isStaff(me)) return fail("Only Verified creators can sell things.");
            a.price = price;
        }
        if (!a.meta.is_object()) a.meta = json::object();
        bool newClubItem = false;
        if (args.contains("clubGift")) {
            // A Boltworks Club item: free for members of this tier or higher ("" = a normal item).
            if (!isStaff(me)) return fail("Only staff can make Boltworks Club items.");
            const std::string tier = str("clubGift");
            if (!tier.empty() && tier != "bwc" && tier != "tbc" && tier != "obc") return fail("Pick bwc, tbc or obc for a Boltworks Club item.");
            if (!tier.empty() && !Online::isCatalogItem(a.kind)) return fail("Only catalog items can be Boltworks Club items.");
            if (!tier.empty() && a.limited) return fail("A Limited can't be a Boltworks Club item (its copies are numbered).");
            newClubItem = !tier.empty() && a.meta.value("clubGift", std::string()) != tier;
            if (tier.empty()) a.meta.erase("clubGift"); else a.meta["clubGift"] = tier;
        }
        if (args.contains("exclusive") || args.contains("giftItem")) {
            if (!isStaff(me)) return fail("Only staff can make items Exclusive or gift boxes.");
            if (args.contains("exclusive")) {
                if (args["exclusive"] == true) a.meta["exclusive"] = true; else a.meta.erase("exclusive");
            }
            if (args.contains("giftItem")) {
                std::string want = str("giftItem");
                while (!want.empty() && std::isspace((unsigned char)want.back())) want.pop_back();
                while (!want.empty() && std::isspace((unsigned char)want.front())) want.erase(want.begin());
                if (want.rfind("gb:", 0) == 0) want = want.substr(3);
                if (want.empty()) a.meta.erase("giftItem");
                else {
                    auto g = findAsset(want);
                    if (g == m_assets.end() || !Online::isCatalogItem(g->second.kind)) return fail("There's no item with ID " + want + " to put in the gift box.");
                    if (g->first == a.id) return fail("A gift box can't give itself.");
                    if (g->second.limited) return fail("A gift box can't give a Limited item (its copies are numbered).");
                    a.meta["giftItem"] = g->first;
                }
            }
        }
        if (args.contains("offsaleAt")) {   // a timed item: off sale from then on (0 = for sale for good)
            a.meta["offsaleAt"] = std::max(0LL, num("offsaleAt"));
            if (a.meta.value("timedFor", std::string()).empty()) a.meta["timedFor"] = "set";
        }
        if (args.contains("staffOffsale")) {
            if (!isStaff(me)) return fail("Only staff can take an item off sale or put it back on sale.");
            a.meta["staffOffsale"] = args["staffOffsale"] == true;
        }
        if (a.kind == "hat" && args.contains("style")) a.meta["style"] = std::clamp(num("style"), 1LL, 3LL);   // the hat's shape
        const bool picture = a.kind == "shirt" || a.kind == "pants" || a.kind == "face" || a.kind == "tshirt";
        if (picture && !str("data").empty()) {   // a new clothing / face picture
            std::string data;
            if (!Online::base64Decode(str("data"), data)) return fail("The upload got scrambled. Try again.");
            unsigned w = 0, h = 0;
            const bool png = pngSize(data, w, h);
            if (a.kind == "face") {
                if (!png) return fail("Faces must be .png pictures.");
            } else if (a.kind == "tshirt") {
                if (std::string problem = tshirtProblem(data); !problem.empty()) return fail(problem);
            } else if (!png || w != (unsigned)kTemplateW || h != (unsigned)kTemplateH) {
                return fail("Clothing pictures must be " + std::to_string(kTemplateW) + " x " + std::to_string(kTemplateH) + " .png files.");
            }
            if (data.size() > Online::maxSize(a.kind)) return fail("That's too big.");
            if (!writeFile(blobPath(a.id), data)) return fail("The server couldn't save that file.");
            if ((a.kind == "face" || a.kind == "tshirt") && data.size() <= 400 * 1024 &&
                writeFile(m_opts.data / "files" / ("thumb-" + a.id), data))
                a.thumb = now;
            a.meta["image"] = true;
            a.meta["ext"] = a.kind == "tshirt" && !png ? "jpg" : "png";
            a.size = data.size();
        }
        a.meta["updated"] = now;
        saveAssets();
        wishlistAlert(a, priceBefore, offsaleBefore, me);
        int given = 0;
        if (newClubItem) for (auto& [uid, u] : m_users) given += giveClubItems(u, &a);   // members who already qualify
        json r = assetReply(a);
        if (newClubItem) r["clubGiven"] = given;
        return r;
    }
    if (name == "item.give") {
        // Staff hand an item to someone (event prizes, Exclusive hats). Free, and it's theirs for good.
        if (!isStaff(me)) return fail("Only staff can give items away.");
        auto it = findAsset(str("id"));
        if (it == m_assets.end() || !Online::isCatalogItem(it->second.kind)) return fail("That item doesn't exist (any more).");
        Asset& a = it->second;
        if (a.limited) return fail("Limited items can't be given away (their copies are numbered).");
        User* u = findPerson(str("to"));
        if (!u || u->userId == 0) return fail("There's nobody called that.");
        if (u->owned.count(a.id)) return fail(u->name + " already has it.");
        u->owned.insert(a.id);
        giveBundle(*u, a);
        a.sales++;
        saveAssets(); saveUsers();
        notify(u, "gift", "Guts&Bolts staff gave you " + a.name + "!", a.id);
        staffDid(me, "item", "Gave " + a.name + " to " + u->name, u->id);
        json r = assetReply(a); r["to"] = u->name; return r;
    }
    if (name == "item.limited") {
        // Only Guts makes items Limited: a fixed number of numbered copies. People who
        // already have it get the first serial numbers.
        if (!isOfficial(me)) return fail("Only Guts can make items Limited.");
        auto it = findAsset(str("id"));
        if (it == m_assets.end() || !Online::isClothing(it->second.kind)) return fail("That item doesn't exist (any more).");
        Asset& a = it->second;
        if (!canBeLimited(a.kind)) return fail("Only accessories and faces can be Limited (not shirts, pants, audio, decals or models).");
        if (a.creator != me.id) return fail("Only accessories and faces Guts made can be Limited.");
        const long long stock = std::clamp(num("stock"), 1LL, 1000000LL);
        if (!a.limited) {
            a.copies = json::array();
            long long serial = 0;
            for (const auto& [uid, u] : m_users)
                if (u.owned.count(a.id) && u.id != a.creator) a.copies.push_back({{"serial", ++serial}, {"owner", u.id}, {"price", 0}});
            a.sales = serial;
            a.limited = true;
            if (!a.meta.is_object()) a.meta = json::object();
            a.meta["limitedType"] = str("limitedType") == "limited" ? "limited" : "limited_u";
        }
        if (stock < a.sales) {
            saveAssets();
            return fail(std::to_string(a.sales) + " copies are already out there: the stock can't be less than that.");
        }
        a.stock = stock;
        saveAssets();
        return assetReply(a);
    }
    if (name == "item.copies") {
        // A Limited's copies: who has which number, and which are for sale.
        auto it = findAsset(str("id"));
        json copies = json::array();
        if (it != m_assets.end() && it->second.limited)
            for (const json& c : it->second.copies) {
                // (Who holds a copy that isn't for sale stays hidden when they hid their inventory from you.)
                const std::string owner = c.value("owner", std::string());
                const long long price = c.value("price", 0LL);
                const User* u = findUser(owner);
                const bool shown = price > 0 || !u || seesInventory(me, *u);
                copies.push_back({{"serial", c.value("serial", 0LL)}, {"price", price}, {"owner", shown ? owner : std::string()},
                                  {"ownerName", !shown ? std::string("Hidden") : u ? u->name : std::string("?")}, {"mine", owner == me.id}});
            }
        json r = okay(); r["copies"] = copies; return r;
    }

    // --- Reselling Limited copies ---
    if (name == "resale.list") {
        // Put your copy of a Limited up for sale (price 0 = take it off sale).
        auto it = findAsset(str("id"));
        if (it != m_assets.end() && it->second.meta.is_object() && it->second.meta.value("limitedType", std::string("limited_u")) != "limited_u")
            return fail("This Limited is not resellable.");
        json* c = it == m_assets.end() ? nullptr : copyIn(it->second, num("serial"));
        if (!c || c->value("owner", std::string()) != me.id) return fail("You don't have that copy.");
        (*c)["price"] = std::clamp(num("price"), 0LL, 10000000LL);
        saveAssets();
        return assetReply(it->second);
    }
    if (name == "resale.buy") {
        auto it = findAsset(str("id"));
        if (it != m_assets.end() && it->second.meta.is_object() && it->second.meta.value("limitedType", std::string("limited_u")) != "limited_u")
            return fail("This Limited is not resellable.");
        json* c = it == m_assets.end() ? nullptr : copyIn(it->second, num("serial"));
        if (!c || c->value("price", 0LL) <= 0) return fail("That copy isn't for sale (any more).");
        Asset& a = it->second;
        const std::string owner = c->value("owner", std::string());
        const long long price = c->value("price", 0LL), serial = c->value("serial", 0LL);
        if (owner == me.id) return fail("That's your own copy.");
        if (balance(me) < price) return fail("You need " + std::to_string(price - balance(me)) + " more Bolts for that.");
        User* seller = findUser(owner);
        const std::string copyName = a.name + " #" + std::to_string(serial);
        add(me, -price, "Bought " + copyName, "resale:" + a.id + ":" + std::to_string(serial) + ":" + Account::randomHex(4));
        if (seller) {
            const long long share = price * Online::kCreatorSharePercent / 100;
            add(*seller, share, "Sold " + copyName, "resold:" + a.id + ":" + std::to_string(serial) + ":" + Account::randomHex(4));
            notify(seller, "sale", me.name + " bought your " + copyName + ". You got " + std::to_string(share) + " Bolts.", a.id);
        }
        (*c)["owner"] = me.id;
        (*c)["price"] = 0;
        saveAssets();
        syncOwned(me, a);
        if (seller) syncOwned(*seller, a);
        json r = okay(); r["me"] = meJson(me); return r;
    }

    // --- Trading Limited copies ---
    if (name.rfind("trade.", 0) == 0) expireTrades(now);   // (trades nobody answered in 30 days run out)
    if (name == "trade.inventory") {
        User* u = findPerson(idText(arg("user")));
        if (!u) return fail("There's no account with that ID on this server.");
        // Someone who hid their inventory from you: you see nothing (and can't trade with them).
        const bool canSeeIt = seesInventory(me, *u);
        json r = okay(); r["user"] = publicUser(*u); r["items"] = canSeeIt ? copiesOf(*u) : json::array(); r["hidden"] = !canSeeIt;
        return r;
    }
    if (name == "trade.send") {
        User* to = findPerson(idText(arg("to")));
        if (!to || to->userId == 0) return fail("There's no account with that ID on this server.");
        if (to->id == me.id) return fail("You can't trade with yourself.");
        if (blocks(me, *to)) return fail("You can't trade with that account.");
        if (!seesInventory(me, *to)) return fail(to->name + " keeps their inventory private, so you can't trade with them.");
        auto pick = [&](const char* k) {   // the first few {id, serial}
            json out = json::array();
            const json list = arg(k);
            if (list.is_array())
                for (const json& x : list) {
                    if (out.size() >= kTradeItems) break;
                    out.push_back({{"id", x.is_object() && x.contains("id") ? idText(x["id"]) : std::string()},
                                   {"serial", x.is_object() && x.contains("serial") ? wholeNumber(x["serial"]) : 0LL}});
                }
            return out;
        };
        const json give = pick("give"), get = pick("get");
        if (give.empty() || get.empty()) return fail("Pick at least one of your limiteds and one of theirs.");
        auto holds = [&](const User& u, const json& list) {
            for (const json& x : list) {
                auto asset = findAsset(x["id"].get<std::string>());
                if (asset == m_assets.end() || (asset->second.meta.is_object() && asset->second.meta.value("limitedType", std::string("limited_u")) != "limited_u")) return false;
                const json* c = copyOf(x["id"].get<std::string>(), x["serial"].get<long long>());
                if (!c || c->value("owner", std::string()) != u.id) return false;
            }
            return true;
        };
        if (!holds(me, give)) return fail("You don't have all of those.");
        if (!holds(*to, get)) return fail("They don't have all of those.");
        size_t waiting = 0;
        for (const json& x : m_trades) waiting += x.value("from", std::string()) == me.id && x.value("status", std::string()) == "open";
        if (waiting >= kOpenTrades) return fail("You have " + std::to_string(kOpenTrades) + " trades waiting already.");
        json trade = {{"id", "tr-" + Account::randomHex(6)}, {"from", me.id}, {"to", to->id}, {"give", give}, {"get", get},
                      {"status", "open"}, {"created", now}, {"updated", now}};
        m_trades.push_back(trade);
        saveTrades();
        notify(to, "trade", me.name + " sent you a trade.", trade["id"].get<std::string>());
        json r = okay(); r["trade"] = trade; return r;
    }
    if (name == "trade.list") {
        auto label = [&](const json& list) {
            json out = json::array();
            for (const json& i : list) {
                auto it = findAsset(i.value("id", std::string()));
                json one = {{"name", it != m_assets.end() ? it->second.name : std::string("(gone)")},
                            {"kind", it != m_assets.end() ? it->second.kind : std::string()}};
                one.update(i);
                out.push_back(one);
            }
            return out;
        };
        std::vector<const json*> mine;
        for (const json& x : m_trades)
            if (x.value("from", std::string()) == me.id || x.value("to", std::string()) == me.id) mine.push_back(&x);
        if (mine.size() > 100) mine.erase(mine.begin(), mine.end() - 100);
        json trades = json::array();
        for (auto p = mine.rbegin(); p != mine.rend(); ++p) {   // newest first
            const json& x = **p;
            const User* f = findUser(x.value("from", std::string()));
            const User* t = findUser(x.value("to", std::string()));
            json one = x;
            one["fromName"] = f ? f->name : std::string("?");
            one["toName"] = t ? t->name : std::string("?");
            one["give"] = label(x["give"]);
            one["get"] = label(x["get"]);
            trades.push_back(one);
        }
        json r = okay(); r["trades"] = trades; r["items"] = copiesOf(me); return r;
    }
    if (name == "trade.accept" || name == "trade.decline" || name == "trade.cancel") {
        json* tr = nullptr;
        for (json& x : m_trades) if (x.value("id", std::string()) == str("id")) { tr = &x; break; }
        if (!tr || tr->value("status", std::string()) != "open") return fail("That trade isn't open (any more).");
        const std::string fromId = tr->value("from", std::string()), toId = tr->value("to", std::string());
        if (name == "trade.cancel" ? fromId != me.id : toId != me.id) return fail("That isn't your trade to answer.");
        if (name != "trade.accept") {
            finishTrade(*tr, name == "trade.cancel" ? "cancelled" : "declined", now);
            const json trade = *tr;   // (saving tidies the list, so `tr` doesn't last)
            saveTrades();
            if (name == "trade.decline") notify(findUser(fromId), "trade", me.name + " turned down your trade.", trade.value("id", std::string()));
            json r = okay(); r["trade"] = trade; return r;
        }
        User* from = findUser(fromId);
        auto holds = [&](const User* u, const json& list) {
            for (const json& x : list) {
                const json* c = copyOf(x.value("id", std::string()), x.value("serial", 0LL));
                if (!u || !c || c->value("owner", std::string()) != u->id) return false;
            }
            return true;
        };
        if (!from || !holds(from, (*tr)["give"]) || !holds(&me, (*tr)["get"])) {
            finishTrade(*tr, "failed", now);
            saveTrades();
            return fail("Someone doesn't have those items any more, so the trade can't happen.");
        }
        std::set<std::string> touched;
        auto move = [&](const json& list, const User& to) {
            for (const json& x : list) {
                json* c = copyOf(x.value("id", std::string()), x.value("serial", 0LL));
                (*c)["owner"] = to.id;
                (*c)["price"] = 0;
                touched.insert(findAsset(x.value("id", std::string()))->first);
            }
        };
        move((*tr)["give"], me);
        move((*tr)["get"], *from);
        for (const std::string& id : touched) {
            const Asset& a = m_assets.at(id);
            syncOwned(me, a);
            syncOwned(*from, a);
        }
        finishTrade(*tr, "accepted", now);
        const json trade = *tr;   // (saving tidies the list, so `tr` doesn't last)
        saveAssets();
        saveTrades();
        notify(from, "trade", me.name + " accepted your trade!", trade.value("id", std::string()));
        json r = okay(); r["trade"] = trade; r["me"] = meJson(me); return r;
    }
    // Past trades: your finished trades, newest first, a page at a time. Only the two people
    // in a trade see it. `gave` and `got` are from your side.
    if (name == "trade.history") {
        std::vector<const json*> mine;
        for (auto x = m_pastTrades.rbegin(); x != m_pastTrades.rend(); ++x)   // (the list is oldest first)
            if (x->value("from", std::string()) == me.id || x->value("to", std::string()) == me.id) mine.push_back(&*x);
        std::stable_sort(mine.begin(), mine.end(), [](const json* x, const json* y) {   // newest first
            return x->value("finished", 0LL) > y->value("finished", 0LL);
        });
        const long long total = (long long)mine.size();
        const long long pages = std::max(1LL, (total + kPastTradesPage - 1) / kPastTradesPage);
        long long page = args.contains("page") && args["page"].is_number() ? (long long)args["page"].get<double>() : 1;
        page = std::clamp(page, 1LL, pages);
        json trades = json::array();
        for (long long i = (page - 1) * kPastTradesPage; i < total && i < page * kPastTradesPage; ++i) {
            const json& x = *mine[(size_t)i];
            const bool sent = x.value("from", std::string()) == me.id;
            const std::string otherId = x.value(sent ? "to" : "from", std::string());
            const User* other = findUser(otherId);
            trades.push_back({{"id", x.value("id", std::string())}, {"status", x.value("status", std::string())},
                              {"created", x.value("created", 0LL)}, {"finished", x.value("finished", 0LL)}, {"sent", sent},
                              {"with", {{"id", otherId}, {"userId", other ? other->userId : 0LL},
                                        {"name", other ? other->name : x.value(sent ? "toName" : "fromName", std::string("?"))}}},
                              {"gave", x.value(sent ? "give" : "get", json::array())}, {"got", x.value(sent ? "get" : "give", json::array())}});
        }
        json r = okay(); r["trades"] = trades; r["page"] = page; r["pages"] = pages; r["total"] = total; return r;
    }

    // --- Screenshots on a game's page: the creator (or staff) adds up to kMaxShots, deletes
    // them and puts them in order. The page shows them, in that order, after the thumbnail.
    auto shotFile = [&](const Asset& a, const std::string& id) { return m_opts.data / "files" / ("shot-" + a.id + "-" + id); };
    if (name == "shots.add" || name == "shots.delete" || name == "shots.order") {
        auto it = findAsset(str("id"));
        if (it == m_assets.end() || it->second.kind != "game") return fail("That game doesn't exist (any more).");
        Asset& a = it->second;
        if (a.creator != me.id && !isStaff(me)) return fail("You can only change your own games.");
        if (name == "shots.add") {
            if (a.shots.size() >= kMaxShots) return fail("A game can have " + std::to_string(kMaxShots) + " screenshots. Delete one first.");
            std::string data;
            if (!Online::base64Decode(str("data"), data)) return fail("The picture got scrambled. Try again.");
            const std::string type = pictureType(data);
            if (type.empty()) return fail("Screenshots must be .png, .jpg or .webp pictures.");
            if (data.size() > kShotSize)
                return fail("That screenshot is too big (the most is " + std::to_string(kShotSize >> 20) + " MB). Try a smaller picture, or save it as a .jpg.");
            const json shot = {{"id", Account::randomHex(6)}, {"at", now}, {"type", type}};
            if (!writeFile(shotFile(a, shot["id"].get<std::string>()), data)) return fail("The server couldn't save that picture.");
            a.shots.push_back(shot);
        } else if (name == "shots.delete") {
            auto s = std::find_if(a.shots.begin(), a.shots.end(), [&](const json& x) { return x.value("id", std::string()) == str("shot"); });
            if (s == a.shots.end()) return fail("That screenshot is already gone.");
            std::error_code ec;
            fs::remove(shotFile(a, s->value("id", std::string())), ec);
            a.shots.erase(s);
            if (a.creator != me.id) staffDid(me, "screenshot", "Deleted a screenshot of the game \"" + a.name + "\"", a.creator);
        } else {
            std::vector<std::string> order;
            if (args.contains("order") && args["order"].is_array())
                for (const json& x : args["order"]) order.push_back(x.is_string() ? x.get<std::string>() : std::string());
            json sorted = json::array();
            std::set<std::string> seen;
            for (const std::string& id : order) {
                auto s = std::find_if(a.shots.begin(), a.shots.end(), [&](const json& x) { return x.value("id", std::string()) == id; });
                if (s == a.shots.end() || !seen.insert(id).second) break;
                sorted.push_back(*s);
            }
            if (sorted.size() != a.shots.size() || order.size() != a.shots.size())
                return fail("The screenshots changed while you were moving them. Reload the page and try again.");
            a.shots = sorted;
        }
        saveAssets();
        json ids = json::array();
        for (const json& s : a.shots) ids.push_back(s.value("id", std::string()));
        json r = assetReply(a); r["shots"] = ids; return r;
    }
    if (name == "shots.get") {
        // One screenshot's picture (the main server's website shows them from /shot/<game>/<screenshot>).
        auto it = findAsset(str("id"));
        std::string data;
        if (it != m_assets.end() && it->second.kind == "game")
            for (const json& s : it->second.shots)
                if (s.value("id", std::string()) == str("shot") && readFile(shotFile(it->second, str("shot")), data)) {
                    json r = okay(); r["data"] = Online::base64Encode(data); r["type"] = s.value("type", std::string()); return r;
                }
        return fail("No picture.");
    }

    // --- The update log (the website's Updates page). The built-in updates are in
    // worker/updates.js, which only the main server has; this one lists what staff posted here.
    if (name == "updates.list") {
        // Newest first. A date in the future (a typo) counts as now, so it can't sit on top for ever.
        json all = json::array();
        for (json u : m_updates) {
            u["time"] = std::min(u.value("time", 0LL), now);
            all.push_back(u);
        }
        std::stable_sort(all.begin(), all.end(), [](const json& x, const json& y) { return x["time"].get<long long>() > y["time"].get<long long>(); });
        const long long limit = std::clamp(args.contains("limit") && args["limit"].is_number_integer() ? args["limit"].get<long long>() : 50LL, 1LL, 100LL);
        json list = json::array();
        for (size_t i = 0; i < all.size() && (long long)list.size() < limit; ++i) list.push_back(all[i]);
        json r = okay(); r["updates"] = list; r["latest"] = all.empty() ? std::string() : all[0].value("id", std::string()); return r;
    }
    if (name == "updates.post") {
        if (!isStaff(me)) return fail("Only staff can post updates.");
        const std::string title = Online::cleanText(str("name"), 40);
        if (title.empty()) return fail("Give the update a name.");
        const std::string summary = Online::cleanText(str("summary"), 200);
        json items = json::array();
        if (args.contains("items") && args["items"].is_array())
            for (const json& x : args["items"]) {
                if (!x.is_string() || items.size() >= 20) continue;
                const std::string line = Online::cleanText(x.get<std::string>(), 160);
                if (!line.empty()) items.push_back(line);
            }
        if (summary.empty() && items.empty()) return fail("Say what changed.");
        std::string tag = "Engine";
        for (const char* t : kUpdateTags) if (str("tag") == t) tag = t;
        json u = {{"id", "u-" + Account::randomHex(6)}, {"name", title}, {"version", Online::cleanText(str("version"), 12)},
                  {"time", now}, {"tag", tag}, {"summary", summary}, {"items", items},
                  {"by", !me.username.empty() ? me.username : me.name}};
        m_updates.insert(m_updates.begin(), u);
        if (m_updates.size() > kMaxUpdates) m_updates.erase(m_updates.begin() + kMaxUpdates, m_updates.end());
        saveUpdates();
        json r = okay(); r["update"] = u; return r;
    }
    if (name == "updates.delete") {
        if (!isStaff(me)) return fail("Only staff can delete updates.");
        const std::string id = str("id");
        json keep = json::array();
        for (const json& u : m_updates) if (u.value("id", std::string()) != id) keep.push_back(u);
        if (keep.size() == m_updates.size()) return fail("That update is built in (or already gone).");
        m_updates = keep;
        saveUpdates();
        return okay();
    }
    return fail("The server doesn't know how to do \"" + name + "\". It might need updating.");
}

// --- Saving and loading ---------------------------------------------------------------

void GbServer::saveTrades() {
    // Keep the open trades, and the finished ones for a month (at most kMaxTrades in all).
    const long long now = Online::unixNow();
    json kept = json::array();
    for (const json& x : m_trades)
        if (x.value("status", std::string()) == "open" || now - x.value("updated", 0LL) < kKeepTradesFor) kept.push_back(x);
    if (kept.size() > kMaxTrades) kept.erase(kept.begin(), kept.end() - (long)kMaxTrades);
    m_trades = kept;
    writeFile(m_opts.data / "trades.json", m_trades.dump(1));
}

void GbServer::loadTrades() {
    std::string text;
    if (!readFile(m_opts.data / "trades.json", text)) return;
    json all = json::parse(text, nullptr, false);
    if (!all.is_array()) return;
    for (const json& x : all)
        if (x.is_object() && x.contains("give") && x["give"].is_array() && x.contains("get") && x["get"].is_array()) m_trades.push_back(x);
}

void GbServer::finishTrade(json& tr, const std::string& status, long long now) {
    tr["status"] = status;
    tr["updated"] = now;
    keepPastTrade(tr);
}

// A finished trade goes in Past trades with the names of the people and items as they were
// then (so it still reads right if an item is deleted later).
void GbServer::keepPastTrade(const json& tr, bool onlyIfNew) {
    const std::string id = tr.value("id", std::string());
    auto nameOf = [&](const std::string& who) { const User* u = findUser(who); return u ? u->name : std::string("?"); };
    auto label = [&](const json& list) {
        json out = json::array();
        if (list.is_array())
            for (const json& i : list) {
                auto it = findAsset(i.value("id", std::string()));
                out.push_back({{"id", i.value("id", std::string())}, {"serial", i.value("serial", 0LL)},
                               {"name", it != m_assets.end() ? it->second.name : std::string("(gone)")},
                               {"kind", it != m_assets.end() ? it->second.kind : std::string()}});
            }
        return out;
    };
    json rec = {{"id", id}, {"from", tr.value("from", std::string())}, {"to", tr.value("to", std::string())},
                {"fromName", nameOf(tr.value("from", std::string()))}, {"toName", nameOf(tr.value("to", std::string()))},
                {"give", label(tr.contains("give") ? tr["give"] : json())}, {"get", label(tr.contains("get") ? tr["get"] : json())},
                {"status", tr.value("status", std::string())}, {"created", tr.value("created", 0LL)}, {"finished", tr.value("updated", 0LL)}};
    if (!onlyIfNew)   // (onlyIfNew: the caller knows it isn't there yet)
        for (auto x = m_pastTrades.rbegin(); x != m_pastTrades.rend(); ++x)
            if (x->value("id", std::string()) == id) {
                *x = rec;
                savePastTrades();
                return;
            }
    m_pastTrades.push_back(rec);
    if (!onlyIfNew) savePastTrades();
}

void GbServer::expireTrades(long long now) {
    bool any = false;
    for (json& x : m_trades)
        if (x.value("status", std::string()) == "open" && now - x.value("created", 0LL) >= kTradeExpiry) {
            finishTrade(x, "expired", now);
            const User* to = findUser(x.value("to", std::string()));
            notify(findUser(x.value("from", std::string())), "trade",
                   "Your trade with " + (to ? to->name : std::string("someone")) + " expired: nobody answered it in 30 days.", x.value("id", std::string()));
            any = true;
        }
    if (any) saveTrades();
}

void GbServer::savePastTrades() {
    // Keep a year of them (at most kMaxPastTrades, the newest).
    const long long now = Online::unixNow();
    json kept = json::array();
    for (const json& x : m_pastTrades) if (now - x.value("finished", 0LL) <= kKeepPastTrades) kept.push_back(x);
    if (kept.size() > kMaxPastTrades) {
        std::stable_sort(kept.begin(), kept.end(), [](const json& x, const json& y) { return x.value("finished", 0LL) < y.value("finished", 0LL); });
        kept.erase(kept.begin(), kept.end() - (long)kMaxPastTrades);
    }
    m_pastTrades = kept;
    writeFile(m_opts.data / "pasttrades.json", m_pastTrades.dump(1));
}

void GbServer::loadPastTrades() {
    std::string text;
    if (readFile(m_opts.data / "pasttrades.json", text)) {
        json all = json::parse(text, nullptr, false);
        if (all.is_array())
            for (const json& x : all) if (x.is_object() && x.contains("id") && x["id"].is_string()) m_pastTrades.push_back(x);
    }
    // Past trades started being kept for good with the "Paper Trail" update: the finished
    // trades the server still had then (the last month's) go in too.
    const size_t before = m_pastTrades.size();
    std::set<std::string> have;
    for (const json& x : m_pastTrades) have.insert(x.value("id", std::string()));
    for (const json& x : m_trades)
        if (tradeDone(x.value("status", std::string())) && have.insert(x.value("id", std::string())).second) keepPastTrade(x, true);
    if (m_pastTrades.size() != before) savePastTrades();
}

void GbServer::saveUpdates() { writeFile(m_opts.data / "updates.json", m_updates.dump(1)); }

void GbServer::loadUpdates() {
    std::string text;
    if (!readFile(m_opts.data / "updates.json", text)) return;
    json all = json::parse(text, nullptr, false);
    if (!all.is_array()) return;
    for (const json& u : all) if (u.is_object() && u.contains("id") && u["id"].is_string()) m_updates.push_back(u);
}

// A bundle's items (meta.items from an upload): ids of catalog items that exist, no repeats, no
// bundles inside bundles, nothing Limited. "" if it's fine, or what's wrong. (worker/server.js bundleItems)
std::string GbServer::bundleItems(const nlohmann::json& list, std::vector<std::string>& out) const {
    out.clear();
    if (list.is_null()) return "";
    if (!list.is_array()) return "That bundle's item list looks wrong.";
    for (const auto& raw : list) {
        std::string id = raw.is_string() ? raw.get<std::string>() : raw.is_number_integer() ? std::to_string(raw.get<long long>()) : "";
        while (!id.empty() && std::isspace((unsigned char)id.back())) id.pop_back();
        while (!id.empty() && std::isspace((unsigned char)id.front())) id.erase(id.begin());
        auto it = findAsset(id);
        if (it == m_assets.end() || !Online::isCatalogItem(it->second.kind)) return "There's no catalog item with ID " + id + ".";
        if (it->second.kind == "bundle") return "A bundle can't have another bundle in it.";
        if (it->second.limited) return it->second.name + " is Limited, so it can't go in a bundle.";
        if (std::find(out.begin(), out.end(), it->second.id) == out.end()) out.push_back(it->second.id);
    }
    if ((int)out.size() > Online::kBundleMost) return "A bundle can have at most " + std::to_string(Online::kBundleMost) + " items.";
    return "";
}

// Someone just got a bundle: they get everything in it too (things they already have are skipped).
const GbServer::Asset* GbServer::bundlePiece(const std::string& id, std::string& part) const {
    static const std::map<std::string, std::string> kParts = {{"head", "Head"}, {"torso", "Torso"}, {"leftarm", "Left Arm"},
        {"rightarm", "Right Arm"}, {"leftleg", "Left Leg"}, {"rightleg", "Right Leg"}};
    const size_t cut = id.rfind('-');
    if (cut == std::string::npos || cut == 0) return nullptr;
    auto p = kParts.find(id.substr(cut + 1));
    if (p == kParts.end()) return nullptr;
    auto it = findAsset(id.substr(0, cut));
    if (it == m_assets.end() || it->second.kind != "bundle" || !it->second.meta.is_object() || it->second.meta.value("body", false) != true) return nullptr;
    part = p->second;
    return &it->second;
}

bool GbServer::canWear(const User& u, const std::string& id) const {
    if (u.owned.count(id)) return true;
    std::string part;
    const Asset* b = bundlePiece(id, part);
    return b && u.owned.count(b->id);
}

json GbServer::wearableJson(const std::string& id) const {
    if (auto it = findAsset(id); it != m_assets.end()) return publicAsset(it->second);
    std::string part;
    const Asset* b = bundlePiece(id, part);
    if (!b) return nullptr;
    // Looks like a single body part whose body comes from its bundle (meta.bundle).
    json j = publicAsset(*b);
    std::string slug;
    for (char c : part) if (c != ' ') slug += (char)std::tolower((unsigned char)c);
    j["id"] = b->id + "-" + slug;
    j["kind"] = "bodypart";
    j["name"] = b->name + ": " + part;
    j["price"] = 0; j["sales"] = 0;
    j.erase("limited"); j.erase("auction");
    j["meta"] = {{"bodyPart", part}, {"bundle", b->id}};
    return j;
}

void GbServer::giveBundle(User& u, const Asset& a) {
    if (a.kind != "bundle" || !a.meta.is_object() || !a.meta.contains("items") || !a.meta["items"].is_array()) return;
    for (const auto& id : a.meta["items"]) {
        if (!id.is_string()) continue;
        auto it = findAsset(id.get<std::string>());
        if (it == m_assets.end() || it->second.limited) continue;
        u.owned.insert(it->second.id);
    }
}
