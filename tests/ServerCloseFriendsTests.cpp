// The C++ server's close friends (worker/test/close-friends.test.mjs checks the website's, with the
// relay too): pinned friends first, played-with list, playtime milestones.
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
    std::cout << (ok ? "ok    " : "FAIL  ") << what << std::endl;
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
} // namespace

int main() {
    std::srand((unsigned)Online::unixNow() ^ (unsigned)getpid());
    const fs::path dir = fs::temp_directory_path() / ("gb-closefriends-" + std::to_string(std::rand()) + std::to_string(Online::unixNow()));
    fs::create_directories(dir / "account");
    fs::create_directories(dir / "data");
    setenv("GB_ACCOUNT_DIR", (dir / "account").string().c_str(), 1);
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
    Other ann, bob, cat, dan;
    {
        auto server = startServer();
        if (!server) { std::cout << "FAIL  couldn't start: " << err << "\n"; return 1; }
        GbServer& s = *server;
        check(ask(s, "hello", {{"name", "Guts"}}).value("ok", false), "Guts says hello");
        check(signUp(s, ann, "ann").value("ok", false), "ann signs up");
        check(signUp(s, bob, "bob").value("ok", false), "bob signs up");
        check(signUp(s, cat, "cat").value("ok", false), "cat signs up");
        check(signUp(s, dan, "dan").value("ok", false), "dan signs up");
        for (Other* o : {&bob, &cat}) {
            check(askAs(s, ann, "friends.add", {{"user", o->id}}).value("ok", false), "ann asks a friend");
            check(askAs(s, *o, "friends.accept", {{"user", ann.id}}).value("ok", false), "they say yes");
        }
        auto names = [&]() {
            std::vector<std::string> v;
            const json list = askAs(s, ann, "friends.list");
            for (const json& f : list["friends"]) v.push_back(f.value("name", std::string()) + (f.value("pinned", false) ? "*" : ""));
            return v;
        };
        json r = askAs(s, ann, "friends.pin", {{"user", "cat"}});
        check(r.value("ok", false) && r["pinned"] == json::array({cat.id}), "ann pins cat: " + error(r));
        check(names().front() == "cat*", "pinned friends come first");
        r = askAs(s, ann, "friends.pin", {{"user", "dan"}});
        check(error(r).find("only pin your friends") != std::string::npos, "only friends can be pinned");
        check(askAs(s, ann, "friends.pin", {{"user", "bob"}}).value("ok", false), "ann pins bob too");
        check(names() == std::vector<std::string>({"cat*", "bob*"}), "in the order they were pinned");
        check(askAs(s, ann, "friends.remove", {{"user", cat.id}}).value("ok", false), "ann unfriends cat");
        r = askAs(s, ann, "friends.pin", {{"user", "bob"}, {"on", false}});
        check(r.value("ok", false) && r["pinned"].empty(), "unfriending unpinned cat, and bob is unpinned");
        r = askAs(s, ann, "friends.recent");
        check(r.value("ok", false) && r["people"].empty(), "nobody played with ann yet");

        // Playtime: one stay counts 12 hours at most; milestones ring once each.
        r = askAs(s, bob, "profile", {{"id", "bob"}});
        check(r["playtime"] == json({{"hours", 0}, {"milestone", 0}}), "no playtime yet");
        s.addPlaytime(bob.id, 2 * 3600);
        s.addPlaytime(bob.id, 7 * 86400);
        r = askAs(s, ann, "profile", {{"id", "bob"}});
        check(r["playtime"] == json({{"hours", 14}, {"milestone", 10}}), "14 hours, 10 hour badge: " + r["playtime"].dump());
        int rang = 0;
        const json bobNotes = askAs(s, bob, "notes.list");
        for (const json& n : bobNotes["notes"]) if (n.value("kind", std::string()) == "milestone") ++rang;
        check(rang == 2, "1 and 10 hours rang once each");
        check(askAs(s, dan, "notes.mute", {{"kind", "milestone"}, {"muted", true}}).value("ok", false), "dan mutes milestones");
        s.addPlaytime(dan.id, 3600);
        check(askAs(s, dan, "notes.list").dump().find("milestone") == std::string::npos, "muted: no bell");
    }
    {
        auto server = startServer();
        if (!server) { std::cout << "FAIL  couldn't start again: " << err << "\n"; return 1; }
        GbServer& s = *server;
        json r = askAs(s, ann, "profile", {{"id", "bob"}});
        check(r["playtime"] == json({{"hours", 14}, {"milestone", 10}}), "playtime is kept after a restart");
    }
    std::error_code ec;
    fs::remove_all(dir, ec);
    std::cout << (failures ? "\nFAILED: " + std::to_string(failures) + "\n" : "\nAll close friends checks passed.\n");
    return failures ? 1 : 0;
}
