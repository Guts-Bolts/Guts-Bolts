#pragma once
#include <filesystem>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>
#include <nlohmann/json.hpp>
#include "../online/MemoryStore.h"

namespace Net { class Connection; class Listener; }

// The Guts&Bolts server: one program that keeps everyone's accounts, Bolts,
// badges and uploads (hats, shirts, pants, audio, plugins and games) in a
// folder, and answers the apps' signed requests (see online/Protocol.h).
//
// Everything is saved as plain JSON files in the data folder, so backing the
// server up is just copying that folder.
class GbServer {
public:
    struct Options {
        int         port = 7780;
        std::filesystem::path data = "server_data";
        std::string official;          // the staff account's ID ("" = the one built in)
        std::string name = "Guts&Bolts";
        bool        behindWorker = false;  // the website's worker passes requests on: trust the "from" it adds (who's really asking)
    };
    // Who sent a request, for the risk check's limits (ServerShield.cpp; worker/shield.js finds it out).
    struct From { std::string ip, sitekey, device; bool web = false, human = false; };   // device: the website's gb_dev cookie (ServerFarm.cpp)

    explicit GbServer(Options opts);
    ~GbServer();
    bool start(std::string& error);
    void runForever();                 // until stop() / Ctrl+C
    void step(int waitMs);             // one round of accept / read / answer
    void stop() { m_running = false; }

    // Handle one already-parsed request (also used by the tests). Returns the reply.
    nlohmann::json handle(const nlohmann::json& request);
    nlohmann::json handle(const nlohmann::json& request, const From& from);

    // ServerDiscover.cpp: the Game of the Day's hash (FNV-1a, the same as worker/discover.js dayHash).
    static uint32_t discoverHash(const std::string& text);
    // ServerMentions.cpp: the usernames @mentioned in some text (lower case, each once, at most 5).
    static constexpr size_t kMaxMentions = 5;
    static std::vector<std::string> mentionNames(const std::string& text);
    // ServerCloseFriends.cpp: count seconds spent in a server for an account (milestones ring the bell). Public for the tests.
    void addPlaytime(const std::string& accountId, long long seconds);
private:
    struct Entry { long long amount = 0; std::string reason; long long time = 0; std::string ref; };
    struct User {
        std::string id, name = "Player";
        long long   created = 0, lastSeen = 0;
        std::vector<Entry> ledger;
        std::map<std::string, std::string> grants;   // badge key -> signature
        std::set<std::string> owned;                 // asset ids
        std::string uploadDay; int uploadsToday = 0;
        std::string playDay;   long long playEarned = 0, lastPlay = 0;
        bool        banned = false;
        std::string banReason, banNote;   // Online::kBanReasons key, and staff's note
        long long   bannedAt = 0, bannedUntil = 0;   // bannedUntil 0 = for good
        nlohmann::json warnings = nlohmann::json::array();   // staff warnings: {id, reason, note, at, seen}
        // Ban appeal (ServerSafety.cpp): {id, text, at, banAt, status open/accepted/denied, ban: {reason, note, at, until},
        // note, answeredAt, by}; null = never appealed. banAt is the bannedAt it was sent for.
        nlohmann::json appeal;
        long long   deleted = 0;          // when the account was deleted (account.delete); 0 = it wasn't
        std::set<std::string> friends, friendIn, friendOut;   // friends; requests to me; requests I sent
        std::set<std::string> following, followers;           // one-way follows (no asking)
        // Privacy: who sees you online / what you play, and who can join you there:
        // "everyone", "friends" or "nobody" (worker/server.js privacyOf).
        std::string privacyStatus = "everyone", privacyJoin = "everyone";
        std::vector<std::string> gear;   // equipped gear (worker/server.js me.gear)
        std::vector<std::string> emotes; // the emote menu's slots ("" = empty; worker/server.js me.emotes)
        std::string animPack;            // the animation pack they wear ("" = the normal animations)
        // Signing up: a username and user number (both never reused), plus the
        // password-locked backup of their key so they can log in on other devices.
        std::string username;
        long long   userId = 0;                  // 0 = hasn't signed up
        std::string pwSalt, pwHash, keyBlob;
        std::string totpSecret, totpPending;    // authenticator app (base32), on / being set up
        long long   totpLast = -1;              // the newest 30-second step used (no reusing a code)
        // Recovery key (core/RecoveryKey.h): only its PUBLIC half, never the key. worker/server.js the same.
        std::string recoveryPublicKey;
        long long   recoveryKeyAt = 0, recoveredAt = 0;
        // After "recover my account": the device key that now signs for this account (the account ID
        // stays the same), and every older device is logged out. (worker/server.js u.keys / keyRevoked)
        std::vector<std::string> keys;
        bool        keyRevoked = false;     // pwHash = hash of the login token (we never see the password)
        nlohmann::json avatar;                   // colours (0-255), hat, hatColor, wearing, updated; null = never set
        nlohmann::json gameBadges = nlohmann::json::array();   // [badge id, game id, when] earned in games
        nlohmann::json learnProgress = {{"completed", nlohmann::json::array()}, {"current", ""}, {"step", 0}, {"updatedAt", 0}}; // synced Studio Learn progress
        // ServerSocial.cpp: saved outfits, favourite and recently played games, private messages.
        nlohmann::json outfits = nlohmann::json::array();   // {id, name, avatar, created}, newest first
        std::vector<std::string> favorites, recent;          // game ids, newest first
        std::vector<std::string> itemFavorites;              // catalog items favourited (a wishlist), newest first
        nlohmann::json inbox = nlohmann::json::array();     // {id, from, subject, body, at, read}, newest first
        nlohmann::json notes = nlohmann::json::array();     // the bell: {id, kind, text, about, at, read}, newest first
        nlohmann::json receipts = nlohmann::json::array();  // developer products bought: {id, product, game, price, at, granted}
        nlohmann::json privateServers = nlohmann::json::object();   // game id -> when their paid private server runs out
        nlohmann::json sent = nlohmann::json::array();      // {id, to, subject, body, at}
        nlohmann::json chats = nlohmann::json::array();     // persistent direct/group chat conversations
        nlohmann::json partyInvites = nlohmann::json::array(); // pending invitations to group chats
        std::string messageDay; int messagesToday = 0;
        std::string privacyMessages = "everyone";            // who can send you messages
        bool        dnd = false;                             // Do Not Disturb: calls don't ring (ServerChats.cpp)
        std::vector<std::string> notifyMuted;                // kinds of bell notes they switched off (ServerNotifyPrefs.cpp)
        std::string background;                              // a decal behind their avatar on their profile (ServerBackgrounds.cpp)
        std::string ratingLimit;                             // the highest content level they want to see, '' = all (ServerRatings.cpp)
        std::string privacyInventory = "everyone";           // who can see what you own (and trade with you)
        std::string privacySearch = "nobody";                // "everyone": search engines may show your profile (worker/seo.js)
        std::string blurb;                                   // "About me"
        nlohmann::json social = nlohmann::json::object();   // pinned friends, played with recently, playtime (ServerCloseFriends.cpp)
        nlohmann::json levels = nlohmann::json::object();   // XP, daily streak, wall, showcase (ServerLevels.cpp)
        nlohmann::json missions = nlohmann::json::object(); // today's and this week's missions (ServerMissions.cpp)
        nlohmann::json space = nlohmann::json::object();    // their personal space (ServerSpaces.cpp)
        nlohmann::json line = nlohmann::json::object();     // this month's Assembly Line and plaques (ServerAssemblyLine.cpp)
        nlohmann::json cosmetics = nlohmann::json::object(); // profile rewards earned and shown: {own, background?} (ServerCosmetics.cpp)
        nlohmann::json farm = nlohmann::json::object();     // Farm Guard: device/network fingerprints, held free Bolts (ServerFarm.cpp)
        nlohmann::json posts = nlohmann::json::array();     // "Right now I'm..." {text, at}, newest first
        std::string statusDay; int statusesToday = 0;
        // ServerSafety.cpp: people you blocked, and how many reports you sent today.
        std::vector<std::string> blocked;
        std::string reportDay; int reportsToday = 0;
        // ServerItems.cpp / ServerAccounts.cpp (worker/server.js has the same):
        std::vector<std::string> pastNames;   // usernames they had before (reserved for them)
        std::vector<std::string> played;      // games they've played (game.vote needs it), oldest first, at most 500
        std::vector<std::string> usedModels;  // Library models they've inserted (model.vote needs it), oldest first
        long long   publicWeek = 0;           // the week (unix time / 7 days) publicThisWeek counts
        int         publicThisWeek = 0;       // models made public that week (Verified: no limit)
        std::vector<std::string> promos;      // promo codes they've used (ServerPromos.cpp)
        // ServerExtras.cpp: minutes played during each event (event id -> minutes), and events they got the item of.
        nlohmann::json eventPlay = nlohmann::json::object();
        std::vector<std::string> eventClaims;
    };
    struct Asset {
        std::string id, kind, name, description, creator;
        long long   price = 0, created = 0, sales = 0, plays = 0;
        size_t      size = 0;
        long long   thumb = 0;                   // when its picture was last set (0 = none)
        long long   num = 0;                     // its number, counting up like Roblox's asset IDs
        nlohmann::json meta = nlohmann::json::object();
        nlohmann::json badges = nlohmann::json::array();   // games: badges its creator made
        nlohmann::json comments = nlohmann::json::array(); // games: comments under it, newest first (ServerSocial.cpp)
        nlohmann::json days = nlohmann::json::object();    // creator stats: "YYYY-MM-DD" -> {plays, sales, bolts, fee}, last 60 days
        nlohmann::json earned = nlohmann::json::object();  // lifetime {bolts, fee} from sales (ServerEarnings.cpp), creator only
        long long   icon = 0;                    // games: when its icon was last set (0 = none)
        long long   likes = 0, dislikes = 0;     // games and Library models: thumbs up / down
        nlohmann::json votes = nlohmann::json::object();   // games and models: account id -> 1 or -1
        // Limiteds (ServerItems.cpp): a fixed stock of numbered copies, which people resell and trade.
        bool        limited = false;
        long long   stock = 0;
        nlohmann::json copies = nlohmann::json::array();   // {serial, owner, price} (price 0 = not for sale)
        // Games: screenshots on its page (ServerItems.cpp), in order: {id, at, type}. Files "shot-<game>-<id>".
        nlohmann::json shots = nlohmann::json::array();
        // Games: version history, {v, at, by, size, restored?}, oldest first (the last is live). Empty for a
        // game published before history existed: its file counts as version 1. (worker/server.js a.versions)
        nlohmann::json versions = nlohmann::json::array();
        // Games: the creator's update notes, {id, title, text, at}, newest first (ServerExtras.cpp).
        nlohmann::json updateLog = nlohmann::json::array();
        std::string updateLogDay; int updateLogToday = 0;
        // Games: the ban lists it uses (ServerBanLists.cpp; worker/banlists.js a.banLists).
        std::vector<std::string> banLists;
        // Games: people its creator let in anyway, despite a shared list from someone else (a.banPasses).
        std::vector<std::string> banPasses;
        // Games: early testers and their notes, id -> {stars, text, at} (ServerTesters.cpp; worker/testers.js).
        std::vector<std::string> testers;
        nlohmann::json testerNotes = nlohmann::json::object();
    };

