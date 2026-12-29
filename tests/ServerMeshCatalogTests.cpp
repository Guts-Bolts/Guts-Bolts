// The C++ server's mesh catalog items (assets/catalog/mesh-catalog.gbitems, made by
// tools/make_mesh_catalog.py; worker/test/mesh-catalog.test.mjs checks the website's): both
// servers sell the same hairs, hats, accessories and gear, each one textured mesh.
#include "core/Account.h"
#include "online/Protocol.h"
#include "server/Server.h"
#include "server/ServerUtil.h"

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
    const fs::path dir = fs::temp_directory_path() / ("gb-meshcat-" + std::to_string(std::rand()) + std::to_string(Online::unixNow()));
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
    Other bob;
    check(signUp(s, bob, "bobmeshes").value("ok", false), "bob signs up");
    struct Want { const char* id; const char* kind; const char* format; };
    const Want wants[] = {{"item-mesh-spiky-hair", "hair", "gbaccessory"}, {"item-mesh-afro", "hair", "gbaccessory"},
                          {"item-mesh-viking-helmet", "hat", "gbaccessory"}, {"item-mesh-round-glasses", "faceacc", "gbaccessory"},
                          {"item-mesh-bolt-chain", "neck", "gbaccessory"}, {"item-mesh-rubber-duck", "shoulder", "gbaccessory"},
                          {"item-mesh-fox-tail", "waist", "gbaccessory"}, {"item-mesh-bolt-blade", "gear", "gbmodel"},
                          {"item-mesh-red-balloon", "gear", "gbmodel"}, {"item-mesh-braided-pigtails", "hair", "gbaccessory"},
                          {"item-mesh-royal-crown", "hat", "gbaccessory"}, {"item-mesh-parrot", "shoulder", "gbaccessory"},
                          {"item-mesh-dragon-wings", "waist", "gbaccessory"}, {"item-mesh-guitar", "gear", "gbmodel"}};
    int good = 0;
    for (const Want& w : wants) {
        json r = askAs(s, bob, "asset.info", {{"id", w.id}});
        const json a = r.value("asset", json::object());
        const bool listed = r.value("ok", false) && a.value("kind", std::string()) == w.kind && a.value("price", 0LL) > 0;
        // (gear has to be bought before it can be downloaded: staff look at it instead)
        json g = std::string(w.kind) == "gear" ? staffAsk(s, "get", {{"id", w.id}}) : askAs(s, bob, "get", {{"id", w.id}});
        std::string data;
        Online::base64Decode(g.value("data", std::string()), data);
        const json file = json::parse(data, nullptr, false);
        const bool real = file.is_object() && file.value("format", std::string()) == w.format &&
                          data.find("\"shape\":\"Mesh\"") != std::string::npos && data.find("gb:decal-mesh-") != std::string::npos;
        if (listed && real) ++good;
        else std::cout << "      " << w.id << ": " << r.dump().substr(0, 200) << " / " << g.dump().substr(0, 120) << "\n";
    }
    check(good == (int)(sizeof wants / sizeof wants[0]), "the catalog sells the mesh hairs, hats, accessories and gear (" + std::to_string(good) + ")");
    json buy = askAs(s, bob, "buy", {{"id", "item-mesh-bolt-blade"}});
    check(error(buy).find("Bolts") != std::string::npos || error(buy).find("enough") != std::string::npos || !buy.value("ok", false),
          "gear costs Bolts (bob has none yet): " + error(buy));
    json t = askAs(s, bob, "asset.info", {{"id", "decal-mesh-afro"}});
    check(t.value("ok", false) && t["asset"].value("kind", std::string()) == "decal", "with their textures as decals");
    json r = askAs(s, bob, "asset.info", {{"id", "item-mesh-bolt-blade"}});
    check(r["asset"].value("name", std::string()) == "Bolt Blade", "with their names");
    server.reset();
    std::error_code ec;
    fs::remove_all(dir, ec);
    std::cout << (failures ? "FAILED" : "all passed") << "\n";
    return failures ? 1 : 0;
}
