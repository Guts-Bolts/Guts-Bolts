// The C++ server's built-in games (worker/test/builtin-game-edits.test.mjs checks the website's):
// they belong to Guts (the staff account), which can publish its own changes from Studio, and
// those changes are kept when the server restarts or a newer copy is in the games folder.
// Uses Night Plaza from the games folder (put back as it was at the end).
#include "core/Account.h"
#include "core/Paths.h"
#include "online/Protocol.h"
#include "server/Server.h"
#include "server/ServerUtil.h"

#include <monocypher.h>

#include <cstdlib>
#include <fstream>
#include <iterator>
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
std::string readAll(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
}
void writeAll(const fs::path& p, const std::string& s) { std::ofstream(p, std::ios::binary) << s; }
std::string game(const std::string& extra) {
    return json{{"format", "gbscene"}, {"info", {{"title", "Night Plaza"}, {"description", "A chill night out."}}},
                {"nodes", json::array()}, {"extra", extra}}.dump();
}
std::string error(const json& r) { return r.value("error", std::string()); }
std::unique_ptr<GbServer> startServer(GbServer::Options opts, std::string& err) {
    for (int tries = 0; tries < 20; ++tries) {
        opts.port = 20000 + std::rand() % 40000;
        auto s = std::make_unique<GbServer>(opts);
        if (s->start(err)) return s;
    }
    return nullptr;
}
} // namespace

int main() {
    std::srand((unsigned)Online::unixNow() ^ (unsigned)getpid());
    const fs::path dir = fs::temp_directory_path() / ("gb-builtinedits-" + std::to_string(std::rand()) + std::to_string(Online::unixNow()));
    fs::create_directories(dir / "account");
    fs::create_directories(dir / "data");
    setenv("GB_ACCOUNT_DIR", (dir / "account").string().c_str(), 1);
    const fs::path file = Paths::gamesFolder() / "Night Plaza.gbscene";
    const bool hadFile = fs::exists(file);
    const std::string original = hadFile ? readAll(file) : std::string();
    writeAll(file, game("the first copy"));
    const std::string id = "game-night-plaza";

    GbServer::Options opts;
    opts.data = dir / "data";
    opts.official = Account::id();
    std::string err;
    auto server = startServer(opts, err);
    if (server) {
        Other bob;
        askAs(*server, bob, "hello", {{"name", "bob"}});
        check(!askAs(*server, bob, "update", {{"id", id}, {"data", Online::base64Encode(game("bob's"))}}).value("ok", true),
              "other people can't change a built-in game");
        json r = ask(*server, "update", {{"id", id}, {"data", Online::base64Encode(game("Guts's new sounds"))}, {"name", "Night Plaza Remix"}});
        check(r.value("ok", false), "Guts can publish changes to it (from Studio): " + error(r));
        server.reset();
        server = startServer(opts, err);   // (the server restarts)
    }
    if (server) {
        check(readAll(opts.data / "files" / id).find("Guts's new sounds") != std::string::npos, "a restart keeps Guts's changes");
        server.reset();
        writeAll(file, game("a fix from the repository"));   // (a newer copy comes with the server)
        server = startServer(opts, err);
    }
    if (server) {
        json r = ask(*server, "game.versions", {{"id", id}});
        check(r.value("ok", false) && r["versions"].size() >= 1, "Guts still sees its versions");
        json info = ask(*server, "asset.info", {{"id", id}});
        check(info.dump().find("Night Plaza Remix") != std::string::npos, "a newer built-in copy doesn't replace its name: " + error(info));
        const std::string live = readAll(opts.data / "files" / id);
        check(live.find("Guts's new sounds") != std::string::npos && live.find("a fix from the repository") == std::string::npos,
              "or what's in it");
        server.reset();
    }
    if (!server && !err.empty()) check(false, "the server starts: " + err);

    if (hadFile) writeAll(file, original); else fs::remove(file);
    std::error_code ec;
    fs::remove_all(dir, ec);
    std::cout << (failures ? "\nFAILED: " + std::to_string(failures) + "\n" : "\nAll built-in game checks passed.\n");
    return failures ? 1 : 0;
}
