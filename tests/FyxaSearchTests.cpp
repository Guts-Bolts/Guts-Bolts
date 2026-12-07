// Fyxa's word search (FyxaSearch), the guides and docs baked into Studio (FyxaBuiltinDocs),
// and picking the right guide for a question (FyxaSkills::match).
#include "editor/FyxaBuiltinDocs.h"
#include "editor/FyxaKnowledge.h"
#include "editor/FyxaSearch.h"
#include "editor/FyxaSkills.h"

#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <vector>

namespace fs = std::filesystem;
using json = nlohmann::json;

namespace {
int failures = 0;
void check(bool ok, const std::string& label) {
    std::cout << (ok ? "ok    " : "FAIL  ") << label << "\n";
    if (!ok) ++failures;
}
std::string readFile(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    std::stringstream s;
    s << in.rdbuf();
    return s.str();
}
bool has(const std::vector<std::string>& list, const std::string& w) {
    for (const auto& x : list) if (x == w) return true;
    return false;
}
} // namespace

int main() {
    const fs::path source = GB_SOURCE_DIR;

    // ---- word families and code names
    check(FyxaSearch::stem("coins") == "coin", "coins -> coin");
    check(FyxaSearch::stem("saving") == FyxaSearch::stem("saved") && FyxaSearch::stem("saved") == FyxaSearch::stem("save"),
          "saving, saved and save are one family");
    check(FyxaSearch::stem("jumping") == "jump" && FyxaSearch::stem("stopped") == "stop", "jumping -> jump, stopped -> stop");
    check(FyxaSearch::stem("enemies") == "enemy", "enemies -> enemy");
    check(FyxaSearch::stem("class") == "class" && FyxaSearch::stem("status") == "status", "class and status stay whole");
    const auto split = FyxaSearch::words("FireServer on a RemoteEvent, HTTPService");
    check(has(split, "remoteevent") && has(split, "remot") && has(split, "event"), "RemoteEvent also counts as remote + event");
    check(has(split, "fireserver") && has(split, FyxaSearch::stem("fire")) && has(split, "server"), "FireServer also counts as fire + server");
    check(has(split, "http") && has(split, "servic"), "HTTPService splits into HTTP + Service");
    check(!has(FyxaSearch::words("how do I make the door"), "how") && !has(FyxaSearch::words("the"), "the"),
          "little words are left out");

    // ---- extra words and ranking
    FyxaSearch::Synonyms synonyms;
    synonyms.load("# comment\nmoney, cash: leaderstats coins\n");
    check(synonyms.find("money") && has(*synonyms.find("money"), "leaderstat"), "money also looks for leaderstats");
    FyxaSearch::Index index;
    index.add("Numbers on the player list live in a leaderstats folder.", "leaderboard");
    index.add("Parts fall when they are not anchored.", "physics");
    index.add("Doors slide open with TweenService.", "doors");
    const auto plain = index.rank("how do I give money", 3);
    const auto expanded = index.rank("how do I give money", 3, &synonyms);
    check(plain.empty() && !expanded.empty() && expanded[0].first == 0, "an extra word finds the leaderstats page");
    const auto titled = index.rank("door", 3);
    check(!titled.empty() && titled[0].first == 2, "word families: 'door' finds 'Doors'");
    index.add(std::string(2000, 'x') + " anchored anchored", "long page");
    const auto rare = index.rank("anchored parts", 4);
    check(!rare.empty() && rare[0].first == 1, "a page with more of the question's words wins over a long one");

    // ---- everything Fyxa reads is baked into Studio
    check(FyxaBuiltinDocs::count() > 0, "docs are baked in");
    const json manifest = json::parse(readFile(source / FyxaKnowledge::kManifestPath));
    std::size_t missing = 0;
    for (const auto& item : manifest["sources"]) {
        std::string text;
        const std::string path = item.value("path", "");
        if (!FyxaBuiltinDocs::read(path, text) || text != readFile(source / path)) {
            ++missing;
            std::cout << "      not baked in (or different): " << path << "\n";
        }
    }
    check(missing == 0, "every knowledge source in sources.json is baked in");
    std::string synonymsText;
    check(FyxaBuiltinDocs::read(FyxaKnowledge::kSynonymsPath, synonymsText) && !synonymsText.empty(), "synonyms.txt is baked in");
    std::set<std::string> diskSkills, bakedSkills;
    for (const auto& entry : fs::directory_iterator(source / "assets/fyxa/skills"))
        if (entry.path().extension() == ".md") diskSkills.insert(entry.path().stem().string());
    for (const auto& [name, text] : FyxaBuiltinDocs::skills()) bakedSkills.insert(name);
    check(diskSkills == bakedSkills, "every guide in assets/fyxa/skills is baked in");
    std::set<std::string> listed;
    for (const auto& item : manifest["sources"]) listed.insert(item.value("path", ""));
    for (const auto& name : diskSkills)
        check(listed.count("assets/fyxa/skills/" + name + ".md") == 1, "guide " + name + " is in sources.json (so search finds it)");

    // ---- knowledge search works with no files on disk at all (like a downloaded Studio)
    const fs::path empty = fs::temp_directory_path() / "gb-fyxa-search-no-files";
    FyxaKnowledge knowledge(empty, empty / "sources.json", FyxaBuiltinDocs::read);
    std::string error;
    const json found = knowledge.search("how do I save a player's coins between visits", 5, error);
    check(error.empty() && !found.empty(), "knowledge search works from the baked-in docs alone");
    bool savingGuide = false;
    for (const auto& r : found) if (r.value("path", "") == "assets/fyxa/skills/saving-data.md") savingGuide = true;
    check(savingGuide, "a saving question finds the saving-data guide");
    std::map<std::string, int> perPath;
    const json many = knowledge.search("RemoteEvent FireServer OnServerEvent", 12, error);
    bool atMostTwo = true;
    for (const auto& r : many) if (++perPath[r.value("path", "")] > 2) atMostTwo = false;
    check(error.empty() && atMostTwo, "at most two pieces of one file in the results");

    // ---- the right guide for each question (assets/fyxa/evals/guides.txt)
    FyxaSkills skills(empty / "bundled", empty / "user", FyxaBuiltinDocs::skills());
    std::istringstream lines(readFile(source / "assets/fyxa/evals/guides.txt"));
    std::string line;
    int asked = 0, right = 0;
    while (std::getline(lines, line)) {
        if (line.empty() || line[0] == '#') continue;
        const auto bar = line.find(" | ");
        if (bar == std::string::npos) continue;
        const std::string question = line.substr(0, bar), want = line.substr(bar + 3);
        const std::string got = skills.match(question);
        const bool ok = want == "-" ? got.empty() : got == want;
        ++asked;
        if (ok) ++right;
        else std::cout << "      \"" << question << "\" picked \"" << got << "\", wanted \"" << want << "\"\n";
    }
    check(asked > 0 && right == asked, "picks the right guide for every question in guides.txt (" +
          std::to_string(right) + "/" + std::to_string(asked) + ")");
    std::error_code ec;
    fs::remove_all(empty, ec);

    std::cout << (failures ? "FyxaSearch tests FAILED\n" : "FyxaSearch tests passed\n");
    return failures ? 1 : 0;
}
