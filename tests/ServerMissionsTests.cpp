// The C++ server's missions and Library licenses
// (worker/test/missions-licenses.test.mjs checks the website's).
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
bool has(const std::string& s, const std::string& part) { return s.find(part) != std::string::npos; }
json signUp(GbServer& s, Other& who, const std::string& name) {
    return askAs(s, who, "account.signup", {{"username", name}, {"salt", Account::randomHex(16)}, {"auth", Account::randomHex(32)},
                                            {"key", Account::backupKey(Account::randomHex(32))}});
}
std::string b64(const std::string& s) { return Online::base64Encode(s); }
} // namespace

int main() {
    std::srand((unsigned)Online::unixNow() ^ (unsigned)getpid());
    const fs::path dir = fs::temp_directory_path() / ("gb-missions-" + std::to_string(std::rand()) + std::to_string(Online::unixNow()));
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

    // Picking missions is stable, and the hash is the website's (worker/missions.js fnv).
    check(GbServer::discoverHash("a") == 0xe40c292cu, "FNV-1a hash");
    const json a = GbServer::pickMissions(false, "5:2026-12-15", 3);
    check(a.size() == 3 && a == GbServer::pickMissions(false, "5:2026-12-15", 3), "the same picks for the same day");
    const json other = GbServer::pickMissions(false, "5:2026-12-15", 1, a);
    check(other.size() == 1 && std::find(a.begin(), a.end(), other[0]) == a.end(), "skip leaves those out");
    check(GbServer::isLicense("credit") && !GbServer::isLicense("steal"), "license keys");

    Other bob, cat;
    std::string modelId;
    {
        auto server = startServer();
        if (!server) { std::cout << "FAIL  couldn't start: " << err << std::endl; return 1; }
        GbServer& s = *server;
        check(ask(s, "hello", {{"name", "Guts"}}).value("ok", false), "Guts says hello");
        check(signUp(s, bob, "bob").value("ok", false), "bob signs up");
        check(signUp(s, cat, "cat").value("ok", false), "cat signs up");

        // ---- licenses
        json r = askAs(s, bob, "upload", {{"kind", "model"}, {"name", "Tree"}, {"data", b64("{\"nodes\":[]}")},
                                          {"meta", {{"license", "credit"}, {"howto", "Drop it in and scale it."}}}});
        check(r.value("ok", false), "bob uploads a model with a license: " + error(r));
        modelId = r["asset"].value("id", std::string());
        check(r["asset"]["meta"].value("license", std::string()) == "credit" && r["asset"]["meta"].value("howto", std::string()) == "Drop it in and scale it.",
              "the license and note are kept");
        r = askAs(s, bob, "upload", {{"kind", "model"}, {"name", "Rock"}, {"data", b64("{\"nodes\":[]}")}, {"meta", {{"license", "steal-it"}}}});
        check(r.value("ok", false) && !r["asset"]["meta"].contains("license"), "unknown licenses are dropped");
        check(has(error(askAs(s, cat, "asset.license", {{"id", modelId}, {"license", "use"}})), "Only its creator"), "only the creator");
        r = askAs(s, bob, "asset.license", {{"id", modelId}, {"license", "look"}, {"howto", ""}});
        check(r.value("ok", false) && r["asset"]["meta"].value("license", std::string()) == "look" && !r["asset"]["meta"].contains("howto"), "changed later");
        check(has(error(askAs(s, bob, "asset.license", {{"id", modelId}, {"license", "bogus"}})), "Pick one"), "known licenses only");
        check(has(error(askAs(s, bob, "asset.license", {{"id", modelId}, {"howto", std::string(1001, 'x')}})), "under 1000"), "note length");
        check(ask(s, "asset.license", {{"id", modelId}, {"license", "use"}}).value("ok", false), "staff can fix one");

        // ---- missions
        r = askAs(s, cat, "missions.get");
        check(r.value("ok", false) && r["daily"]["items"].size() == 3 && r["weekly"]["items"].size() == 2 && r["daily"].value("swaps", 0) == 1,
              "cat gets 3 daily and 2 weekly missions: " + error(r));
        const std::string first = r["daily"]["items"][0].value("key", std::string()), second = r["daily"]["items"][1].value("key", std::string());
        r = askAs(s, cat, "missions.swap", {{"key", second}});
        check(r.value("ok", false) && r["daily"]["items"][0]["key"] == first && r["daily"]["items"][1]["key"] != second && r["daily"].value("swaps", 1) == 0,
              "one swap: " + error(r));
        check(has(error(askAs(s, cat, "missions.swap", {{"key", first}})), "already swapped"), "only one a day");
        check(has(error(askAs(s, cat, "missions.swap", {{"key", "nope"}})), "isn't one of your missions"), "only your own");
        check(askAs(s, cat, "missions.set", {{"hidden", true}}).value("hidden", false), "the box can be hidden");
        // Upload counts toward bob's weekly "upload" mission if he has it: check the reply says so.
        r = askAs(s, bob, "missions.get");
        bool hasUpload = false;
        for (const auto& m : r["weekly"]["items"]) if (m.value("key", std::string()) == "upload") hasUpload = m.value("done", false);
        bool weeklyUpload = false;
        for (const auto& m : r["weekly"]["items"]) if (m.value("key", std::string()) == "upload") weeklyUpload = true;
        check(!weeklyUpload || hasUpload, "an upload this week finished the upload mission");
    }
    {
        auto server = startServer();
        if (!server) { std::cout << "FAIL  couldn't start again: " << err << std::endl; return 1; }
        GbServer& s = *server;
        json r = askAs(s, bob, "missions.get");
        check(r.value("ok", false), "missions after a restart");
        check(askAs(s, cat, "missions.get").value("hidden", false), "hidden stays hidden");
    }
    std::error_code ec;
    fs::remove_all(dir, ec);
    std::cout << (failures ? "\nFAILED: " + std::to_string(failures) + "\n" : "\nAll mission and license checks passed.\n");
    return failures ? 1 : 0;
}
