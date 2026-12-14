#pragma once

#include <string>

// Fyxa's game-maker mode: Fyxa makes a whole game the way a person does. It builds a part, plays
// it, reads the errors, fixes what broke, plays it again, and runs "Check my game" before it says
// it's done. It never publishes on its own: publishing always shows an Allow card
// (FyxaLibrary::alwaysAsks), and the game-maker words tell Fyxa to leave publishing to the person.
//
// GameLoop watches the Studio tools Fyxa uses during one request. When Fyxa tries to finish, next()
// says what is still missing (play it, read the errors, test the fix, check the game), and Studio
// sends Fyxa that one reminder. Nothing here talks to a model or Studio, so it is tested on its own
// (tests/FyxaGameMakerTests.cpp).
namespace FyxaGameMaker {

constexpr int kRounds = 60;          // steps per request in game-maker mode (normal Fyxa: 30)
constexpr int kMaxReminders = 4;     // "you aren't done yet" reminders per request, at most
constexpr int kMaxTestRounds = 3;    // build -> play -> fix rounds Fyxa is pushed to do, at most

// Does this Studio tool change the game (its parts, scripts, UI, systems)?
bool changesGame(const std::string& tool);

enum class Next {
    Done,            // nothing missing: Fyxa may answer
    StopPlaytest,    // a playtest is still running
    Playtest,        // it changed the game but never played it
    ReadErrors,      // it played but never read the errors / output
    TestFix,         // it changed the game after the last playtest (a fix nobody tried)
    CheckGame,       // it never ran validate_scene ("Check my game")
};

struct GameLoop {
    bool changed = false;          // the game was changed this request
    bool playing = false;          // a playtest is running now
    int playtests = 0;             // playtests started this request
    bool readErrors = false;       // get_errors / get_output since the last playtest started
    bool changedSincePlay = false; // the game changed after the last playtest started
    bool checked = false;          // validate_scene since the last change
    int reminders = 0;

    void reset() { *this = GameLoop(); }
    // After each Studio tool runs. action = the tool's "action" argument (playtest start/stop...).
    void sawTool(const std::string& tool, const std::string& action, bool ok);
    // What is still missing before Fyxa may finish (Done once kMaxReminders were sent).
    Next next() const;
};

// What Studio tells Fyxa for each missing step ("" for Done).
std::string reminder(Next next);
// The game-maker rules added to Fyxa's system words while the mode is on.
std::string guide();
// One line for the person when Fyxa finishes: what was built, played and checked.
std::string summary(const GameLoop& loop);

}
