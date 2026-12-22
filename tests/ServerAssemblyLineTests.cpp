// The C++ server's Assembly Line, the monthly rewards track (ServerAssemblyLine.cpp;
// worker/test/assembly-line.test.mjs checks the website's).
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
const char* kHat = "item-verified-hat";   // a built-in catalog item every server has
json signUp(GbServer& s, Other& who, const std::string& name) {
    return askAs(s, who, "account.signup", {{"username", name}, {"salt", Account::randomHex(16)}, {"auth", Account::randomHex(32)},
                                            {"key", Account::backupKey(Account::randomHex(32))}});
}
} // namespace

int main() {
    std::srand((unsigned)Online::unixNow() ^ (unsigned)getpid());
    const fs::path dir = fs::temp_directory_path() / ("gb-line-" + std::to_string(std::rand()) + std::to_string(Online::unixNow()));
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
    Other bob, guest;
    {
        auto server = startServer();
        if (!server) { std::cout << "FAIL  couldn't start: " << err << "\n"; return 1; }
        GbServer& s = *server;

        json r = askAs(s, guest, "line.get");
        check(r.value("ok", false), "a guest can look at the track");
        check(r["line"]["stations"] == 30 && r["line"]["list"].size() == 30, "30 stations");
        check(r["line"]["signedIn"] == false && r["line"]["ready"] == 0, "a guest has nothing to collect");
        check(r["line"]["list"][4]["club"]["need"] == "tbc" && r["line"]["list"][9]["club"]["need"] == "obc" && r["line"]["list"][0]["club"]["need"] == "bwc",
              "the Boltworks Line asks for Boltworks Club, Turbo every 5th and Overclocked every 10th");
        check(r["line"]["list"][29]["main"]["bolts"] == 100 && r["line"]["list"][29]["main"]["plaque"] == "gold", "station 30 gives 100 Bolts and the gold plaque");
        check(!askAs(s, guest, "line.collect").value("ok", true), "a guest can't collect");

        check(signUp(s, bob, "bobline").value("ok", false), "bob signs up");
        r = askAs(s, bob, "line.get");
        check(r["line"]["xp"] == 0 && r["line"]["station"] == 0, "bob starts the run at 0");
        check(askAs(s, bob, "line.get", {{"xp", 5000}})["line"]["xp"] == 0, "the request can't send XP");
        check(askAs(s, bob, "bolts.daily").value("ok", false), "bob claims the daily reward");
        r = askAs(s, bob, "line.get");
        check(r["line"]["xp"] == 20, "the daily XP moves bob along the line too");
        check(error(askAs(s, bob, "line.collect")).rfind("Reach station 1 first", 0) == 0, "nothing to collect before station 1");
        check(error(askAs(s, bob, "line.collect", {{"lane", "main"}, {"station", 3}})).find("haven't reached station 3") != std::string::npos, "can't collect a station ahead");
        check(error(askAs(s, bob, "line.collect", {{"lane", "gold"}})) == "Pick the main line or the Boltworks Line.", "a made-up lane is refused");
        check(error(askAs(s, bob, "line.collect", {{"lane", "main"}, {"station", 31}})) == "There are 30 stations.", "a made-up station is refused");

        // Staff change the rewards (#/line/edit).
        const std::string run = r["line"]["run"].get<std::string>();
        check(!askAs(s, bob, "admin.lineRewards").value("ok", true), "only staff can see the reward editor");
        check(!askAs(s, bob, "admin.lineRewardSave", {{"run", run}, {"lane", "main"}, {"station", 1}, {"bolts", 999}}).value("ok", true), "...or change a reward");
        check(askAs(s, bob, "line.get")["canEdit"] == false && staffAsk(s, "line.get")["canEdit"] == true, "the page knows who can edit");
        r = staffAsk(s, "admin.lineRewards");
        check(r.value("ok", false) && r["runs"].size() == 2 && r["runs"][0]["run"] == run && r["runs"][0]["list"].size() == 30, "staff see this month's and next month's rewards");
        check(r["runs"][0]["list"][0]["main"]["bolts"] == 10 && r["runs"][0]["list"][0]["main"]["changed"] == false, "unchanged stations show the normal reward");
        r = staffAsk(s, "admin.lineRewardSave", {{"run", run}, {"lane", "main"}, {"station", 1}, {"bolts", 40}, {"item", kHat}});
        check(r.value("ok", false) && r["runs"][0]["list"][0]["main"]["bolts"] == 40 && r["runs"][0]["list"][0]["main"]["normal"] == 10, "staff set station 1's Bolts");
        r = askAs(s, bob, "line.get");
        check(r["line"]["list"][0]["main"]["bolts"] == 40 && r["line"]["list"][0]["main"]["item"]["id"] == kHat, "everyone sees the new reward and its item");
        check(!r["line"]["list"][0]["main"].contains("changed"), "players don't see what staff changed");
        auto save = [&](json args) {
            json a = {{"run", run}, {"lane", "main"}, {"station", 2}, {"bolts", 10}};
            for (auto it = args.begin(); it != args.end(); ++it) a[it.key()] = it.value();
            return staffAsk(s, "admin.lineRewardSave", a);
        };
        check(!save({{"item", "nope"}}).value("ok", true), "the item must be a catalog item");
        check(!save({{"bolts", -1}}).value("ok", true) && !save({{"bolts", 1001}}).value("ok", true) && !save({{"bolts", 2.5}}).value("ok", true), "Bolts from 0 to 1000");
        check(!save({{"bolts", 0}}).value("ok", true), "a station needs Bolts or an item");
        check(!save({{"run", "2020-01"}}).value("ok", true), "a run that's over can't be changed");
        check(!save({{"lane", "vip"}}).value("ok", true) && !save({{"station", 31}}).value("ok", true), "a made-up lane or station is refused");
        const json nextRun = staffAsk(s, "admin.lineRewards")["runs"][1]["run"];
        r = save({{"run", nextRun}, {"bolts", 77}});
        check(r.value("ok", false) && r["runs"][1]["list"][1]["main"]["bolts"] == 77 && r["runs"][0]["list"][1]["main"]["bolts"] == 10, "next month's run can be changed too");
        check(staffAsk(s, "admin.lineRewardSave", {{"run", run}, {"lane", "club"}, {"station", 5}, {"bolts", 0}, {"item", kHat}}).value("ok", false), "a station can be just an item");
        r = askAs(s, bob, "line.get");
        check(r["line"]["list"][4]["club"]["bolts"] == 0 && r["line"]["list"][4]["club"]["need"] == "tbc", "the Boltworks Line keeps the tier a station needs");
        r = staffAsk(s, "admin.lineRewardSave", {{"run", run}, {"lane", "club"}, {"station", 5}, {"reset", true}});
        check(r.value("ok", false) && r["runs"][0]["list"][4]["club"]["bolts"] == 60 && r["runs"][0]["list"][4]["club"]["changed"] == false, "reset puts the normal reward back");
    }
    {
        auto server = startServer();
        if (!server) { std::cout << "FAIL  couldn't restart: " << err << "\n"; return 1; }
        json r = askAs(*server, bob, "line.get");
        check(r["line"]["xp"] == 20, "the line is kept with the account after a restart");
        check(r["line"]["list"][0]["main"]["bolts"] == 40 && r["line"]["list"][0]["main"]["item"]["id"] == kHat, "staff changes are kept after a restart");
    }
    std::error_code ec;
    fs::remove_all(dir, ec);
    std::cout << (failures ? "FAILED\n" : "all good\n");
    return failures ? 1 : 0;
}
