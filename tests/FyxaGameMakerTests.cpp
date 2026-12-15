// Fyxa's game-maker mode (FyxaGameMaker): before Fyxa says a game is done, it must have played it,
// read its errors, tried its last fix and run "Check my game", and a playtest is never left running.
#include "editor/FyxaGameMaker.h"

#include <iostream>
#include <string>

using FyxaGameMaker::GameLoop;
using FyxaGameMaker::Next;

namespace {
int failures = 0;
void check(bool ok, const std::string& label) {
    std::cout << (ok ? "ok    " : "FAIL  ") << label << "\n";
    if (!ok) ++failures;
}
} // namespace

int main() {
    GameLoop loop;
    check(loop.next() == Next::Done, "only answering a question needs no testing");
    loop.sawTool("get_game_tree", "", true);
    loop.sawTool("screenshot", "", true);
    check(loop.next() == Next::Done, "looking around doesn't count as changing the game");

    // A whole round, step by step.
    loop.sawTool("build", "", true);
    check(loop.next() == Next::Playtest, "after building, Fyxa has to play it");
    loop.sawTool("playtest", "start", true);
    check(loop.next() == Next::StopPlaytest, "a running playtest must be stopped first");
    loop.sawTool("playtest_input", "", true);
    loop.sawTool("playtest", "stop", true);
    check(loop.next() == Next::ReadErrors, "after playing, Fyxa has to read the errors");
    loop.sawTool("get_errors", "", true);
    check(loop.next() == Next::CheckGame, "then Check my game");
    loop.sawTool("edit_script", "", true);
    check(loop.next() == Next::TestFix, "a fix after the playtest has to be played too");
    loop.sawTool("playtest", "start", true);
    loop.sawTool("get_errors", "", true);
    loop.sawTool("playtest", "stop", true);
    check(loop.next() == Next::CheckGame, "a played fix only needs the game check");
    loop.sawTool("validate_scene", "", true);
    check(loop.next() == Next::Done, "built, played, errors read, checked: done");
    loop.sawTool("set_property", "", true);
    check(loop.next() == Next::TestFix, "changing it again opens the loop again");

    // Changes during a playtest are thrown away at Stop, so they don't count as changes.
    GameLoop playing;
    playing.sawTool("playtest", "start", true);
    playing.sawTool("set_property", "", true);
    playing.sawTool("get_errors", "", true);
    playing.sawTool("playtest", "stop", true);
    check(!playing.changed && playing.next() == Next::Done, "changes made while playing don't count");

    // Errors read before any playtest don't count; failed tools don't count.
    GameLoop early;
    early.sawTool("create_script", "", true);
    early.sawTool("get_errors", "", true);
    early.sawTool("playtest", "start", false);
    check(early.next() == Next::Playtest, "a failed playtest isn't a playtest");
    early.sawTool("playtest", "start", true);
    early.sawTool("playtest", "stop", true);
    check(early.next() == Next::ReadErrors, "errors read before playing don't count");
    early.sawTool("multiplayer_test", "", true);
    check(early.playtests == 2 && !early.playing, "a multiplayer test is a playtest that ends by itself");

    // It can't nag forever: after kMaxReminders it lets Fyxa finish.
    GameLoop nag;
    nag.sawTool("build", "", true);
    nag.reminders = FyxaGameMaker::kMaxReminders;
    check(nag.next() == Next::Done, "at most a few reminders a request");
    // And it doesn't push for more than kMaxTestRounds rounds of fixes.
    GameLoop rounds;
    rounds.sawTool("build", "", true);
    for (int i = 0; i < FyxaGameMaker::kMaxTestRounds; ++i) {
        rounds.sawTool("playtest", "start", true);
        rounds.sawTool("get_errors", "", true);
        rounds.sawTool("playtest", "stop", true);
        rounds.sawTool("edit_script", "", true);
    }
    check(rounds.next() == Next::CheckGame, "after a few test rounds it stops asking for more playtests");

    // The words.
    for (Next n : {Next::StopPlaytest, Next::Playtest, Next::ReadErrors, Next::TestFix, Next::CheckGame})
        check(!FyxaGameMaker::reminder(n).empty(), "every missing step has a reminder");
    check(FyxaGameMaker::reminder(Next::Done).empty(), "Done has no reminder");
    const std::string g = FyxaGameMaker::guide();
    check(g.find("NEVER publish") != std::string::npos && g.find("Allow") != std::string::npos,
          "the game-maker words say never to publish on its own");
    check(g.find("validate_scene") != std::string::npos && g.find("playtest") != std::string::npos,
          "the game-maker words describe the build, play, fix loop");
    check(FyxaGameMaker::summary(GameLoop()).empty(), "no summary when nothing was built or played");
    const std::string s = FyxaGameMaker::summary(loop);
    check(s.find("played 2 times") != std::string::npos, "the summary counts playtests: " + s);
    check(FyxaGameMaker::changesGame("add_game_system") && !FyxaGameMaker::changesGame("get_errors") &&
          !FyxaGameMaker::changesGame("publish_game"), "which tools change the game");

    std::cout << (failures ? "FAILED: " + std::to_string(failures) + "\n" : "all passed\n");
    return failures ? 1 : 0;
}
