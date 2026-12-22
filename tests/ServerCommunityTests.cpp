// The community batch on the C++ server (ServerMissions.cpp, ServerTournaments.cpp, ServerWatchParties.cpp,
// ServerSpaces.cpp, ServerConvention.cpp; worker/test/missions, tournaments, watch-parties, personal-spaces, convention check the website's).
#include "core/Account.h"
#include "online/Protocol.h"
#include "server/Server.h"
#include "server/ServerUtil.h"

#include <monocypher.h>

#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <memory>
#include <string>
#include <unistd.h>

using json = nlohmann::json;
namespace fs = std::filesystem;

namespace {
int failures = 0;
void check(bool ok, const std::string& what) {
    std::cout << (ok ? "ok    " : "FAIL  ") << what << "\n";
    if (!ok) ++failures;
}
std::string hexOf(const uint8_t* b, size_t n) {
    static const char* d = "0123456789abcdef";
    std::string s;
    for (size_t i = 0; i < n; ++i) { s += d[b[i] >> 4]; s += d[b[i] & 15]; }
    return s;
}
struct Other {
    uint8_t secret[64], pub[32];
    std::string id;
    Other() {
        uint8_t seed[32];
        for (int i = 0; i < 32; ++i) seed[i] = (uint8_t)(std::rand() & 255);
        crypto_eddsa_key_pair(secret, pub, seed);
        id = hexOf(pub, 32);
    }
    std::string sign(const std::string& m) {
        uint8_t sig[64];
        crypto_eddsa_sign(sig, secret, (const uint8_t*)m.data(), m.size());
        return hexOf(sig, 64);
    }
};
json ask(GbServer& s, const std::string& op, const json& args = json::object()) {
    const long long t = Online::unixNow();
    const std::string nonce = Account::randomHex(8);
    json req = {{"op", op}, {"account", Account::id()}, {"time", t}, {"nonce", nonce}, {"args", args},
                {"sig", Account::sign(Online::requestText(op, Account::id(), t, nonce, args))}};
    return s.handle(req);
}
json askAs(GbServer& s, Other& who, const std::string& op, const json& args = json::object()) {
    const long long t = Online::unixNow();
    const std::string nonce = Account::randomHex(8);
    json req = {{"op", op}, {"account", who.id}, {"time", t}, {"nonce", nonce}, {"args", args},
                {"sig", who.sign(Online::requestText(op, who.id, t, nonce, args))}};
    return s.handle(req);
}
std::string error(const json& r) { return r.value("error", std::string()); }
json signUp(GbServer& s, Other& who, const std::string& name) {
    return askAs(s, who, "account.signup", {{"username", name}, {"salt", Account::randomHex(16)}, {"auth", Account::randomHex(32)},
                                            {"key", Account::backupKey(Account::randomHex(32))}});
}
json readJson(const fs::path& p) { std::string s; ServerUtil::readFile(p, s); return json::parse(s, nullptr, false); }
} // namespace

