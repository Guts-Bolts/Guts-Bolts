// "Play this game" under videos on the C++ server (ServerVideo.cpp; worker/test/video-game.test.mjs
// checks the website's): linking a public game by link or number, refusing private ones, changing it,
// and hiding it when the game stops being public.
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
    const fs::path dir = fs::temp_directory_path() / ("gb-vidgame-" + std::to_string(std::rand()) + std::to_string(Online::unixNow()));
    fs::create_directories(dir / "account");
    fs::create_directories(dir / "data");
    setenv("GB_ACCOUNT_DIR", (dir / "account").string().c_str(), 1);
    // Three things made by Guts (this test's own account): a public game, a friends-only game and a model.
    const long long t0 = Online::unixNow();
    ServerUtil::writeFile(dir / "data" / "assets.json",
        json{{"g-obby", {{"kind", "game"}, {"name", "Obby"}, {"creator", Account::id()}, {"created", t0}, {"num", 12}}},
             {"g-secret", {{"kind", "game"}, {"name", "Secret"}, {"creator", Account::id()}, {"created", t0}, {"num", 13}, {"meta", {{"access", "friends"}}}}},
             {"m-car", {{"kind", "model"}, {"name", "Car"}, {"creator", Account::id()}, {"created", t0}, {"num", 14}}}}.dump());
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
    const std::string mp4 = std::string("\0\0\0\x18" "ftypisom", 12) + std::string(3000, '\x07');
    auto sendFile = [&](const json& started) {
        const std::string up = started.value("upload", std::string());
        const std::string id = started["video"].value("id", std::string()), t = up.substr(up.find("?t=") + 3);
        return s.handle(json{{"op", "video.chunk"}, {"args", {{"id", id}, {"t", t}, {"at", 0}, {"data", Online::base64Encode(mp4)}, {"last", true}}}});
    };
    Other bob;
    check(ask(s, "hello", {{"name", "Guts"}}).value("ok", false), "Guts says hello");
    check(signUp(s, bob, "bob").value("ok", false), "bob signs up");

    // Things that aren't public games are turned away.
    for (const char* bad : {"g-secret", "#/game/13", "14", "#/library/14", "nope", "<script>", "https://x.com/games/999"})
        check(error(ask(s, "video.start", {{"title", "Run"}, {"size", mp4.size()}, {"game", bad}})).find("public game") != std::string::npos,
              std::string("not a public game: ") + bad);
    // A public game, by its link (the way people copy it).
    json r = ask(s, "video.start", {{"title", "My obby run"}, {"size", mp4.size()}, {"game", "https://gutsandbolts.net/app/#/game/12"}});
    check(r.value("ok", false), "a video starts with a game link: " + error(r));
    r = sendFile(r);
    check(r.value("ok", false), "it arrives: " + error(r));
    const std::string vid = r["video"].value("id", std::string());
    r = askAs(s, bob, "video.get", {{"id", vid}});
    check(r.value("ok", false) && r["video"]["game"].value("id", std::string()) == "g-obby" && r["video"]["game"].value("name", std::string()) == "Obby",
          "everyone sees the game under it");
    check(r["video"]["game"].value("by", std::string()) == "Guts", "with who made it");
    for (const char* ok : {"12", "g-obby", "/games/12", "#/game/12?tab=about", " 12 "}) {
        r = ask(s, "video.edit", {{"id", vid}, {"title", "My obby run"}, {"game", ok}});
        check(r.value("ok", false) && r["video"]["game"].value("id", std::string()) == "g-obby", std::string("read as the game: ") + ok);
    }
    r = ask(s, "video.edit", {{"id", vid}, {"title", "Renamed"}});
    check(r["video"].contains("game"), "an edit without `game` keeps it");
    r = ask(s, "video.edit", {{"id", vid}, {"title", "Renamed"}, {"game", ""}});
    check(r.value("ok", false) && !r["video"].contains("game"), "an empty box takes it off");
    ask(s, "video.edit", {{"id", vid}, {"title", "Renamed"}, {"game", "12"}});
    // The game goes friends-only: the button goes away (the link stays, for if it comes back).
    r = ask(s, "game.settings", {{"id", "g-obby"}, {"access", "friends"}});
    check(r.value("ok", false), "Guts makes the game friends-only: " + error(r));
    check(!askAs(s, bob, "video.get", {{"id", vid}}).at("video").contains("game"), "then it isn't shown under the video");
    ask(s, "game.settings", {{"id", "g-obby"}, {"access", "public"}});
    check(askAs(s, bob, "video.get", {{"id", vid}}).at("video").contains("game"), "and comes back when it's public again");

    server.reset();
    std::error_code ec;
    fs::remove_all(dir, ec);
    std::cout << (failures ? "\nFAILED: " + std::to_string(failures) + "\n" : "\nAll Play-this-game checks passed.\n");
    return failures ? 1 : 0;
}
