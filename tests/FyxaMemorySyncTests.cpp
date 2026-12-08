// Fyxa's memory following your account: what gets sent, taken back, dropped and deleted.
#include "editor/FyxaMemoryStore.h"
#include "editor/FyxaMemorySync.h"

#include <chrono>
#include <filesystem>
#include <iostream>

namespace fs = std::filesystem;
using json = nlohmann::json;
namespace {
int failures = 0;
void check(bool ok, const char* label) { std::cout << (ok ? "ok    " : "FAIL  ") << label << "\n"; if (!ok) ++failures; }
json remote(const std::string& id, const std::string& project, const std::string& text, bool fyxa = true) {
    return {{"id", id}, {"projectId", project}, {"content", text}, {"createdAt", 1796000000000LL},
            {"tags", fyxa ? json::array({FyxaMemorySync::kTag}) : json::array({"website"})}};
}
}

int main() {
    using namespace FyxaMemorySync;
    const long long me = 42, other = 7;

    // ---- one note there and back
    const json local = {{"id", "memory-1"}, {"project", "City"}, {"title", "Roads"}, {"content", "Grid roads, stone walls."}};
    const json args = toRemote(local);
    check(args["content"] == "Roads\nGrid roads, stone walls." && args["projectId"] == "City" && args["tags"][0] == kTag,
          "a note goes to the account with its title as the first line and the Fyxa tag");
    const json back = fromRemote(remote("r1", "City", "Roads\nGrid roads, stone walls."), me);
    check(back["title"] == "Roads" && back["content"] == "Grid roads, stone walls." && back["remote_id"] == "r1" &&
          back["owner"] == me && back["project"] == "City", "an account note comes back as the same local note");
    check(fromRemote(remote("r9", "City", "Website note", false), me).empty(), "memories that aren't Fyxa Studio notes are left out");

    // ---- the plan
    const json entries = json::array({
        {{"id", "memory-new"}, {"project", "City"}, {"title", "A"}, {"content", "new here"}},                          // upload
        {{"id", "account-r1"}, {"project", "City"}, {"title", "B"}, {"content", "b"}, {"remote_id", "r1"}, {"owner", me}},   // keep
        {{"id", "account-r2"}, {"project", "City"}, {"title", "C"}, {"content", "c"}, {"remote_id", "r2"}, {"owner", me}},   // drop
        {{"id", "account-r7"}, {"project", "City"}, {"title", "D"}, {"content", "d"}, {"remote_id", "r7"}, {"owner", other}} // someone else's
    });
    const json remotes = json::array({remote("r1", "City", "B\nb"), remote("r3", "Space", "Controls\nWASD"),
                                      remote("r4", "City", "Gone\nx"), remote("r5", "City", "web", false)});
    const json pending = json::array({{{"remote_id", "r4"}, {"owner", me}}});
    const Plan p = plan(entries, remotes, pending, me);
    check(p.upload.size() == 1 && p.upload[0]["id"] == "memory-new", "uploads only notes not in the account yet");
    check(p.add.size() == 1 && p.add[0]["remote_id"] == "r3", "takes back notes saved on another computer");
    check(p.drop.size() == 1 && p.drop[0] == "account-r2", "drops notes deleted on another computer or the website");
    check(p.remove.size() == 1 && p.remove[0] == "r4", "deletes from the account what was deleted here while offline");
    const Plan forOther = plan(entries, json::array(), json::array(), other);
    check(forOther.drop.size() == 1 && forOther.drop[0] == "account-r7" && forOther.upload.size() == 1,
          "another account never touches the first account's notes");
    check(plan(entries, remotes, pending, 0).upload.empty() && plan(entries, remotes, pending, 0).add.empty(),
          "nothing happens when not signed in");

    // ---- the store keeps account deletes until they are sent
    const fs::path file = fs::temp_directory_path() / ("fyxa-memsync-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count())) / "m.json";
    FyxaMemoryStore store(file);
    std::string error;
    check(store.edit([&](json& e, json&) { e.push_back(p.add[0]); }, error) && error.empty(), "adds an account note locally");
    check(store.list("Space", error).size() == 1, "the account note is searchable locally");
    check(store.remove("Space", "account-r3", error), "deletes it locally");
    json pend;
    store.all(pend, error);
    check(pend.size() == 1 && pend[0]["remote_id"] == "r3" && pend[0]["owner"] == me, "remembers to delete it from the account too");
    check(store.save("Space", "Plain", "local only", error).is_object(), "saving still works with a delete waiting");
    store.all(pend, error);
    check(pend.size() == 1, "saving keeps the waiting delete");
    check(!store.edit([&](json& e, json&) { e.push_back({{"id", 5}}); }, error) && !error.empty(), "refuses a broken note");
    fs::remove_all(file.parent_path());

    // ---- linking a note after its upload answers
    {
        json e = json::array({{{"id", "a"}, {"project", "P"}, {"title", "T"}, {"content", "c"}}});
        json p = json::array();
        FyxaMemorySync::linkUploaded(e, p, "a", "r1", 7);
        check(e[0].value("remote_id", std::string()) == "r1" && e[0].value("owner", 0LL) == 7 && p.empty(),
              "an uploaded note is linked to its account copy");
        json gone = json::array(), p2 = json::array();
        FyxaMemorySync::linkUploaded(gone, p2, "a", "r2", 7);
        check(p2.size() == 1 && p2[0].value("remote_id", std::string()) == "r2" && p2[0].value("owner", 0LL) == 7,
              "a note deleted while uploading gets its account copy deleted too");
        const auto again = FyxaMemorySync::plan(gone, json::array({{{"id", "r2"}, {"projectId", "P"}, {"content", "T\nc"},
                                                {"tags", json::array({FyxaMemorySync::kTag})}}}), p2, 7);
        check(again.add.empty() && again.remove.size() == 1, "and the next sync removes it instead of bringing it back");
    }

    std::cout << (failures ? "Fyxa memory sync tests FAILED\n" : "Fyxa memory sync tests passed\n");
    return failures ? 1 : 0;
}
