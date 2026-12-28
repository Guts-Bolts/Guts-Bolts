// The risk check's Step 3 (worker/server.js COSTLY has the same): the slow, expensive
// requests get their own limits, per IP and per account, so nobody can flood the server
// with sign ups, logins, emails, uploads or purchases. (Steps 1 and 2, scoring every
// request and challenging the doubtful ones, happen in front of the server, in the
// website's worker: worker/shield.js.)
#include "Server.h"
#include "ServerUtil.h"
#include "../net/Socket.h"
#include "../online/Protocol.h"

#include <algorithm>
#include <chrono>
#include <cmath>

using json = nlohmann::json;
using namespace ServerUtil;

namespace {
// op -> per account, per IP, in how many seconds. Only requests that worked count, except
// the guesses (isGuess). Accounts less than a day old get half; staff have no limit.
struct Rule { const char* op; int each, perIp, per; };
constexpr Rule kCostly[] = {
    {"account.signup", 3, 20, 3600},
    {"account.recover.start", 10, 30, 3600},    // recovery keys: every try counts (isGuess)
    {"account.recover.finish", 10, 30, 3600},
    {"account.recoveryKey.set", 6, 20, 3600},
    {"account.salt", 30, 120, 600},
    {"account.login", 20, 60, 600},
    {"account.forgot", 3, 10, 3600},
    {"account.email", 5, 15, 3600},
    {"account.reset", 10, 30, 3600},
    {"account.emailVerify", 10, 30, 600},
    {"account.password", 10, 30, 3600},
    {"support.send", 5, 15, 3600},
    {"upload", 30, 90, 3600},
    {"update", 60, 180, 3600},
    {"thumb.set", 30, 90, 600},
    {"icon.set", 30, 90, 600},
    {"shots.add", 30, 90, 600},
    {"buy", 60, 180, 600},
    {"gift.buy", 30, 90, 600},
    {"resale.buy", 30, 90, 600},
    {"product.buy", 120, 360, 600},
    {"auction.bid", 60, 180, 600},
    {"servers.buyPrivate", 10, 30, 600},
    {"trade.send", 30, 90, 600},
    {"report.send", 20, 60, 600},
    {"message.send", 60, 180, 600},
    {"comments.post", 30, 90, 600},
    {"forum.post", 10, 30, 600},
    {"art.post", 30, 90, 3600},   // ServerArt.cpp (worker/art.js ART_COSTLY)
    {"art.comment", 30, 90, 600},
    {"art.fave", 240, 720, 600},
    {"audio.comment", 30, 90, 600},   // ServerAudio.cpp (worker/audio.js AUDIO_COSTLY)
    {"audio.fave", 240, 720, 600},
    {"audio.listen", 240, 1200, 3600},
    {"video.start", 10, 30, 3600},   // ServerVideo.cpp (worker/videos.js VIDEO_COSTLY)
    {"video.comment", 30, 90, 600},
    {"video.like", 240, 720, 600},
    {"video.playlistMake", 30, 90, 3600},   // ServerVideoPlaylists.cpp
    {"video.playlistAdd", 300, 900, 3600},
    {"video.watched", 600, 1800, 3600},
    {"stream.start", 10, 30, 3600},   // ServerStream.cpp (worker/streams.js STREAM_COSTLY)
    {"stream.chat", 60, 180, 600},
    {"stream.snap", 120, 360, 3600},
    {"stream.react", 120, 360, 600},
    {"stream.pin", 60, 180, 600},
    {"asset.view", 120, 360, 600},   // (Create > Stats page views, ServerDashboard.cpp)
    {"paste.make", 60, 180, 3600},   // ServerPaste.cpp (worker/paste.js PASTE_COSTLY)
    {"feedback.send", 20, 60, 86400},   // ServerGameFeedback.cpp (worker/game-feedback.js FEEDBACK_COSTLY)
    {"sub.join", 10, 30, 86400},   // ServerSubs.cpp (worker/creator-subs.js SUB_COSTLY)
    {"sub.setup", 20, 60, 3600},
    {"job.post", 10, 30, 86400},   // ServerJobs.cpp (worker/jobs.js JOB_COSTLY)
    {"job.apply", 20, 60, 86400},
    {"image.upload", 30, 90, 3600},   // ServerImage.cpp (worker/image.js IMAGE_COSTLY)
    {"board.make", 30, 90, 3600},   // ServerBoards.cpp (worker/boards.js BOARDS_COSTLY)
    {"board.card", 600, 1800, 3600},
    {"board.column", 200, 600, 3600},
    {"board.member", 60, 180, 3600},
    {"wall.post", 20, 60, 600},   // ServerLevels.cpp (worker/levels.js LEVELS_COSTLY)
    {"line.collect", 30, 90, 600},   // ServerAssemblyLine.cpp (worker/assembly-line.js LINE_COSTLY)
    {"cosmetics.equip", 60, 180, 600},   // ServerCosmetics.cpp (worker/cosmetics.js COSMETICS_COSTLY)
    {"academy.save", 60, 180, 3600},   // ServerAcademy.cpp (worker/academy.js ACADEMY_COSTLY)
    {"academy.like", 240, 720, 600},
    {"experiments.create", 20, 60, 3600},   // ServerExperiments.cpp (worker/experiments.js EXPERIMENTS_COSTLY)
    {"analytics.log", 1200, 2400, 600},
    {"share.create", 30, 90, 3600},   // ServerShareLinks.cpp (worker/sharelinks.js SHARE_COSTLY)
    {"share.open", 120, 240, 600},
    {"share.done", 120, 360, 600},
    {"forum.reply", 30, 90, 600},
    {"forum.react", 240, 720, 600},
    {"forum.vote", 240, 720, 600},
    {"party.react", 240, 720, 600},
    {"chat.translate", 400, 1200, 600},
    {"groups.create", 5, 15, 3600},
    {"groups.announce", 20, 60, 3600},   // (ServerGroupPages.cpp)
    {"groups.pictures", 30, 90, 3600},
    {"groups.channelSend", 120, 360, 600},   // ServerGroupChannels.cpp (worker/group-channels.js CHANNEL_COSTLY)
    {"groups.channelEditMessage", 60, 180, 600},
    {"groups.channelReact", 240, 720, 600},
    {"groups.channelSave", 30, 90, 3600},
    {"groups.channelMute", 30, 90, 3600},
    {"bolts.redeem", 20, 60, 600},   // (so nobody can guess promo codes over and over)
    {"roadmap.suggest", 5, 15, 3600},
    {"roadmap.vote", 120, 360, 600},
    // The same as worker/server.js and its modules' *_COSTLY tables (worker/test/server-rate-limit-parity
    // fails if a request both servers handle is limited on one and not the other).
    {"party.create", 10, 30, 600},
    {"party.invite", 30, 90, 600},
    {"party.send", 60, 180, 600},
    {"party.game", 20, 60, 600},
    {"forum.pollVote", 240, 720, 600},
    {"groups.pollVote", 240, 720, 600},
    {"gamelog.post", 10, 30, 3600},
    {"events.claim", 20, 60, 600},
    {"calendar.make", 20, 60, 3600},       // ServerCalendar.cpp
    {"calendar.edit", 60, 180, 3600},
    {"calendar.going", 120, 360, 600},
    {"jam.submit", 30, 90, 3600},          // game jams
    {"jam.vote", 60, 180, 600},
    {"jam.withdraw", 30, 90, 3600},
    {"missions.claim", 30, 90, 600},
    {"missions.swap", 10, 30, 600},
    {"tourney.make", 5, 15, 3600},
    {"tourney.join", 30, 90, 600},
    {"watch.make", 10, 30, 3600},          // watch parties
    {"watch.say", 40, 120, 60},
    {"watch.invite", 10, 30, 3600},
    {"space.invite", 10, 30, 3600},        // personal spaces
    {"space.like", 30, 90, 600},
    {"con.apply", 10, 30, 3600},           // G&B Convention
    {"con.stamp", 120, 360, 600},
    {"gamelist.make", 20, 60, 3600},       // game lists (Discover)
    {"gamelist.edit", 120, 360, 3600},
    {"gamelist.add", 120, 360, 3600},
    {"press.write", 30, 90, 3600},
    {"press.edit", 120, 360, 3600},
    {"journeys.create", 20, 60, 3600},
    {"search.all", 240, 600, 600},         // the site-wide search box (ServerSiteSearch.cpp)
};
// One connection can send this many requests every 10 seconds (games use it to send
// messages and save data too, so it's roomy).
constexpr int kWsRequestsPer10s = 600;

long long nowMs() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}
} // namespace

