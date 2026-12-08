// Game Jams on the C++ server (ServerJams.cpp; worker/test/game-jams.test.mjs checks the website's):
// staff start a jam, creators enter, players vote (one counted vote per device), results.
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
json readJson(const fs::path& p) { std::string s; ServerUtil::readFile(p, s); return json::parse(s, nullptr, false); }
} // namespace

int main() {
    std::srand((unsigned)Online::unixNow() ^ (unsigned)getpid());
    const fs::path dir = fs::temp_directory_path() / ("gb-jams-" + std::to_string(std::rand()) + std::to_string(Online::unixNow()));
    fs::create_directories(dir / "account");
    fs::create_directories(dir / "data");
    setenv("GB_ACCOUNT_DIR", (dir / "account").string().c_str(), 1);
    const long long now = Online::unixNow(), D = 86400, H = 3600;
    Other bob, cat, dan;
    ServerUtil::writeFile(dir / "data" / "assets.json", json{
        {"g-ice",  {{"kind", "game"}, {"name", "Ice Slide"}, {"creator", bob.id}, {"created", now}, {"meta", json::object()}}},
        {"g-lava", {{"kind", "game"}, {"name", "Lava Run"}, {"creator", cat.id}, {"created", now}, {"meta", json::object()}}},
        {"g-old",  {{"kind", "game"}, {"name", "Old One"}, {"creator", cat.id}, {"created", now - 9 * D}, {"meta", json::object()}}}}.dump());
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
    std::string jamId;
    {
        auto server = startServer();
        if (!server) { std::cout << "FAIL  couldn't start: " << err << "\n"; return 1; }
        GbServer& s = *server;
        check(ask(s, "hello", {{"name", "Guts"}}).value("ok", false), "Guts says hello");
        check(signUp(s, bob, "bob").value("ok", false), "bob signs up");
        check(signUp(s, cat, "cat").value("ok", false), "cat signs up");
        check(signUp(s, dan, "dan").value("ok", false), "dan signs up");
        check(!askAs(s, bob, "jam.make", {{"title", "Mine"}, {"theme", "x"}, {"start", now + H}, {"end", now + D}, {"voteEnd", now + 2 * D}}).value("ok", true), "only staff start a jam");
        check(error(ask(s, "jam.make", {{"title", "J"}, {"theme", "x"}, {"start", now + H}, {"end", now + D}, {"voteEnd", now + D + 60}})).find("at least an hour") != std::string::npos, "voting lasts an hour at least");
        json r = ask(s, "jam.make", {{"title", "Later Jam"}, {"theme", "Secret"}, {"start", now + D}, {"end", now + 3 * D}, {"voteEnd", now + 5 * D}});
        check(r.value("ok", false), "staff start a jam: " + error(r));
        const std::string later = r["jam"].value("id", std::string());
        check(askAs(s, bob, "jam.get", {{"id", later}})["jam"].value("theme", std::string("?")).empty(), "the theme is secret before it starts");
        check(askAs(s, bob, "calendar.get", {{"id", later}})["event"].value("jam", false), "the calendar shows it as a jam");
        check(askAs(s, bob, "calendar.get", {{"id", later}})["event"].value("official", false), "an official one");
        check(error(ask(s, "calendar.edit", {{"id", later}, {"title", "x"}, {"start", now + D}, {"end", now + 2 * D}})).find("own page") != std::string::npos, "the calendar won't change a jam");
        check(error(askAs(s, bob, "jam.submit", {{"id", later}, {"game", "g-ice"}})).find("hasn't started") != std::string::npos, "no entries before the start");
        r = ask(s, "jam.edit", {{"id", later}, {"title", "Later Jam"}, {"theme", "Snow"}, {"start", now + D}, {"end", now + 3 * D}, {"voteEnd", now + 6 * D}});
        check(r.value("ok", false) && r["jam"].value("theme", std::string()) == "Snow", "staff change a jam: " + error(r));

        r = ask(s, "jam.make", {{"title", "Winter Jam"}, {"theme", "Frozen"}, {"start", now - 1800}, {"end", now + D}, {"voteEnd", now + 2 * D}});
        jamId = r["jam"].value("id", std::string());
        check(askAs(s, bob, "jam.get", {{"id", jamId}})["jam"].value("theme", std::string()) == "Frozen", "the theme shows once it starts");
        check(error(askAs(s, bob, "jam.submit", {{"id", jamId}, {"game", "g-lava"}})).find("your own") != std::string::npos, "only your own game");
        check(error(askAs(s, cat, "jam.submit", {{"id", jamId}, {"game", "g-old"}})).find("after the jam started") != std::string::npos, "made during the jam");
        r = askAs(s, bob, "jam.submit", {{"id", jamId}, {"game", "g-ice"}});
        check(r.value("ok", false) && r["jam"].value("mine", std::string()) == "g-ice", "bob enters: " + error(r));
        check(askAs(s, cat, "jam.submit", {{"id", jamId}, {"game", "g-lava"}}).value("ok", false), "cat enters");
        check(error(askAs(s, dan, "jam.vote", {{"id", jamId}, {"game", "g-ice"}})).find("Voting starts") != std::string::npos, "no votes while making");
        check(askAs(s, dan, "jam.list")["jams"].size() == 2, "jam.list shows both");
        Other guest;
        check(askAs(s, guest, "hello", {{"name", ""}}).value("ok", false), "a guest says hello");
        check(askAs(s, guest, "jam.list")["jams"].size() == 2, "guests can see the jams");
        check(askAs(s, guest, "jam.get", {{"id", jamId}}).value("ok", false), "and open one");
        check(!askAs(s, guest, "jam.vote", {{"id", jamId}, {"game", "g-ice"}}).value("ok", true), "but not vote");
    }
    // Move the clock: voting is on, everyone is old enough and played the games, cat and dan share a device.
    {
        json cal = readJson(dir / "data" / "calendar.json");
        json& e = cal["events"][jamId];
        e["start"] = now - 8 * D; e["end"] = now - D; e["jam"]["voteEnd"] = now + 2 * D;
        ServerUtil::writeFile(dir / "data" / "calendar.json", cal.dump());
        json acc = readJson(dir / "data" / "accounts.json");
        for (auto& [id, u] : acc.items()) { u["created"] = now - 30 * D; u["played"] = json::array({"g-ice", "g-lava"}); }
        acc[cat.id]["farm"] = {{"dev", {"dev-home"}}, {"net", json::array()}, {"held", json::array()}};
        acc[dan.id]["farm"] = {{"dev", {"dev-home"}}, {"net", json::array()}, {"held", json::array()}};
        ServerUtil::writeFile(dir / "data" / "accounts.json", acc.dump());
    }
    {
        auto server = startServer();
        GbServer& s = *server;
        check(error(askAs(s, bob, "jam.vote", {{"id", jamId}, {"game", "g-ice"}})).find("own game") != std::string::npos, "not for your own game");
        check(error(askAs(s, bob, "jam.withdraw", {{"id", jamId}})).find("while the jam is on") != std::string::npos, "no taking it out while voting");
        json r = askAs(s, dan, "jam.vote", {{"id", jamId}, {"game", "g-ice"}});
        check(r.value("ok", false) && r["jam"].value("myVote", std::string()) == "g-ice", "dan votes: " + error(r));
        check(r["jam"]["results"].is_null() && r["jam"]["list"][0].count("votes") == 0, "no counts while voting");
        check(askAs(s, cat, "jam.vote", {{"id", jamId}, {"game", "g-ice"}}).value("ok", false), "cat votes too (same device as dan)");
        check(askAs(s, bob, "jam.vote", {{"id", jamId}, {"game", "g-lava"}}).value("ok", false), "bob votes");
    }
    {
        json cal = readJson(dir / "data" / "calendar.json");
        cal["events"][jamId]["jam"]["voteEnd"] = now - H;
        ServerUtil::writeFile(dir / "data" / "calendar.json", cal.dump());
    }
    {
        auto server = startServer();
        GbServer& s = *server;
        json r = askAs(s, dan, "jam.get", {{"id", jamId}});
        const json& res = r["jam"]["results"];
        check(r["jam"].value("stage", std::string()) == "over" && res.is_object(), "the results are out");
        check(res.value("counted", 0) == 2 && res.value("notCounted", 0) == 1, "cat's vote didn't count (same device as dan)");
        check(res["ranked"][0].value("id", std::string()) == "g-ice" && res["ranked"][0].value("votes", 0) == 1, "a tie goes to the first entry");
        check(error(askAs(s, dan, "jam.vote", {{"id", jamId}, {"game", "g-lava"}})).find("ended") != std::string::npos, "no votes after the end");
        check(askAs(s, dan, "jam.list", {{"when", "past"}})["jams"].size() == 1, "it's in the past jams");
    }
    check(readJson(dir / "data" / "accounts.json")[bob.id]["notes"].dump().find("won \\\"Winter Jam") != std::string::npos, "bob hears he won");
    std::error_code ec;
    fs::remove_all(dir, ec);
    std::cout << (failures ? "\nFAILED: " + std::to_string(failures) + "\n" : "\nAll game jam checks passed.\n");
    return failures ? 1 : 0;
}