    struct Post { std::string by, text; long long time = 0; nlohmann::json poll = nullptr; };   // poll: ServerUtil.h makePoll (wall posts only)
    struct Group {
        std::string id, name, description, owner;
        long long   created = 0;
        int         color = 0x3A7BD5;                   // emblem colour (0xRRGGBB)
        bool        open = true;                         // anyone can join (false: ask first)
        std::string lyreto;                              // its Lyreto server's invite link ("" = none)
        std::string icon, banner;                        // decals for its icon and banner ("" = none; ServerGroupPages.cpp)
        nlohmann::json news = nlohmann::json::array();   // announcements [{id, by, title, text, time}], newest last
        std::map<std::string, std::string> members;      // account id -> rank id ("Owner", "Admin", "Member" or a custom "r-...")
        nlohmann::json ranks = nlohmann::json::array();  // [{id, name, level, perms}] (empty = the default three)
        std::vector<Entry> ledger;                       // the group's Bolts (game sales in, payouts out)
        std::set<std::string> requests;                  // waiting to join
        Post        shout;
        std::vector<Post> wall;                          // newest last, at most 200
    };

    // A connection to the server. Most just send requests; the relay turns some
    // into a host's control line or into one end of a pipe between a player and a host.
    struct Client {
        enum class Mode { Request, HostControl, PendingJoin, Pipe, Pool };   // Pool: a game server machine
        std::unique_ptr<Net::Connection> conn;
        Mode        mode = Mode::Request;
        long long   lastActive = 0, since = 0;
        long long   playingSince = 0;   // when they started playing in a server (ServerCloseFriends.cpp counts playtime)
        std::string account, session, ticket;
        Client*     peer = nullptr;      // the other end of a pipe
        bool        closing = false;     // drop once everything queued has been sent
        long long   window = 0; int sent = 0;   // requests sent in the current 10 seconds (ServerShield.cpp)
    };
    // A game server running on someone's computer, reached only through us, so
    // players never learn each other's IP addresses.
    struct Session {
        std::string id, game, title, host, code;   // code: private servers only
        std::string owner;                         // whose private server a game server machine runs ("" = the host's)
        bool        priv = false;
        int         max = 12;
        long long   created = 0;
        bool        dedicated = false;   // run by a game server machine: nobody plays on it, so it stays when anyone leaves
        Client*     control = nullptr;
        std::set<Client*> players;               // the player end of each pipe
    };

