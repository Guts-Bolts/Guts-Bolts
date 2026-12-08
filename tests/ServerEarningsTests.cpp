// The C++ server's creator earnings (worker/test/creator-earnings.test.mjs checks the website's):
// a sale shows its share and fee, passes count on their game once, and it's all kept.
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
    const fs::path dir = fs::temp_directory_path() / ("gb-earnings-" + std::to_string(std::rand()) + std::to_string(Online::unixNow()));
    fs::create_directories(dir / "account");
    fs::create_directories(dir / "data");
    setenv("GB_ACCOUNT_DIR", (dir / "account").string().c_str(), 1);
    // Things Guts made: a hat for 40 Bolts, a game with a 50 Bolt pass, and an old hat that sold
    // before fees were counted (21 Bolts earned yesterday, nothing else known).
    const std::string yesterday = Online::utcDay(Online::unixNow() - 86400);
    ServerUtil::writeFile(dir / "data" / "assets.json", json{
        {"h-earn", {{"kind", "hat"}, {"name", "Earning Hat"}, {"creator", Account::id()}, {"created", Online::unixNow()}, {"price", 40}}},
        {"g-earn", {{"kind", "game"}, {"name", "Pass Game"}, {"creator", Account::id()}, {"created", Online::unixNow()}}},
        {"p-vip", {{"kind", "gamepass"}, {"name", "VIP"}, {"creator", Account::id()}, {"created", Online::unixNow()}, {"price", 50},
                   {"meta", {{"game", "g-earn"}}}}},
        {"h-old", {{"kind", "hat"}, {"name", "Old Hat"}, {"creator", Account::id()}, {"created", Online::unixNow()}, {"price", 10},
                   {"sales", 3}, {"days", {{yesterday, {{"bolts", 21}}}}}}}}.dump());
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
    auto item = [](const json& r, const std::string& id) {
        if (r.contains("items")) for (const json& x : r["items"]) if (x.value("id", std::string()) == id) return x;
        return json();
    };
    Other bob, cat;
    {
        auto server = startServer();
        if (!server) { std::cout << "FAIL  couldn't start: " << err << "\n"; return 1; }
        GbServer& s = *server;
        check(ask(s, "hello", {{"name", "Guts"}}).value("ok", false), "Guts says hello");
        check(signUp(s, bob, "bob").value("ok", false), "bob signs up");
        check(signUp(s, cat, "cat").value("ok", false), "cat signs up");
        check(!askAs(s, bob, "creator.earnings").value("ok", true) || askAs(s, bob, "creator.earnings")["items"].empty(), "bob made nothing, so sees nothing");
        check(askAs(s, bob, "buy", {{"id", "h-earn"}}).value("ok", false), "bob buys the hat");
        check(askAs(s, cat, "buy", {{"id", "h-earn"}}).value("ok", false), "cat buys the hat");
        json r = askAs(s, bob, "buy", {{"id", "p-vip"}});
        check(r.value("ok", false), "bob buys the pass: " + error(r));
        r = ask(s, "creator.earnings");
        check(r.value("ok", false) && r["days"].size() == 30 && r["sharePercent"] == 70, "Guts sees the earnings page: " + error(r));
        const json hat = item(r, "h-earn"), game = item(r, "g-earn"), pass = item(r, "p-vip"), old = item(r, "h-old");
        check(hat["earned"] == 56 && hat["fees"] == 24 && hat["gross"] == 80 && hat["estimated"] == false, "the hat: 56 earned, 24 fee: " + hat.dump());
        check(hat["bolts30"][29] == 56 && hat["fees30Days"][29] == 24, "today's bars");
        check(pass["earned"] == 35 && pass["game"] == "g-earn", "the pass: 35 earned, on its game");
        check(game["earned"] == 35 && game["fees"] == 15, "the game adds up its pass");
        check(old["earned"] == 21 && old["fees"] == 9 && old["estimated"] == true, "the old hat's fee is worked out: " + old.dump());
        check(r["totals"]["earned"] == 56 + 35 + 21 && r["totals"]["fees"] == 24 + 15 + 9, "totals count the pass once: " + r["totals"].dump());
    }
    {
        auto server = startServer();
        if (!server) { std::cout << "FAIL  couldn't start again: " << err << "\n"; return 1; }
        GbServer& s = *server;
        json r = ask(s, "creator.earnings");
        check(item(r, "h-earn")["earned"] == 56 && item(r, "g-earn")["earned"] == 35, "lifetime totals are kept after a restart");
    }
    std::error_code ec;
    fs::remove_all(dir, ec);
    std::cout << (failures ? "\nFAILED: " + std::to_string(failures) + "\n" : "\nAll creator earnings checks passed.\n");
    return failures ? 1 : 0;
}
