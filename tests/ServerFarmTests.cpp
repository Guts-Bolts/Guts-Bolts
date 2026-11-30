// Farm Guard on the C++ server (ServerFarm.cpp; worker/test/farm-guard.test.mjs checks the website's):
// free Bolts are held for the 4th+ account made on one device, staff see the links and sort it out.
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
json askAs(GbServer& s, Other& who, const std::string& op, const json& args = json::object(), const GbServer::From& from = GbServer::From()) {
    const long long t = Online::unixNow();
    const std::string nonce = Account::randomHex(8);
    json req = {{"op", op}, {"account", who.id}, {"time", t}, {"nonce", nonce}, {"args", args},
                {"sig", who.sign(Online::requestText(op, who.id, t, nonce, args))}};
    return s.handle(req, from);
}
std::string error(const json& r) { return r.value("error", std::string()); }
json signUp(GbServer& s, Other& who, const std::string& name, const GbServer::From& from) {
    return askAs(s, who, "account.signup", {{"username", name}, {"salt", Account::randomHex(16)}, {"auth", Account::randomHex(32)},
                                            {"key", Account::backupKey(Account::randomHex(32))}}, from);
}
} // namespace

int main() {
    std::srand((unsigned)Online::unixNow() ^ (unsigned)getpid());
    const fs::path dir = fs::temp_directory_path() / ("gb-farm-" + std::to_string(std::rand()) + std::to_string(Online::unixNow()));
    fs::create_directories(dir / "account");
    fs::create_directories(dir / "data");
    setenv("GB_ACCOUNT_DIR", (dir / "account").string().c_str(), 1);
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
    check(ask(s, "hello", {{"name", "Guts"}}).value("ok", false), "Guts says hello");

    GbServer::From farm; farm.ip = "198.51.100.7"; farm.device = std::string(32, 'd'); farm.web = true;
    Other alts[5];
    json last;
    for (int i = 0; i < 4; ++i) {
        last = signUp(s, alts[i], "alt" + std::to_string(i), farm);
        check(last.value("ok", false), "alt" + std::to_string(i) + " signs up: " + error(last));
        if (i < 3) check(last["me"].value("bolts", 0LL) == 100, "the first 3 accounts on one device get their welcome Bolts");
    }
    check(last["me"].value("bolts", -1LL) == 0 && last.value("held", 0LL) == 100 && last["me"].value("heldBolts", 0LL) == 100,
          "the 4th account on one device has its welcome Bolts held");
    check(last.value("heldNote", std::string()).find("quick check") != std::string::npos, "and is told why");
    json d = askAs(s, alts[3], "bolts.daily", json::object(), farm);
    check(d.value("ok", false) && d.value("held", 0LL) == 25, "daily Bolts are held too");
    check(!askAs(s, alts[3], "bolts.daily", json::object(), farm).value("ok", true), "and can't be claimed twice while held");

    GbServer::From home; home.ip = "192.0.2.50"; home.device = std::string(32, 'e');
    json other = signUp(s, alts[4], "someoneelse", home);
    check(other.value("ok", false) && other["me"].value("bolts", 0LL) == 100, "another device on another network isn't affected");

    std::string usersFile;
    ServerUtil::readFile(opts.data / "accounts.json", usersFile);
    check(usersFile.find("\"farm\"") != std::string::npos && usersFile.find("198.51.100") == std::string::npos,
          "fingerprints are saved, but no raw IP address");

    json list = ask(s, "admin.farmList");
    check(list.value("ok", false) && list["waiting"].size() == 1 && list["waiting"][0].value("held", 0LL) == 125, "staff see the held Bolts");
    check(list["groups"].size() == 1 && list["groups"][0].value("size", 0) == 4, "and the group of accounts on one device");
    check(!askAs(s, alts[0], "admin.farmList").value("ok", true), "only staff can look");
    const std::string altNum = std::to_string(last["me"].value("userId", 0LL));
    json who = ask(s, "admin.farmWho", {{"to", altNum}});
    check(who.value("ok", false) && who.value("total", 0) == 3, "admin.farmWho lists the 3 linked accounts: " + error(who));
    json found = ask(s, "admin.find", {{"query", "alt0"}});
    check(found.value("ok", false) && !found["users"].empty() && found["users"][0].value("linked", 0) == 3, "People search shows how many are linked");
    json rel = ask(s, "admin.farmRelease", {{"to", altNum}});
    check(rel.value("released", 0LL) == 125, "release gives them the held Bolts");
    check(askAs(s, alts[3], "hello")["me"].value("bolts", 0LL) == 125, "now they have them");
    json trust = ask(s, "admin.farmTrust", {{"to", altNum}, {"on", true}});
    check(trust.value("fine", false), "mark them fine");

    // Poison ban: everyone on the device is banned, and the device can't make new accounts.
    json bad = ask(s, "admin.farmBanAll", {{"to", altNum}, {"reason", "exploit"}, {"note", "Bolts farm"}});
    check(bad.value("ok", false) && bad["banned"].size() == 4, "a poison ban bans them and the 3 other accounts on the device: " + error(bad));
    check(askAs(s, alts[0], "hello")["me"].value("banned", false), "alt0 is banned");
    check(!askAs(s, alts[4], "hello")["me"].value("banned", true), "the account on another device isn't");
    check(ask(s, "admin.farmWho", {{"to", altNum}}).value("poisoned", false), "farmWho says the device is blocked");
    Other fresh, fresh2;
    json blocked = signUp(s, fresh, "newalt", farm);
    check(!blocked.value("ok", true) && error(blocked).find("New accounts can't be made here") != std::string::npos, "the banned device can't sign up again");
    GbServer::From neighbour; neighbour.ip = "198.51.100.7"; neighbour.device = std::string(32, 'a');
    check(signUp(s, fresh2, "neighbour", neighbour).value("ok", false), "another browser on the same network still can");
    check(ask(s, "admin.farmUnpoison", {{"to", altNum}}).value("unblocked", 0) > 0, "staff can lift the block");
    check(signUp(s, fresh, "newalt", farm).value("ok", false), "then the device can sign up again");

    server.reset();
    fs::remove_all(dir);
    std::cout << (failures ? "FAILED: " + std::to_string(failures) : std::string("all good")) << "\n";
    return failures ? 1 : 0;
}
