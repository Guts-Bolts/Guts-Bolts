# Round-based fighting game (sword fights, last one standing)

Use this for "rounds", "minigames", "sword fighting", "last man standing" or "arena" games.

1. Build the arena as a Model and put it in ServerStorage: build {model: "Arena", parent: "ServerStorage", parts: [...]}. Inside it, add a few parts named ArenaSpawn where players appear when a round starts.
2. add_game_system {system: "leaderboard", stats: ["Wins", "Kills"], save: true}.
3. add_game_system {system: "rounds", map: "ServerStorage.Arena", mode: "survival", intermission: 15, round_time: 90, min_players: 2}.
   - survival: players still alive at the end win. most_points: whoever gets the most of `stat` this round wins.
   - Each round copies the map in, moves everyone to the ArenaSpawn parts, picks winners (+1 Wins), then sends everyone back to the lobby. A status bar shows on everyone's screen.
4. Give everyone a weapon: insert_object "Classic Sword" {parent: "StarterPack"} (25 damage a hit). Other gear: "Rocket Launcher", "Bomb", "Blaster".
5. Optional teams: add_game_system {system: "teams", teams: [{name: "Red", color: "red"}, {name: "Blue", color: "blue"}]}.
6. playtest start, get_errors {run: "latest"}, get_output, playtest stop.

Calling add_game_system again for the same system replaces it with the new settings.
