// Group channels on the Guts&Bolts server: Discord-style chat pages inside a group.
// worker/group-channels.js has the same rules (read its top comment for the whole story):
//   - every group starts with #general (text) and #announcements (news: only ranks that can Shout post)
//   - a channel has a name, topic, category, the lowest rank level that can see it and talk in it,
//     and slow mode
//   - ranks with "channels" (or "manage") make, change, move and delete channels, delete anyone's
//     message and mute people below them; everyone edits and deletes their own messages and reacts
//   - read markers give unread counts; joining a group marks what's already there as read
// Everything lives in data/groupchannels.json:
//   {group id: {channels: [...] (missing = the default two), muted: {account: until},
//               msgs: {channel: [{seq, by, text, at, edited?, reply?, reacts?}]}, last: {channel: n},
//               read: {account: {channel: n}}}}
#include "Server.h"
#include "ServerUtil.h"
#include "../core/Account.h"
#include "../online/Protocol.h"

#include <algorithm>
#include <cctype>
#include <set>

using json = nlohmann::json;
using namespace ServerUtil;

namespace {
constexpr size_t    kMaxChannels   = 30;
constexpr size_t    kChannelKept   = 1000;
constexpr size_t    kChanText      = 2000;
constexpr size_t    kChanPage      = 50;
constexpr size_t    kChanName      = 30;
constexpr size_t    kChanTopic     = 200;
constexpr size_t    kChanCategory  = 24;
constexpr long long kMaxSlow       = 600;
constexpr long long kMaxMuteMinutes = 10080;
constexpr int       kMentionMost   = 10;

json defaultChannels() {
    return json::array({json{{"id", "general"}, {"name", "general"}, {"kind", "text"}, {"topic", ""}, {"category", ""}, {"see", 1}, {"talk", 1}, {"slow", 0}},
                        json{{"id", "announcements"}, {"name", "announcements"}, {"kind", "news"}, {"topic", ""}, {"category", ""}, {"see", 1}, {"talk", 1}, {"slow", 0}}});
}
// "Game Night!!" -> "game-night" (worker/group-channels.js channelName)
std::string channelName(const std::string& in) {
    std::string s;
    bool dash = false;
    for (unsigned char ch : in) {
        if (std::isspace(ch) || ch == '-') { dash = !s.empty(); continue; }
        if (!(std::isalnum(ch) || ch == '_' || ch >= 0x80)) continue;
        if (dash) { s += '-'; dash = false; }
        s += (char)std::tolower(ch);
    }
    if (s.size() > kChanName) s.resize(kChanName);
    while (!s.empty() && s.back() == '-') s.pop_back();
    return s;
}
std::vector<std::string> mentionsIn(const std::string& text) {
    std::vector<std::string> out;
    for (size_t i = 0; i < text.size(); ++i) {
        if (text[i] != '@') continue;
        if (i > 0) { unsigned char p = text[i - 1]; if (std::isalnum(p) || p == '_' || p == '@') continue; }
        size_t j = i + 1;
        while (j < text.size() && (std::isalnum((unsigned char)text[j]) || text[j] == '_')) ++j;
        if (j - i - 1 >= 3 && j - i - 1 <= 20) {
            std::string n = lower(text.substr(i + 1, j - i - 1));
            if (std::find(out.begin(), out.end(), n) == out.end()) out.push_back(n);
        }
        i = j - 1;
    }
    return out;
}
long long numArg(const json& args, const char* k) { return args.contains(k) && args[k].is_number() ? (long long)args[k].get<double>() : 0LL; }
std::string strArg(const json& args, const char* k) { return args.contains(k) && args[k].is_string() ? args[k].get<std::string>() : std::string(); }
} // namespace

