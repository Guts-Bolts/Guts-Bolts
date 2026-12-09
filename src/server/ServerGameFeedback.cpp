// Player feedback for games: players send a bug report, an idea or a note to a game's creator,
// who reads them in an inbox. worker/game-feedback.js has the same rules (and the notes on why).
// Kept in feedback.json: {game id: {items: [{id, by, kind, text, at, done}], rang}}
//   feedback.send {game, kind, text}   feedback.list {game, show}   feedback.mark {game, id, done}   feedback.delete {game, id}
#include "Server.h"
#include "ServerUtil.h"
#include "../core/Account.h"
#include "../online/Protocol.h"

#include <algorithm>

using json = nlohmann::json;
using namespace ServerUtil;

namespace {
const char* kKinds[] = {"bug", "idea", "other"};
constexpr size_t    kFeedbackMin = 3, kFeedbackText = 1000, kFeedbackKept = 500;
constexpr long long kFeedbackWait = 600, kFeedbackRing = 3600;
bool isKind(const std::string& k) { return std::find(std::begin(kKinds), std::end(kKinds), k) != std::end(kKinds); }
size_t letters(const std::string& s) {   // code points, like the website counts them
    size_t n = 0;
    for (unsigned char c : s) if ((c & 0xC0) != 0x80) ++n;
    return n;
}
} // namespace

void GbServer::saveFeedback() { writeFile(m_opts.data / "feedback.json", m_feedback.dump(1)); }
void GbServer::loadFeedback() {
    std::string text;
    if (readFile(m_opts.data / "feedback.json", text)) {
        json j = json::parse(text, nullptr, false);
        if (j.is_object()) m_feedback = j;
    }
}

json GbServer::feedbackOp(const std::string& name, User& me, const json& args) {
    auto str = [&](const char* k) { return args.contains(k) && args[k].is_string() ? args[k].get<std::string>() : std::string(); };
    auto it = findAsset(str("game"));
    if (it == m_assets.end() || it->second.kind != "game") return fail("That game doesn't exist (any more).");
    Asset& a = it->second;
    const long long t = Online::unixNow();
    json& box = m_feedback[a.id];
    if (!box.is_object()) box = json::object();
    if (!box.contains("items") || !box["items"].is_array()) box["items"] = json::array();
    json& items = box["items"];
    auto itemJson = [&](const json& x) {
        const User* u = findUser(x.value("by", std::string()));
        json by = u && u->userId > 0 ? json{{"id", u->id}, {"userId", u->userId}, {"name", u->name}, {"username", u->username}}
                                     : json{{"id", ""}, {"userId", 0}, {"name", "(deleted)"}, {"username", ""}};
        return json{{"id", x.value("id", std::string())}, {"kind", x.value("kind", std::string())}, {"text", x.value("text", std::string())},
                    {"at", x.value("at", 0LL)}, {"done", x.value("done", false)}, {"by", by}};
    };
    if (name == "feedback.send") {
        if (me.userId == 0) return fail("Sign up to send feedback.");
        if (!canSee(a, me)) return fail(noPlayText(a));
        if (a.creator == me.id) return fail("This is your own game. Its feedback is in your inbox.");
        User* owner = findUser(a.creator);
        if (owner && (blocks(me, *owner) || blocks(*owner, me))) return fail("You can't send feedback to this game.");
        const std::string kind = str("kind");
        if (!isKind(kind)) return fail("Pick what it is: a bug, an idea or something else.");
        const std::string text = say(str("text"), kFeedbackText, true);
        if (letters(text) < kFeedbackMin) return fail("Write a little more, so the creator knows what you mean.");
        long long& last = m_lastPost["fb:" + a.id + ":" + me.id];
        if (t - last < kFeedbackWait) return fail("You just sent feedback for this game. Wait a few minutes before sending more.");
        last = t;
        items.insert(items.begin(), json{{"id", Account::randomHex(6)}, {"by", me.id}, {"kind", kind}, {"text", text}, {"at", t}, {"done", false}});
        if (items.size() > kFeedbackKept) items.erase(items.begin() + kFeedbackKept, items.end());
        if (owner && t - box.value("rang", 0LL) >= kFeedbackRing) {
            box["rang"] = t;
            int open = 0;
            for (const json& x : items) if (!x.value("done", false)) ++open;
            notify(owner, "feedback", "New player feedback for " + a.name + " (" + std::to_string(open) + " open).", a.id);
        }
        saveFeedback();
        return okay();
    }
    if (a.creator != me.id && !isStaff(me)) return fail("Only the game's creator can read its feedback.");
    if (name == "feedback.list") {
        std::string show = str("show");
        if (show != "done" && show != "all" && !isKind(show)) show = "open";
        json counts = {{"open", 0}, {"done", 0}, {"bug", 0}, {"idea", 0}, {"other", 0}}, list = json::array();
        for (const json& x : items) {
            const bool done = x.value("done", false);
            const std::string kind = x.value("kind", std::string());
            if (done) counts["done"] = counts["done"].get<int>() + 1;
            else {
                counts["open"] = counts["open"].get<int>() + 1;
                if (isKind(kind)) counts[kind] = counts[kind].get<int>() + 1;
            }
            const bool keep = show == "all" || (show == "open" ? !done : show == "done" ? done : !done && kind == show);
            if (keep && list.size() < 200) list.push_back(itemJson(x));
        }
        json r = okay();
        r["game"] = {{"id", a.id}, {"name", a.name}};
        r["show"] = show;
        r["counts"] = counts;
        r["items"] = list;
        return r;
    }
    const std::string id = str("id");
    auto x = std::find_if(items.begin(), items.end(), [&](const json& y) { return y.value("id", std::string()) == id; });
    if (id.empty() || x == items.end()) return fail("That feedback is already gone.");
    if (name == "feedback.mark") {
        (*x)["done"] = !(args.contains("done") && args["done"].is_boolean() && !args["done"].get<bool>());
        saveFeedback();
        json r = okay();
        r["item"] = itemJson(*x);
        return r;
    }
    if (name == "feedback.delete") {
        items.erase(x);
        saveFeedback();
        return okay();
    }
    return fail("Unknown request.");
}
