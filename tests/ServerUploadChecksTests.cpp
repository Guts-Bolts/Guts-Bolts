// C++ upload checks match worker/server.js: models must be JSON, accessories need their model
// (node), and faces must be real PNG files.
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

int main() {
    std::srand((unsigned)Online::unixNow() ^ (unsigned)getpid());
    const fs::path dir = fs::temp_directory_path() / ("gb-upchecks-" + std::to_string(std::rand()) + std::to_string(Online::unixNow()));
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
    auto b64 = [](const std::string& t) { return Online::base64Encode(t); };

    // Models must be JSON (Studio's model files), like the website server.
    json r = askAs(s, bob, "upload", {{"kind", "model"}, {"name", "Junk"}, {"data", b64("not a model at all")}});
    check(error(r) == "That isn't a Guts&Bolts model.", "a model that isn't one is turned away: " + error(r));
    r = askAs(s, bob, "upload", {{"kind", "model"}, {"name", "Crate"}, {"data", b64("{\"format\":\"gbmodel\",\"nodes\":[]}")}});
    check(r.value("ok", false), "a real model goes in: " + error(r));

    // Accessories need their model (node), like the website server.
    r = ask(s, "upload", {{"kind", "hat"}, {"name", "Empty hat"}, {"data", b64("{\"format\":\"gbaccessory\"}")}});
    check(error(r).find("isn't a Guts&Bolts accessory") != std::string::npos, "an accessory with no model is turned away: " + error(r));
    r = ask(s, "upload", {{"kind", "hat"}, {"name", "Hat"}, {"data", b64("{\"format\":\"gbaccessory\",\"node\":{\"kind\":\"Part\"}}")}});
    check(r.value("ok", false), "a real accessory goes in: " + error(r));

    // Faces must be real PNGs (the header and its size), not anything with "PNG" in bytes 1-3.
    r = ask(s, "upload", {{"kind", "face"}, {"name", "Fake"}, {"data", b64("xPNGxxxxxxxx")}});
    check(error(r).find("Faces must be .png") != std::string::npos, "a fake PNG face is turned away: " + error(r));
    const std::string png = "iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfFcSJAAAADUlEQVR42mP8z8BQDwAEhQGAhKmMIQAAAABJRU5ErkJggg==";
    r = ask(s, "upload", {{"kind", "face"}, {"name", "Smile"}, {"data", png}});
    check(r.value("ok", false), "a real PNG face goes in: " + error(r));

    server.reset();
    std::error_code ec;
    fs::remove_all(dir, ec);
    std::cout << (failures ? "FAILED " : "all good ") << failures << "\n";
    return failures ? 1 : 0;
}
