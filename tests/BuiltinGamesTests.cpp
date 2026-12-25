// The built-in games' files know their id on the server, so the Guts account can open one in
// Studio and Save / Publish update the live game; anyone else publishes a copy of their own.
#include "online/BuiltinGames.h"

#include <iostream>
#include <string>

namespace {
int failures = 0;
void check(bool ok, const std::string& what) {
    std::cout << (ok ? "ok    " : "FAIL  ") << what << "\n";
    if (!ok) ++failures;
}
} // namespace

int main() {
    check(BuiltinGames::isBuiltin("game-ball-bearing-bash"), "game-... ids are the built-in games");
    check(!BuiltinGames::isBuiltin("1049") && !BuiltinGames::isBuiltin(""), "uploaded games (numbers) aren't");
    check(BuiltinGames::canUpdate("game-ball-bearing-bash", true), "the Guts account can update a built-in game from Studio");
    check(!BuiltinGames::canUpdate("game-ball-bearing-bash", false), "nobody else can (they publish their own copy)");
    check(BuiltinGames::canUpdate("1049", false), "creators still update their own games");
    check(!BuiltinGames::canUpdate("", true), "a game that was never published has nothing to update");
    std::cout << (failures ? "FAILED: " + std::to_string(failures) : std::string("all passed")) << "\n";
    return failures ? 1 : 0;
}
