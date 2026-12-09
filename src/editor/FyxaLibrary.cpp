#include "FyxaLibrary.h"

#include <algorithm>
#include <array>

namespace FyxaLibrary {
using json = nlohmann::json;

namespace {
std::string str(const json& j, const char* key) {
    return j.is_object() && j.contains(key) && j[key].is_string() ? j[key].get<std::string>() : std::string();
}
long long num(const json& j, const char* key) {
    return j.is_object() && j.contains(key) && j[key].is_number() ? j[key].get<long long>() : 0;
}
bool insertable(const std::string& kind) { return kind == "model" || kind == "decal" || kind == "audio"; }
} // namespace

json listArgs(const json& toolArgs, std::string& error) {
    error.clear();
    std::string kind = str(toolArgs, "kind");
    if (kind.empty()) kind = "model";
    if (kind == "sound") kind = "audio";
    if (!insertable(kind)) { error = "kind must be model, decal or audio."; return json::object(); }
    std::string query = str(toolArgs, "query");
    if (query.size() > 100) query.resize(100);
    int limit = toolArgs.is_object() && toolArgs.contains("limit") && toolArgs["limit"].is_number_integer()
        ? toolArgs["limit"].get<int>() : 10;
    limit = std::clamp(limit, 1, 20);
    return {{"kind", kind}, {"query", query}, {"limit", limit}, {"sort", "popular"}};
}

json summarize(const json& assets, const std::string& myId, std::size_t limit) {
    json out = json::array();
    if (!assets.is_array()) return out;
    for (const auto& a : assets) {
        if (out.size() >= limit) break;
        const std::string id = str(a, "id"), kind = str(a, "kind");
        if (id.empty() || !insertable(kind)) continue;
        const long long price = std::max(0LL, num(a, "price"));
        json item = {{"id", id}, {"name", str(a, "name")}, {"kind", kind}, {"creator", str(a, "creatorName")},
                     {"price_bolts", price}, {"free", price == 0}};
        if (!myId.empty() && str(a, "creator") == myId) item["yours"] = true;
        const long long up = num(a, "likes"), votes = up + num(a, "dislikes");
        if (votes > 0) item["liked_percent"] = (up * 100 + votes / 2) / votes;
        std::string about = str(a, "description");
        if (about.size() > 140) about = about.substr(0, 137) + "...";
        if (!about.empty()) item["about"] = about;
        out.push_back(std::move(item));
    }
    return out;
}

Next decide(const json& asset, bool owned, const std::string& myId, std::string& why) {
    why.clear();
    const std::string id = str(asset, "id"), kind = str(asset, "kind");
    if (id.empty()) { why = "That Library item wasn't found."; return Next::Refuse; }
    if (!insertable(kind)) { why = "Fyxa can add models, decals and sounds from the Library, not this kind of item."; return Next::Refuse; }
    if (num(asset, "price") <= 0 || owned || (!myId.empty() && str(asset, "creator") == myId)) return Next::Insert;
    return Next::AskToBuy;
}

std::string buyQuestion(const json& asset) {
    const long long price = num(asset, "price");
    std::string name = str(asset, "name");
    if (name.empty()) name = "this item";
    std::string creator = str(asset, "creatorName");
    return "Fyxa wants to buy \"" + name + "\"" + (creator.empty() ? std::string() : " by " + creator) + " for " +
           std::to_string(price) + (price == 1 ? " Bolt" : " Bolts") + " and add it to your game. Buy it?";
}

bool alwaysAsks(const std::string& action) {
    static const std::array<const char*, 8> kList = {
        "buy", "spend", "publish", "trade", "message", "friend", "group", "account-delete"};
    return std::any_of(kList.begin(), kList.end(), [&](const char* a) { return action == a; });
}

} // namespace FyxaLibrary
