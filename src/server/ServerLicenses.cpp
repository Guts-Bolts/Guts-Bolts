// Licenses and "how to use this" notes for Library creations. worker/licenses.js has the same
// rules (and the notes on why). Kept in the asset's meta: license, howto.
//   asset.license {id, license, howto}   (creator or staff; leave one out to keep it)
#include "Server.h"
#include "ServerUtil.h"
#include "../core/Account.h"
#include "../online/Protocol.h"

#include <algorithm>

using json = nlohmann::json;
using namespace ServerUtil;

namespace {
const char* kLicenses[] = {"use", "credit", "asis", "look"};
const char* kKinds[] = {"model", "audio", "decal", "plugin", "animation"};
constexpr size_t kHowToText = 1000;
template <size_t N> bool in(const char* (&list)[N], const std::string& s) {
    return std::find_if(std::begin(list), std::end(list), [&](const char* x) { return s == x; }) != std::end(list);
}
std::string sv(const json& j, const char* k) { return j.is_object() && j.contains(k) && j[k].is_string() ? j[k].get<std::string>() : std::string(); }
size_t letters(const std::string& s) {
    size_t n = 0;
    for (unsigned char c : s) if ((c & 0xC0) != 0x80) ++n;
    return n;
}
} // namespace

bool GbServer::isLicense(const std::string& k) { return in(kLicenses, k); }

// At upload: keep a known license and a filtered note on kinds that have them, nothing else.
void GbServer::cleanLicenseMeta(const std::string& kind, json& meta) {
    if (!meta.is_object()) return;
    const std::string license = sv(meta, "license"), howto = sv(meta, "howto");
    meta.erase("license");
    meta.erase("howto");
    if (!in(kKinds, kind)) return;
    if (isLicense(license)) meta["license"] = license;
    const std::string note = say(howto, kHowToText, true);
    if (!note.empty()) meta["howto"] = note;
}

json GbServer::licenseOp(const std::string& name, User& me, const json& args) {
    if (name != "asset.license") return fail("Unknown request.");
    auto it = findAsset(sv(args, "id"));
    if (it == m_assets.end()) return fail("That doesn't exist (any more).");
    Asset& a = it->second;
    if (!in(kKinds, a.kind)) return fail("Only models, sounds, decals, plugins and animations have a license.");
    if (a.creator != me.id && !isStaff(me)) return fail("Only its creator can change its license.");
    if (!a.meta.is_object()) a.meta = json::object();
    if (args.contains("license")) {
        const std::string license = sv(args, "license");
        if (!license.empty() && !isLicense(license)) return fail("Pick one of the licenses.");
        if (license.empty()) a.meta.erase("license"); else a.meta["license"] = license;
    }
    if (args.contains("howto")) {
        const std::string raw = sv(args, "howto");
        if (letters(raw) > kHowToText) return fail("Keep the note under " + std::to_string(kHowToText) + " letters.");
        const std::string note = say(raw, kHowToText, true);
        if (note.empty()) a.meta.erase("howto"); else a.meta["howto"] = note;
    }
    saveAssets();
    if (a.creator != me.id) staffDid(me, "asset-license", "Changed the license of \"" + a.name + "\" (" + a.id + ")", a.creator);
    json r = okay();
    r["asset"] = publicAsset(a, &me);
    return r;
}
