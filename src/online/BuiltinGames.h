#pragma once
#include <string>

// The games that come with Guts&Bolts (Ball Bearing Bash, Obby of Doom...) are on the server as
// the Guts account's, with ids like "game-ball-bearing-bash" (uploaded games are numbers). Their
// files in the games folder know that id, so when Guts opens one in Studio, Save and Publish
// update the live game. Anyone else gets a copy of their own instead (Publish makes a new game).
namespace BuiltinGames {

inline bool isBuiltin(const std::string& publishedId) { return publishedId.rfind("game-", 0) == 0; }

// Can this account update the published game from Studio? (`official`: it's the Guts account.)
inline bool canUpdate(const std::string& publishedId, bool official) {
    return !publishedId.empty() && (!isBuiltin(publishedId) || official);
}

} // namespace BuiltinGames