    // Requests
    nlohmann::json op(const std::string& name, User& me, const nlohmann::json& args);
    nlohmann::json groupOp(const std::string& name, User& me, const nlohmann::json& args);   // ServerGroups.cpp
    nlohmann::json accountOp(const std::string& name, User& me, const nlohmann::json& args);  // ServerAccounts.cpp
    // ServerItems.cpp: editing items, Limiteds (resale and trades), game votes and icons,
    // model access and the update log. (worker/server.js has the same.)
    nlohmann::json itemOp(const std::string& name, User& me, const nlohmann::json& args);
    nlohmann::json copiesOf(const User& u) const;          // every Limited copy someone holds
    void           syncOwned(User& u, const Asset& a);     // `owned` follows the copies they hold
    nlohmann::json limitedJson(const Asset& a) const;      // what the catalog shows about a Limited (null if it isn't one)
    void           openGiftBoxes();                        // gift boxes that went off sale hand out their item
    // Auctions (ServerItems.cpp, worker/server.js the same): staff put an Exclusive item up for
    // bids in meta "auction" {copies, minBid, startedAt, endsAt, bids: [{by, amount, at}], done}.
    void           finishAuctions();                       // ones whose time ran out hand the item to their bidders
    nlohmann::json auctionJson(const Asset& a, const User* me) const;
    static bool    auctionOpen(const Asset& a, long long now);
    long long      m_giftsChecked = 0;
    int            publicModelsLeft(const User& u) const;  // -1 = no limit
    void           countPublicModel(User& u);
    static std::string publicModelLimitText();
    void saveTrades();
    void loadTrades();
    // Past trades (ServerItems.cpp, worker/server.js has the same): a trade is over, so it goes in
    // both people's Past trades; open trades nobody answered in 30 days expire.
    void finishTrade(nlohmann::json& tr, const std::string& status, long long now);
    void keepPastTrade(const nlohmann::json& tr, bool onlyIfNew = false);
    void expireTrades(long long now);
    void savePastTrades();
    void loadPastTrades();
    void saveUpdates();
    void loadUpdates();
    void  claimOfficial(User& u);                  // the staff account is user 1, "Guts"
    User* findUsername(const std::string& username);
    // An account key, "@username", or a name as shown in games.
    User* findPerson(const std::string& s);
    // The Guts account (#1) follows every signed-up player (like Builderman did).
    void gutsFollows(User& u);
    User* findUserId(long long userId);
    void  saveIds();
    void  loadIds();
    nlohmann::json friendOp(const std::string& name, User& me, const nlohmann::json& args);   // ServerFriends.cpp
    nlohmann::json socialOp(const std::string& name, User& me, const nlohmann::json& args);   // ServerSocial.cpp
    // ServerForum.cpp: boards of threads ({id, board, title, by, at, last, lastBy, views, pinned, locked, posts}).
    nlohmann::json forumOp(const std::string& name, User& me, const nlohmann::json& args);
    const nlohmann::json* forumPost(const std::string& threadId, const std::string& postId, std::string* title) const;
    void saveForum();
    void loadForum();
    // ServerSafety.cpp: blocking people and reporting things to staff.
    nlohmann::json safetyOp(const std::string& name, User& me, const nlohmann::json& args);
    bool blocks(const User& a, const User& b) const;   // has either of them blocked the other?
    // Inventory on profiles (ServerFriends.cpp, worker/server.js inventoryOf): the catalog items
    // and Library things someone owns, in one group (all, hats, hair, faces, heads, games, audio...).
    // Private things only show to people who can see them (the viewer).
    bool seesInventory(const User& viewer, const User& u) const;
    nlohmann::json inventoryOf(const User& u, const std::string& cat, const User& viewer) const;
    nlohmann::json reportsJson(const std::string& status) const;   // for the Staff page
    nlohmann::json closeReport(const User& staff, const std::string& id, const std::string& outcome);
    nlohmann::json closeReports(const User& staff, const nlohmann::json& ids, const std::string& outcome);
    int closeReportsAbout(const User& staff, nlohmann::json report, const std::string& outcome);
    // Ban appeals (ServerSafety.cpp; worker/server.js has the same): one short note per ban, for staff to answer.
    nlohmann::json appealOp(const std::string& name, User& me, const nlohmann::json& args);
    bool           appealIsCurrent(const User& u) const;   // their appeal is for the ban they have now
    bool           canAppeal(const User& u) const;
    nlohmann::json myAppeal(const User& u) const;          // what the banned person sees (null: none yet)
    nlohmann::json appealsJson(const std::string& status) const;   // for the Staff page
    nlohmann::json answerAppeal(const User& staff, const nlohmann::json& args);
    // Ban (on) or unban someone and write it in the staff log; "" = done, else why not. admin.ban and accepted appeals.
    std::string    setBan(const User& staff, User& to, bool on, const nlohmann::json& args);
    // account.delete (ServerAccounts.cpp): what's personal goes; games, items and the name stay.
    void           deleteAccount(User& u);
    void saveReports();
    void loadReports();
    // ServerSupport.cpp: support tickets (like "I forgot my password"), for staff to answer.
    nlohmann::json supportOp(const std::string& name, User& me, const nlohmann::json& args);
    nlohmann::json ticketJson(const nlohmann::json& x, bool forStaff) const;
    nlohmann::json ticketsJson(const std::string& status) const;   // for the Staff page
    nlohmann::json ticketAdminOp(const std::string& name, const User& staff, const nlohmann::json& args);
    void saveTickets();
    void loadTickets();
    // ServerPromos.cpp: promo codes like GUTSTOBER2026 that give Bolts (promos.json).
    nlohmann::json redeemPromo(User& me, const std::string& typed);
    nlohmann::json promoAdmin(const std::string& name, const User& me, const nlohmann::json& args);
    nlohmann::json promoJson(const nlohmann::json& p, long long now) const;
    void savePromos();
    void loadPromos();
    // ServerRoadmap.cpp: the public roadmap and developers' ideas (roadmap.json).
    nlohmann::json roadmapView(const User& me) const;
    nlohmann::json roadmapOp(const std::string& name, User& me, const nlohmann::json& args);
    nlohmann::json roadmapAdmin(const std::string& name, const User& me, const nlohmann::json& args);
    void saveRoadmap();
    void loadRoadmap();
    // ServerExtras.cpp: achievements on profiles, game update logs, timed events (events.json).
    nlohmann::json achievementsOf(const User& u) const;
    // ServerLeaderboards.cpp: site-wide top lists (worker/leaderboards.js), and what someone posted outside the catalog.
    nlohmann::json leadersOp(const std::string& name, const nlohmann::json& args);
    nlohmann::json leadersBuild(bool week, long long t) const;
    nlohmann::json uploadCounts(const std::string& id) const;
    nlohmann::json gameLogFeed(const User& me) const;
    nlohmann::json gameLogOp(const std::string& name, User& me, const nlohmann::json& args);
    nlohmann::json eventsView(const User& me) const;
    nlohmann::json eventsOp(const std::string& name, User& me, const nlohmann::json& args);
    nlohmann::json eventsAdmin(const std::string& name, const User& me, const nlohmann::json& args);
    void eventsPlayed(User& me);
    void saveEvents();
    void loadEvents();
    // ServerBanLists.cpp: creators' ban lists, used across their games (banlists.json).
    nlohmann::json banListOp(const std::string& name, User& me, const nlohmann::json& args);
    std::string banMessageFor(const std::string& gameId, const User& me) const;   // "" = not banned
    const nlohmann::json* banFor(const Asset& a, const User& me, const nlohmann::json** entry, bool* followed = nullptr) const;
    std::string banListRole(const nlohmann::json& l, const User& me) const;
    bool banListTeam(const nlohmann::json& l, const std::string& id) const;   // its owner or an editor
    bool banListWorksForOthers(const nlohmann::json& l) const;               // shared, and its owner isn't banned
    nlohmann::json banListPerson(const std::string& id) const;
    // ServerBackgrounds.cpp: a picture behind your avatar on your profile (worker/backgrounds.js).
    nlohmann::json backgroundOp(User& me, const nlohmann::json& args);
    nlohmann::json backgroundOf(const User& u) const;
    // ServerGroupPages.cpp: group icons and banners, announcements, members by rank, people cards (worker/group-pages.js).
    nlohmann::json groupPageOp(const std::string& name, User& me, const nlohmann::json& args, Group& g);
    // ServerGroupChannels.cpp: Discord-style chat channels in groups (worker/group-channels.js).
    nlohmann::json channelOp(const std::string& name, User& me, const nlohmann::json& args, Group& g);
    nlohmann::json channelsOf(const Group& g) const;
    bool      canSeeChannel(const Group& g, const nlohmann::json& c, const User& u) const;
    long long chanLastSeq(const Group& g, const std::string& cid) const;
    long long chanReadSeq(const Group& g, const std::string& cid, const User& u) const;
    long long channelUnread(const Group& g, const User& u) const;   // all unread messages in a group's channels
    long long channelUnreadIn(const Group& g, const std::string& cid, const User& u) const;   // one channel's unread messages
    void      channelsJoined(const Group& g, const User& u);        // someone joined: what's there counts as read
    void      channelsDropGroup(const std::string& gid);
    nlohmann::json& chanStore(const std::string& gid);
    void      saveChannels();
    void      loadChannels();
    nlohmann::json m_chan = nlohmann::json::object();              // groupchannels.json
    std::map<std::string, long long> m_chanSlow;                   // slow mode: "group/channel/account" -> last message
    nlohmann::json groupPicture(const std::string& id) const;
    nlohmann::json groupNewsJson(const Group& g) const;
    nlohmann::json personCard(const User& u, const User& viewer) const;
    bool peopleShown(const std::string& show, const User& u, const User& viewer) const;
    // ServerRatings.cpp: content levels from a few questions (worker/ratings.js).
    nlohmann::json ratingOp(const std::string& name, User& me, const nlohmann::json& args);
    bool ratingAllowed(const Asset& a, const User& me) const;
    // ServerLicenses.cpp: licenses + "how to use this" notes on Library uploads (worker/licenses.js).
    nlohmann::json licenseOp(const std::string& name, User& me, const nlohmann::json& args);
    std::string licenseSet(const std::string& kind, nlohmann::json& meta, const nlohmann::json& args) const;   // "" or why not
    void licenseJson(const Asset& a, nlohmann::json& out) const;   // adds "license" and "howto" (Library kinds only)
    // ServerArt.cpp: the Art portal (art.json + files/art-<id>), same rules as worker/art.js.
    nlohmann::json artOp(const std::string& name, User* me, const nlohmann::json& args);
    bool artCanSee(const nlohmann::json& p, const User* me) const;
    nlohmann::json artJson(const nlohmann::json& p, const User* me, bool full) const;
    std::string artReportTarget(const std::string& id, const User& me, std::string& target, std::string& about, nlohmann::json& copy);
    std::string artReportName(const std::string& target) const;
    void saveArt();
    void loadArt();
    // ServerAudio.cpp: the Audio portal (audio.json; the sounds are Library audio assets), same rules as worker/audio.js.
    nlohmann::json audioOp(const std::string& name, User* me, const nlohmann::json& args);
    nlohmann::json& audioExtra(const std::string& id);
    bool audioListed(const Asset& a) const;
    bool audioCanSee(const Asset& a, const User* me) const;
    nlohmann::json audioJson(const Asset& a, const User* me, bool full);
    std::string audioReportTarget(const std::string& id, const User& me, std::string& target, std::string& about, nlohmann::json& copy);
    std::string audioReportName(const std::string& target) const;
    void saveAudio();
    void loadAudio();
    // ServerVideo.cpp: G&B Videos (videos.json + files/video-<id>), same rules as worker/videos.js.
    nlohmann::json videoOp(const std::string& name, User* me, const nlohmann::json& args);
    bool videoCanSee(const nlohmann::json& v, const User* me) const;
    nlohmann::json videoJson(const nlohmann::json& v, const User* me, bool full) const;
    void videoTellFollowers(nlohmann::json& v);
    void videoForget(const std::string& id);
    std::string videoReportTarget(const std::string& id, const User& me, std::string& target, std::string& about, nlohmann::json& copy);
    std::string videoReportName(const std::string& target) const;
    void saveVideos();
    void loadVideos();
    nlohmann::json videoPlaylistOp(const std::string& name, User* me, const nlohmann::json& args);   // ServerVideoPlaylists.cpp
    nlohmann::json videoStatsOp(const std::string& name, User* me, const nlohmann::json& args);
    void videoTally(nlohmann::json& v, long long views, long long secs);
    std::vector<const nlohmann::json*> playlistVideos(const nlohmann::json& p, const User* me) const;
    nlohmann::json playlistJson(const nlohmann::json& p, const User* me, bool full) const;
    // ServerLevels.cpp: levels and XP, daily streaks, profile walls, showcases (worker/levels.js).
    nlohmann::json levelsOp(const std::string& name, User& me, const nlohmann::json& args);
    nlohmann::json levelsJson(const User& u) const;
    nlohmann::json levelsProfile(const User& u, const User& me) const;
    nlohmann::json dailyClaim(User& me, const std::string& today);
    nlohmann::json wallPostJson(const nlohmann::json& p, const User& owner, const User& me) const;
    bool wallCanPost(const User& me, const User& owner) const;
    void levelsEarn(const std::string& name, User& me);   // XP after a request worked
    long long giveXp(User& u, long long amount, const std::string& why = "");   // also moves the Assembly Line
    // ServerAssemblyLine.cpp: the monthly rewards track (worker/assembly-line.js).
    nlohmann::json lineOp(const std::string& name, User& me, const nlohmann::json& args);
    nlohmann::json lineJson(User* me);
    nlohmann::json linePlaques(const User& u) const;
    nlohmann::json& lineOf(User& u, long long t);
    void lineSettle(User& u);
    nlohmann::json lineGive(User& u, const std::string& run, const std::string& lane, long long n);
    long long lineEarn(User& u, long long amount, const std::string& why);
    // Staff changes to the rewards (#/line/edit): data/linerewards.json, {runs: {run: {main|club: {n: {bolts, item?}}}}}.
    nlohmann::json lineAdmin(const std::string& name, const User& me, const nlohmann::json& args);
    nlohmann::json lineRewardChange(const std::string& run, const std::string& lane, long long n) const;
    nlohmann::json lineItem(const std::string& id) const;
    void loadLineRewards();
    void saveLineRewards();
    // ServerCosmetics.cpp: profile rewards from the Assembly Line (worker/cosmetics.js).
    nlohmann::json cosmeticsOp(const std::string& name, User& me, const nlohmann::json& args);
    nlohmann::json giveCosmetic(User& u, const std::string& id, const std::string& where);
    nlohmann::json shownCosmetics(const User& u) const;
    bool ownsCosmetic(const User& u, const std::string& id) const;
    nlohmann::json& cosmeticsOf(User& u);
    // ServerFarm.cpp: Farm Guard, no farming free Bolts with lots of accounts (worker/farmguard.js).
    void farmRecord(User& u, const From& from, bool signingUp);
    std::string farmHold(const User& u) const;           // "" = give free Bolts, else "device" / "network"
    bool farmHolds(User& u, long long amount, const std::string& reason, const std::string& ref);   // add() asks first
    long long farmHeldTotal(const User& u) const;
    long long farmLinkedCount(const User& u) const;
    nlohmann::json farmOp(const std::string& name, User& me, const nlohmann::json& args);
    std::string farmPrint(const std::string& kind, const std::string& value);
    const From* m_farmFrom = nullptr;   // where the request being handled came from
    long long   m_farmHeldNow = 0;      // free Bolts held during this request
    std::string m_farmSalt;             // farm_salt.txt
    nlohmann::json m_farmPoison;        // farm_poison.json: {dev: {hash: {until, at, by, about}}, net: {...}} (poison bans)
    nlohmann::json& farmPoison();
    bool farmIsPoisoned(const char* kind, const std::string& h, long long now) ;
    bool farmUserPoisoned(const User& u);
    bool farmSignupBlocked(const From& from);
    // ServerStream.cpp: G&B Live (streams.json; pieces only in memory), same rules as worker/streams.js.
    nlohmann::json streamOp(const std::string& name, User* me, const nlohmann::json& args);
    nlohmann::json streamReacts(const std::string& id) const;
    nlohmann::json streamJson(const nlohmann::json& s, const User* me, long long t);
    void streamEnd(nlohmann::json& s, long long t, const std::string& why);
    void streamTidy(long long t);
    long long streamViewers(const std::string& id, long long t);
    std::string streamReportTarget(const std::string& id, const User& me, std::string& target, std::string& about, nlohmann::json& copy);
    std::string streamReportName(const std::string& target) const;
    void saveStreams();
    void loadStreams();
    // ServerPaste.cpp: G&B Paste (pastes.json), same rules as worker/paste.js.
    nlohmann::json pasteOp(const std::string& name, User* me, const nlohmann::json& args);
    nlohmann::json* pasteLive(const std::string& id);
    nlohmann::json pasteJson(const nlohmann::json& p, const User* me, bool full) const;
    std::string pasteReportTarget(const std::string& id, const User& me, std::string& target, std::string& about, nlohmann::json& copy);
    std::string pasteReportName(const std::string& target) const;
    void savePastes();
    // ServerSubs.cpp: Supporters, back a creator with Bolts every month (worker/creator-subs.js).
    nlohmann::json subOp(const std::string& name, User& me, const nlohmann::json& args);
    nlohmann::json subsInfo(const User& creator, const User* me);
    nlohmann::json& subsBox(const std::string& creatorId);
    std::string subsBlocked(const User& fan, const User* creator) const;
    long long subsPay(User& fan, User& creator, long long price, long long t, const std::string& why);
    void subsTick(User& me);   // renew the months that ran out for this person
    void saveSubs();
    void loadSubs();
    // ServerJobs.cpp: the hiring board (worker/jobs.js).
    nlohmann::json jobOp(const std::string& name, User& me, const nlohmann::json& args);
    void saveJobs();
    void loadJobs();
    // ServerGameFeedback.cpp: players send bug reports and ideas to a game's creator.
    nlohmann::json feedbackOp(const std::string& name, User& me, const nlohmann::json& args);
    void saveFeedback();
    void loadFeedback();
    void loadPastes();
    // ServerCalendar.cpp: the events calendar (calendar.json), same rules as worker/calendar.js.
    nlohmann::json calendarOp(const std::string& name, User* me, const nlohmann::json& args);
    nlohmann::json calendarJson(const nlohmann::json& e, const User* me, long long t, bool full) const;
    std::string calendarReportTarget(const std::string& id, const User& me, std::string& target, std::string& about, nlohmann::json& copy);
    std::string calendarReportName(const std::string& target) const;
    void saveCalendar();
    void loadCalendar();
    // ServerJams.cpp: Game Jams (kept on their calendar event, event["jam"]), same rules as worker/jams.js.
    nlohmann::json jamOp(const std::string& name, User* me, const nlohmann::json& args);
    nlohmann::json jamJson(const nlohmann::json& e, const User* me, long long t, bool full) const;
    nlohmann::json jamGame(const std::string& id) const;
    void jamFinish(nlohmann::json& e, long long t);
    bool m_jamEditing = false;   // jam.edit is changing the event (calendar.edit refuses jams otherwise)
    // The community roadmap batch, same rules as worker/missions.js, tournaments.js, watch-parties.js,
    // personal-spaces.js and convention.js.
    nlohmann::json missionsOp(const std::string& name, User& me, const nlohmann::json& args);   // ServerMissions.cpp
    nlohmann::json missionsJson(User& u, long long t);
    void missionsCount(const std::string& name, User& me);
    nlohmann::json tourneyOp(const std::string& name, User* me, const nlohmann::json& args);    // ServerTournaments.cpp
    nlohmann::json tourneyJson(const nlohmann::json& x, const User* me, bool full) const;
    void tourneyAdvance(nlohmann::json& x, long long t);
    long long rankMatch(const nlohmann::json& x, const std::string& win, const std::string& lose, long long undo);
    void saveTournaments();
    void loadTournaments();
    nlohmann::json m_tourneys = {{"tournaments", nlohmann::json::object()}, {"ranked", nlohmann::json::object()}};
    nlohmann::json watchOp(const std::string& name, User& me, const nlohmann::json& args);     // ServerWatchParties.cpp
    nlohmann::json watchJson(const nlohmann::json& p, const User& me);
    bool watchCanCome(const nlohmann::json& p, const User& me);
    nlohmann::json m_parties = nlohmann::json::object();   // watch parties (only in memory: they last a few hours)
    std::map<std::string, std::map<std::string, long long>> m_partySeen;   // party id -> account -> last watch.get
    nlohmann::json spaceOp(const std::string& name, User* me, const nlohmann::json& args);     // ServerSpaces.cpp
    nlohmann::json spaceJson(User& u, const User* me);
    bool spaceCanVisit(User& u, const User* me);
    nlohmann::json conOp(const std::string& name, User* me, const nlohmann::json& args);       // ServerConvention.cpp
    nlohmann::json conJson(const nlohmann::json& e, const User* me, long long t, bool full) const;
    bool m_conMaking = false;    // con.make is putting a convention on the calendar (calendar.make refuses kind "con" otherwise)
    bool m_conEditing = false;   // con.edit is changing it (calendar.edit refuses conventions otherwise)
    // ServerDiscover.cpp: Game of the Day, hidden gems, friends' games, game lists (discover.json), same rules as worker/discover.js.
    nlohmann::json discoverOp(const std::string& name, User& me, const nlohmann::json& args);
    // ServerSiteSearch.cpp: the search box at the top of every page (search.all), same rules as worker/sitesearch.js.
    nlohmann::json siteSearchOp(const std::string& name, User& me, const nlohmann::json& args);
    static double likedOf(const Asset& a);
    static bool openToAll(const Asset& a);
    static bool isGem(const Asset& a);
    std::string pickForDay(long long day, const std::set<std::string>& recent) const;
    nlohmann::json gameOfDay(long long day);
    bool discoverShowable(const Asset& a, const User& me) const;
    nlohmann::json gameListJson(const nlohmann::json& l, const User& me, bool full) const;
    bool gameListVisible(const nlohmann::json& l, const User& me) const;
    void saveDiscover();
    void loadDiscover();
    // ServerPress.cpp: Press posts by staff (press.json), same rules as worker/press.js.
    nlohmann::json pressOp(const std::string& name, User* me, const nlohmann::json& args);
    nlohmann::json pressJson(const nlohmann::json& p, const User* me, bool full) const;
    void savePress();
    void loadPress();
    // ServerImage.cpp: G&B Image (images.json + files/image-<id>), same rules as worker/image.js.
    nlohmann::json imageOp(const std::string& name, User* me, const nlohmann::json& args);
    bool imageCanSee(const nlohmann::json& m, const User* me) const;
    nlohmann::json imageJson(const nlohmann::json& m, const User* me, bool full) const;
    std::string imageReportTarget(const std::string& id, const User& me, std::string& target, std::string& about, nlohmann::json& copy);
    std::string imageReportName(const std::string& target) const;
    void saveImages();
    void loadImages();
    // ServerBoards.cpp: G&B Boards (boards.json; "kanban" so it isn't mixed up with the forum's boards), same rules as worker/boards.js.
    nlohmann::json kanbanOp(const std::string& name, User* me, const nlohmann::json& args);
    bool kanbanOn(const nlohmann::json& b, const User* me) const;
    bool kanbanCanSee(const nlohmann::json& b, const User* me) const;
    nlohmann::json kanbanPerson(const std::string& id) const;
    nlohmann::json kanbanSummary(const nlohmann::json& b) const;
    nlohmann::json kanbanJson(const nlohmann::json& b, const User* me) const;
    std::string kanbanReportTarget(const std::string& id, const User& me, std::string& target, std::string& about, nlohmann::json& copy);
    std::string kanbanReportName(const std::string& target) const;
    void saveKanban();
    void loadKanban();
    // ServerAcademy.cpp: G&B Academy (academy.json), same rules as worker/academy.js.
    nlohmann::json academyOp(const std::string& name, User* me, const nlohmann::json& args);
    bool academyCanSee(const nlohmann::json& c, const User* me) const;
    nlohmann::json academyJson(const nlohmann::json& c, const User* me, bool full) const;
    std::string academyReportTarget(const std::string& id, const User& me, std::string& target, std::string& about, nlohmann::json& copy);
    std::string academyReportName(const std::string& target) const;
    void saveAcademy();
    void loadAcademy();
    // ServerShareLinks.cpp: share links that count clicks, plays and buys (sharelinks.json), like worker/sharelinks.js.
    nlohmann::json shareOp(const std::string& name, User& me, const nlohmann::json& args);
    nlohmann::json shareThing(const std::string& kind, const nlohmann::json& id);
    bool shareIsDone(const nlohmann::json& t, const std::string& kind, const std::string& what, const User& me) const;
    nlohmann::json shareJson(const nlohmann::json& l) const;
    void saveShareLinks();
    void loadShareLinks();
    // ServerExperiments.cpp: A/B tests for games (experiments.json), same rules as worker/experiments.js.
    nlohmann::json experimentsOp(const std::string& name, User& me, const nlohmann::json& args);
    nlohmann::json experimentResults(const std::string& game, const nlohmann::json& e) const;
    void saveExperiments();
    void loadExperiments();
    // ServerJourneys.cpp: branching player paths through a game (kept with the experiments), like worker/journeys.js.
    nlohmann::json journeysOp(const std::string& name, User& me, const nlohmann::json& args);
    nlohmann::json journeyResults(const std::string& game, const nlohmann::json& j) const;
    int journeyEvent(const std::string& game, long long player, const std::string& what);
    int runningJourneyCount(const std::string& game) const;
    // ServerPromoText.cpp: a short promotional line on a game's listing, like worker/promotext.js.
    nlohmann::json promoTextOp(User& me, const nlohmann::json& args);
    nlohmann::json promoJson(const Asset& a) const;   // {text, until} while it's running, else null
    // ServerEarnings.cpp: Create > Earnings, Bolts earned and fees per thing you made (worker/earnings.js).
    nlohmann::json earningsOp(User& me);
    // ServerDashboard.cpp: Create > Stats page views and favourites over time (worker/creator-dashboard.js).
    nlohmann::json assetViewOp(User& me, const nlohmann::json& args);
    void dashboardSeries(const Asset& a, const nlohmann::json& days, nlohmann::json& item) const;
    std::string m_viewsDay;              // the day m_viewsSeen is for (UTC "YYYY-MM-DD")
    std::set<std::string> m_viewsSeen;   // "<who>:<asset>" already counted today (memory only)
    long long m_viewsSavedAt = 0;        // when a view last saved the assets
    void recordEarning(Asset& a, long long share, long long fee);
    // ServerNotifyPrefs.cpp: Settings > Notifications, mute kinds of bell notes (worker/notify-prefs.js).
    nlohmann::json notifyPrefsOp(const std::string& name, User& me, const nlohmann::json& args);
    nlohmann::json notifyPrefsJson(const User& u) const;
    bool notifyMuted(const User& u, const std::string& kind) const;
    // ServerMentions.cpp: @name in forum posts, game comments and wall posts rings that person.
    // ServerCloseFriends.cpp: pinned friends, played with recently, playtime milestones.
    nlohmann::json closeFriendsOp(const std::string& name, User& me, const nlohmann::json& args);
    nlohmann::json playtimeJson(const User& u) const;
    void sortPinnedFriends(User& me, nlohmann::json& friends);
    void unpinFriend(User& u, const std::string& otherId);
    void notePlayedTogether(const Session& s, const std::string& joinerId);
    int notifyMentions(User& me, const std::string& text, const std::string& place, const std::string& link,
                       const std::vector<std::string>& skip = {}, const std::function<bool(const User&)>& canSeeIt = nullptr, bool save = true);
    // ServerTesters.cpp: early testers play a game before it's public.
    nlohmann::json testerOp(const std::string& name, User& me, const nlohmann::json& args);
    bool isTester(const Asset& a, const User& me) const;
    nlohmann::json testerPerson(const std::string& id) const;
    void testersLaunched(const Asset& a, const User& me);
    std::string noPlayText(const Asset& a) const;
    nlohmann::json banListSummary(const nlohmann::json& l, const User& me) const;
    nlohmann::json banListFull(const nlohmann::json& l, const User& me) const;
    std::string banListMake(const User& me, const std::string& name, std::string& error);
    std::string banListAdd(nlohmann::json& l, const User& me, const nlohmann::json& args);
    void saveBanLists();
    void loadBanLists();
    // The staff action log (stafflog.json): what staff did, newest last. about: who it was done to.
    void staffDid(const User& staff, const std::string& action, const std::string& text, const std::string& about = "");
    nlohmann::json staffLogJson(const std::string& who) const;
    void loadStaffLog();
    void rememberPlayed(User& me, const std::string& gameId);                                 // ServerSocial.cpp
    nlohmann::json playerBadgesOf(const User& u) const;                                       // ServerSocial.cpp
    static nlohmann::json allPlayerBadges();                                                  // ServerSocial.cpp
    static constexpr size_t kMaxRecentGames = 30;
    nlohmann::json serverOp(const std::string& name, User& me, const nlohmann::json& args);   // ServerRelay.cpp
    // ServerData.cpp: DataStores (what games save between visits), one file per game.
    nlohmann::json dataOp(const std::string& name, User& me, const nlohmann::json& args);
    nlohmann::json& gameData(const std::string& game);
    void saveGameData(const std::string& game);
    std::map<std::string, nlohmann::json> m_gameData;   // game id -> {store: {key: value}}, loaded when first used
    // ServerData.cpp too: MessagingService, messages between the running servers of one game
    // (worker/server.js msgOp has the same). In memory, like the relay.
    nlohmann::json msgOp(const std::string& name, User& me, const nlohmann::json& args);
    struct MsgBox { long long seq = 0; std::deque<nlohmann::json> list; };   // {n, topic, message, sent}
    std::map<std::string, MsgBox> m_msgs;                       // game id ->
    std::map<std::string, std::deque<long long>> m_msgSent;     // "account\ngame" -> when they sent (the rate limit)
    // And MemoryStoreService: quick data every server of a game shares, gone after its
    // expiration (worker/server.js memOp has the same). In memory too.
    nlohmann::json memOp(const std::string& name, User& me, const nlohmann::json& args);
    // ServerGameWeb.cpp: a game's "Web requests" switch and its secrets (worker/game-web.js has the
    // same; only the Cloudflare server can really make the requests).
    nlohmann::json webOp(const std::string& name, User& me, const nlohmann::json& args);
    // ServerChats.cpp: the website's chat panel inbox and Do Not Disturb (worker/chats.js has the
    // same; voice calls and the Lyreto gateway only run on the Cloudflare server).
    nlohmann::json chatOp(const std::string& name, User& me, const nlohmann::json& args);
    std::map<std::string, MemoryStore> m_memory;                // game id ->
    // ServerConnect.cpp: connected apps, "Log in with Guts&Bolts" for partner apps like Lyreto
    // (worker/server.js has the same). connect.json: {secrets, codes, tokens, pictures}.
    nlohmann::json connectOp(const std::string& name, User& me, const nlohmann::json& args);
    nlohmann::json connectOpen(const std::string& name, const nlohmann::json& args);   // from the app's server (not signed)
    nlohmann::json connectAdmin(const std::string& name, const User& me, const nlohmann::json& args);
    static bool    isConnectOpen(const std::string& op);
    nlohmann::json liveTokens(const std::string& account) const;
    void           disconnectApps(const std::string& account, const std::string& app);   // app "" = every app
    std::string    saveAvatarPicture(const User& u, const std::string& pngBase64);      // "" = saved, else why not
    nlohmann::json connectsJson(const User& u) const;
    std::filesystem::path avatarPicturePath(const std::string& account) const;
    void loadConnect();
    nlohmann::json& deviceCodes();   // the linking codes still in time (ServerConnect.cpp)
    void saveConnect();
    nlohmann::json m_connect = nlohmann::json::object();
    nlohmann::json checkRequest(const nlohmann::json& req, User*& me);   // null = fine, else the failure reply
    void relayRequest(Client& c, const nlohmann::json& req);            // relay.host / relay.join
    void relayAccept(Client& c, const std::string& ticket);
    void relayStep(long long now);
    void dropClients(long long now);
    nlohmann::json sessionJson(const Session& s) const;
    const Session* sessionOf(const std::string& userId) const;          // the game they're in right now
    // What `viewer` may know about where `u` is: {"online", "playing": {game, title, session or null}}.
    nlohmann::json presence(const User& viewer, const User& u) const;
    bool isOnline(const User& u) const;
    nlohmann::json publicGroup(const Group& g) const;
    nlohmann::json badgesOf(const User& u) const;         // badge keys that check out
    std::vector<const Group*> groupsOf(const std::string& userId) const;
    // Group ranks, funds and games (ServerGroups.cpp; worker/server.js has the same).
    nlohmann::json ranksOf(const Group& g) const;
    nlohmann::json rankIn(const Group& g, const std::string& userId) const;   // null = not in it
    bool      groupCan(const Group& g, const User& u, const std::string& perm) const;
    long long groupFunds(const Group& g) const;
    void      groupAdd(Group& g, long long amount, const std::string& reason, const std::string& ref);
    Group*    groupFor(const Asset& a);   // the group a game (or its pass or product) belongs to
    void      paySeller(Asset& a, User& buyer, long long price, const std::string& ref);   // the share to the group, or the creator
    nlohmann::json meJson(const User& u) const;
    // Someone's emote slots: kEmoteSlots item ids ("" = empty), only emotes they still own.
    nlohmann::json emoteSlots(const User& u) const;
    nlohmann::json publicUser(const User& u) const;
    // me: who's looking (adds their vote on a game, like worker/server.js publicAsset(a, me)).
    nlohmann::json publicAsset(const Asset& a, const User* me = nullptr) const;
    // Private models and animations: only their creator (and staff) see them.
    bool canSee(const Asset& a, const User& me) const;
    bool isOffsale(const Asset& a) const;   // staff took it off sale, or its timed sale ended
    // Wishlist alerts: it got cheaper or came back on sale, so ring everyone who favourited it.
    void wishlistAlert(const Asset& a, long long priceBefore, bool offsaleBefore, const User& by);
    void gameUpdateAlert(const Asset& a, const std::string& title, const User& by);   // ServerExtras.cpp
    // Paid private servers (ServerRelay.cpp; worker/server.js has the same).
    long long   privateUntil(const User& u, const std::string& gameId) const;   // 0 = they don't have one
    std::string privateBlocked(const User& u, const std::string& gameId) const; // why they can't start one ("" = they can)
    nlohmann::json uploadsToReview() const;   // new decals, sounds and T-shirts waiting for staff

