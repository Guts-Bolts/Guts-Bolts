// The C++ server's @mentions (worker/test/mentions.test.mjs checks the website's): @name in a forum
// post or a game comment rings that person, with the same limits.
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
    const fs::path dir = fs::temp_directory_path() / ("gb-mentions-" + std::to_string(std::rand()) + std::to_string(Online::unixNow()));
    fs::create_directories(dir / "account");
    fs::create_directories(dir / "data");
    setenv("GB_ACCOUNT_DIR", (dir / "account").string().c_str(), 1);
    // A public game made by Guts, for comments.
    ServerUtil::writeFile(dir / "data" / "assets.json",
        json{{"g-obby", {{"kind", "game"}, {"name", "Obby"}, {"creator", Account::id()}, {"created", Online::unixNow()}, {"meta", json::object()}}}}.dump());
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
    auto mentions = [&](Other& who) {
        int n = 0;
        for (const json& x : askAs(s, who, "notes.list").value("notes", json::array())) if (x.value("kind", std::string()) == "mention") ++n;
        return n;
    };
    auto lastAbout = [&](Other& who) {
        for (const json& x : askAs(s, who, "notes.list").value("notes", json::array()))
            if (x.value("kind", std::string()) == "mention") return x.value("about", std::string());
        return std::string();
    };

    // The names: real mentions only, each once, at most 5.
    check(GbServer::mentionNames("hey @Bob and @amy, also @bob again") == std::vector<std::string>({"bob", "amy"}), "names: each once, lower case");
    check(GbServer::mentionNames("mail bob@mail.com").empty(), "an email isn't a mention");
    check(GbServer::mentionNames("@ab @thisnameiswaytoolongforus").empty(), "too short and too long aren't mentions");
    check(GbServer::mentionNames("(@amy) \"@cat\"") == std::vector<std::string>({"amy", "cat"}), "after brackets and quotes");
    check(GbServer::mentionNames("@aaa @bbb @ccc @ddd @eee @fff @ggg").size() == GbServer::kMaxMentions, "at most 5");

    check(ask(s, "hello", {{"name", "Guts"}}).value("ok", false), "Guts says hello");
    Other bob, cat, dan;
    check(signUp(s, bob, "bob").value("ok", false), "bob signs up");
    check(signUp(s, cat, "cat").value("ok", false), "cat signs up");
    check(signUp(s, dan, "dan").value("ok", false), "dan signs up");

    json r = askAs(s, cat, "forum.post", {{"board", "offtopic"}, {"title", "Team up"}, {"text", "Anyone? @bob @cat @nobody"}});
    check(r.value("ok", false), "cat posts a thread: " + error(r));
    const std::string tid = r.contains("thread") ? r["thread"].value("id", std::string()) : std::string();
    check(mentions(bob) == 1 && lastAbout(bob) == "forum/t/" + tid, "bob is rung, and the note opens the thread");
    check(mentions(cat) == 0, "mentioning yourself rings nobody");
    r = askAs(s, dan, "forum.reply", {{"thread", tid}, {"text", "@cat @bob sure!"}});
    check(r.value("ok", false), "dan replies: " + error(r));
    check(mentions(cat) == 0, "the starter gets the reply note, not a second one");
    check(mentions(bob) == 2, "bob is rung again");

    check(askAs(s, bob, "block.add", {{"user", dan.id}}).value("ok", false), "bob blocks dan");
    check(askAs(s, cat, "notes.mute", {{"kind", "mention"}, {"muted", true}}).value("ok", false), "cat mutes mentions");
    r = askAs(s, dan, "comments.post", {{"game", "g-obby"}, {"text", "@bob @cat look"}});
    check(r.value("ok", false), "dan comments: " + error(r));
    check(mentions(bob) == 2, "bob blocked dan, so no note");
    check(mentions(cat) == 0, "cat muted mentions");
    r = askAs(s, cat, "comments.post", {{"game", "g-obby"}, {"text", "hi @bob @guts"}});
    check(r.value("ok", false), "cat comments: " + error(r));
    check(mentions(bob) == 3 && lastAbout(bob) == "game/g-obby", "a comment rings bob and opens the game");
    check(ask(s, "notes.list").dump().find("mentioned you") == std::string::npos, "the creator gets the comment note instead");

    server.reset();
    std::error_code ec;
    fs::remove_all(dir, ec);
    std::cout << (failures ? "\nFAILED: " + std::to_string(failures) + "\n" : "\nAll mention checks passed.\n");
    return failures ? 1 : 0;
}