int main() {
    std::srand((unsigned)Online::unixNow() ^ (unsigned)getpid());
    const fs::path dir = fs::temp_directory_path() / ("gb-community-" + std::to_string(std::rand()) + std::to_string(Online::unixNow()));
    fs::create_directories(dir / "account");
    fs::create_directories(dir / "data");
    setenv("GB_ACCOUNT_DIR", (dir / "account").string().c_str(), 1);
    const long long now = Online::unixNow(), D = 86400, H = 3600;
    Other bob, cat, dan;
    ServerUtil::writeFile(dir / "data" / "assets.json", json{
        {"g-sword", {{"kind", "game"}, {"name", "Sword Fight"}, {"creator", bob.id}, {"created", now}, {"meta", json::object()}}},
        {"g-obby",  {{"kind", "game"}, {"name", "Cat Obby"}, {"creator", cat.id}, {"created", now}, {"meta", json::object()}}},
        {"g-hide",  {{"kind", "game"}, {"name", "Secret"}, {"creator", bob.id}, {"created", now}, {"meta", {{"access", "friends"}}}}},
        {"hat-gold", {{"kind", "hat"}, {"name", "Golden Bolt"}, {"creator", Account::id()}, {"created", now}, {"price", 10}, {"meta", json::object()}}}}.dump());
    ServerUtil::writeFile(dir / "data" / "videos.json", json{{"videos", {{"v1", {{"id", "v1"}, {"by", dan.id}, {"title", "Speedrun"}, {"state", "ready"},
        {"at", now}, {"secs", 300}, {"key", "k"}, {"likes", json::array()}, {"comments", json::array()}, {"tags", json::array()}, {"cat", "gaming"}}}}}, {"made", json::object()}}.dump());
    GbServer::Options opts;
    opts.data = dir / "data";
    opts.official = Account::id();
    std::string err;
    auto startServer = [&]() -> std::unique_ptr<GbServer> {
        for (int tries = 0; tries < 20; ++tries) {
            opts.port = 20000 + std::rand() % 40000;
            auto s = std::make_unique<GbServer>(opts);
            if (s->start(err)) return s;
        }
        return nullptr;
    };
    {
        auto server = startServer();
        if (!server) { std::cout << "FAIL  couldn't start: " << err << "\n"; return 1; }
        GbServer& s = *server;
        check(ask(s, "hello", {{"name", "Guts"}}).value("ok", false), "Guts says hello");
        check(signUp(s, bob, "bob").value("ok", false), "bob signs up");
        check(signUp(s, cat, "cat").value("ok", false), "cat signs up");
        check(signUp(s, dan, "dan").value("ok", false), "dan signs up");
    }
    // bob and cat are friends; bob owns the golden hat.
    long long catNum = 0, danNum = 0;
    {
        json acc = readJson(dir / "data" / "accounts.json");
        acc[bob.id]["friends"] = json::array({cat.id}); acc[cat.id]["friends"] = json::array({bob.id});
        acc[bob.id]["owned"] = json::array({"hat-gold"});
        catNum = acc[cat.id].value("userId", 0LL); danNum = acc[dan.id].value("userId", 0LL);
        ServerUtil::writeFile(dir / "data" / "accounts.json", acc.dump());
    }
    {
        auto server = startServer();
        GbServer& s = *server;
        Other guest;
        askAs(s, guest, "hello", {{"name", ""}});

        // ---- missions
        json r = askAs(s, dan, "missions.list");
        check(r.value("ok", false) && r["daily"]["list"].size() == 3 && r["weekly"]["list"].size() == 3, "3 daily and 3 weekly missions: " + error(r));
        check(!askAs(s, guest, "missions.list").value("ok", true), "guests get none");
        bool hasComment = false;
        for (const json& m : r["daily"]["list"]) if (m.value("id", std::string()) == "d-comment") hasComment = true;
        if (!hasComment) {   // swap the first one; if "leave a comment" still isn't there, just check the swap
            r = askAs(s, dan, "missions.swap", {{"id", r["daily"]["list"][0].value("id", std::string())}});
            check(r.value("ok", false), "swap one: " + error(r));
            for (const json& m : r["daily"]["list"]) if (m.value("id", std::string()) == "d-comment") hasComment = true;
        } else {
            r = askAs(s, dan, "missions.swap", {{"id", r["daily"]["list"][r["daily"]["list"][0].value("id", std::string()) == "d-comment" ? 1 : 0].value("id", std::string())}});
            check(r.value("ok", false), "swap one: " + error(r));
        }
        check(!r["daily"].value("canSwap", true), "one swap a day");
        check(error(askAs(s, dan, "missions.swap", {{"id", r["daily"]["list"][2].value("id", std::string())}})).find("one daily") != std::string::npos, "not two");
        if (hasComment) {
            check(error(askAs(s, dan, "missions.claim", {{"id", "d-comment"}})).find("Finish") != std::string::npos, "not before it's done");
            check(askAs(s, dan, "comments.post", {{"game", "g-sword"}, {"text", "Great fights!"}}).value("ok", false), "dan comments");
            r = askAs(s, dan, "missions.claim", {{"id", "d-comment"}});
            check(r.value("ok", false) && r["got"].value("bolts", 0) == 10 && r["got"].value("xp", 0) == 15, "collected: " + error(r));
            check(error(askAs(s, dan, "missions.claim", {{"id", "d-comment"}})).find("already") != std::string::npos, "not twice");
        }

        // ---- tournaments
        check(error(askAs(s, cat, "tourney.make", {{"game", "g-sword"}, {"title", "Cup"}, {"size", 4}, {"start", now}})).find("maker") != std::string::npos, "only the game's maker");
        check(error(askAs(s, bob, "tourney.make", {{"game", "g-hide"}, {"title", "Cup"}, {"size", 4}, {"start", now}})).find("public") != std::string::npos, "a public game");
        check(error(askAs(s, bob, "tourney.make", {{"game", "g-sword"}, {"title", "Cup"}, {"size", 5}, {"start", now}})).find("4, 8") != std::string::npos, "sizes");
        r = askAs(s, bob, "tourney.make", {{"game", "g-sword"}, {"title", "Winter Cup"}, {"size", 4}, {"start", now}});
        const std::string tid = r["tournament"].value("id", std::string());
        check(r.value("ok", false) && r["tournament"].value("state", std::string()) == "signup", "bob runs a tournament: " + error(r));
        check(askAs(s, guest, "tourney.list")["tournaments"].size() == 1, "guests can look");
        check(askAs(s, cat, "tourney.join", {{"id", tid}}).value("ok", false), "cat joins");
        check(askAs(s, dan, "tourney.join", {{"id", tid}}).value("ok", false), "dan joins");
        check(error(askAs(s, cat, "tourney.begin", {{"id", tid}})).find("host") != std::string::npos, "only the host starts it");
        r = askAs(s, bob, "tourney.begin", {{"id", tid}});
        check(r.value("ok", false) && r["tournament"]["rounds"].size() == 1 && r["tournament"]["rounds"][0].size() == 1, "two players, one final: " + error(r));
        const std::string a = r["tournament"]["rounds"][0][0]["a"].value("id", std::string());
        check(error(askAs(s, bob, "tourney.report", {{"id", tid}, {"round", 0}, {"match", 0}, {"win", bob.id}})).find("one of the two") != std::string::npos, "the winner played");
        r = askAs(s, bob, "tourney.report", {{"id", tid}, {"round", 0}, {"match", 0}, {"win", a}});
        check(r["tournament"].value("state", std::string()) == "done" && r["tournament"]["champ"].value("id", std::string()) == a, "a champion");
        r = askAs(s, dan, "tourney.ranks", {{"game", "g-sword"}});
        check(r["list"].size() == 2 && r["list"][0]["user"].value("id", std::string()) == a && r["list"][0].value("rating", 0) == 1016 &&
              r["list"][1].value("rating", 0) == 984, "the ranked ladder: +16 / -16");

        // ---- watch parties
        check(error(askAs(s, bob, "watch.make", {{"kind", "video"}, {"what", "nope"}})).find("can't be watched") != std::string::npos, "a real video");
        r = askAs(s, bob, "watch.make", {{"kind", "video"}, {"what", "v1"}});
        const std::string pid = r["party"].value("id", std::string());
        check(r.value("ok", false) && r["party"]["watching"].value("title", std::string()) == "Speedrun", "bob starts a watch party: " + error(r));
        check(askAs(s, cat, "watch.join", {{"id", pid}}).value("ok", false), "a friend joins");
        check(error(askAs(s, dan, "watch.join", {{"id", pid}})).find("friends") != std::string::npos, "a stranger can't");
        check(askAs(s, bob, "watch.sync", {{"id", pid}, {"playing", false}, {"pos", 42.5}}).value("ok", false), "the host jumps to 42.5 s");
        r = askAs(s, cat, "watch.get", {{"id", pid}});
        check(r["party"]["state"].value("should", 0.0) == 42.5, "everyone sees where it should be");
        check(error(askAs(s, cat, "watch.sync", {{"id", pid}, {"playing", true}, {"pos", 0}})).find("host") != std::string::npos, "only the host controls it");
        check(askAs(s, cat, "watch.say", {{"id", pid}, {"text", "nice jump"}}).value("ok", false), "chat");
        check(askAs(s, bob, "watch.get", {{"id", pid}, {"after", 0}})["chat"].size() == 1, "chat shows up");
        check(error(askAs(s, bob, "watch.invite", {{"id", pid}, {"who", json::array({danNum})}})).find("friends") != std::string::npos, "invite friends only");
        check(askAs(s, bob, "watch.end", {{"id", pid}}).value("ok", false), "the host ends it");
        check(error(askAs(s, cat, "watch.get", {{"id", pid}})).find("ended") != std::string::npos, "gone");

        // ---- personal spaces
        check(error(askAs(s, bob, "space.set", {{"items", json::array({"nope"})}})).find("own") != std::string::npos, "only things you own");
        r = askAs(s, bob, "space.set", {{"theme", "neon"}, {"motto", "Come in!"}, {"items", json::array({"hat-gold"})}, {"games", json::array({"g-sword"})}});
        check(r.value("ok", false) && r["space"]["items"].size() == 1 && r["space"]["games"].size() == 1, "bob sets up his space: " + error(r));
        const std::string bobNum = std::to_string(r["space"]["owner"].value("userId", 0));
        check(askAs(s, guest, "space.get", {{"id", bobNum}}).value("ok", false), "guests can look at an open space");
        askAs(s, dan, "space.get", {{"id", bobNum}});
        askAs(s, dan, "space.get", {{"id", bobNum}});
        check(askAs(s, dan, "space.like", {{"id", bobNum}, {"on", true}})["space"].value("liked", false), "dan likes it");
        r = askAs(s, bob, "space.get", {{"id", bobNum}});
        check(r["space"].value("visits", 0) == 1 && r["space"].value("likes", 0) == 1 && r["space"]["guests"].size() == 1, "one visit a day, one like");
        askAs(s, bob, "space.set", {{"who", "friends"}});
        check(error(askAs(s, dan, "space.get", {{"id", bobNum}})).find("friends") != std::string::npos, "friends only");
        check(askAs(s, cat, "space.get", {{"id", bobNum}}).value("ok", false), "a friend can come");
        r = askAs(s, bob, "space.invite", {{"who", json::array({catNum})}});
        check(r.value("ok", false), "invite a friend over: " + error(r));

        // ---- convention
        check(error(askAs(s, bob, "con.make", {{"title", "Mine"}, {"start", now + H}, {"end", now + D}})).find("staff") != std::string::npos, "staff only");
        check(error(askAs(s, bob, "calendar.make", {{"title", "Fake"}, {"kind", "con"}, {"start", now + H}, {"end", now + D}})).find("staff") != std::string::npos, "no fake conventions");
        r = ask(s, "con.make", {{"title", "G&B Con"}, {"text", "Booths and talks"}, {"start", now - 60}, {"end", now + 2 * D}});
        const std::string cid = r["con"].value("id", std::string());
        check(r.value("ok", false), "staff put on a convention: " + error(r));
        check(askAs(s, bob, "calendar.get", {{"id", cid}})["event"].value("con", false), "it's on the calendar");
        check(error(ask(s, "calendar.edit", {{"id", cid}, {"title", "x"}, {"start", now}, {"end", now + D}})).find("own page") != std::string::npos, "the calendar won't change it");
        r = askAs(s, bob, "con.apply", {{"id", cid}, {"game", "g-sword"}, {"pitch", "Swords!"}});
        check(r.value("ok", false) && r["con"]["mine"].value("state", std::string()) == "pending", "bob asks for a booth: " + error(r));
        const std::string booth = r["con"]["mine"].value("booth", std::string());
        check(ask(s, "con.review", {{"id", cid}, {"booth", booth}, {"ok", true}})["con"]["list"].size() == 1, "staff say yes");
        check(error(ask(s, "con.talk", {{"id", cid}, {"title", "Talk"}, {"speaker", "Guts"}, {"start", now + H}, {"link", "https://x.example"}})).find("Guts&Bolts") != std::string::npos, "links stay on G&B");
        check(ask(s, "con.talk", {{"id", cid}, {"title", "Talk"}, {"speaker", "Guts"}, {"start", now + H}, {"link", "#/live"}})["con"]["talks"].size() == 1, "a talk");
        r = askAs(s, dan, "con.stamp", {{"id", cid}, {"booth", booth}});
        check(r.value("ok", false) && r["con"].value("stamps", 0) == 1 && r["con"]["list"][0].value("visits", 0) == 1, "dan gets a stamp: " + error(r));
        check(askAs(s, dan, "con.stamp", {{"id", cid}, {"booth", booth}})["con"]["list"][0].value("visits", 0) == 1, "once per booth");
    }
    {
        // everything kept across a restart (and the notes went out)
        auto server = startServer();
        GbServer& s = *server;
        check(askAs(s, dan, "tourney.list", {{"when", "done"}})["tournaments"].size() == 1, "tournaments are kept");
        check(askAs(s, dan, "tourney.ranks", {{"game", "g-sword"}})["list"].size() == 2, "the ladder is kept");
        const json acc = readJson(dir / "data" / "accounts.json");
        check(acc[bob.id].contains("space") && acc[bob.id]["space"].value("theme", std::string()) == "neon", "spaces are kept");
        check(acc[bob.id]["notes"].dump().find("\"convention\"") != std::string::npos, "bob heard about his booth");
        check(acc[cat.id]["notes"].dump().find("\"space\"") != std::string::npos, "cat got the space invite");
    }
    std::error_code ec;
    fs::remove_all(dir, ec);
    std::cout << (failures ? "\nFAILED: " + std::to_string(failures) + "\n" : "\nAll community checks passed.\n");
    return failures ? 1 : 0;
}
