// @mentions: @name in a forum post, a game comment or a profile wall post rings that person
// (bell note kind "mention", which they can switch off in Settings > Notifications).
// worker/mentions.js has the same rules (and the notes on why):
//   - @ then a username (3-20 letters, numbers and _), not stuck to a word before it
//   - at most kMaxMentions people per post
//   - not yourself, not someone already rung for the same post, nobody blocked either way
//   - the note's "about" is a link: forum/t/<id>, game/<id> or user/<number>
#include "Server.h"
#include "ServerUtil.h"

#include <algorithm>
#include <cctype>

using namespace ServerUtil;

namespace {
bool wordChar(char c) { return std::isalnum((unsigned char)c) || c == '_'; }
bool linkOk(const std::string& link) {
    for (const char* p : {"forum/t/", "game/", "user/"}) {
        const std::string pre = p;
        if (link.rfind(pre, 0) != 0) continue;
        const std::string rest = link.substr(pre.size());
        if (rest.empty() || rest.size() > 40) return false;
        return std::all_of(rest.begin(), rest.end(), [](char c) { return wordChar(c) || c == '-'; });
    }
    return false;
}
} // namespace

std::vector<std::string> GbServer::mentionNames(const std::string& text) {
    std::vector<std::string> out;
    for (size_t i = 0; i < text.size() && out.size() < kMaxMentions; ++i) {
        if (text[i] != '@') continue;
        if (i > 0) {
            const char b = text[i - 1];
            if (wordChar(b) || b == '@' || b == '.') continue;
        }
        size_t j = i + 1;
        while (j < text.size() && wordChar(text[j])) ++j;
        const size_t n = j - i - 1;
        if (n >= 3 && n <= 20) {
            std::string name = text.substr(i + 1, n);
            for (char& c : name) c = (char)std::tolower((unsigned char)c);
            if (std::find(out.begin(), out.end(), name) == out.end()) out.push_back(name);
        }
        i = j - 1;
    }
    return out;
}

int GbServer::notifyMentions(User& me, const std::string& text, const std::string& place, const std::string& link,
                             const std::vector<std::string>& skip, const std::function<bool(const User&)>& canSeeIt, bool save) {
    if (me.userId == 0 || !linkOk(link)) return 0;
    std::string quote;
    for (char c : text) {
        const bool space = c == '\n' || c == '\r' || c == '\t' || c == ' ';
        if (space) { if (!quote.empty() && quote.back() != ' ') quote += ' '; }
        else quote += c;
    }
    quote = quote.substr(0, 60);
    int rung = 0;
    for (const std::string& name : mentionNames(text)) {
        User* u = findUsername(name);
        if (!u || u == &me || std::find(skip.begin(), skip.end(), u->id) != skip.end()) continue;
        if (blocks(me, *u) || blocks(*u, me)) continue;
        if (canSeeIt && !canSeeIt(*u)) continue;
        notify(u, "mention", (me.username.empty() ? me.name : me.username) + " mentioned you in " + place + ": \"" + quote + "\"", link, save);
        ++rung;
    }
    return rung;
}
