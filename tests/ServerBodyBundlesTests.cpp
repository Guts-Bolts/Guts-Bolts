// The C++ server's body bundles (assets/bundles/body-bundles.gbitems, made by
// tools/make_body_bundles.py; worker/test/body-bundles.test.mjs checks the website's): both
// servers put the same eight bundles in the catalog, each with its whole body.
#include "core/Account.h"
#include "online/Protocol.h"
#include "server/Server.h"
#include "server/ServerUtil.h"

#include <fstream>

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
json askAs(GbServer& s, Other& who, const std::string& op, const json& args = json::object()) {
    const long long t = Online::unixNow();
    const std::string nonce = Account::randomHex(8);
    json req = {{"op", op}, {"account", who.id}, {"time", t}, {"nonce", nonce}, {"args", args},
                {"sig", who.sign(Online::requestText(op, who.id, t, nonce, args))}};
    return s.handle(req);
}
std::string error(const json& r) { return r.value("error", std::string()); }
// The official account (staff): the one opts.official names.
json staffAsk(GbServer& s, const std::string& op, const json& args = json::object()) {
    const long long t = Online::unixNow();
    const std::string nonce = Account::randomHex(8);
    json req = {{"op", op}, {"account", Account::id()}, {"time", t}, {"nonce", nonce}, {"args", args},
                {"sig", Account::sign(Online::requestText(op, Account::id(), t, nonce, args))}};
    return s.handle(req);
}
json signUp(GbServer& s, Other& who, const std::string& name) {
    return askAs(s, who, "account.signup", {{"username", name}, {"salt", Account::randomHex(16)}, {"auth", Account::randomHex(32)},
                                            {"key", Account::backupKey(Account::randomHex(32))}});
}
} // namespace

int main() {
    std::srand((unsigned)Online::unixNow() ^ (unsigned)getpid());
    const fs::path dir = fs::temp_directory_path() / ("gb-bodies-" + std::to_string(std::rand()) + std::to_string(Online::unixNow()));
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
    check(signUp(s, bob, "bobbodies").value("ok", false), "bob signs up");
    const char* ids[] = {"item-body-sea-dog", "item-body-heavyweight", "item-body-block-pal", "item-body-round-buddy",
                         "item-body-noodle", "item-body-iron-guard", "item-body-robo-frame", "item-body-mystic-robe"};
    int good = 0;
    for (const char* id : ids) {
        json r = askAs(s, bob, "asset.info", {{"id", id}});
        const json a = r.value("asset", json::object());
        const bool listed = r.value("ok", false) && a.value("kind", std::string()) == "bundle" && a.value("price", 0LL) >= 100;
        json g = askAs(s, bob, "get", {{"id", id}});
        std::string data;
        Online::base64Decode(g.value("data", std::string()), data);
        const json file = json::parse(data, nullptr, false);
        json body;
        const bool whole = file.is_object() && file.value("format", std::string()) == "gbbundle" && file.contains("body") &&
                           Online::bundleBody(file["body"], body).empty() && body.size() == 5 && !body.contains("Head");
        if (listed && whole) ++good;
        else std::cout << "      " << id << ": " << r.dump().substr(0, 200) << "\n";
    }
    check(good == 8, "the catalog has all eight body bundles, each with a whole body that passes the bundle checks (" + std::to_string(good) + ")");
    json r = askAs(s, bob, "asset.info", {{"id", "item-body-sea-dog"}});
    check(r["asset"].value("name", std::string()) == "Salty Sea Dog", "with their names");
    server.reset();
    std::error_code ec;
    fs::remove_all(dir, ec);
    std::cout << (failures ? "FAILED" : "all passed") << "\n";
    return failures ? 1 : 0;
}
