// Licenses and "how to use this" notes on Library uploads (sounds, decals, models, plugins and
// animations). worker/licenses.js has the same rules (and the notes on why):
//   - the license is one word from kLicenses ("" = not picked yet: ask the creator)
//   - the note is plain text, kHowto letters at most, cleaned like descriptions
//   - set with upload {..., license, howto} or later with asset.license; only the creator or staff
//   asset.license {id, license?, howto?} -> {asset}        asset.licenses {} -> {licenses, kinds}
// Kept in the asset's meta as "license" and "howto" (whatever an upload's own meta said is ignored).
#include "Server.h"
#include "ServerUtil.h"
#include "../online/Protocol.h"

#include <algorithm>
#include <cctype>

using json = nlohmann::json;
using namespace ServerUtil;

namespace {
struct License { const char* id; const char* name; const char* text; const char* link; };
// (Keep in step with LICENSES in worker/licenses.js: the website shows the words.)
const License kLicenses[] = {
    {"gb-free", "Free to use in Guts&Bolts", "Anyone can use it in their Guts&Bolts games and creations. No credit needed.", ""},
    {"credit", "Free to use, give credit", "Anyone can use it in their Guts&Bolts games and creations, as long as they name you somewhere (like a credits board or the description).", ""},
    {"cc0", "CC0 (public domain)", "Anyone can use it for anything, anywhere, even outside Guts&Bolts. No credit needed.", "https://creativecommons.org/publicdomain/zero/1.0/"},
    {"cc-by", "CC BY 4.0", "Anyone can use and change it for anything, anywhere, as long as they credit you.", "https://creativecommons.org/licenses/by/4.0/"},
    {"cc-by-sa", "CC BY-SA 4.0", "Anyone can use and change it, as long as they credit you and share their changed version under the same license.", "https://creativecommons.org/licenses/by-sa/4.0/"},
    {"cc-by-nc", "CC BY-NC 4.0", "Anyone can use and change it if they credit you, but not to make money (no selling it, or games that sell things because of it).", "https://creativecommons.org/licenses/by-nc/4.0/"},
    {"ask", "Ask me first", "You keep all rights. People should message you and get a yes before they use it.", ""},
};
const char* const kKinds[] = {"audio", "model", "decal", "plugin", "animation"};
constexpr size_t kHowto = 1000;

bool licensedKind(const std::string& kind) {
    for (const char* k : kKinds) if (kind == k) return true;
    return false;
}
// "" (not picked), a word from kLicenses, or ok=false when it's neither.
std::string licenseWord(const json& x, bool& ok) {
    ok = true;
    if (x.is_null()) return "";
    if (!x.is_string()) { ok = false; return ""; }
    std::string w = x.get<std::string>();
    const auto first = w.find_first_not_of(" \t\r\n"), last = w.find_last_not_of(" \t\r\n");
    w = first == std::string::npos ? "" : w.substr(first, last - first + 1);
    std::transform(w.begin(), w.end(), w.begin(), [](unsigned char c) { return (char)std::tolower(c); });
    if (w.empty()) return "";
    for (const License& l : kLicenses) if (w == l.id) return w;
    ok = false;
    return "";
}
} // namespace

std::string GbServer::licenseSet(const std::string& kind, json& meta, const json& args) const {
    const bool hasLicense = args.contains("license"), hasHowto = args.contains("howto");
    if (!licensedKind(kind)) {
        const bool asked = (hasLicense && args["license"].is_string() && !args["license"].get<std::string>().empty()) ||
                           (hasHowto && args["howto"].is_string() && !args["howto"].get<std::string>().empty());
        return asked ? "Only Library uploads (sounds, decals, models, plugins and animations) have a license." : "";
    }
    if (!meta.is_object()) meta = json::object();
    if (hasLicense) {
        bool ok = true;
        const std::string w = licenseWord(args["license"], ok);
        if (!ok) return "Pick one of the licenses in the list.";
        if (w.empty()) meta.erase("license"); else meta["license"] = w;
    }
    if (hasHowto) {
        const std::string note = say(args["howto"].is_string() ? args["howto"].get<std::string>() : std::string(), kHowto, true);
        if (note.empty()) meta.erase("howto"); else meta["howto"] = note;
    }
    return "";
}

void GbServer::licenseJson(const Asset& a, json& out) const {
    if (!licensedKind(a.kind)) return;
    out["license"] = a.meta.is_object() ? a.meta.value("license", std::string()) : std::string();
    out["howto"] = a.meta.is_object() ? a.meta.value("howto", std::string()) : std::string();
}

json GbServer::licenseOp(const std::string& name, User& me, const json& args) {
    if (name == "asset.licenses") {
        json list = json::array(), kinds = json::array();
        for (const License& l : kLicenses) {
            json j = {{"id", l.id}, {"name", l.name}, {"text", l.text}};
            if (*l.link) j["link"] = l.link;
            list.push_back(j);
        }
        for (const char* k : kKinds) kinds.push_back(k);
        json r = okay(); r["licenses"] = list; r["kinds"] = kinds; return r;
    }
    std::string id = args.contains("id") && args["id"].is_string() ? args["id"].get<std::string>() : "";
    if (id.rfind("gb:", 0) == 0) id = id.substr(3);
    auto it = findAsset(Online::cleanText(id, 80));
    if (it == m_assets.end() || !licensedKind(it->second.kind)) return fail("That isn't a Library upload (any more).");
    Asset& a = it->second;
    if (a.creator != me.id && !isStaff(me)) return fail("Only its creator or staff can change its license.");
    json meta = a.meta;
    if (std::string why = licenseSet(a.kind, meta, args); !why.empty()) return fail(why);
    a.meta = meta;
    saveAssets();
    json r = okay(); r["asset"] = publicAsset(a, &me); return r;
}
