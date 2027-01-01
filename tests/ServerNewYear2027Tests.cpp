// The C++ server's New Year 2027 set (assets/new-year/new-year-2027.gbitems, made by
// tools/make_new_year_2027.py; worker/test/new-year-2027.test.mjs checks the website's): both
// servers put the same mesh hats and accessories and the clothes in the catalog, free.
#include "core/Account.h"
#include "online/Protocol.h"
#include "server/Server.h"
#include "server/ServerUtil.h"
#include "NewYear2027Data.h"   // (the same file the server reads)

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
    const fs::path dir = fs::temp_directory_path() / ("gb-newyear27-" + std::to_string(std::rand()) + std::to_string(Online::unixNow()));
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
    check(signUp(s, bob, "bobnewyear").value("ok", false), "bob signs up");

    // The same list the file has (the file is the one both servers read).
    const json file = json::parse(std::string((const char*)kNewYear2027Data, kNewYear2027DataSize), nullptr, false);
    check(file.is_object() && file.contains("items") && file["items"].size() >= 10, "the New Year file has at least 10 items");
    if (!file.is_object() || !file.contains("items")) return 1;
    int listed = 0, worn = 0;
    for (const auto& it : file["items"]) {
        const std::string id = it.value("id", std::string());
        json r = askAs(s, bob, "asset.info", {{"id", id}});
        const json a = r.value("asset", json::object());
        if (r.value("ok", false) && a.value("kind", std::string()) == it.value("kind", std::string()) && a.value("price", -1LL) == 0 &&
            a.value("name", std::string()) == it.value("name", std::string()))
            ++listed;
        else std::cout << "      " << id << ": " << r.dump().substr(0, 200) << "\n";
        json g = askAs(s, bob, "get", {{"id", id}});
        std::string data;
        Online::base64Decode(g.value("data", std::string()), data);
        const std::string kind = it.value("kind", std::string());
        if (kind == "shirt" || kind == "pants") {   // the clothes: the picture on the template
            if (data.size() > 24 && data.compare(1, 3, "PNG") == 0) ++worn;
            continue;
        }
        const json acc = json::parse(data, nullptr, false);
        if (acc.is_object() && acc.value("format", std::string()) == "gbaccessory" && acc.contains("node") &&
            acc["node"]["children"][0]["shape"] == "Mesh")
            ++worn;
    }
    const int n = (int)file["items"].size();
    check(listed == n, "the catalog has every New Year item, free, with its kind and name (" + std::to_string(listed) + " of " + std::to_string(n) + ")");
    check(worn == n, "each one's file is a mesh accessory or a clothing picture the game can wear (" + std::to_string(worn) + ")");
    server.reset();
    std::error_code ec;
    fs::remove_all(dir, ec);
    std::cout << (failures ? "FAILED" : "all passed") << "\n";
    return failures ? 1 : 0;
}
