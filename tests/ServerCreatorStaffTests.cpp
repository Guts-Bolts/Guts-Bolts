// The C++ server's 0.8.4 creator and staff tools (worker/test/creator-dashboard.test.mjs,
// bulk-reports.test.mjs and live-chat-polish.test.mjs check the website's): page views and
// favourites over time, closing ticked reports together, and Live chat pins and reactions.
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
    const fs::path dir = fs::temp_directory_path() / ("gb-dash-" + std::to_string(std::rand()) + std::to_string(Online::unixNow()));
    fs::create_directories(dir / "account");
    fs::create_directories(dir / "data");
    setenv("GB_ACCOUNT_DIR", (dir / "account").string().c_str(), 1);
    // A game and a hat Guts made, for page views and favourites.
    ServerUtil::writeFile(dir / "data" / "assets.json", json{
        {"g-dash", {{"kind", "game"}, {"name", "Dash Game"}, {"creator", Account::id()}, {"created", Online::unixNow()}}},
        {"h-dash", {{"kind", "hat"}, {"name", "Dash Hat"}, {"creator", Account::id()}, {"created", Online::unixNow()}, {"price", 5}}}}.dump());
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
    auto item = [](const json& r, const std::string& id) {
        if (r.contains("items")) for (const json& x : r["items"]) if (x.value("id", std::string()) == id) return x;
        return json();
    };
    Other bob, cat;
    check(ask(s, "hello", {{"name", "Guts"}}).value("ok", false), "Guts says hello");
    check(signUp(s, bob, "bob").value("ok", false), "bob signs up");
    check(signUp(s, cat, "cat").value("ok", false), "cat signs up");

    // --- Creator dashboard: page views and favourites over time ---
    check(askAs(s, bob, "asset.view", {{"id", "g-dash"}}).value("counted", false), "bob's view counts");
    check(!askAs(s, bob, "asset.view", {{"id", "g-dash"}}).value("counted", true), "bob again today doesn't");
    check(askAs(s, cat, "asset.view", {{"id", "gb:g-dash"}}).value("counted", false), "cat's view counts");
    check(!ask(s, "asset.view", {{"id", "g-dash"}}).value("counted", true), "Guts's own view doesn't");
    check(!askAs(s, cat, "asset.view", {{"id", "nope"}}).value("ok", true), "nothing there, no view");
    check(askAs(s, bob, "item.favorite", {{"id", "h-dash"}, {"on", true}}).value("ok", false), "bob favourites the hat");
    check(askAs(s, bob, "item.favorite", {{"id", "h-dash"}, {"on", false}}).value("ok", false), "and takes it off");
    check(askAs(s, cat, "game.favorite", {{"id", "g-dash"}, {"on", true}}).value("ok", false), "cat favourites the game");
    json st = ask(s, "creator.stats");
    const json game = item(st, "g-dash"), hat = item(st, "h-dash");
    check(game["views30"].size() == 30 && game["views30"][29] == 2 && game["views60"] == 2, "the game had 2 views today: " + game.dump());
    check(game["favs30"][29] == 1 && game["unfavs30"][29] == 0, "and 1 new favourite");
    check(hat["favs30"][29] == 1 && hat["unfavs30"][29] == 1, "the hat: 1 on, 1 off");

    // --- Staff: closing ticked reports together ---
    check(askAs(s, bob, "report.send", {{"kind", "game"}, {"id", "g-dash"}, {"reason", "spam"}}).value("ok", false), "bob reports the game");
    check(askAs(s, cat, "report.send", {{"kind", "game"}, {"id", "g-dash"}, {"reason", "spam"}}).value("ok", false), "cat reports it too");
    check(askAs(s, cat, "report.send", {{"kind", "item"}, {"id", "h-dash"}, {"reason", "inappropriate"}}).value("ok", false), "cat reports the hat");
    json rep = ask(s, "admin.reports");
    check(rep["reports"].size() == 3, "3 open reports");
    json ids = json::array({rep["reports"][0]["id"], rep["reports"][2]["id"]});
    json r = ask(s, "admin.closeReports", {{"ids", ids}, {"outcome", "dismissed"}});
    check(r.value("ok", false) && r["closed"] == 3 && r["reports"].empty(), "closing 2 ticked closes all 3 (same-thing reports too): " + r.dump());
    check(error(ask(s, "admin.closeReports", {{"ids", ids}})).find("already closed") != std::string::npos, "nothing left to close");
    check(error(ask(s, "admin.closeReports", {{"ids", json::array()}})).find("Tick some") != std::string::npos, "nothing ticked");
    check(!askAs(s, bob, "admin.closeReports", {{"ids", ids}}).value("ok", true), "bob isn't staff");

    // --- Live chat: pin a line, quick reactions, badges ---
    r = ask(s, "stream.start", {{"title", "Dash build"}, {"cat", "gaming"}});
    check(r.value("ok", false), "Guts goes live: " + error(r));
    const std::string sid = r["stream"].value("id", std::string());
    json line = askAs(s, bob, "stream.chat", {{"id", sid}, {"text", "hi"}});
    ask(s, "stream.chat", {{"id", sid}, {"text", "welcome"}});
    const std::string cid = line["chat"].value("id", std::string());
    check(!askAs(s, cat, "stream.pin", {{"id", sid}, {"chat", cid}}).value("ok", true), "cat can't pin");
    r = ask(s, "stream.pin", {{"id", sid}, {"chat", cid}});
    check(r.value("ok", false) && r["stream"]["pin"].value("text", std::string()) == "hi", "the streamer pins bob's line");
    json got = askAs(s, cat, "stream.get", {{"id", sid}});
    check(got["stream"]["pin"].value("id", std::string()) == cid, "everyone sees the pin");
    check(got["chat"].size() == 2 && got["chat"][1].value("streamer", false) && !got["chat"][0].value("streamer", false), "the streamer's line has its badge");
    check(askAs(s, bob, "stream.unchat", {{"id", sid}, {"chat", cid}}).value("ok", false), "bob deletes his line");
    check(askAs(s, cat, "stream.get", {{"id", sid}})["stream"]["pin"].is_null(), "so it isn't pinned any more");
    check(askAs(s, bob, "stream.react", {{"id", sid}, {"kind", "heart"}})["reacts"]["heart"] == 1, "bob sends a heart");
    check(askAs(s, cat, "stream.react", {{"id", sid}, {"kind", "fire"}})["reacts"]["fire"] == 1, "cat sends fire");
    check(!askAs(s, cat, "stream.react", {{"id", sid}, {"kind", "poop"}}).value("ok", true), "only the 5 kinds");
    check(askAs(s, cat, "stream.get", {{"id", sid}})["stream"]["reacts"]["heart"] == 1, "watchers see the count");

    server.reset();
    std::error_code ec;
    fs::remove_all(dir, ec);
    std::cout << (failures ? "FAILED" : "PASSED") << " (" << failures << " failures)" << std::endl;
    return failures ? 1 : 0;
}