    // Accounts
    User&     user(const std::string& id);          // makes a new account (with the welcome gift) if needed
    User*     findUser(const std::string& id);
    void      notify(User* u, const std::string& kind, const std::string& text, const std::string& about, bool save = true);   // the bell
    long long balance(const User& u) const;
    bool      hasRef(const User& u, const std::string& ref) const;
    void      add(User& u, long long amount, const std::string& reason, const std::string& ref);
    bool      isOfficial(const User& u) const;
    bool      isStaff(const User& u) const;         // official, or has the Staff badge
    bool      isVerified(const User& u) const;      // staff always are
    bool      isPartner(const User& u) const;       // has the Partner badge (a friend of Guts&Bolts)
    std::string clubOf(const User& u) const;        // Boltworks Club tier: "obc", "tbc", "bwc" or ""

    // Files
    void load();
    // Bundles (worker/server.js bundleItems / giveBundle): a bundle's item list ("" + the ids, or
    // what's wrong), and handing out what's in one to someone who just got it.
    std::string bundleItems(const nlohmann::json& list, std::vector<std::string>& out) const;
    void giveBundle(User& u, const Asset& a);
    // Boltworks Club items (worker/club-pay.js giveClubItems): items staff mark meta.clubGift = "bwc"/"tbc"/"obc"
    // are free for members of that tier or higher, and handed out by themselves. Only = just that item.
    int giveClubItems(User& u, Asset* only = nullptr);
    std::string clubItemNote(const Asset& a) const;   // why someone can't buy one
    // Bundle pieces (worker/server.js bundlePiece / canWear / wearableJson): one part of a body
    // bundle worn on its own, like a single body part. Its id is "<bundle id>-<part>" ("137-leftarm").
    const Asset* bundlePiece(const std::string& id, std::string& part) const;   // the bundle, and the part's rig name
    bool canWear(const User& u, const std::string& id) const;                  // owned, or a piece of an owned bundle
    nlohmann::json wearableJson(const std::string& id) const;                  // as the catalog shows it (null: nothing)
    void addEventItems(const unsigned char* bytes, size_t size); // items made in code (assets/christmas, assets/bundles: a .gbitems file), as the staff account's
    void addStarterEmotes();  // the starter emotes and animation packs (assets/emotes), as the staff account's
    void addExampleGames();   // the games folder's example games, as the staff account's
    void saveUsers();
    void saveAssets();
    void tally(Asset* a, const std::string& field, long long n = 1);   // creator stats (worker/server.js has the same)
    void saveGroups();
    void loadGroups();
    std::filesystem::path blobPath(const std::string& assetId) const;
    // Version history (games): every publish is kept, the newest kMaxVersions (and at most
    // kMaxVersionBytes of them per game). Files are files/ver-<game>-<v>. (worker/server.js has the same.)
    static constexpr size_t    kMaxVersions = 50;
    static constexpr long long kMaxVersionBytes = 100LL << 20;
    std::filesystem::path versionPath(const std::string& assetId, long long v) const;
    nlohmann::json versionsOf(const Asset& a) const;   // a.versions, or just "version 1" for older games
    // Keep `data` as the newest version (old: the file it replaces, to make version 1 of an older game).
    long long addVersion(Asset& a, const std::string& data, const std::string& by, const std::string* old, long long restored = 0);
    nlohmann::json versionsJson(const Asset& a) const;  // for the website, newest first

