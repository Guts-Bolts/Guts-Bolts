// The C++ server's licenses on Library uploads (ServerLicenses.cpp) and Shorts (ServerVideo.cpp isShort).
// worker/test/licenses.test.mjs and worker/test/shorts.test.mjs check the website's server the same way.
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
} // namespace

int main() {
    std::srand((unsigned)Online::unixNow() ^ (unsigned)getpid());
    const fs::path dir = fs::temp_directory_path() / ("gb-licshort-" + std::to_string(std::rand()) + std::to_string(Online::unixNow()));
    fs::create_directories(dir / "account");
    fs::create_directories(dir / "data");
    setenv("GB_ACCOUNT_DIR", (dir / "account").string().c_str(), 1);
    const long long t0 = Online::unixNow();
    ServerUtil::writeFile(dir / "data" / "assets.json",
        json{{"g-obby", {{"kind", "game"}, {"name", "Obby"}, {"creator", Account::id()}, {"created", t0}, {"num", 12}}}}.dump());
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
    check(ask(s, "hello", {{"name", "Guts"}}).value("ok", false), "Guts says hello");
    check(signUp(s, bob, "bob").value("ok", false), "bob signs up");

    // --- Licenses and how-to notes (worker/test/licenses.test.mjs) ---
    const std::string sound = Online::base64Encode("ID3 some sound");
    json up = {{"kind", "audio"}, {"name", "Boss Theme"}, {"data", sound}, {"meta", {{"ext", "mp3"}, {"license", "cc0"}}}, {"access", "public"},
               {"license", "cc-by"}, {"howto", "Loop it from 0:04."}};
    json r = ask(s, "upload", up);
    check(r.value("ok", false), "an upload with a license: " + error(r));
    const std::string id = r["asset"].value("id", std::string());
    check(r["asset"].value("license", std::string()) == "cc-by" && r["asset"].value("howto", std::string()) == "Loop it from 0:04.",
          "the license box wins over the upload's own meta");
    r = askAs(s, bob, "asset.info", {{"id", id}});
    check(r["asset"].value("license", std::string()) == "cc-by", "everyone sees the license");
    up["license"] = "steal-it";
    check(error(ask(s, "upload", up)).find("licenses in the list") != std::string::npos, "a made-up license stops the upload");
    up.erase("license"); up.erase("howto"); up["name"] = "Quiet";
    r = ask(s, "upload", up);
    check(r["asset"].value("license", std::string("x")).empty(), "no license: not picked (and meta.license is ignored)");
    check(error(askAs(s, bob, "asset.license", {{"id", id}, {"license", "cc0"}})).find("Only its creator") != std::string::npos,
          "only the creator or staff change it");
    r = ask(s, "asset.license", {{"id", id}, {"license", "gb-free"}});
    check(r.value("ok", false) && r["asset"].value("license", std::string()) == "gb-free" && r["asset"].value("howto", std::string()) == "Loop it from 0:04.",
          "a new license, the note kept: " + error(r));
    r = ask(s, "asset.license", {{"id", id}, {"howto", ""}});
    check(r["asset"].value("howto", std::string("x")).empty(), "an empty note takes it off");
    check(error(ask(s, "asset.license", {{"id", "g-obby"}, {"license", "cc0"}})).find("isn't a Library upload") != std::string::npos,
          "games don't have one");
    r = askAs(s, bob, "asset.licenses");
    check(r.value("ok", false) && r["licenses"].size() == 7 && r["licenses"][0].value("id", std::string()) == "gb-free", "the choices, in order");

    // --- Shorts (worker/test/shorts.test.mjs) ---
    const std::string mp4 = std::string("\0\0\0\x18" "ftypisom", 12) + std::string(3000, '\x07');
    auto video = [&](const std::string& title, long long w, long long h, double secs) {
        json started = ask(s, "video.start", {{"title", title}, {"size", mp4.size()}, {"w", w}, {"h", h}, {"secs", secs}});
        const std::string upAt = started.value("upload", std::string());
        const std::string vid = started["video"].value("id", std::string()), t = upAt.substr(upAt.find("?t=") + 3);
        json done = s.handle(json{{"op", "video.chunk"}, {"args", {{"id", vid}, {"t", t}, {"at", 0}, {"data", Online::base64Encode(mp4)}, {"last", true}}}});
        check(done.value("ok", false), title + " arrives: " + error(done));
        return vid;
    };
    const std::string tall = video("Upright", 1080, 1920, 12.4), wide = video("Wide", 1920, 1080, 12), longTall = video("Long upright", 1080, 1920, 300);
    r = askAs(s, bob, "video.list", {{"shape", "short"}});
    check(r["videos"].size() == 1 && r["videos"][0].value("id", std::string()) == tall && r["videos"][0].value("short", false), "shape short: only the Short");
    r = askAs(s, bob, "video.list", {{"shape", "long"}});
    bool noShort = r["videos"].size() == 2;
    for (const json& v : r["videos"]) if (v.value("id", std::string()) == tall || v.contains("short")) noShort = false;
    check(noShort, "shape long: the other two");
    check(askAs(s, bob, "video.list").value("total", 0) == 3, "no shape: everything, like before");
    check(askAs(s, bob, "video.get", {{"id", tall}})["video"].value("short", false), "video.get says short too");
    (void)wide; (void)longTall;

    server.reset();
    std::error_code ec;
    fs::remove_all(dir, ec);
    if (failures) { std::cout << failures << " check(s) FAILED\n"; return 1; }
    std::cout << "all passed\n";
    return 0;
}
