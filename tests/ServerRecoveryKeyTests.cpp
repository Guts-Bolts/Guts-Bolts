// The C++ server's recovery keys (worker/test/recovery-keys.test.mjs checks the website's): the key
// text matches the website byte for byte, signing up with a key, adding one later, and "recover my
// account" (a new device takes over, old devices are logged out, and that survives a restart).
#include "core/Account.h"
#include "core/RecoveryKey.h"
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
struct Other {
    uint8_t secret[64], pub[32];
    std::string id;
    Other() {
        uint8_t seed[32];
        for (int i = 0; i < 32; ++i) seed[i] = (uint8_t)(std::rand() & 255);
        crypto_eddsa_key_pair(secret, pub, seed);
        id = RecoveryKey::hexOf(pub, 32);
    }
    std::string sign(const std::string& m) {
        uint8_t sig[64];
        crypto_eddsa_sign(sig, secret, (const uint8_t*)m.data(), m.size());
        return RecoveryKey::hexOf(sig, 64);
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
struct Key { RecoveryKey::Pair pair; std::string pub, text; };
Key newKey() {
    uint8_t e[RecoveryKey::kEntropyBytes];
    for (auto& b : e) b = (uint8_t)(std::rand() & 255);
    Key k;
    k.pair = RecoveryKey::pairFromEntropy(e);
    k.pub = RecoveryKey::hexOf(k.pair.pub, 32);
    k.text = RecoveryKey::format(e, k.pair.pub);
    return k;
}
const std::string kAuth = std::string(64, '1');
json signUp(GbServer& s, Other& who, const std::string& name, Key* k) {
    json args = {{"username", name}, {"salt", std::string(32, '1')}, {"auth", kAuth}, {"key", std::string(208, '1')}};
    if (k) {
        args["recoveryKey"] = k->pub;
        args["recoveryProof"] = RecoveryKey::sign(k->pair, RecoveryKey::proofMessage("signup", who.id, who.id, name, k->pub, "", 0));
    }
    return askAs(s, who, "account.signup", args);
}
json recover(GbServer& s, Other& dev, const std::string& name, const Key& k, const std::string& purpose = "recover") {
    json st = askAs(s, dev, "account.recover.start", {{"username", name}});
    if (!st.value("ok", false)) return st;
    const std::string proof = RecoveryKey::sign(k.pair, RecoveryKey::proofMessage(purpose, st["account"], dev.id, "", k.pub, st["nonce"], st["expires"]));
    return askAs(s, dev, "account.recover.finish", {{"username", name}, {"nonce", st["nonce"]}, {"proof", proof},
                                                     {"salt", std::string(32, '7')}, {"auth", std::string(64, '7')}, {"key", std::string(208, '7')}});
}
} // namespace

int main() {
    std::srand((unsigned)Online::unixNow() ^ (unsigned)getpid());
    // --- the key text is the same as the website's (website/app/recoverykey.js) ---
    {
        uint8_t e[20];
        for (int i = 0; i < 20; ++i) e[i] = uint8_t(i * 13 + 7);
        RecoveryKey::Pair p = RecoveryKey::pairFromEntropy(e);
        const std::string text = RecoveryKey::format(e, p.pub), pub = RecoveryKey::hexOf(p.pub, 32);
        check(text == "0WA2-2BHV-91AP-4VVW-H6BA-7C5X-SBBY-9WFY-50EA", "same key text as the website: " + text);
        check(pub == "281cad80c657002819d96d532b1e3d33e31892a69987022937ed9a857c94ab68", "same public key as the website");
        const std::string sig = RecoveryKey::sign(p, RecoveryKey::proofMessage("signup", std::string(64, 'a'), std::string(64, 'a'), "Sam", pub, "", 0));
        check(sig == "3c34e4b490a2ecfd7138fa84d385cd1e2143b66e5007db1e97a024df5209d88fb93c8b221b2b2eea00de199ef86f8df93e05c7c650e1e1d3b3bb77dcc85af40f",
              "same signature as the website");
        RecoveryKey::Pair back;
        std::string shown;
        check(RecoveryKey::read("0wa2 2bhv 91ap 4vvw h6ba 7c5x sbby 9wfy 5OEA", back, &shown) && shown == text, "reads back (any case, spaces, O for 0)");
        check(!RecoveryKey::read("0WA2-2BHV-91AP-4VVW-H6BA-7C5X-SBBY-9WFY-50EB", back), "a typo is caught by the check group");
        check(!RecoveryKey::read("hello", back), "not a key");
    }

    const fs::path dir = fs::temp_directory_path() / ("gb-recovery-" + std::to_string(std::rand()) + std::to_string(Online::unixNow()));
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
    Other home, newPc, thief, vet;
    Key key = newKey(), other = newKey();
    {
        auto server = startServer();
        if (!server) { std::cout << "FAIL  couldn't start: " << err << "\n"; return 1; }
        GbServer& s = *server;
        // signing up
        json r = askAs(s, home, "account.signup", {{"username", "Keyed"}, {"salt", std::string(32, '1')}, {"auth", kAuth}, {"key", std::string(208, '1')},
                                                   {"recoveryKey", key.pub},
                                                   {"recoveryProof", RecoveryKey::sign(other.pair, RecoveryKey::proofMessage("signup", home.id, home.id, "Keyed", key.pub, "", 0))}});
        check(!r.value("ok", true), "a proof from another key signs nobody up");
        r = askAs(s, home, "account.signup", {{"username", "Keyed"}, {"salt", std::string(32, '1')}, {"auth", kAuth}, {"key", std::string(208, '1')},
                                              {"recoveryKey", key.pub},
                                              {"recoveryProof", RecoveryKey::sign(key.pair, RecoveryKey::proofMessage("signup", home.id, home.id, "SomeoneElse", key.pub, "", 0))}});
        check(!r.value("ok", true), "a proof for another username signs nobody up");
        r = signUp(s, home, "Keyed", &key);
        check(r.value("ok", false) && r["me"].value("recoveryKey", false), "signs up with a recovery key: " + error(r));
        check(signUp(s, vet, "Veteran", nullptr).value("ok", false), "older apps still sign up without one");

        // recovering
        r = askAs(s, thief, "account.recover.start", {{"username", "Veteran"}});
        check(error(r).find("doesn't have a recovery key") != std::string::npos, "no key, no recovery");
        check(!recover(s, thief, "Keyed", Key{other.pair, key.pub, ""}).value("ok", true), "the wrong key fails");
        check(!recover(s, thief, "Keyed", key, "rotate").value("ok", true), "a proof for another purpose fails");
        json st = askAs(s, thief, "account.recover.start", {{"username", "Keyed"}});
        json moved = askAs(s, newPc, "account.recover.finish", {{"username", "Keyed"}, {"nonce", st["nonce"]}, {"salt", std::string(32, '7')},
            {"auth", std::string(64, '7')}, {"key", std::string(208, '7')},
            {"proof", RecoveryKey::sign(key.pair, RecoveryKey::proofMessage("recover", st["account"], newPc.id, "", key.pub, st["nonce"], st["expires"]))}});
        check(!moved.value("ok", true), "a challenge from one device doesn't work on another");
        r = recover(s, newPc, "Keyed", key);
        check(r.value("ok", false) && r["me"].value("username", std::string()) == "Keyed", "the right key recovers the account: " + error(r));
        check(askAs(s, newPc, "hello", {{"name", "Keyed"}}).value("ok", false), "the new device signs for the account");
        check(error(askAs(s, home, "hello", {{"name", "Keyed"}})).find("logged out") != std::string::npos, "the old device is logged out");
        r = askAs(s, newPc, "account.login", {{"username", "Keyed"}, {"auth", std::string(64, '7')}});
        check(r.value("ok", false) && r.value("keyAccount", std::string()) == newPc.id && r.value("account", std::string()) == home.id,
              "logging in hands out the new key (keyAccount), same account");

        // adding a key later
        Key first = newKey(), second = newKey();
        auto setKey = [&](Key& k, const std::string& auth) {
            return askAs(s, vet, "account.recoveryKey.set", {{"auth", auth}, {"recoveryKey", k.pub},
                {"recoveryProof", RecoveryKey::sign(k.pair, RecoveryKey::proofMessage("rotate", vet.id, "", "", k.pub, "", 0))}});
        };
        check(!setKey(first, std::string(64, '2')).value("ok", true), "adding a key needs the right password");
        r = setKey(first, kAuth);
        check(r.value("ok", false) && !r.value("replaced", true), "an older account adds a key: " + error(r));
        r = setKey(second, kAuth);
        check(r.value("ok", false) && r.value("replaced", false), "and replaces it");
        Other vetPc;
        check(!recover(s, vetPc, "Veteran", first).value("ok", true), "the replaced key stopped working");
    }
    {   // after a restart: the recovery stuck
        auto server = startServer();
        if (!server) { std::cout << "FAIL  couldn't restart: " << err << "\n"; return 1; }
        GbServer& s = *server;
        check(askAs(s, newPc, "hello", {{"name", "Keyed"}}).value("ok", false), "after a restart, the new device still signs for the account");
        check(!askAs(s, home, "hello", {{"name", "Keyed"}}).value("ok", true), "and the old one is still logged out");
        Other again;
        check(recover(s, again, "Keyed", key).value("ok", false), "the recovery key still works after a restart");
    }
    std::error_code ec;
    fs::remove_all(dir, ec);
    std::cout << (failures ? "FAILED: " : "All passed") << (failures ? std::to_string(failures) : "") << "\n";
    return failures ? 1 : 0;
}
