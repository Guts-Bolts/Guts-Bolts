// The C++ server's player feedback for games (worker/test/game-feedback.test.mjs checks the website's).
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
    const fs::path dir = fs::temp_directory_path() / ("gb-feedback-" + std::to_string(std::rand()) + std::to_string(Online::unixNow()));
    fs::create_directories(dir / "account");
    fs::create_directories(dir / "data");
    setenv("GB_ACCOUNT_DIR", (dir / "account").string().c_str(), 1);
    // A public game made by Guts.
    ServerUtil::writeFile(dir / "data" / "assets.json",
        json{{"g-obby", {{"kind", "game"}, {"name", "Obby"}, {"creator", Account::id()}, {"created", Online::unixNow()}, {"meta", json::object()}}}}.dump());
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
        if (!server) { std::cout << "FAIL  couldn't start: " << err << std::endl; return 1; }
        GbServer& s = *server;
        check(ask(s, "hello", {{"name", "Guts"}}).value("ok", false), "Guts says hello");
        check(signUp(s, bob, "bob").value("ok", false), "bob signs up");
        check(signUp(s, cat, "cat").value("ok", false), "cat signs up");
        json r = askAs(s, bob, "feedback.send", {{"game", "g-obby"}, {"kind", "bug"}, {"text", "I fell through the floor."}});
        check(r.value("ok", false), "bob sends a bug report: " + error(r));
        r = askAs(s, bob, "feedback.send", {{"game", "g-obby"}, {"kind", "bug"}, {"text", "Still falling."}});
        check(error(r).find("Wait a few minutes") != std::string::npos, "one per game every few minutes");
        r = askAs(s, cat, "feedback.send", {{"game", "g-obby"}, {"kind", "rant"}, {"text", "hello there"}});
        check(error(r).find("Pick what it is") != std::string::npos, "only bug, idea or other");
        r = askAs(s, cat, "feedback.send", {{"game", "g-obby"}, {"kind", "idea"}, {"text", "x"}});
        check(error(r).find("Write a little more") != std::string::npos, "too short");
        check(askAs(s, cat, "feedback.send", {{"game", "g-obby"}, {"kind", "idea"}, {"text", "Add a racing mode!"}}).value("ok", false), "cat sends an idea");
        r = ask(s, "feedback.send", {{"game", "g-obby"}, {"kind", "idea"}, {"text", "my own game"}});
        check(error(r).find("your own game") != std::string::npos, "not for your own game");
        int rang = 0;
        const json notes = ask(s, "notes.list");
        for (const json& n : notes["notes"]) if (n.value("kind", std::string()) == "feedback") ++rang;
        check(rang == 1, "the creator's bell rang once");
        r = askAs(s, bob, "feedback.list", {{"game", "g-obby"}});
        check(error(r).find("Only the game's creator") != std::string::npos, "players can't read the inbox");
        r = ask(s, "feedback.list", {{"game", "g-obby"}});
        check(r.value("ok", false) && r["items"].size() == 2 && r["items"][0]["kind"] == "idea" && r["items"][1]["by"]["name"] == "bob",
              "the creator reads it, newest first: " + error(r));
        check(r["counts"] == json({{"open", 2}, {"done", 0}, {"bug", 1}, {"idea", 1}, {"other", 0}}), "counts: " + r["counts"].dump());
        const std::string id = r["items"][1].value("id", std::string());
        r = ask(s, "feedback.mark", {{"game", "g-obby"}, {"id", id}});
        check(r.value("ok", false) && r["item"]["done"] == true, "marked done");
        check(ask(s, "feedback.list", {{"game", "g-obby"}})["items"].size() == 1, "done ones leave the open list");
        check(ask(s, "feedback.list", {{"game", "g-obby"}, {"show", "done"}})["items"].size() == 1, "and show under done");
    }
    {
        auto server = startServer();
        if (!server) { std::cout << "FAIL  couldn't start again: " << err << std::endl; return 1; }
        GbServer& s = *server;
        json r = ask(s, "feedback.list", {{"game", "g-obby"}, {"show", "all"}});
        check(r["items"].size() == 2, "kept after a restart");
        const std::string id = r["items"][0].value("id", std::string());
        check(ask(s, "feedback.delete", {{"game", "g-obby"}, {"id", id}}).value("ok", false), "the creator deletes one");
        check(error(ask(s, "feedback.delete", {{"game", "g-obby"}, {"id", id}})).find("already gone") != std::string::npos, "gone");
    }
    std::error_code ec;
    fs::remove_all(dir, ec);
    std::cout << (failures ? "\nFAILED: " + std::to_string(failures) + "\n" : "\nAll game feedback checks passed.\n");
    return failures ? 1 : 0;
}
