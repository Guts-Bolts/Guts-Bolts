// Shared ban lists in the C++ server (ServerBanLists.cpp; worker/test/shared-ban-lists.test.mjs
// checks the website's): ann shares a list, cat uses it in her game without being able to change
// it, a new ban only reaches cat's game after a day, cat can let bob in anyway, and turning
// sharing off stops the list in cat's game. Requests are signed like the apps sign them.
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
// A second account: its own key pair, signing the same way Account::sign does.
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
    const fs::path dir = fs::temp_directory_path() / ("gb-sharedbans-" + std::to_string(std::rand()) + std::to_string(Online::unixNow()));
    fs::create_directories(dir / "account");
    fs::create_directories(dir / "data");
    setenv("GB_ACCOUNT_DIR", (dir / "account").string().c_str(), 1);
    Other ann, bob, cat;
    // Two games: ann's and cat's.
    ServerUtil::writeFile(dir / "data" / "assets.json", json{
        {"g-ann", {{"kind", "game"}, {"name", "Ann Obby"}, {"creator", ann.id}, {"created", Online::unixNow()}, {"meta", json::object()}}},
        {"g-cat", {{"kind", "game"}, {"name", "Cat Racer"}, {"creator", cat.id}, {"created", Online::unixNow()}, {"meta", json::object()}}}}.dump());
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
        check(signUp(s, ann, "annlists").value("ok", false), "ann signs up");
        check(signUp(s, bob, "bobplays").value("ok", false), "bob signs up");
        check(signUp(s, cat, "catgames").value("ok", false), "cat signs up");
        json r = askAs(s, ann, "banlist.create", {{"name", "Known cheaters"}});
        listId = r["list"].value("id", std::string());
        check(askAs(s, ann, "game.banLists", {{"game", "g-ann"}, {"lists", json::array({listId})}}).value("ok", false), "ann uses her list");
        check(error(askAs(s, cat, "game.banLists", {{"game", "g-cat"}, {"lists", json::array({listId})}})).find("owner shared") != std::string::npos,
              "cat can't use a list that isn't shared");
        check(!askAs(s, cat, "banlist.get", {{"id", listId}}).value("ok", false), "...or even see it");
        check(!askAs(s, cat, "banlist.publish", {{"id", listId}, {"on", true}}).value("ok", false), "only the owner shares a list");
        r = askAs(s, ann, "banlist.publish", {{"id", listId}, {"on", true}});
        check(r.value("ok", false) && r["list"]["shared"] == true, "ann shares it");
        r = askAs(s, cat, "banlist.shared", {{"q", "cheat"}});
        check(r.value("ok", false) && r["lists"].size() == 1 && r["lists"][0]["id"] == listId, "cat finds it");
        check(askAs(s, cat, "game.banLists", {{"game", "g-cat"}, {"lists", json::array({listId})}}).value("ok", false), "cat uses it");
        r = askAs(s, ann, "banlist.get", {{"id", listId}});
        check(r["list"]["followers"] == 1 && r["list"]["games"].size() == 1, "ann sees a count of other games, not which");
        r = askAs(s, ann, "banlist.add", {{"id", listId}, {"who", bob.id}, {"reason", "Speed hacking"}});
        check(r.value("ok", false), "ann bans bob");
        r = askAs(s, cat, "banlist.get", {{"id", listId}});
        check(r.value("ok", false) && r["list"]["bans"] == 1 && !r["list"].contains("entries"), "cat sees how many bans, never who");
        check(!askAs(s, cat, "banlist.add", {{"id", listId}, {"who", ann.id}, {"reason", "x"}}).value("ok", false), "cat can't change the list");
        check(!askAs(s, bob, "servers.play", {{"game", "g-ann"}}).value("ok", false), "bob is out of ann's game at once");
        check(askAs(s, bob, "servers.play", {{"game", "g-cat"}}).value("ok", false), "...but not cat's for a day");
    }
    {   // A day later (the ban is moved back a day in the saved file).
        std::string text;
        ServerUtil::readFile(dir / "data" / "banlists.json", text);
        json all = json::parse(text);
        for (json& e : all[listId]["entries"]) e["at"] = e["at"].get<long long>() - 86401;
        ServerUtil::writeFile(dir / "data" / "banlists.json", all.dump());
    }
    {
        auto server = startServer();
        if (!server) { std::cout << "FAIL  couldn't start again: " << err << "\n"; return 1; }
        GbServer& s = *server;
        json r = askAs(s, bob, "servers.play", {{"game", "g-cat"}});
        check(!r.value("ok", false) && error(r).find("It came from the shared ban list \"Known cheaters\"") != std::string::npos,
              "a day later bob is out of cat's game too, and told where the ban came from");
        r = askAs(s, bob, "banlist.check", {{"game", "g-cat"}});
        check(r["ban"]["shared"] == true, "check says it's from a shared list");
        check(askAs(s, bob, "banlist.appeal", {{"game", "g-cat"}, {"text", "That was my little brother, sorry."}}).value("ok", false), "bob appeals");
        check(!askAs(s, bob, "game.letIn", {{"game", "g-cat"}, {"who", bob.id}}).value("ok", false), "only the game's creator lets people in");
        r = askAs(s, cat, "game.letIn", {{"game", "g-cat"}, {"who", bob.id}});
        check(r.value("ok", false) && r["passes"].size() == 1, "cat lets bob in anyway");
        check(askAs(s, bob, "servers.play", {{"game", "g-cat"}}).value("ok", false), "bob can play cat's game");
        check(!askAs(s, bob, "servers.play", {{"game", "g-ann"}}).value("ok", false), "...but still not ann's");
        check(askAs(s, cat, "game.letIn", {{"game", "g-cat"}, {"who", bob.id}, {"remove", true}}).value("ok", false), "cat takes the pass back");
        check(!askAs(s, bob, "servers.play", {{"game", "g-cat"}}).value("ok", false), "bob is out again");
        check(askAs(s, ann, "banlist.publish", {{"id", listId}, {"on", false}}).value("ok", false), "ann stops sharing");
        check(askAs(s, bob, "servers.play", {{"game", "g-cat"}}).value("ok", false), "the list stops working in cat's game at once");
        check(!askAs(s, bob, "servers.play", {{"game", "g-ann"}}).value("ok", false), "...and keeps working in ann's");
        check(askAs(s, cat, "banlist.shared").value("lists", json::array()).empty(), "and it's no longer listed");
    }
    std::error_code ec;
    fs::remove_all(dir, ec);
    std::cout << (failures ? "SOME CHECKS FAILED\n" : "all good\n");
    return failures ? 1 : 0;
}
