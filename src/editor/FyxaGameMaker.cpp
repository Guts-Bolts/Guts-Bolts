#include "FyxaGameMaker.h"

#include <algorithm>
#include <iterator>

namespace FyxaGameMaker {

bool changesGame(const std::string& tool) {
    static const char* const kTools[] = {
        "build", "insert_object", "delete_object", "set_property", "find_and_change", "generate_level",
        "edit_mesh", "texture_mesh", "terrain", "create_ui", "set_atmosphere", "create_physical_object", "style",
        "create_script", "edit_script", "add_game_system", "make_animation", "visual_script", "run_lua",
        "fyxa_library_insert",
    };
    return std::any_of(std::begin(kTools), std::end(kTools), [&](const char* t) { return tool == t; });
}

void GameLoop::sawTool(const std::string& tool, const std::string& action, bool ok) {
    if (!ok) return;
    if (tool == "playtest" || tool == "multiplayer_test") {
        if (tool == "multiplayer_test" || action == "start" || action == "simulate") {
            playing = tool == "playtest";   // (a multiplayer test runs and ends in one go)
            ++playtests;
            readErrors = false;
            changedSincePlay = false;
        } else if (action == "stop") {
            playing = false;
        }
        return;
    }
    if (tool == "get_errors" || tool == "get_output") { if (playtests > 0) readErrors = true; return; }
    if (tool == "validate_scene") { checked = true; return; }
    if (changesGame(tool) && !playing) {   // (changes made during a playtest are thrown away at Stop)
        changed = true;
        checked = false;
        if (playtests > 0) changedSincePlay = true;
    }
}

Next GameLoop::next() const {
    if (reminders >= kMaxReminders) return Next::Done;
    if (playing) return Next::StopPlaytest;
    if (!changed) return Next::Done;   // only questions or look-ups: nothing to test
    if (playtests == 0) return Next::Playtest;
    if (!readErrors) return Next::ReadErrors;
    if (changedSincePlay && playtests < kMaxTestRounds) return Next::TestFix;
    if (!checked) return Next::CheckGame;
    return Next::Done;
}

std::string reminder(Next next) {
    switch (next) {
        case Next::StopPlaytest:
            return "Game-maker mode: a playtest is still running. Stop it (playtest action stop) before you finish; "
                   "stopping puts the game back exactly as it was before Play.";
        case Next::Playtest:
            return "Game-maker mode: you changed the game but haven't played it. Start a playtest (playtest action start), "
                   "try the main thing the person asked for (playtest_input to walk, jump, press buttons), read get_errors, "
                   "stop the playtest, then fix what broke.";
        case Next::ReadErrors:
            return "Game-maker mode: you played the game but didn't read its errors. Call get_errors (and get_output if "
                   "something didn't happen), fix every script error you find, then play it again.";
        case Next::TestFix:
            return "Game-maker mode: you changed the game after your last playtest, so nobody has tried the fix yet. "
                   "Play it again, read get_errors, and stop the playtest.";
        case Next::CheckGame:
            return "Game-maker mode: before you finish, run validate_scene (Studio's Check my game). Fix what it finds "
                   "(auto_fix where it offers one), then tell the person what you made, what you tested and what is left.";
        case Next::Done: break;
    }
    return {};
}

std::string guide() {
    return "GAME-MAKER MODE is on: the person wants you to make a whole, working game, not just a build. Work in rounds: "
           "1) show your plan (fyxa_plan_show) and wait for Go; 2) build one part (map, then gameplay scripts or "
           "add_game_system, then UI); 3) playtest it (playtest start, playtest_input to try it like a player, "
           "get_errors, screenshot, playtest stop); 4) fix what broke; 5) repeat for the next part. Never build while "
           "a playtest is running: those changes are lost at Stop. Before you finish, run validate_scene and fix what it "
           "finds. Then say in plain words what you made, what you tested and what still doesn't work. NEVER publish "
           "on your own: don't call publish_game unless the person asked to publish in this request, and even then it "
           "waits for their Allow. ";
}

std::string summary(const GameLoop& loop) {
    if (!loop.changed && loop.playtests == 0) return {};
    std::string s = "Game-maker check: ";
    s += loop.changed ? "built" : "no changes";
    s += ", played " + std::to_string(loop.playtests) + (loop.playtests == 1 ? " time" : " times");
    s += loop.readErrors ? ", errors read" : ", errors not read";
    s += loop.checked ? ", Check my game done." : ", Check my game not done.";
    if (loop.changedSincePlay) s += " The last changes weren't played yet.";
    return s;
}

}
