#include "FyxaMemorySync.h"

#include <set>

namespace FyxaMemorySync {
using json = nlohmann::json;

namespace {
std::string str(const json& j, const char* key) {
    return j.is_object() && j.contains(key) && j[key].is_string() ? j[key].get<std::string>() : std::string();
}
long long ownerOf(const json& j) {
    return j.is_object() && j.contains("owner") && j["owner"].is_number_integer() ? j["owner"].get<long long>() : 0;
}
bool isFyxa(const json& remote) {
    if (!remote.is_object() || !remote.contains("tags") || !remote["tags"].is_array()) return false;
    for (const auto& t : remote["tags"]) if (t.is_string() && t.get<std::string>() == kTag) return true;
    return false;
}
} // namespace

json toRemote(const json& local) {
    // The account keeps one text per memory: the title is its first line.
    return {{"content", str(local, "title") + "\n" + str(local, "content")},
            {"projectId", str(local, "project")}, {"memoryType", "project"},
            {"tags", json::array({kTag})}, {"importance", 3}};
}

json fromRemote(const json& remote, long long owner) {
    if (!isFyxa(remote)) return json::object();
    const std::string id = str(remote, "id"), project = str(remote, "projectId"), text = str(remote, "content");
    if (id.empty() || project.empty() || text.empty()) return json::object();
    const auto newline = text.find('\n');
    std::string title = newline == std::string::npos ? text : text.substr(0, newline);
    std::string content = newline == std::string::npos ? text : text.substr(newline + 1);
    if (title.empty()) title = "Note";
    if (content.empty()) content = title;
    if (title.size() > 160) title.resize(160);
    if (content.size() > 4096) content.resize(4096);
    const long long created = remote.contains("createdAt") && remote["createdAt"].is_number() ? remote["createdAt"].get<long long>() : 0;
    return {{"id", "account-" + id}, {"project", project}, {"title", title}, {"content", content},
            {"created_at", std::to_string(created > 100000000000LL ? created / 1000 : created)},
            {"remote_id", id}, {"owner", owner}};
}

Plan plan(const json& localEntries, const json& remoteMemories, const json& pendingDeletes, long long owner) {
    Plan p{json::array(), json::array(), json::array(), json::array()};
    if (owner <= 0) return p;
    std::set<std::string> remoteIds, localRemoteIds, deleted;
    if (pendingDeletes.is_array())
        for (const auto& d : pendingDeletes)
            if (ownerOf(d) == owner && !str(d, "remote_id").empty()) deleted.insert(str(d, "remote_id"));
    if (remoteMemories.is_array())
        for (const auto& r : remoteMemories) if (isFyxa(r) && !str(r, "id").empty()) remoteIds.insert(str(r, "id"));
    if (localEntries.is_array()) {
        for (const auto& e : localEntries) {
            const std::string rid = str(e, "remote_id");
            if (rid.empty()) {
                // Never synced: send it to this account (it becomes this account's note).
                if (ownerOf(e) == 0 || ownerOf(e) == owner) p.upload.push_back(e);
                continue;
            }
            if (ownerOf(e) != owner) continue;   // another account's note on this computer: leave it alone
            localRemoteIds.insert(rid);
            if (!remoteIds.count(rid)) p.drop.push_back(str(e, "id"));   // deleted on another computer or the website
        }
    }
    if (remoteMemories.is_array()) {
        for (const auto& r : remoteMemories) {
            const std::string rid = str(r, "id");
            if (rid.empty() || localRemoteIds.count(rid)) continue;
            if (deleted.count(rid)) continue;   // deleted here while offline: don't bring it back
            json local = fromRemote(r, owner);
            if (!local.empty()) p.add.push_back(std::move(local));
        }
    }
    for (const auto& rid : deleted) if (remoteIds.count(rid)) p.remove.push_back(rid);
    return p;
}

void linkUploaded(json& entries, json& pendingDeletes, const std::string& localId,
                  const std::string& remoteId, long long owner) {
    if (remoteId.empty()) return;
    for (auto& item : entries)
        if (str(item, "id") == localId) { item["remote_id"] = remoteId; item["owner"] = owner; return; }
    if (!pendingDeletes.is_array()) pendingDeletes = json::array();
    pendingDeletes.push_back({{"remote_id", remoteId}, {"owner", owner}});
}

} // namespace FyxaMemorySync
