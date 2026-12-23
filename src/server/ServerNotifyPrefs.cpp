// Notification settings: switch off the kinds of bell notes you don't want (Settings > Notifications).
// worker/notify-prefs.js has the same lists and rules (and the notes on why):
//   - each account keeps the kinds it muted (notifyMuted); notify() skips a muted kind
//   - a few kinds can't be muted: account safety, your money, support answers
//   - unknown kinds are ignored
//   notes.prefs {}   notes.mute {muted: [kind]}   notes.mute {kind, muted}
#include "Server.h"
#include "ServerUtil.h"

#include <algorithm>

using json = nlohmann::json;
using namespace ServerUtil;

namespace {
struct NoteKind { const char* kind; const char* label; };
struct NoteGroup { const char* id; const char* name; std::vector<NoteKind> kinds; };
// (Keep in step with NOTIFY_GROUPS and ALWAYS_ON in worker/notify-prefs.js: the website shows the words.)
const std::vector<NoteGroup> kGroups = {
    {"people", "Friends and people", {
        {"friendRequest", "Friend requests"}, {"friend", "Someone accepted your friend request"}, {"follow", "New followers"},
        {"wall", "Posts on your profile wall"}, {"mention", "Someone @mentioned you"}, {"party", "Party invites"}}},
    {"creations", "Your games and items", {
        {"comment", "Comments on your games and items"}, {"sale", "Someone bought something you made"},
        {"upload", "Staff checked your upload"}, {"featured", "Your game got featured"},
        {"rating", "Staff changed your game's content level"},
        {"testers", "Early testers (picked to test, tester notes, game is out)"}, {"launchpad", "Launchpad updates"}, {"feedback", "Player feedback for your games"},
        {"supporter", "Supporters (someone started supporting you, or your support ended)"}}},
    {"favourites", "Favourites", {
        {"gameupdate", "Updates to games you favourited"}, {"wishlist", "Wishlist items on sale or cheaper"}}},
    {"shopping", "Shopping and trading", {
        {"trade", "Trades"}, {"auction", "Auctions (outbid, won, cancelled)"}, {"gift", "Gifts"}}},
    {"media", "Videos, Live, Art and more", {
        {"video", "Videos (new ones from people you follow, comments, staff checks)"}, {"stream", "Someone you follow went live"},
        {"art", "Art (comments, staff checks)"}, {"image", "Image staff checks"}, {"audio", "Comments on your sounds"},
        {"academy", "Someone finished your Academy course"}, {"press", "Creator spotlights about you"}}},
    {"together", "Playing and watching together", {
        {"tournament", "Tournaments you joined (started, results)"}, {"watchparty", "Watch party invites"},
        {"space", "Invites to a friend's space"}, {"convention", "Your convention booth"}}},
    {"community", "Groups, forums and more", {
        {"group", "Group announcements"}, {"forum", "Forum replies"}, {"calendar", "Changes to events you're going to"}, {"jam", "Game jam results and entries"},
        {"board", "Boards"}, {"banlist", "Ban lists you edit"}, {"roadmap", "Answers to your roadmap ideas"}, {"level", "Level ups"}, {"line", "Assembly Line stations reached"}, {"milestone", "Playtime milestones"},
        {"job", "Answers to your hiring board posts"}}},
};
const std::vector<NoteKind> kAlwaysOn = {
    {"security", "Account security (recovery keys, account recovered)"}, {"appeal", "Answers to your ban appeals"},
    {"banappeal", "Game ban appeals"}, {"rename", "Staff changed your username"},
    {"support", "Answers to your support tickets"}, {"ticket", "Support tickets (staff)"},
    {"bolts", "Bolts you bought"}, {"club", "Your Boltworks Club membership"},
};

bool mutable_(const std::string& k) {
    for (const NoteGroup& g : kGroups) for (const NoteKind& x : g.kinds) if (k == x.kind) return true;
    return false;
}
bool has(const std::vector<std::string>& v, const std::string& k) { return std::find(v.begin(), v.end(), k) != v.end(); }
} // namespace

bool GbServer::notifyMuted(const User& u, const std::string& kind) const {
    return mutable_(kind) && has(u.notifyMuted, kind);
}

json GbServer::notifyPrefsJson(const User& u) const {
    json muted = json::array(), groups = json::array(), always = json::array();
    for (const std::string& k : u.notifyMuted) if (mutable_(k)) muted.push_back(k);
    for (const NoteGroup& g : kGroups) {
        json kinds = json::array();
        for (const NoteKind& k : g.kinds) kinds.push_back({{"kind", k.kind}, {"label", k.label}, {"muted", has(u.notifyMuted, k.kind)}});
        groups.push_back({{"id", g.id}, {"name", g.name}, {"kinds", kinds}});
    }
    for (const NoteKind& k : kAlwaysOn) always.push_back(k.label);
    json r = okay();
    r["groups"] = groups; r["always"] = always; r["muted"] = muted;
    return r;
}

json GbServer::notifyPrefsOp(const std::string& name, User& me, const json& args) {
    if (me.userId == 0) return fail("Sign up to pick which notifications you get.");
    if (name == "notes.prefs") return notifyPrefsJson(me);
    std::vector<std::string> muted;
    for (const std::string& k : me.notifyMuted) if (mutable_(k) && !has(muted, k)) muted.push_back(k);
    if (args.contains("muted") && args["muted"].is_array()) {
        muted.clear();
        for (const json& k : args["muted"])
            if (k.is_string() && mutable_(k.get<std::string>()) && !has(muted, k.get<std::string>())) muted.push_back(k.get<std::string>());
    } else if (args.contains("kind") && args["kind"].is_string()) {
        const std::string kind = args["kind"].get<std::string>();
        if (!mutable_(kind)) return fail("That kind of notification can't be switched off.");
        muted.erase(std::remove(muted.begin(), muted.end(), kind), muted.end());
        if (args.contains("muted") && args["muted"] == true) muted.push_back(kind);
    } else return fail("Say which notifications to mute.");
    me.notifyMuted = muted;
    saveUsers();
    return notifyPrefsJson(me);
}
