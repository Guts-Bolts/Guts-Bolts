// Uploads can't bring their own server-only extra information (kServerMeta in Server.cpp;
// worker/test/upload-meta-guard.test.mjs checks the website server and that both lists match).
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
} // namespace
std::string model(const std::string& name) {
    return Online::base64Encode(json{{"format", "gbmodel"}, {"nodes", json::array({{{"id", 1}, {"name", name}, {"kind", "Part"}}})}}.dump());
}

int main() {
    std::srand((unsigned)Online::unixNow() ^ (unsigned)getpid());
    const fs::path dir = fs::temp_directory_path() / ("gb-upmeta-" + std::to_string(std::rand()) + std::to_string(Online::unixNow()));
    fs::create_directories(dir / "account");
    fs::create_directories(dir / "data");
    setenv("GB_ACCOUNT_DIR", (dir / "account").string().c_str(), 1);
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
    Other bob;
    check(ask(s, "hello", {{"name", "Guts"}}).value("ok", false), "Guts says hello");
    check(signUp(s, bob, "bob").value("ok", false), "bob signs up");

    // Staff make a prize nobody else owns.
    json r = ask(s, "upload", {{"kind", "model"}, {"name", "Prize"}, {"data", model("Prize")}, {"access", "public"}});
    check(r.value("ok", false), "staff upload a prize: " + error(r));
    const std::string prize = r["asset"].value("id", std::string());

    // bob uploads a model whose extra information claims to be a featured, rated, club gift box
    // that opened a long time ago and gives the prize.
    json meta = {{"giftItem", prize}, {"offsaleAt", 1}, {"featured", 1}, {"rating", "everyone"}, {"clubGift", "bwc"},
                 {"award", "email"}, {"limitedType", "limited"}, {"favorites", 9999}, {"privatePrice", 999999},
                 {"exclusive", true}, {"promoOnly", true}, {"lyreto", "https://example.com/"}, {"group", "1"}};
    r = askAs(s, bob, "upload", {{"kind", "model"}, {"name", "Box"}, {"data", model("Box")}, {"meta", meta}});
    check(r.value("ok", false), "bob's upload still goes through: " + error(r));
    const std::string box = r["asset"].value("id", std::string());

    // Any request opens gift boxes that are due (Server.cpp handle -> openGiftBoxes).
    r = askAs(s, bob, "asset.info", {{"id", prize}});
    check(r.value("ok", false), "bob can look at the prize: " + error(r));
    check(!r.value("owned", true), "bob did not get the prize from his fake gift box");
    r = askAs(s, bob, "asset.info", {{"id", box}});
    check(r.value("ok", false), "bob can look at his box: " + error(r));
    const json& a = r["asset"];
    check(!a.contains("featured"), "not featured");
    check(a.value("rating", std::string()).empty(), "no content rating without the questionnaire");
    check(!a.contains("gift"), "not a gift box");
    check(!a.contains("clubGift"), "not a Boltworks Club item");
    check(!a.contains("lyreto"), "no unchecked Lyreto link");

    server.reset();
    std::error_code ec;
    fs::remove_all(dir, ec);
    std::cout << (failures ? "FAILED " : "all good ") << failures << "\n";
    return failures ? 1 : 0;
}
