// The C++ server's Assembly Line, the monthly rewards track (ServerAssemblyLine.cpp;
// worker/test/assembly-line.test.mjs checks the website's).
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
    const fs::path dir = fs::temp_directory_path() / ("gb-line-" + std::to_string(std::rand()) + std::to_string(Online::unixNow()));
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
    Other bob, guest;
    {
        auto server = startServer();
        if (!server) { std::cout << "FAIL  couldn't start: " << err << "\n"; return 1; }
        GbServer& s = *server;

        json r = askAs(s, guest, "line.get");
        check(r.value("ok", false), "a guest can look at the track");
        check(r["line"]["stations"] == 30 && r["line"]["list"].size() == 30, "30 stations");
        check(r["line"]["signedIn"] == false && r["line"]["ready"] == 0, "a guest has nothing to collect");
        check(r["line"]["list"][4]["club"]["need"] == "tbc" && r["line"]["list"][9]["club"]["need"] == "obc" && r["line"]["list"][0]["club"]["need"] == "bwc",
              "the Boltworks Line asks for Boltworks Club, Turbo every 5th and Overclocked every 10th");
        check(r["line"]["list"][29]["main"]["bolts"] == 100 && r["line"]["list"][29]["main"]["plaque"] == "gold", "station 30 gives 100 Bolts and the gold plaque");
        check(!askAs(s, guest, "line.collect").value("ok", true), "a guest can't collect");

        check(signUp(s, bob, "bobline").value("ok", false), "bob signs up");
        r = askAs(s, bob, "line.get");
        check(r["line"]["xp"] == 0 && r["line"]["station"] == 0, "bob starts the run at 0");
        check(askAs(s, bob, "line.get", {{"xp", 5000}})["line"]["xp"] == 0, "the request can't send XP");
        check(askAs(s, bob, "bolts.daily").value("ok", false), "bob claims the daily reward");
        r = askAs(s, bob, "line.get");
        check(r["line"]["xp"] == 20, "the daily XP moves bob along the line too");
        check(error(askAs(s, bob, "line.collect")).rfind("Reach station 1 first", 0) == 0, "nothing to collect before station 1");
        check(error(askAs(s, bob, "line.collect", {{"lane", "main"}, {"station", 3}})).find("haven't reached station 3") != std::string::npos, "can't collect a station ahead");
        check(error(askAs(s, bob, "line.collect", {{"lane", "gold"}})) == "Pick the main line or the Boltworks Line.", "a made-up lane is refused");
        check(error(askAs(s, bob, "line.collect", {{"lane", "main"}, {"station", 31}})) == "There are 30 stations.", "a made-up station is refused");
    }
    {
        auto server = startServer();
        if (!server) { std::cout << "FAIL  couldn't restart: " << err << "\n"; return 1; }
        json r = askAs(*server, bob, "line.get");
        check(r["line"]["xp"] == 20, "the line is kept with the account after a restart");
    }
    std::error_code ec;
    fs::remove_all(dir, ec);
    std::cout << (failures ? "FAILED\n" : "all good\n");
    return failures ? 1 : 0;
}