bool GbServer::isGuess(const std::string& op) {
    return op == "account.salt" || op == "account.login" || op == "account.reset" || op == "account.emailVerify" || op == "bolts.redeem" ||
           op == "account.recover.start" || op == "account.recover.finish" || op == "account.recoveryKey.set";
}

bool GbServer::tooFast(Client& c) {
    const long long t = nowMs();
    if (!c.window || t - c.window >= 10000) { c.window = t; c.sent = 0; }
    return ++c.sent > kWsRequestsPer10s;
}

// Who sent it: the connection's address, or (behind the website's worker) what the worker says.
GbServer::From GbServer::fromOf(const Client& c, const json& req) const {
    From f;
    f.ip = c.conn->address();
    if (m_opts.behindWorker && req.contains("from") && req["from"].is_object()) {
        const json& w = req["from"];
        f.ip = w.value("ip", std::string());
        f.web = w.value("web", false);
        f.human = w.value("human", false);
        f.sitekey = w.value("sitekey", std::string());
        f.device = w.value("device", std::string());   // (the website's gb_dev cookie: ServerFarm.cpp)
    }
    return f;
}

// null = go ahead (counters: what to count once it's done), else the reply that says no.
json GbServer::costlyCheck(const std::string& op, const User& me, const From& from, std::vector<Costly*>& counters) {
    // Signing up on the website needs the "are you a person?" check (once Turnstile is on).
    // ("Recover my account" too: it's the other way in without a password.)
    if ((op == "account.signup" || op == "account.recover.start") && from.web && !from.sitekey.empty() && !from.human) {
        json r = fail("Quick check that you're a person, then try again.");
        r["challenge"] = true;
        r["sitekey"] = from.sitekey;
        return r;
    }
    const Rule* rule = nullptr;
    for (const Rule& r : kCostly) if (op == r.op) { rule = &r; break; }
    if (!rule || isStaff(me)) return nullptr;
    const long long t = Online::unixNow();
    const bool young = me.userId > 0 && t - me.created < 86400;
    std::vector<std::pair<std::string, int>> who = {{"acct:" + me.id, rule->each}};
    if (!from.ip.empty()) who.push_back({"ip:" + from.ip, rule->perIp});
    if (m_costly.size() > 50000)
        for (auto it = m_costly.begin(); it != m_costly.end();)
            it = t - it->second.start >= it->second.per ? m_costly.erase(it) : std::next(it);
    for (const auto& [key, allowed] : who) {
        Costly& c = m_costly[op + "|" + key];
        if (!c.start || t - c.start >= rule->per) c = Costly{t, rule->per, 0};
        if (c.n >= std::max(1, young ? allowed / 2 : allowed)) {
            const long long wait = std::max(1LL, (long long)std::ceil((c.start + rule->per - t) / 60.0));
            json r = fail("You're doing that too often. Try again in " + std::to_string(wait) + (wait == 1 ? " minute." : " minutes."));
            r["slowDown"] = true;
            counters.clear();
            return r;
        }
        counters.push_back(&c);
    }
    return nullptr;
}
