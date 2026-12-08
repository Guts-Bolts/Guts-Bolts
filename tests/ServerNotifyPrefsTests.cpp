// The C++ server's notification settings (worker/test/notification-settings.test.mjs checks the
// website's): muted kinds of bell notes never arrive, some kinds can't be muted, and it's all kept.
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
    const fs::path dir = fs::temp_directory_path() / ("gb-notifyprefs-" + std::to_string(std::rand()) + std::to_string(Online::unixNow()));
    fs::create_directories(dir / "account");
    fs::create_directories(dir / "data");
    setenv("GB_ACCOUNT_DIR", (dir / "account").string().c_str(), 1);
    // A testers-only game made by Guts: picking a tester rings their bell (kind "testers").
    ServerUtil::writeFile(dir / "data" / "assets.json",
        json{{"g-obby", {{"kind", "game"}, {"name", "Obby"}, {"creator", Account::id()}, {"created", Online::unixNow()},
                         {"meta", {{"access", "testers"}}}}}}.dump());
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
    Other bob, cat;
    {
        auto server = startServer();
        if (!server) { std::cout << "FAIL  couldn't start: " << err << "\n"; return 1; }
        GbServer& s = *server;
        check(ask(s, "hello", {{"name", "Guts"}}).value("ok", false), "Guts says hello");
        check(signUp(s, bob, "bob").value("ok", false), "bob signs up");
        check(signUp(s, cat, "cat").value("ok", false), "cat signs up");
        json r = askAs(s, bob, "notes.prefs");
        check(r.value("ok", false) && r["groups"].size() == 6 && r["muted"].empty() && r["always"].size() >= 5, "bob sees the settings: " + error(r));
        r = askAs(s, bob, "notes.mute", {{"kind", "testers"}, {"muted", true}});
        check(r.value("ok", false) && r["muted"] == json::array({"testers"}), "bob mutes tester notes: " + error(r));
        r = askAs(s, bob, "notes.mute", {{"kind", "security"}, {"muted", true}});
        check(!r.value("ok", true) && error(r).find("can't be switched off") != std::string::npos, "security notes can't be muted");
        r = askAs(s, cat, "notes.mute", {{"muted", json::array({"sale", "security", "nonsense", "sale"})}});
        check(r.value("ok", false) && r["muted"] == json::array({"sale"}), "only real, mutable kinds are kept, once");
        check(ask(s, "game.addTester", {{"game", "g-obby"}, {"who", "bob"}}).value("ok", false), "Guts picks bob");
        check(ask(s, "game.addTester", {{"game", "g-obby"}, {"who", "cat"}}).value("ok", false), "Guts picks cat");
        check(askAs(s, bob, "notes.list").dump().find("picked you") == std::string::npos, "bob muted it, so no note");
        check(askAs(s, cat, "notes.list").dump().find("picked you") != std::string::npos, "cat didn't, so cat is told");
    }
    {
        auto server = startServer();
        if (!server) { std::cout << "FAIL  couldn't start again: " << err << "\n"; return 1; }
        GbServer& s = *server;
        json r = askAs(s, bob, "notes.prefs");
        check(r["muted"] == json::array({"testers"}), "bob's settings are kept after a restart");
        r = askAs(s, bob, "notes.mute", {{"muted", json::array()}});
        check(r.value("ok", false) && r["muted"].empty(), "bob turns everything back on");
    }
    std::error_code ec;
    fs::remove_all(dir, ec);
    std::cout << (failures ? "\nFAILED: " + std::to_string(failures) + "\n" : "\nAll notification settings checks passed.\n");
    return failures ? 1 : 0;
}