json& GbServer::chanStore(const std::string& gid) {
    json& s = m_chan[gid];
    if (!s.is_object()) s = json::object();
    return s;
}
json GbServer::channelsOf(const Group& g) const {
    auto it = m_chan.find(g.id);
    if (it != m_chan.end() && it->contains("channels") && (*it)["channels"].is_array()) return (*it)["channels"];
    return defaultChannels();
}
bool GbServer::canSeeChannel(const Group& g, const json& c, const User& u) const {
    const json r = rankIn(g, u.id);
    if (r.is_null()) return isStaff(u);
    return r.value("level", 0) >= c.value("see", 1);
}
long long GbServer::chanLastSeq(const Group& g, const std::string& cid) const {
    auto it = m_chan.find(g.id);
    if (it == m_chan.end() || !it->contains("last") || !(*it)["last"].contains(cid)) return 0;
    return (*it)["last"][cid].get<long long>();
}
long long GbServer::chanReadSeq(const Group& g, const std::string& cid, const User& u) const {
    auto it = m_chan.find(g.id);
    if (it == m_chan.end() || !it->contains("read") || !(*it)["read"].contains(u.id)) return 0;
    return (*it)["read"][u.id].value(cid, 0LL);
}
// Unread = messages still there, newer than your read marker, written by someone else and not by
// someone you blocked (a deleted message stops counting).
long long GbServer::channelUnreadIn(const Group& g, const std::string& cid, const User& u) const {
    const long long read = chanReadSeq(g, cid, u);
    if (chanLastSeq(g, cid) <= read) return 0;
    auto it = m_chan.find(g.id);
    if (it == m_chan.end() || !it->contains("msgs") || !(*it)["msgs"].contains(cid)) return 0;
    long long n = 0;
    for (const json& m : (*it)["msgs"][cid]) {
        if (m.value("seq", 0LL) <= read) continue;
        const std::string by = m.value("by", std::string());
        if (by == u.id) continue;
        auto a = m_users.find(by);
        if (a != m_users.end() && blocks(u, a->second)) continue;
        if (++n >= 99) break;
    }
    return n;
}
long long GbServer::channelUnread(const Group& g, const User& u) const {
    if (!g.members.count(u.id)) return 0;
    long long n = 0;
    for (const json& c : channelsOf(g))
        if (canSeeChannel(g, c, u)) n += channelUnreadIn(g, c.value("id", std::string()), u);
    return std::min(99LL, n);
}
void GbServer::channelsJoined(const Group& g, const User& u) {
    json read = json::object();
    for (const json& c : channelsOf(g)) read[c.value("id", std::string())] = chanLastSeq(g, c.value("id", std::string()));
    chanStore(g.id)["read"][u.id] = read;
    saveChannels();
}
void GbServer::channelsDropGroup(const std::string& gid) {
    if (m_chan.erase(gid)) saveChannels();
}
void GbServer::saveChannels() { writeFile(m_opts.data / "groupchannels.json", m_chan.dump()); }
void GbServer::loadChannels() {
    std::string text;
    if (!readFile(m_opts.data / "groupchannels.json", text)) return;
    json all = json::parse(text, nullptr, false);
    if (all.is_object()) m_chan = all;
}

