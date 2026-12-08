// Finding games on the C++ server (ServerDiscover.cpp; worker/test/discover.test.mjs checks the
// website's): Game of the Day, Surprise me, hidden gems, popular with your friends, game lists.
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
    const fs::path dir = fs::temp_directory_path() / ("gb-discover-" + std::to_string(std::rand()) + std::to_string(Online::unixNow()));
    fs::create_directories(dir / "account");
    fs::create_directories(dir / "data");
    setenv("GB_ACCOUNT_DIR", (dir / "account").string().c_str(), 1);
    const long long now = Online::unixNow();
    Other bob, cat, dan, guest;
    // the same hash as worker/discover.js dayHash
    check(GbServer::discoverHash("") == 0x811c9dc5u && GbServer::discoverHash("a") == 0xe40c292cu, "FNV-1a matches the website server");
    auto game = [&](const std::string& name, const std::string& by, long long likes, long long dislikes, long long plays, json meta) {
        return json{{"kind", "game"}, {"name", name}, {"creator", by}, {"created", now}, {"likes", likes}, {"dislikes", dislikes}, {"plays", plays}, {"meta", meta}};
    };
    ServerUtil::writeFile(dir / "data" / "assets.json", json{
        {"g-good",   game("Good", bob.id, 9, 1, 500, json::object())},
        {"g-meh",    game("Meh", bob.id, 0, 0, 0, json::object())},
        {"g-gory",   game("Gory", bob.id, 50, 0, 900, {{"rating", "strong"}})},
        {"g-secret", game("Secret", bob.id, 50, 0, 900, {{"access", "private"}})},
        {"g-gem",    game("Gem", bob.id, 8, 0, 20, json::object())}}.dump());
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
    std::string listId;
    {
        auto server = startServer();
        if (!server) { std::cout << "FAIL  couldn't start: " << err << "\n"; return 1; }
        GbServer& s = *server;
        check(ask(s, "hello", {{"name", "Guts"}}).value("ok", false), "Guts says hello");
        check(signUp(s, bob, "bob").value("ok", false), "bob signs up");
        check(signUp(s, cat, "cat").value("ok", false), "cat signs up");
        check(signUp(s, dan, "dan").value("ok", false), "dan signs up");
        check(askAs(s, guest, "hello", {{"name", ""}}).value("ok", false), "a guest says hello");
        json r = askAs(s, guest, "discover.today");
        check(r.value("ok", false), "guests see the Game of the Day: " + error(r));
        const std::string today = r["game"].is_object() ? r["game"].value("id", std::string()) : "";
        check(today == "g-good" || today == "g-gem", "a good, public, all-ages game: " + today);
        check(askAs(s, cat, "discover.today")["game"].value("id", std::string()) == today, "the same for everybody");
        check(!askAs(s, cat, "discover.pick", {{"game", "g-meh"}}).value("ok", true), "only staff pick it");
        check(error(ask(s, "discover.pick", {{"game", "g-gory"}})).find("everybody") != std::string::npos, "not a game some can't see");
        check(ask(s, "discover.pick", {{"game", "g-meh"}}).value("ok", false), "staff pick one");
        r = askAs(s, cat, "discover.today");
        check(r["game"].value("id", std::string()) == "g-meh" && r.value("staffPick", false), "and it shows");

        r = askAs(s, guest, "discover.gems");
        check(r["assets"].size() == 1 && r["assets"][0].value("id", std::string()) == "g-gem", "the hidden gem (not the popular or private ones)");
        for (int i = 0; i < 10; ++i) check(askAs(s, cat, "discover.random", {{"gem", true}})["game"].value("id", std::string()) == "g-gem", "Surprise me: a gem");
        check(!askAs(s, bob, "discover.random", {{"gem", true}}).value("ok", true), "never your own game");

        r = askAs(s, cat, "gamelist.make", {{"title", "Best ones"}, {"text", "Good stuff"}, {"games", {"g-good", "g-good", "g-gem"}}});
        check(r.value("ok", false) && r["list"]["games"].size() == 2, "cat makes a list (no repeats): " + error(r));
        listId = r["list"].value("id", std::string());
        check(error(askAs(s, cat, "gamelist.make", {{"title", "x"}, {"games", {"g-secret"}}})).find("private") != std::string::npos, "no private games");
        check(error(askAs(s, cat, "gamelist.make", {{"title", " "}})).find("name") != std::string::npos, "it needs a name");
        check(!askAs(s, guest, "gamelist.make", {{"title", "x"}}).value("ok", true), "guests can't make lists");
        check(askAs(s, guest, "gamelist.get", {{"id", listId}})["list"].value("count", 0) == 2, "anyone can open it");
        check(askAs(s, guest, "gamelist.list")["lists"].size() == 1, "it's on the lists page");
        check(error(askAs(s, dan, "gamelist.add", {{"id", listId}, {"game", "g-meh"}})).find("Only the person") != std::string::npos, "only the maker changes it");
        r = askAs(s, cat, "gamelist.edit", {{"id", listId}, {"games", {"g-gem", "g-good"}}, {"visibility", "unlisted"}});
        check(r.value("ok", false) && r["list"]["games"][0].value("id", std::string()) == "g-gem", "reordered: " + error(r));
        check(askAs(s, guest, "gamelist.list")["lists"].empty(), "unlisted lists aren't on the page");
        check(askAs(s, cat, "gamelist.add", {{"id", listId}, {"game", "g-meh"}})["list"]["games"].size() == 3, "add a game");
        check(askAs(s, cat, "gamelist.remove", {{"id", listId}, {"game", "g-meh"}})["list"]["games"].size() == 2, "take it out");
        check(askAs(s, cat, "gamelist.mine", {{"game", "g-gem"}})["lists"][0].value("has", false), "mine says which have the game");
    }
    // cat and dan are friends of bob; dan hides what he plays.
    {
        json acc = readJson(dir / "data" / "accounts.json");
        acc[bob.id]["friends"] = {cat.id, dan.id};
        acc[cat.id]["friends"] = {bob.id};
        acc[dan.id]["friends"] = {bob.id};
        acc[cat.id]["recent"] = {"g-good", "g-gem"};
        acc[cat.id]["favorites"] = {"g-good"};
        acc[dan.id]["recent"] = {"g-meh"};
        acc[dan.id]["privacy"] = {{"status", "nobody"}};
        ServerUtil::writeFile(dir / "data" / "accounts.json", acc.dump());
    }
    {
        auto server = startServer();
        GbServer& s = *server;
        json r = askAs(s, bob, "discover.friends");
        check(r.value("ok", false) && r["games"].size() == 2, "games bob's friends play: " + r.dump().substr(0, 200));
        check(r["games"][0].value("id", std::string()) == "g-good" && r["games"][0].value("friendCount", 0) == 1, "played and favourited first");
        check(r["games"][0]["friends"][0].value("name", std::string()) == "cat", "says which friend");
        check(askAs(s, guest, "gamelist.get", {{"id", listId}}).value("ok", false), "lists are kept");
        check(!askAs(s, dan, "gamelist.delete", {{"id", listId}}).value("ok", true), "others can't delete it");
        check(ask(s, "gamelist.delete", {{"id", listId}}).value("ok", false), "staff can");
        check(!askAs(s, guest, "gamelist.get", {{"id", listId}}).value("ok", true), "and it's gone");
    }
    std::error_code ec;
    fs::remove_all(dir, ec);
    std::cout << (failures ? "\nFAILED: " + std::to_string(failures) + "\n" : "\nAll finding-games checks passed.\n");
    return failures ? 1 : 0;
}
