// The C++ server's Videos playlists and creator stats (ServerVideoPlaylists.cpp;
// worker/test/video-playlists.test.mjs checks the website's).
#include "core/Account.h"
#include "online/Protocol.h"
#include "server/Server.h"
#include "server/ServerUtil.h"

#include <monocypher.h>

#include <cmath>
#include <cstdlib>
#include <functional>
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
    const fs::path dir = fs::temp_directory_path() / ("gb-playlist-" + std::to_string(std::rand()) + std::to_string(Online::unixNow()));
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
    // An MP4's first bytes ("ftyp" at byte 4) and some more, and words pretending to be a video.
    std::string mp4 = std::string("\0\0\0\x18" "ftypisom", 12) + std::string(3000, '\x07');
    const std::string words = "hello, I am not a video at all, just some words";
    const std::string jpg = Online::base64Encode(std::string("\xff\xd8\xff\xe0", 4) + std::string(60, '\x03'));
    auto noAccount = [](GbServer& s, const std::string& op, const json& args) { return s.handle(json{{"op", op}, {"args", args}}); };
    // Send a file the way worker/index.js does: in pieces of `piece` bytes.
    auto sendFile = [&](GbServer& s, const json& started, const std::string& data, size_t piece) {
        const std::string up = started.value("upload", std::string());
        const std::string id = started["video"].value("id", std::string()), t = up.substr(up.find("?t=") + 3);
        json r;
        for (size_t at = 0; at < data.size() || at == 0; at += piece) {
            const bool last = at + piece >= data.size();
            r = noAccount(s, "video.chunk", {{"id", id}, {"t", t}, {"at", at}, {"data", Online::base64Encode(data.substr(at, piece))}, {"last", last}});
            if (!r.value("ok", false) || last) break;
        }
        return r;
    };
    Other bob, cat;
    {
        auto server = startServer();
        if (!server) { std::cout << "FAIL  couldn't start: " << err << "\n"; return 1; }
        GbServer& s = *server;
        check(ask(s, "hello", {{"name", "Guts"}}).value("ok", false), "Guts says hello");
        check(signUp(s, bob, "bob").value("ok", false), "bob signs up");
        check(signUp(s, cat, "cat").value("ok", false), "cat signs up");
        // Staff's videos go public straight away; bob's waits for a check.
        auto upload = [&](std::function<json(const std::string&, const json&)> as, const std::string& title, long long secs) {
            json r = as("video.start", {{"title", title}, {"cat", "gaming"}, {"size", mp4.size()}, {"secs", secs}});
            r = sendFile(s, r, mp4, 5000);
            return r.contains("video") ? r["video"].value("id", std::string()) : std::string();
        };
        auto staff = [&](const std::string& op, const json& a) { return ask(s, op, a); };
        auto asBob = [&](const std::string& op, const json& a) { return askAs(s, bob, op, a); };
        auto asCat = [&](const std::string& op, const json& a) { return askAs(s, cat, op, a); };
        const std::string one = upload(staff, "One", 120), two = upload(staff, "Two", 30), three = upload(staff, "Three", 60);
        const std::string waiting = upload(asBob, "Bob waits", 10);
        check(!one.empty() && !waiting.empty(), "videos uploaded");

        // Playlists.
        check(!noAccount(s, "video.playlistMake", {{"title", "x"}}).value("ok", true), "no account, no playlists");
        check(error(asCat("video.playlistMake", {{"title", " "}})).find("name") != std::string::npos, "a name is needed");
        check(error(asCat("video.playlistMake", {{"title", "x"}, {"video", waiting}})).find("can't go in") != std::string::npos, "not someone else's hidden video");
        json r = asCat("video.playlistMake", {{"title", "Best ones"}, {"video", one}});
        check(r.value("ok", false), "cat makes a playlist: " + error(r));
        const std::string pl = r["playlist"].value("id", std::string());
        check(pl.rfind("pl-", 0) == 0 && pl.size() == 15, "playlist ids look like pl-<12 hex>");
        asCat("video.playlistAdd", {{"id", pl}, {"video", two}});
        asCat("video.playlistAdd", {{"id", pl}, {"video", three}});
        asCat("video.playlistAdd", {{"id", pl}, {"video", three}});
        auto titles = [](const json& p) { std::string out; for (const json& v : p["videos"]) out += v.value("title", std::string()) + ","; return out; };
        r = asBob("video.playlist", {{"id", pl}});
        check(r.value("ok", false) && titles(r["playlist"]) == "One,Two,Three,", "in order, once each: " + titles(r["playlist"]));
        check(r["playlist"].value("secs", 0LL) == 210 && r["playlist"].value("count", 0) == 3 && r["playlist"].value("first", std::string()) == one, "count, length and first");
        check(titles(asCat("video.playlistMove", {{"id", pl}, {"video", three}, {"to", 0}})["playlist"]) == "Three,One,Two,", "move to the top");
        check(titles(asCat("video.playlistMove", {{"id", pl}, {"video", three}, {"to", 2}})["playlist"]) == "One,Two,Three,", "move to the bottom");
        check(titles(asCat("video.playlistAdd", {{"id", pl}, {"video", two}, {"on", false}})["playlist"]) == "One,Three,", "take one out");
        check(error(asBob("video.playlistAdd", {{"id", pl}, {"video", two}})).find("Only the person") != std::string::npos, "only the maker changes it");
        r = asCat("video.playlists", {{"video", one}});
        check(r["playlists"].size() == 1 && r["playlists"][0].value("has", false), "the save box knows it's in there");
        check(!asCat("video.playlists", {{"video", two}})["playlists"][0].value("has", true), "and that this one isn't");
        // Private.
        check(asCat("video.playlistEdit", {{"id", pl}, {"title", "Secret"}, {"open", false}}).value("ok", false), "made private");
        check(!asBob("video.playlist", {{"id", pl}}).value("ok", true), "private: bob can't see it");
        check(asBob("video.playlists", {{"by", "cat"}})["playlists"].empty(), "or on cat's channel");
        check(ask(s, "video.playlist", {{"id", pl}}).value("ok", false), "staff can");

        // Stats.
        asBob("video.get", {{"id", one}});
        asCat("video.get", {{"id", one}});
        asBob("video.get", {{"id", two}});
        ask(s, "video.get", {{"id", one}});   // (the uploader's own view doesn't count)
        asBob("video.watched", {{"id", one}, {"secs", 90}});
        asCat("video.watched", {{"id", one}, {"secs", 9999}});   // (at most the video's length + 5)
        ask(s, "video.watched", {{"id", one}, {"secs", 50}});   // (not the uploader)
        asBob("video.watched", {{"id", two}, {"secs", 15}});
        check(error(asBob("video.stats", {{"by", "Guts"}})).find("your own") != std::string::npos, "only your own stats");
        r = ask(s, "video.stats", {{"days", 7}});
        check(r.value("ok", false) && r["days"].size() == 7, "seven days: " + error(r));
        check(r["days"][6].value("views", 0LL) == 3 && r["days"][6].value("secs", 0LL) == 90 + 125 + 15, "today's views and watch time");
        check(r["totals"].value("videos", 0LL) == 3 && r["totals"].value("watched", 0LL) == 230, "totals");
        check(r["videos"][0].value("title", std::string()) == "One" && r["videos"][0].value("avgSecs", 0LL) == 108, "most viewed first, and how long people stay");
        check(std::abs(r["videos"][0].value("avgPart", 0.0) - 0.896) < 1e-9, "as a part of the video");
    }
    {
        auto server = startServer();   // (comes back after a restart)
        GbServer& s = *server;
        json r = askAs(s, cat, "video.playlists", json::object());
        check(r["playlists"].size() == 1 && r["playlists"][0].value("title", std::string()) == "Secret", "playlists are kept after a restart");
        check(ask(s, "video.stats", json::object())["totals"].value("watched", 0LL) == 230, "and so are stats");
        const std::string pl = r["playlists"][0].value("id", std::string());
        check(!askAs(s, bob, "video.playlistDelete", {{"id", pl}}).value("ok", true), "only the maker deletes it");
        check(askAs(s, cat, "video.playlistDelete", {{"id", pl}}).value("ok", false), "cat deletes it");
        check(askAs(s, cat, "video.playlists", json::object())["playlists"].empty(), "gone");
    }
    std::error_code ec;
    fs::remove_all(dir, ec);
    std::cout << (failures ? "\nFAILED: " + std::to_string(failures) + "\n" : "\nAll playlist and stats checks passed.\n");
    return failures ? 1 : 0;
}
