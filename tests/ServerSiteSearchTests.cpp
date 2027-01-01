// Site search on the C++ server (ServerSiteSearch.cpp; worker/test/site-search.test.mjs checks the
// website's): one search.all finds games, items, people and groups, and never anything private.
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
    const fs::path dir = fs::temp_directory_path() / ("gb-sitesearch-" + std::to_string(std::rand()) + std::to_string(Online::unixNow()));
    fs::create_directories(dir / "account");
    fs::create_directories(dir / "data");
    setenv("GB_ACCOUNT_DIR", (dir / "account").string().c_str(), 1);
    const long long now = Online::unixNow();
    Other bob, cat, guest;
    auto asset = [&](const std::string& kind, const std::string& name, long long plays, json meta) {
        return json{{"kind", kind}, {"name", name}, {"creator", bob.id}, {"created", now}, {"plays", plays}, {"price", 0}, {"meta", meta}};
    };
    ServerUtil::writeFile(dir / "data" / "assets.json", json{
        {"g-1", asset("game", "Rocket Race", 10, json::object())},
        {"g-2", asset("game", "Race to the Rocket", 900, json::object())},
        {"g-3", asset("game", "Rocket Secret", 0, {{"access", "private"}})},
        {"g-4", asset("game", "Rocket Pending", 0, {{"review", "pending"}})},
        {"g-5", asset("game", "Rocket Exclusive", 0, {{"exclusive", true}})},
        {"h-1", asset("hat", "Rocket Hat", 0, json::object())},
        {"m-1", asset("model", "Rocket Model", 0, json::object())}}.dump());
    GbServer::Options opts;
    opts.data = dir / "data";
    opts.official = Account::id();
    std::string err;
    std::unique_ptr<GbServer> server;
    for (int tries = 0; tries < 20 && !server; ++tries) {
        opts.port = 20000 + std::rand() % 40000;
        auto s = std::make_unique<GbServer>(opts);
        if (s->start(err)) server = std::move(s);
    }
    if (!server) { std::cout << "FAIL  couldn't start: " << err << "\n"; return 1; }
    GbServer& s = *server;
    check(ask(s, "hello", {{"name", "Guts"}}).value("ok", false), "Guts says hello");
    check(signUp(s, bob, "rocketbob").value("ok", false), "bob signs up");
    check(signUp(s, cat, "cat").value("ok", false), "cat signs up");
    check(askAs(s, guest, "hello", {{"name", ""}}).value("ok", false), "a guest says hello");

    check(error(askAs(s, guest, "search.all", {{"q", "r"}})).find("2 letters") != std::string::npos, "at least 2 letters");
    json r = askAs(s, guest, "search.all", {{"q", "  ROCKET  "}});
    check(r.value("ok", false), "guests can search: " + error(r));
    check(r.value("q", std::string()) == "rocket", "the search is tidied up");
    auto group = [&](const std::string& kind) {
        for (const auto& g : r["groups"]) if (g.value("kind", std::string()) == kind) return g;
        return json::object();
    };
    json games = group("games");
    check(games.value("total", 0) == 2, "only the two public games (not private, pending or Exclusive): " + games.dump());
    check(games["results"].size() == 2 && games["results"][0].value("title", std::string()) == "Rocket Race", "starts-with beats more plays");
    check(games["results"][0].value("href", std::string()) == "#/game/1", "with a link to the game, by its number (an older text ID like g-1 isn't shown)");
    check(group("items").value("total", 0) == 1, "the hat is in the catalog results");
    check(r.dump().find("Rocket Model") == std::string::npos, "Library models aren't in site search");
    json people = group("people");
    check(people.value("total", 0) == 1 && people["results"][0].value("title", std::string()) == "rocketbob", "people by name");
    check(r["groups"][0].value("kind", std::string()) == "games", "games come first");

    r = askAs(s, cat, "search.all", {{"q", "race"}, {"each", 1}});
    check(group("games")["results"].size() == 1 && group("games").value("total", 0) == 2, "each caps the results, total says how many");

    std::cout << (failures ? "FAILED" : "ALL OK") << "\n";
    server.reset();
    std::error_code ec;
    fs::remove_all(dir, ec);
    return failures ? 1 : 0;
}
