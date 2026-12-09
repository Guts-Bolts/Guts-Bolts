// Fyxa and the Library (FyxaLibrary): what it searches for, what it shows, and above all that
// anything costing Bolts waits for the person's Buy, with no way for bypass mode to skip it.
#include "editor/FyxaLibrary.h"

#include <iostream>
#include <string>

using json = nlohmann::json;

namespace {
int failures = 0;
void check(bool ok, const std::string& label) {
    std::cout << (ok ? "ok    " : "FAIL  ") << label << "\n";
    if (!ok) ++failures;
}
} // namespace

int main() {
    std::string error;

    // ---- searching
    json args = FyxaLibrary::listArgs({{"query", "tree"}}, error);
    check(error.empty() && args["kind"] == "model" && args["query"] == "tree" && args["sort"] == "popular",
          "a search looks for models by default, most popular first");
    args = FyxaLibrary::listArgs({{"query", "boom"}, {"kind", "sound"}, {"limit", 500}}, error);
    check(error.empty() && args["kind"] == "audio" && args["limit"] == 20, "\"sound\" means audio, and at most 20 results");
    FyxaLibrary::listArgs({{"query", "hat"}, {"kind", "hat"}}, error);
    check(!error.empty(), "only models, decals and sounds can be searched for");
    args = FyxaLibrary::listArgs({{"query", std::string(300, 'a')}}, error);
    check(error.empty() && args["query"].get<std::string>().size() == 100, "a very long search is cut short");

    // ---- the short list Fyxa sees
    const json assets = json::array({
        {{"id", "a1"}, {"kind", "model"}, {"name", "Pine Tree"}, {"creator", "u2"}, {"creatorName", "Sam"}, {"price", 0},
         {"likes", 3}, {"dislikes", 1}, {"description", std::string(300, 'd')}},
        {{"id", "a2"}, {"kind", "model"}, {"name", "Gold Car"}, {"creator", "me"}, {"creatorName", "Me"}, {"price", 50}},
        {{"id", "a3"}, {"kind", "game"}, {"name", "Some Game"}},
        {{"kind", "model"}, {"name", "No id"}},
    });
    const json shown = FyxaLibrary::summarize(assets, "me");
    check(shown.size() == 2, "games and broken entries are left out");
    check(shown[0]["free"] == true && shown[0]["price_bolts"] == 0 && shown[0]["liked_percent"] == 75,
          "free items say so, with how liked they are");
    check(shown[0]["about"].get<std::string>().size() <= 140, "long descriptions are cut short");
    check(shown[1]["price_bolts"] == 50 && shown[1].value("yours", false), "your own items are marked yours");
    check(FyxaLibrary::summarize(assets, "me", 1).size() == 1, "the list has a limit");

    // ---- free goes in, paid always asks
    std::string why;
    const json freeTree = {{"id", "a1"}, {"kind", "model"}, {"price", 0}, {"creator", "u2"}};
    const json paidCar = {{"id", "a2"}, {"kind", "model"}, {"price", 50}, {"creator", "u2"}, {"name", "Gold Car"}, {"creatorName", "Sam"}};
    check(FyxaLibrary::decide(freeTree, false, "me", why) == FyxaLibrary::Next::Insert, "a free model goes straight in");
    check(FyxaLibrary::decide(paidCar, false, "me", why) == FyxaLibrary::Next::AskToBuy, "a paid model asks the person to buy it");
    check(FyxaLibrary::decide(paidCar, true, "me", why) == FyxaLibrary::Next::Insert, "one you already own goes straight in");
    check(FyxaLibrary::decide(paidCar, false, "u2", why) == FyxaLibrary::Next::Insert, "one you made goes straight in");
    check(FyxaLibrary::decide(paidCar, false, "", why) == FyxaLibrary::Next::AskToBuy, "signed out, a paid one still asks");
    check(FyxaLibrary::decide({{"id", "p"}, {"kind", "plugin"}, {"price", 0}}, false, "me", why) == FyxaLibrary::Next::Refuse && !why.empty(),
          "plugins and other kinds can't be inserted");
    check(FyxaLibrary::decide(json::object(), false, "me", why) == FyxaLibrary::Next::Refuse, "an unknown item is refused");
    check(FyxaLibrary::buyQuestion(paidCar).find("50 Bolts") != std::string::npos &&
          FyxaLibrary::buyQuestion(paidCar).find("Gold Car") != std::string::npos, "the Buy card names the item and its price");
    check(FyxaLibrary::buyQuestion({{"price", 1}}).find("1 Bolt ") != std::string::npos, "one Bolt, not one Bolts");

    // ---- the hard-coded list bypass mode never skips
    for (const char* a : {"buy", "spend", "publish", "trade", "message", "friend", "group", "account-delete"})
        check(FyxaLibrary::alwaysAsks(a), std::string("always asks before: ") + a);
    check(!FyxaLibrary::alwaysAsks("insert") && !FyxaLibrary::alwaysAsks("search"), "adding free things and searching don't ask");

    std::cout << (failures ? "FyxaLibrary tests FAILED\n" : "FyxaLibrary tests passed\n");
    return failures ? 1 : 0;
}
