// The C++ server's Supporters and hiring board (worker/test/creator-subscriptions.test.mjs and
// hiring-board.test.mjs check the website's).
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
    const fs::path dir = fs::temp_directory_path() / ("gb-creators-" + std::to_string(std::rand()) + std::to_string(Online::unixNow()));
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
    auto bolts = [](GbServer& s, Other& who) { return askAs(s, who, "ping")["me"].value("bolts", -1LL); };
    Other ann, bob, cat;
    std::string annId, jobId;
    long long bobBolts = -1;
    {
        auto server = startServer();
        if (!server) { std::cout << "FAIL  couldn't start: " << err << std::endl; return 1; }
        GbServer& s = *server;
        check(ask(s, "hello", {{"name", "Guts"}}).value("ok", false), "Guts says hello");
        check(signUp(s, ann, "ann").value("ok", false), "ann signs up");
        check(signUp(s, bob, "bob").value("ok", false), "bob signs up");
        check(signUp(s, cat, "cat").value("ok", false), "cat signs up");
        annId = ann.id;
        const long long bob0 = bolts(s, bob), ann0 = bolts(s, ann);
        // --- Supporters ---
        check(error(askAs(s, bob, "sub.join", {{"creator", ann.id}})).find("isn't taking supporters") != std::string::npos, "not open yet");
        check(error(askAs(s, ann, "sub.setup", {{"price", 5}})).find("from 10 to 5000") != std::string::npos, "price too low");
        json r = askAs(s, ann, "sub.setup", {{"price", 50}, {"perk", "Shout-outs"}, {"thanks", "Secret word: bolts"}});
        check(r.value("ok", false) && r["setup"]["price"] == 50 && r["setup"]["open"] == true, "ann takes supporters: " + error(r));
        r = askAs(s, cat, "sub.info", {{"creator", ann.id}});
        check(r.value("ok", false) && r["supporters"] == 0 && !r.contains("thanks"), "no thank-you note for non-supporters");
        check(error(askAs(s, ann, "sub.join", {{"creator", ann.id}})).find("yourself") != std::string::npos, "not yourself");
        r = askAs(s, bob, "sub.join", {{"creator", ann.id}});
        check(r.value("ok", false) && r["supporters"] == 1 && r["mine"]["active"] == true && r.value("thanks", std::string()) == "Secret word: bolts",
              "bob supports ann: " + error(r));
        check(bolts(s, bob) == bob0 - 50, "bob paid 50");
        check(bolts(s, ann) == ann0 + 35, "ann got 70% (35)");
        check(error(askAs(s, bob, "sub.join", {{"creator", ann.id}})).find("already support") != std::string::npos, "only once a month");
        r = askAs(s, ann, "sub.mine");
        check(r["active"] == 1 && r["earned"] == 35 && r["supporters"][0]["user"]["name"] == "bob", "ann sees her supporter");
        r = askAs(s, bob, "sub.renew", {{"creator", ann.id}, {"on", false}});
        check(r["mine"]["renew"] == false && r["mine"]["active"] == true, "switching renewing off keeps the month");
        check(askAs(s, bob, "sub.renew", {{"creator", ann.id}, {"on", true}})["mine"]["renew"] == true, "and back on");
        // --- Hiring board ---
        const json post = {{"kind", "hiring"}, {"role", "scripter"}, {"title", "Need a scripter"}, {"pay", "bolts"}, {"bolts", 500},
                           {"text", "I need someone to script laps and a leaderboard for my racing game."}};
        json bad = post; bad["role"] = "wizard";
        check(error(askAs(s, ann, "job.post", bad)).find("Pick a role") != std::string::npos, "roles are checked");
        bad = post; bad["text"] = "short";
        check(error(askAs(s, ann, "job.post", bad)).find("a bit more") != std::string::npos, "text too short");
        r = askAs(s, ann, "job.post", post);
        check(r.value("ok", false) && r["post"]["open"] == true && r["post"]["by"]["name"] == "ann", "ann posts a job: " + error(r));
        jobId = r["post"].value("id", std::string());
        json fh = post; fh["kind"] = "forhire"; fh["role"] = "modeler"; fh["title"] = "Modeler for hire"; fh["pay"] = "talk";
        fh["text"] = "I make low-poly cars and props, cheap and fast.";
        check(askAs(s, bob, "job.post", fh).value("ok", false), "bob is for hire");
        r = askAs(s, cat, "job.list");
        check(r["total"] == 2 && r["posts"][0]["title"] == "Modeler for hire" && r["posts"][1]["bolts"] == 500 && r["posts"][0]["bolts"] == 0, "listed newest first");
        check(askAs(s, cat, "job.list", {{"kind", "hiring"}})["total"] == 1, "filter by kind");
        check(askAs(s, cat, "job.list", {{"q", "LEADERBOARD"}})["total"] == 1, "search");
        check(error(askAs(s, ann, "job.apply", {{"id", jobId}, {"text", "my own post here"}})).find("your own post") != std::string::npos, "not your own");
        check(askAs(s, bob, "job.apply", {{"id", jobId}, {"text", "I scripted two racing games."}}).value("ok", false), "bob answers");
        check(askAs(s, cat, "job.apply", {{"id", jobId}, {"text", "I can do the leaderboard."}}).value("ok", false), "cat answers");
        int rang = 0;
        const json notes = askAs(s, ann, "notes.list");   // (kept: a range-for over a temporary's member would dangle)
        for (const json& n : notes["notes"]) if (n.value("kind", std::string()) == "job") ++rang;
        check(rang == 1, "ann's bell rang once");
        r = askAs(s, ann, "job.get", {{"id", jobId}});
        check(r["apps"].size() == 2 && r["post"]["answers"] == 2, "ann reads the answers");
        r = askAs(s, bob, "job.get", {{"id", jobId}});
        check(!r.contains("apps") && r["mine"]["text"] == "I scripted two racing games.", "bob only sees his own answer");
        check(error(askAs(s, bob, "job.close", {{"id", jobId}})).find("your own") != std::string::npos, "only the poster closes it");
        check(askAs(s, bob, "job.mine")["applied"].size() == 1, "bob's answered posts");
    }
    {
        auto server = startServer();
        if (!server) { std::cout << "FAIL  couldn't start again: " << err << std::endl; return 1; }
        GbServer& s = *server;
        json r = askAs(s, bob, "sub.info", {{"creator", annId}});
        check(r["mine"]["months"] == 1 && r["supporters"] == 1, "supporters kept after a restart");
        bobBolts = bolts(s, bob);
        r = askAs(s, ann, "job.get", {{"id", jobId}});
        check(r["apps"].size() == 2, "job answers kept after a restart");
        check(askAs(s, ann, "job.close", {{"id", jobId}})["post"]["open"] == false, "ann closes her post");
        check(error(askAs(s, cat, "job.apply", {{"id", jobId}, {"text", "Still looking for help?"}})).find("closed") != std::string::npos, "closed posts take no answers");
    }
    {
        // A month goes by: renewing happens on bob's next request.
        json subs;
        std::string text;
        ServerUtil::readFile(dir / "data" / "subs.json", text);
        subs = json::parse(text);
        subs[annId]["fans"][bob.id]["until"] = 1;
        ServerUtil::writeFile(dir / "data" / "subs.json", subs.dump());
        auto server = startServer();
        if (!server) { std::cout << "FAIL  couldn't start a third time: " << err << std::endl; return 1; }
        GbServer& s = *server;
        json r = askAs(s, bob, "sub.info", {{"creator", annId}});   // (any request renews it)
        check(r["mine"]["months"] == 2 && r["mine"]["active"] == true, "renewed by itself: " + r.dump());
        check(bobBolts > 0 && bolts(s, bob) == bobBolts - 50, "charged once for the new month");
    }
    std::error_code ec;
    fs::remove_all(dir, ec);
    std::cout << (failures ? "\nFAILED: " + std::to_string(failures) + "\n" : "\nAll Supporters and hiring board checks passed.\n");
    return failures ? 1 : 0;
}