json GbServer::channelOp(const std::string& name, User& me, const json& args, Group& g) {
    const long long now = Online::unixNow();
    const bool member = g.members.count(me.id) > 0, staff = isStaff(me);
    const bool manage = groupCan(g, me, "channels") || groupCan(g, me, "manage");
    if (!member && !staff) return fail("Join the group to see its channels.");
    auto levelOf = [&](const std::string& id) { const json r = rankIn(g, id); return r.is_null() ? 0 : r.value("level", 0); };
    auto mutedUntil = [&](const std::string& id) -> long long {
        auto it = m_chan.find(g.id);
        if (it == m_chan.end() || !it->contains("muted") || !(*it)["muted"].contains(id)) return 0;
        return (*it)["muted"][id].get<long long>();
    };
    auto channelJson = [&](const json& c) {
        const std::string id = c.value("id", std::string());
        return json{{"id", id}, {"name", c.value("name", std::string())}, {"kind", c.value("kind", std::string("text"))}, {"topic", c.value("topic", std::string())},
                    {"category", c.value("category", std::string())}, {"see", c.value("see", 1)}, {"talk", c.value("talk", 1)}, {"slow", c.value("slow", 0)},
                    {"unread", channelUnreadIn(g, id, me)}};
    };
    auto channelList = [&]() {
        json out = json::array();
        for (const json& c : channelsOf(g)) if (canSeeChannel(g, c, me)) out.push_back(channelJson(c));
        return out;
    };
    auto whyNoTalk = [&](const json& c) -> std::string {
        if (!member) return "Join the group to talk in its channels.";
        if (!canSeeChannel(g, c, me)) return "That channel is gone.";
        const long long until = mutedUntil(me.id);
        if (until > now) {
            const long long mins = std::max(1LL, (until - now + 59) / 60);
            return "You're muted in this group for " + std::to_string(mins) + " more minute" + (until - now > 60 ? "s" : "") + ".";
        }
        if (c.value("kind", std::string()) == "news") return groupCan(g, me, "shout") ? "" : "Only ranks that can Shout post in announcement channels.";
        return levelOf(me.id) >= c.value("talk", 1) ? "" : "Your rank can only read this channel.";
    };
    auto markRead = [&](const std::string& cid, long long seq) {
        if (!member) return;
        json& rd = chanStore(g.id)["read"][me.id];
        if (rd.value(cid, 0LL) >= seq) return;
        rd[cid] = seq;
        saveChannels();
    };
    // A reply to someone you blocked keeps its link but not their words or name.
    auto replyFor = [&](const json& m) -> json {
        if (!m.contains("reply") || !m["reply"].is_object()) return json(nullptr);
        auto a = m_users.find(m["reply"].value("by", std::string()));
        if (a != m_users.end() && blocks(me, a->second))
            return json{{"id", m["reply"].value("id", 0LL)}, {"by", ""}, {"name", ""}, {"text", ""}, {"hidden", true}};
        return m["reply"];
    };
    auto msgJson = [&](const json& m) {
        return json{{"id", m.value("seq", 0LL)}, {"by", m.value("by", std::string())}, {"text", m.value("text", std::string())}, {"at", m.value("at", 0LL)},
                    {"edited", m.value("edited", 0LL)}, {"reply", replyFor(m)},
                    {"reacts", m.contains("reacts") ? m["reacts"] : json(nullptr)}, {"mine", m.value("by", std::string()) == me.id}};
    };
    auto peopleOf = [&](const std::set<std::string>& ids) {
        json out = json::object();
        for (const std::string& id : ids) {
            auto it = m_users.find(id);
            if (it == m_users.end()) { out[id] = {{"name", "?"}, {"userId", 0}, {"verified", false}, {"role", ""}, {"level", 0}, {"avatar", nullptr}}; continue; }
            const json r = rankIn(g, id);
            out[id] = {{"name", it->second.username.empty() ? it->second.name : it->second.username}, {"userId", it->second.userId},
                       {"verified", isVerified(it->second)}, {"role", r.is_null() ? std::string() : r.value("name", std::string())},
                       {"level", r.is_null() ? 0 : r.value("level", 0)}, {"avatar", it->second.avatar}, {"staff", isOfficial(it->second)}};
        }
        return out;
    };

    if (name == "groups.channels") {
        json r = okay();
        r["channels"] = channelList();
        r["canManage"] = manage;
        const long long until = mutedUntil(me.id);
        r["muted"] = until > now ? until : 0;
        return r;
    }
    if (name == "groups.channelSave" || name == "groups.channelRemove" || name == "groups.channelOrder") {
        if (!manage && !staff) return fail("Your rank can't change this group's channels.");
        json list = channelsOf(g);
        if (name == "groups.channelOrder") {
            std::vector<std::string> order;
            if (args.contains("order") && args["order"].is_array()) for (const json& o : args["order"]) if (o.is_string()) order.push_back(o.get<std::string>());
            std::vector<json> v(list.begin(), list.end());
            auto at = [&](const json& c) { auto f = std::find(order.begin(), order.end(), c.value("id", std::string())); return f == order.end() ? (long)1e9 : (long)(f - order.begin()); };
            std::stable_sort(v.begin(), v.end(), [&](const json& a, const json& b) { return at(a) < at(b); });
            chanStore(g.id)["channels"] = json(v);
            saveChannels();
            json r = okay(); r["channels"] = channelList(); return r;
        }
        if (name == "groups.channelRemove") {
            const std::string id = strArg(args, "channel");
            auto f = std::find_if(list.begin(), list.end(), [&](const json& c) { return c.value("id", std::string()) == id; });
            if (f == list.end()) return fail("That channel is already gone.");
            if (list.size() <= 1) return fail("A group needs at least one channel.");
            list.erase(f);
            json& st = chanStore(g.id);
            st["channels"] = list;
            if (st.contains("msgs")) st["msgs"].erase(id);
            if (st.contains("last")) st["last"].erase(id);
            saveChannels();
            json r = okay(); r["channels"] = channelList(); return r;
        }
        const std::string id = strArg(args, "channel");
        json* c = nullptr;
        for (json& x : list) if (!id.empty() && x.value("id", std::string()) == id) c = &x;
        if (!id.empty() && !c) return fail("That channel is gone.");
        const std::string title = channelName(say(strArg(args, "name"), 60));
        if (title.empty()) return fail("Give the channel a name (letters and numbers).");
        for (const json& x : list) if (&x != c && x.value("name", std::string()) == title) return fail("There's already a channel called #" + title + ".");
        if (!c) {
            if (list.size() >= kMaxChannels) return fail("A group can have up to " + std::to_string(kMaxChannels) + " channels.");
            list.push_back(json{{"id", "c-" + Account::randomHex(4)}});
            c = &list.back();
        }
        const std::string kindArg = strArg(args, "kind");
        const std::string kind = (kindArg == "text" || kindArg == "news") ? kindArg : c->value("kind", std::string("text"));
        const int top = member ? levelOf(me.id) : 255;
        const bool lv = args.contains("see") || args.contains("talk");
        const int see = lv && args.contains("see") ? (int)std::clamp(numArg(args, "see"), 1LL, 255LL) : c->value("see", 1);
        const int talk = lv && args.contains("talk") ? (int)std::clamp(numArg(args, "talk"), 1LL, 255LL) : c->value("talk", 1);
        if (!staff && (see > top || talk > top)) return fail("You can't lock a channel above your own rank.");
        (*c)["name"] = title;
        (*c)["kind"] = kind;
        if (args.contains("topic")) (*c)["topic"] = say(strArg(args, "topic"), kChanTopic); else if (!c->contains("topic")) (*c)["topic"] = "";
        if (args.contains("category")) (*c)["category"] = say(strArg(args, "category"), kChanCategory); else if (!c->contains("category")) (*c)["category"] = "";
        (*c)["see"] = see;
        (*c)["talk"] = std::max(talk, see);
        if (args.contains("slow")) (*c)["slow"] = std::clamp(numArg(args, "slow"), 0LL, kMaxSlow); else if (!c->contains("slow")) (*c)["slow"] = 0;
        const json saved = *c;
        chanStore(g.id)["channels"] = list;
        saveChannels();
        json r = okay(); r["channels"] = channelList(); r["channel"] = channelJson(saved); return r;
    }
    if (name == "groups.channelMute") {
        if (!manage && !staff) return fail("Your rank can't mute people.");
        User* who = findUser(strArg(args, "user"));
        if (!who || !g.members.count(who->id)) return fail("They're not in this group.");
        if (who->id == me.id) return fail("You can't mute yourself.");
        if (!staff && levelOf(who->id) >= levelOf(me.id)) return fail("You can only mute people below your rank.");
        const long long minutes = std::clamp(numArg(args, "minutes"), 0LL, kMaxMuteMinutes);
        json& muted = chanStore(g.id)["muted"];
        if (!muted.is_object()) muted = json::object();
        for (auto it = muted.begin(); it != muted.end();) { if (it.value().get<long long>() <= now) it = muted.erase(it); else ++it; }
        if (minutes) muted[who->id] = now + minutes * 60; else muted.erase(who->id);
        saveChannels();
        if (minutes) notify(who, "group", "You were muted in " + g.name + "'s channels for " +
                                          (minutes >= 60 ? std::to_string(minutes / 60) + " hour" + (minutes >= 120 ? "s" : "") : std::to_string(minutes) + " minutes") + ".", g.id);
        json r = okay(); r["until"] = minutes ? now + minutes * 60 : 0; return r;
    }

    json c;
    for (const json& x : channelsOf(g)) if (x.value("id", std::string()) == strArg(args, "channel")) c = x;
    if (c.is_null() || !canSeeChannel(g, c, me)) return fail("That channel is gone.");
    const std::string cid = c.value("id", std::string());
    json& msgs = chanStore(g.id)["msgs"][cid];
    if (!msgs.is_array()) msgs = json::array();

    if (name == "groups.channelRead") {
        const long long before = numArg(args, "before"), after = numArg(args, "after");
        std::vector<const json*> pick;
        for (const json& m : msgs) {
            const long long s = m.value("seq", 0LL);
            if ((after > 0 && s <= after) || (before > 0 && s >= before)) continue;
            auto it = m_users.find(m.value("by", std::string()));
            if (it != m_users.end() && blocks(me, it->second)) continue;   // never the messages of someone you blocked
            pick.push_back(&m);
        }
        bool more = pick.size() > kChanPage;
        if (more) pick = after > 0 ? std::vector<const json*>(pick.begin(), pick.begin() + kChanPage) : std::vector<const json*>(pick.end() - kChanPage, pick.end());
        json list = json::array();
        std::set<std::string> ids;
        for (const json* m : pick) { list.push_back(msgJson(*m)); ids.insert(m->value("by", std::string())); }
        const long long last = chanLastSeq(g, cid);
        if (before <= 0) markRead(cid, after > 0 && more ? (pick.empty() ? after : pick.back()->value("seq", 0LL)) : last);
        const std::string why = whyNoTalk(c);
        json r = okay();
        r["channel"] = channelJson(c); r["messages"] = list; r["people"] = peopleOf(ids); r["more"] = more; r["last"] = last;
        r["canTalk"] = why.empty(); r["why"] = why; r["canManage"] = manage; r["mod"] = manage || staff;
        return r;
    }
    if (name == "groups.channelSend") {
        const std::string why = whyNoTalk(c);
        if (!why.empty()) return fail(why);
        const std::string text = say(strArg(args, "text"), kChanText, true);
        if (text.empty()) return fail("Write a message first.");
        const long long slow = c.value("slow", 0LL);
        const std::string slowKey = g.id + "/" + cid + "/" + me.id;
        if (slow && !manage && now - m_chanSlow[slowKey] < slow)
            return fail("Slow mode is on: wait " + std::to_string(slow - (now - m_chanSlow[slowKey])) + " more seconds.");
        m_chanSlow[slowKey] = now;
        if (m_chanSlow.size() > 20000) m_chanSlow.clear();
        const long long seq = chanLastSeq(g, cid) + 1;
        json m = {{"seq", seq}, {"by", me.id}, {"text", text}, {"at", now}};
        const long long replyTo = numArg(args, "reply");
        if (replyTo > 0)
            for (const json& r : msgs)
                if (r.value("seq", 0LL) == replyTo) {
                    User* ru = findUser(r.value("by", std::string()));
                    std::string excerpt = r.value("text", std::string());
                    if (excerpt.size() > 120) excerpt.resize(120);
                    m["reply"] = {{"id", replyTo}, {"by", r.value("by", std::string())}, {"name", ru ? (ru->username.empty() ? ru->name : ru->username) : "?"}, {"text", excerpt}};
                }
        msgs.push_back(m);
        if (msgs.size() > kChannelKept) msgs.erase(msgs.begin(), msgs.begin() + (long)(msgs.size() - kChannelKept));
        chanStore(g.id)["last"][cid] = seq;
        chanStore(g.id)["read"][me.id][cid] = seq;
        saveChannels();
        int rung = 0;
        for (const std::string& nm : mentionsIn(text)) {
            if (rung >= kMentionMost) break;
            User* u = findPerson(nm);
            if (!u || u->id == me.id || !g.members.count(u->id) || !canSeeChannel(g, c, *u) || blocks(*u, me)) continue;
            notify(u, "group", (me.username.empty() ? me.name : me.username) + " mentioned you in #" + c.value("name", std::string()) + " (" + g.name + ")", g.id);
            ++rung;
        }
        json r = okay();
        r["messages"] = json::array({msgJson(m)});
        r["people"] = peopleOf({me.id});
        r["last"] = seq;
        return r;
    }
    const long long seq = numArg(args, "message");
    json* m = nullptr;
    size_t at = 0;
    for (size_t i = 0; i < msgs.size(); ++i) if (msgs[i].value("seq", 0LL) == seq) { m = &msgs[i]; at = i; }
    if (!m || seq <= 0) return fail("That message is gone.");
    if (name == "groups.channelEditMessage") {
        if (m->value("by", std::string()) != me.id) return fail("You can only edit your own messages.");
        const std::string why = whyNoTalk(c);
        if (!why.empty()) return fail(why);
        const std::string text = say(strArg(args, "text"), kChanText, true);
        if (text.empty()) return fail("Write a message first (or delete it).");
        (*m)["text"] = text;
        (*m)["edited"] = now;
        saveChannels();
        json r = okay(); r["message"] = msgJson(*m); return r;
    }
    if (name == "groups.channelDeleteMessage") {
        const std::string by = m->value("by", std::string());
        if (by != me.id && !manage && !staff) return fail("You can only delete your own messages.");
        if (by != me.id && staff && !manage) {
            std::string excerpt = m->value("text", std::string());
            if (excerpt.size() > 80) excerpt.resize(80);
            staffDid(me, "group", "Deleted a message in #" + c.value("name", std::string()) + " (" + g.name + "): \"" + excerpt + "\"", by);
        }
        msgs.erase(msgs.begin() + (long)at);
        saveChannels();
        return okay();
    }
    if (name == "groups.channelReact") {
        if (!member) return fail("Join the group to react.");
        if (mutedUntil(me.id) > now) return fail("You're muted in this group.");
        const std::string bad = toggleReaction(*m, strArg(args, "emoji"), me.id, ownsCosmetic(me, strArg(args, "emoji")));
        if (!bad.empty()) return fail(bad);
        saveChannels();
        json r = okay(); r["message"] = msgJson(*m); return r;
    }
    return fail("Unknown request.");
}
