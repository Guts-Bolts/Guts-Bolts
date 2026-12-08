// Fyxa's plan card (src/editor/FyxaPlan.h): show the plan, wait for Go, and what bypass mode does.
#include "editor/FyxaPlan.h"

#include <cstdio>
#include <cstdlib>

#define CHECK(x) do { if (!(x)) { std::printf("FAILED at line %d: %s\n", __LINE__, #x); std::exit(1); } } while (0)

using namespace FyxaPlan;
using json = nlohmann::json;

int main() {
    // Reading a plan from fyxa_plan_show's arguments.
    Plan plan;
    std::string error;
    CHECK(!parse(json::object(), plan, error) && !error.empty());
    CHECK(!parse(json{{"title", "Castle"}}, plan, error));                       // no steps
    CHECK(!parse(json{{"title", "  "}, {"steps", {"a"}}}, plan, error));          // blank title
    CHECK(parse(json{{"title", " Castle "}, {"steps", {"Look at the map", "", 5, "Build walls", "Check it"}}}, plan, error));
    CHECK(plan.title == "Castle" && plan.steps.size() == 3 && plan.removes.empty());
    json many = json::array();
    for (int i = 0; i < 40; ++i) many.push_back("step " + std::to_string(i));
    CHECK(parse(json{{"title", "Big"}, {"steps", many}}, plan, error) && plan.steps.size() == kMaxSteps);
    CHECK(parse(json{{"title", "One"}, {"steps", "Just one step"}}, plan, error) && plan.steps.size() == 1);

    // Plans that delete or replace things are spotted.
    Plan safe{"Castle", {"Look at the map", "Build four walls", "Add a gate"}, {}};
    Plan listed{"Castle", {"Build walls"}, {"the old house"}};
    Plan worded{"Castle", {"Delete the old house", "Build walls"}, {}};
    Plan replaced{"Castle", {"Replace the floor with stone"}, {}};
    CHECK(!removesThings(safe));
    CHECK(removesThings(listed) && removesThings(worded) && removesThings(replaced));
    CHECK(!removesThings(Plan{"x", {"Make the undeleted parts red"}, {}}));   // only whole words count
    CHECK(cardText(listed).find("It deletes or replaces:") != std::string::npos);
    CHECK(cardText(safe).find("1. Look at the map") != std::string::npos);

    // Waiting for Go. Normal mode: always wait.
    Settings normal;
    CHECK(howToStart(normal, false, safe) == Start::WaitForGo);
    // Bypass mode alone still waits: bypass only skips the Allow windows.
    CHECK(howToStart(normal, true, safe) == Start::WaitForGo);
    // Bypass + "start plans by itself": starts...
    Settings autoGo; autoGo.bypassAutoGo = true;
    CHECK(howToStart(autoGo, true, safe) == Start::StartedByItself);
    CHECK(howToStart(autoGo, false, safe) == Start::WaitForGo);              // ...only while bypass is on
    // ...but a plan that deletes things always waits, whatever the settings.
    CHECK(howToStart(autoGo, true, worded) == Start::WaitForGo);
    Settings off; off.waitForGo = false;
    CHECK(howToStart(off, false, safe) == Start::StartedByItself);
    CHECK(howToStart(off, false, listed) == Start::WaitForGo);

    // The gate: small jobs need no plan...
    Gate g;
    CHECK(g.check(normal, "get_game_tree", true, false).empty());
    for (int i = 0; i < kFreeChanges; ++i) CHECK(g.check(normal, "set_property", false, false).empty());
    // ...but the next change asks for a plan.
    CHECK(g.check(normal, "build", false, false).find("fyxa_plan_show") != std::string::npos);
    CHECK(g.check(normal, "screenshot", true, false).empty());               // looking is always fine
    // A plan is up: nothing changes until Go.
    g.planShown(Start::WaitForGo);
    CHECK(g.waiting && g.check(normal, "build", false, false).find("Go") != std::string::npos);
    g.go();
    CHECK(!g.waiting && g.approved);
    for (int i = 0; i < 20; ++i) CHECK(g.check(normal, "build", false, false).empty());
    CHECK(g.check(normal, "delete_object", false, true).empty());           // Go covers the plan's deletes
    // Cancel: nothing more changes without a new plan.
    g.planShown(Start::WaitForGo);
    g.cancel();
    CHECK(!g.check(normal, "build", false, false).empty());
    g.reset();
    CHECK(g.check(normal, "build", false, false).empty());

    // Started by itself (bypass): builds go, deletes are refused.
    Gate a;
    a.planShown(Start::StartedByItself);
    CHECK(!a.waiting && a.autoStarted);
    CHECK(a.check(autoGo, "build", false, false).empty());
    CHECK(a.check(autoGo, "delete_object", false, true).find("removes") != std::string::npos);

    // Wait for Go switched off: no limit, as before.
    Gate o;
    for (int i = 0; i < 20; ++i) CHECK(o.check(off, "build", false, false).empty());

    // The "done" card.
    CHECK(doneText(json::object(), error).empty() && !error.empty());
    const std::string done = doneText(json{{"summary", "Built the castle."}, {"changed", {"4 walls", "a gate"}},
                                           {"checked", {"screenshot"}}}, error);
    CHECK(done.find("Done: Built the castle.") == 0);
    CHECK(done.find("What changed:\n  - 4 walls") != std::string::npos);
    CHECK(done.find("Still to do: nothing.") != std::string::npos);
    const std::string left = doneText(json{{"summary", "Half done."}, {"left", {"the roof"}}}, error);
    CHECK(left.find("Still to do:\n  - the roof") != std::string::npos);

    // Messages back to Fyxa.
    CHECK(changeMessage("make it bigger").find("make it bigger") != std::string::npos);
    CHECK(goMessage().find("fyxa_plan_done") != std::string::npos);

    std::printf("FyxaPlanTests passed\n");
    return 0;
}
