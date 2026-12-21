// The C++ server's profile rewards from the Assembly Line (worker/test/profile-rewards.test.mjs
// checks the website's): Showcase backgrounds, avatar decorations and emojis earned at set stations,
// staff picks, showing them, and reacting with earned emojis.
#include "core/Account.h"
#include "online/Protocol.h"
#include "server/Server.h"
#include "server/ServerUtil.h"
#include "server/ServerCosmetics.h"

#include <fstream>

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
json askAs(GbServer& s, Other& who, const std::string& op, const json& args = json::object()) {
    const long long t = Online::unixNow();
    const std::string nonce = Account::randomHex(8);
    json req = {{"op", op}, {"account", who.id}, {"time", t}, {"nonce", nonce}, {"args", args},
                {"sig", who.sign(Online::requestText(op, who.id, t, nonce, args))}};
    return s.handle(req);
}
std::string error(const json& r) { return r.value("error", std::string()); }
// The official account (staff): the one opts.official names.
json staffAsk(GbServer& s, const std::string& op, const json& args = json::object()) {
    const long long t = Online::unixNow();
    const std::string nonce = Account::randomHex(8);
    json req = {{"op", op}, {"account", Account::id()}, {"time", t}, {"nonce", nonce}, {"args", args},
                {"sig", Account::sign(Online::requestText(op, Account::id(), t, nonce, args))}};
    return s.handle(req);
}
json signUp(GbServer& s, Other& who, const std::string& name) {
    return askAs(s, who, "account.signup", {{"username", name}, {"salt", Account::randomHex(16)}, {"auth", Account::randomHex(32)},
                                            {"key", Account::backupKey(Account::randomHex(32))}});
}
} // namespace

