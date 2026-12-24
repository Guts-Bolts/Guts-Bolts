// The C++ server's body sizes and B6 / B15 choice (BodyScale.h; worker/test/body-sizes.test.mjs
// checks the website's): kept inside the limits, and an older app doesn't wipe them.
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
json signUp(GbServer& s, Other& who, const std::string& name) {
    return askAs(s, who, "account.signup", {{"username", name}, {"salt", Account::randomHex(16)}, {"auth", Account::randomHex(32)},
                                            {"key", Account::backupKey(Account::randomHex(32))}});
}
} // namespace

int main() {
    std::srand((unsigned)Online::unixNow() ^ (unsigned)getpid());
    const fs::path dir = fs::temp_directory_path() / ("gb-bodysize-" + std::to_string(std::rand()) + std::to_string(Online::unixNow()));
    fs::create_directories(dir / "account");
    fs::create_directories(dir / "data");
    setenv("GB_ACCOUNT_DIR", (dir / "account").string().c_str(), 1);
    GbServer::Options opts;
    opts.data = dir / "data";
    {
        std::string err;
        std::unique_ptr<GbServer> server;
        for (int tries = 0; tries < 20 && !server; ++tries) {
            opts.port = 20000 + std::rand() % 40000;
            auto one = std::make_unique<GbServer>(opts);
            if (one->start(err)) server = std::move(one);
        }
        if (!server) { std::cout << "FAIL  couldn't start: " << err << "\n"; return 1; }
        GbServer& s = *server;
        Other ann;
        check(signUp(s, ann, "Ann_Sizes").value("ok", false), "signed up");
        auto save = [&](json more) {
            json look = {{"head", {1, 2, 3}}, {"torso", {4, 5, 6}}, {"leftArm", {1, 1, 1}}, {"rightArm", {1, 1, 1}}, {"leftLeg", {1, 1, 1}}, {"rightLeg", {1, 1, 1}}};
            look.update(more);
            const json r = askAs(s, ann, "avatar.set", {{"avatar", look}});
            check(r.value("ok", false), "saved " + error(r));
            return r.contains("me") ? r["me"].value("avatar", json::object()) : json::object();
        };
        const json sizes = {{"height", 105}, {"width", 70}, {"bodyType", 40}};
        json a = save({{"scale", {{"height", 105}, {"width", 5}, {"depth", 100}, {"head", 9999}, {"bodyType", 40}, {"proportion", -3}, {"wings", 7}}}, {"rig", "B15"}});
        check(a.value("scale", json()) == sizes && a.value("rig", "") == "B15", "inside the limits, only what isn't normal: " + a.value("scale", json()).dump());
        a = save(json::object());
        check(a.value("scale", json()) == sizes && a.value("rig", "") == "B15", "an older app that sends no sizes keeps them");
        a = save({{"scale", {{"height", 100}}}, {"rig", "B6"}});
        check(!a.contains("scale") && !a.contains("rig"), "back to normal");
        a = save({{"scale", {{"height", 95.5}, {"width", "80"}}}, {"rig", "giant"}});
        check(!a.contains("scale") && !a.contains("rig"), "nonsense counts as normal");
    }
    std::error_code ec;
    fs::remove_all(dir, ec);
    std::cout << (failures ? "FAILED\n" : "All good\n");
    return failures ? 1 : 0;
}
