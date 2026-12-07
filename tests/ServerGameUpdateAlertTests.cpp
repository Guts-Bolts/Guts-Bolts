// Game update alerts on the C++ server (gameUpdateAlert in ServerExtras.cpp; worker/test/
// game-update-alerts.test.mjs checks the website's): when a game's creator posts an update
// note, everyone who favourited the game gets a note on the bell. Requests are signed like
// the apps sign them.
#include "core/Account.h"
#include "online/Protocol.h"
#include "server/Server.h"
#include "server/ServerUtil.h"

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
json ask(GbServer& s, const std::string& op, const json& args = json::object()) {
    const long long t = Online::unixNow();
    const std::string nonce = Account::randomHex(8);
    json req = {{"op", op}, {"account", Account::id()}, {"time", t}, {"nonce", nonce}, {"args", args},
                {"sig", Account::sign(Online::requestText(op, Account::id(), t, nonce, args))}};
    return s.handle(req);
}
json updateNotes(GbServer& s) {
    json out = json::array();
    for (const json& x : ask(s, "notes.list").value("notes", json::array()))
        if (x.value("kind", std::string()) == "gameupdate") out.push_back(x);
    return out;
}
} // namespace

int main() {
    std::srand((unsigned)Online::unixNow() ^ (unsigned)getpid());
    const fs::path dir = fs::temp_directory_path() / ("gb-gameupdates-" + std::to_string(std::rand()) + std::to_string(Online::unixNow()));
    fs::create_directories(dir / "account");
    fs::create_directories(dir / "data");
    setenv("GB_ACCOUNT_DIR", (dir / "account").string().c_str(), 1);
    // One game, made by Guts (this test's own account, #1 and staff).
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

    // Keep Guts's key so we can switch back to the creator later.
    const std::string gutsLock = Account::randomHex(32), gutsKey = Account::backupKey(gutsLock);
    check(ask(s, "game.favorite", {{"id", "g-obby"}}).value("ok", false), "the creator favourites their own game");

    // Bob signs up and favourites the game.
    Account::newKey();
    const std::string bobLock = Account::randomHex(32), bobKey = Account::backupKey(bobLock);
    json r = ask(s, "account.signup", {{"username", "bob"}, {"salt", Account::randomHex(16)},
                                       {"auth", Account::randomHex(32)}, {"key", bobKey}});
    check(r.value("ok", false), "bob signs up");
    check(ask(s, "game.favorite", {{"id", "g-obby"}}).value("ok", false), "bob favourites the game");
    check(!ask(s, "gamelog.post", {{"id", "g-obby"}, {"title", "Hacked"}}).value("ok", false), "bob can't post its updates");

    Account::restoreKey(gutsLock, gutsKey);
    check(ask(s, "gamelog.post", {{"id", "g-obby"}, {"title", "Winter map"}, {"text", "Snow."}}).value("ok", false), "the creator posts an update");
    check(updateNotes(s).empty(), "the person who posted it isn't rung");
    Account::restoreKey(bobLock, bobKey);
    json notes = updateNotes(s);
    check(notes.size() == 1, "bob gets one note");
    check(!notes.empty() && notes[0].value("text", std::string()) == "Obby has a new update: Winter map", "...saying what's new");
    check(!notes.empty() && notes[0].value("about", std::string()) == "g-obby", "...about the game");

    ask(s, "game.favorite", {{"id", "g-obby"}, {"on", false}});
    Account::restoreKey(gutsLock, gutsKey);
    ask(s, "gamelog.post", {{"id", "g-obby"}, {"title", "Bug fixes"}});
    Account::restoreKey(bobLock, bobKey);
    check(updateNotes(s).size() == 1, "after un-favouriting, no more notes");

    server.reset();
    std::error_code ec;
    fs::remove_all(dir, ec);
    std::cout << (failures ? "server game update alert tests FAILED\n" : "server game update alert tests passed\n");
    return failures ? 1 : 0;
}