    Options m_opts;
    std::unique_ptr<Net::Listener> m_listener;
    std::vector<std::unique_ptr<Client>> m_clients;
    std::map<std::string, User>  m_users;
    std::map<std::string, Asset> m_assets;
    // Assets have plain numbers counting up (1, 2, 3...), like Roblox's asset IDs. New ones use the
    // number as their ID; older ones ("decal-1a2b...") answer to their number too. (worker/server.js: AssetMap)
    std::map<std::string, std::string> m_assetNums;   // number -> id
    long long m_nextAssetNum = 1;
    std::map<std::string, Asset>::iterator       findAsset(const std::string& id);
    std::map<std::string, Asset>::const_iterator findAsset(const std::string& id) const;
    void numberAssets();
    std::map<std::string, Group> m_groups;
    // Trade offers between players (Limiteds), trades.json: {id, from, to, give, get, status, created, updated}, newest last.
    nlohmann::json m_trades = nlohmann::json::array();
    // Finished trades (pasttrades.json): {id, from, to, fromName, toName, give, get, status, created, finished},
    // with the names as they were then, newest last.
    nlohmann::json m_pastTrades = nlohmann::json::array();
    // Updates staff posted (the website's Updates page; the built-in ones are in worker/updates.js), updates.json, newest first.
    nlohmann::json m_updates = nlohmann::json::array();
    nlohmann::json m_forum = nlohmann::json::object();   // thread id -> thread (forum.json)
    long long      m_forumSaved = 0;
    // What players reported (ServerSafety.cpp): {id, from, kind, target, about, reason, note, copy, at, status, ...}, newest last.
    nlohmann::json m_reports = nlohmann::json::array();
    nlohmann::json m_staffLog = nlohmann::json::array();
    nlohmann::json m_tickets = nlohmann::json::array();   // support tickets (ServerSupport.cpp), newest last
    // Promo codes (ServerPromos.cpp): {code, bolts, start, end (0 = never), made, by, uses, stopped}, newest last.
    nlohmann::json m_promos = nlohmann::json::array();
    // The public roadmap (ServerRoadmap.cpp): {items: [{id, title, text, status, version, at}], ideas: [{id, title, text, by, at, votes, status, note}]}.
    nlohmann::json m_roadmap = {{"items", nlohmann::json::array()}, {"ideas", nlohmann::json::array()}};
    nlohmann::json m_events = nlohmann::json::array();   // ServerExtras.cpp
    nlohmann::json m_lineRewards = {{"runs", nlohmann::json::object()}};   // ServerAssemblyLine.cpp
    nlohmann::json m_banLists = nlohmann::json::object();   // ServerBanLists.cpp: list id -> list
    nlohmann::json m_art = {{"pieces", nlohmann::json::object()}, {"posts", nlohmann::json::object()}};   // ServerArt.cpp
    nlohmann::json m_audio = {{"tracks", nlohmann::json::object()}, {"heard", nlohmann::json::object()}};   // ServerAudio.cpp
    nlohmann::json m_videos = {{"videos", nlohmann::json::object()}, {"made", nlohmann::json::object()}};   // ServerVideo.cpp
    nlohmann::json m_streams = {{"streams", nlohmann::json::object()}, {"made", nlohmann::json::object()}, {"told", nlohmann::json::object()}};   // ServerStream.cpp
    std::map<std::string, std::map<long long, std::string>> m_streamPieces;   // stream id -> piece number -> bytes (ServerStream.cpp)
    std::map<std::string, std::map<std::string, long long>> m_streamWatch;    // stream id -> watcher -> last seen
    std::map<std::string, std::map<std::string, long long>> m_streamReacts;   // stream id -> reaction -> how many (memory only)
    nlohmann::json m_experiments = {{"games", nlohmann::json::object()}, {"data", nlohmann::json::object()}, {"journeys", nlohmann::json::object()}, {"jdata", nlohmann::json::object()}};   // ServerExperiments.cpp
    nlohmann::json m_shareLinks = {{"links", nlohmann::json::object()}, {"seen", nlohmann::json::object()}};   // ServerShareLinks.cpp
    nlohmann::json m_feedback = nlohmann::json::object();   // game id -> {items, rang} (ServerGameFeedback.cpp)
    nlohmann::json m_subs = nlohmann::json::object();   // creator id -> {price, perk, thanks, fans} (ServerSubs.cpp)
    std::map<std::string, std::set<std::string>> m_subsTo;   // supporter id -> creator ids (worked out from m_subs)
    nlohmann::json m_jobs = nlohmann::json::array();   // hiring board posts, oldest first (ServerJobs.cpp)
    nlohmann::json m_pastes = {{"pastes", nlohmann::json::object()}, {"made", nlohmann::json::object()}};   // ServerPaste.cpp
    nlohmann::json m_calendar = {{"events", nlohmann::json::object()}, {"made", nlohmann::json::object()}};   // ServerCalendar.cpp
    nlohmann::json m_press = {{"posts", nlohmann::json::object()}};   // ServerPress.cpp
    nlohmann::json m_discover = {{"days", nlohmann::json::object()}, {"lists", nlohmann::json::object()}};   // ServerDiscover.cpp
    nlohmann::json m_images = {{"images", nlohmann::json::object()}, {"made", nlohmann::json::object()}};   // ServerImage.cpp
    nlohmann::json m_kanban = {{"boards", nlohmann::json::object()}};   // ServerBoards.cpp
    nlohmann::json m_leadersCache = nlohmann::json::object();   // ServerLeaderboards.cpp: "week" / "all" -> the last answer
    nlohmann::json m_academy = {{"courses", nlohmann::json::object()}, {"progress", nlohmann::json::object()}, {"made", nlohmann::json::object()}};   // ServerAcademy.cpp
    nlohmann::json m_boltworks = nlohmann::json::array();   // the Boltworks Club early list: {id, username, at}
    std::map<std::string, Session> m_sessions;
    // A server whose host left: its players get a while to move to a new one, which one of them hosts.
    struct Moved {
        std::string game, title, code, owner, newId;
        bool        priv = false;
        int         max = 12;
        std::vector<std::string> members;   // accounts, longest-playing first
        size_t      heir = 0;               // whose turn it is to host
        long long   heirSince = 0, until = 0;
        long long   machineUntil = 0;           // a game server machine is starting the new one until then
    };
    std::map<std::string, Moved> m_moved;   // old session id ->
    // Game server machines (GutsAndBoltsGameServer), by their control line.
    // starting: what it was asked to start -> when. A game id for a public server, "code:K7PQ2M" for
    // someone's private server, "moved:<old session>" for one taking over from a host who left.
    struct Pool { std::string account; int slots = 4; std::map<std::string, long long> starting; };
    std::map<Client*, Pool> m_pools;
    // extra: {} for a public server, {private, code, owner} for someone's private one, {continues}.
    bool startOnPool(const Asset& game, const nlohmann::json& extra = nlohmann::json::object());
    const std::string& ownerOf(const Session& s) const { return s.owner.empty() ? s.host : s.owner; }
    std::string freeCode() const;   // a private server code nobody's using (or waiting for)
    int  headcount(const Session& s) const { return (int)s.players.size() + (s.dedicated ? 0 : 1); }
    long long m_nextUserId = 2;                      // 1 is Guts (the staff account)
    std::set<std::string> m_takenNames;              // every username ever used (lower case)
    std::map<std::string, std::vector<long long>> m_failedLogins;   // username -> times of wrong passwords
    std::map<std::string, std::string> m_aliases;   // a device key -> the account it signs for (after a recovery)
    // One-use "recover my account" challenges (worker/recovery-challenges.js): nonce -> who and when.
    struct RecoveryChallenge { std::string account, device; long long issued = 0, expires = 0; };
    std::map<std::string, RecoveryChallenge> m_recoveryChallenges;
    std::map<std::string, long long> m_lastPost;     // account -> when they last wrote on a wall
    std::map<std::string, long long> m_seenNonces;   // account+nonce -> when, to stop replays
    // ServerShield.cpp: Step 3 of the risk check, limits on the slow, expensive requests (worker/server.js COSTLY).
    struct Costly { long long start = 0, per = 0; int n = 0; };
    std::map<std::string, Costly> m_costly;          // "op|acct:..." / "op|ip:..." -> this window's count
    nlohmann::json costlyCheck(const std::string& op, const User& me, const From& from, std::vector<Costly*>& counters);
    static bool    isGuess(const std::string& op);
    bool           tooFast(Client& c);               // more than kWsRequestsPer10s from one connection
    From           fromOf(const Client& c, const nlohmann::json& req) const;
    bool m_running = false;
};
