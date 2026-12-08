// The C++ server's group channels (worker/test/group-channels.test.mjs checks the website's):
// Discord-style chat pages in groups, unread counts, permissions, mutes and slow mode.
#include "core/Account.h"
#include "online/Protocol.h"
#include "server/Server.h"
#include "server/ServerUtil.h"

#include <monocypher.h>

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <memory>
#include <string>
#include <vector>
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
    const fs::path dir = fs::temp_directory_path() / ("gb-gc-" + std::to_string(std::rand()) + std::to_string(Online::unixNow()));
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
    Other bob, cat;
    std::string gid, room;
    {
        auto server = startServer();
        if (!server) { std::cout << "FAIL  couldn't start: " << err << "\n"; return 1; }
        GbServer& s = *server;
        check(ask(s, "hello", {{"name", "Guts"}}).value("ok", false), "Guts says hello");
        check(signUp(s, bob, "bob").value("ok", false), "bob signs up");
        check(signUp(s, cat, "cat").value("ok", false), "cat signs up");
        json r = ask(s, "groups.create", {{"name", "Builders"}});
        gid = r["group"].value("id", std::string());
        check(askAs(s, bob, "groups.join", {{"id", gid}}).value("ok", false), "bob joins");

        r = askAs(s, bob, "groups.channels", {{"id", gid}});
        check(r["channels"].size() == 2 && r["channels"][0].value("name", std::string()) == "general" && !r.value("canManage", true), "#general and #announcements to start");
        check(error(askAs(s, cat, "groups.channels", {{"id", gid}})).find("Join") != std::string::npos, "only members see them");

        r = ask(s, "groups.channelSend", {{"id", gid}, {"channel", "general"}, {"text", "Hello builders"}});
        check(r.value("ok", false), "Guts talks: " + error(r));
        const long long first = r["messages"][0].value("id", 0LL);
        ask(s, "groups.channelSend", {{"id", gid}, {"channel", "general"}, {"text", "Second"}});
        check(askAs(s, bob, "groups.channels", {{"id", gid}})["channels"][0].value("unread", 0) == 2, "bob has two unread");
        check(askAs(s, bob, "groups.get", {{"id", gid}}).value("channelUnread", 0) == 2, "the group page knows too");
        r = askAs(s, bob, "groups.channelRead", {{"id", gid}, {"channel", "general"}});
        check(r["messages"].size() == 2 && r.value("canTalk", false), "bob reads them");
        check(askAs(s, bob, "groups.channels", {{"id", gid}})["channels"][0].value("unread", 9) == 0, "and they're read");
        r = askAs(s, bob, "groups.channelSend", {{"id", gid}, {"channel", "general"}, {"text", "hi"}, {"reply", first}});
        check(r["messages"][0]["reply"].value("id", 0LL) == first, "replies");
        const long long mine = r["messages"][0].value("id", 0LL);
        check(error(ask(s, "groups.channelEditMessage", {{"id", gid}, {"channel", "general"}, {"message", mine}, {"text", "x"}})).find("own") != std::string::npos, "only your own edits");
        check(askAs(s, bob, "groups.channelEditMessage", {{"id", gid}, {"channel", "general"}, {"message", mine}, {"text", "hey"}})["message"].value("edited", 0LL) > 0, "bob edits his");
        check(ask(s, "groups.channelReact", {{"id", gid}, {"channel", "general"}, {"message", mine}, {"emoji", "\xF0\x9F\x91\x8D"}}).value("ok", false), "reactions");
        check(error(askAs(s, bob, "groups.channelDeleteMessage", {{"id", gid}, {"channel", "general"}, {"message", first}})).find("own") != std::string::npos, "members can't delete others'");
        check(error(askAs(s, bob, "groups.channelSend", {{"id", gid}, {"channel", "announcements"}, {"text", "x"}})).find("Shout") != std::string::npos, "announcements: Shout ranks only");

        check(error(askAs(s, bob, "groups.channelSave", {{"id", gid}, {"name", "mine"}})).find("rank") != std::string::npos, "members can't make channels");
        r = ask(s, "groups.channelSave", {{"id", gid}, {"name", "Admin Room"}, {"see", 200}, {"talk", 200}, {"category", "Staff"}});
        room = r["channel"].value("id", std::string());
        check(r["channel"].value("name", std::string()) == "admin-room", "the owner makes #admin-room: " + error(r));
        check(askAs(s, bob, "groups.channels", {{"id", gid}})["channels"].size() == 2, "members can't see it");
        r = ask(s, "groups.channelOrder", {{"id", gid}, {"order", {room, "general"}}});
        check(r["channels"][0].value("id", std::string()) == room, "reordered");

        check(ask(s, "groups.channelMute", {{"id", gid}, {"user", bob.id}, {"minutes", 10}}).value("ok", false), "Guts mutes bob");
        check(error(askAs(s, bob, "groups.channelSend", {{"id", gid}, {"channel", "general"}, {"text", "x"}})).find("muted") != std::string::npos, "bob can't talk");
        ask(s, "groups.channelMute", {{"id", gid}, {"user", bob.id}, {"minutes", 0}});
        check(askAs(s, bob, "groups.channelSend", {{"id", gid}, {"channel", "general"}, {"text", "one"}}).value("ok", false), "unmuted");
        ask(s, "groups.channelSave", {{"id", gid}, {"channel", "general"}, {"name", "general"}, {"slow", 60}});
        check(error(askAs(s, bob, "groups.channelSend", {{"id", gid}, {"channel", "general"}, {"text", "two"}})).find("Slow") != std::string::npos, "slow mode");
        check(askAs(s, cat, "groups.join", {{"id", gid}}).value("ok", false) && askAs(s, cat, "groups.channels", {{"id", gid}})["channels"][1].value("unread", 9) == 0,
              "new members start with nothing unread");

        // Deleted messages stop counting, and replies to someone you blocked hide their words.
        const long long secret = askAs(s, cat, "groups.channelSend", {{"id", gid}, {"channel", "general"}, {"text", "secret words"}})["messages"][0].value("id", 0LL);
        check(askAs(s, bob, "block.add", {{"user", "cat"}}).value("ok", false), "bob blocks cat");
        ask(s, "groups.channelSend", {{"id", gid}, {"channel", "general"}, {"text", "nice"}, {"reply", secret}});
        const long long oops = ask(s, "groups.channelSend", {{"id", gid}, {"channel", "general"}, {"text", "oops"}})["messages"][0].value("id", 0LL);
        check(askAs(s, bob, "groups.channels", {{"id", gid}})["channels"][0].value("unread", 0) == 2, "bob: 2 unread (not counting cat)");
        check(ask(s, "groups.channelDeleteMessage", {{"id", gid}, {"channel", "general"}, {"message", oops}}).value("ok", false), "Guts deletes oops");
        check(askAs(s, bob, "groups.channels", {{"id", gid}})["channels"][0].value("unread", 0) == 1, "the deleted one stops counting");
        r = askAs(s, bob, "groups.channelRead", {{"id", gid}, {"channel", "general"}});
        check(r.dump().find("secret words") == std::string::npos && r["messages"].back()["reply"].value("hidden", false), "bob never sees cat's words in a reply");
        check(ask(s, "groups.channelRead", {{"id", gid}, {"channel", "general"}})["messages"].back()["reply"].value("text", std::string()) == "secret words", "others still do");
    }
    {
        auto server = startServer();
        if (!server) { std::cout << "FAIL  couldn't start again: " << err << "\n"; return 1; }
        GbServer& s = *server;
        json r = ask(s, "groups.channelRead", {{"id", gid}, {"channel", "general"}});
        check(r["messages"].size() == 6 && ask(s, "groups.channels", {{"id", gid}})["channels"][0].value("id", std::string()) == room, "kept after a restart");
        check(ask(s, "groups.channelRemove", {{"id", gid}, {"channel", room}})["channels"].size() == 2, "channels can be deleted");
    }
    std::error_code ec;
    fs::remove_all(dir, ec);
    std::cout << (failures ? "\nFAILED: " + std::to_string(failures) + "\n" : "\nAll group channel checks passed.\n");
    return failures ? 1 : 0;
}