int main() {
    std::srand((unsigned)Online::unixNow() ^ (unsigned)getpid());
    const fs::path dir = fs::temp_directory_path() / ("gb-cos-" + std::to_string(std::rand()) + std::to_string(Online::unixNow()));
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

    // The list and the monthly turnover (the same as worker/cosmetics.js).
    check(Cosmetics::builtin("2026-12", "main", 30) == "bg-hazard-bay" && Cosmetics::builtin("2026-12", "club", 15) == "bg-rust-belt",
          "December 2026 gives the same backgrounds as the website server");
    check(Cosmetics::builtin("2027-01", "main", 30) == "bg-circuit" && Cosmetics::builtin("2027-02", "main", 30) == "bg-chrome", "a new one each month");
    check(Cosmetics::builtin("2026-12", "main", 1).empty() && Cosmetics::builtin("nope", "main", 30).empty(), "most stations give none");
    check(Cosmetics::all().size() == 26 && Cosmetics::find("bg-blueprint") && !Cosmetics::find("bg-nope") && Cosmetics::emojiIds().size() == 12,
          "eight Showcase backgrounds, six avatar decorations and twelve emojis");
    check(Cosmetics::builtin("2026-12", "main", 5) == "emo-oil-heart" && Cosmetics::builtin("2026-12", "main", 25) == "emo-bot-grin" && Cosmetics::builtin("2026-12", "club", 8) == "emo-wrench",
          "emojis at stations 5 and 25 and Boltworks Line 8, the same as the website server");
    check(Cosmetics::builtin("2026-12", "main", 15) == "deco-spark-burst" && Cosmetics::builtin("2026-12", "club", 25) == "deco-gold-rivets"
          && Cosmetics::builtin("2027-01", "main", 15) == "deco-gear-ring", "avatar decorations at station 15 and Boltworks Line 25, the same as the website server");

    Other bob, cat, guest;
    std::string run, pick;
    {
        auto server = startServer();
        if (!server) { std::cout << "FAIL  couldn't start: " << err << "\n"; return 1; }
        GbServer& s = *server;
        check(!askAs(s, guest, "cosmetics.get").value("ok", true), "a guest has no collection");
        check(signUp(s, bob, "bobcos").value("ok", false) && signUp(s, cat, "catcos").value("ok", false), "bob and cat sign up");
        json r = askAs(s, bob, "cosmetics.get");
        check(r.value("ok", false) && r["owned"].empty() && r["equipped"].empty(), "bob starts with none");
        r = askAs(s, bob, "line.get");
        run = r["line"]["run"].get<std::string>();
        const std::string mainBg = Cosmetics::builtin(run, "main", 30);
        check(r["line"]["list"][29]["main"]["cosmetic"]["id"] == mainBg && r["line"]["list"][29]["main"]["cosmetic"]["owned"] == false, "the track shows station 30's background");
        check(r["line"]["list"][14]["club"]["cosmetic"]["id"] == Cosmetics::builtin(run, "club", 15), "...and the Boltworks Line's at 15");
        check(error(askAs(s, bob, "cosmetics.equip", {{"kind", "background"}, {"id", mainBg}})).find("haven't earned") != std::string::npos, "can't show one you haven't earned");
        check(!askAs(s, bob, "cosmetics.equip", {{"kind", "hat"}, {"id", mainBg}}).value("ok", true), "a made-up kind is refused");
        // Staff put another one on station 2, and take station 30's off.
        for (const json& c : Cosmetics::all()) if (c["kind"] == "background" && c["id"] != mainBg) { pick = c["id"].get<std::string>(); break; }
        r = staffAsk(s, "admin.lineRewardSave", {{"run", run}, {"lane", "main"}, {"station", 2}, {"bolts", 0}, {"item", ""}, {"cosmetic", pick}});
        check(r.value("ok", false) && r["runs"][0]["list"][1]["main"]["cosmetic"]["id"] == pick && r["runs"][0]["list"][1]["main"]["cosmeticPick"] == pick
              && r["cosmetics"].size() == 26, "staff put a background on station 2");
        r = staffAsk(s, "admin.lineRewardSave", {{"run", run}, {"lane", "main"}, {"station", 30}, {"bolts", 100}, {"cosmetic", "none"}});
        check(r.value("ok", false) && r["runs"][0]["list"][29]["main"]["cosmetic"].is_null() && r["runs"][0]["list"][29]["main"]["normalCosmetic"]["id"] == mainBg,
              "...and take station 30's built-in one off");
        check(!staffAsk(s, "admin.lineRewardSave", {{"run", run}, {"lane", "main"}, {"station", 3}, {"bolts", 0}, {"cosmetic", "none"}}).value("ok", true), "a station needs something");
        check(!staffAsk(s, "admin.lineRewardSave", {{"run", run}, {"lane", "main"}, {"station", 3}, {"bolts", 5}, {"cosmetic", "bg-nope"}}).value("ok", true), "a made-up one is refused");
        check(!askAs(s, bob, "admin.lineRewardSave", {{"run", run}, {"lane", "main"}, {"station", 3}, {"bolts", 5}, {"cosmetic", pick}}).value("ok", true), "staff only");
    }
    // Move bob down the whole line (as if he'd played all month).
    {
        std::ifstream in(dir / "data" / "accounts.json");
        json all = json::parse(in, nullptr, false);
        in.close();
        all[bob.id]["line"]["xp"] = 30 * 120;
        std::ofstream(dir / "data" / "accounts.json") << all.dump(1);
    }
    {
        auto server = startServer();
        if (!server) { std::cout << "FAIL  couldn't restart: " << err << "\n"; return 1; }
        GbServer& s = *server;
        json r = askAs(s, bob, "line.collect");
        const std::string deco = Cosmetics::builtin(run, "main", 15), emo = Cosmetics::builtin(run, "main", 5);
        check(r.value("ok", false) && r["cosmetics"].size() == 4 && r["cosmetics"][0]["id"] == pick && r["cosmetics"][1]["id"] == emo
              && r["cosmetics"][2]["id"] == deco && r["cosmetics"][3]["id"] == Cosmetics::builtin(run, "main", 25),
              "collecting gives station 2's background, the emojis at 5 and 25 and station 15's decoration, and nothing from 30");
        check(r["me"]["emojis"].size() == 2 && (r["me"]["emojis"][0] == emo || r["me"]["emojis"][1] == emo), "his account says which emojis he can use");
        // Reacting with them.
        r = askAs(s, cat, "forum.post", {{"board", "help"}, {"title", "my build"}, {"text", "Look at it"}});
        const std::string th = r["thread"].value("id", std::string()), post = r["posts"][0].value("id", std::string());
        check(error(askAs(s, cat, "forum.react", {{"thread", th}, {"post", post}, {"emoji", emo}})) == "Earn that emoji on the Assembly Line first.", "cat hasn't earned it");
        r = askAs(s, bob, "forum.react", {{"thread", th}, {"post", post}, {"emoji", emo}});
        check(r.value("ok", false) && r["reactions"].size() == 1 && r["reactions"][0]["emoji"] == emo && r["reactions"][0]["mine"] == true, "bob reacts with it");
        r = askAs(s, cat, "forum.thread", {{"thread", th}});
        check(r["posts"][0]["reactions"][0]["emoji"] == emo && r["posts"][0]["reactions"][0]["mine"] == false, "everyone sees it");
        check(r["reactions"].size() == 8, "cat's picker has only the normal ones");
        check(askAs(s, bob, "forum.thread", {{"thread", th}})["reactions"].size() == 10, "bob's has his two emojis too");
        r = askAs(s, bob, "forum.react", {{"thread", th}, {"post", post}, {"emoji", emo}});
        check(r.value("ok", false) && r["reactions"].empty(), "he can take it back");
        check(!askAs(s, bob, "line.collect", {{"lane", "main"}, {"station", 2}}).value("ok", true), "once");
        r = askAs(s, bob, "cosmetics.equip", {{"kind", "background"}, {"id", pick}});
        check(r.value("ok", false) && r["equipped"]["background"]["id"] == pick, "bob shows it");
        r = askAs(s, cat, "profile", {{"id", bob.id}});
        check(r["cosmetics"]["background"]["id"] == pick, "everyone sees it on his profile");
        check(askAs(s, bob, "profile", {{"id", cat.id}})["cosmetics"].empty(), "cat shows none");
        r = askAs(s, bob, "cosmetics.get");
        check(r["owned"].size() == 4 && r["owned"][0]["kind"] == "background" && r["owned"][2]["kind"] == "decoration", "all four are in his collection");
        check(!askAs(s, bob, "cosmetics.equip", {{"kind", "background"}, {"id", deco}}).value("ok", true), "a decoration can't be a background");
        r = askAs(s, bob, "cosmetics.equip", {{"kind", "decoration"}, {"id", deco}});
        check(r.value("ok", false) && r["equipped"]["decoration"]["id"] == deco && r["equipped"]["background"]["id"] == pick, "he shows both");
        check(askAs(s, cat, "profile", {{"id", bob.id}})["cosmetics"]["decoration"]["id"] == deco, "everyone sees the decoration too");
        r = askAs(s, bob, "cosmetics.equip", {{"kind", "background"}, {"id", ""}});
        check(!r["equipped"].contains("background") && r["equipped"]["decoration"]["id"] == deco, "he can take one off and keep the other");
        askAs(s, bob, "cosmetics.equip", {{"kind", "background"}, {"id", pick}});
    }
    {
        auto server = startServer();
        if (!server) { std::cout << "FAIL  couldn't restart: " << err << "\n"; return 1; }
        check(askAs(*server, cat, "profile", {{"id", bob.id}})["cosmetics"]["background"]["id"] == pick, "kept with the account after a restart");
    }
    std::error_code ec;
    fs::remove_all(dir, ec);
    std::cout << (failures ? "FAILED\n" : "all good\n");
    return failures ? 1 : 0;
}
